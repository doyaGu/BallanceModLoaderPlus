#include "DataShare/DataShare.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cstring>
#include <new>
#include <optional>
#include <utility>

#include "Api/HandleSequence.h"
#include "Loader/ModCallFrame.h"

namespace BML {
    namespace {
        void InvokeWatchCallbackNoexcept(BML_DataShareWatchCallback callback,
                                         const BML_DataShareEvent *event,
                                         void *userData) noexcept {
            if (!callback || !event)
                return;
            try {
                callback(event, userData);
            } catch (...) {
            }
        }

        void InvokeWatchReleaseNoexcept(BML_DataShareReleaseCallback release,
                                        void *userData) noexcept {
            if (!release)
                return;
            try {
                release(userData);
            } catch (...) {
            }
        }

        BML_DataShareEvent MakeEvent(const char *key,
                                     std::uint64_t version,
                                     const std::vector<std::uint8_t> &bytes,
                                     std::uint32_t kind,
                                     std::uint32_t flags) noexcept {
            BML_DataShareEvent event{};
            event.StructSize = sizeof(BML_DataShareEvent);
            event.Key = key;
            event.Version = version;
            event.Kind = kind;
            event.Flags = flags;
            if (kind == BML_DATASHARE_EVENT_REMOVE || bytes.empty()) {
                event.Data = nullptr;
                event.DataSize = 0;
            } else {
                event.Data = bytes.data();
                event.DataSize = bytes.size();
            }
            return event;
        }

        bool IsValidMode(std::uint32_t mode) noexcept {
            return mode == BML_DATASHARE_WATCH_ONCE ||
                   mode == BML_DATASHARE_WATCH_CONTINUOUS;
        }

        bool IsValidExecution(std::uint32_t execution) noexcept {
            return execution == BML_DATASHARE_EXEC_GAME_THREAD ||
                   execution == BML_DATASHARE_EXEC_CALLER_THREAD;
        }

        bool AreValidFlags(std::uint32_t mode, std::uint32_t flags) noexcept {
            constexpr std::uint32_t kAllowed =
                BML_DATASHARE_WATCH_FLAG_EMIT_INITIAL |
                BML_DATASHARE_WATCH_FLAG_COALESCE_LATEST |
                BML_DATASHARE_WATCH_FLAG_DELIVER_ALL;
            if ((flags & ~kAllowed) != 0 ||
                ((flags & BML_DATASHARE_WATCH_FLAG_COALESCE_LATEST) != 0 &&
                 (flags & BML_DATASHARE_WATCH_FLAG_DELIVER_ALL) != 0))
                return false;
            if (mode == BML_DATASHARE_WATCH_ONCE &&
                (flags & (BML_DATASHARE_WATCH_FLAG_EMIT_INITIAL |
                          BML_DATASHARE_WATCH_FLAG_DELIVER_ALL)) != 0) {
                return false;
            }
            return true;
        }
    } // namespace

    // ----------------------- Static registry ------------------------------------

    std::mutex DataShareStore::s_RegistryMutex;
    std::unordered_map<std::string, DataShareStore *> DataShareStore::s_Registry;
    std::atomic<BML_DataShareWatch> DataShareStore::s_NextWatch{1};
    std::mutex DataShareStore::s_HostRegistryMutex;
    ModResourceRegistry *DataShareStore::s_ResourceRegistry = nullptr;
    std::atomic<ModCallFrame *> DataShareStore::s_CallFrame{nullptr};
    std::atomic<DataShareStore::AddressValidator> DataShareStore::s_AddressValidator{nullptr};

    class DataShareStore::InvocationScope final {
    public:
        InvocationScope() {
            if (ModCallFrame *frame = s_CallFrame.load(std::memory_order_acquire))
                m_Lock.emplace(frame->EnterOrdinaryCallback());
        }

    private:
        std::optional<ModCallFrame::CallScope> m_Lock;
    };

    // ----------------------- DataShare: lifecycle --------------------------------

    DataShareStore::DataShareStore(std::string name)
        : m_Ref(1), m_Name(std::move(name)) {}

