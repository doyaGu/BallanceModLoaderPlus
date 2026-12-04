/**
 * @file DataShare.h
 * @brief Private storage, watch queue, and unified C1 retirement implementation.
 */
#ifndef BML_PRIVATE_DATA_SHARE_H
#define BML_PRIVATE_DATA_SHARE_H

#include <atomic>
#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "BML/DataShare.h"
#include "DataShare/RefCount.h"
#include "Loader/ModResourceRegistry.h"

namespace BML {
    class ModCallFrame;

    class DataShareStore {
    public:
        using AddressValidator = bool (*)(BML_ModContextHandle owner,
                                          const void *callbackAddress,
                                          const void *releaseAddress) noexcept;

        explicit DataShareStore(std::string name);
        ~DataShareStore();

        static bool ValidateKey(const char *key) noexcept;

        std::uint32_t AddRef() const;
        std::uint32_t Release() const;

        bool Set(const char *key, const void *data, std::size_t size);
        void Remove(const char *key);
        const void *Get(const char *key, std::size_t *outSize) const;
        bool Copy(const char *key, void *dst, std::size_t dstSize) const;
        int CopyEx(const char *key, void *dst, std::size_t dstSize,
                   std::size_t *outFullSize) const;
        bool Has(const char *key) const;
        std::size_t SizeOf(const char *key) const;

        int Watch(BML_ModContextHandle ctx,
                  const BML_DataShareWatchDesc *desc,
                  BML_DataShareWatch *outWatch,
                  std::uint32_t *outOutcome);
        int CancelWatch(BML_ModContextHandle ctx, BML_DataShareWatch watch);
        void Pump() noexcept;
        void RetireWatchesForOwner(BML_ModContextHandle owner,
                                   const std::string *ownerId = nullptr) noexcept;
        void DetachWatchesForRegistry(ModResourceRegistry *registry = nullptr) noexcept;

        static DataShareStore *GetInstance(const char *name);
        static DataShareStore *AcquireInstance(const char *name);

        static void SetResourceRegistry(ModResourceRegistry *registry) noexcept;
        static void SetCallFrame(ModCallFrame *frame) noexcept;
        static void SetAddressValidator(AddressValidator validator) noexcept;
        static void PumpAll() noexcept;
        static void RetireOwner(BML_ModContextHandle owner) noexcept;
        static void RetireOwnerById(const std::string &ownerId) noexcept;
        static void ClearHostRuntime(ModResourceRegistry *registry = nullptr) noexcept;
        static void ResetRegistryForTests();

    private:
        struct KeyState {
            bool Present = false;
            std::uint64_t Version = 0;
            std::vector<std::uint8_t> Value;
        };

        struct DeferredEvent {
            std::uint64_t Version = 0;
            std::uint32_t Kind = BML_DATASHARE_EVENT_SET;
            std::uint32_t Flags = BML_DATASHARE_EVENT_NONE;
            std::vector<std::uint8_t> Data;
        };

        struct WatchRecord {
            BML_DataShareWatch WatchId = BML_DATASHARE_INVALID_WATCH;
            BML_ModContextHandle OwnerHandle = 0;
            std::string OwnerId;
            ModResourceRegistry *Registry = nullptr;
            ModResourceRegistry::RegistrationToken RegistryToken = 0;
            std::shared_ptr<std::atomic<bool>> ReleaseArmed;
            std::string Key;
            std::uint32_t Mode = BML_DATASHARE_WATCH_ONCE;
            std::uint32_t Execution = BML_DATASHARE_EXEC_GAME_THREAD;
            std::uint32_t Flags = BML_DATASHARE_WATCH_FLAG_NONE;
            BML_DataShareWatchCallback Callback = nullptr;
            BML_DataShareReleaseCallback Release = nullptr;
            void *UserData = nullptr;
            bool InitialPending = false;
            std::list<DeferredEvent> DeferredAfterInitial;
        };

        struct QueuedEvent {
            std::shared_ptr<WatchRecord> Watch;
            std::uint64_t Version = 0;
            std::uint32_t Kind = BML_DATASHARE_EVENT_SET;
            std::uint32_t Flags = BML_DATASHARE_EVENT_NONE;
            std::vector<std::uint8_t> Data;
            bool HasQueuedRef = false;
        };

        struct InlineDispatch {
            std::shared_ptr<WatchRecord> Watch;
            ModResourceRegistry::OwnerLease Owner;
        };

        class InvocationScope;

        static constexpr std::size_t MaxKeyLength = 255;

        template <class Fn>
        static void ForEachStoreSnapshot(Fn &&fn) noexcept;

        void CollectWatchDispatchesLocked(
            const std::string &keyStr,
            std::uint64_t version,
            std::uint32_t kind,
            const std::vector<std::uint8_t> *data,
            std::vector<InlineDispatch> &inlineDispatches,
            std::vector<std::uint8_t> *outSnapshot);
        void DispatchInlineWatches(
            std::vector<InlineDispatch> &inlineDispatches,
            std::uint64_t version,
            std::uint32_t kind,
            const std::vector<std::uint8_t> &snapshot) noexcept;
        void EnqueueOrUpdateLocked(const std::shared_ptr<WatchRecord> &watch,
                                   std::uint64_t version,
                                   std::uint32_t kind,
                                   std::uint32_t flags,
                                   const std::vector<std::uint8_t> *data);
        void RemoveWatchFromIndexLocked(const std::shared_ptr<WatchRecord> &watch) noexcept;
        void RemoveWatchAndQueueLocked(const std::shared_ptr<WatchRecord> &watch,
                                       std::list<QueuedEvent> &droppedEvents) noexcept;
        static void ReleaseDroppedEvents(std::list<QueuedEvent> &droppedEvents) noexcept;

        mutable std::mutex m_Mutex;
        std::unordered_map<std::string, KeyState> m_Keys;
        std::unordered_map<BML_DataShareWatch, std::shared_ptr<WatchRecord>> m_Watches;
        std::unordered_map<std::string, std::vector<std::shared_ptr<WatchRecord>>> m_KeyWatchIndex;
        std::list<QueuedEvent> m_GameQueue;
        std::unordered_map<BML_DataShareWatch, std::list<QueuedEvent>::iterator> m_PendingByWatch;
        mutable RefCount m_Ref;
        const std::string m_Name;

        static std::mutex s_RegistryMutex;
        static std::unordered_map<std::string, DataShareStore *> s_Registry;
        static std::atomic<BML_DataShareWatch> s_NextWatch;
        static int AcquireHostOwnerLease(BML_ModContextHandle ctx, bool allowFrozen,
                                         ModResourceRegistry *&registry,
                                         ModResourceRegistry::OwnerLease &lease) noexcept;
        static std::mutex s_HostRegistryMutex;
        static ModResourceRegistry *s_ResourceRegistry;
        static std::atomic<ModCallFrame *> s_CallFrame;
        static std::atomic<AddressValidator> s_AddressValidator;
    };
} // namespace BML

#endif // BML_PRIVATE_DATA_SHARE_H
