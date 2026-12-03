#include "Api/EventRegistry.h"

#include <algorithm>
#include <new>
#include <utility>

namespace BML::Api {

const char *EventFamilyName(EventFamily family) noexcept {
    switch (family) {
    case EventFamily::Game: return "OnGameEvent";
    case EventFamily::Cheat: return "OnCheatEnabled";
    case EventFamily::LoadObject: return "OnLoadObject";
    case EventFamily::LoadScript: return "OnLoadScript";
    case EventFamily::Command: return "OnCommandEvent";
    case EventFamily::Config: return "OnModifyConfig";
    case EventFamily::Physicalize: return "OnPhysicalize";
    case EventFamily::Unphysicalize: return "OnUnphysicalize";
    case EventFamily::UiDraw: return "OnUiDraw";
    default: return "OnEvent";
    }
}

EventRegistry::EventRegistry(ModResourceRegistry &resources) noexcept : m_Resources(resources) {}

void EventRegistry::MarkCanceled(const std::shared_ptr<Entry> &entry) noexcept {
    if (!entry)
        return;
    if (!entry->Canceled.exchange(true, std::memory_order_acq_rel)) {
        const size_t idx = static_cast<size_t>(entry->Family);
        if (idx < kEventFamilyCount)
            m_ActiveCounts[idx].fetch_sub(1, std::memory_order_release);
    }
}

void EventRegistry::RemoveOnFinalRelease(BML_EventHandle handle) noexcept {
    std::shared_ptr<Entry> removed;
    {
        std::lock_guard lock(m_Mutex);
        const auto byHandle = m_ByHandle.find(handle);
        if (byHandle == m_ByHandle.end())
            return;
        removed = std::move(byHandle->second);
        m_ByHandle.erase(byHandle);
        if (removed) {
            const size_t idx = static_cast<size_t>(removed->Family);
            if (idx < kEventFamilyCount) {
                auto &familyBuckets = m_Buckets[idx];
                const auto bucketIt = familyBuckets.find(removed->Owner);
                if (bucketIt != familyBuckets.end()) {
                    auto &entries = bucketIt->second.Entries;
                    entries.erase(std::remove(entries.begin(), entries.end(), removed),
                                  entries.end());
                    if (entries.empty())
                        familyBuckets.erase(bucketIt);
                }
            }
        }
    }

    if (!removed)
        return;
    MarkCanceled(removed);
    if (removed->Release) {
        try {
            removed->Release(removed->UserData);
        } catch (...) {
        }
    }
}

int EventRegistry::Register(RegisterRequest request, BML_EventHandle &outHandle) noexcept {
    outHandle = BML_EVENT_INVALID_HANDLE;
    const size_t idx = static_cast<size_t>(request.Family);
    if (idx >= kEventFamilyCount || !request.Owner || request.OwnerContext == 0)
        return BML_ERROR_INVALID_PARAMETER;

    try {
        auto entry = std::make_shared<Entry>();
        entry->Family = request.Family;
        entry->Owner = request.Owner;
        entry->OwnerContext = request.OwnerContext;
        entry->FilterCode = request.FilterCode;
        entry->FilterCategory = std::move(request.FilterCategory);
        entry->FilterKey = std::move(request.FilterKey);
        entry->IsScript = request.IsScript;
        entry->Native = request.Native;
        entry->Script = request.Script;
        entry->UserData = request.UserData;
        entry->Release = request.Release;

        const BML_EventHandle handle = m_NextHandle.fetch_add(1, std::memory_order_relaxed);
        if (handle == BML_EVENT_INVALID_HANDLE)
            return BML_ERROR_FAIL;
        entry->Handle = handle;

        ModResourceRegistry::RegistrationToken token = 0;
        const int regStatus = m_Resources.Register(
            request.OwnerContext, [this, handle]() { RemoveOnFinalRelease(handle); }, token);
        if (regStatus != BML_OK)
            return regStatus;
        entry->Token = token;

        try {
            std::lock_guard lock(m_Mutex);
            auto &bucket = m_Buckets[idx][request.Owner];
            entry->Seq = bucket.NextSeq++;
            bucket.Entries.push_back(entry);
            m_ByHandle.emplace(handle, entry);
            m_ActiveCounts[idx].fetch_add(1, std::memory_order_release);
        } catch (...) {
            entry->Release = nullptr;
            (void)m_Resources.LogicalCancel(token, request.OwnerContext);
            throw;
        }

        outHandle = handle;
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

int EventRegistry::Unsubscribe(BML_ModContextHandle ownerContext,
                               BML_EventHandle handle) noexcept {
    if (ownerContext == 0 || handle == BML_EVENT_INVALID_HANDLE)
        return BML_ERROR_INVALID_HANDLE;

    std::shared_ptr<Entry> entry;
    {
        std::lock_guard lock(m_Mutex);
        const auto found = m_ByHandle.find(handle);
        if (found == m_ByHandle.end())
            return BML_ERROR_INVALID_HANDLE;
        entry = found->second;
    }
    if (!entry)
        return BML_ERROR_INVALID_HANDLE;

    const int status = m_Resources.LogicalCancel(entry->Token, ownerContext);
    if (status == BML_OK)
        MarkCanceled(entry);
    return status;
}

void EventRegistry::CancelOwner(ModRecord *owner) noexcept {
    if (!owner)
        return;
    std::vector<std::shared_ptr<Entry>> toCancel;
    {
        std::lock_guard lock(m_Mutex);
        for (size_t idx = 0; idx < kEventFamilyCount; ++idx) {
            const auto found = m_Buckets[idx].find(owner);
            if (found == m_Buckets[idx].end())
                continue;
            for (const auto &entry : found->second.Entries) {
                if (entry)
                    toCancel.push_back(entry);
            }
        }
    }
    for (const auto &entry : toCancel) {
        if (m_Resources.LogicalCancel(entry->Token, 0) == BML_OK)
            MarkCanceled(entry);
    }
}

void EventRegistry::CancelContext(BML_ModContextHandle ownerContext) noexcept {
    if (ownerContext == 0)
        return;
    std::vector<std::shared_ptr<Entry>> toCancel;
    {
        std::lock_guard lock(m_Mutex);
        for (const auto &[handle, entry] : m_ByHandle) {
            (void)handle;
            if (entry && entry->OwnerContext == ownerContext)
                toCancel.push_back(entry);
        }
    }
    for (const auto &entry : toCancel) {
        if (m_Resources.LogicalCancel(entry->Token, 0) == BML_OK)
            MarkCanceled(entry);
    }
}

bool EventRegistry::HasActive(EventFamily family) const noexcept {
    const size_t idx = static_cast<size_t>(family);
    return idx < kEventFamilyCount && m_ActiveCounts[idx].load(std::memory_order_acquire) != 0;
}

bool EventRegistry::HasLiveEntries(ModRecord *owner) const noexcept {
    if (!owner)
        return false;
    std::lock_guard lock(m_Mutex);
    for (size_t idx = 0; idx < kEventFamilyCount; ++idx) {
        const auto found = m_Buckets[idx].find(owner);
        if (found != m_Buckets[idx].end() && !found->second.Entries.empty())
            return true;
    }
    return false;
}

bool EventRegistry::HasLiveEntriesForContext(BML_ModContextHandle ownerContext) const noexcept {
    if (ownerContext == 0)
        return false;
    std::lock_guard lock(m_Mutex);
    for (const auto &[handle, entry] : m_ByHandle) {
        (void)handle;
        if (entry && entry->OwnerContext == ownerContext)
            return true;
    }
    return false;
}

size_t EventRegistry::CountActiveForContext(BML_ModContextHandle ownerContext) const noexcept {
    if (ownerContext == 0)
        return 0;
    size_t count = 0;
    std::lock_guard lock(m_Mutex);
    for (const auto &[handle, entry] : m_ByHandle) {
        (void)handle;
        if (entry && entry->OwnerContext == ownerContext &&
            !entry->Canceled.load(std::memory_order_acquire)) {
            ++count;
        }
    }
    return count;
}

bool EventRegistry::IsHandleActive(BML_ModContextHandle ownerContext,
                                   BML_EventHandle handle) const noexcept {
    if (ownerContext == 0 || handle == BML_EVENT_INVALID_HANDLE)
        return false;
    std::lock_guard lock(m_Mutex);
    const auto found = m_ByHandle.find(handle);
    return found != m_ByHandle.end() && found->second &&
           found->second->OwnerContext == ownerContext &&
           !found->second->Canceled.load(std::memory_order_acquire);
}

void EventRegistry::SnapshotOwnerCandidates(EventFamily family,
                                            ModRecord *owner,
                                            std::vector<std::shared_ptr<Entry>> &out) const {
    out.clear();
    const size_t idx = static_cast<size_t>(family);
    if (idx >= kEventFamilyCount || !owner)
        return;
    std::lock_guard lock(m_Mutex);
    const auto found = m_Buckets[idx].find(owner);
    if (found == m_Buckets[idx].end() || found->second.Entries.empty())
        return;
    const uint64_t seqLimit = found->second.NextSeq;
    out.reserve(found->second.Entries.size());
    for (const auto &entry : found->second.Entries) {
        if (entry && entry->Seq < seqLimit && !entry->Canceled.load(std::memory_order_acquire))
            out.push_back(entry);
    }
}

bool EventRegistry::MatchesFilter(const Entry &entry, const void *payload) noexcept {
    if (!payload)
        return false;
    switch (entry.Family) {
    case EventFamily::Game: {
        const auto *ev = static_cast<const BML_GameEventPayload *>(payload);
        return entry.FilterCode == BML_GAME_EVENT_ANY || entry.FilterCode == ev->Event;
    }
    case EventFamily::Command: {
        const auto *ev = static_cast<const BML_CommandEvent *>(payload);
        return entry.FilterCode == BML_COMMAND_EVENT_PHASE_ANY || entry.FilterCode == ev->Phase;
    }
    case EventFamily::Config: {
        const auto *ev = static_cast<const BML_ConfigEvent *>(payload);
        if (!entry.FilterCategory.empty() &&
            (!ev->Category || entry.FilterCategory != ev->Category)) {
            return false;
        }
        if (!entry.FilterKey.empty() && (!ev->Key || entry.FilterKey != ev->Key))
            return false;
        return true;
    }
    default:
        return true;
    }
}

int EventRegistry::InvokeEntry(const Entry &entry, const void *payload) noexcept {
    if (entry.IsScript) {
        return entry.Script ? entry.Script(entry.UserData, entry.OwnerContext, payload)
                            : BML_ERROR_INVALID_HANDLE;
    }
    switch (entry.Family) {
    case EventFamily::Game:
        return entry.Native.Game(entry.UserData, entry.OwnerContext,
                                 static_cast<const BML_GameEventPayload *>(payload));
    case EventFamily::Cheat:
        return entry.Native.Cheat(entry.UserData, entry.OwnerContext,
                                  static_cast<const BML_CheatEvent *>(payload));
    case EventFamily::LoadObject:
        return entry.Native.LoadObject(entry.UserData, entry.OwnerContext,
                                       static_cast<const BML_LoadObjectEvent *>(payload));
    case EventFamily::LoadScript:
        return entry.Native.LoadScript(entry.UserData, entry.OwnerContext,
                                       static_cast<const BML_LoadScriptEvent *>(payload));
    case EventFamily::Command:
        return entry.Native.Command(entry.UserData, entry.OwnerContext,
                                    static_cast<const BML_CommandEvent *>(payload));
    case EventFamily::Config:
        return entry.Native.Config(entry.UserData, entry.OwnerContext,
                                   static_cast<const BML_ConfigEvent *>(payload));
    case EventFamily::Physicalize:
        return entry.Native.Physicalize(entry.UserData, entry.OwnerContext,
                                        static_cast<const BML_PhysicalizeEvent *>(payload));
    case EventFamily::Unphysicalize:
        return entry.Native.Object(entry.UserData, entry.OwnerContext,
                                   static_cast<const BML_ObjectEvent *>(payload));
    case EventFamily::UiDraw:
        return entry.Native.UiDraw(entry.UserData, entry.OwnerContext,
                                   static_cast<const BML_UiDrawEvent *>(payload));
    default:
        return BML_ERROR_INVALID_PARAMETER;
    }
}

} // namespace BML::Api