    DataShareStore::~DataShareStore() {
        DetachWatchesForRegistry(nullptr);
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_Keys.clear();
        }
        std::lock_guard<std::mutex> registryLock(s_RegistryMutex);
        const auto it = s_Registry.find(m_Name);
        if (it != s_Registry.end() && it->second == this)
            s_Registry.erase(it);
    }

    std::uint32_t DataShareStore::AddRef() const { return m_Ref.AddRef(); }

    std::uint32_t DataShareStore::Release() const {
        const std::uint32_t newCount = m_Ref.Release();
        if (newCount == 0) {
            std::atomic_thread_fence(std::memory_order_acquire);
            delete this;
        }
        return newCount;
    }

    // ----------------------- Registry ops ----------------------------------------

    DataShareStore *DataShareStore::GetInstance(const char *name) {
        DataShareStore *discarded = nullptr;
        try {
            std::string key(name && *name ? name : "BML");
            {
                std::lock_guard<std::mutex> registryLock(s_RegistryMutex);
                const auto existing = s_Registry.find(key);
                if (existing != s_Registry.end())
                    return existing->second;

                DataShareStore *created = new (std::nothrow) DataShareStore(key);
                if (!created)
                    return nullptr;
                try {
                    s_Registry.emplace(std::move(key), created);
                    return created;
                } catch (...) {
                    discarded = created;
                }
            }
        } catch (...) {
        }
        delete discarded;
        return nullptr;
    }

    DataShareStore *DataShareStore::AcquireInstance(const char *name) {
        DataShareStore *discarded = nullptr;
        try {
            std::string key(name && *name ? name : "BML");
            {
                std::lock_guard<std::mutex> registryLock(s_RegistryMutex);
                const auto existing = s_Registry.find(key);
                if (existing != s_Registry.end()) {
                    existing->second->AddRef();
                    return existing->second;
                }

                DataShareStore *created = new (std::nothrow) DataShareStore(key);
                if (!created)
                    return nullptr;
                try {
                    s_Registry.emplace(std::move(key), created);
                    created->AddRef();
                    return created;
                } catch (...) {
                    discarded = created;
                }
            }
        } catch (...) {
        }
        delete discarded;
        return nullptr;
    }

    void DataShareStore::SetResourceRegistry(ModResourceRegistry *registry) noexcept {
        std::lock_guard lock(s_HostRegistryMutex);
        s_ResourceRegistry = registry;
    }

    void DataShareStore::SetCallFrame(ModCallFrame *frame) noexcept {
        s_CallFrame.store(frame, std::memory_order_release);
    }

    void DataShareStore::SetAddressValidator(AddressValidator validator) noexcept {
        s_AddressValidator.store(validator, std::memory_order_release);
    }

    template <class Fn>
    void DataShareStore::ForEachStoreSnapshot(Fn &&fn) noexcept {
        std::vector<DataShareStore *> stores;
        try {
            std::lock_guard<std::mutex> registryLock(s_RegistryMutex);
            stores.reserve(s_Registry.size());
            for (const auto &entry : s_Registry) {
                if (entry.second) {
                    entry.second->AddRef();
                    stores.push_back(entry.second);
                }
            }
        } catch (...) {
            for (DataShareStore *store : stores)
                store->Release();
            return;
        }
        for (DataShareStore *store : stores) {
            fn(store);
            store->Release();
        }
    }

    void DataShareStore::PumpAll() noexcept {
        ForEachStoreSnapshot([](DataShareStore *store) noexcept { store->Pump(); });
    }

    void DataShareStore::RetireOwner(BML_ModContextHandle owner) noexcept {
        if (!owner)
            return;
        ForEachStoreSnapshot(
            [owner](DataShareStore *store) noexcept { store->RetireWatchesForOwner(owner, nullptr); });
    }

    void DataShareStore::RetireOwnerById(const std::string &ownerId) noexcept {
        if (ownerId.empty())
            return;
        ForEachStoreSnapshot(
            [&ownerId](DataShareStore *store) noexcept { store->RetireWatchesForOwner(0, &ownerId); });
    }

    void DataShareStore::ClearHostRuntime(ModResourceRegistry *registry) noexcept {
        ForEachStoreSnapshot(
            [registry](DataShareStore *store) noexcept { store->DetachWatchesForRegistry(registry); });
    }

    void DataShareStore::ResetRegistryForTests() {
        std::unordered_map<std::string, DataShareStore *> victims;
        {
            std::lock_guard<std::mutex> registryLock(s_RegistryMutex);
            victims.swap(s_Registry);
        }
        for (auto &entry : victims) {
            if (entry.second) {
                entry.second->DetachWatchesForRegistry(nullptr);
                entry.second->Release();
            }
        }
    }

    // ----------------------- Key validation --------------------------------------

    bool DataShareStore::ValidateKey(const char *key) noexcept {
        if (!key || !*key)
            return false;

        std::size_t length = 0;
        while (length <= MaxKeyLength && key[length])
            ++length;
        return length <= MaxKeyLength;
    }

    // ----------------------- Queue & watch helpers -------------------------------

    void DataShareStore::ReleaseDroppedEvents(std::list<QueuedEvent> &droppedEvents) noexcept {
        for (QueuedEvent &event : droppedEvents) {
            if (event.HasQueuedRef && event.Watch && event.Watch->Registry &&
                event.Watch->RegistryToken != 0) {
                event.Watch->Registry->ReleaseQueuedRef(event.Watch->RegistryToken);
                event.HasQueuedRef = false;
            }
        }
        droppedEvents.clear();
    }

    void DataShareStore::RemoveWatchFromIndexLocked(
        const std::shared_ptr<WatchRecord> &watch) noexcept {
        if (!watch)
            return;
        const auto indexIt = m_KeyWatchIndex.find(watch->Key);
        if (indexIt == m_KeyWatchIndex.end())
            return;
        auto &vec = indexIt->second;
        vec.erase(
            std::remove_if(vec.begin(), vec.end(),
                           [&](const std::shared_ptr<WatchRecord> &candidate) {
                               return !candidate || candidate->WatchId == watch->WatchId;
                           }),
            vec.end());
        if (vec.empty())
            m_KeyWatchIndex.erase(indexIt);
    }

    void DataShareStore::RemoveWatchAndQueueLocked(
        const std::shared_ptr<WatchRecord> &watch,
        std::list<QueuedEvent> &droppedEvents) noexcept {
        if (!watch)
            return;
        m_Watches.erase(watch->WatchId);
        RemoveWatchFromIndexLocked(watch);
        watch->InitialPending = false;
        watch->DeferredAfterInitial.clear();

        const auto pendingIt = m_PendingByWatch.find(watch->WatchId);
        if (pendingIt != m_PendingByWatch.end()) {
            auto qIt = pendingIt->second;
            m_PendingByWatch.erase(pendingIt);
            droppedEvents.splice(droppedEvents.end(), m_GameQueue, qIt);
        }

        for (auto it = m_GameQueue.begin(); it != m_GameQueue.end();) {
            if (it->Watch && it->Watch->WatchId == watch->WatchId) {
                auto cur = it++;
                droppedEvents.splice(droppedEvents.end(), m_GameQueue, cur);
            } else {
                ++it;
            }
        }
    }

    void DataShareStore::EnqueueOrUpdateLocked(const std::shared_ptr<WatchRecord> &watch,
                                               std::uint64_t version,
                                               std::uint32_t kind,
                                               std::uint32_t flags,
                                               const std::vector<std::uint8_t> *data) {
        if (!watch || !watch->Registry || watch->RegistryToken == 0)
            return;

        const bool coalesceLatest =
            watch->Mode == BML_DATASHARE_WATCH_CONTINUOUS &&
            (watch->Flags & BML_DATASHARE_WATCH_FLAG_COALESCE_LATEST) != 0;
        if (coalesceLatest) {
            const auto existing = m_PendingByWatch.find(watch->WatchId);
            if (existing != m_PendingByWatch.end()) {
                auto &queued = *existing->second;
                queued.Version = version;
                queued.Kind = kind;
                queued.Flags = (flags & BML_DATASHARE_EVENT_FINAL);
                if (kind == BML_DATASHARE_EVENT_SET && data)
                    queued.Data = *data;
                else
                    queued.Data.clear();
                return;
            }
        }

        QueuedEvent event;
        event.Watch = watch;
        event.Version = version;
        event.Kind = kind;
        event.Flags = flags;
        if (kind == BML_DATASHARE_EVENT_SET && data)
            event.Data = *data;

        if (!watch->Registry->TryAcquireQueuedRef(watch->RegistryToken)) {
            // The caller rebuilds the key bucket after visiting every watch.
            m_Watches.erase(watch->WatchId);
            return;
        }
        event.HasQueuedRef = true;

        try {
            m_GameQueue.push_back(std::move(event));
            if (coalesceLatest) {
                auto lastIt = std::prev(m_GameQueue.end());
                m_PendingByWatch.emplace(watch->WatchId, lastIt);
            }
        } catch (...) {
            if (!m_GameQueue.empty() && m_GameQueue.back().Watch == watch &&
                m_GameQueue.back().Version == version) {
                m_GameQueue.pop_back();
            }
            watch->Registry->ReleaseQueuedRef(watch->RegistryToken);
        }
    }

    void DataShareStore::DetachWatchesForRegistry(ModResourceRegistry *registry) noexcept {
        for (;;) {
            std::array<std::shared_ptr<WatchRecord>, 32> detached{};
            size_t count = 0;
            std::list<QueuedEvent> droppedEvents;
            bool more = false;
            {
                std::lock_guard<std::mutex> lock(m_Mutex);
                for (auto it = m_Watches.begin(); it != m_Watches.end();) {
                    const auto &rec = it->second;
                    if (!registry || (rec && rec->Registry == registry)) {
                        if (rec) {
                            if (count == detached.size()) {
                                more = true;
                                break;
                            }
                            detached[count++] = rec;
                        }
                        it = m_Watches.erase(it);
                    } else {
                        ++it;
                    }
                }
                if (!registry && !more) {
                    for (size_t i = 0; i < count; ++i) {
                        detached[i]->InitialPending = false;
                        detached[i]->DeferredAfterInitial.clear();
                    }
                    m_KeyWatchIndex.clear();
                    droppedEvents.splice(droppedEvents.end(), m_GameQueue);
                    m_PendingByWatch.clear();
                } else {
                    for (size_t i = 0; i < count; ++i) {
                        const auto &rec = detached[i];
                        RemoveWatchFromIndexLocked(rec);
                        rec->InitialPending = false;
                        rec->DeferredAfterInitial.clear();
                        const auto pendingIt = m_PendingByWatch.find(rec->WatchId);
                        if (pendingIt != m_PendingByWatch.end()) {
                            auto qIt = pendingIt->second;
                            m_PendingByWatch.erase(pendingIt);
                            droppedEvents.splice(droppedEvents.end(), m_GameQueue, qIt);
                        }
                    }
                    if (!more) {
                        for (auto qIt = m_GameQueue.begin(); qIt != m_GameQueue.end();) {
                            if (!qIt->Watch || !registry || qIt->Watch->Registry == registry) {
                                if (qIt->Watch)
                                    m_PendingByWatch.erase(qIt->Watch->WatchId);
                                auto cur = qIt++;
                                droppedEvents.splice(droppedEvents.end(), m_GameQueue, cur);
                            } else {
                                ++qIt;
                            }
                        }
                    }
                }
            }

            for (size_t i = 0; i < count; ++i) {
                const auto &rec = detached[i];
                if (rec && rec->Registry && rec->RegistryToken != 0)
                    (void) rec->Registry->LogicalCancel(rec->RegistryToken, 0);
            }
            ReleaseDroppedEvents(droppedEvents);
            if (!more)
                break;
        }
    }

    void DataShareStore::RetireWatchesForOwner(BML_ModContextHandle owner,
                                               const std::string *ownerId) noexcept {
        auto matchesOwner = [owner, ownerId](const std::shared_ptr<WatchRecord> &rec) {
            return rec && ((owner != 0 && rec->OwnerHandle == owner) ||
                           (ownerId && !ownerId->empty() && rec->OwnerId == *ownerId));
        };
        for (;;) {
            std::array<std::shared_ptr<WatchRecord>, 32> matching{};
            size_t count = 0;
            std::list<QueuedEvent> droppedEvents;
            bool more = false;
            {
                std::lock_guard<std::mutex> lock(m_Mutex);
                for (const auto &kv : m_Watches) {
                    if (matchesOwner(kv.second)) {
                        if (count == matching.size()) {
                            more = true;
                            break;
                        }
                        matching[count++] = kv.second;
                    }
                }
                for (size_t i = 0; i < count; ++i)
                    RemoveWatchAndQueueLocked(matching[i], droppedEvents);

                if (!more) {
                    for (auto qIt = m_GameQueue.begin(); qIt != m_GameQueue.end();) {
                        if (matchesOwner(qIt->Watch)) {
                            if (qIt->Watch)
                                m_PendingByWatch.erase(qIt->Watch->WatchId);
                            auto cur = qIt++;
                            droppedEvents.splice(droppedEvents.end(), m_GameQueue, cur);
                        } else {
                            ++qIt;
                        }
                    }
                }
            }

            for (size_t i = 0; i < count; ++i) {
                const auto &rec = matching[i];
                if (rec && rec->Registry && rec->RegistryToken != 0)
                    (void) rec->Registry->LogicalCancel(rec->RegistryToken, rec->OwnerHandle);
            }
            ReleaseDroppedEvents(droppedEvents);
            if (!more)
                break;
        }
    }

    // ----------------------- Data plane ------------------------------------------

    void DataShareStore::CollectWatchDispatchesLocked(
        const std::string &keyStr,
        std::uint64_t version,
        std::uint32_t kind,
        const std::vector<std::uint8_t> *data,
        std::vector<InlineDispatch> &inlineDispatches,
        std::vector<std::uint8_t> *outSnapshot) {
        const auto watchIt = m_KeyWatchIndex.find(keyStr);
        if (watchIt == m_KeyWatchIndex.end())
            return;

        auto &list = watchIt->second;
        bool copiedSnapshot = false;
        std::vector<std::shared_ptr<WatchRecord>> survivors;
        survivors.reserve(list.size());

        for (const auto &watch : list) {
            if (!watch || m_Watches.find(watch->WatchId) == m_Watches.end())
                continue;

            if (watch->Execution == BML_DATASHARE_EXEC_GAME_THREAD) {
                const std::uint32_t flags =
                    watch->Mode == BML_DATASHARE_WATCH_ONCE
                        ? BML_DATASHARE_EVENT_FINAL
                        : BML_DATASHARE_EVENT_NONE;
                EnqueueOrUpdateLocked(watch, version, kind, flags, data);
                if (watch->Mode == BML_DATASHARE_WATCH_CONTINUOUS &&
                    m_Watches.find(watch->WatchId) != m_Watches.end()) {
                    survivors.push_back(watch);
                }
            } else {
                if (watch->InitialPending) {
                    const bool coalesceLatest =
                        (watch->Flags & BML_DATASHARE_WATCH_FLAG_COALESCE_LATEST) != 0;
                    if (coalesceLatest && !watch->DeferredAfterInitial.empty()) {
                        auto &back = watch->DeferredAfterInitial.back();
                        back.Version = version;
                        back.Kind = kind;
                        back.Flags = BML_DATASHARE_EVENT_NONE;
                        if (kind == BML_DATASHARE_EVENT_SET && data)
                            back.Data = *data;
                        else
                            back.Data.clear();
                    } else {
                        DeferredEvent deferred;
                        deferred.Version = version;
                        deferred.Kind = kind;
                        deferred.Flags = BML_DATASHARE_EVENT_NONE;
                        if (kind == BML_DATASHARE_EVENT_SET && data)
                            deferred.Data = *data;
                        watch->DeferredAfterInitial.push_back(std::move(deferred));
                    }
                    survivors.push_back(watch);
                    continue;
                }

                if (outSnapshot && !copiedSnapshot) {
                    if (data)
                        *outSnapshot = *data;
                    else
                        outSnapshot->clear();
                    copiedSnapshot = true;
                }
                ModResourceRegistry::OwnerLease ownerLease;
                if (watch->Registry->TryAcquireOwnerLease(watch->OwnerHandle, false,
                                                           ownerLease) != BML_OK) {
                    m_Watches.erase(watch->WatchId);
                    continue;
                }
                inlineDispatches.push_back(InlineDispatch{watch, std::move(ownerLease)});
                if (watch->Mode == BML_DATASHARE_WATCH_CONTINUOUS)
                    survivors.push_back(watch);
            }
        }

        if (survivors.empty())
            m_KeyWatchIndex.erase(watchIt);
        else
            list.swap(survivors);
    }

    void DataShareStore::DispatchInlineWatches(
        std::vector<InlineDispatch> &inlineDispatches,
        std::uint64_t version,
        std::uint32_t kind,
        const std::vector<std::uint8_t> &snapshot) noexcept {
        if (inlineDispatches.empty())
            return;

        InvocationScope invocation;
        for (auto &item : inlineDispatches) {
            const auto &watch = item.Watch;
            if (!watch || !watch->Registry || watch->RegistryToken == 0)
                continue;

            ModResourceRegistry::DispatchLease lease;
            const bool entered =
                watch->Registry->TryEnterDispatch(watch->RegistryToken, lease);
            const bool isOnce = (watch->Mode == BML_DATASHARE_WATCH_ONCE);
            if (!entered || isOnce) {
                if (entered && isOnce) {
                    (void) watch->Registry->LogicalCancel(
                        watch->RegistryToken, watch->OwnerHandle);
                }
                std::lock_guard<std::mutex> lock(m_Mutex);
                const auto found = m_Watches.find(watch->WatchId);
                if (found != m_Watches.end() && found->second == watch) {
                    m_Watches.erase(found);
                    RemoveWatchFromIndexLocked(watch);
                }
            }
            if (!entered)
                continue;

            const std::uint32_t flags =
                isOnce ? BML_DATASHARE_EVENT_FINAL : BML_DATASHARE_EVENT_NONE;
            const BML_DataShareEvent event = MakeEvent(
                watch->Key.c_str(), version, snapshot, kind, flags);
            InvokeWatchCallbackNoexcept(watch->Callback, &event, watch->UserData);
        }
    }

    bool DataShareStore::Set(const char *key, const void *data, std::size_t size) {
        if (!ValidateKey(key) || (size > 0 && !data))
            return false;

        std::vector<std::uint8_t> stored(size);
        if (size)
            std::memcpy(stored.data(), data, size);

        std::vector<std::uint8_t> snapshot;
        std::vector<InlineDispatch> inlineDispatches;
        std::uint64_t version = 0;

        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            const std::string keyStr(key);
            KeyState &state = m_Keys[keyStr];
            state.Present = true;
            version = ++state.Version;
            state.Value.swap(stored);
            CollectWatchDispatchesLocked(keyStr, version, BML_DATASHARE_EVENT_SET,
                                         &state.Value, inlineDispatches, &snapshot);
        }

        DispatchInlineWatches(inlineDispatches, version, BML_DATASHARE_EVENT_SET, snapshot);
        return true;
    }

    void DataShareStore::Remove(const char *key) {
        if (!ValidateKey(key))
            return;

        std::vector<InlineDispatch> inlineDispatches;
        std::uint64_t version = 0;

        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            const std::string keyStr(key);
            const auto keyIt = m_Keys.find(keyStr);
            const auto watchIt = m_KeyWatchIndex.find(keyStr);
            const bool hadPresentKey = (keyIt != m_Keys.end() && keyIt->second.Present);
            const bool hasWatchers = (watchIt != m_KeyWatchIndex.end() && !watchIt->second.empty());
            if (!hadPresentKey && !hasWatchers)
                return;

            KeyState &state = m_Keys[keyStr];
            state.Present = false;
            state.Value.clear();
            version = ++state.Version;
            CollectWatchDispatchesLocked(keyStr, version, BML_DATASHARE_EVENT_REMOVE,
                                         nullptr, inlineDispatches, nullptr);
        }

        const std::vector<std::uint8_t> empty;
        DispatchInlineWatches(inlineDispatches, version, BML_DATASHARE_EVENT_REMOVE, empty);
    }

    const void *DataShareStore::Get(const char *key, std::size_t *outSize) const {
        if (outSize)
            *outSize = 0;
        if (!ValidateKey(key))
            return nullptr;

        std::lock_guard<std::mutex> lock(m_Mutex);
        const auto it = m_Keys.find(std::string(key));
        if (it == m_Keys.end() || !it->second.Present)
            return nullptr;
        if (outSize)
            *outSize = it->second.Value.size();
        return it->second.Value.empty() ? nullptr : it->second.Value.data();
    }

    bool DataShareStore::Copy(const char *key, void *dst, std::size_t dstSize) const {
        if (!ValidateKey(key))
            return false;

        std::lock_guard<std::mutex> lock(m_Mutex);
        const auto it = m_Keys.find(std::string(key));
        if (it == m_Keys.end() || !it->second.Present)
            return false;
        const std::vector<std::uint8_t> &value = it->second.Value;
        if (dstSize < value.size() || (!value.empty() && !dst))
            return false;
        if (!value.empty())
            std::memcpy(dst, value.data(), value.size());
        return true;
    }

    int DataShareStore::CopyEx(const char *key, void *dst,
                               std::size_t dstSize,
                               std::size_t *outFullSize) const {
        if (outFullSize)
            *outFullSize = 0;
        if (!ValidateKey(key))
            return 0;

        std::lock_guard<std::mutex> lock(m_Mutex);
        const auto it = m_Keys.find(std::string(key));
        if (it == m_Keys.end() || !it->second.Present)
            return 0;
        const std::vector<std::uint8_t> &value = it->second.Value;
        if (outFullSize)
            *outFullSize = value.size();
        if (dstSize < value.size())
            return value.size() <= static_cast<std::size_t>(INT_MAX)
                ? -static_cast<int>(value.size())
                : INT_MIN;
        if (!value.empty() && !dst)
            return 0;
        if (!value.empty())
            std::memcpy(dst, value.data(), value.size());
        return 1;
    }

    bool DataShareStore::Has(const char *key) const {
        if (!ValidateKey(key))
            return false;
        std::lock_guard<std::mutex> lock(m_Mutex);
        const auto it = m_Keys.find(std::string(key));
        return it != m_Keys.end() && it->second.Present;
    }

    std::size_t DataShareStore::SizeOf(const char *key) const {
        if (!ValidateKey(key))
            return 0;
        std::lock_guard<std::mutex> lock(m_Mutex);
        const auto it = m_Keys.find(std::string(key));
        return (it == m_Keys.end() || !it->second.Present) ? 0 : it->second.Value.size();
    }

    // ----------------------- Async Watch / Cancel / Pump -------------------------

    int DataShareStore::AcquireHostOwnerLease(BML_ModContextHandle ctx, bool allowFrozen,
                                               ModResourceRegistry *&registry,
                                               ModResourceRegistry::OwnerLease &lease) noexcept {
        std::lock_guard lock(s_HostRegistryMutex);
        registry = s_ResourceRegistry;
        return registry ? registry->TryAcquireOwnerLease(ctx, allowFrozen, lease)
                        : BML_ERROR_UNAVAILABLE;
    }

    int DataShareStore::Watch(BML_ModContextHandle ctx,
                              const BML_DataShareWatchDesc *desc,
                              BML_DataShareWatch *outWatch,
                              std::uint32_t *outOutcome) {
        if (outWatch)
            *outWatch = BML_DATASHARE_INVALID_WATCH;
        if (outOutcome)
            *outOutcome = BML_DATASHARE_WATCH_ACTIVE;

        if (!desc)
            return BML_ERROR_INVALID_PARAMETER;
        if (desc->StructSize != sizeof(BML_DataShareWatchDesc))
            return BML_ERROR_VERSION_MISMATCH;
        if (desc->Reserved != 0 || !IsValidMode(desc->Mode) ||
            !IsValidExecution(desc->Execution) || !AreValidFlags(desc->Mode, desc->Flags) ||
            !ValidateKey(desc->Key) || !desc->Callback) {
            return BML_ERROR_INVALID_PARAMETER;
        }
        if (!ctx)
            return BML_ERROR_INVALID_HANDLE;

        ModResourceRegistry *registry = nullptr;
        ModResourceRegistry::OwnerLease ownerLease;
        const int leaseStatus = AcquireHostOwnerLease(ctx, false, registry, ownerLease);
        if (leaseStatus != BML_OK)
            return leaseStatus;
        if (ownerLease.Kind() == OwnerKind::SystemBml || !ownerLease.Mod())
            return BML_ERROR_ACCESS_DENIED;

        if (const AddressValidator validator = s_AddressValidator.load(std::memory_order_acquire)) {
            if (!validator(ctx, reinterpret_cast<const void *>(desc->Callback),
                           reinterpret_cast<const void *>(desc->Release))) {
                return BML_ERROR_ACCESS_DENIED;
            }
        }

        std::shared_ptr<std::atomic<bool>> armed;
        std::shared_ptr<WatchRecord> record;
        try {
            armed = std::make_shared<std::atomic<bool>>(false);
            record = std::make_shared<WatchRecord>();
            record->OwnerHandle = ctx;
            record->OwnerId = ownerLease.OwnerId();
            record->Registry = registry;
            record->ReleaseArmed = armed;
            record->Key = desc->Key;
            record->Mode = desc->Mode;
            record->Execution = desc->Execution;
            record->Flags = desc->Flags;
            if (record->Mode == BML_DATASHARE_WATCH_CONTINUOUS &&
                (record->Flags & BML_DATASHARE_WATCH_FLAG_DELIVER_ALL) == 0) {
                record->Flags |= BML_DATASHARE_WATCH_FLAG_COALESCE_LATEST;
            }
            record->Callback = desc->Callback;
            record->Release = desc->Release;
            record->UserData = desc->UserData;
        } catch (const std::bad_alloc &) {
            return BML_ERROR_OUT_OF_MEMORY;
        } catch (...) {
            return BML_ERROR_FAIL;
        }

        const BML_DataShareReleaseCallback releaseFn = desc->Release;
        void *userData = desc->UserData;
        ModResourceRegistry::RegistrationToken token = 0;
        const int regStatus = registry->Register(
            ctx,
            [armed, releaseFn, userData]() noexcept {
                if (armed && armed->load(std::memory_order_acquire) && releaseFn) {
                    InvocationScope scope;
                    InvokeWatchReleaseNoexcept(releaseFn, userData);
                }
            },
            token);
        if (regStatus != BML_OK)
            return regStatus;

        record->RegistryToken = token;

        const BML_DataShareWatch watchId = Api::NextHandle(s_NextWatch);
        if (watchId == BML_DATASHARE_INVALID_WATCH) {
            (void) registry->LogicalCancel(token, ctx);
            return BML_ERROR_OUT_OF_MEMORY;
        }
        record->WatchId = watchId;

        bool immediateOnceCaller = false;
        bool initialContinuousCaller = false;
        std::uint64_t initialVersion = 0;
        std::vector<std::uint8_t> initialSnapshot;
        bool rollbackFrozen = false;
        bool rollbackOom = false;

        try {
            std::lock_guard<std::mutex> lock(m_Mutex);
            const auto keyIt = m_Keys.find(record->Key);
            const bool keyPresent = (keyIt != m_Keys.end() && keyIt->second.Present);

            if (record->Mode == BML_DATASHARE_WATCH_ONCE && keyPresent) {
                initialVersion = keyIt->second.Version;
                if (record->Execution == BML_DATASHARE_EXEC_CALLER_THREAD) {
                    initialSnapshot = keyIt->second.Value;
                    immediateOnceCaller = true;
                } else {
                    QueuedEvent event;
                    event.Watch = record;
                    event.Version = initialVersion;
                    event.Kind = BML_DATASHARE_EVENT_SET;
                    event.Flags =
                        BML_DATASHARE_EVENT_INITIAL | BML_DATASHARE_EVENT_FINAL;
                    event.Data = keyIt->second.Value;

                    if (!registry->TryAcquireQueuedRef(token)) {
                        rollbackFrozen = true;
                    } else {
                        event.HasQueuedRef = true;
                        try {
                            m_Watches.emplace(watchId, record);
                            m_GameQueue.push_back(std::move(event));
                        } catch (...) {
                            m_Watches.erase(watchId);
                            registry->ReleaseQueuedRef(token);
                            rollbackOom = true;
                        }
                        if (!rollbackOom) {
                            armed->store(true, std::memory_order_release);
                            if (outWatch)
                                *outWatch = watchId;
                            if (outOutcome)
                                *outOutcome = BML_DATASHARE_WATCH_ACTIVE;
                        }
                    }
                }
            } else {
                const bool coalesceLatest =
                    record->Mode == BML_DATASHARE_WATCH_CONTINUOUS &&
                    (record->Flags & BML_DATASHARE_WATCH_FLAG_COALESCE_LATEST) != 0;
                if (record->Mode == BML_DATASHARE_WATCH_CONTINUOUS &&
                    (record->Flags & BML_DATASHARE_WATCH_FLAG_EMIT_INITIAL) != 0 &&
                    keyPresent) {
                    initialVersion = keyIt->second.Version;
                    if (record->Execution == BML_DATASHARE_EXEC_GAME_THREAD) {
                        QueuedEvent event;
                        event.Watch = record;
                        event.Version = initialVersion;
                        event.Kind = BML_DATASHARE_EVENT_SET;
                        event.Flags = BML_DATASHARE_EVENT_INITIAL;
                        event.Data = keyIt->second.Value;

                        if (!registry->TryAcquireQueuedRef(token)) {
                            rollbackFrozen = true;
                        } else {
                            event.HasQueuedRef = true;
                            try {
                                m_GameQueue.push_back(std::move(event));
                                if (coalesceLatest) {
                                    auto lastIt = std::prev(m_GameQueue.end());
                                    m_PendingByWatch.emplace(watchId, lastIt);
                                }
                            } catch (...) {
                                if (!m_GameQueue.empty() && m_GameQueue.back().Watch == record)
                                    m_GameQueue.pop_back();
                                m_PendingByWatch.erase(watchId);
                                registry->ReleaseQueuedRef(token);
                                rollbackOom = true;
                            }
                        }
                    } else {
                        initialSnapshot = keyIt->second.Value;
                        record->InitialPending = true;
                        initialContinuousCaller = true;
                    }
                }

                if (!rollbackFrozen && !rollbackOom) {
                    try {
                        m_Watches.emplace(watchId, record);
                        m_KeyWatchIndex[record->Key].push_back(record);
                    } catch (...) {
                        record->InitialPending = false;
                        m_Watches.erase(watchId);
                        RemoveWatchFromIndexLocked(record);
                        for (auto qIt = m_GameQueue.begin(); qIt != m_GameQueue.end();) {
                            if (qIt->Watch == record) {
                                m_PendingByWatch.erase(watchId);
                                const bool hasRef = qIt->HasQueuedRef;
                                qIt = m_GameQueue.erase(qIt);
                                if (hasRef)
                                    registry->ReleaseQueuedRef(token);
                            } else {
                                ++qIt;
                            }
                        }
                        rollbackOom = true;
                    }
                }

                if (!rollbackFrozen && !rollbackOom) {
                    armed->store(true, std::memory_order_release);
                    if (outWatch)
                        *outWatch = watchId;
                    if (outOutcome)
                        *outOutcome = BML_DATASHARE_WATCH_ACTIVE;
                }
            }
        } catch (const std::bad_alloc &) {
            rollbackOom = true;
        } catch (...) {
            (void) registry->LogicalCancel(token, ctx);
            return BML_ERROR_FAIL;
        }

        if (rollbackFrozen) {
            if (outWatch)
                *outWatch = BML_DATASHARE_INVALID_WATCH;
            (void) registry->LogicalCancel(token, ctx);
            return BML_ERROR_FROZEN;
        }
        if (rollbackOom) {
            if (outWatch)
                *outWatch = BML_DATASHARE_INVALID_WATCH;
            (void) registry->LogicalCancel(token, ctx);
            return BML_ERROR_OUT_OF_MEMORY;
        }

        if (immediateOnceCaller) {
            ModResourceRegistry::DispatchLease dispatchLease;
            if (!registry->TryEnterDispatch(token, dispatchLease)) {
                (void) registry->LogicalCancel(token, ctx);
                return BML_ERROR_FROZEN;
            }
            armed->store(true, std::memory_order_release);
            (void) registry->LogicalCancel(token, ctx);
            {
                InvocationScope scope;
                const BML_DataShareEvent event = MakeEvent(
                    record->Key.c_str(), initialVersion, initialSnapshot,
                    BML_DATASHARE_EVENT_SET,
                    BML_DATASHARE_EVENT_INITIAL | BML_DATASHARE_EVENT_FINAL);
                InvokeWatchCallbackNoexcept(record->Callback, &event, record->UserData);
            }
            if (outOutcome)
                *outOutcome = BML_DATASHARE_WATCH_ALREADY_COMPLETED;
            return BML_OK;
        }

        if (initialContinuousCaller) {
            struct InitialPendingReset {
                DataShareStore *Store = nullptr;
                WatchRecord *Record = nullptr;
                ~InitialPendingReset() {
                    if (!Store || !Record)
                        return;
                    std::lock_guard<std::mutex> lock(Store->m_Mutex);
                    Record->InitialPending = false;
                    Record->DeferredAfterInitial.clear();
                }
            };

            ModResourceRegistry::DispatchLease dispatchLease;
            if (registry->TryEnterDispatch(token, dispatchLease)) {
                InitialPendingReset resetGuard{this, record.get()};
                InvocationScope scope;
                const BML_DataShareEvent event = MakeEvent(
                    record->Key.c_str(), initialVersion, initialSnapshot,
                    BML_DATASHARE_EVENT_SET, BML_DATASHARE_EVENT_INITIAL);
                InvokeWatchCallbackNoexcept(record->Callback, &event, record->UserData);
                dispatchLease.Release();

                for (;;) {
                    DeferredEvent nextEvent;
                    {
                        std::lock_guard<std::mutex> lock(m_Mutex);
                        const auto activeIt = m_Watches.find(watchId);
                        if (activeIt == m_Watches.end() || activeIt->second != record ||
                            record->DeferredAfterInitial.empty()) {
                            record->InitialPending = false;
                            record->DeferredAfterInitial.clear();
                            break;
                        }
                        nextEvent = std::move(record->DeferredAfterInitial.front());
                        record->DeferredAfterInitial.pop_front();
                    }
                    ModResourceRegistry::DispatchLease nextLease;
                    if (!registry->TryEnterDispatch(token, nextLease))
                        break;
                    const BML_DataShareEvent ev = MakeEvent(
                        record->Key.c_str(), nextEvent.Version, nextEvent.Data,
                        nextEvent.Kind, nextEvent.Flags);
                    InvokeWatchCallbackNoexcept(record->Callback, &ev, record->UserData);
                }
            } else {
                std::lock_guard<std::mutex> lock(m_Mutex);
                record->InitialPending = false;
                record->DeferredAfterInitial.clear();
            }
        }

        return BML_OK;
    }

    int DataShareStore::CancelWatch(BML_ModContextHandle ctx, BML_DataShareWatch watch) {
        if (!ctx || watch == BML_DATASHARE_INVALID_WATCH)
            return BML_ERROR_INVALID_HANDLE;

        ModResourceRegistry *registry = nullptr;
        ModResourceRegistry::OwnerLease ownerLease;
        const int leaseStatus = AcquireHostOwnerLease(ctx, true, registry, ownerLease);
        if (leaseStatus != BML_OK)
            return leaseStatus;

        std::shared_ptr<WatchRecord> record;
        std::list<QueuedEvent> droppedEvents;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            const auto found = m_Watches.find(watch);
            if (found == m_Watches.end() || !found->second)
                return BML_ERROR_INVALID_HANDLE;
            record = found->second;
            if (record->Registry != registry || record->OwnerHandle != ctx)
                return BML_ERROR_ACCESS_DENIED;
            RemoveWatchAndQueueLocked(record, droppedEvents);
        }

        const int status =
            record->Registry ? record->Registry->LogicalCancel(record->RegistryToken, ctx)
                             : BML_ERROR_INVALID_HANDLE;
        ReleaseDroppedEvents(droppedEvents);
        return status;
    }

    void DataShareStore::Pump() noexcept {
        std::list<QueuedEvent> batch;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            if (m_GameQueue.empty())
                return;
            batch.swap(m_GameQueue);
            m_PendingByWatch.clear();
        }

        InvocationScope scope;
        for (auto &item : batch) {
            const auto &watch = item.Watch;
            if (!watch || !watch->Registry || watch->RegistryToken == 0) {
                continue;
            }

            ModResourceRegistry::DispatchLease dispatchLease;
            const bool entered =
                watch->Registry->TryEnterDispatch(watch->RegistryToken, dispatchLease);
            if (item.HasQueuedRef) {
                watch->Registry->ReleaseQueuedRef(watch->RegistryToken);
                item.HasQueuedRef = false;
            }
            const bool isTerminal =
                watch->Mode == BML_DATASHARE_WATCH_ONCE ||
                (item.Flags & BML_DATASHARE_EVENT_FINAL) != 0;
            if (!entered || isTerminal) {
                if (entered && isTerminal) {
                    (void) watch->Registry->LogicalCancel(
                        watch->RegistryToken, watch->OwnerHandle);
                }
                std::lock_guard<std::mutex> lock(m_Mutex);
                const auto found = m_Watches.find(watch->WatchId);
                if (found != m_Watches.end() && found->second == watch) {
                    m_Watches.erase(found);
                    RemoveWatchFromIndexLocked(watch);
                }
            }
            if (!entered)
                continue;

            const BML_DataShareEvent event = MakeEvent(
                watch->Key.c_str(), item.Version, item.Data, item.Kind, item.Flags);
            InvokeWatchCallbackNoexcept(watch->Callback, &event, watch->UserData);
        }
    }

} // namespace BML

