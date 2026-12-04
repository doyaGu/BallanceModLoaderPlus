#include <BML/Imc.hpp>
#include <BML/Mod.hpp>

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <future>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace {

thread_local bool g_TrackHeapAllocs = false;
thread_local std::size_t g_HeapAllocCount = 0;

struct AllocScope {
    AllocScope() noexcept {
        g_HeapAllocCount = 0;
        g_TrackHeapAllocs = true;
    }
    ~AllocScope() { g_TrackHeapAllocs = false; }
};

void *AllocTracked(std::size_t size) {
    if (g_TrackHeapAllocs)
        ++g_HeapAllocCount;
    if (size == 0)
        size = 1;
    void *ptr = std::malloc(size);
    if (!ptr)
        throw std::bad_alloc();
    return ptr;
}

void FreeTracked(void *ptr) noexcept {
    std::free(ptr);
}

} // namespace

void *operator new(std::size_t size) {
    return AllocTracked(size);
}
void *operator new[](std::size_t size) {
    return AllocTracked(size);
}
void *operator new(std::size_t size, const std::nothrow_t &) noexcept {
    try {
        return AllocTracked(size);
    } catch (...) {
        return nullptr;
    }
}
void *operator new[](std::size_t size, const std::nothrow_t &) noexcept {
    try {
        return AllocTracked(size);
    } catch (...) {
        return nullptr;
    }
}
void operator delete(void *ptr) noexcept {
    FreeTracked(ptr);
}
void operator delete[](void *ptr) noexcept {
    FreeTracked(ptr);
}
void operator delete(void *ptr, std::size_t) noexcept {
    FreeTracked(ptr);
}
void operator delete[](void *ptr, std::size_t) noexcept {
    FreeTracked(ptr);
}
void operator delete(void *ptr, const std::nothrow_t &) noexcept {
    FreeTracked(ptr);
}
void operator delete[](void *ptr, const std::nothrow_t &) noexcept {
    FreeTracked(ptr);
}

namespace {

using namespace std::chrono_literals;

struct CustomPair {
    int32_t A = 0;
    float B = 0.0f;

    friend bool operator==(const CustomPair &lhs, const CustomPair &rhs) noexcept {
        return lhs.A == rhs.A && lhs.B == rhs.B;
    }
};

} // namespace

namespace BML {

template <> struct DataShareCodec<CustomPair> {
    static std::vector<uint8_t> Encode(const CustomPair &value) {
        std::vector<uint8_t> out(sizeof(int32_t) + sizeof(float));
        std::memcpy(out.data(), &value.A, sizeof(value.A));
        std::memcpy(out.data() + sizeof(value.A), &value.B, sizeof(value.B));
        return out;
    }

    static std::optional<CustomPair> Decode(std::span<const uint8_t> bytes) {
        if (bytes.size() != sizeof(int32_t) + sizeof(float))
            return std::nullopt;
        CustomPair out{};
        std::memcpy(&out.A, bytes.data(), sizeof(out.A));
        std::memcpy(&out.B, bytes.data() + sizeof(out.A), sizeof(out.B));
        return out;
    }
};

} // namespace BML

namespace {

struct MockConfigEntry {
    BML_ConfigPropertyHandle Handle = 0;
    std::string Category;
    std::string Key;
    std::string Comment;
    uint32_t Type = BML_CONFIG_TYPE_NONE;
    uint32_t Editor = BML_CONFIG_EDITOR_DEFAULT;
    std::vector<std::string> Choices;
    bool DefaultBool = false;
    int32_t DefaultInt = 0;
    float DefaultFloat = 0.0f;
    std::string DefaultString;
    uint32_t DefaultKey = 0;
    bool ValueBool = false;
    int32_t ValueInt = 0;
    float ValueFloat = 0.0f;
    std::string ValueString;
    uint32_t ValueKey = 0;
};

struct MockDataShareWatchRecord {
    BML_DataShareWatch Id = 0;
    std::string Scope;
    BML_ModContextHandle OwnerHandle = 0;
    std::string Key;
    uint32_t Mode = BML_DATASHARE_WATCH_ONCE;
    uint32_t Execution = BML_DATASHARE_EXEC_GAME_THREAD;
    uint32_t Flags = 0;
    BML_DataShareWatchCallback Callback = nullptr;
    BML_DataShareReleaseCallback Release = nullptr;
    void *UserData = nullptr;
    bool Active = true;
};

struct MockCommandEntry {
    BML_CommandHandle Handle = 0;
    std::string OwnerId;
    BML_CommandDefinition Def{};
    std::string Name;
    std::string Alias;
    std::string Desc;
    std::string Usage;
    std::string Cat;
};

struct MockMenuEntry {
    std::string OwnerId;
    std::string PageId;
    BML_ModMenuPage Page{};
};

struct MockTimerEntry {
    BML_TimerHandle Handle = 0;
    BML_TimerCallback Callback = nullptr;
    void *UserData = nullptr;
    BML_ReleaseCallback Release = nullptr;
};

struct MockHostState {
    std::string OwnerId = "test.phase2";
    BML_ModHandle OwnerHandle = 77;
    BML_ModContextHandle ValidContext = 701;
    std::vector<std::pair<uint32_t, std::string>> Logs;

    // Config mock state
    bool FailNextDeclare = false;
    int DeclareErrorCode = BML_ERROR_FAIL;
    bool FailNextSetDefault = false;
    std::map<std::pair<std::string, std::string>, MockConfigEntry> Configs;
    BML_ConfigPropertyHandle NextConfigHandle = 1;

    // Input mock state
    std::array<BML_InputKeyState, 256> FilteredKeys{};
    std::array<BML_InputKeyState, 256> RawKeys{};
    std::vector<BML_InputKeyEvent> KeyEvents;
    int BlockReleaseCode = BML_OK;
    BML_InputBlockHandle NextBlockHandle = 10;
    uint32_t ActiveBlockCount = 0;
    bool InputPaused = false;

    // Gameplay / Scene / HUD / Time / Speedrun mock state
    BML_GameplayState GameplayState{sizeof(BML_GameplayState), 1, 0, 1};
    bool Cheat = true;
    int ExitCalls = 0;
    std::vector<std::string> HudMessages;
    int HudMode = BML_UI_HUD_TITLE | BML_UI_HUD_FPS | BML_UI_HUD_SR;
    float SpeedrunElapsed = 123.5f;
    bool SpeedrunRunning = false;
    BML_TimeClock Clock{420.0f, 999.0f, 16.0f, 88};
    int SetICCalls = 0;

    // Timer mock state
    BML_TimerHandle NextTimerHandle = 100;
    BML_TimerDefinition LastTimerDef{};
    std::vector<MockTimerEntry> Timers;

    // Command mock state
    std::vector<MockCommandEntry> Commands;
    BML_CommandHandle NextCommandHandle = 200;

    // Menu mock state
    std::vector<MockMenuEntry> MenuPages;

    // DataShare mock state
    std::map<std::string, std::map<std::string, std::vector<uint8_t>>> Stores;
    std::map<std::string, std::map<std::string, uint64_t>> StoreVersions;
    std::vector<MockDataShareWatchRecord> Watches;
    BML_DataShareWatch NextWatchId = 300;
    enum class WatchMockMode { Normal, RejectError, CompleteBeforeReturn };
    WatchMockMode NextWatchMode = WatchMockMode::Normal;
    bool CancelResult = true;
    int DataShareHasCalls = 0;
    int DataShareSizeOfCalls = 0;
    int DataShareCopyExCalls = 0;

    // IMC mock state
    BML_ImcClient NextImcClient = reinterpret_cast<BML_ImcClient>(0x1000);
    std::map<BML_ImcClient, std::string> ImcOwners;
    int ImcOpenCalls = 0;
    int ImcCloseCalls = 0;

