#include <gtest/gtest.h>

#include "DebugCommands.h"
#include "DebugUtilities.h"
#include "MockBehavior21Host.h"
#include "Stub3dClasses.h"

#include <BML/Engine.hpp>

#include <array>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct DebugUtilitiesTestAccess {
    static void InitConfig(DebugUtilities &mod, const BML::Context &ctx) { mod.InitConfig(ctx); }
    static void BindRefs(DebugUtilities &mod, const BML::Context &ctx, CKDataArray *curLevel,
                         CKDataArray *ingameParam, CKBehavior *eventsScript) {
        mod.m_CurLevel = BML::Engine::ObjectRef<CKDataArray>(
            BML::Engine::ReferenceObject(ctx, curLevel).ValueOr({}));
        mod.m_IngameParam = BML::Engine::ObjectRef<CKDataArray>(
            BML::Engine::ReferenceObject(ctx, ingameParam).ValueOr({}));
        if (eventsScript)
            mod.OnEditScript_Gameplay_Events(ctx, eventsScript);
    }
    static bool BindChangeBall(DebugUtilities &mod, const BML::Context &ctx,
                               CKBehavior *picker, CKBehavior *setBall, CKBehavior *physics) {
        if (!mod.EnsureSession(ctx))
            return false;
        auto graph = mod.m_Behaviors.Inspect(picker);
        auto setBallRef = BML::Engine::ReferenceObject(ctx, setBall);
        auto physicsRef = BML::Engine::ReferenceObject(ctx, physics);
        if (!graph || !setBallRef || !physicsRef)
            return false;
        mod.m_CurTrafo = graph->Root().Pin(0).Live(BML::Behavior::SlotSource::Direct);
        mod.m_SetNewBall = BML::Behavior::LiveNode::FromNode(setBallRef.Value(), 1);
        mod.m_PhysicsNewBall = BML::Behavior::LiveNode::FromNode(physicsRef.Value(), 1);
        return static_cast<bool>(mod.m_CurTrafo);
    }
    static void SetInLevel(DebugUtilities &mod, bool inLevel) {
        mod.m_InLevel = inLevel;
        mod.m_Paused = false;
    }
    static void OnProcessChangeBall(DebugUtilities &mod, const BML::Context &ctx) {
        mod.OnProcess_ChangeBall(ctx);
    }
    static void OnProcessChangeSpeed(DebugUtilities &mod, const BML::Context &ctx) {
        mod.OnProcess_ChangeSpeed(ctx);
    }
    static void OnProcessSuicide(DebugUtilities &mod, const BML::Context &ctx) {
        mod.OnProcess_Suicide(ctx);
    }
    static void OnProcessAddLife(DebugUtilities &mod, const BML::Context &ctx) {
        mod.OnProcess_AddLife(ctx);
    }
    static void OnProcessSummon(DebugUtilities &mod, const BML::Context &ctx) {
        mod.OnProcess_Summon(ctx);
    }
    static int ChangeBallCd(const DebugUtilities &mod) { return mod.m_ChangeBallCd; }
    static bool SuicideCd(const DebugUtilities &mod) { return mod.m_SuicideCd; }
    static bool AddLifeCd(const DebugUtilities &mod) { return mod.m_AddLifeCd; }
};

namespace {

struct RegisteredCommand {
    BML_CommandHandle Handle = 0;
    BML_CommandDefinition Def{};
    std::string Name;
};

struct QueuedTimer {
    BML_TimerHandle Handle = 0;
    double DelayMs = 0.0;
    BML_TimerCallback Callback = nullptr;
    void *UserData = nullptr;
    BML_ReleaseCallback Release = nullptr;
};

struct MockConfigEntry {
    BML_ConfigPropertyHandle Handle = 0;
    std::string Category;
    std::string Key;
    uint32_t Type = BML_CONFIG_TYPE_NONE;
    bool ValueBool = false;
    uint32_t ValueKey = 0;
};

struct MockHost {
    BML_ModContextHandle ValidContext = 701;
    std::string OwnerId = "DebugUtilities";
    CKContext *EngineContext = nullptr;
    std::vector<std::pair<uint32_t, std::string>> Logs;
    std::vector<std::string> HudMessages;

    std::unordered_map<CK_ID, CKObject *> Objects;
    std::array<BML_InputKeyState, 256> Keys{};
    int AcquireBlockCalls = 0;
    int ReleaseBlockCalls = 0;
    uint32_t ActiveBlockCount = 0;
    BML_InputBlockHandle NextBlockHandle = 1;

    bool FailTimerRegister = false;
    BML_TimerHandle NextTimerHandle = 100;
    std::vector<QueuedTimer> Timers;

    std::vector<RegisteredCommand> Commands;
    std::vector<std::string> ExecutedLines;
    BML_CommandHandle NextCommandHandle = 1;

    std::map<std::pair<std::string, std::string>, MockConfigEntry> Configs;
    BML_ConfigPropertyHandle NextConfigHandle = 1;

    void Reset() {
        ValidContext = 701;
        EngineContext = nullptr;
        Logs.clear();
        HudMessages.clear();
        Objects.clear();
        Keys.fill({});
        AcquireBlockCalls = 0;
        ReleaseBlockCalls = 0;
        ActiveBlockCount = 0;
        NextBlockHandle = 1;
        FailTimerRegister = false;
        NextTimerHandle = 100;
        Timers.clear();
        Commands.clear();
        ExecutedLines.clear();
        NextCommandHandle = 1;
        Configs.clear();
        NextConfigHandle = 1;
    }

