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
#include <type_traits>
#include <utility>
#include <vector>

namespace BML::Mod::Detail {

template <class Fn>
[[nodiscard]] bool IsNonNullCallable(const Fn &fn) {
    using Type = std::remove_cvref_t<Fn>;
    if constexpr (std::is_pointer_v<Type> || std::is_member_pointer_v<Type>)
        return fn != nullptr;
    else if constexpr (requires { fn.operator bool(); })
        return static_cast<bool>(fn);
    else
        return true;
}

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

    [[nodiscard]] static int ReserveInState(State &state, std::shared_ptr<ManagedRegistration> item,
                                            uint64_t &outId, uint64_t &outGen) noexcept {
        if (!item)
            return BML_ERROR_INVALID_PARAMETER;
        try {
            std::lock_guard lock(state.Mutex);
            if (state.Frozen)
                return BML_ERROR_FROZEN;
            const uint64_t id = state.NextId++;
            const uint64_t gen = state.Generation;
            state.Records.push_back(Record{id, gen, 0, std::move(item)});
            state.HasPublished = true;
            outId = id;
            outGen = gen;
            return BML_OK;
        } catch (const std::bad_alloc &) {
            return BML_ERROR_OUT_OF_MEMORY;
        } catch (...) {
            return BML_ERROR_FAIL;
        }
    }

    [[nodiscard]] int Reserve(std::shared_ptr<ManagedRegistration> item, uint64_t &outId,
                              uint64_t &outGen) noexcept {
        return ReserveInState(*m_State, std::move(item), outId, outGen);
    }

    void MarkReleased(uint64_t id) noexcept { MarkReleasedState(*m_State, id); }

    void AbortReservation(uint64_t id) noexcept { MarkReleased(id); }

    [[nodiscard]] static std::shared_ptr<ManagedRegistration> FindInState(State &state, uint64_t id,
                                                                          uint64_t gen) noexcept {
        if (id == 0 || gen == 0)
            return {};
        std::lock_guard lock(state.Mutex);
        for (const auto &record : state.Records) {
            if (record.Id == id && record.Generation == gen)
                return record.Item;
        }
        return {};
    }

    [[nodiscard]] std::shared_ptr<ManagedRegistration> Find(uint64_t id,
                                                            uint64_t gen) const noexcept {
        return FindInState(*m_State, id, gen);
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

struct BML_DETAIL_MODULE_LOCAL ModSlotBase {
    BML_ModContextHandle Handle = 0;
    uint64_t Generation = 0;
    std::string OwnerId;
    SlotState State = SlotState::Creating;
    bool UserUnloadSucceeded = false;
    bool RetirementComplete = false;
    OwnedRegistry Owned;

    ModSlotBase() = default;
    ModSlotBase(const ModSlotBase &) = delete;
    ModSlotBase &operator=(const ModSlotBase &) = delete;

    ~ModSlotBase() noexcept {
        // Precondition (v3 §3.2): Destroy is only entered after RetirementComplete == true or when
        // no executable host registrations were published.
        Owned.Freeze();
    }

    [[nodiscard]] int RetireAll() noexcept {
        State = SlotState::Retiring;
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
            m_Entries.push_back(Entry{handle, gen, std::this_thread::get_id(), slot,
                                      slot->Owned.WeakState().lock()});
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

    [[nodiscard]] int FindOwnedStateAnyThread(
        BML_ModContextHandle handle, uint64_t expectedGeneration,
        std::shared_ptr<OwnedRegistry::State> &out) const noexcept {
        out.reset();
        if (expectedGeneration == 0)
            return BML_ERROR_UNAVAILABLE;
        std::lock_guard lock(m_Mutex);
        for (const auto &entry : m_Entries) {
            if (entry.Handle != handle)
                continue;
            if (entry.Generation != expectedGeneration)
                return BML_ERROR_INVALID_HANDLE;
            out = entry.OwnedState;
            return out ? BML_OK : BML_ERROR_INVALID_HANDLE;
        }
        return BML_ERROR_INVALID_HANDLE;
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
        std::shared_ptr<OwnedRegistry::State> OwnedState;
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

    template <class Control>
    [[nodiscard]] int WithControlAnyThread(std::shared_ptr<Control> &out) const noexcept {
        out.reset();
        if (IsEmpty())
            return BML_ERROR_INVALID_HANDLE;
        std::shared_ptr<OwnedRegistry::State> state;
        const int status = ModSlotMap::Instance().FindOwnedStateAnyThread(
            SlotHandle, SlotGeneration, state);
        if (status != BML_OK)
            return status;
        auto item = OwnedRegistry::FindInState(*state, RegistrationId, RegistrationGeneration);
        if (!item)
            return BML_ERROR_INVALID_HANDLE;
        out = std::static_pointer_cast<Control>(std::move(item));
        return out ? BML_OK : BML_ERROR_INVALID_HANDLE;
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
        BindReservationState(
            registry ? registry->WeakState() : std::weak_ptr<OwnedRegistry::State>{},
            reservationId);
    }

    void BindReservationState(std::weak_ptr<OwnedRegistry::State> registryState,
                              uint64_t reservationId) noexcept {
        std::lock_guard lock(m_Mutex);
        m_RegistryState = std::move(registryState);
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

    void MarkCompletedWithHostOwnedRelease() noexcept { MarkRejectedWithHostOwnedRelease(); }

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