    void Reset() {
        OwnerId = "test.phase2";
        OwnerHandle = 77;
        ValidContext = 701;
        Logs.clear();
        FailNextDeclare = false;
        DeclareErrorCode = BML_ERROR_FAIL;
        FailNextSetDefault = false;
        Configs.clear();
        NextConfigHandle = 1;
        FilteredKeys.fill({});
        RawKeys.fill({});
        KeyEvents.clear();
        BlockReleaseCode = BML_OK;
        NextBlockHandle = 10;
        ActiveBlockCount = 0;
        InputPaused = false;
        GameplayState = {sizeof(BML_GameplayState), 1, 0, 1};
        Cheat = true;
        ExitCalls = 0;
        HudMessages.clear();
        HudMode = BML_UI_HUD_TITLE | BML_UI_HUD_FPS | BML_UI_HUD_SR;
        SpeedrunElapsed = 123.5f;
        SpeedrunRunning = false;
        Clock = {420.0f, 999.0f, 16.0f, 88};
        SetICCalls = 0;
        NextTimerHandle = 100;
        LastTimerDef = {};
        Timers.clear();
        Commands.clear();
        NextCommandHandle = 200;
        MenuPages.clear();
        Stores.clear();
        StoreVersions.clear();
        Watches.clear();
        NextWatchId = 300;
        NextWatchMode = WatchMockMode::Normal;
        CancelResult = true;
        DataShareHasCalls = 0;
        DataShareSizeOfCalls = 0;
        DataShareCopyExCalls = 0;
        NextImcClient = reinterpret_cast<BML_ImcClient>(0x1000);
        ImcOwners.clear();
        ImcOpenCalls = 0;
        ImcCloseCalls = 0;
    }
};

MockHostState g_Host;

MockConfigEntry *FindConfigEntry(BML_ConfigPropertyHandle h) {
    for (auto &[_, entry] : g_Host.Configs) {
        if (entry.Handle == h)
            return &entry;
    }
    return nullptr;
}

BML_ConfigValue EntryToWire(const MockConfigEntry &entry, bool isDefault) {
    BML_ConfigValue v{sizeof(v), entry.Type, {}};
    switch (entry.Type) {
    case BML_CONFIG_TYPE_BOOLEAN:
        v.Data.Boolean = (isDefault ? entry.DefaultBool : entry.ValueBool) ? 1u : 0u;
        break;
    case BML_CONFIG_TYPE_INTEGER:
        v.Data.Integer = isDefault ? entry.DefaultInt : entry.ValueInt;
        break;
    case BML_CONFIG_TYPE_FLOAT:
        v.Data.Float = isDefault ? entry.DefaultFloat : entry.ValueFloat;
        break;
    case BML_CONFIG_TYPE_STRING:
        v.Data.String = (isDefault ? entry.DefaultString : entry.ValueString).c_str();
        break;
    case BML_CONFIG_TYPE_KEY:
        v.Data.Key = isDefault ? entry.DefaultKey : entry.ValueKey;
        break;
    default:
        break;
    }
    return v;
}

void AssignEntryValue(MockConfigEntry &entry, const BML_ConfigValue *v, bool isDefault) {
    if (!v)
        return;
    switch (v->Type) {
    case BML_CONFIG_TYPE_BOOLEAN:
        if (isDefault)
            entry.DefaultBool = v->Data.Boolean != 0;
        else
            entry.ValueBool = v->Data.Boolean != 0;
        break;
    case BML_CONFIG_TYPE_INTEGER:
        if (isDefault)
            entry.DefaultInt = v->Data.Integer;
        else
            entry.ValueInt = v->Data.Integer;
        break;
    case BML_CONFIG_TYPE_FLOAT:
        if (isDefault)
            entry.DefaultFloat = v->Data.Float;
        else
            entry.ValueFloat = v->Data.Float;
        break;
    case BML_CONFIG_TYPE_STRING:
        if (isDefault)
            entry.DefaultString = v->Data.String ? v->Data.String : "";
        else
            entry.ValueString = v->Data.String ? v->Data.String : "";
        break;
    case BML_CONFIG_TYPE_KEY:
        if (isDefault)
            entry.DefaultKey = v->Data.Key;
        else
            entry.ValueKey = v->Data.Key;
        break;
    default:
        break;
    }
}

const BML_ModContextInterface g_ContextApi{
    BML_IFACE_HEADER(BML_ModContextInterface, BML_MOD_CONTEXT_INTERFACE_ID, 1, 0),
    BML::Detail::Cdecl<[](BML_ModContextHandle h, BML_ModHandle *out) -> int {
        if (!out)
            return BML_ERROR_INVALID_PARAMETER;
        if (h == 0)
            return BML_ERROR_INVALID_HANDLE;
        *out = g_Host.OwnerHandle;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle h, BML_ModHandle mod, BML_ModVisitor visitor,
                          void *userData) -> int {
        if (h == 0 || mod != g_Host.OwnerHandle)
            return BML_ERROR_INVALID_HANDLE;
        if (!visitor)
            return BML_OK;
        BML_ModDefinition def{sizeof(def), g_Host.OwnerId.c_str(), "Phase 2 Mod", "1.0.0", "BML",
                              "Test",      BML_VERSION,            nullptr,       0,
                              sizeof(BML_ModDependency)};
        BML_ModInfo info{sizeof(info), mod, BML_MOD_KIND_NATIVE, BML_MOD_STATE_LOADED, &def, ""};
        return visitor(userData, &info);
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, BML_ModHandle *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ModVisitor, void *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle h, uint32_t level, const char *msg,
                          size_t len) -> int {
        if (h == 0)
            return BML_ERROR_INVALID_HANDLE;
        g_Host.Logs.emplace_back(level, msg ? std::string(msg, len) : std::string());
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, char *, size_t, size_t *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, char *, size_t, size_t *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, void *, size_t, size_t *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, uint32_t *out) -> int {
        if (out)
            *out = 0;
        return BML_OK;
    }>::Call,
};

const BML_ConfigInterface g_ConfigApi{
    BML_IFACE_HEADER(BML_ConfigInterface, BML_CONFIG_INTERFACE_ID, 1, 0),
    BML::Detail::Cdecl<[](BML_ModContextHandle h, const BML_ConfigPropertyDefinition *def,
                          BML_ConfigPropertyHandle *out) -> int {
        if (h == 0)
            return BML_ERROR_INVALID_HANDLE;
        if (g_Host.FailNextDeclare)
            return g_Host.DeclareErrorCode;
        if (!def || !def->Category || !def->Key || !out)
            return BML_ERROR_INVALID_PARAMETER;
        auto key = std::make_pair(std::string(def->Category), std::string(def->Key));
        auto it = g_Host.Configs.find(key);
        if (it != g_Host.Configs.end()) {
            if (def->DefaultValue && def->DefaultValue->Type != BML_CONFIG_TYPE_NONE &&
                it->second.Type != def->DefaultValue->Type)
                return BML_ERROR_TYPE_MISMATCH;
            *out = it->second.Handle;
            return BML_OK;
        }
        MockConfigEntry entry;
        entry.Handle = g_Host.NextConfigHandle++;
        entry.Category = def->Category;
        entry.Key = def->Key;
        entry.Comment = def->Comment ? def->Comment : "";
        entry.Editor = def->Editor;
        for (size_t i = 0; i < def->ChoiceCount; ++i) {
            if (def->Choices && def->Choices[i])
                entry.Choices.emplace_back(def->Choices[i]);
        }
        if (def->DefaultValue) {
            entry.Type = def->DefaultValue->Type;
            AssignEntryValue(entry, def->DefaultValue, true);
            AssignEntryValue(entry, def->DefaultValue, false);
        }
        *out = entry.Handle;
        g_Host.Configs.emplace(std::move(key), std::move(entry));
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle h, const char *cat, const char *key,
                          BML_ConfigPropertyHandle *out) -> int {
        if (h == 0 || !cat || !key || !out)
            return BML_ERROR_INVALID_PARAMETER;
        auto it = g_Host.Configs.find({cat, key});
        if (it == g_Host.Configs.end())
            return BML_ERROR_NOT_FOUND;
        *out = it->second.Handle;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle h, BML_ConfigPropertyHandle prop,
                          BML_ConfigPropertyVisitor visitor, void *userData) -> int {
        if (h == 0)
            return BML_ERROR_INVALID_HANDLE;
        auto *entry = FindConfigEntry(prop);
        if (!entry)
            return BML_ERROR_INVALID_HANDLE;
        if (!visitor)
            return BML_OK;
        BML_ConfigValue defVal = EntryToWire(*entry, true);
        BML_ConfigValue curVal = EntryToWire(*entry, false);
        std::vector<const char *> ptrs;
        for (const auto &c : entry->Choices)
            ptrs.push_back(c.c_str());
        BML_ConfigPropertyDefinition def{sizeof(def),
                                         entry->Category.c_str(),
                                         entry->Key.c_str(),
                                         &defVal,
                                         entry->Comment.c_str(),
                                         entry->Editor,
                                         ptrs.empty() ? nullptr : ptrs.data(),
                                         ptrs.size()};
        BML_ConfigPropertyInfo info{sizeof(info), entry->Handle, &def, &curVal};
        return visitor(userData, &info);
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle h, BML_ConfigPropertyHandle prop,
                          const BML_ConfigValue *val) -> int {
        if (h == 0)
            return BML_ERROR_INVALID_HANDLE;
        auto *entry = FindConfigEntry(prop);
        if (!entry || !val)
            return BML_ERROR_INVALID_HANDLE;
        if (entry->Type != val->Type)
            return BML_ERROR_TYPE_MISMATCH;
        AssignEntryValue(*entry, val, false);
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle h, BML_ConfigPropertyHandle prop,
                          const BML_ConfigValue *val) -> int {
        if (h == 0)
            return BML_ERROR_INVALID_HANDLE;
        if (g_Host.FailNextSetDefault)
            return BML_ERROR_FAIL;
        auto *entry = FindConfigEntry(prop);
        if (!entry || !val)
            return BML_ERROR_INVALID_HANDLE;
        if (entry->Type != val->Type)
            return BML_ERROR_TYPE_MISMATCH;
        AssignEntryValue(*entry, val, true);
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ConfigPropertyHandle prop,
                          const char *comment) -> int {
        auto *entry = FindConfigEntry(prop);
        if (!entry)
            return BML_ERROR_INVALID_HANDLE;
        entry->Comment = comment ? comment : "";
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ConfigPropertyHandle prop,
                          uint32_t editor) -> int {
        auto *entry = FindConfigEntry(prop);
        if (!entry)
            return BML_ERROR_INVALID_HANDLE;
        entry->Editor = editor;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ConfigPropertyHandle prop,
                          const char *const *choices, size_t count) -> int {
        auto *entry = FindConfigEntry(prop);
        if (!entry)
            return BML_ERROR_INVALID_HANDLE;
        entry->Choices.clear();
        for (size_t i = 0; i < count; ++i)
            entry->Choices.emplace_back(choices[i]);
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, const char *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *cat, uint32_t *out) -> int {
        if (!out)
            return BML_ERROR_INVALID_PARAMETER;
        *out = 0;
        for (const auto &[k, _] : g_Host.Configs) {
            if (k.first == cat) {
                *out = 1;
                break;
            }
        }
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *cat, const char *key,
                          uint32_t *out) -> int {
        if (!out)
            return BML_ERROR_INVALID_PARAMETER;
        *out = g_Host.Configs.contains({cat, key}) ? 1u : 0u;
        return BML_OK;
    }>::Call,
};

const BML_InputInterface g_InputApi{
    BML_IFACE_HEADER(BML_InputInterface, BML_INPUT_INTERFACE_ID, 1, 0),
    BML::Detail::Cdecl<[](BML_ModContextHandle h, uint32_t flags,
                          BML_InputKeyboardState *out) -> int {
        if (h == 0 || !out)
            return BML_ERROR_INVALID_HANDLE;
        out->StructSize = BML_INPUT_KEYBOARD_STATE_1_0_SIZE;
        out->Attached = 1;
        out->RepetitionEnabled = 0;
        const bool raw = (flags & BML_INPUT_RAW) != 0;
        out->Keys = raw ? g_Host.RawKeys.data() : g_Host.FilteredKeys.data();
        out->KeyCount = 256;
        out->Events = g_Host.KeyEvents.data();
        out->EventCount = g_Host.KeyEvents.size();
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, BML_InputMouseState *out) -> int {
        if (!out)
            return BML_ERROR_INVALID_PARAMETER;
        out->Attached = 1;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, uint32_t,
                          BML_InputJoystickState *out) -> int {
        if (!out)
            return BML_ERROR_INVALID_PARAMETER;
        out->Attached = 1;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, char *buf, size_t cap,
                          size_t *req) -> int {
        const char *name = "A";
        if (req)
            *req = 2;
        if (buf && cap >= 2)
            std::memcpy(buf, name, 2);
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, uint32_t *out) -> int {
        if (out)
            *out = BML_KEY_A;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle h, uint32_t, BML_InputBlockHandle *out) -> int {
        if (h == 0 || !out)
            return BML_ERROR_INVALID_HANDLE;
        *out = g_Host.NextBlockHandle++;
        ++g_Host.ActiveBlockCount;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle h, BML_InputBlockHandle) -> int {
        if (h == 0)
            return BML_ERROR_INVALID_HANDLE;
        if (g_Host.BlockReleaseCode != BML_OK)
            return g_Host.BlockReleaseCode;
        if (g_Host.ActiveBlockCount > 0)
            --g_Host.ActiveBlockCount;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, uint32_t *out) -> int {
        if (out)
            *out = g_Host.ActiveBlockCount;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t pause) -> int {
        g_Host.InputPaused = pause != 0;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_InputCursorState *out) -> int {
        if (out)
            out->Visible = 1;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t) -> int { return BML_OK; }>::Call,
};

const BML_UIInterfaceV2 g_UiApi{
    BML_IFACE_HEADER(BML_UIInterfaceV2, BML_UI_INTERFACE_ID, BML_UI_INTERFACE_MAJOR,
                     BML_UI_INTERFACE_MINOR),
    BML::Detail::Cdecl<[](BML_UIHUDState *out) -> int {
        if (!out || out->StructSize < BML_UI_HUD_STATE_2_0_SIZE)
            return BML_ERROR_INVALID_PARAMETER;
        out->StructSize = BML_UI_HUD_STATE_2_0_SIZE;
        out->ConfiguredMode = g_Host.HudMode;
        out->EffectiveMode = g_Host.HudMode;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](const char *msg) -> int {
        g_Host.HudMessages.emplace_back(msg ? msg : "");
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[]() -> int {
        g_Host.HudMessages.clear();
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, int mode) -> int {
        g_Host.HudMode = mode;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, uint32_t) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_UIInputCapture *out) -> int {
        if (!out || out->StructSize < BML_UI_INPUT_CAPTURE_2_0_SIZE)
            return BML_ERROR_INVALID_PARAMETER;
        out->StructSize = BML_UI_INPUT_CAPTURE_2_0_SIZE;
        out->WantCaptureMouse = 0;
        out->WantCaptureKeyboard = 0;
        return BML_OK;
    }>::Call,
};

const BML_GameplayInterface g_GameplayApi{
    BML_IFACE_HEADER(BML_GameplayInterface, BML_GAMEPLAY_INTERFACE_ID, 1, 0),
    BML::Detail::Cdecl<[](BML_GameplayLevelState *out) -> int {
        if (out)
            out->Id = 3;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_GameplayEnergyState *out) -> int {
        if (out)
            out->Lives = 4;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](size_t *out) -> int {
        if (out)
            *out = 0;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](size_t, BML_GameplayCatalogEntry *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](size_t *out) -> int {
        if (out)
            *out = 0;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](size_t, BML_GameplayCheckpoint *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](size_t *out) -> int {
        if (out)
            *out = 0;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](size_t, BML_GameplayResetpoint *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](int *out) -> int {
        if (out)
            *out = 1000;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](int *out) -> int {
        if (out)
            *out = g_Host.Cheat ? 1 : 0;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_BallTypeDefinition *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_FloorTypeDefinition *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_ModulBallDefinition *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_ModulConvexDefinition *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_TrafoDefinition *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_ModulDefinition *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_GameplayState *out) -> int {
        if (!out)
            return BML_ERROR_INVALID_PARAMETER;
        *out = g_Host.GameplayState;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t en) -> int {
        g_Host.Cheat = en != 0;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle) -> int {
        ++g_Host.ExitCalls;
        return BML_OK;
    }>::Call,
};

const BML_SceneInterface g_SceneApi{
    BML_IFACE_HEADER(BML_SceneInterface, BML_SCENE_INTERFACE_ID, BML_SCENE_INTERFACE_MAJOR,
                     BML_SCENE_INTERFACE_MINOR),
    BML::Detail::Cdecl<[](BML_ObjectRef, BML_SceneObjectInfo *) -> int {
        return BML_ERROR_OBJECT_INVALID;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ObjectRef, BML_SceneEntityTransform *) -> int {
        return BML_ERROR_OBJECT_INVALID;
    }>::Call,
    BML::Detail::Cdecl<[](const char *, BML_ObjectRef *out) -> int {
        if (out)
            *out = {1, 2, 3};
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](const char *, int, BML_ObjectRef *out) -> int {
        if (out)
            *out = {};
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ObjectRef, uint32_t) -> int {
        ++g_Host.SetICCalls;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ObjectRef, uint32_t) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ObjectRef, uint32_t, uint32_t) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t) -> int { return BML_OK; }>::Call,
};