namespace {

BML::DataShareStore *DataShareStoreFromHandle(BML_DataShare *handle) noexcept {
    return reinterpret_cast<BML::DataShareStore *>(handle);
}

const BML::DataShareStore *DataShareStoreFromHandle(
    const BML_DataShare *handle) noexcept {
    return reinterpret_cast<const BML::DataShareStore *>(handle);
}

} // namespace

extern "C" {

BML_DataShare *BML_CDECL BML_GetDataShare(const char *name) {
    try {
        return reinterpret_cast<BML_DataShare *>(
            BML::DataShareStore::AcquireInstance(name));
    } catch (...) {
        return nullptr;
    }
}

uint32_t BML_CDECL BML_DataShare_AddRef(BML_DataShare *handle) {
    try {
        return handle ? DataShareStoreFromHandle(handle)->AddRef() : 0;
    } catch (...) {
        return 0;
    }
}

uint32_t BML_CDECL BML_DataShare_Release(BML_DataShare *handle) {
    try {
        return handle ? DataShareStoreFromHandle(handle)->Release() : 0;
    } catch (...) {
        return 0;
    }
}

int BML_CDECL BML_DataShare_Set(BML_DataShare *handle, const char *key,
                                const void *data, size_t size) {
    try {
        return (handle && DataShareStoreFromHandle(handle)->Set(key, data, size)) ? 1 : 0;
    } catch (...) {
        return 0;
    }
}

void BML_CDECL BML_DataShare_Remove(BML_DataShare *handle, const char *key) {
    try {
        if (handle)
            DataShareStoreFromHandle(handle)->Remove(key);
    } catch (...) {
    }
}

const void *BML_CDECL BML_DataShare_Get(const BML_DataShare *handle,
                                        const char *key, size_t *outSize) {
    try {
        if (!handle) {
            if (outSize)
                *outSize = 0;
            return nullptr;
        }
        return DataShareStoreFromHandle(handle)->Get(key, outSize);
    } catch (...) {
        if (outSize)
            *outSize = 0;
        return nullptr;
    }
}

int BML_CDECL BML_DataShare_Copy(const BML_DataShare *handle, const char *key,
                                 void *dst, size_t dstSize) {
    try {
        return (handle &&
                DataShareStoreFromHandle(handle)->Copy(key, dst, dstSize))
            ? 1
            : 0;
    } catch (...) {
        return 0;
    }
}

int BML_CDECL BML_DataShare_CopyEx(const BML_DataShare *handle, const char *key,
                                   void *dst, size_t dstSize,
                                   size_t *outFullSize) {
    try {
        if (!handle) {
            if (outFullSize)
                *outFullSize = 0;
            return 0;
        }
        return DataShareStoreFromHandle(handle)->CopyEx(
            key, dst, dstSize, outFullSize);
    } catch (...) {
        if (outFullSize)
            *outFullSize = 0;
        return 0;
    }
}

int BML_CDECL BML_DataShare_Has(const BML_DataShare *handle, const char *key) {
    try {
        const bool present = handle && DataShareStoreFromHandle(handle)->Has(key);
        return present ? 1 : 0;
    } catch (...) {
        return 0;
    }
}

size_t BML_CDECL BML_DataShare_SizeOf(const BML_DataShare *handle, const char *key) {
    try {
        return handle ? DataShareStoreFromHandle(handle)->SizeOf(key) : 0;
    } catch (...) {
        return 0;
    }
}

int BML_CDECL BML_DataShare_Watch(BML_DataShare *handle, BML_ModContextHandle ctx,
                                  const BML_DataShareWatchDesc *desc,
                                  BML_DataShareWatch *outWatch,
                                  uint32_t *outOutcome) {
    if (outWatch)
        *outWatch = BML_DATASHARE_INVALID_WATCH;
    if (outOutcome)
        *outOutcome = BML_DATASHARE_WATCH_ACTIVE;
    if (!handle)
        return BML_ERROR_INVALID_PARAMETER;
    try {
        return DataShareStoreFromHandle(handle)->Watch(ctx, desc, outWatch, outOutcome);
    } catch (const std::bad_alloc &) {
        if (outWatch)
            *outWatch = BML_DATASHARE_INVALID_WATCH;
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        if (outWatch)
            *outWatch = BML_DATASHARE_INVALID_WATCH;
        return BML_ERROR_FAIL;
    }
}

int BML_CDECL BML_DataShare_CancelWatch(BML_DataShare *handle, BML_ModContextHandle ctx,
                                        BML_DataShareWatch watch) {
    if (!handle)
        return BML_ERROR_INVALID_PARAMETER;
    try {
        return DataShareStoreFromHandle(handle)->CancelWatch(ctx, watch);
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

}
