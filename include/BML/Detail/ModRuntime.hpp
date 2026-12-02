#ifndef BML_DETAIL_MOD_RUNTIME_HPP
#define BML_DETAIL_MOD_RUNTIME_HPP

#include "BML/Context.hpp"
#include "BML/DataShare.h"
#include "BML/Types.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace BML::Mod::Detail {

enum class SlotState : uint8_t {
    Creating = 0,
    Loading,
    Active,
    Retiring,
    Retired,
};

struct BML_DETAIL_MODULE_LOCAL ManagedRegistration {
    virtual ~ManagedRegistration() = default;
    [[nodiscard]] virtual int Retire() noexcept = 0;
    [[nodiscard]] virtual bool IsRetired() const noexcept = 0;
};

class BML_DETAIL_MODULE_LOCAL OwnedRegistry final {
public:
    struct Record {
        uint64_t Id = 0;
        uint64_t Generation = 0;
        uint64_t LastRetirePass = 0;
        std::shared_ptr<ManagedRegistration> Item;
    };

    struct State final {
        mutable std::mutex Mutex;
        std::vector<Record> Records;
        uint64_t NextId = 1;
        uint64_t Generation = 1;
        uint64_t RetirePass = 0;
        bool Frozen = false;
        bool HasPublished = false;
    };

    OwnedRegistry() : m_State(std::make_shared<State>()) {}
    OwnedRegistry(const OwnedRegistry &) = delete;
    OwnedRegistry &operator=(const OwnedRegistry &) = delete;

    [[nodiscard]] std::weak_ptr<State> WeakState() const noexcept { return m_State; }

    static void MarkReleasedState(State &state, uint64_t id) noexcept {
        std::shared_ptr<ManagedRegistration> released;
        {
            std::lock_guard lock(state.Mutex);
            for (auto it = state.Records.begin(); it != state.Records.end(); ++it) {
                if (it->Id == id) {
                    released = std::move(it->Item);
                    state.Records.erase(it);
                    break;
                }
            }
        }
    }

    [[nodiscard]] int Reserve(std::shared_ptr<ManagedRegistration> item, uint64_t &outId,
                              uint64_t &outGen) noexcept {
        if (!item)
            return BML_ERROR_INVALID_PARAMETER;
        try {
            std::lock_guard lock(m_State->Mutex);
            if (m_State->Frozen)
                return BML_ERROR_FROZEN;
            const uint64_t id = m_State->NextId++;
            const uint64_t gen = m_State->Generation;
            m_State->Records.push_back(Record{id, gen, 0, std::move(item)});
            m_State->HasPublished = true;
            outId = id;
            outGen = gen;
            return BML_OK;
        } catch (const std::bad_alloc &) {
            return BML_ERROR_OUT_OF_MEMORY;
        } catch (...) {
            return BML_ERROR_FAIL;
        }
    }

    void MarkReleased(uint64_t id) noexcept { MarkReleasedState(*m_State, id); }

    void AbortReservation(uint64_t id) noexcept { MarkReleased(id); }

    [[nodiscard]] std::shared_ptr<ManagedRegistration> Find(uint64_t id,
                                                            uint64_t gen) const noexcept {
        if (id == 0 || gen == 0)
            return {};
        std::lock_guard lock(m_State->Mutex);
        for (const auto &record : m_State->Records) {
            if (record.Id == id && record.Generation == gen)
                return record.Item;
        }
        return {};
    }

    void Freeze() noexcept {
        std::lock_guard lock(m_State->Mutex);
        m_State->Frozen = true;
    }

    // LIFO request order across active records with zero heap allocation and no lock held
    // during IsRetired(), Retire(), or ManagedRegistration destruction.
    int RetireAll() noexcept {
        uint64_t pass = 0;
        {
            std::lock_guard lock(m_State->Mutex);
            m_State->Frozen = true;
            pass = ++m_State->RetirePass;
        }

        int firstError = BML_OK;
        for (;;) {
            uint64_t nextId = 0;
            std::shared_ptr<ManagedRegistration> nextItem;
            {
                std::lock_guard lock(m_State->Mutex);
                for (auto it = m_State->Records.rbegin(); it != m_State->Records.rend(); ++it) {
                    if (it->LastRetirePass != pass) {
                        it->LastRetirePass = pass;
                        nextId = it->Id;
                        nextItem = it->Item;
                        break;
                    }
                }
            }
            if (nextId == 0)
                break;

            if (!nextItem || nextItem->IsRetired()) {
                MarkReleased(nextId);
                continue;
            }

            const int status = nextItem->Retire();
            if (status != BML_OK && firstError == BML_OK)
                firstError = status;
            if (nextItem->IsRetired())
                MarkReleased(nextId);
        }

        uint64_t sweepPass = 0;
        {
            std::lock_guard lock(m_State->Mutex);
            sweepPass = ++m_State->RetirePass;
        }
        for (;;) {
            uint64_t nextId = 0;
            std::shared_ptr<ManagedRegistration> nextItem;
            {
                std::lock_guard lock(m_State->Mutex);
                for (auto it = m_State->Records.rbegin(); it != m_State->Records.rend(); ++it) {
                    if (it->LastRetirePass != sweepPass) {
                        it->LastRetirePass = sweepPass;
                        nextId = it->Id;
                        nextItem = it->Item;
                        break;
                    }
                }
            }
            if (nextId == 0)
                break;
            if (!nextItem || nextItem->IsRetired())
                MarkReleased(nextId);
        }

        if (firstError != BML_OK)
            return firstError;
        return Empty() ? BML_OK : BML_ERROR_BUSY;
    }

    [[nodiscard]] bool HasPublished() const noexcept {
        std::lock_guard lock(m_State->Mutex);
        return m_State->HasPublished;
    }