    const RegisteredCommand *FindCommand(std::string_view name) const {
        for (const auto &cmd : Commands) {
            if (cmd.Name == name)
                return &cmd;
        }
        return nullptr;
    }
};

MockHost g_Host;

MockConfigEntry *FindConfigEntry(BML_ConfigPropertyHandle prop) {
    for (auto &[_, entry] : g_Host.Configs) {
        if (entry.Handle == prop)
            return &entry;
    }
    return nullptr;
}

const BML_ModContextInterface g_ContextApi{
    BML_IFACE_HEADER(BML_ModContextInterface, BML_MOD_CONTEXT_INTERFACE_ID, 1, 0),
    BML::Detail::Cdecl<[](BML_ModContextHandle h, BML_ModHandle *out) -> int {
        if (!h || !out)
            return BML_ERROR_INVALID_PARAMETER;
        *out = 55;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle h, BML_ModHandle mod, BML_ModVisitor visitor,
                          void *ud) -> int {
        if (!h || !visitor)
            return BML_ERROR_INVALID_PARAMETER;
        const BML_ModDefinition def{sizeof(def), g_Host.OwnerId.c_str(), "Debug Utilities", "0.3.2",
                                    "BML",       "Test",                 BML_VERSION,       nullptr,
                                    0,           sizeof(BML_ModDependency)};
        const BML_ModInfo info{sizeof(info), mod, BML_MOD_KIND_NATIVE, BML_MOD_STATE_LOADED, &def, ""};
        return visitor(ud, &info);
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, BML_ModHandle *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ModVisitor, void *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t level, const char *msg, size_t len) -> int {
        g_Host.Logs.emplace_back(level, msg ? std::string(msg, len) : "");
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
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, uint32_t *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
};

const BML_ConfigInterface g_ConfigApi{
    BML_IFACE_HEADER(BML_ConfigInterface, BML_CONFIG_INTERFACE_ID, 1, 0),
    BML::Detail::Cdecl<[](BML_ModContextHandle h, const BML_ConfigPropertyDefinition *def,
                          BML_ConfigPropertyHandle *out) -> int {
        if (!h || !def || !def->Category || !def->Key || !out)
            return BML_ERROR_INVALID_PARAMETER;
        auto key = std::make_pair(std::string(def->Category), std::string(def->Key));
        if (auto it = g_Host.Configs.find(key); it != g_Host.Configs.end()) {
            *out = it->second.Handle;
            return BML_OK;
        }
        MockConfigEntry entry;
        entry.Handle = g_Host.NextConfigHandle++;
        entry.Category = def->Category;
        entry.Key = def->Key;
        if (def->DefaultValue) {
            entry.Type = def->DefaultValue->Type;
            if (entry.Type == BML_CONFIG_TYPE_BOOLEAN)
                entry.ValueBool = def->DefaultValue->Data.Boolean != 0;
            else if (entry.Type == BML_CONFIG_TYPE_KEY)
                entry.ValueKey = def->DefaultValue->Data.Key;
        }
        *out = entry.Handle;
        g_Host.Configs.emplace(std::move(key), std::move(entry));
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, const char *,
                          BML_ConfigPropertyHandle *) -> int { return BML_ERROR_NOT_FOUND; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ConfigPropertyHandle prop,
                          BML_ConfigPropertyVisitor visitor, void *userData) -> int {
        auto *entry = FindConfigEntry(prop);
        if (!entry)
            return BML_ERROR_INVALID_HANDLE;
        if (!visitor)
            return BML_OK;
        BML_ConfigValue val{};
        val.StructSize = sizeof(val);
        val.Type = entry->Type;
        if (entry->Type == BML_CONFIG_TYPE_BOOLEAN)
            val.Data.Boolean = entry->ValueBool ? 1u : 0u;
        else if (entry->Type == BML_CONFIG_TYPE_KEY)
            val.Data.Key = entry->ValueKey;
        BML_ConfigPropertyDefinition def{sizeof(def), entry->Category.c_str(), entry->Key.c_str(),
                                         &val,         "",                      0,
                                         nullptr,      0};
        BML_ConfigPropertyInfo info{sizeof(info), entry->Handle, &def, &val};
        return visitor(userData, &info);
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ConfigPropertyHandle,
                          const BML_ConfigValue *) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ConfigPropertyHandle,
                          const BML_ConfigValue *) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ConfigPropertyHandle, const char *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ConfigPropertyHandle, uint32_t) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ConfigPropertyHandle, const char *const *,
                          size_t) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, const char *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, uint32_t *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, const char *, uint32_t *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
};

const BML_InputInterface g_InputApi{
    BML_IFACE_HEADER(BML_InputInterface, BML_INPUT_INTERFACE_ID, 1, 0),
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, BML_InputKeyboardState *out) -> int {
        if (!out)
            return BML_ERROR_INVALID_PARAMETER;
        out->StructSize = sizeof(*out);
        out->Attached = 1;
        out->RepetitionEnabled = 0;
        out->Keys = g_Host.Keys.data();
        out->KeyCount = g_Host.Keys.size();
        out->Events = nullptr;
        out->EventCount = 0;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, BML_InputMouseState *) -> int {
        return BML_ERROR_UNAVAILABLE;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, uint32_t,
                          BML_InputJoystickState *) -> int { return BML_ERROR_UNAVAILABLE; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, char *, size_t, size_t *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, uint32_t *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, BML_InputBlockHandle *out) -> int {
        ++g_Host.AcquireBlockCalls;
        ++g_Host.ActiveBlockCount;
        *out = g_Host.NextBlockHandle++;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_InputBlockHandle) -> int {
        ++g_Host.ReleaseBlockCalls;
        if (g_Host.ActiveBlockCount > 0)
            --g_Host.ActiveBlockCount;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, uint32_t *out) -> int {
        *out = g_Host.ActiveBlockCount;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_InputCursorState *) -> int {
        return BML_ERROR_UNAVAILABLE;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t) -> int { return BML_OK; }>::Call,
};

