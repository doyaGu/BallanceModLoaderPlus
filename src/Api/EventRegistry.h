#ifndef BML_API_EVENT_REGISTRY_H
#define BML_API_EVENT_REGISTRY_H

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "BML/Events.h"
#include "Loader/ModResourceRegistry.h"

class ModRecord;

namespace BML::Api {

enum class EventFamily : uint8_t {
    Game = 0,
    Cheat = 1,
    LoadObject = 2,
    LoadScript = 3,
    Command = 4,
    Config = 5,
    Physicalize = 6,
    Unphysicalize = 7,
    UiDraw = 8,
    Count = 9,
};

constexpr size_t kEventFamilyCount = static_cast<size_t>(EventFamily::Count);

const char *EventFamilyName(EventFamily family) noexcept;

class EventRegistry final {
public:
    using ScriptAdapterFn = int (*)(void *userData, BML_ModContextHandle context,
                                    const void *payload) noexcept;

    union NativeCallback {
        BML_GameEventCallback Game;
        BML_CheatEventCallback Cheat;
        BML_LoadObjectEventCallback LoadObject;
        BML_LoadScriptEventCallback LoadScript;
        BML_CommandEventCallback Command;
        BML_ConfigEventCallback Config;
        BML_PhysicalizeEventCallback Physicalize;
        BML_ObjectEventCallback Object;
        BML_UiDrawEventCallback UiDraw;
    };

    struct Entry {
        BML_EventHandle Handle = BML_EVENT_INVALID_HANDLE;
        uint64_t Seq = 0;
        EventFamily Family = EventFamily::Game;
        ModRecord *Owner = nullptr;
        BML_ModContextHandle OwnerContext = 0;
        ModResourceRegistry::RegistrationToken Token = 0;
        uint32_t FilterCode = 0;
        std::string FilterCategory;
        std::string FilterKey;
        bool IsScript = false;
        NativeCallback Native{};
        ScriptAdapterFn Script = nullptr;
        void *UserData = nullptr;
        BML_EventReleaseCallback Release = nullptr;
        std::atomic<bool> Canceled{false};
    };

    struct RegisterRequest {
        EventFamily Family = EventFamily::Game;
        ModRecord *Owner = nullptr;
        BML_ModContextHandle OwnerContext = 0;
        uint32_t FilterCode = 0;
        std::string FilterCategory;
        std::string FilterKey;
        bool IsScript = false;
        NativeCallback Native{};
        ScriptAdapterFn Script = nullptr;
        void *UserData = nullptr;
        BML_EventReleaseCallback Release = nullptr;
    };

    explicit EventRegistry(ModResourceRegistry &resources) noexcept;
    ~EventRegistry() = default;

    EventRegistry(const EventRegistry &) = delete;
    EventRegistry &operator=(const EventRegistry &) = delete;

    [[nodiscard]] int Register(RegisterRequest request, BML_EventHandle &outHandle) noexcept;
    [[nodiscard]] int Unsubscribe(BML_ModContextHandle ownerContext,
                                  BML_EventHandle handle) noexcept;

    void CancelOwner(ModRecord *owner) noexcept;
    void CancelContext(BML_ModContextHandle ownerContext) noexcept;

    [[nodiscard]] bool HasActive(EventFamily family) const noexcept;
    [[nodiscard]] bool HasLiveEntries(ModRecord *owner) const noexcept;
    [[nodiscard]] bool HasLiveEntriesForContext(BML_ModContextHandle ownerContext) const noexcept;
    [[nodiscard]] size_t CountActiveForContext(BML_ModContextHandle ownerContext) const noexcept;
    [[nodiscard]] bool IsHandleActive(BML_ModContextHandle ownerContext,
                                      BML_EventHandle handle) const noexcept;

    void SnapshotOwnerCandidates(EventFamily family,
                                 ModRecord *owner,
                                 std::vector<std::shared_ptr<Entry>> &out) const;

    static bool MatchesFilter(const Entry &entry, const void *payload) noexcept;
    static int InvokeEntry(const Entry &entry, const void *payload) noexcept;

    ModResourceRegistry &Resources() noexcept { return m_Resources; }
    const ModResourceRegistry &Resources() const noexcept { return m_Resources; }

private:
    struct OwnerBucket {
        uint64_t NextSeq = 1;
        std::vector<std::shared_ptr<Entry>> Entries;
    };

    void MarkCanceled(const std::shared_ptr<Entry> &entry) noexcept;
    void RemoveOnFinalRelease(BML_EventHandle handle) noexcept;

    ModResourceRegistry &m_Resources;
    mutable std::mutex m_Mutex;
    std::atomic<uint64_t> m_NextHandle{1};
    std::atomic<uint32_t> m_ActiveCounts[kEventFamilyCount]{};
    std::unordered_map<BML_EventHandle, std::shared_ptr<Entry>> m_ByHandle;
    std::unordered_map<ModRecord *, OwnerBucket> m_Buckets[kEventFamilyCount];
};

} // namespace BML::Api

#endif // BML_API_EVENT_REGISTRY_H