    [[nodiscard]] bool Empty() const noexcept {
        std::lock_guard lock(m_State->Mutex);
        return m_State->Records.empty();
    }

    [[nodiscard]] bool IsFrozen() const noexcept {
        std::lock_guard lock(m_State->Mutex);
        return m_State->Frozen;
    }

private:
    std::shared_ptr<State> m_State;
};

// Monotonic control block handling all 4 DataShare::RequestOnce execution paths:
//   1. Synchronous completion before C returns 0
//   2. Rejection with cleanup OR rejection without cleanup (!CallbackSeen && !CleanupSeen)
//   3. Concurrent completion on another thread before non-zero request is written back
//   4. Normal queued lifetime until Set/Remove/Cancel/Retire + Cleanup
class BML_DETAIL_MODULE_LOCAL DataShareRequestControl final : public ManagedRegistration,
                                      public std::enable_shared_from_this<DataShareRequestControl> {
public:
    enum class SubmitOutcome : uint8_t {
        AlreadyCompleted = 0,
        Queued = 1,
        Rejected = 2,
    };

    using CallbackFn = std::function<void(const char *, const void *, size_t)>;
    using CancelHostFn = std::function<int(BML_DataShareRequest)>;

    DataShareRequestControl(CallbackFn callback, CancelHostFn cancelHost,
                            BML_ModContextHandle contextHandle = 0) noexcept
        : m_Callback(std::move(callback)),
          m_CancelHost(std::move(cancelHost)),
          m_ContextHandle(contextHandle) {}

    void BindReservation(OwnedRegistry *registry, uint64_t reservationId) noexcept {
        std::lock_guard lock(m_Mutex);
        m_RegistryState =
            registry ? registry->WeakState() : std::weak_ptr<OwnedRegistry::State>{};
        m_ReservationId = reservationId;
    }

    void ArmSelfHostReference() noexcept {
        auto self = weak_from_this().lock();
        std::lock_guard lock(m_Mutex);
        m_HostRef = std::move(self);
    }

    void OnCallback(const char *key, const void *data, size_t size) noexcept {
        auto self = weak_from_this().lock();
        {
            std::lock_guard lock(m_Mutex);
            m_CallbackSeen = true;
            if (m_CallbackEntered || m_Cancelled || m_HostReleased || !m_Callback)
                return;
            m_CallbackEntered = true;
            ++m_InFlight;
        }

        if (m_ContextHandle != 0) {
            (void)GuardCallback(m_ContextHandle, [&] {
                m_Callback(key, data, size);
                return BML_OK;
            });
        } else {
            try {
                m_Callback(key, data, size);
            } catch (...) {
            }
        }

        CallbackFn toDestroy;
        std::weak_ptr<OwnedRegistry::State> registryState;
        uint64_t reservationId = 0;
        bool shouldDrain = false;
        {
            std::lock_guard lock(m_Mutex);
            --m_InFlight;
            if (m_InFlight == 0)
                shouldDrain = TryBeginDrainLocked(toDestroy, registryState, reservationId);
        }
        if (shouldDrain)
            FinishDrain(toDestroy, registryState, reservationId);
    }

    void OnCleanup() noexcept {
        std::shared_ptr<DataShareRequestControl> hostRef;
        CallbackFn toDestroy;
        std::weak_ptr<OwnedRegistry::State> registryState;
        uint64_t reservationId = 0;
        bool shouldDrain = false;
        {
            std::lock_guard lock(m_Mutex);
            m_CleanupSeen = true;
            m_HostReleased = true;
            hostRef = std::move(m_HostRef);
            shouldDrain = TryBeginDrainLocked(toDestroy, registryState, reservationId);
        }
        if (shouldDrain)
            FinishDrain(toDestroy, registryState, reservationId);
    }

    [[nodiscard]] SubmitOutcome FinalizeSubmit(BML_DataShareRequest request) noexcept {
        std::shared_ptr<DataShareRequestControl> hostRef;
        CallbackFn toDestroy;
        std::weak_ptr<OwnedRegistry::State> registryState;
        uint64_t reservationId = 0;
        bool shouldDrain = false;
        SubmitOutcome outcome = SubmitOutcome::Rejected;

        {
            std::lock_guard lock(m_Mutex);
            if (request == BML_DATASHARE_INVALID_REQUEST) {
                outcome = m_CallbackSeen ? SubmitOutcome::AlreadyCompleted : SubmitOutcome::Rejected;
                m_HostReleased = true;
                if (!m_CleanupSeen)
                    hostRef = std::move(m_HostRef);
                shouldDrain = TryBeginDrainLocked(toDestroy, registryState, reservationId);
            } else {
                // Concurrent Set/Remove may have finished callback+cleanup before this return!
                // State transitions are strictly monotonic; never revert m_HostReleased back to active.
                m_HostRequestId = request;
                outcome = SubmitOutcome::Queued;
            }
        }

        if (shouldDrain)
            FinishDrain(toDestroy, registryState, reservationId);
        return outcome;
    }

    [[nodiscard]] int Cancel() noexcept { return Retire(); }

    [[nodiscard]] int Retire() noexcept override {
        auto self = weak_from_this().lock();
        BML_DataShareRequest request = BML_DATASHARE_INVALID_REQUEST;
        bool shouldCancelHost = false;
        {
            std::lock_guard lock(m_Mutex);
            if (m_Drained)
                return BML_OK;
            m_Cancelled = true;
            if (m_CancelInFlight)
                return BML_ERROR_BUSY;
            if (!m_CancelAccepted && m_HostRequestId != BML_DATASHARE_INVALID_REQUEST &&
                static_cast<bool>(m_CancelHost)) {
                m_CancelInFlight = true;
                shouldCancelHost = true;
                request = m_HostRequestId;
            }
        }

        if (shouldCancelHost) {
            int code = BML_OK;
            bool threw = false;
            try {
                code = m_CancelHost(request);
            } catch (const std::bad_alloc &) {
                code = BML_ERROR_OUT_OF_MEMORY;
                threw = true;
            } catch (...) {
                code = BML_ERROR_FAIL;
                threw = true;
            }
            std::lock_guard lock(m_Mutex);
            m_CancelInFlight = false;
            if (threw || (code != BML_OK && code != BML_ERROR_INVALID_HANDLE &&
                          code != BML_ERROR_NOT_FOUND)) {
                return code;
            }
            m_CancelAccepted = true;
            return m_Drained ? BML_OK : BML_ERROR_BUSY;
        }

        std::lock_guard lock(m_Mutex);
        return m_Drained ? BML_OK : BML_ERROR_BUSY;
    }

    [[nodiscard]] bool IsRetired() const noexcept override {
        std::lock_guard lock(m_Mutex);
        return m_Drained;
    }

    [[nodiscard]] bool IsActive() const noexcept {
        std::lock_guard lock(m_Mutex);
        return !m_Cancelled && !m_HostReleased && !m_Drained;
    }

    [[nodiscard]] int CancelFromHandle() noexcept {
        auto self = weak_from_this().lock();
        BML_DataShareRequest request = BML_DATASHARE_INVALID_REQUEST;
        bool shouldCancelHost = false;
        {
            std::lock_guard lock(m_Mutex);
            if (m_Drained || m_HostReleased || m_CancelAccepted)
                return BML_ERROR_INVALID_HANDLE;
            if (m_CancelInFlight)
                return BML_ERROR_BUSY;
            if (m_HostRequestId != BML_DATASHARE_INVALID_REQUEST &&
                static_cast<bool>(m_CancelHost)) {
                m_CancelInFlight = true;
                shouldCancelHost = true;
                request = m_HostRequestId;
            } else {
                m_Cancelled = true;
                m_CancelAccepted = true;
            }
        }

        if (shouldCancelHost) {
            int code = BML_OK;
            bool threw = false;
            try {
                code = m_CancelHost(request);
            } catch (const std::bad_alloc &) {
                code = BML_ERROR_OUT_OF_MEMORY;
                threw = true;
            } catch (...) {
                code = BML_ERROR_FAIL;
                threw = true;
            }
            std::lock_guard lock(m_Mutex);
            m_CancelInFlight = false;
            if (threw || (code != BML_OK && code != BML_ERROR_INVALID_HANDLE &&
                          code != BML_ERROR_NOT_FOUND)) {
                return code;
            }
            m_Cancelled = true;
            m_CancelAccepted = true;
            return BML_OK;
        }

        return BML_OK;
    }

    [[nodiscard]] bool CallbackSeen() const noexcept {
        std::lock_guard lock(m_Mutex);
        return m_CallbackSeen;
    }

    [[nodiscard]] bool CleanupSeen() const noexcept {
        std::lock_guard lock(m_Mutex);
        return m_CleanupSeen;
    }

    [[nodiscard]] BML_DataShareRequest HostRequestId() const noexcept {
        std::lock_guard lock(m_Mutex);
        return m_HostRequestId;
    }

private:
    [[nodiscard]] bool TryBeginDrainLocked(CallbackFn &outCallback,
                                           std::weak_ptr<OwnedRegistry::State> &outRegistry,
                                           uint64_t &outId) noexcept {
        if (!m_HostReleased || m_InFlight != 0 || m_Draining || m_Drained)
            return false;
        m_Draining = true;
        outCallback = std::move(m_Callback);
        outRegistry = std::move(m_RegistryState);
        outId = m_ReservationId;
        return true;
    }

    void FinishDrain(CallbackFn &toDestroy, std::weak_ptr<OwnedRegistry::State> &registryState,
                     uint64_t reservationId) noexcept {
        toDestroy = {};
        {
            std::lock_guard lock(m_Mutex);
            m_Drained = true;
        }
        if (auto state = registryState.lock(); state && reservationId != 0)
            OwnedRegistry::MarkReleasedState(*state, reservationId);
    }

    mutable std::mutex m_Mutex;
    CallbackFn m_Callback;
    CancelHostFn m_CancelHost;
    std::weak_ptr<OwnedRegistry::State> m_RegistryState;
    BML_ModContextHandle m_ContextHandle = 0;
    uint64_t m_ReservationId = 0;
    BML_DataShareRequest m_HostRequestId = BML_DATASHARE_INVALID_REQUEST;
    std::shared_ptr<DataShareRequestControl> m_HostRef;
    uint32_t m_InFlight = 0;
    bool m_CallbackSeen = false;
    bool m_CallbackEntered = false;
    bool m_CleanupSeen = false;
    bool m_HostReleased = false;
    bool m_Cancelled = false;
    bool m_CancelInFlight = false;
    bool m_CancelAccepted = false;
    bool m_Draining = false;
    bool m_Drained = false;
};