const BML_SpeedrunInterfaceV2 g_SpeedrunApi{
    BML_IFACE_HEADER(BML_SpeedrunInterfaceV2, BML_SPEEDRUN_INTERFACE_ID,
                     BML_SPEEDRUN_INTERFACE_MAJOR, BML_SPEEDRUN_INTERFACE_MINOR),
    BML::Detail::Cdecl<[](BML_SpeedrunTimerState *out) -> int {
        if (!out)
            return BML_ERROR_INVALID_PARAMETER;
        out->ElapsedTime = g_Host.SpeedrunElapsed;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[]() -> int {
        g_Host.SpeedrunRunning = true;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[]() -> int {
        g_Host.SpeedrunRunning = false;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[]() -> int {
        g_Host.SpeedrunElapsed = 0.0f;
        return BML_OK;
    }>::Call,
};

const BML_TimeInterface g_TimeApi{
    BML_IFACE_HEADER(BML_TimeInterface, BML_TIME_INTERFACE_ID, 1, 0),
    BML::Detail::Cdecl<[](BML_TimeClock *out) -> int {
        if (!out)
            return BML_ERROR_INVALID_PARAMETER;
        *out = g_Host.Clock;
        return BML_OK;
    }>::Call,
};

const BML_TimerInterface g_TimerApi{
    BML_IFACE_HEADER(BML_TimerInterface, BML_TIMER_INTERFACE_ID, 1, 0),
    BML::Detail::Cdecl<[](BML_ModContextHandle h, const BML_TimerDefinition *def,
                          BML_TimerCallback cb, void *userData, BML_ReleaseCallback release,
                          BML_TimerHandle *out) -> int {
        if (h == 0 || !def || !out)
            return BML_ERROR_INVALID_PARAMETER;
        if (def->TimeBase == BML_TIMER_TIMEBASE_TIME &&
            (!std::isfinite(def->DelayMs) || def->DelayMs < 0.0))
            return BML_ERROR_INVALID_PARAMETER;
        g_Host.LastTimerDef = *def;
        *out = g_Host.NextTimerHandle++;
        g_Host.Timers.push_back({*out, cb, userData, release});
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_TimerHandle, BML_TimerVisitor, void *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_TimerHandle handle) -> int {
        for (auto it = g_Host.Timers.begin(); it != g_Host.Timers.end(); ++it) {
            if (it->Handle == handle) {
                if (it->Release)
                    it->Release(it->UserData);
                g_Host.Timers.erase(it);
                return BML_OK;
            }
        }
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_TimerHandle) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_TimerHandle) -> int { return BML_OK; }>::Call,
};

const BML_CommandInterfaceV2 g_CommandApi{
    BML_IFACE_HEADER(BML_CommandInterfaceV2, BML_COMMAND_INTERFACE_ID,
                     BML_COMMAND_INTERFACE_MAJOR, BML_COMMAND_INTERFACE_MINOR),
    BML::Detail::Cdecl<[](BML_ModContextHandle ctx, const BML_CommandDefinition *def,
                          BML_CommandHandle *out) -> int {
        if (!ctx || !def || !def->Name || !out)
            return BML_ERROR_INVALID_PARAMETER;
        MockCommandEntry e;
        e.Handle = g_Host.NextCommandHandle++;
        e.OwnerId = (ctx == g_Host.ValidContext) ? g_Host.OwnerId : "";
        e.Name = def->Name;
        e.Alias = def->Alias ? def->Alias : "";
        e.Desc = def->Description ? def->Description : "";
        e.Usage = def->Usage ? def->Usage : "";
        e.Cat = def->Category ? def->Category : "";
        e.Def = *def;
        *out = e.Handle;
        g_Host.Commands.push_back(std::move(e));
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle ctx, BML_CommandHandle handle) -> int {
        if (!ctx)
            return BML_ERROR_INVALID_HANDLE;
        for (auto it = g_Host.Commands.begin(); it != g_Host.Commands.end(); ++it) {
            if (it->Handle == handle) {
                if (it->Def.Release)
                    it->Def.Release(it->Def.UserData);
                g_Host.Commands.erase(it);
                return BML_OK;
            }
        }
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_CommandHandle, int) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_CommandVisitor, void *) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](const char *, BML_CommandVisitor, void *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](const char *, int *outStatus) -> int {
        if (outStatus)
            *outStatus = 0;
        return BML_OK;
    }>::Call,
};