const BML_UIInterfaceV2 g_UiApi{
    BML_IFACE_HEADER(BML_UIInterfaceV2, BML_UI_INTERFACE_ID, BML_UI_INTERFACE_MAJOR,
                     BML_UI_INTERFACE_MINOR),
    BML::Detail::Cdecl<[](BML_UIHUDState *out) -> int {
        out->StructSize = BML_UI_HUD_STATE_2_0_SIZE;
        out->ConfiguredMode = 0;
        out->EffectiveMode = 0;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](const char *msg) -> int {
        g_Host.HudMessages.emplace_back(msg ? msg : "");
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[]() -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, int) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, uint32_t) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_UIInputCapture *out) -> int {
        out->StructSize = BML_UI_INPUT_CAPTURE_2_0_SIZE;
        out->WantCaptureMouse = 0;
        out->WantCaptureKeyboard = 0;
        return BML_OK;
    }>::Call,
};

const BML_GameplayInterface g_GameplayApi{
    BML_IFACE_HEADER(BML_GameplayInterface, BML_GAMEPLAY_INTERFACE_ID, 1, 0),
    BML::Detail::Cdecl<[](BML_GameplayLevelState *) -> int { return BML_ERROR_UNAVAILABLE; }>::Call,
    BML::Detail::Cdecl<[](BML_GameplayEnergyState *) -> int { return BML_ERROR_UNAVAILABLE; }>::Call,
    BML::Detail::Cdecl<[](size_t *) -> int { return BML_ERROR_UNAVAILABLE; }>::Call,
    BML::Detail::Cdecl<[](size_t, BML_GameplayCatalogEntry *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](size_t *) -> int { return BML_ERROR_UNAVAILABLE; }>::Call,
    BML::Detail::Cdecl<[](size_t, BML_GameplayCheckpoint *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](size_t *) -> int { return BML_ERROR_UNAVAILABLE; }>::Call,
    BML::Detail::Cdecl<[](size_t, BML_GameplayResetpoint *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](int *) -> int { return BML_ERROR_UNAVAILABLE; }>::Call,
    BML::Detail::Cdecl<[](int *out) -> int {
        if (out)
            *out = 1;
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
        *out = {sizeof(BML_GameplayState), 1, 0, 1};
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle) -> int { return BML_OK; }>::Call,
};

int ReferenceObjImpl(BML_ModContextHandle, const void *ptr, BML_ObjectRef *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = {};
    if (!ptr)
        return BML_ERROR_INVALID_PARAMETER;
    auto *obj = const_cast<CKObject *>(static_cast<const CKObject *>(ptr));
    g_Host.Objects[obj->GetID()] = obj;
    *out = {1, static_cast<uint32_t>(obj->GetID()), 1};
    return BML_OK;
}

const BML_EngineInterface g_EngineApi{
    BML_IFACE_HEADER(BML_EngineInterface, BML_ENGINE_INTERFACE_ID, 1, 0),
    BML::Detail::Cdecl<[](BML_ModContextHandle, void **out) -> int {
        if (!out)
            return BML_ERROR_INVALID_PARAMETER;
        *out = g_Host.EngineContext;
        return g_Host.EngineContext ? BML_OK : BML_ERROR_UNAVAILABLE;
    }>::Call,
    BML::Detail::Cdecl<ReferenceObjImpl>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ObjectRef ref, uint32_t, void **out) -> int {
        if (!out)
            return BML_ERROR_INVALID_PARAMETER;
        *out = nullptr;
        if (ref.Domain == 0)
            return BML_ERROR_OBJECT_INVALID;
        auto it = g_Host.Objects.find(static_cast<CK_ID>(ref.Slot));
        if (it == g_Host.Objects.end() || !it->second)
            return BML_ERROR_OBJECT_INVALID;
        *out = it->second;
        return BML_OK;
    }>::Call,
};

const BML_SceneInterface g_SceneApi{
    BML_IFACE_HEADER(BML_SceneInterface, BML_SCENE_INTERFACE_ID, 1, 0),
    BML::Detail::Cdecl<[](BML_ObjectRef, BML_SceneObjectInfo *) -> int {
        return BML_ERROR_OBJECT_INVALID;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ObjectRef, BML_SceneEntityTransform *) -> int {
        return BML_ERROR_OBJECT_INVALID;
    }>::Call,
    BML::Detail::Cdecl<[](const char *name, BML_ObjectRef *out) -> int {
        if (!out)
            return BML_ERROR_INVALID_PARAMETER;
        *out = {};
        if (!g_Host.EngineContext || !name)
            return BML_OK;
        if (CKObject *obj = g_Host.EngineContext->GetObjectByName(const_cast<CKSTRING>(name)))
            return ReferenceObjImpl(g_Host.ValidContext, obj, out);
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](const char *name, int classId, BML_ObjectRef *out) -> int {
        if (!out)
            return BML_ERROR_INVALID_PARAMETER;
        *out = {};
        if (!g_Host.EngineContext || !name)
            return BML_OK;
        if (CKObject *obj = g_Host.EngineContext->GetObjectByNameAndClass(
                const_cast<CKSTRING>(name), static_cast<CK_CLASSID>(classId))) {
            return ReferenceObjImpl(g_Host.ValidContext, obj, out);
        }
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ObjectRef, uint32_t) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ObjectRef, uint32_t) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ObjectRef, uint32_t, uint32_t) -> int {
        return BML_OK;
    }>::Call,
};