enum class EventChannelTag : uint8_t {
    GameEvent = 0,
    AnyGameEvent,
    CheatChanged,
    LoadObject,
    LoadScript,
    Command,
    ConfigChanged,
    Physicalize,
    Unphysicalize,
};

struct EventTicket final {
    BML_ModContextHandle SlotHandle = 0;
    uint64_t SlotGeneration = 0;
    EventChannelTag Channel = EventChannelTag::GameEvent;
    uint32_t GameEventIndex = 0;
    uint64_t ListenerId = 0;
};

template <class... Args>
class BML_DETAIL_MODULE_LOCAL EventChannel final {
public:
    using Fn = std::function<void(Args...)>;

    struct Node {
        uint64_t Id = 0;
        Fn Callback;
        uint32_t FilterKey = 0;
        bool MatchAll = true;
        uint32_t InFlight = 0;
        bool Cancelled = false;
    };

    void Add(uint64_t id, Fn fn, uint32_t filterKey = 0, bool matchAll = true) {
        auto node = std::make_shared<Node>(Node{id, std::move(fn), filterKey, matchAll, 0, false});
        m_Nodes.push_back(std::move(node));
        m_Empty.store(false, std::memory_order_release);
    }

    [[nodiscard]] bool Has(uint64_t id) const noexcept {
        for (const auto &node : m_Nodes) {
            if (node && node->Id == id)
                return !node->Cancelled;
        }
        return false;
    }

