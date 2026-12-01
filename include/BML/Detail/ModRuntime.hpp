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
    OwnedRegistry() = default;
    OwnedRegistry(const OwnedRegistry &) = delete;
    OwnedRegistry &operator=(const OwnedRegistry &) = delete;

    [[nodiscard]] int Reserve(std::shared_ptr<ManagedRegistration> item, uint64_t &outId,
                              uint64_t &outGen) noexcept {
        if (!item)
            return BML_ERROR_INVALID_PARAMETER;
        try {
            std::lock_guard lock(m_Mutex);
            if (m_Frozen)
                return BML_ERROR_FROZEN;
            const uint64_t id = m_NextId++;
            const uint64_t gen = m_Generation;
            m_Records.push_back(Record{id, gen, std::move(item)});
            m_HasPublished = true;
            outId = id;
            outGen = gen;
            return BML_OK;
        } catch (const std::bad_alloc &) {
            return BML_ERROR_OUT_OF_MEMORY;
        } catch (...) {
            return BML_ERROR_FAIL;
        }
    }

    void MarkReleased(uint64_t id) noexcept {
        std::lock_guard lock(m_Mutex);
        std::erase_if(m_Records, [id](const Record &r) { return r.Id == id; });
    }

    void AbortReservation(uint64_t id) noexcept { MarkReleased(id); }

    void Freeze() noexcept {
        std::lock_guard lock(m_Mutex);
        m_Frozen = true;
    }

    // LIFO request order across active records; never holds m_Mutex during Retire().
    int RetireAll() noexcept {
        std::vector<Record> snapshot;
        {
            std::lock_guard lock(m_Mutex);
            m_Frozen = true;
            snapshot.reserve(m_Records.size());
            for (auto it = m_Records.rbegin(); it != m_Records.rend(); ++it) {
                if (it->Item && !it->Item->IsRetired())
                    snapshot.push_back(*it);
            }
        }

        int firstError = BML_OK;
        std::vector<uint64_t> retiredIds;
        retiredIds.reserve(snapshot.size());
        for (const auto &rec : snapshot) {
            const int status = rec.Item->Retire();
            if (status == BML_OK || status == BML_ERROR_INVALID_HANDLE ||
                status == BML_ERROR_NOT_FOUND) {
                retiredIds.push_back(rec.Id);
            } else if (firstError == BML_OK) {
                firstError = status;
            }
        }

        if (!retiredIds.empty()) {
            std::lock_guard lock(m_Mutex);
            std::erase_if(m_Records, [&](const Record &r) {
                return (r.Item && r.Item->IsRetired()) ||
                       std::find(retiredIds.begin(), retiredIds.end(), r.Id) != retiredIds.end();
            });
        }
        return firstError;
    }

    [[nodiscard]] bool HasPublished() const noexcept {
        std::lock_guard lock(m_Mutex);
        return m_HasPublished;
    }

    [[nodiscard]] bool Empty() const noexcept {
        std::lock_guard lock(m_Mutex);
        return m_Records.empty();
    }

    [[nodiscard]] bool IsFrozen() const noexcept {
        std::lock_guard lock(m_Mutex);
        return m_Frozen;
    }