const BML_TimerInterface g_TimerApi{
    BML_IFACE_HEADER(BML_TimerInterface, BML_TIMER_INTERFACE_ID, 1, 0),
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_TimerDefinition *def, BML_TimerCallback cb,
                          void *ud, BML_ReleaseCallback rel, BML_TimerHandle *out) -> int {
        if (g_Host.FailTimerRegister)
            return BML_ERROR_FAIL;
        *out = g_Host.NextTimerHandle++;
        g_Host.Timers.push_back({*out, def ? def->DelayMs : 0.0, cb, ud, rel});
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_TimerHandle, BML_TimerVisitor, void *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_TimerHandle) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_TimerHandle) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_TimerHandle) -> int { return BML_OK; }>::Call,
};

const BML_CommandInterfaceV2 g_CommandApi{
    BML_IFACE_HEADER(BML_CommandInterfaceV2, BML_COMMAND_INTERFACE_ID,
                     BML_COMMAND_INTERFACE_MAJOR, BML_COMMAND_INTERFACE_MINOR),
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_CommandDefinition *def,
                          BML_CommandHandle *out) -> int {
        if (!def || !def->Name || !out)
            return BML_ERROR_INVALID_PARAMETER;
        *out = g_Host.NextCommandHandle++;
        g_Host.Commands.push_back({*out, *def, def->Name});
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_CommandHandle handle) -> int {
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
    BML::Detail::Cdecl<[](const char *line, int *outStatus) -> int {
        if (!line)
            return BML_ERROR_INVALID_PARAMETER;
        g_Host.ExecutedLines.emplace_back(line);
        int status = BML_COMMAND_STATUS_SUCCESS;
        std::vector<std::string> tokens;
        size_t pos = 0;
        const std::string text(line);
        while (pos < text.size()) {
            while (pos < text.size() && text[pos] == ' ')
                ++pos;
            if (pos >= text.size())
                break;
            size_t end = text.find(' ', pos);
            tokens.push_back(text.substr(pos, end - pos));
            pos = end;
        }
        if (!tokens.empty()) {
            if (const auto *cmd = g_Host.FindCommand(tokens.front())) {
                std::vector<const char *> args;
                for (size_t i = 1; i < tokens.size(); ++i)
                    args.push_back(tokens[i].c_str());
                BML_CommandInvocation inv{sizeof(inv),
                                          cmd->Name.c_str(),
                                          cmd->Name.c_str(),
                                          args.size(),
                                          args.empty() ? nullptr : args.data(),
                                          line,
                                          std::strlen(line),
                                          nullptr,
                                          nullptr};
                status = cmd->Def.Execute(cmd->Def.UserData, &inv);
            }
        }
        if (outStatus)
            *outStatus = status;
        return BML_OK;
    }>::Call,
};

struct DebugUtilitiesBehaviorTest : public ::testing::Test {
    void SetUp() override {
        g_Host.Reset();
        ASSERT_EQ(CKStartUp(), CK_OK);
        BML::Test::RegisterStub3dClasses();
        ASSERT_EQ(CKCreateContext(&m_CK, nullptr, 0,
                                  CK_CONFIG_DISABLEDINPUT | CK_CONFIG_DISABLEDSOUND),
                  CK_OK);
        g_Host.EngineContext = m_CK;
        BML::Test::MockBehavior21::ContextPtr() = m_CK;
        BML::Test::MockBehavior21::CallCounter() = 0;

        ASSERT_EQ(BML::Mod::Detail::Export<DebugUtilities>::CreateWithOwner(
                      g_Host.ValidContext, g_Host.OwnerId, &m_Slot),
                  BML_OK);
        m_Gen = static_cast<BML::Mod::Detail::ModSlot<DebugUtilities> *>(m_Slot)->Base.Generation;
        m_Mod = &static_cast<BML::Mod::Detail::ModSlot<DebugUtilities> *>(m_Slot)->ModInstance;
    }

    void TearDown() override {
        for (auto &t : g_Host.Timers) {
            if (t.Release)
                t.Release(t.UserData);
        }
        g_Host.Timers.clear();
        if (m_Slot) {
            (void)BML::Mod::Detail::Export<DebugUtilities>::OnUnload(m_Slot, g_Host.ValidContext);
            BML::Mod::Detail::Export<DebugUtilities>::Destroy(m_Slot);
            m_Slot = nullptr;
        }
        m_Mod = nullptr;
        if (m_CK)
            CKCloseContext(m_CK);
        CKShutdown();
    }

    BML::Context Ctx() const noexcept {
        return BML::Mod::Detail::ContextAccess::Make(g_Host.ValidContext, m_Gen);
    }

    void RunCommand(const std::string &name, const std::vector<const char *> &args) {
        const auto *cmd = g_Host.FindCommand(name);
        ASSERT_NE(cmd, nullptr);
        BML_CommandInvocation inv{sizeof(inv),
                                  name.c_str(),
                                  name.c_str(),
                                  args.size(),
                                  args.empty() ? nullptr : args.data(),
                                  nullptr,
                                  0,
                                  nullptr,
                                  nullptr};
        EXPECT_EQ(cmd->Def.Execute(cmd->Def.UserData, &inv), BML_COMMAND_STATUS_SUCCESS);
    }