    [[nodiscard]] bool Has(uint64_t id, uint32_t filterKey, bool matchAll) const noexcept {
        for (const auto &node : m_Nodes) {
            if (node && node->Id == id && node->MatchAll == matchAll &&
                (matchAll || node->FilterKey == filterKey))
                return !node->Cancelled;
        }
        return false;
    }

    [[nodiscard]] bool Cancel(uint64_t id) noexcept {
        DepthGuard guard{*this};
        for (size_t i = 0; i < m_Nodes.size(); ++i) {
            std::shared_ptr<Node> node = m_Nodes[i];
            if (!node || node->Id != id)
                continue;
            if (node->Cancelled)
                return false;
            node->Cancelled = true;
            if (node->InFlight == 0 && node->Callback) {
                Fn toDestroy = std::move(node->Callback);
                toDestroy = {};
            }
            return true;
        }
        return false;
    }

    [[nodiscard]] bool Cancel(uint64_t id, uint32_t filterKey, bool matchAll) noexcept {
        DepthGuard guard{*this};
        for (size_t i = 0; i < m_Nodes.size(); ++i) {
            std::shared_ptr<Node> node = m_Nodes[i];
            if (!node || node->Id != id || node->MatchAll != matchAll ||
                (!matchAll && node->FilterKey != filterKey))
                continue;
            if (node->Cancelled)
                return false;
            node->Cancelled = true;
            if (node->InFlight == 0 && node->Callback) {
                Fn toDestroy = std::move(node->Callback);
                toDestroy = {};
            }
            return true;
        }
        return false;
    }

    void Clear() noexcept {
        DepthGuard guard{*this};
        for (size_t i = 0; i < m_Nodes.size(); ++i) {
            std::shared_ptr<Node> node = m_Nodes[i];
            if (!node)
                continue;
            node->Cancelled = true;
            if (node->InFlight == 0 && node->Callback) {
                Fn toDestroy = std::move(node->Callback);
                toDestroy = {};
            }
        }
    }

    [[nodiscard]] bool IsEmptyFast() const noexcept {
        return m_Empty.load(std::memory_order_acquire);
    }

    [[nodiscard]] bool DispatchFiltered(uint32_t key, Args... args) {
        if (IsEmptyFast())
            return false;

        DepthGuard depthGuard{*this};

        bool dispatched = false;
        const size_t limit = m_Nodes.size();
        for (size_t i = 0; i < limit; ++i) {
            std::shared_ptr<Node> node = m_Nodes[i];
            if (!node || node->Cancelled || !node->Callback)
                continue;
            if (!node->MatchAll && node->FilterKey != key)
                continue;

            struct InFlightGuard {
                std::shared_ptr<Node> N;
                explicit InFlightGuard(std::shared_ptr<Node> n) noexcept : N(std::move(n)) {
                    ++N->InFlight;
                }
                ~InFlightGuard() noexcept {
                    if (--N->InFlight == 0 && N->Cancelled && N->Callback) {
                        Fn toDestroy = std::move(N->Callback);
                        toDestroy = {};
                    }
                }
            } inFlightGuard(node);

            dispatched = true;
            node->Callback(args...);
        }
        return dispatched;
    }

    [[nodiscard]] bool Dispatch(Args... args) {
        return DispatchFiltered(0, args...);
    }

private:
    struct DepthGuard {
        EventChannel &Channel;
        explicit DepthGuard(EventChannel &channel) noexcept : Channel(channel) {
            ++Channel.m_ActiveDepth;
        }
        ~DepthGuard() noexcept {
            if (--Channel.m_ActiveDepth == 0)
                Channel.Compact();
        }
    };

    void Compact() noexcept {
        std::erase_if(m_Nodes, [](const std::shared_ptr<Node> &node) {
            return !node || (node->Cancelled && node->InFlight == 0);
        });
        m_Empty.store(m_Nodes.empty(), std::memory_order_release);
    }

    std::vector<std::shared_ptr<Node>> m_Nodes;
    uint32_t m_ActiveDepth = 0;
    std::atomic<bool> m_Empty{true};
};

class BML_DETAIL_MODULE_LOCAL EventBus final {
public:
    EventBus() = default;
    EventBus(const EventBus &) = delete;
    EventBus &operator=(const EventBus &) = delete;

    template <class Fn>
    [[nodiscard]] uint64_t AddGameEvent(uint32_t eventId, Fn &&fn) {
        if (eventId >= BML::GameEventCount)
            return 0;
        const uint64_t id = m_NextId++;
        m_GameEvents.Add(id, std::forward<Fn>(fn), eventId, false);
        return id;
    }

    template <class Fn>
    [[nodiscard]] uint64_t AddAnyGameEvent(Fn &&fn) {
        const uint64_t id = m_NextId++;
        m_GameEvents.Add(id, std::forward<Fn>(fn), 0, true);
        return id;
    }

    template <class Fn>
    [[nodiscard]] uint64_t AddCheatChanged(Fn &&fn) {
        const uint64_t id = m_NextId++;
        m_CheatChanged.Add(id, std::forward<Fn>(fn));
        return id;
    }