const BML_ModMenuInterfaceV2 g_MenuApi{
    BML_IFACE_HEADER(BML_ModMenuInterfaceV2, BML_MOD_MENU_INTERFACE_ID,
                     BML_MOD_MENU_INTERFACE_MAJOR, BML_MOD_MENU_INTERFACE_MINOR),
    BML::Detail::Cdecl<[](BML_ModContextHandle ctx, const BML_ModMenuPage *page) -> int {
        if (!ctx || !page || !page->Id)
            return BML_ERROR_INVALID_PARAMETER;
        const std::string ownerId = (ctx == g_Host.ValidContext) ? g_Host.OwnerId : "";
        g_Host.MenuPages.push_back({ownerId, page->Id, *page});
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle ctx, const char *pageId) -> int {
        if (!ctx || !pageId)
            return BML_ERROR_INVALID_PARAMETER;
        const std::string ownerId = (ctx == g_Host.ValidContext) ? g_Host.OwnerId : "";
        for (auto it = g_Host.MenuPages.begin(); it != g_Host.MenuPages.end(); ++it) {
            if (it->OwnerId == ownerId && it->PageId == pageId) {
                if (it->Page.Release)
                    it->Page.Release(it->Page.UserData);
                g_Host.MenuPages.erase(it);
                return BML_OK;
            }
        }
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle) -> int { return BML_OK; }>::Call,
};

struct MockDataShare {
    std::string Scope;
    std::atomic<uint32_t> RefCount{1};
};

struct ProbeMod final : BML::Mod::Instance {
    void OnLoad(const BML::Context &) override {}
};

struct DummyImcClient final : public BML::Imc::ClientBase<1> {
    static constexpr BML::Imc::RouteBinding kRoutes[1] = {
        {BML::Imc::RouteKind::Topic, "phase2.test.topic"},
    };
    DummyImcClient() noexcept : BML::Imc::ClientBase<1>(kRoutes) {}
};

// Compile-time negative checks required by Phase 2.
template <class Cfg, class Arg>
concept CanCallConfigBool = requires(const Cfg &cfg, Arg &&arg) {
    cfg.Bool("c", "k", std::forward<Arg>(arg));
};
template <class BoolHandle, class Arg>
concept CanCallBoolSet = requires(BoolHandle &b, Arg &&arg) { b.Set(std::forward<Arg>(arg)); };
template <class BoolHandle, class Arg>
concept CanCallBoolSetDefault = requires(BoolHandle &b, Arg &&arg) {
    b.SetDefault(std::forward<Arg>(arg));
};
template <class In> concept CanCallInputIsPaused = requires(const In &in) { in.IsPaused(); };
template <class Ds, class T>
concept CanCallDataShareSet = requires(const Ds &ds, T v) { ds.Set("k", v); };
template <class Ev>
concept CanCallRequestEventHasValue = requires(const Ev &ev) { ev.HasValue(); };
template <class Ev>
concept CanCallRequestEventHasBytes = requires(const Ev &ev) { ev.HasBytes(); };
template <class R> concept CanMoveValueFromConstResult = requires(const R r) { std::move(r).Value(); };
template <class R>
concept CanMoveValueOrFromConstResult = requires(const R r) { std::move(r).ValueOr(0); };

static_assert(!CanCallConfigBool<BML::Config::View, const char (&)[5]>);
static_assert(!CanCallConfigBool<BML::Config::View, int>);
static_assert(!CanCallConfigBool<BML::Config::View, std::nullptr_t>);
static_assert(CanCallConfigBool<BML::Config::View, bool>);

static_assert(!CanCallBoolSet<BML::Config::Bool, const char (&)[5]>);
static_assert(!CanCallBoolSet<BML::Config::Bool, int>);
static_assert(!CanCallBoolSet<BML::Config::Bool, std::nullptr_t>);
static_assert(CanCallBoolSet<BML::Config::Bool, bool>);

static_assert(!CanCallBoolSetDefault<BML::Config::Bool, const char (&)[5]>);
static_assert(!CanCallBoolSetDefault<BML::Config::Bool, int>);
static_assert(!CanCallBoolSetDefault<BML::Config::Bool, std::nullptr_t>);
static_assert(CanCallBoolSetDefault<BML::Config::Bool, bool>);

static_assert(!CanCallInputIsPaused<BML::Input::View>);

static_assert(!CanCallDataShareSet<BML::DataShare::View, int *>);
static_assert(!CanCallDataShareSet<BML::DataShare::View, void *>);
struct UnserializableStruct {
    int X;
};
static_assert(!CanCallDataShareSet<BML::DataShare::View, UnserializableStruct>);
static_assert(CanCallDataShareSet<BML::DataShare::View, CustomPair>);
static_assert(CanCallRequestEventHasValue<BML::DataShare::Event>);
static_assert(CanCallRequestEventHasBytes<BML::DataShare::Event>);

static_assert(!CanMoveValueFromConstResult<BML::Result<int>>);
static_assert(!CanMoveValueOrFromConstResult<BML::Result<int>>);

class Phase2ServicesTest : public ::testing::Test {
protected:
    void SetUp() override {
        g_Host.Reset();
        ASSERT_EQ(BML::Mod::Detail::Export<ProbeMod>::CreateWithOwner(
                      g_Host.ValidContext, g_Host.OwnerId, &m_Slot),
                  BML_OK);
        ASSERT_EQ(BML::Mod::Detail::Export<ProbeMod>::OnLoad(m_Slot, g_Host.ValidContext), BML_OK);
        m_Gen = static_cast<BML::Mod::Detail::ModSlot<ProbeMod> *>(m_Slot)->Base.Generation;
    }

    void TearDown() override {
        if (m_Slot) {
            (void)BML::Mod::Detail::Export<ProbeMod>::OnUnload(m_Slot, g_Host.ValidContext);
            BML::Mod::Detail::Export<ProbeMod>::Destroy(m_Slot);
            m_Slot = nullptr;
        }
    }

    BML::Context Ctx() const noexcept {
        return BML::Mod::Detail::ContextAccess::Make(g_Host.ValidContext, m_Gen);
    }

    void *m_Slot = nullptr;
    uint64_t m_Gen = 0;
};

} // namespace