    std::vector<std::string> RunComplete(const std::string &name,
                                         const std::vector<const char *> &args) {
        const auto *cmd = g_Host.FindCommand(name);
        EXPECT_NE(cmd, nullptr);
        if (!cmd || !cmd->Def.Complete)
            return {};
        BML_CommandCompletionRequest req{sizeof(req),
                                         name.c_str(),
                                         name.c_str(),
                                         args.size(),
                                         args.empty() ? nullptr : args.data(),
                                         args.empty() ? 0 : args.size() - 1,
                                         args.empty() ? "" : args.back()};
        std::vector<std::string> out;
        BML_CommandCompletion comp{
            sizeof(comp), &out,
            BML::Detail::Cdecl<[](void *ctx, const char *txt, size_t len) -> int {
                static_cast<std::vector<std::string> *>(ctx)->emplace_back(txt, len);
                return BML_OK;
            }>::Call};
        EXPECT_EQ(cmd->Def.Complete(cmd->Def.UserData, &req, &comp), BML_OK);
        return out;
    }

    CKContext *m_CK = nullptr;
    void *m_Slot = nullptr;
    uint64_t m_Gen = 0;
    DebugUtilities *m_Mod = nullptr;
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
    else if (std::strcmp(id, BML_ENGINE_INTERFACE_ID) == 0)
        table = &g_EngineApi;
    else if (std::strcmp(id, BML_SCENE_INTERFACE_ID) == 0)
        table = &g_SceneApi;
    else if (std::strcmp(id, BML_TIMER_INTERFACE_ID) == 0)
        table = &g_TimerApi;
    else if (std::strcmp(id, BML_COMMAND_INTERFACE_ID) == 0) {
        table = &g_CommandApi;
        expectedMajor = BML_COMMAND_INTERFACE_MAJOR;
    } else if (std::strcmp(id, BML_BEHAVIOR_INTERFACE_ID) == 0) {
        table = &BML::Test::MockBehavior21::Api();
        expectedMajor = BML_BEHAVIOR_INTERFACE_MAJOR;
    } else
        return BML_ERROR_NOT_FOUND;
    if (major != expectedMajor)
        return BML_ERROR_VERSION_MISMATCH;
    *out = table;
    return BML_OK;
}