    template <class Fn>
    [[nodiscard]] uint64_t AddLoadObject(Fn &&fn) {
        const uint64_t id = m_NextId++;
        m_LoadObject.Add(id, std::forward<Fn>(fn));
        return id;
    }

    template <class Fn>
    [[nodiscard]] uint64_t AddLoadScript(Fn &&fn) {
        const uint64_t id = m_NextId++;
        m_LoadScript.Add(id, std::forward<Fn>(fn));
        return id;
    }

    template <class Fn>
    [[nodiscard]] uint64_t AddCommand(Fn &&fn) {
        const uint64_t id = m_NextId++;
        m_Command.Add(id, std::forward<Fn>(fn), 0, true);
        return id;
    }

    template <class Fn>
    [[nodiscard]] uint64_t AddPreCommand(Fn &&fn) {
        const uint64_t id = m_NextId++;
        m_Command.Add(id, std::forward<Fn>(fn), BML_COMMAND_EVENT_PRE, false);
        return id;
    }

    template <class Fn>
    [[nodiscard]] uint64_t AddPostCommand(Fn &&fn) {
        const uint64_t id = m_NextId++;
        m_Command.Add(id, std::forward<Fn>(fn), BML_COMMAND_EVENT_POST, false);
        return id;
    }

    template <class Fn>
    [[nodiscard]] uint64_t AddConfigChanged(Fn &&fn) {
        const uint64_t id = m_NextId++;
        m_ConfigChanged.Add(id, std::forward<Fn>(fn));
        return id;
    }

    template <class Fn>
    [[nodiscard]] uint64_t AddPhysicalize(Fn &&fn) {
        const uint64_t id = m_NextId++;
        m_Physicalize.Add(id, std::forward<Fn>(fn));
        return id;
    }

    template <class Fn>
    [[nodiscard]] uint64_t AddUnphysicalize(Fn &&fn) {
        const uint64_t id = m_NextId++;
        m_Unphysicalize.Add(id, std::forward<Fn>(fn));
        return id;
    }

    [[nodiscard]] bool HasListener(const EventTicket &ticket) const noexcept {
        if (ticket.ListenerId == 0)
            return false;
        switch (ticket.Channel) {
        case EventChannelTag::GameEvent:
            return ticket.GameEventIndex < BML::GameEventCount &&
                   m_GameEvents.Has(ticket.ListenerId, ticket.GameEventIndex, false);
        case EventChannelTag::AnyGameEvent:
            return m_GameEvents.Has(ticket.ListenerId, 0, true);
        case EventChannelTag::CheatChanged:
            return m_CheatChanged.Has(ticket.ListenerId);
        case EventChannelTag::LoadObject:
            return m_LoadObject.Has(ticket.ListenerId);
        case EventChannelTag::LoadScript:
            return m_LoadScript.Has(ticket.ListenerId);
        case EventChannelTag::Command:
            return m_Command.Has(ticket.ListenerId);
        case EventChannelTag::ConfigChanged:
            return m_ConfigChanged.Has(ticket.ListenerId);
        case EventChannelTag::Physicalize:
            return m_Physicalize.Has(ticket.ListenerId);
        case EventChannelTag::Unphysicalize:
            return m_Unphysicalize.Has(ticket.ListenerId);
        }
        return false;
    }

    [[nodiscard]] bool Cancel(const EventTicket &ticket) noexcept {
        if (ticket.ListenerId == 0)
            return false;
        switch (ticket.Channel) {
        case EventChannelTag::GameEvent:
            return ticket.GameEventIndex < BML::GameEventCount &&
                   m_GameEvents.Cancel(ticket.ListenerId, ticket.GameEventIndex, false);
        case EventChannelTag::AnyGameEvent:
            return m_GameEvents.Cancel(ticket.ListenerId, 0, true);
        case EventChannelTag::CheatChanged:
            return m_CheatChanged.Cancel(ticket.ListenerId);
        case EventChannelTag::LoadObject:
            return m_LoadObject.Cancel(ticket.ListenerId);
        case EventChannelTag::LoadScript:
            return m_LoadScript.Cancel(ticket.ListenerId);
        case EventChannelTag::Command:
            return m_Command.Cancel(ticket.ListenerId);
        case EventChannelTag::ConfigChanged:
            return m_ConfigChanged.Cancel(ticket.ListenerId);
        case EventChannelTag::Physicalize:
            return m_Physicalize.Cancel(ticket.ListenerId);
        case EventChannelTag::Unphysicalize:
            return m_Unphysicalize.Cancel(ticket.ListenerId);
        }
        return false;
    }

    void Clear() noexcept {
        m_GameEvents.Clear();
        m_CheatChanged.Clear();
        m_LoadObject.Clear();
        m_LoadScript.Clear();
        m_Command.Clear();
        m_ConfigChanged.Clear();
        m_Physicalize.Clear();
        m_Unphysicalize.Clear();
    }

    [[nodiscard]] bool DispatchGameEvent(const Context &ctx, BML_GameEvent eventId) {
        return m_GameEvents.DispatchFiltered(eventId, ctx, static_cast<BML::GameEvent>(eventId));
    }

    [[nodiscard]] bool DispatchCheatChanged(const Context &ctx, const CheatEvent &ev) {
        return m_CheatChanged.Dispatch(ctx, ev);
    }

    [[nodiscard]] bool DispatchLoadObject(const Context &ctx, const LoadObjectEvent &ev) {
        return m_LoadObject.Dispatch(ctx, ev);
    }

    [[nodiscard]] bool DispatchLoadScript(const Context &ctx, const LoadScriptEvent &ev) {
        return m_LoadScript.Dispatch(ctx, ev);
    }

