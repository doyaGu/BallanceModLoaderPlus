#include "Loader/ModResourceRegistry.h"

#include "Api/HandleSequence.h"
#include "Loader/ModCallFrame.h"

#include <algorithm>
#include <utility>

namespace BML {
namespace {
std::atomic<uint64_t> g_NextContextHandle{UINT64_C(0x100000000)};
} // namespace

void ModResourceRegistry::DispatchLease::Release() noexcept {
    if (!m_Registry || !m_Token)
        return;
    ModResourceRegistry *registry = std::exchange(m_Registry, nullptr);
    const RegistrationToken token = std::exchange(m_Token, 0);
    // Decrement in-flight registration count BEFORE releasing the outer OwnerLease
    // so the owner stays pinned until retirement transitions cleanly.
    registry->LeaveDispatch(token);
    m_OwnerLease.Release();
}

ModResourceRegistry::~ModResourceRegistry() {
    ClearForShutdown();
}

int ModResourceRegistry::IssueOwner(std::string ownerId, ModRecord *mod, void *moduleHandle,
                                    uint64_t generation, OwnerKind kind,
                                    BML_ModContextHandle &outHandle,
                                    OwnerAdmission initialAdmission) noexcept {
    outHandle = 0;
    if (ownerId.empty())
        return BML_ERROR_INVALID_PARAMETER;
    if (kind == OwnerKind::SystemBml && mod != nullptr)
        return BML_ERROR_INVALID_PARAMETER;
    if (kind != OwnerKind::SystemBml && !mod)
        return BML_ERROR_INVALID_PARAMETER;
    if (initialAdmission != OwnerAdmission::Active &&
        initialAdmission != OwnerAdmission::Staging) {
        return BML_ERROR_INVALID_PARAMETER;
    }

    const uint64_t handle = BML::Api::NextHandle(g_NextContextHandle);
    if (!handle)
        return BML_ERROR_OUT_OF_MEMORY;

    try {
        auto entry = std::make_shared<OwnerEntry>();
        entry->Handle = handle;
        entry->OwnerId = std::move(ownerId);
        entry->Mod = mod;
        entry->ModuleHandle = moduleHandle;
        entry->Generation = generation;
        entry->Kind = kind;
        entry->Admission.store(initialAdmission, std::memory_order_relaxed);

        std::lock_guard lock(m_Mutex);
        if (m_Abandoned)
            return BML_ERROR_FROZEN;
        m_Owners.emplace(handle, entry);
        auto &byId = m_OwnersById[entry->OwnerId];
        byId.erase(
            std::remove_if(byId.begin(), byId.end(),
                           [](const std::shared_ptr<OwnerEntry> &item) {
                               return !item ||
                                      item->Admission.load(std::memory_order_acquire) ==
                                          OwnerAdmission::Retired;
                           }),
            byId.end());
        byId.push_back(entry);
        outHandle = handle;
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

bool ModResourceRegistry::PublishOwner(BML_ModContextHandle handle) noexcept {
    if (!handle)
        return false;
    std::lock_guard lock(m_Mutex);
    const auto found = m_Owners.find(handle);
    if (found == m_Owners.end() || !found->second)
        return false;
    OwnerAdmission expected = OwnerAdmission::Staging;
    if (found->second->Admission.compare_exchange_strong(
            expected, OwnerAdmission::Active, std::memory_order_acq_rel)) {
        return true;
    }
    return expected == OwnerAdmission::Active;
}

bool ModResourceRegistry::IsOwnerPublished(BML_ModContextHandle handle) const noexcept {
    if (!handle)
        return false;
    std::lock_guard lock(m_Mutex);
    const auto found = m_Owners.find(handle);
    return found != m_Owners.end() && found->second && found->second->IsPublished();
}

int ModResourceRegistry::TryAcquireOwnerLease(BML_ModContextHandle handle, bool allowFrozen,
                                              OwnerLease &outLease) const noexcept {
    outLease.Release();
    if (!handle)
        return BML_ERROR_INVALID_HANDLE;

    std::lock_guard lock(m_Mutex);
    const auto found = m_Owners.find(handle);
    if (found == m_Owners.end() || !found->second)
        return BML_ERROR_INVALID_HANDLE;

    const auto &entry = found->second;
    const OwnerAdmission admission = entry->Admission.load(std::memory_order_acquire);
    if (admission == OwnerAdmission::Retired)
        return BML_ERROR_INVALID_HANDLE;
    if (!allowFrozen && admission != OwnerAdmission::Active && admission != OwnerAdmission::Staging)
        return BML_ERROR_FROZEN;
    if (!entry->TryPinHotLease(allowFrozen, /*allowStaging=*/true))
        return BML_ERROR_FROZEN;
    outLease = OwnerLease(entry);
    return BML_OK;
}

int ModResourceRegistry::TryRetireMod(ModRecord *mod) noexcept {
    if (!mod)
        return BML_OK;
    std::vector<BML_ModContextHandle> handles;
    try {
        std::lock_guard lock(m_Mutex);
        for (const auto &[handle, entry] : m_Owners) {
            if (entry && entry->Mod == mod &&
                entry->Admission.load(std::memory_order_acquire) != OwnerAdmission::Retired) {
                handles.push_back(handle);
            }
        }
    } catch (...) {
        return BML_ERROR_OUT_OF_MEMORY;
    }
    int worst = BML_OK;
    for (BML_ModContextHandle handle : handles) {
        const int status = TryRetireOwner(handle);
        if (status != BML_OK)
            worst = status;
    }
    return worst;
}

int ModResourceRegistry::TryAcquireOwnerLeaseById(const std::string &ownerId, bool allowFrozen,
                                                  OwnerLease &outLease) const noexcept {
    outLease.Release();
    if (ownerId.empty())
        return BML_ERROR_INVALID_PARAMETER;

    std::lock_guard lock(m_Mutex);
    const auto found = m_OwnersById.find(ownerId);
    if (found == m_OwnersById.end())
        return BML_ERROR_NOT_FOUND;

    bool sawFrozen = false;
    for (auto it = found->second.rbegin(); it != found->second.rend(); ++it) {
        const auto &entry = *it;
        if (!entry)
            continue;
        const OwnerAdmission admission = entry->Admission.load(std::memory_order_acquire);
        if (admission == OwnerAdmission::Retired || admission == OwnerAdmission::Staging)
            continue;
        if (admission != OwnerAdmission::Active) {
            sawFrozen = true;
            if (!allowFrozen)
                continue;
        }
        if (entry->TryPinHotLease(allowFrozen, /*allowStaging=*/false)) {
            outLease = OwnerLease(entry);
            return BML_OK;
        }
    }
    return sawFrozen ? BML_ERROR_FROZEN : BML_ERROR_NOT_FOUND;
}

ModRecord *ModResourceRegistry::FindActiveMod(BML_ModContextHandle handle) const noexcept {
    if (!handle)
        return nullptr;
    std::lock_guard lock(m_Mutex);
    const auto found = m_Owners.find(handle);
    if (found == m_Owners.end() || !found->second)
        return nullptr;
    const OwnerAdmission admission = found->second->Admission.load(std::memory_order_acquire);
    if (admission == OwnerAdmission::Retired)
        return nullptr;
    return found->second->Mod;
}

void ModResourceRegistry::FreezeOwner(BML_ModContextHandle handle) noexcept {
    if (!handle)
        return;
    std::lock_guard lock(m_Mutex);
    const auto found = m_Owners.find(handle);
    if (found == m_Owners.end() || !found->second)
        return;
    OwnerAdmission current = found->second->Admission.load(std::memory_order_acquire);
    while (current == OwnerAdmission::Active || current == OwnerAdmission::Staging) {
        if (found->second->Admission.compare_exchange_weak(
                current, OwnerAdmission::Frozen, std::memory_order_acq_rel)) {
            break;
        }
    }
}

void ModResourceRegistry::FreezeOwnerById(const std::string &ownerId) noexcept {
    if (ownerId.empty())
        return;
    std::lock_guard lock(m_Mutex);
    const auto found = m_OwnersById.find(ownerId);
    if (found == m_OwnersById.end())
        return;
    for (const auto &entry : found->second) {
        if (!entry)
            continue;
        OwnerAdmission current = entry->Admission.load(std::memory_order_acquire);
        while (current == OwnerAdmission::Active || current == OwnerAdmission::Staging) {
            if (entry->Admission.compare_exchange_weak(
                    current, OwnerAdmission::Frozen, std::memory_order_acq_rel)) {
                break;
            }
        }
    }
}

bool ModResourceRegistry::HasActiveLeases(BML_ModContextHandle handle) const noexcept {
    if (!handle)
        return false;
    std::lock_guard lock(m_Mutex);
    const auto found = m_Owners.find(handle);
    if (found == m_Owners.end() || !found->second)
        return false;
    return found->second->ActiveLeases.load(std::memory_order_acquire) != 0;
}

bool ModResourceRegistry::HasActiveLeasesById(const std::string &ownerId) const noexcept {
    if (ownerId.empty())
        return false;
    std::lock_guard lock(m_Mutex);
    const auto found = m_OwnersById.find(ownerId);
    if (found == m_OwnersById.end())
        return false;
    for (const auto &entry : found->second) {
        if (entry && entry->Admission.load(std::memory_order_acquire) != OwnerAdmission::Retired &&
            entry->ActiveLeases.load(std::memory_order_acquire) != 0)
            return true;
    }
    return false;
}

int ModResourceRegistry::RetireOwnerRegistrations(BML_ModContextHandle owner) noexcept {
    if (!owner)
        return BML_ERROR_INVALID_HANDLE;

    bool busy = false;
    std::lock_guard lock(m_Mutex);
    for (auto it = m_Registrations.begin(); it != m_Registrations.end();) {
        auto &reg = it->second;
        if (!reg.Owner || reg.Owner->Handle != owner) {
            ++it;
            continue;
        }
        if (reg.State == RegState::Active)
            reg.State = RegState::Retiring;
        if (reg.State == RegState::Retiring && reg.InFlight == 0 && reg.QueuedRefs == 0) {
            reg.State = RegState::Released;
            QueueReleaseLocked(reg, m_PendingReleases);
            it = m_Registrations.erase(it);
        } else {
            if (reg.State == RegState::Retiring)
                busy = true;
            ++it;
        }
    }
    return busy ? BML_ERROR_BUSY : BML_OK;
}

int ModResourceRegistry::TryRetireOwner(BML_ModContextHandle handle) noexcept {
    if (!handle)
        return BML_ERROR_INVALID_HANDLE;

    FreezeOwner(handle);
    const int regStatus = RetireOwnerRegistrations(handle);
    if (regStatus != BML_OK)
        return regStatus;

    std::lock_guard lock(m_Mutex);
    const auto found = m_Owners.find(handle);
    if (found == m_Owners.end() || !found->second)
        return BML_ERROR_INVALID_HANDLE;

    const std::shared_ptr<OwnerEntry> pinnedEntry = found->second;
    for (const auto &[token, reg] : m_Registrations) {
        (void)token;
        if (reg.Owner == pinnedEntry)
            return BML_ERROR_BUSY;
    }
    for (const auto &pending : m_PendingReleases) {
        if (pending.Lease.Entry() == pinnedEntry.get())
            return BML_ERROR_BUSY;
    }

    // seq_cst handshake against OwnerEntry::TryPinHotLease().
    const OwnerAdmission prev = pinnedEntry->Admission.exchange(
        OwnerAdmission::Retired, std::memory_order_seq_cst);
    if (pinnedEntry->ActiveLeases.load(std::memory_order_seq_cst) != 0) {
        if (prev != OwnerAdmission::Retired)
            pinnedEntry->Admission.store(OwnerAdmission::Frozen, std::memory_order_release);
        return BML_ERROR_BUSY;
    }

    m_Owners.erase(found);
    if (const auto byId = m_OwnersById.find(pinnedEntry->OwnerId); byId != m_OwnersById.end()) {
        auto &vec = byId->second;
        vec.erase(std::remove_if(vec.begin(), vec.end(),
                                 [&](const std::shared_ptr<OwnerEntry> &item) {
                                     return !item || item->Handle == handle ||
                                            item->Admission.load(std::memory_order_acquire) ==
                                                OwnerAdmission::Retired;
                                 }),
                  vec.end());
        if (vec.empty())
            m_OwnersById.erase(byId);
    }
    return BML_OK;
}

int ModResourceRegistry::Register(BML_ModContextHandle owner,
                                  FinalReleaseFn finalRelease,
                                  RegistrationToken &outToken) noexcept {
    outToken = 0;
    if (!owner)
        return BML_ERROR_INVALID_HANDLE;

    OwnerLease ownerLease;
    const int leaseStatus = TryAcquireOwnerLease(owner, false, ownerLease);
    if (leaseStatus != BML_OK)
        return leaseStatus;

    const RegistrationToken token = BML::Api::NextHandle(m_NextRegistrationToken);
    if (!token)
        return BML_ERROR_OUT_OF_MEMORY;

    try {
        std::lock_guard lock(m_Mutex);
        if (m_Abandoned)
            return BML_ERROR_FROZEN;
        const auto ownerIt = m_Owners.find(owner);
        const OwnerAdmission admission =
            (ownerIt != m_Owners.end() && ownerIt->second)
                ? ownerIt->second->Admission.load(std::memory_order_acquire)
                : OwnerAdmission::Retired;
        if (admission != OwnerAdmission::Active && admission != OwnerAdmission::Staging)
            return BML_ERROR_FROZEN;

        RegistrationEntry entry;
        entry.Token = token;
        entry.Owner = ownerLease.SharedEntry();
        entry.State = RegState::Active;
        if (finalRelease) {
            entry.FinalRelease = std::move(finalRelease);
            entry.ReleaseSlot.emplace_back();
        }
        m_Registrations.emplace(token, std::move(entry));
        outToken = token;
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

bool ModResourceRegistry::TryEnterDispatch(RegistrationToken token,
                                           DispatchLease &outLease) noexcept {
    outLease.Release();
    if (!token)
        return false;

    std::lock_guard lock(m_Mutex);
    const auto found = m_Registrations.find(token);
    if (found == m_Registrations.end())
        return false;

    auto &reg = found->second;
    if (reg.State != RegState::Active || !reg.Owner)
        return false;
    if (!reg.Owner->TryPinHotLease(false))
        return false;

    ++reg.InFlight;
    outLease = DispatchLease(this, token, reg.Owner);
    return true;
}

void ModResourceRegistry::LeaveDispatch(RegistrationToken token) noexcept {
    if (!token)
        return;
    std::lock_guard lock(m_Mutex);
    const auto found = m_Registrations.find(token);
    if (found == m_Registrations.end())
        return;

    auto &reg = found->second;
    if (reg.InFlight > 0)
        --reg.InFlight;
    if (reg.State == RegState::Retiring && reg.InFlight == 0 && reg.QueuedRefs == 0)
        MoveReadyToPendingLocked(token, m_PendingReleases);
}

bool ModResourceRegistry::TryAcquireQueuedRef(RegistrationToken token) noexcept {
    if (!token)
        return false;
    std::lock_guard lock(m_Mutex);
    const auto found = m_Registrations.find(token);
    if (found == m_Registrations.end())
        return false;
    auto &reg = found->second;
    const OwnerAdmission admission =
        reg.Owner ? reg.Owner->Admission.load(std::memory_order_acquire) : OwnerAdmission::Retired;
    if (reg.State != RegState::Active ||
        (admission != OwnerAdmission::Active && admission != OwnerAdmission::Staging)) {
        return false;
    }
    ++reg.QueuedRefs;
    return true;
}

void ModResourceRegistry::ReleaseQueuedRef(RegistrationToken token) noexcept {
    if (!token)
        return;
    std::lock_guard lock(m_Mutex);
    const auto found = m_Registrations.find(token);
    if (found == m_Registrations.end())
        return;
    auto &reg = found->second;
    if (reg.QueuedRefs > 0)
        --reg.QueuedRefs;
    if (reg.State == RegState::Retiring && reg.InFlight == 0 && reg.QueuedRefs == 0)
        MoveReadyToPendingLocked(token, m_PendingReleases);
}

int ModResourceRegistry::LogicalCancel(RegistrationToken token,
                                       BML_ModContextHandle expectedOwner) noexcept {
    if (!token)
        return BML_ERROR_INVALID_HANDLE;

    std::lock_guard lock(m_Mutex);
    const auto found = m_Registrations.find(token);
    if (found == m_Registrations.end())
        return BML_ERROR_INVALID_HANDLE;

    auto &reg = found->second;
    if (expectedOwner != 0 && (!reg.Owner || reg.Owner->Handle != expectedOwner))
        return BML_ERROR_ACCESS_DENIED;
    if (reg.State != RegState::Active)
        return BML_ERROR_INVALID_HANDLE;

    reg.State = RegState::Retiring;
    if (reg.InFlight == 0 && reg.QueuedRefs == 0)
        MoveReadyToPendingLocked(token, m_PendingReleases);
    return BML_OK;
}

void ModResourceRegistry::QueueReleaseLocked(RegistrationEntry &reg,
                                               std::list<PendingRelease> &target) noexcept {
    if (!reg.FinalRelease || reg.ReleaseSlot.empty()) {
        reg.FinalRelease = {};
        reg.ReleaseSlot.clear();
        return;
    }
    OwnerLease lease;
    if (reg.Owner && reg.Owner->TryPinHotLease(true, /*allowStaging=*/true))
        lease = OwnerLease(std::move(reg.Owner));
    auto &node = reg.ReleaseSlot.front();
    node.Lease = std::move(lease);
    node.FinalRelease = std::move(reg.FinalRelease);
    target.splice(target.end(), reg.ReleaseSlot);
}

void ModResourceRegistry::MoveReadyToPendingLocked(RegistrationToken token,
                                                   std::list<PendingRelease> &pending) noexcept {
    const auto found = m_Registrations.find(token);
    if (found == m_Registrations.end())
        return;
    auto &reg = found->second;
    if (reg.State != RegState::Retiring || reg.InFlight != 0 || reg.QueuedRefs != 0)
        return;
    reg.State = RegState::Released;
    QueueReleaseLocked(reg, pending);
    m_Registrations.erase(found);
}

size_t ModResourceRegistry::PumpFinalReleases() noexcept {
    size_t executed = 0;
    for (;;) {
        std::list<PendingRelease> batch;
        {
            std::lock_guard lock(m_Mutex);
            if (m_Abandoned || m_PendingReleases.empty())
                break;
            batch.splice(batch.end(), m_PendingReleases);
        }

        for (auto it = batch.begin(); it != batch.end(); ++it) {
            {
                std::lock_guard lock(m_Mutex);
                if (m_Abandoned) {
                    m_AbandonedReleases.splice(m_AbandonedReleases.end(), batch, it, batch.end());
                    return executed;
                }
            }

            auto &item = *it;
            if (item.Lease && item.FinalRelease) {
                try {
                    auto call = m_CallFrame ? m_CallFrame->EnterOrdinaryCallback()
                                            : ModCallFrame::CallScope{};
                    item.FinalRelease();
                } catch (...) {
                }
                ++executed;
            }
            item.Lease.Release();
        }
    }
    return executed;
}

size_t ModResourceRegistry::PendingReleaseCount() const noexcept {
    std::lock_guard lock(m_Mutex);
    return m_PendingReleases.size();
}

void ModResourceRegistry::AbandonAll() noexcept {
    std::lock_guard lock(m_Mutex);
    m_Abandoned = true;
    for (const auto &[handle, entry] : m_Owners) {
        (void)handle;
        if (entry)
            entry->Admission.store(OwnerAdmission::Frozen, std::memory_order_release);
    }
    for (auto &[token, reg] : m_Registrations) {
        (void)token;
        if (reg.State == RegState::Active)
            reg.State = RegState::Retiring;
        // Quarantine unexecuted foreign release closures rather than invoking them on torn-down state.
        QueueReleaseLocked(reg, m_AbandonedReleases);
    }
    m_AbandonedReleases.splice(m_AbandonedReleases.end(), m_PendingReleases);
}

void ModResourceRegistry::ClearForShutdown() noexcept {
    std::list<PendingRelease> drained;
    {
        std::lock_guard lock(m_Mutex);
        if (!m_Abandoned) {
            for (auto &[token, reg] : m_Registrations) {
                (void)token;
                QueueReleaseLocked(reg, drained);
            }
            m_Registrations.clear();
            drained.splice(drained.end(), m_PendingReleases);
        }
    }

    for (auto &item : drained) {
        if (item.Lease && item.FinalRelease) {
            try {
                auto call = m_CallFrame ? m_CallFrame->EnterOrdinaryCallback()
                                        : ModCallFrame::CallScope{};
                item.FinalRelease();
            } catch (...) {
            }
        }
        item.Lease.Release();
    }

    std::lock_guard lock(m_Mutex);
    for (const auto &[handle, entry] : m_Owners) {
        (void)handle;
        if (entry)
            entry->Admission.store(OwnerAdmission::Retired, std::memory_order_release);
    }
    m_Owners.clear();
    m_OwnersById.clear();
}

} // namespace BML
