#ifndef BML_LOADER_MOD_RESOURCE_REGISTRY_H
#define BML_LOADER_MOD_RESOURCE_REGISTRY_H

#include <atomic>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "BML/Mod.h"

class ModRecord;

namespace BML {

class ModCallFrame;

enum class OwnerAdmission : uint8_t {
    Active = 0,
    Frozen = 1,
    Retired = 2,
    Staging = 3,
};

enum class OwnerKind : uint8_t {
    Native = 0,
    Script = 1,
    SystemBml = 2,
};

// Coordinates per-activation BML_ModContextHandle capabilities, non-blocking
// execution leases, and unified Active -> Retiring -> Released registration
// retirement tickets with deferred out-of-lock final release on the game thread.
class ModResourceRegistry {
public:
    using RegistrationToken = uint64_t;
    using FinalReleaseFn = std::function<void()>;

    struct OwnerEntry {
        BML_ModContextHandle Handle = 0;
        std::string OwnerId;
        ModRecord *Mod = nullptr;
        void *ModuleHandle = nullptr;
        uint64_t Generation = 0;
        OwnerKind Kind = OwnerKind::Native;
        std::atomic<OwnerAdmission> Admission{OwnerAdmission::Active};
        std::atomic<uint32_t> ActiveLeases{0};

        [[nodiscard]] bool IsPublished() const noexcept {
            return Admission.load(std::memory_order_acquire) == OwnerAdmission::Active;
        }

        // Lock-free hot-path lease check (seq_cst Dekker handshake with TryRetireOwner).
        [[nodiscard]] bool TryPinHotLease(bool allowFrozen = false,
                                          bool allowStaging = false) noexcept {
            ActiveLeases.fetch_add(1, std::memory_order_seq_cst);
            const OwnerAdmission current = Admission.load(std::memory_order_seq_cst);
            const bool allowed = (current == OwnerAdmission::Active) ||
                                 (allowStaging && current == OwnerAdmission::Staging) ||
                                 (allowFrozen && current == OwnerAdmission::Frozen);
            if (!allowed) {
                ActiveLeases.fetch_sub(1, std::memory_order_release);
                return false;
            }
            return true;
        }

        void UnpinHotLease() noexcept {
            ActiveLeases.fetch_sub(1, std::memory_order_release);
        }
    };

    class OwnerLease {
    public:
        OwnerLease() noexcept = default;
        explicit OwnerLease(std::shared_ptr<OwnerEntry> entry) noexcept
            : m_Entry(std::move(entry)) {}

        OwnerLease(const OwnerLease &) = delete;
        OwnerLease &operator=(const OwnerLease &) = delete;

        OwnerLease(OwnerLease &&other) noexcept = default;
        OwnerLease &operator=(OwnerLease &&other) noexcept {
            if (this != &other) {
                Release();
                m_Entry = std::move(other.m_Entry);
            }
            return *this;
        }

        ~OwnerLease() { Release(); }

        [[nodiscard]] explicit operator bool() const noexcept { return m_Entry != nullptr; }
        [[nodiscard]] const OwnerEntry *Entry() const noexcept { return m_Entry.get(); }
        [[nodiscard]] std::shared_ptr<OwnerEntry> SharedEntry() const noexcept { return m_Entry; }

        [[nodiscard]] BML_ModContextHandle Handle() const noexcept {
            return m_Entry ? m_Entry->Handle : 0;
        }
        [[nodiscard]] const std::string &OwnerId() const noexcept {
            static const std::string kEmpty;
            return m_Entry ? m_Entry->OwnerId : kEmpty;
        }
        [[nodiscard]] ModRecord *Mod() const noexcept { return m_Entry ? m_Entry->Mod : nullptr; }
        [[nodiscard]] void *ModuleHandle() const noexcept {
            return m_Entry ? m_Entry->ModuleHandle : nullptr;
        }
        [[nodiscard]] OwnerKind Kind() const noexcept {
            return m_Entry ? m_Entry->Kind : OwnerKind::Native;
        }
        [[nodiscard]] bool IsFrozen() const noexcept {
            if (!m_Entry)
                return false;
            const OwnerAdmission admission = m_Entry->Admission.load(std::memory_order_acquire);
            return admission == OwnerAdmission::Frozen || admission == OwnerAdmission::Retired;
        }
        [[nodiscard]] bool IsStaging() const noexcept {
            return m_Entry &&
                   m_Entry->Admission.load(std::memory_order_acquire) == OwnerAdmission::Staging;
        }

        void Release() noexcept {
            if (m_Entry) {
                m_Entry->UnpinHotLease();
                m_Entry.reset();
            }
        }

    private:
        std::shared_ptr<OwnerEntry> m_Entry;
    };

    class DispatchLease {
    public:
        DispatchLease() noexcept = default;

        DispatchLease(const DispatchLease &) = delete;
        DispatchLease &operator=(const DispatchLease &) = delete;

        DispatchLease(DispatchLease &&other) noexcept
            : m_Registry(std::exchange(other.m_Registry, nullptr)),
              m_Token(std::exchange(other.m_Token, 0)),
              m_OwnerLease(std::move(other.m_OwnerLease)) {}

        DispatchLease &operator=(DispatchLease &&other) noexcept {
            if (this != &other) {
                Release();
                m_Registry = std::exchange(other.m_Registry, nullptr);
                m_Token = std::exchange(other.m_Token, 0);
                m_OwnerLease = std::move(other.m_OwnerLease);
            }
            return *this;
        }

        ~DispatchLease() { Release(); }