    [[nodiscard]] bool DispatchCommand(const Context &ctx, const CommandEvent &ev) {
        return m_Command.DispatchFiltered(static_cast<uint32_t>(ev.Phase), ctx, ev);
    }

    [[nodiscard]] bool DispatchConfigChanged(const Context &ctx, const ConfigEvent &ev) {
        return m_ConfigChanged.Dispatch(ctx, ev);
    }

    [[nodiscard]] bool DispatchPhysicalize(const Context &ctx, const PhysicalizeEvent &ev) {
        return m_Physicalize.Dispatch(ctx, ev);
    }

    [[nodiscard]] bool DispatchUnphysicalize(const Context &ctx, const ObjectEvent &ev) {
        return m_Unphysicalize.Dispatch(ctx, ev);
    }

private:
    uint64_t m_NextId = 1;
    EventChannel<const Context &, BML::GameEvent> m_GameEvents;
    EventChannel<const Context &, const CheatEvent &> m_CheatChanged;
    EventChannel<const Context &, const LoadObjectEvent &> m_LoadObject;
    EventChannel<const Context &, const LoadScriptEvent &> m_LoadScript;
    EventChannel<const Context &, const CommandEvent &> m_Command;
    EventChannel<const Context &, const ConfigEvent &> m_ConfigChanged;
    EventChannel<const Context &, const PhysicalizeEvent &> m_Physicalize;
    EventChannel<const Context &, const ObjectEvent &> m_Unphysicalize;
};

struct BML_DETAIL_MODULE_LOCAL ModSlotBase {
    BML_ModContextHandle Handle = 0;
    uint64_t Generation = 0;
    std::string OwnerId;
    SlotState State = SlotState::Creating;
    bool UserUnloadSucceeded = false;
    bool RetirementComplete = false;
    OwnedRegistry Owned;
    EventBus Events;

    ModSlotBase() = default;
    ModSlotBase(const ModSlotBase &) = delete;
    ModSlotBase &operator=(const ModSlotBase &) = delete;

    ~ModSlotBase() noexcept {
        // Precondition (v3 §3.2): Destroy is only entered after RetirementComplete == true or when
        // no executable host registrations were published. Always drain local module EventBus here.
        Events.Clear();
        Owned.Freeze();
    }

    [[nodiscard]] int RetireAll() noexcept {
        State = SlotState::Retiring;
        Events.Clear();
        const int code = Owned.RetireAll();
        RetirementComplete = (code == BML_OK) && Owned.Empty();
        if (RetirementComplete && UserUnloadSucceeded)
            State = SlotState::Retired;
        return code;
    }

    [[nodiscard]] bool CanDestroy() const noexcept {
        return RetirementComplete || (!Owned.HasPublished() && Owned.Empty());
    }
};

// Composition order guarantees ModInstance is constructed BEFORE Base and
// destroyed STRICTLY AFTER Base (~ModSlotBase runs first, ~T runs last).
template <class T>
struct BML_DETAIL_MODULE_LOCAL ModSlot final {
    T ModInstance;
    ModSlotBase Base;
};

class BML_DETAIL_MODULE_LOCAL ModSlotMap final {
public:
    BML_DETAIL_MODULE_LOCAL static ModSlotMap &Instance() noexcept {
        static ModSlotMap map;
        return map;
    }

    [[nodiscard]] int Insert(BML_ModContextHandle handle, ModSlotBase *slot,
                             uint64_t &outGeneration) noexcept {
        if (!slot)
            return BML_ERROR_INVALID_PARAMETER;
        try {
            std::lock_guard lock(m_Mutex);
            for (const auto &entry : m_Entries) {
                if (entry.Handle == handle)
                    return BML_ERROR_ALREADY_EXISTS;
            }
            const uint64_t gen = m_NextGeneration++;
            slot->Handle = handle;
            slot->Generation = gen;
            m_Entries.push_back(Entry{handle, gen, std::this_thread::get_id(), slot});
            outGeneration = gen;
            return BML_OK;
        } catch (const std::bad_alloc &) {
            return BML_ERROR_OUT_OF_MEMORY;
        } catch (...) {
            return BML_ERROR_FAIL;
        }
    }

    void Remove(BML_ModContextHandle handle, const ModSlotBase *slot,
                uint64_t generation) noexcept {
        std::lock_guard lock(m_Mutex);
        std::erase_if(m_Entries, [&](const Entry &entry) {
            return entry.Handle == handle && entry.Slot == slot &&
                   entry.Generation == generation;
        });
    }

    template <class Fn>
    [[nodiscard]] int WithGameThreadSlot(BML_ModContextHandle handle, uint64_t expectedGeneration,
                                         Fn &&fn) const {
        if (expectedGeneration == 0)
            return BML_ERROR_UNAVAILABLE;
        ModSlotBase *slot = nullptr;
        {
            std::lock_guard lock(m_Mutex);
            const Entry *found = nullptr;
            for (const auto &entry : m_Entries) {
                if (entry.Handle == handle) {
                    found = &entry;
                    break;
                }
            }
            if (!found || found->Generation != expectedGeneration)
                return BML_ERROR_INVALID_HANDLE;
            // Check game-thread ownership BEFORE dereferencing any mutable ModSlotBase state.
            if (found->OwnerThread != std::this_thread::get_id())
                return BML_ERROR_WRONG_THREAD;
            slot = found->Slot;
        }
        return fn(*slot);
    }

    [[nodiscard]] std::string_view OwnerIdView(BML_ModContextHandle handle,
                                               uint64_t expectedGeneration) const noexcept {
        if (expectedGeneration == 0)
            return {};
        std::lock_guard lock(m_Mutex);
        for (const auto &entry : m_Entries) {
            if (entry.Handle != handle)
                continue;
            if (entry.Generation != expectedGeneration)
                return {};
            if (entry.OwnerThread != std::this_thread::get_id())
                return {};
            return entry.Slot ? std::string_view(entry.Slot->OwnerId) : std::string_view{};
        }
        return {};
    }

private:
    ModSlotMap() = default;