namespace {

TEST_F(DebugUtilitiesBehaviorTest, ScoreSectorSpeedCommandsAndCompletionMutateRealState) {
    const auto ctx = Ctx();
    DebugUtilitiesTestAccess::InitConfig(*m_Mod, ctx);
    DebugCommands::Register(ctx, *m_Mod);

    // Build real Virtools arrays/parameters consumed by score, sector, and speed.
    auto *energy = CKDataArray::Cast(m_CK->CreateObject(CKCID_DATAARRAY, const_cast<char *>("Energy")));
    ASSERT_NE(energy, nullptr);
    energy->InsertColumn(-1, CKARRAYTYPE_INT, const_cast<char *>("Points"));
    ASSERT_EQ(energy->GetColumnCount(), 1);
    energy->AddRow();
    int pts = 100;
    ASSERT_TRUE(energy->SetElementValue(0, 0, &pts));

    auto *ball = m_CK->CreateObject(CKCID_BEOBJECT, const_cast<char *>("Ball_Wood"));
    ASSERT_NE(ball, nullptr);

    auto *curLevel =
        CKDataArray::Cast(m_CK->CreateObject(CKCID_DATAARRAY, const_cast<char *>("CurrentLevel")));
    ASSERT_NE(curLevel, nullptr);
    curLevel->InsertColumn(-1, CKARRAYTYPE_INT, const_cast<char *>("Id"));
    curLevel->InsertColumn(-1, CKARRAYTYPE_OBJECT, const_cast<char *>("Ball"));
    curLevel->InsertColumn(-1, CKARRAYTYPE_INT, const_cast<char *>("C2"));
    curLevel->InsertColumn(-1, CKARRAYTYPE_PARAMETER, const_cast<char *>("ResetMatrix"),
                           CKPGUID_MATRIX);
    ASSERT_EQ(curLevel->GetColumnCount(), 4);
    curLevel->AddRow();
    ASSERT_TRUE(curLevel->SetElementObject(0, 1, ball));

    auto *ingameParam = CKDataArray::Cast(
        m_CK->CreateObject(CKCID_DATAARRAY, const_cast<char *>("IngameParameter")));
    ASSERT_NE(ingameParam, nullptr);
    ingameParam->InsertColumn(-1, CKARRAYTYPE_INT, const_cast<char *>("C0"));
    ingameParam->InsertColumn(-1, CKARRAYTYPE_INT, const_cast<char *>("Sector"));
    ingameParam->InsertColumn(-1, CKARRAYTYPE_INT, const_cast<char *>("PrevSector"));
    ASSERT_EQ(ingameParam->GetColumnCount(), 3);
    ingameParam->AddRow();
    int sectorVal = 1;
    ASSERT_TRUE(ingameParam->SetElementValue(0, 1, &sectorVal));
    ASSERT_TRUE(ingameParam->SetElementValue(0, 2, &sectorVal));

    auto *checkpoints =
        CKDataArray::Cast(m_CK->CreateObject(CKCID_DATAARRAY, const_cast<char *>("Checkpoints")));
    checkpoints->InsertColumn(-1, CKARRAYTYPE_PARAMETER, const_cast<char *>("M"), CKPGUID_MATRIX);
    ASSERT_EQ(checkpoints->GetColumnCount(), 1);
    checkpoints->AddRow();
    checkpoints->AddRow();

    auto *resetPoints =
        CKDataArray::Cast(m_CK->CreateObject(CKCID_DATAARRAY, const_cast<char *>("ResetPoints")));
    resetPoints->InsertColumn(-1, CKARRAYTYPE_PARAMETER, const_cast<char *>("M"), CKPGUID_MATRIX);
    ASSERT_EQ(resetPoints->GetColumnCount(), 1);
    resetPoints->AddRow();
    resetPoints->AddRow();
    resetPoints->AddRow();
    VxMatrix sector2Mat = VxMatrix::Identity();
    sector2Mat[3][0] = 77.0f;
    ASSERT_TRUE(resetPoints->SetElementValue(1, 0, &sector2Mat));

    auto *eventsBeh = CKBehavior::Cast(
        m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Gameplay_Events")));
    ASSERT_NE(eventsBeh, nullptr);
    eventsBeh->UseGraph();
    eventsBeh->AddInput("In");
    auto *idBeh = CKBehavior::Cast(
        m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Identity")));
    ASSERT_NE(idBeh, nullptr);
    idBeh->UseFunction();
    idBeh->AddInput("In");
    eventsBeh->AddSubBehavior(idBeh);
    auto *idPout = idBeh->CreateOutputParameter("Out", CKPGUID_INT);
    auto *curSectorParam = eventsBeh->CreateLocalParameter("CurSector", CKPGUID_INT);
    ASSERT_NE(curSectorParam, nullptr);
    curSectorParam->SetValue(&sectorVal, sizeof(int));
    idPout->AddDestination(curSectorParam, FALSE);
    auto *eventsLink = CKBehaviorLink::Cast(m_CK->CreateObject(CKCID_BEHAVIORLINK));
    ASSERT_NE(eventsLink, nullptr);
    eventsLink->SetInBehaviorIO(eventsBeh->GetInput(0));
    eventsLink->SetOutBehaviorIO(idBeh->GetInput(0));
    eventsBeh->AddSubBehaviorLink(eventsLink);

    auto *physBall = CKDataArray::Cast(
        m_CK->CreateObject(CKCID_DATAARRAY, const_cast<char *>("Physicalize_GameBall")));
    ASSERT_NE(physBall, nullptr);
    for (int col = 0; col <= 7; ++col) {
        physBall->InsertColumn(-1, col == 0 ? CKARRAYTYPE_STRING : CKARRAYTYPE_FLOAT,
                               const_cast<char *>("C"));
    }
    ASSERT_EQ(physBall->GetColumnCount(), 8);
    physBall->AddRow();
    ASSERT_TRUE(physBall->SetElementStringValue(0, 0, const_cast<char *>("Ball_Wood")));
    float baseForce = 10.0f;
    ASSERT_TRUE(physBall->SetElementValue(0, 7, &baseForce));

    auto *ingameBeh =
        CKBehavior::Cast(m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Gameplay_Ingame")));
    ingameBeh->UseGraph();
    auto *ballNav =
        CKBehavior::Cast(m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Ball Navigation")));
    ingameBeh->AddSubBehavior(ballNav);
    auto *forceIn = ballNav->CreateInputParameter("Force", CKPGUID_FLOAT);
    auto *forceSrc = CKParameter::Cast(
        m_CK->CreateObject(CKCID_PARAMETERLOCAL, const_cast<char *>("BallForce")));
    forceSrc->SetGUID(CKPGUID_FLOAT);
    forceSrc->SetValue(&baseForce, sizeof(float));
    forceIn->SetDirectSource(forceSrc);

    auto *ballMgr =
        CKBehavior::Cast(m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("BallManager")));
    ballMgr->UseGraph();
    ingameBeh->AddSubBehavior(ballMgr);
    auto *deactBall = CKBehavior::Cast(
        m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Deactivate Ball")));
    deactBall->UseFunction();
    deactBall->AddInput("In");
    ballMgr->AddSubBehavior(deactBall);

    DebugUtilitiesTestAccess::BindRefs(*m_Mod, ctx, curLevel, ingameParam, eventsBeh);

    // 1. score add/sub/set + completion candidates
    RunCommand("score", {"add", "5"});
    ASSERT_TRUE(energy->GetElementValue(0, 0, &pts));
    EXPECT_EQ(pts, 105);

    RunCommand("score", {"sub", "15"});
    ASSERT_TRUE(energy->GetElementValue(0, 0, &pts));
    EXPECT_EQ(pts, 90);

    RunCommand("score", {"set", "42"});
    ASSERT_TRUE(energy->GetElementValue(0, 0, &pts));
    EXPECT_EQ(pts, 42);

    EXPECT_EQ(RunComplete("score", {""}), (std::vector<std::string>{"add", "sub", "set"}));
    EXPECT_TRUE(RunComplete("score", {"add", ""}).empty());

    // 2. speed command + hold-shift LControl path invoking "speed 3" / "speed 1"
    RunCommand("speed", {"3"});
    float curForce = 0.0f;
    ASSERT_TRUE(physBall->GetElementValue(0, 7, &curForce));
    EXPECT_FLOAT_EQ(curForce, 30.0f);
    forceSrc->GetValue(&curForce);
    EXPECT_FLOAT_EQ(curForce, 30.0f);

    RunCommand("speed", {"1"});
    ASSERT_TRUE(physBall->GetElementValue(0, 7, &curForce));
    EXPECT_FLOAT_EQ(curForce, 10.0f);

    g_Host.Keys[BML_KEY_LCONTROL].Down = 1;
    DebugUtilitiesTestAccess::OnProcessChangeSpeed(*m_Mod, ctx);
    ASSERT_TRUE(physBall->GetElementValue(0, 7, &curForce));
    EXPECT_FLOAT_EQ(curForce, 30.0f);

    g_Host.Keys[BML_KEY_LCONTROL].Down = 0;
    DebugUtilitiesTestAccess::OnProcessChangeSpeed(*m_Mod, ctx);
    ASSERT_TRUE(physBall->GetElementValue(0, 7, &curForce));
    EXPECT_FLOAT_EQ(curForce, 10.0f);

    // 3. sector command updates IngameParameter, curSector, and CurrentLevel reset matrix
    RunCommand("sector", {"2"});
    int newSector = 0;
    ASSERT_TRUE(ingameParam->GetElementValue(0, 1, &newSector));
    EXPECT_EQ(newSector, 2);
    curSectorParam->GetValue(&newSector);
    EXPECT_EQ(newSector, 2);
    VxMatrix appliedMat = VxMatrix::Identity();
    ASSERT_TRUE(curLevel->GetElementValue(0, 3, &appliedMat));
    EXPECT_FLOAT_EQ(appliedMat[3][0], 77.0f);

    // 4. kill command resolves Deactivate Ball via Behavior 2.1 and activates it
    DebugUtilitiesTestAccess::SetInLevel(*m_Mod, true);
    RunCommand("kill", {});
    EXPECT_TRUE(deactBall->IsInputActive(0));
    EXPECT_TRUE(deactBall->IsActive());
}

TEST_F(DebugUtilitiesBehaviorTest, TimerRegisterFailureRollsBackChangeBallBlockAndCooldowns) {
    const auto ctx = Ctx();
    DebugUtilitiesTestAccess::InitConfig(*m_Mod, ctx);

    // 1. ChangeBall: failed timer registration immediately releases keyboard block & resets cooldown.
    g_Host.FailTimerRegister = true;
    g_Host.Keys[BML_KEY_I].Pressed = 1;
    DebugUtilitiesTestAccess::OnProcessChangeBall(*m_Mod, ctx);
    EXPECT_EQ(g_Host.AcquireBlockCalls, 1);
    EXPECT_EQ(g_Host.ReleaseBlockCalls, 1);
    EXPECT_EQ(g_Host.ActiveBlockCount, 0u);
    EXPECT_EQ(DebugUtilitiesTestAccess::ChangeBallCd(*m_Mod), 0);
    EXPECT_TRUE(g_Host.Timers.empty());
    EXPECT_FALSE(g_Host.Logs.empty());

    // Subsequent ChangeBall after host recovers succeeds, holds block until timer fires, then releases.
    g_Host.FailTimerRegister = false;
    DebugUtilitiesTestAccess::OnProcessChangeBall(*m_Mod, ctx);
    EXPECT_EQ(g_Host.ActiveBlockCount, 1u);
    EXPECT_EQ(DebugUtilitiesTestAccess::ChangeBallCd(*m_Mod), 2);
    ASSERT_EQ(g_Host.Timers.size(), 1u);
    EXPECT_DOUBLE_EQ(g_Host.Timers.front().DelayMs, 0.01);
    uint32_t cont = 0;
    BML_TimerEvent ev{};
    ev.StructSize = sizeof(ev);
    ev.Handle = g_Host.Timers.front().Handle;
    ev.State = BML_TIMER_RUNNING;
    ev.Type = BML_TIMER_ONCE;
    ev.TimeBase = BML_TIMER_TIMEBASE_TIME;
    EXPECT_EQ(
        g_Host.Timers.front().Callback(g_Host.Timers.front().UserData, g_Host.ValidContext, &ev, &cont),
        BML_OK);
    EXPECT_EQ(g_Host.ActiveBlockCount, 0u);
    EXPECT_EQ(DebugUtilitiesTestAccess::ChangeBallCd(*m_Mod), 0);
    g_Host.Keys[BML_KEY_I].Pressed = 0;

    // 2. Suicide cooldown is restored immediately when timer scheduling fails.
    g_Host.FailTimerRegister = true;
    g_Host.Keys[BML_KEY_R].Pressed = 1;
    DebugUtilitiesTestAccess::OnProcessSuicide(*m_Mod, ctx);
    EXPECT_EQ(g_Host.ExecutedLines.size(), 1u);
    EXPECT_FALSE(DebugUtilitiesTestAccess::SuicideCd(*m_Mod));
    DebugUtilitiesTestAccess::OnProcessSuicide(*m_Mod, ctx);
    EXPECT_EQ(g_Host.ExecutedLines.size(), 2u);
    g_Host.Keys[BML_KEY_R].Pressed = 0;

    // 3. AddLife cooldown is restored immediately when timer scheduling fails.
    g_Host.Keys[BML_KEY_L].Pressed = 1;
    DebugUtilitiesTestAccess::OnProcessAddLife(*m_Mod, ctx);
    EXPECT_FALSE(DebugUtilitiesTestAccess::AddLifeCd(*m_Mod));

    g_Host.FailTimerRegister = false;
    DebugUtilitiesTestAccess::OnProcessAddLife(*m_Mod, ctx);
    EXPECT_TRUE(DebugUtilitiesTestAccess::AddLifeCd(*m_Mod));
    ASSERT_EQ(g_Host.Timers.size(), 2u);
    ev.Handle = g_Host.Timers.back().Handle;
    EXPECT_EQ(
        g_Host.Timers.back().Callback(g_Host.Timers.back().UserData, g_Host.ValidContext, &ev, &cont),
        BML_OK);
    EXPECT_FALSE(DebugUtilitiesTestAccess::AddLifeCd(*m_Mod));
}

TEST_F(DebugUtilitiesBehaviorTest, FailedBallChangeActivationRestoresTrafoAndPhysics) {
    const auto ctx = Ctx();
    DebugUtilitiesTestAccess::InitConfig(*m_Mod, ctx);
    auto *level = CKDataArray::Cast(m_CK->CreateObject(CKCID_DATAARRAY, "CurrentLevel"));
    auto *ball = CK3dEntity::Cast(m_CK->CreateObject(CKCID_3DOBJECT, "Ball_Wood"));
    auto *picker = CKBehavior::Cast(m_CK->CreateObject(CKCID_BEHAVIOR, "Picker"));
    auto *setBall = CKBehavior::Cast(m_CK->CreateObject(CKCID_BEHAVIOR, "set new Ball"));
    auto *physics = CKBehavior::Cast(m_CK->CreateObject(CKCID_BEHAVIOR, "physicalize new Ball"));
    auto *parent = CKBehavior::Cast(m_CK->CreateObject(CKCID_BEHAVIOR, "New Ball"));
    ASSERT_NE(level, nullptr);
    ASSERT_NE(ball, nullptr);
    ASSERT_NE(picker, nullptr);
    ASSERT_NE(setBall, nullptr);
    ASSERT_NE(physics, nullptr);
    ASSERT_NE(parent, nullptr);
    level->InsertColumn(-1, CKARRAYTYPE_INT, "Id");
    level->InsertColumn(-1, CKARRAYTYPE_OBJECT, "Ball");
    level->AddRow();
    ASSERT_TRUE(level->SetElementObject(0, 1, ball));
    picker->UseGraph();
    auto *pin = picker->CreateInputParameter("Trafo", CKPGUID_STRING);
    auto *trafo = picker->CreateLocalParameter("Current", CKPGUID_STRING);
    ASSERT_NE(pin, nullptr);
    ASSERT_NE(trafo, nullptr);
    ASSERT_EQ(trafo->SetStringValue("wood"), CK_OK);
    ASSERT_EQ(pin->SetDirectSource(trafo), CK_OK);
    setBall->UseFunction();
    setBall->AddInput("In");
    physics->UseFunction();
    physics->AddInput("In");
    parent->UseGraph();
    ASSERT_EQ(parent->AddSubBehavior(physics), CK_OK);
    DebugUtilitiesTestAccess::BindRefs(*m_Mod, ctx, level, nullptr, nullptr);
    ASSERT_TRUE(DebugUtilitiesTestAccess::BindChangeBall(*m_Mod, ctx, picker, setBall, physics));

    g_Host.Keys[BML_KEY_I].Pressed = 1;
    DebugUtilitiesTestAccess::OnProcessChangeBall(*m_Mod, ctx);
    ASSERT_EQ(g_Host.Timers.size(), 1u);
    ASSERT_EQ(setBall->DeleteInput(0), CK_OK);
    const auto &timer = g_Host.Timers.front();
    BML_TimerEvent event{};
    event.StructSize = sizeof(event);
    event.Handle = timer.Handle;
    event.State = BML_TIMER_RUNNING;
    event.Type = BML_TIMER_ONCE;
    event.TimeBase = BML_TIMER_TIMEBASE_TIME;
    std::uint32_t next = 0;
    ASSERT_EQ(timer.Callback(timer.UserData, g_Host.ValidContext, &event, &next), BML_OK);

    EXPECT_EQ(g_Host.ActiveBlockCount, 0u);
    EXPECT_EQ(DebugUtilitiesTestAccess::ChangeBallCd(*m_Mod), 0);
    EXPECT_EQ(BML::Test::MockBehavior21::CallCounter(), 1);
    EXPECT_STREQ(static_cast<const char *>(trafo->GetReadDataPtr(FALSE)), "wood");
    EXPECT_TRUE(physics->IsActive());
    EXPECT_TRUE(parent->IsActive());
}

TEST_F(DebugUtilitiesBehaviorTest, SummonAcquiresAtMostOneBlockWhenMultipleKeysArePressed) {
    const auto ctx = Ctx();
    DebugUtilitiesTestAccess::InitConfig(*m_Mod, ctx);

    // Hold two summon keys (J and K) in the same frame; only the first acquires a block.
    g_Host.Keys[BML_KEY_J].Down = 1;
    g_Host.Keys[BML_KEY_K].Down = 1;
    DebugUtilitiesTestAccess::OnProcessSummon(*m_Mod, ctx);
    EXPECT_EQ(g_Host.AcquireBlockCalls, 1);
    EXPECT_EQ(g_Host.ReleaseBlockCalls, 0);
    EXPECT_EQ(g_Host.ActiveBlockCount, 1u);

    // Releasing the selected key finishes summoning and releases the single block.
    g_Host.Keys[BML_KEY_J].Down = 0;
    g_Host.Keys[BML_KEY_K].Down = 0;
    DebugUtilitiesTestAccess::OnProcessSummon(*m_Mod, ctx);
    EXPECT_EQ(g_Host.ReleaseBlockCalls, 1);
    EXPECT_EQ(g_Host.ActiveBlockCount, 0u);
}

} // namespace