int BML_CDECL BML_GetInterface(const char *id, uint16_t major, const void **out) {
    if (!id || !out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = nullptr;
    const void *table = nullptr;
    uint16_t expectedMajor = 1;
    if (std::strcmp(id, BML_MOD_CONTEXT_INTERFACE_ID) == 0)
        table = &g_ContextApi;
    else if (std::strcmp(id, BML_CONFIG_INTERFACE_ID) == 0)
        table = &g_ConfigApi;
    else if (std::strcmp(id, BML_INPUT_INTERFACE_ID) == 0)
        table = &g_InputApi;
    else if (std::strcmp(id, BML_UI_INTERFACE_ID) == 0) {
        table = &g_UiApi;
        expectedMajor = BML_UI_INTERFACE_MAJOR;
    } else if (std::strcmp(id, BML_GAMEPLAY_INTERFACE_ID) == 0)
        table = &g_GameplayApi;
    else if (std::strcmp(id, BML_SCENE_INTERFACE_ID) == 0)
        table = &g_SceneApi;
    else if (std::strcmp(id, BML_SPEEDRUN_INTERFACE_ID) == 0) {
        table = &g_SpeedrunApi;
        expectedMajor = BML_SPEEDRUN_INTERFACE_MAJOR;
    } else if (std::strcmp(id, BML_TIME_INTERFACE_ID) == 0)
        table = &g_TimeApi;
    else if (std::strcmp(id, BML_TIMER_INTERFACE_ID) == 0)
        table = &g_TimerApi;
    else if (std::strcmp(id, BML_COMMAND_INTERFACE_ID) == 0) {
        table = &g_CommandApi;
        expectedMajor = BML_COMMAND_INTERFACE_MAJOR;
    } else if (std::strcmp(id, BML_MOD_MENU_INTERFACE_ID) == 0) {
        table = &g_MenuApi;
        expectedMajor = BML_MOD_MENU_INTERFACE_MAJOR;
    } else
        return BML_ERROR_NOT_FOUND;
    if (major != expectedMajor)
        return BML_ERROR_VERSION_MISMATCH;
    *out = table;
    return BML_OK;
}

BML_DataShare *BML_CDECL BML_GetDataShare(const char *name) {
    return reinterpret_cast<BML_DataShare *>(new MockDataShare{name ? name : "", 1});
}

uint32_t BML_CDECL BML_DataShare_AddRef(BML_DataShare *handle) {
    if (!handle)
        return 0;
    auto *ds = reinterpret_cast<MockDataShare *>(handle);
    return ds->RefCount.fetch_add(1, std::memory_order_relaxed) + 1;
}

uint32_t BML_CDECL BML_DataShare_Release(BML_DataShare *handle) {
    if (!handle)
        return 0;
    auto *ds = reinterpret_cast<MockDataShare *>(handle);
    const uint32_t remaining = ds->RefCount.fetch_sub(1, std::memory_order_acq_rel) - 1;
    if (remaining == 0)
        delete ds;
    return remaining;
}

int BML_CDECL BML_DataShare_Set(BML_DataShare *handle, const char *key, const void *data,
                                size_t size) {
    if (!handle || !key || !*key)
        return 0;
    auto *ds = reinterpret_cast<MockDataShare *>(handle);
    std::vector<uint8_t> bytes;
    if (size > 0) {
        if (!data)
            return 0;
        bytes.assign(static_cast<const uint8_t *>(data),
                     static_cast<const uint8_t *>(data) + size);
    }
    g_Host.Stores[ds->Scope][key] = bytes;
    const uint64_t version = ++g_Host.StoreVersions[ds->Scope][key];

    for (size_t i = 0; i < g_Host.Watches.size(); ++i) {
        auto &watch = g_Host.Watches[i];
        if (!watch.Active || watch.Scope != ds->Scope || watch.Key != key)
            continue;
        const bool isOnce = (watch.Mode == BML_DATASHARE_WATCH_ONCE);
        if (isOnce)
            watch.Active = false;
        BML_DataShareEvent ev{
            sizeof(BML_DataShareEvent),
            key,
            version,
            bytes.empty() ? nullptr : bytes.data(),
            bytes.size(),
            BML_DATASHARE_EVENT_SET,
            isOnce ? BML_DATASHARE_EVENT_FINAL : BML_DATASHARE_EVENT_NONE,
        };
        watch.Callback(&ev, watch.UserData);
        if (isOnce && watch.Release)
            watch.Release(watch.UserData);
    }
    return 1;
}

void BML_CDECL BML_DataShare_Remove(BML_DataShare *handle, const char *key) {
    if (!handle || !key)
        return;
    auto *ds = reinterpret_cast<MockDataShare *>(handle);
    g_Host.Stores[ds->Scope].erase(key);
    const uint64_t version = ++g_Host.StoreVersions[ds->Scope][key];
    for (size_t i = 0; i < g_Host.Watches.size(); ++i) {
        auto &watch = g_Host.Watches[i];
        if (!watch.Active || watch.Scope != ds->Scope || watch.Key != key)
            continue;
        const bool isOnce = (watch.Mode == BML_DATASHARE_WATCH_ONCE);
        if (isOnce)
            watch.Active = false;
        BML_DataShareEvent ev{
            sizeof(BML_DataShareEvent),
            key,
            version,
            nullptr,
            0,
            BML_DATASHARE_EVENT_REMOVE,
            isOnce ? BML_DATASHARE_EVENT_FINAL : BML_DATASHARE_EVENT_NONE,
        };
        watch.Callback(&ev, watch.UserData);
        if (isOnce && watch.Release)
            watch.Release(watch.UserData);
    }
}

int BML_CDECL BML_DataShare_Has(const BML_DataShare *handle, const char *key) {
    ++g_Host.DataShareHasCalls;
    if (!handle || !key)
        return 0;
    const auto *ds = reinterpret_cast<const MockDataShare *>(handle);
    auto s = g_Host.Stores.find(ds->Scope);
    return s != g_Host.Stores.end() && s->second.contains(key) ? 1 : 0;
}

size_t BML_CDECL BML_DataShare_SizeOf(const BML_DataShare *handle, const char *key) {
    ++g_Host.DataShareSizeOfCalls;
    if (!handle || !key)
        return 0;
    const auto *ds = reinterpret_cast<const MockDataShare *>(handle);
    auto s = g_Host.Stores.find(ds->Scope);
    if (s == g_Host.Stores.end())
        return 0;
    auto k = s->second.find(key);
    return k == s->second.end() ? 0 : k->second.size();
}

int BML_CDECL BML_DataShare_CopyEx(const BML_DataShare *handle, const char *key, void *dst,
                                   size_t dstSize, size_t *outFullSize) {
    ++g_Host.DataShareCopyExCalls;
    if (outFullSize)
        *outFullSize = 0;
    if (!handle || !key)
        return 0;
    const auto *ds = reinterpret_cast<const MockDataShare *>(handle);
    auto s = g_Host.Stores.find(ds->Scope);
    if (s == g_Host.Stores.end())
        return 0;
    auto k = s->second.find(key);
    if (k == s->second.end())
        return 0;
    if (outFullSize)
        *outFullSize = k->second.size();
    if (dstSize < k->second.size())
        return -static_cast<int>(k->second.size());
    if (!k->second.empty() && dst)
        std::memcpy(dst, k->second.data(), k->second.size());
    return 1;
}

int BML_CDECL BML_DataShare_Watch(BML_DataShare *handle, BML_ModContextHandle ctx,
                                  const BML_DataShareWatchDesc *desc,
                                  BML_DataShareWatch *outWatch, uint32_t *outOutcome) {
    if (outWatch)
        *outWatch = BML_DATASHARE_INVALID_WATCH;
    if (outOutcome)
        *outOutcome = BML_DATASHARE_WATCH_ACTIVE;
    if (!handle || !desc || !desc->Key || !desc->Callback)
        return BML_ERROR_INVALID_PARAMETER;
    if (desc->StructSize != sizeof(BML_DataShareWatchDesc))
        return BML_ERROR_VERSION_MISMATCH;
    if (!ctx)
        return BML_ERROR_INVALID_HANDLE;
    if (g_Host.NextWatchMode == MockHostState::WatchMockMode::RejectError)
        return BML_ERROR_ACCESS_DENIED;

    auto *ds = reinterpret_cast<MockDataShare *>(handle);
    auto s = g_Host.Stores.find(ds->Scope);
    if (s != g_Host.Stores.end()) {
        auto k = s->second.find(desc->Key);
        if (k != s->second.end() && desc->Mode == BML_DATASHARE_WATCH_ONCE) {
            const uint64_t version = g_Host.StoreVersions[ds->Scope][desc->Key];
            BML_DataShareEvent ev{
                sizeof(BML_DataShareEvent),
                desc->Key,
                version,
                k->second.empty() ? nullptr : k->second.data(),
                k->second.size(),
                BML_DATASHARE_EVENT_SET,
                BML_DATASHARE_EVENT_INITIAL | BML_DATASHARE_EVENT_FINAL,
            };
            if (desc->Execution == BML_DATASHARE_EXEC_CALLER_THREAD) {
                desc->Callback(&ev, desc->UserData);
                if (desc->Release)
                    desc->Release(desc->UserData);
                if (outOutcome)
                    *outOutcome = BML_DATASHARE_WATCH_ALREADY_COMPLETED;
                return BML_OK;
            }
            const BML_DataShareWatch watchId = g_Host.NextWatchId++;
            if (outWatch)
                *outWatch = watchId;
            if (outOutcome)
                *outOutcome = BML_DATASHARE_WATCH_ACTIVE;
            desc->Callback(&ev, desc->UserData);
            if (desc->Release)
                desc->Release(desc->UserData);
            return BML_OK;
        }
    }

    const BML_DataShareWatch watchId = g_Host.NextWatchId++;
    g_Host.Watches.push_back({watchId, ds->Scope, ctx, desc->Key, desc->Mode, desc->Execution,
                              desc->Flags, desc->Callback, desc->Release, desc->UserData, true});
    if (outWatch)
        *outWatch = watchId;
    if (outOutcome)
        *outOutcome = BML_DATASHARE_WATCH_ACTIVE;

    if (desc->Mode == BML_DATASHARE_WATCH_CONTINUOUS &&
        (desc->Flags & BML_DATASHARE_WATCH_FLAG_EMIT_INITIAL) != 0 &&
        s != g_Host.Stores.end()) {
        auto k = s->second.find(desc->Key);
        if (k != s->second.end()) {
            const uint64_t version = g_Host.StoreVersions[ds->Scope][desc->Key];
            BML_DataShareEvent ev{
                sizeof(BML_DataShareEvent),
                desc->Key,
                version,
                k->second.empty() ? nullptr : k->second.data(),
                k->second.size(),
                BML_DATASHARE_EVENT_SET,
                BML_DATASHARE_EVENT_INITIAL,
            };
            desc->Callback(&ev, desc->UserData);
        }
    }

    if (g_Host.NextWatchMode == MockHostState::WatchMockMode::CompleteBeforeReturn) {
        const uint8_t payload[] = {9, 8};
        (void)BML_DataShare_Set(handle, desc->Key, payload, sizeof(payload));
    }
    return BML_OK;
}

int BML_CDECL BML_DataShare_CancelWatch(BML_DataShare *handle, BML_ModContextHandle ctx,
                                        BML_DataShareWatch watch) {
    if (!handle)
        return BML_ERROR_INVALID_PARAMETER;
    if (!ctx || watch == BML_DATASHARE_INVALID_WATCH)
        return BML_ERROR_INVALID_HANDLE;
    if (!g_Host.CancelResult)
        return BML_ERROR_BUSY;
    for (auto &entry : g_Host.Watches) {
        if (entry.Id == watch && entry.OwnerHandle == ctx && entry.Active) {
            entry.Active = false;
            if (entry.Release)
                entry.Release(entry.UserData);
            return BML_OK;
        }
    }
    return BML_ERROR_INVALID_HANDLE;
}

int BML_CDECL BML_Imc_OpenClient(BML_ModContextHandle ctx, BML_ImcClient *outClient) {
    if (!ctx)
        return BML_ERROR_INVALID_HANDLE;
    if (!outClient)
        return BML_ERROR_INVALID_PARAMETER;
    ++g_Host.ImcOpenCalls;
    BML_ImcClient client = g_Host.NextImcClient;
    g_Host.NextImcClient =
        reinterpret_cast<BML_ImcClient>(reinterpret_cast<uintptr_t>(client) + 8);
    g_Host.ImcOwners[client] = (ctx == g_Host.ValidContext) ? g_Host.OwnerId : "";
    *outClient = client;
    return BML_OK;
}

int BML_CDECL BML_Imc_CloseClient(BML_ImcClient client) {
    if (!client)
        return BML_ERROR_INVALID_HANDLE;
    ++g_Host.ImcCloseCalls;
    g_Host.ImcOwners.erase(client);
    return BML_OK;
}

int BML_CDECL BML_Imc_GetTopicId(BML_ImcClient client, const char *, BML_ImcTopicId *outId) {
    if (!client || !outId)
        return BML_ERROR_INVALID_PARAMETER;
    *outId = 1;
    return BML_OK;
}
int BML_CDECL BML_Imc_GetRpcId(BML_ImcClient, const char *, BML_ImcRpcId *outId) {
    if (outId)
        *outId = 1;
    return BML_OK;
}
int BML_CDECL BML_Imc_GetPayloadTypeId(BML_ImcClient, const char *,
                                       BML_ImcPayloadTypeId *outId) {
    if (outId)
        *outId = 1;
    return BML_OK;
}

namespace {

TEST_F(Phase2ServicesTest, ConfigTypedHandlesChoiceFailureLogDedupAndRollback) {
    auto cfg = Ctx().Config();

    const std::string_view choices[] = {"low", "medium", "high"};
    auto quality = cfg.Choice("Graphics", "Quality", "medium", choices, "Render quality");
    EXPECT_EQ(quality.Get(), "medium");
    auto listed = quality.Choices();
    ASSERT_TRUE(listed);
    EXPECT_EQ(listed.Value(), (std::vector<std::string>{"low", "medium", "high"}));

    // Open-set semantics: values outside declared choices are preserved.
    ASSERT_TRUE(quality.Set("ultra"));
    EXPECT_EQ(quality.Get(), "ultra");
    const std::string_view nextChoices[] = {"low", "high"};
    ASSERT_TRUE(quality.SetChoices(nextChoices));
    EXPECT_EQ(quality.Get(), "ultra");
    EXPECT_EQ(quality.Choices().Value(), (std::vector<std::string>{"low", "high"}));

    // std::span<const std::string> Choice overload
    const std::vector<std::string> strChoices = {"a", "b"};
    auto strChoice = cfg.Choice("Graphics", "StrChoice", "a", std::span<const std::string>(strChoices));
    EXPECT_EQ(strChoice.Get(), "a");
    EXPECT_EQ(strChoice.Choices().Value(), strChoices);

    // Rollback on SetDefault failure preserves fallback.
    auto flag = cfg.Bool("Test", "Flag", true, "Flag comment");
    EXPECT_TRUE(flag.Get());
    g_Host.FailNextSetDefault = true;
    EXPECT_EQ(flag.SetDefault(false).Code(), BML_ERROR_FAIL);
    g_Host.FailNextSetDefault = false;
    // Remove host entry to ensure fallback comes from m_Fallback.
    g_Host.Configs.erase({"Test", "Flag"});
    EXPECT_TRUE(flag.Get());

    // Rate-limited declare-failure log deduplication + dual-handle fallback.
    g_Host.FailNextDeclare = true;
    g_Host.DeclareErrorCode = BML_ERROR_ACCESS_DENIED;
    g_Host.Logs.clear();
    BML::Config::Bool first, second;
    for (int i = 0; i < 8; ++i)
        first = cfg.Bool("Denied", "Opt", true);
    second = cfg.Bool("Denied", "Opt", false);
    EXPECT_EQ(g_Host.Logs.size(), 1u);
    EXPECT_TRUE(first.Get());
    EXPECT_FALSE(second.Get());

    // Embedded-NUL category/key still produces a sanitized declare-failure warning log.
    g_Host.FailNextDeclare = false;
    g_Host.Logs.clear();
    auto nulHandle = cfg.String(std::string_view("Bad\0Cat", 7), "Key", "fallback");
    EXPECT_EQ(nulHandle.Status(), BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(nulHandle.Get(), "fallback");
    ASSERT_EQ(g_Host.Logs.size(), 1u);
    EXPECT_EQ(g_Host.Logs.back().first, BML_LOG_WARN);
    EXPECT_NE(g_Host.Logs.back().second.find("Bad\\0Cat"), std::string::npos);
}

TEST_F(Phase2ServicesTest, InputZeroAllocScalarQueriesAndBlockLifecycle) {
    auto input = Ctx().Input();
    g_Host.FilteredKeys[BML_KEY_A].Down = 1;
    g_Host.FilteredKeys[BML_KEY_A].Pressed = 1;
    g_Host.RawKeys[BML_KEY_B].Toggled = 1;

    // Warm up interface binding outside tracking scope.
    EXPECT_TRUE(input.IsKeyDown(BML::Key::A));

    {
        AllocScope scope;
        EXPECT_TRUE(input.IsKeyDown(BML::Key::A));
        EXPECT_FALSE(input.IsKeyUp(BML::Key::A));
        EXPECT_TRUE(input.IsKeyPressed(BML::Key::A));
        EXPECT_FALSE(input.IsKeyReleased(BML::Key::A));
        EXPECT_TRUE(input.IsKeyToggled(BML::Key::B, BML::Input::ReadFlags::Raw));
        EXPECT_EQ(g_HeapAllocCount, 0u);
    }

    EXPECT_TRUE(input.SetPaused(true));
    EXPECT_TRUE(g_Host.InputPaused);
    EXPECT_TRUE(input.SetPaused(false));
    EXPECT_FALSE(g_Host.InputPaused);

    auto blockRes = input.AcquireBlock(BML::InputMask::Keyboard);
    ASSERT_TRUE(blockRes);
    auto block = std::move(blockRes).Value();
    EXPECT_TRUE(block.IsValid());
    const auto rawBlock = block.NativeHandle();

    // WRONG_THREAD preserves handle; subsequent success releases and becomes idempotent.
    g_Host.BlockReleaseCode = BML_ERROR_WRONG_THREAD;
    EXPECT_EQ(block.Release().Code(), BML_ERROR_WRONG_THREAD);
    EXPECT_TRUE(block.IsValid());
    EXPECT_EQ(block.NativeHandle(), rawBlock);

    g_Host.BlockReleaseCode = BML_OK;
    EXPECT_TRUE(block.Release());
    EXPECT_FALSE(block.IsValid());
    EXPECT_TRUE(block.Release());

    {
        auto scoped = input.BlockScoped(BML::InputMask::Mouse);
        ASSERT_TRUE(scoped);
        EXPECT_EQ(g_Host.ActiveBlockCount, 1u);
    }
    EXPECT_EQ(g_Host.ActiveBlockCount, 0u);

    // Move-assigning an active BlockHandle releases the previously held block.
    auto b1 = input.AcquireBlock(BML::InputMask::Keyboard);
    auto b2 = input.AcquireBlock(BML::InputMask::Mouse);
    ASSERT_TRUE(b1 && b2);
    EXPECT_EQ(g_Host.ActiveBlockCount, 2u);
    BML::Input::BlockHandle active = std::move(b1).Value();
    active = std::move(b2).Value();
    EXPECT_EQ(g_Host.ActiveBlockCount, 1u);
    EXPECT_TRUE(active.Release());
    EXPECT_EQ(g_Host.ActiveBlockCount, 0u);
}

TEST_F(Phase2ServicesTest, DataShareCodecNulInteropZeroByteVsRemoveAndRequestOnce) {
    auto ds = Ctx().DataShare("phase2.ds");

    // Custom codec round-trip
    const CustomPair expected{42, 3.25f};
    ASSERT_TRUE(ds.Set("pair", expected));
    auto decoded = ds.Get<CustomPair>("pair");
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.Value(), expected);

    // C <-> C++ NUL-terminated string interop + embedded NUL rejection
    ASSERT_TRUE(ds.SetString("str", "world"));
    BML::DataShare::Store rawStore("phase2.ds");
    size_t rawSize = 0;
    char rawBuf[16]{};
    EXPECT_EQ(BML_DataShare_CopyEx(rawStore.Get(), "str", rawBuf, sizeof(rawBuf), &rawSize), 1);
    EXPECT_EQ(rawSize, 6u);
    EXPECT_STREQ(rawBuf, "world");

    const char cBytes[] = "hello";
    EXPECT_EQ(BML_DataShare_Set(rawStore.Get(), "cstr", cBytes, sizeof(cBytes)), 1);
    auto cppStr = ds.GetString("cstr");
    ASSERT_TRUE(cppStr);
    EXPECT_EQ(cppStr.Value(), "hello");
    EXPECT_EQ(cppStr.Value().size(), 5u);

    EXPECT_EQ(ds.SetString("bad", std::string_view("a\0b", 3)).Code(),
              BML_ERROR_INVALID_PARAMETER);

    // 0-byte value vs removed key distinguished cleanly by CopyEx, and SizeOf uses single CopyEx
    ASSERT_TRUE(ds.SetBytes("empty", {}));
    EXPECT_EQ(ds.Has("empty").Value(), true);
    g_Host.DataShareHasCalls = 0;
    g_Host.DataShareSizeOfCalls = 0;
    g_Host.DataShareCopyExCalls = 0;
    EXPECT_EQ(ds.SizeOf("str").Value(), 6u);
    EXPECT_EQ(ds.SizeOf("empty").Value(), 0u);
    EXPECT_EQ(ds.SizeOf("missing").Code(), BML_ERROR_NOT_FOUND);
    EXPECT_EQ(g_Host.DataShareHasCalls, 0);
    EXPECT_EQ(g_Host.DataShareSizeOfCalls, 0);
    EXPECT_EQ(g_Host.DataShareCopyExCalls, 3);
    auto emptyBytes = ds.GetBytes("empty");
    ASSERT_TRUE(emptyBytes);
    EXPECT_TRUE(emptyBytes.Value().empty());
    size_t full = 99;
    EXPECT_EQ(BML_DataShare_CopyEx(rawStore.Get(), "empty", nullptr, 0, &full), 1);
    EXPECT_EQ(full, 0u);

    ASSERT_TRUE(ds.Remove("empty"));
    EXPECT_EQ(ds.Has("empty").Value(), false);
    EXPECT_EQ(ds.SizeOf("empty").Code(), BML_ERROR_NOT_FOUND);
    EXPECT_EQ(ds.GetBytes("empty").Code(), BML_ERROR_NOT_FOUND);
    EXPECT_EQ(BML_DataShare_CopyEx(rawStore.Get(), "empty", nullptr, 0, &full), 0);

    // 1. Synchronous hit on already-present key (CallerThread returns AlreadyCompleted)
    int syncCalls = 0;
    BML::DataShare::RequestOptions callerOpts{};
    callerOpts.ExecutionMode = BML::DataShare::Execution::CallerThread;
    auto syncRes = ds.RequestOnce(
        "str",
        [&](const BML::DataShare::Event &ev) {
            ++syncCalls;
            EXPECT_EQ(ev.Key, "str");
            EXPECT_TRUE(ev.HasValue());
            EXPECT_FALSE(ev.IsRemoved());
            EXPECT_TRUE(ev.IsInitial());
            EXPECT_TRUE(ev.IsFinal());
            EXPECT_GT(ev.Version, 0u);
            EXPECT_EQ(ev.Data.size(), 6u);
            EXPECT_TRUE(ev.HasBytes());
        },
        callerOpts);
    ASSERT_TRUE(syncRes);
    EXPECT_EQ(syncCalls, 1);
    EXPECT_EQ(syncRes.Value().Outcome, BML::DataShare::RequestOutcome::AlreadyCompleted);
    EXPECT_FALSE(syncRes.Value().Handle.IsValid());

    // 1b. Queued callbacks on 0-byte SetBytes vs Remove distinguish HasValue()/IsRemoved()
    bool zeroCbRan = false;
    bool zeroHasBytes = true;
    bool zeroHasValue = false;
    auto reqZero = ds.RequestOnce("wait_zero", [&](const BML::DataShare::Event &ev) {
        zeroCbRan = true;
        zeroHasBytes = ev.HasBytes();
        zeroHasValue = ev.HasValue();
        EXPECT_TRUE(ev.IsFinal());
    });
    ASSERT_TRUE(reqZero);
    EXPECT_EQ(reqZero.Value().Outcome, BML::DataShare::RequestOutcome::Queued);
    ASSERT_TRUE(ds.SetBytes("wait_zero", {}));
    EXPECT_TRUE(zeroCbRan);
    EXPECT_FALSE(zeroHasBytes);
    EXPECT_TRUE(zeroHasValue);
    EXPECT_TRUE(ds.Has("wait_zero").Value());

    bool removeCbRan = false;
    bool removeHasBytes = true;
    bool removeIsRemoved = false;
    auto reqRemove = ds.RequestOnce("wait_remove", [&](const BML::DataShare::Event &ev) {
        removeCbRan = true;
        removeHasBytes = ev.HasBytes();
        removeIsRemoved = ev.IsRemoved();
        EXPECT_FALSE(ev.HasValue());
        EXPECT_EQ(ev.ReadString().Code(), BML_ERROR_NOT_FOUND);
    });
    ASSERT_TRUE(reqRemove);
    ASSERT_TRUE(ds.Remove("wait_remove"));
    EXPECT_TRUE(removeCbRan);
    EXPECT_FALSE(removeHasBytes);
    EXPECT_TRUE(removeIsRemoved);
    EXPECT_FALSE(ds.Has("wait_remove").Value());

    // 1c. Continuous Watch with EmitInitial + Set + Remove + Cancel
    std::vector<std::pair<BML::DataShare::EventKind, uint64_t>> watchTrace;
    BML::DataShare::WatchOptions watchOpts{};
    watchOpts.EmitInitial = true;
    auto watchRes = ds.Watch(
        "str",
        [&](const BML::DataShare::Event &ev) {
            watchTrace.emplace_back(ev.Kind, ev.Version);
        },
        watchOpts);
    ASSERT_TRUE(watchRes);
    EXPECT_TRUE(watchRes.Value().IsValid());
    ASSERT_EQ(watchTrace.size(), 1u);
    EXPECT_EQ(watchTrace[0].first, BML::DataShare::EventKind::Set);
    ASSERT_TRUE(ds.SetString("str", "world2"));
    ASSERT_TRUE(ds.Remove("str"));
    ASSERT_EQ(watchTrace.size(), 3u);
    EXPECT_EQ(watchTrace[1].first, BML::DataShare::EventKind::Set);
    EXPECT_GT(watchTrace[1].second, watchTrace[0].second);
    EXPECT_EQ(watchTrace[2].first, BML::DataShare::EventKind::Remove);
    EXPECT_GT(watchTrace[2].second, watchTrace[1].second);
    EXPECT_TRUE(watchRes.Value().Cancel());
    EXPECT_FALSE(watchRes.Value().IsValid());

    // 2. Rejected registration fails cleanly with zero callback and zero release; closure destroyed once
    {
        g_Host.NextWatchMode = MockHostState::WatchMockMode::RejectError;
        auto lease = std::make_shared<int>(5);
        std::weak_ptr<int> weak = lease;
        int cbRuns = 0;
        {
            auto res = ds.RequestOnce("rejected",
                                      [lease = std::move(lease), &cbRuns](
                                          const BML::DataShare::Event &) { ++cbRuns; });
            EXPECT_FALSE(res);
            EXPECT_EQ(res.Code(), BML_ERROR_ACCESS_DENIED);
        }
        EXPECT_EQ(cbRuns, 0);
        EXPECT_TRUE(weak.expired());
    }

    // 3. Concurrent Set before RequestOnce returns (host invokes callback + release inline)
    g_Host.NextWatchMode = MockHostState::WatchMockMode::CompleteBeforeReturn;
    int concurrentCalls = 0;
    auto concRes = ds.RequestOnce("conc", [&](const BML::DataShare::Event &ev) {
        ++concurrentCalls;
        EXPECT_EQ(ev.Data.size(), 2u);
    });
    ASSERT_TRUE(concRes);
    EXPECT_EQ(concurrentCalls, 1);
    EXPECT_EQ(concRes.Value().Outcome, BML::DataShare::RequestOutcome::Queued);
    EXPECT_FALSE(concRes.Value().Handle.IsValid());
    EXPECT_EQ(concRes.Value().Handle.Cancel().Code(), BML_ERROR_INVALID_HANDLE);
    g_Host.NextWatchMode = MockHostState::WatchMockMode::Normal;
}

TEST_F(Phase2ServicesTest, RemainingServicesAndImcOwnerGuard) {
    // Timers reject negative and NaN durations
    EXPECT_EQ(Ctx().Timers().After(-5ms, [] {}).Code(), BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(
        Ctx()
            .Timers()
            .Every(std::chrono::duration<double>(std::numeric_limits<double>::quiet_NaN()), [] {})
            .Code(),
        BML_ERROR_INVALID_PARAMETER);
    EXPECT_TRUE(Ctx().Timers().AfterTicks(2, [] {}));

    // Commands: void exec -> SUCCESS; throwing exec -> FAILURE
    auto cmdVoid = Ctx().Commands().Register("p2_ok", "ok", [](const BML::Command::Call &c) {
        c.ReplyRaw("hi");
    });
    ASSERT_TRUE(cmdVoid);
    ASSERT_FALSE(g_Host.Commands.empty());
    auto &entryOk = g_Host.Commands.back();
    const char *args[] = {"arg"};
    BML_CommandInvocation inv{sizeof(inv), "p2_ok", "p2_ok", 1, args, "p2_ok arg", 9, nullptr, nullptr};
    EXPECT_EQ(entryOk.Def.Execute(entryOk.Def.UserData, &inv), BML_COMMAND_STATUS_SUCCESS);

    auto cmdThrow = Ctx().Commands().Register("p2_fail", "fail", [](const BML::Command::Call &) {
        throw std::runtime_error("boom");
    });
    ASSERT_TRUE(cmdThrow);
    auto &entryFail = g_Host.Commands.back();
    EXPECT_EQ(entryFail.Def.Execute(entryFail.Def.UserData, &inv), BML_COMMAND_STATUS_FAILURE);

    // Menu, HUD, Gameplay, Scene, Speedrun, Time views
    ASSERT_TRUE(Ctx().Menu().Register(
        {.Id = "p2.page", .Title = "Page", .OnDraw = [](BML::Menu::PageContext &) {}}));
    EXPECT_TRUE(Ctx().Menu().OpenModsMenu());
    EXPECT_TRUE(Ctx().Menu().CloseModsMenu());
    EXPECT_TRUE(Ctx().Menu().OpenMapMenu());
    EXPECT_TRUE(Ctx().Menu().CloseMapMenu());
    Ctx().HUD().ShowMessage("hello");
    EXPECT_EQ(g_Host.HudMessages.size(), 1u);
    auto hudState = Ctx().HUD().ReadState();
    auto hudMode = Ctx().HUD().Mode();
    auto hudEffective = Ctx().HUD().EffectiveMode();
    auto capture = Ctx().HUD().ReadInputCapture();
    ASSERT_TRUE(hudState && hudMode && hudEffective && capture);
    EXPECT_EQ(hudState.Value().ConfiguredMode, hudMode.Value());
    EXPECT_EQ(hudState.Value().EffectiveMode, hudEffective.Value());
    EXPECT_EQ(hudState.Value().ConfiguredMode,
              BML::HudFlags::Title | BML::HudFlags::FPS | BML::HudFlags::Speedrun);
    EXPECT_FALSE(capture.Value().WantCaptureMouse);
    EXPECT_FALSE(capture.Value().WantCaptureKeyboard);
    EXPECT_TRUE(Ctx().Gameplay().IsIngame());
    EXPECT_TRUE(Ctx().Gameplay().IsInLevel());
    EXPECT_TRUE(Ctx().Gameplay().IsPlaying());
    EXPECT_FALSE(Ctx().Gameplay().IsPaused());
    EXPECT_EQ(Ctx().Speedrun().Elapsed().Value(), 123.5f);
    EXPECT_TRUE(Ctx().Speedrun().SetVisible(true));
    EXPECT_TRUE(Ctx().Speedrun().ClearVisibleOverride());
    EXPECT_EQ(Ctx().Time().Clock().Value().MainTickCount, 88u);
    auto ref = Ctx().Scene().FindObject("Obj");
    ASSERT_TRUE(ref);
    EXPECT_TRUE(Ctx().Scene().SetIC(ref.Value()));
    EXPECT_TRUE(Ctx().Scene().SkipNextRender());
    EXPECT_TRUE(Ctx().Scene().SetWidescreenAdjustment(true));
    EXPECT_EQ(g_Host.SetICCalls, 1);

    // IMC ClientBase & LazyClient cross-owner rejection
    DummyImcClient client;
    EXPECT_EQ(client.Open(Ctx()), BML_OK);
    EXPECT_EQ(client.EnsureOpen(Ctx()), BML_OK);
    EXPECT_EQ(client.EnsureOpen(g_Host.ValidContext + 1), BML_ERROR_ACCESS_DENIED);
    EXPECT_EQ(client.EnsureOpen(BML_ModContextHandle{0}), BML_ERROR_ACCESS_DENIED);
    EXPECT_EQ(client.Close(), BML_OK);

    const int closeBeforeLazy = g_Host.ImcCloseCalls;
    {
        BML::Imc::LazyClient<DummyImcClient> lazy;
        EXPECT_EQ(lazy.EnsureOpen(Ctx()), BML_OK);
        EXPECT_EQ(lazy.EnsureOpen(g_Host.ValidContext), BML_OK);
        EXPECT_EQ(lazy.EnsureOpen(g_Host.ValidContext + 1), BML_ERROR_ACCESS_DENIED);
        EXPECT_EQ(lazy.EnsureOpen(BML_ModContextHandle{0}), BML_ERROR_ACCESS_DENIED);
    }
    EXPECT_EQ(g_Host.ImcCloseCalls, closeBeforeLazy + 1);
}

TEST_F(Phase2ServicesTest, ExitABExceptionLoggingAndDataShareErrorPreservation) {
    // DataShare embedded-NUL scope preserves BML_ERROR_INVALID_PARAMETER across all operations.
    const std::string badScope("bad\0scope", 9);
    auto badDs = Ctx().DataShare(badScope);
    EXPECT_FALSE(badDs.IsValid());
    EXPECT_EQ(badDs.SetBytes("k", {}).Code(), BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(badDs.GetBytes("k").Code(), BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(badDs.Has("k").Code(), BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(badDs.SizeOf("k").Code(), BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(badDs.Remove("k").Code(), BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(badDs.RequestOnce("k", [](const BML::DataShare::RequestEvent &) {}).Code(),
              BML_ERROR_INVALID_PARAMETER);

    // Exit B: Command::Execute exception logs error and returns BML_COMMAND_STATUS_FAILURE.
    g_Host.Logs.clear();
    auto cmdThrow = Ctx().Commands().Register(
        "p2_ex_cmd", "throw",
        [](const BML::Command::Call &) { throw BML::ResultError(BML_ERROR_BUSY, "cmd-boom"); },
        [](const BML::Command::CompleteContext &) {
            throw BML::ResultError(BML_ERROR_NOT_FOUND, "comp-boom");
        });
    ASSERT_TRUE(cmdThrow);
    const auto cmdEntry = g_Host.Commands.back();
    const char *args[] = {"x"};
    BML_CommandInvocation inv{sizeof(inv), "p2_ex_cmd", "p2_ex_cmd", 1, args, "p2_ex_cmd x", 11,
                              nullptr, nullptr};
    EXPECT_EQ(cmdEntry.Def.Execute(cmdEntry.Def.UserData, &inv), BML_COMMAND_STATUS_FAILURE);
    ASSERT_EQ(g_Host.Logs.size(), 1u);
    EXPECT_EQ(g_Host.Logs.back().first, BML_LOG_ERROR);
    EXPECT_NE(g_Host.Logs.back().second.find("cmd-boom"), std::string::npos);

    // Exit A: Command::Complete exception logs error and propagates e.Code().
    BML_CommandCompletionRequest req{sizeof(req), "p2_ex_cmd", "p2_ex_cmd", 1, args, 0, "x"};
    BML_CommandCompletion comp{sizeof(comp), nullptr,
                               BML::Detail::Cdecl<[](void *, const char *, size_t) -> int {
                                   return BML_OK;
                               }>::Call};
    EXPECT_EQ(cmdEntry.Def.Complete(cmdEntry.Def.UserData, &req, &comp), BML_ERROR_NOT_FOUND);
    ASSERT_EQ(g_Host.Logs.size(), 2u);
    EXPECT_EQ(g_Host.Logs.back().first, BML_LOG_ERROR);
    EXPECT_NE(g_Host.Logs.back().second.find("comp-boom"), std::string::npos);

    // Exit A: Timer callback exception logs error and propagates e.Code().
    auto timerThrow = Ctx().Timers().EveryTicks(
        1, []() -> bool { throw BML::ResultError(BML_ERROR_ACCESS_DENIED, "timer-boom"); });
    ASSERT_TRUE(timerThrow);
    const auto timerEntry = g_Host.Timers.back();
    BML_TimerEvent tev{sizeof(tev), timerEntry.Handle, "t", BML_TIMER_RUNNING,
                       BML_TIMER_INTERVAL, BML_TIMER_TIMEBASE_TICK, 0, 0, 0.0f};
    uint32_t cont = 1;
    EXPECT_EQ(timerEntry.Callback(timerEntry.UserData, g_Host.ValidContext, &tev, &cont),
              BML_ERROR_ACCESS_DENIED);
    ASSERT_EQ(g_Host.Logs.size(), 3u);
    EXPECT_EQ(g_Host.Logs.back().first, BML_LOG_ERROR);
    EXPECT_NE(g_Host.Logs.back().second.find("timer-boom"), std::string::npos);

    // Exit A: Menu Draw/Enter/Leave exceptions log errors and propagate e.Code() / FAIL.
    auto menuThrow = Ctx().Menu().Register({
        .Id = "p2.ex.page",
        .Title = "Ex",
        .OnDraw = [](BML::Menu::PageContext &) { throw std::runtime_error("draw-boom"); },
        .OnEnter = [](const BML::Context &, BML::Menu::EnterReason) {
            throw BML::ResultError(BML_ERROR_BUSY, "enter-boom");
        },
        .OnLeave = [](const BML::Context &, BML::Menu::LeaveReason) {
            throw BML::ResultError(BML_ERROR_NOT_FOUND, "leave-boom");
        },
    });
    ASSERT_TRUE(menuThrow);
    const auto menuEntry = g_Host.MenuPages.back();
    BML_ModMenuPageFrame frame{sizeof(frame), BML_MOD_MENU_PAGE_NONE, {}};
    EXPECT_EQ(menuEntry.Page.Draw(menuEntry.Page.UserData, &frame), BML_ERROR_FAIL);
    EXPECT_EQ(menuEntry.Page.Enter(menuEntry.Page.UserData, BML_MOD_MENU_PAGE_ENTER_PUSH),
              BML_ERROR_BUSY);
    EXPECT_EQ(menuEntry.Page.Leave(menuEntry.Page.UserData, BML_MOD_MENU_PAGE_LEAVE_BACK),
              BML_ERROR_NOT_FOUND);
    ASSERT_EQ(g_Host.Logs.size(), 6u);
    EXPECT_NE(g_Host.Logs[3].second.find("draw-boom"), std::string::npos);
    EXPECT_NE(g_Host.Logs[4].second.find("enter-boom"), std::string::npos);
    EXPECT_NE(g_Host.Logs[5].second.find("leave-boom"), std::string::npos);

    // Exit C: DataShare::RequestOnce exception logs error safely and destroys closure.
    auto ds = Ctx().DataShare("phase2.ex");
    ASSERT_TRUE(ds.SetString("present", "val"));
    auto lease = std::make_shared<int>(11);
    std::weak_ptr<int> weakLease = lease;
    {
        auto dsRes = ds.RequestOnce(
            "present", [lease = std::move(lease)](const BML::DataShare::RequestEvent &) {
                throw std::runtime_error("ds-boom");
            });
        ASSERT_TRUE(dsRes);
    }
    EXPECT_TRUE(weakLease.expired());
    ASSERT_EQ(g_Host.Logs.size(), 7u);
    EXPECT_EQ(g_Host.Logs.back().first, BML_LOG_ERROR);
    EXPECT_NE(g_Host.Logs.back().second.find("ds-boom"), std::string::npos);
}

TEST_F(Phase2ServicesTest, DataShareCppHandleCancelsFromWorkerAndSelfCancelsInCallerThread) {
    auto ds = Ctx().DataShare("phase2.worker_cancel");
    ASSERT_TRUE(ds.IsValid());

    auto pending = ds.Watch("k", [](const BML::DataShare::Event &) {},
                            {.CoalesceLatest = false});
    ASSERT_TRUE(pending);
    ASSERT_FALSE(g_Host.Watches.empty());
    EXPECT_EQ(g_Host.Watches.back().Flags, BML_DATASHARE_WATCH_FLAG_DELIVER_ALL);

    auto workerResult = std::async(std::launch::async, [&] { return pending->Cancel(); });
    auto cancelRes = workerResult.get();
    EXPECT_TRUE(cancelRes) << cancelRes.Code();
    EXPECT_FALSE(pending->IsValid());

    // Self-cancel inside Execution::CallerThread callback works without WRONG_THREAD,
    // and Watch() itself can be registered from a worker thread.
    BML::DataShare::Handle callerHandle;
    int selfCancelCode = BML_ERROR_FAIL;
    auto workerReg = std::async(std::launch::async, [&] {
        return ds.Watch(
            "k2",
            [&](const BML::DataShare::Event &) {
                selfCancelCode = callerHandle.Cancel().Code();
            },
            {.ExecutionMode = BML::DataShare::Execution::CallerThread});
    });
    auto selfWatch = workerReg.get();
    ASSERT_TRUE(selfWatch);
    callerHandle = *selfWatch;
    EXPECT_EQ(g_Host.Watches.back().Execution, BML_DATASHARE_EXEC_CALLER_THREAD);
    ASSERT_TRUE(ds.SetScalar("k2", int32_t{7}));
    EXPECT_EQ(selfCancelCode, BML_OK);
    EXPECT_FALSE(callerHandle.IsValid());
}

} // namespace