    struct Entry {
        BML_ModContextHandle Handle = 0;
        uint64_t Generation = 0;
        std::thread::id OwnerThread;
        ModSlotBase *Slot = nullptr;
    };

    mutable std::mutex m_Mutex;
    std::vector<Entry> m_Entries;
    uint64_t m_NextGeneration = 1;
};

struct BML_DETAIL_MODULE_LOCAL RegistrationTicket final {
    BML_ModContextHandle SlotHandle = 0;
    uint64_t SlotGeneration = 0;
    uint64_t RegistrationId = 0;
    uint64_t RegistrationGeneration = 0;

    [[nodiscard]] bool IsEmpty() const noexcept {
        return SlotHandle == 0 || SlotGeneration == 0 || RegistrationId == 0 ||
               RegistrationGeneration == 0;
    }

    void Clear() noexcept { *this = RegistrationTicket{}; }

    template <class Control>
    [[nodiscard]] int WithControl(std::shared_ptr<Control> &out) const noexcept {
        out.reset();
        if (IsEmpty())
            return BML_ERROR_INVALID_HANDLE;
        return ModSlotMap::Instance().WithGameThreadSlot(
            SlotHandle, SlotGeneration, [&](ModSlotBase &slot) {
                auto item = slot.Owned.Find(RegistrationId, RegistrationGeneration);
                if (!item)
                    return BML_ERROR_INVALID_HANDLE;
                out = std::static_pointer_cast<Control>(std::move(item));
                return out ? BML_OK : BML_ERROR_INVALID_HANDLE;
            });
    }
};