        [[nodiscard]] explicit operator bool() const noexcept {
            return m_Registry != nullptr && m_Token != 0;
        }
        [[nodiscard]] BML_ModContextHandle OwnerHandle() const noexcept {
            return m_OwnerLease.Handle();
        }
        [[nodiscard]] const std::string &OwnerId() const noexcept {
            return m_OwnerLease.OwnerId();
        }

        void Release() noexcept;

    private:
        friend class ModResourceRegistry;
        DispatchLease(ModResourceRegistry *registry, RegistrationToken token,
                      std::shared_ptr<OwnerEntry> owner) noexcept
            : m_Registry(registry), m_Token(token), m_OwnerLease(std::move(owner)) {}

        ModResourceRegistry *m_Registry = nullptr;
        RegistrationToken m_Token = 0;
        OwnerLease m_OwnerLease;
    };

    explicit ModResourceRegistry(ModCallFrame *callFrame = nullptr) noexcept
        : m_CallFrame(callFrame) {}
    ~ModResourceRegistry();

    ModResourceRegistry(const ModResourceRegistry &) = delete;
    ModResourceRegistry &operator=(const ModResourceRegistry &) = delete;

    // Issues a unique monotonic capability handle for one activation/generation.
    [[nodiscard]] int IssueOwner(std::string ownerId, ModRecord *mod, void *moduleHandle,
                                 uint64_t generation, OwnerKind kind,
                                 BML_ModContextHandle &outHandle,
                                 OwnerAdmission initialAdmission = OwnerAdmission::Active) noexcept;

    [[nodiscard]] bool PublishOwner(BML_ModContextHandle handle) noexcept;
    [[nodiscard]] bool IsOwnerPublished(BML_ModContextHandle handle) const noexcept;

    // Resolves a handle and pins a non-blocking OwnerLease while returning status.
    [[nodiscard]] int TryAcquireOwnerLease(BML_ModContextHandle handle, bool allowFrozen,
                                           OwnerLease &outLease) const noexcept;
    [[nodiscard]] int TryAcquireOwnerLeaseById(const std::string &ownerId, bool allowFrozen,
                                               OwnerLease &outLease) const noexcept;

    // Convenience non-pinning lookup used while callers still rely on ModRecord*.
    [[nodiscard]] ModRecord *FindActiveMod(BML_ModContextHandle handle) const noexcept;

    void FreezeOwner(BML_ModContextHandle handle) noexcept;
    void FreezeOwnerById(const std::string &ownerId) noexcept;
    [[nodiscard]] bool HasActiveLeases(BML_ModContextHandle handle) const noexcept;
    [[nodiscard]] bool HasActiveLeasesById(const std::string &ownerId) const noexcept;

    // Marks registrations Retiring and returns BML_OK iff all registrations and
    // active owner leases have drained; returns BML_ERROR_BUSY otherwise.
    [[nodiscard]] int TryRetireOwner(BML_ModContextHandle handle) noexcept;
    [[nodiscard]] int TryRetireMod(ModRecord *mod) noexcept;

    // Registers a managed resource bound to owner's activation capability.
    [[nodiscard]] int Register(BML_ModContextHandle owner,
                               FinalReleaseFn finalRelease,
                               RegistrationToken &outToken) noexcept;

    [[nodiscard]] bool TryEnterDispatch(RegistrationToken token,
                                        DispatchLease &outLease) noexcept;
    [[nodiscard]] bool TryAcquireQueuedRef(RegistrationToken token) noexcept;
    void ReleaseQueuedRef(RegistrationToken token) noexcept;

    // Closes admission immediately without blocking. If expectedOwner != 0,
    // verifies ownership (BML_ERROR_ACCESS_DENIED on mismatch).
    [[nodiscard]] int LogicalCancel(RegistrationToken token,
                                    BML_ModContextHandle expectedOwner = 0) noexcept;

    [[nodiscard]] int RetireOwnerRegistrations(BML_ModContextHandle owner) noexcept;

    // Executes queued FinalRelease callbacks on the game thread outside locks.
    size_t PumpFinalReleases() noexcept;
    [[nodiscard]] size_t PendingReleaseCount() const noexcept;

    void AbandonAll() noexcept;
    void ClearForShutdown() noexcept;

private:
    enum class RegState : uint8_t {
        Active = 0,
        Retiring = 1,
        Released = 2,
    };

    struct PendingRelease {
        OwnerLease Lease;
        FinalReleaseFn FinalRelease;
    };

    struct RegistrationEntry {
        RegistrationToken Token = 0;
        std::shared_ptr<OwnerEntry> Owner;
        RegState State = RegState::Active;
        uint32_t InFlight = 0;
        uint32_t QueuedRefs = 0;
        FinalReleaseFn FinalRelease;
        std::list<PendingRelease> ReleaseSlot;
    };

    void LeaveDispatch(RegistrationToken token) noexcept;
    void QueueReleaseLocked(RegistrationEntry &reg,
                            std::list<PendingRelease> &target) noexcept;
    void MoveReadyToPendingLocked(RegistrationToken token,
                                  std::list<PendingRelease> &pending) noexcept;

    mutable std::mutex m_Mutex;
    ModCallFrame *const m_CallFrame;
    std::atomic<uint64_t> m_NextRegistrationToken{1};
    std::unordered_map<BML_ModContextHandle, std::shared_ptr<OwnerEntry>> m_Owners;
    std::unordered_map<std::string, std::vector<std::shared_ptr<OwnerEntry>>> m_OwnersById;
    std::unordered_map<RegistrationToken, RegistrationEntry> m_Registrations;
    std::list<PendingRelease> m_PendingReleases;
    std::list<PendingRelease> m_AbandonedReleases;
    bool m_Abandoned = false;
};

} // namespace BML

#endif // BML_LOADER_MOD_RESOURCE_REGISTRY_H