private:
    struct Record {
        uint64_t Id = 0;
        uint64_t Generation = 0;
        std::shared_ptr<ManagedRegistration> Item;
    };

    mutable std::mutex m_Mutex;
    std::vector<Record> m_Records;
    uint64_t m_NextId = 1;
    uint64_t m_Generation = 1;
    bool m_Frozen = false;
    bool m_HasPublished = false;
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

    DataShareRequestControl(CallbackFn callback, CancelHostFn cancelHost) noexcept
        : m_Callback(std::move(callback)), m_CancelHost(std::move(cancelHost)) {}

    void BindReservation(OwnedRegistry *registry, uint64_t reservationId) noexcept {
        std::lock_guard lock(m_Mutex);
        m_Registry = registry;
        m_ReservationId = reservationId;
    }

    void ArmSelfHostReference() noexcept {
        std::lock_guard lock(m_Mutex);
        m_HostRef = shared_from_this();
    }

    void OnCallback(const char *key, const void *data, size_t size) noexcept {
        CallbackFn fn;
        {
            std::lock_guard lock(m_Mutex);
            m_CallbackSeen = true;
            if (m_Cancelled || m_Retired || !m_Callback)
                return;
            fn = m_Callback;
            m_InFlight.fetch_add(1, std::memory_order_acq_rel);
        }

        try {
            fn(key, data, size);
        } catch (...) {
        }

        const uint32_t remaining = m_InFlight.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (remaining == 0) {
            CallbackFn toDestroy;
            {
                std::lock_guard lock(m_Mutex);
                if (m_CleanupSeen || m_Cancelled || m_Retired)
                    toDestroy = std::move(m_Callback);
            }
        }
    }

    void OnCleanup() noexcept {
        OwnedRegistry *registry = nullptr;
        uint64_t reservationId = 0;
        std::shared_ptr<DataShareRequestControl> hostRef;
        CallbackFn toDestroy;
        {
            std::lock_guard lock(m_Mutex);
            m_CleanupSeen = true;
            m_Retired = true;
            registry = m_Registry;
            reservationId = m_ReservationId;
            hostRef = std::move(m_HostRef);
            if (m_InFlight.load(std::memory_order_acquire) == 0)
                toDestroy = std::move(m_Callback);
        }
        if (registry && reservationId != 0)
            registry->MarkReleased(reservationId);
    }

    [[nodiscard]] SubmitOutcome FinalizeSubmit(BML_DataShareRequest request) noexcept {
        OwnedRegistry *registry = nullptr;
        uint64_t reservationId = 0;
        std::shared_ptr<DataShareRequestControl> hostRef;
        CallbackFn toDestroy;
        SubmitOutcome outcome = SubmitOutcome::Rejected;

        {
            std::lock_guard lock(m_Mutex);
            if (request == BML_DATASHARE_INVALID_REQUEST) {
                if (m_CallbackSeen) {
                    outcome = SubmitOutcome::AlreadyCompleted;
                    m_Retired = true;
                    registry = m_Registry;
                    reservationId = m_ReservationId;
                    if (!m_CleanupSeen)
                        hostRef = std::move(m_HostRef);
                    if (m_InFlight.load(std::memory_order_acquire) == 0)
                        toDestroy = std::move(m_Callback);
                } else {
                    outcome = SubmitOutcome::Rejected;
                    m_Retired = true;
                    registry = m_Registry;
                    reservationId = m_ReservationId;
                    if (!m_CleanupSeen)
                        hostRef = std::move(m_HostRef);
                    if (m_InFlight.load(std::memory_order_acquire) == 0)
                        toDestroy = std::move(m_Callback);
                }
            } else {
                // Concurrent Set/Remove may have finished callback+cleanup before this return!
                // State transitions are strictly monotonic; never revert m_Retired back to active.
                m_HostRequestId = request;
                outcome = SubmitOutcome::Queued;
            }
        }

        if (registry && reservationId != 0 &&
            (outcome == SubmitOutcome::AlreadyCompleted || outcome == SubmitOutcome::Rejected)) {
            registry->MarkReleased(reservationId);
        }
        return outcome;
    }

    [[nodiscard]] int Cancel() noexcept { return Retire(); }

    [[nodiscard]] int Retire() noexcept override {
        BML_DataShareRequest request = BML_DATASHARE_INVALID_REQUEST;
        CancelHostFn cancelHost;
        {
            std::lock_guard lock(m_Mutex);
            if (m_CleanupSeen || m_Retired)
                return BML_OK;
            m_Cancelled = true;
            request = m_HostRequestId;
            cancelHost = m_CancelHost;
        }

        if (request != BML_DATASHARE_INVALID_REQUEST && cancelHost) {
            const int code = cancelHost(request);
            if (code == BML_OK || code == BML_ERROR_INVALID_HANDLE || code == BML_ERROR_NOT_FOUND)
                return BML_OK;
            return code;
        }
        return BML_OK;
    }

    [[nodiscard]] bool IsRetired() const noexcept override {
        std::lock_guard lock(m_Mutex);
        return m_Retired || m_CleanupSeen;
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
    mutable std::mutex m_Mutex;
    CallbackFn m_Callback;
    CancelHostFn m_CancelHost;
    OwnedRegistry *m_Registry = nullptr;
    uint64_t m_ReservationId = 0;
    BML_DataShareRequest m_HostRequestId = BML_DATASHARE_INVALID_REQUEST;
    std::shared_ptr<DataShareRequestControl> m_HostRef;
    std::atomic<uint32_t> m_InFlight{0};
    bool m_CallbackSeen = false;
    bool m_CleanupSeen = false;
    bool m_Cancelled = false;
    bool m_Retired = false;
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
        uint32_t InFlight = 0;
        bool Cancelled = false;
    };

    void Add(uint64_t id, Fn fn) {
        auto node = std::make_shared<Node>(Node{id, std::move(fn), 0, false});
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

    [[nodiscard]] bool Cancel(uint64_t id) noexcept {
        for (auto &node : m_Nodes) {
            if (!node || node->Id != id)
                continue;
            if (node->Cancelled)
                return false;
            node->Cancelled = true;
            if (node->InFlight == 0)
                node->Callback = {};
            if (m_DispatchDepth == 0)
                Compact();
            return true;
        }
        return false;
    }

    void Clear() noexcept {
        for (auto &node : m_Nodes) {
            if (!node)
                continue;
            node->Cancelled = true;
            if (node->InFlight == 0)
                node->Callback = {};
        }
        if (m_DispatchDepth == 0) {
            m_Nodes.clear();
            m_Empty.store(true, std::memory_order_release);
        }
    }

    [[nodiscard]] bool IsEmptyFast() const noexcept {
        return m_Empty.load(std::memory_order_acquire);
    }

    void Dispatch(Args... args) {
        if (IsEmptyFast())
            return;

        struct DepthGuard {
            EventChannel &Channel;
            ~DepthGuard() noexcept {
                if (--Channel.m_DispatchDepth == 0)
                    Channel.Compact();
            }
        };

        ++m_DispatchDepth;
        DepthGuard depthGuard{*this};

        const size_t limit = m_Nodes.size();
        for (size_t i = 0; i < limit; ++i) {
            std::shared_ptr<Node> node = m_Nodes[i];
            if (!node || node->Cancelled || !node->Callback)
                continue;

            struct InFlightGuard {
                std::shared_ptr<Node> N;
                explicit InFlightGuard(std::shared_ptr<Node> n) noexcept : N(std::move(n)) {
                    ++N->InFlight;
                }
                ~InFlightGuard() noexcept {
                    if (--N->InFlight == 0 && N->Cancelled)
                        N->Callback = {};
                }
            } inFlightGuard(node);

            node->Callback(args...);
        }
    }

private:
    void Compact() noexcept {
        std::erase_if(m_Nodes, [](const std::shared_ptr<Node> &node) {
            return !node || (node->Cancelled && node->InFlight == 0);
        });
        m_Empty.store(m_Nodes.empty(), std::memory_order_release);
    }

    std::vector<std::shared_ptr<Node>> m_Nodes;
    uint32_t m_DispatchDepth = 0;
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
        m_GameEvents[eventId].Add(id, std::forward<Fn>(fn));
        return id;
    }

    template <class Fn>
    [[nodiscard]] uint64_t AddAnyGameEvent(Fn &&fn) {
        const uint64_t id = m_NextId++;
        m_AnyGameEvent.Add(id, std::forward<Fn>(fn));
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
        m_Command.Add(id, std::forward<Fn>(fn));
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
                   m_GameEvents[ticket.GameEventIndex].Has(ticket.ListenerId);
        case EventChannelTag::AnyGameEvent:
            return m_AnyGameEvent.Has(ticket.ListenerId);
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
                   m_GameEvents[ticket.GameEventIndex].Cancel(ticket.ListenerId);
        case EventChannelTag::AnyGameEvent:
            return m_AnyGameEvent.Cancel(ticket.ListenerId);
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
        for (auto &channel : m_GameEvents)
            channel.Clear();
        m_AnyGameEvent.Clear();
        m_CheatChanged.Clear();
        m_LoadObject.Clear();
        m_LoadScript.Clear();
        m_Command.Clear();
        m_ConfigChanged.Clear();
        m_Physicalize.Clear();
        m_Unphysicalize.Clear();
    }

    void DispatchGameEvent(const Context &ctx, BML_GameEvent eventId) {
        if (eventId < BML::GameEventCount)
            m_GameEvents[eventId].Dispatch(ctx);
        m_AnyGameEvent.Dispatch(ctx, static_cast<BML::GameEvent>(eventId));
    }

    void DispatchCheatChanged(const Context &ctx, const CheatEvent &ev) {
        m_CheatChanged.Dispatch(ctx, ev);
    }

    void DispatchLoadObject(const Context &ctx, const LoadObjectEvent &ev) {
        m_LoadObject.Dispatch(ctx, ev);
    }

    void DispatchLoadScript(const Context &ctx, const LoadScriptEvent &ev) {
        m_LoadScript.Dispatch(ctx, ev);
    }

    void DispatchCommand(const Context &ctx, const CommandEvent &ev) {
        m_Command.Dispatch(ctx, ev);
    }

    void DispatchConfigChanged(const Context &ctx, const ConfigEvent &ev) {
        m_ConfigChanged.Dispatch(ctx, ev);
    }

    void DispatchPhysicalize(const Context &ctx, const PhysicalizeEvent &ev) {
        m_Physicalize.Dispatch(ctx, ev);
    }

    void DispatchUnphysicalize(const Context &ctx, const ObjectEvent &ev) {
        m_Unphysicalize.Dispatch(ctx, ev);
    }

private:
    uint64_t m_NextId = 1;
    std::array<EventChannel<const Context &>, BML::GameEventCount> m_GameEvents;
    EventChannel<const Context &, BML::GameEvent> m_AnyGameEvent;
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
        RetirementComplete = (code == BML_OK);
        if (RetirementComplete && UserUnloadSucceeded)
            State = SlotState::Retired;
        return code;
    }

    [[nodiscard]] bool CanDestroy() const noexcept {
        return RetirementComplete || !Owned.HasPublished();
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
            if (!found)
                return expectedGeneration != 0 ? BML_ERROR_INVALID_HANDLE : BML_ERROR_UNAVAILABLE;
            if (expectedGeneration != 0 && found->Generation != expectedGeneration)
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
        std::lock_guard lock(m_Mutex);
        for (const auto &entry : m_Entries) {
            if (entry.Handle != handle)
                continue;
            if (expectedGeneration != 0 && entry.Generation != expectedGeneration)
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

} // namespace BML::Mod::Detail

#endif // BML_DETAIL_MOD_RUNTIME_HPP