// Shared hardened control block for host-registered services (Timer, Command, Menu).
// Satisfies three-point teardown separation (cancel/release/drain), outside-lock
// closure destruction, self-cancel inside active callback, and OnUnload retire retry.
template <class State, class CancelFn>
class BML_DETAIL_MODULE_LOCAL HostRegistrationControl final
    : public ManagedRegistration,
      public std::enable_shared_from_this<HostRegistrationControl<State, CancelFn>> {
public:
    HostRegistrationControl(State state, CancelFn cancelHost) noexcept
        : m_State(std::move(state)), m_CancelHost(std::move(cancelHost)) {}

    void BindReservation(OwnedRegistry *registry, uint64_t reservationId) noexcept {
        std::lock_guard lock(m_Mutex);
        m_RegistryState =
            registry ? registry->WeakState() : std::weak_ptr<OwnedRegistry::State>{};
        m_ReservationId = reservationId;
    }

    void ArmSelfHostReference() noexcept {
        auto self = this->weak_from_this().lock();
        std::lock_guard lock(m_Mutex);
        m_HostRef = std::move(self);
    }

    template <class Fn> void MarkHostRegistered(Fn &&fn) noexcept {
        std::lock_guard lock(m_Mutex);
        fn(m_State);
        m_HostRegistered = true;
    }

    void AbortBeforeHostOwnership() noexcept {
        std::shared_ptr<HostRegistrationControl> hostRef;
        State toDestroy{};
        std::weak_ptr<OwnedRegistry::State> registryState;
        uint64_t reservationId = 0;
        bool shouldDrain = false;
        {
            std::lock_guard lock(m_Mutex);
            m_Cancelled = true;
            m_CancelAccepted = true;
            m_HostReleased = true;
            hostRef = std::move(m_HostRef);
            shouldDrain = TryBeginDrainLocked(toDestroy, registryState, reservationId);
        }
        if (shouldDrain)
            FinishDrain(toDestroy, registryState, reservationId);
    }

    void MarkRejectedWithHostOwnedRelease() noexcept {
        std::lock_guard lock(m_Mutex);
        m_Cancelled = true;
        m_CancelAccepted = true;
        // Keep m_HostRef intact so host Release still cleans up cleanly.
    }

    class BML_DETAIL_MODULE_LOCAL CallbackScope final {
    public:
        explicit CallbackScope(std::shared_ptr<HostRegistrationControl> control) noexcept
            : m_Control(std::move(control)),
              m_Entered(m_Control && m_Control->TryEnterCallback()) {}

        ~CallbackScope() noexcept {
            if (m_Entered)
                m_Control->LeaveCallback();
        }

        CallbackScope(const CallbackScope &) = delete;
        CallbackScope &operator=(const CallbackScope &) = delete;

        [[nodiscard]] bool Entered() const noexcept { return m_Entered; }

    private:
        std::shared_ptr<HostRegistrationControl> m_Control;
        bool m_Entered = false;
    };

    [[nodiscard]] const State &StateRef() const noexcept { return m_State; }

    template <class Fn> auto InspectState(Fn &&fn) const {
        std::lock_guard lock(m_Mutex);
        return fn(m_State);
    }

    void OnHostRelease() noexcept {
        std::shared_ptr<HostRegistrationControl> hostRef;
        State toDestroy{};
        std::weak_ptr<OwnedRegistry::State> registryState;
        uint64_t reservationId = 0;
        bool shouldDrain = false;
        {
            std::lock_guard lock(m_Mutex);
            m_HostReleased = true;
            hostRef = std::move(m_HostRef);
            shouldDrain = TryBeginDrainLocked(toDestroy, registryState, reservationId);
        }
        if (shouldDrain)
            FinishDrain(toDestroy, registryState, reservationId);
    }

    [[nodiscard]] bool IsActive() const noexcept {
        std::lock_guard lock(m_Mutex);
        return !m_Cancelled && !m_CancelAccepted && !m_HostReleased && !m_Drained;
    }

    [[nodiscard]] int CancelFromHandle() noexcept {
        auto self = this->weak_from_this().lock();
        bool shouldCancelHost = false;
        {
            std::lock_guard lock(m_Mutex);
            if (m_Drained || m_HostReleased || m_CancelAccepted)
                return BML_ERROR_INVALID_HANDLE;
            if (m_CancelInFlight)
                return BML_ERROR_BUSY;
            if (m_HostRegistered && HasCancelFn()) {
                m_CancelInFlight = true;
                ++m_InFlight;
                shouldCancelHost = true;
            } else {
                m_Cancelled = true;
                m_CancelAccepted = true;
            }
        }

        if (shouldCancelHost) {
            bool drainedAfter = false;
            return InvokeHostCancelAndDrain(false, drainedAfter);
        }

        return BML_OK;
    }

    [[nodiscard]] int Retire() noexcept override {
        auto self = this->weak_from_this().lock();
        bool shouldCancelHost = false;
        {
            std::lock_guard lock(m_Mutex);
            if (m_Drained)
                return BML_OK;
            m_Cancelled = true;
            if (m_CancelInFlight)
                return BML_ERROR_BUSY;
            if (!m_CancelAccepted && m_HostRegistered && HasCancelFn()) {
                m_CancelInFlight = true;
                ++m_InFlight;
                shouldCancelHost = true;
            }
        }

        if (shouldCancelHost) {
            bool drainedAfter = false;
            const int status = InvokeHostCancelAndDrain(true, drainedAfter);
            if (status != BML_OK)
                return status;
            return drainedAfter ? BML_OK : BML_ERROR_BUSY;
        }

        std::lock_guard lock(m_Mutex);
        return m_Drained ? BML_OK : BML_ERROR_BUSY;
    }

    [[nodiscard]] bool IsRetired() const noexcept override {
        std::lock_guard lock(m_Mutex);
        return m_Drained;
    }

private:
    int InvokeHostCancelAndDrain(bool onlyAcceptFlag, bool &drainedAfter) noexcept {
        int code = BML_OK;
        bool threw = false;
        try {
            code = m_CancelHost(m_State);
        } catch (const std::bad_alloc &) {
            code = BML_ERROR_OUT_OF_MEMORY;
            threw = true;
        } catch (...) {
            code = BML_ERROR_FAIL;
            threw = true;
        }
        State toDestroy{};
        std::weak_ptr<OwnedRegistry::State> registryState;
        uint64_t reservationId = 0;
        bool shouldDrain = false;
        int result = BML_OK;
        {
            std::lock_guard lock(m_Mutex);
            m_CancelInFlight = false;
            --m_InFlight;
            if (threw || (code != BML_OK && code != BML_ERROR_INVALID_HANDLE &&
                          code != BML_ERROR_NOT_FOUND)) {
                result = code;
            } else {
                if (!onlyAcceptFlag)
                    m_Cancelled = true;
                m_CancelAccepted = true;
            }
            if (m_InFlight == 0)
                shouldDrain = TryBeginDrainLocked(toDestroy, registryState, reservationId);
            drainedAfter = m_Drained;
        }
        if (shouldDrain) {
            FinishDrain(toDestroy, registryState, reservationId);
            drainedAfter = true;
        }
        return result;
    }

    [[nodiscard]] bool HasCancelFn() const noexcept {
        if constexpr (requires(const CancelFn &f) { static_cast<bool>(f); }) {
            return static_cast<bool>(m_CancelHost);
        } else {
            return true;
        }
    }

    bool TryEnterCallback() noexcept {
        std::lock_guard lock(m_Mutex);
        if (m_Cancelled || m_CancelAccepted || m_HostReleased || m_Drained)
            return false;
        ++m_InFlight;
        return true;
    }

    void LeaveCallback() noexcept {
        State toDestroy{};
        std::weak_ptr<OwnedRegistry::State> registryState;
        uint64_t reservationId = 0;
        bool shouldDrain = false;
        {
            std::lock_guard lock(m_Mutex);
            --m_InFlight;
            if (m_InFlight == 0)
                shouldDrain = TryBeginDrainLocked(toDestroy, registryState, reservationId);
        }
        if (shouldDrain)
            FinishDrain(toDestroy, registryState, reservationId);
    }

    [[nodiscard]] bool TryBeginDrainLocked(State &outState,
                                           std::weak_ptr<OwnedRegistry::State> &outRegistry,
                                           uint64_t &outId) noexcept {
        if (!m_HostReleased || m_InFlight != 0 || m_Draining || m_Drained)
            return false;
        m_Draining = true;
        outState = std::move(m_State);
        outRegistry = std::move(m_RegistryState);
        outId = m_ReservationId;
        return true;
    }

    void FinishDrain(State &toDestroy, std::weak_ptr<OwnedRegistry::State> &registryState,
                     uint64_t reservationId) noexcept {
        toDestroy = State{};
        {
            std::lock_guard lock(m_Mutex);
            m_Drained = true;
        }
        if (auto state = registryState.lock(); state && reservationId != 0)
            OwnedRegistry::MarkReleasedState(*state, reservationId);
    }

    mutable std::mutex m_Mutex;
    State m_State;
    CancelFn m_CancelHost;
    std::weak_ptr<OwnedRegistry::State> m_RegistryState;
    uint64_t m_ReservationId = 0;
    std::shared_ptr<HostRegistrationControl> m_HostRef;
    uint32_t m_InFlight = 0;
    bool m_HostRegistered = false;
    bool m_HostReleased = false;
    bool m_Cancelled = false;
    bool m_CancelInFlight = false;
    bool m_CancelAccepted = false;
    bool m_Draining = false;
    bool m_Drained = false;
};

} // namespace BML::Mod::Detail

#endif // BML_DETAIL_MOD_RUNTIME_HPP
