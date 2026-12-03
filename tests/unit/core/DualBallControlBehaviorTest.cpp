#include <gtest/gtest.h>

#include "DualBallControl.h"
#include "MockBehavior21Host.h"

#include <BML/Behavior.hpp>
#include <BML/Engine.hpp>

#include <array>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct DualBallControlTestAccess {
    static void BindSwitchScene(DualBallControl &mod, const BML::Context &ctx,
                                CKBehavior *ingameScript,
                                CKDataArray *curLevel, CK3dEntity *camTarget,
                                CKTargetCamera *inGameCam, CK3dEntity *camPos,
                                CK3dObject *mainBall, CK3dObject *dualBall) {
        mod.m_SwitchKey = ctx.Config().Key("Misc", "SwitchKey", BML::Key::X, "Switch");
        mod.m_DualActive = true;
        mod.m_BallNavActive = true;
        mod.m_SwitchProgress = 0.0f;
        mod.OnEditScript_Gameplay_Ingame(ctx, ingameScript);
        mod.m_CurLevel = BML::Engine::ObjectRef<CKDataArray>(
            BML::Engine::ReferenceObject(ctx, curLevel).ValueOr({}));
        mod.m_CamTarget = BML::Engine::ObjectRef<CK3dEntity>(
            BML::Engine::ReferenceObject(ctx, camTarget).ValueOr({}));
        mod.m_InGameCam = BML::Engine::ObjectRef<CKTargetCamera>(
            BML::Engine::ReferenceObject(ctx, inGameCam).ValueOr({}));
        mod.m_CamPos = BML::Engine::ObjectRef<CK3dEntity>(
            BML::Engine::ReferenceObject(ctx, camPos).ValueOr({}));

        mod.m_Balls = {mainBall, nullptr, mainBall};
        mod.m_DualBalls = {dualBall, nullptr, dualBall};
        mod.m_TrafoTypes = {"paper", "wood", "stone"};
        mod.m_PhysicsBalls = {
            {"", 0.7f, 0.4f, 1.0f, 0.1f, 0.1f},
            {"", 0.7f, 0.4f, 1.0f, 0.1f, 0.1f},
            {"", 0.7f, 0.4f, 1.0f, 0.1f, 0.1f},
        };
        mod.m_DualBallType = 0;
    }

    static float SwitchProgress(const DualBallControl &mod) { return mod.m_SwitchProgress; }
    static void ClearCamTarget(DualBallControl &mod) { mod.m_CamTarget = {}; }
};

namespace {

struct QueuedTimer {
    BML_TimerHandle Handle = 0;
    uint32_t Type = BML_TIMER_ONCE;
    BML_TimerCallback Callback = nullptr;
    void *UserData = nullptr;
    BML_ReleaseCallback Release = nullptr;
};

struct MockHost {
    BML_ModContextHandle ValidContext = 702;
    std::string OwnerId = "DualBallControl";
    CKContext *EngineContext = nullptr;
    std::vector<std::pair<uint32_t, std::string>> Logs;
    std::unordered_map<CK_ID, CKObject *> Objects;
    std::array<BML_InputKeyState, 256> Keys{};

    bool FailOnceTimerRegister = false;
    bool FailIntervalTimerRegister = false;
    int BehaviorCalls = 0;
    BML_TimerHandle NextTimerHandle = 200;
    std::vector<QueuedTimer> Timers;

    std::map<std::pair<std::string, std::string>, std::pair<BML_ConfigPropertyHandle, uint32_t>>
        Configs;
    BML_ConfigPropertyHandle NextConfigHandle = 1;

    void Reset() {
        ValidContext = 702;
        OwnerId = "DualBallControl";
        Logs.clear();
        Objects.clear();
        Keys.fill({});
        FailOnceTimerRegister = false;
        FailIntervalTimerRegister = false;
        BehaviorCalls = 0;
        NextTimerHandle = 200;
        Timers.clear();
        Configs.clear();
        NextConfigHandle = 1;
    }
};

MockHost g_Host;

const BML_ModContextInterface g_ContextApi{
    BML_IFACE_HEADER(BML_ModContextInterface, BML_MOD_CONTEXT_INTERFACE_ID, 1, 0),
    BML::Detail::Cdecl<[](BML_ModContextHandle h, BML_ModHandle *out) -> int {
        if (h != g_Host.ValidContext || !out)
            return BML_ERROR_INVALID_HANDLE;
        *out = 12;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ModHandle, BML_ModVisitor, void *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, BML_ModHandle *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ModVisitor, void *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t level, const char *msg, size_t len) -> int {
        g_Host.Logs.emplace_back(level, msg ? std::string(msg, len) : std::string{});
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
            *out = it->second.first;
            return BML_OK;
        }
        const auto handle = g_Host.NextConfigHandle++;
        const uint32_t keyVal =
            def->DefaultValue && def->DefaultValue->Type == BML_CONFIG_TYPE_KEY
                ? def->DefaultValue->Data.Key
                : 0u;
        g_Host.Configs.emplace(std::move(key), std::make_pair(handle, keyVal));
        *out = handle;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, const char *,
                          BML_ConfigPropertyHandle *) -> int { return BML_ERROR_NOT_FOUND; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ConfigPropertyHandle prop,
                          BML_ConfigPropertyVisitor visitor, void *userData) -> int {
        for (const auto &[k, v] : g_Host.Configs) {
            if (v.first != prop)
                continue;
            if (!visitor)
                return BML_OK;
            BML_ConfigValue val{sizeof(val), BML_CONFIG_TYPE_KEY, {}};
            val.Data.Key = v.second;
            BML_ConfigPropertyDefinition def{sizeof(def), k.first.c_str(), k.second.c_str(),
                                             &val,         "",              0,
                                             nullptr,      0};
            BML_ConfigPropertyInfo info{sizeof(info), v.first, &def, &val};
            return visitor(userData, &info);
        }
        return BML_ERROR_INVALID_HANDLE;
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
        out->Keys = g_Host.Keys.data();
        out->KeyCount = g_Host.Keys.size();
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
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, BML_InputBlockHandle *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_InputBlockHandle) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, uint32_t *) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_InputCursorState *) -> int {
        return BML_ERROR_UNAVAILABLE;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t) -> int { return BML_OK; }>::Call,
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
    if (!out || !ptr)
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
    BML::Detail::Cdecl<[](const char *, BML_ObjectRef *out) -> int {
        if (out)
            *out = {};
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](const char *, int, BML_ObjectRef *out) -> int {
        if (out)
            *out = {};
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
        const uint32_t type = def ? def->Type : BML_TIMER_ONCE;
        if ((type == BML_TIMER_ONCE && g_Host.FailOnceTimerRegister) ||
            (type == BML_TIMER_INTERVAL && g_Host.FailIntervalTimerRegister)) {
            return BML_ERROR_FAIL;
        }
        *out = g_Host.NextTimerHandle++;
        g_Host.Timers.push_back({*out, type, cb, ud, rel});
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_TimerHandle, BML_TimerVisitor, void *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_TimerHandle) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_TimerHandle) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_TimerHandle) -> int { return BML_OK; }>::Call,
};

const BML_BehaviorInterface g_BehaviorApi{
    .Header = BML_IFACE_HEADER(BML_BehaviorInterface, BML_BEHAVIOR_INTERFACE_ID,
                               BML_BEHAVIOR_INTERFACE_MAJOR, BML_BEHAVIOR_INTERFACE_MINOR),
    .OpenSession = BML::Detail::Cdecl<[](BML_ModContextHandle, BML_BehaviorSession *outSession,
                                          BML_BehaviorStatus *) -> int {
        *outSession = reinterpret_cast<BML_BehaviorSession>(0x1);
        return BML_OK;
    }>::Call,
    .CloseSession = BML::Detail::Cdecl<[](BML_BehaviorSession) -> int { return BML_OK; }>::Call,
    .Call = BML::Detail::Cdecl<[](BML_BehaviorSession, BML_ObjectRef, const BML_BehaviorBlock *block,
                                  const BML_BehaviorFramePolicy *, const BML_BehaviorSelector *,
                                  BML_BehaviorRun *outRun, BML_BehaviorRunInfo *info,
                                  BML_BehaviorStatus *) -> int {
        ++g_Host.BehaviorCalls;
        *outRun = reinterpret_cast<BML_BehaviorRun>(0x2);
        if (info) {
            info->StructSize = sizeof(*info);
            info->Kind = BML_BEHAVIOR_RUN_CALL;
            info->State = BML_BEHAVIOR_RUN_READY;
            info->Flags = 0;
            info->Prototype.StructSize = sizeof(info->Prototype);
            if (block) {
                info->Prototype.Prototype = block->Prototype;
                info->Prototype.Generation =
                    block->PrototypeGeneration ? block->PrototypeGeneration : 1;
            }
            info->Status.StructSize = sizeof(info->Status);
        }
        return BML_OK;
    }>::Call,
    .ReadRun = BML::Detail::Cdecl<[](BML_BehaviorRun, BML_BehaviorRunInfo *info,
                                     BML_BehaviorStatus *) -> int {
        if (info) {
            info->StructSize = sizeof(*info);
            info->Kind = BML_BEHAVIOR_RUN_CALL;
            info->State = BML_BEHAVIOR_RUN_READY;
            info->Flags = 0;
            info->Status.StructSize = sizeof(info->Status);
        }
        return BML_OK;
    }>::Call,
    .CloseRun = BML::Detail::Cdecl<[](BML_BehaviorRun) -> int { return BML_OK; }>::Call,
    .Reference = BML::Detail::Cdecl<[](BML_BehaviorSession, uint32_t object,
                                       BML_ObjectRef *outRef, BML_BehaviorStatus *) -> int {
        *outRef = {1, object, 1};
        return BML_OK;
    }>::Call,
    .ValidateBlock = BML::Detail::Cdecl<[](BML_BehaviorSession, const BML_BehaviorBlock *block,
                                           BML_BehaviorPrototypeRef *outPrototype,
                                           BML_BehaviorStatus *) -> int {
        if (outPrototype && block) {
            outPrototype->StructSize = sizeof(*outPrototype);
            outPrototype->Prototype = block->Prototype;
            outPrototype->Generation = 1;
        }
        return BML_OK;
    }>::Call,
    .AttachHook = BML::Detail::Cdecl<[](BML_BehaviorSession, BML_ObjectRef,
                                        const BML_BehaviorHookFunction *,
                                        const BML_BehaviorHookBlock *, BML_BehaviorRun *,
                                        BML_BehaviorRunInfo *, BML_BehaviorStatus *) -> int {
        return BML_OK;
    }>::Call,
};

template <class Base>
class Stub3dEntity : public Base {
public:
    Stub3dEntity(CKContext *ctx, CK_CLASSID classId)
        : m_ClassId(classId),
          m_World(VxMatrix::Identity()),
          m_InverseWorld(VxMatrix::Identity()),
          m_Position(0.0f, 0.0f, 0.0f) {
        if (this->m_ID == 0 && ctx && ctx->m_ObjectManager) {
            this->m_Context = ctx;
            this->m_ID = ctx->m_ObjectManager->RegisterObject(this);
        }
    }

    CK_CLASSID GetClassID() override { return m_ClassId; }

    // CKRenderObject
    CKBOOL IsInRenderContext(CKRenderContext *) override { return FALSE; }
    CKBOOL IsRootObject() override { return FALSE; }
    CKBOOL IsToBeRendered() override { return FALSE; }
    void SetZOrder(int) override {}
    int GetZOrder() override { return 0; }
    CKBOOL IsToBeRenderedLast() override { return FALSE; }
    CKBOOL AddPreRenderCallBack(CK_RENDEROBJECT_CALLBACK, void *, CKBOOL) override { return TRUE; }
    CKBOOL RemovePreRenderCallBack(CK_RENDEROBJECT_CALLBACK, void *) override { return TRUE; }
    CKBOOL SetRenderCallBack(CK_RENDEROBJECT_CALLBACK, void *) override { return TRUE; }
    CKBOOL RemoveRenderCallBack() override { return TRUE; }
    CKBOOL AddPostRenderCallBack(CK_RENDEROBJECT_CALLBACK, void *, CKBOOL) override { return TRUE; }
    CKBOOL RemovePostRenderCallBack(CK_RENDEROBJECT_CALLBACK, void *) override { return TRUE; }
    void RemoveAllCallbacks() override {}

    // CK3dEntity
    int GetChildrenCount() const override { return 0; }
    CK3dEntity *GetChild(int) const override { return nullptr; }
    CKBOOL SetParent(CK3dEntity *, CKBOOL) override { return TRUE; }
    CK3dEntity *GetParent() const override { return nullptr; }
    CKBOOL AddChild(CK3dEntity *, CKBOOL) override { return TRUE; }
    CKBOOL AddChildren(const XObjectPointerArray &, CKBOOL) override { return TRUE; }
    CKBOOL RemoveChild(CK3dEntity *) override { return TRUE; }
    CKBOOL CheckIfSameKindOfHierarchy(CK3dEntity *, CKBOOL) const override { return FALSE; }
    CK3dEntity *HierarchyParser(CK3dEntity *) const override { return nullptr; }
    CKDWORD GetFlags() const override { return 0; }
    void SetFlags(CKDWORD) override {}
    void SetPickable(CKBOOL) override {}
    CKBOOL IsPickable() const override { return FALSE; }
    void SetRenderChannels(CKBOOL) override {}
    CKBOOL AreRenderChannelsVisible() const override { return FALSE; }
    CKBOOL IsInViewFrustrum(CKRenderContext *, CKDWORD) override { return FALSE; }
    CKBOOL IsInViewFrustrumHierarchic(CKRenderContext *) override { return FALSE; }
    void IgnoreAnimations(CKBOOL) override {}
    CKBOOL AreAnimationIgnored() const override { return FALSE; }
    CKBOOL IsAllInsideFrustrum() const override { return FALSE; }
    CKBOOL IsAllOutsideFrustrum() const override { return FALSE; }
    void SetRenderAsTransparent(CKBOOL) override {}
    CKDWORD GetMoveableFlags() const override { return 0; }
    void SetMoveableFlags(CKDWORD) override {}
    CKDWORD ModifyMoveableFlags(CKDWORD, CKDWORD) override { return 0; }
    CKMesh *GetCurrentMesh() const override { return nullptr; }
    CKMesh *SetCurrentMesh(CKMesh *, CKBOOL) override { return nullptr; }
    int GetMeshCount() const override { return 0; }
    CKMesh *GetMesh(int) const override { return nullptr; }
    CKERROR AddMesh(CKMesh *) override { return CK_OK; }
    CKERROR RemoveMesh(CKMesh *) override { return CK_OK; }
    void LookAt(const VxVector *, CK3dEntity *, CKBOOL) override {}
    void Rotate3f(float, float, float, float, CK3dEntity *, CKBOOL) override {}
    void Rotate(const VxVector *, float, CK3dEntity *, CKBOOL) override {}
    void Translate3f(float, float, float, CK3dEntity *, CKBOOL) override {}
    void Translate(const VxVector *, CK3dEntity *, CKBOOL) override {}
    void AddScale3f(float, float, float, CKBOOL, CKBOOL) override {}
    void AddScale(const VxVector *, CKBOOL, CKBOOL) override {}
    void SetPosition3f(float X, float Y, float Z, CK3dEntity * = nullptr, CKBOOL = FALSE) override {
        m_Position.Set(X, Y, Z);
    }
    void SetPosition(const VxVector *Pos, CK3dEntity * = nullptr, CKBOOL = FALSE) override {
        if (Pos)
            m_Position = *Pos;
    }
    void GetPosition(VxVector *Pos, CK3dEntity * = nullptr) const override {
        if (Pos)
            *Pos = m_Position;
    }
    void SetOrientation(const VxVector *, const VxVector *, const VxVector *, CK3dEntity *,
                        CKBOOL) override {}
    void GetOrientation(VxVector *, VxVector *, VxVector *, CK3dEntity *) override {}
    void SetQuaternion(const VxQuaternion *, CK3dEntity *, CKBOOL, CKBOOL) override {}
    void GetQuaternion(VxQuaternion *, CK3dEntity *) override {}
    void SetScale3f(float, float, float, CKBOOL, CKBOOL) override {}
    void SetScale(const VxVector *, CKBOOL, CKBOOL) override {}
    void GetScale(VxVector *, CKBOOL) override {}
    CKBOOL ConstructWorldMatrix(const VxVector *, const VxVector *, const VxQuaternion *) override {
        return TRUE;
    }
    CKBOOL ConstructWorldMatrixEx(const VxVector *, const VxVector *, const VxQuaternion *,
                                  const VxQuaternion *, float) override {
        return TRUE;
    }
    CKBOOL ConstructLocalMatrix(const VxVector *, const VxVector *, const VxQuaternion *) override {
        return TRUE;
    }
    CKBOOL ConstructLocalMatrixEx(const VxVector *, const VxVector *, const VxQuaternion *,
                                  const VxQuaternion *, float) override {
        return TRUE;
    }
    CKBOOL Render(CKRenderContext *, CKDWORD) override { return TRUE; }
    int RayIntersection(const VxVector *, const VxVector *, VxIntersectionDesc *, CK3dEntity *,
                        CK_RAYINTERSECTION) override {
        return 0;
    }
    void GetRenderExtents(VxRect &) const override {}
    const VxMatrix &GetLastFrameMatrix() const override { return m_World; }
    void SetLocalMatrix(const VxMatrix &Mat, CKBOOL = FALSE) override { m_World = Mat; }
    const VxMatrix &GetLocalMatrix() const override { return m_World; }
    void SetWorldMatrix(const VxMatrix &Mat, CKBOOL = FALSE) override { m_World = Mat; }
    const VxMatrix &GetWorldMatrix() const override { return m_World; }
    const VxMatrix &GetInverseWorldMatrix() const override { return m_InverseWorld; }
    void Transform(VxVector *, const VxVector *, CK3dEntity *) const override {}
    void InverseTransform(VxVector *, const VxVector *, CK3dEntity *) const override {}
    void TransformVector(VxVector *, const VxVector *, CK3dEntity *) const override {}
    void InverseTransformVector(VxVector *, const VxVector *, CK3dEntity *) const override {}
    void TransformMany(VxVector *, const VxVector *, int, CK3dEntity *) const override {}
    void InverseTransformMany(VxVector *, const VxVector *, int, CK3dEntity *) const override {}
    void ChangeReferential(CK3dEntity *) override {}
    CKPlace *GetReferencePlace() const override { return nullptr; }
    void AddObjectAnimation(CKObjectAnimation *) override {}
    void RemoveObjectAnimation(CKObjectAnimation *) override {}
    CKObjectAnimation *GetObjectAnimation(int) const override { return nullptr; }
    int GetObjectAnimationCount() const override { return 0; }
    CKSkin *CreateSkin() override { return nullptr; }
    CKBOOL DestroySkin() override { return TRUE; }
    CKBOOL UpdateSkin() override { return TRUE; }
    CKSkin *GetSkin() const override { return nullptr; }
    void UpdateBox(CKBOOL) override {}
    const VxBbox &GetBoundingBox(CKBOOL) override { return m_Box; }
    CKBOOL SetBoundingBox(const VxBbox *, CKBOOL) override { return TRUE; }
    const VxBbox &GetHierarchicalBox(CKBOOL) override { return m_Box; }
    CKBOOL GetBaryCenter(VxVector *) override { return FALSE; }
    float GetRadius() override { return 0.0f; }

private:
    CK_CLASSID m_ClassId = CKCID_3DENTITY;
    VxMatrix m_World{};
    VxMatrix m_InverseWorld{};
    VxVector m_Position{};
    VxBbox m_Box{};
};

class Stub3dObject final : public Stub3dEntity<CK3dObject> {
public:
    using Stub3dEntity<CK3dObject>::Stub3dEntity;
};

class StubTargetCamera final : public Stub3dEntity<CKTargetCamera> {
public:
    using Stub3dEntity<CKTargetCamera>::Stub3dEntity;

    float GetFrontPlane() override { return 1.0f; }
    void SetFrontPlane(float) override {}
    float GetBackPlane() override { return 4000.0f; }
    void SetBackPlane(float) override {}
    float GetFov() override { return 0.5f; }
    void SetFov(float) override {}
    int GetProjectionType() override { return CK_PERSPECTIVEPROJECTION; }
    void SetProjectionType(int) override {}
    void SetOrthographicZoom(float) override {}
    float GetOrthographicZoom() override { return 1.0f; }
    void SetAspectRatio(int, int) override {}
    void GetAspectRatio(int &w, int &h) override {
        w = 4;
        h = 3;
    }
    void ComputeProjectionMatrix(VxMatrix &mat) override { mat = VxMatrix::Identity(); }
    void ResetRoll() override {}
    void Roll(float) override {}
    CK3dEntity *GetTarget() override { return m_Target; }
    void SetTarget(CK3dEntity *target) override { m_Target = target; }

private:
    CK3dEntity *m_Target = nullptr;
};

CKObject *CreateStub3dEntity(CKContext *ctx) {
    return new Stub3dObject(ctx, CKCID_3DENTITY);
}
CKObject *CreateStub3dObject(CKContext *ctx) {
    return new Stub3dObject(ctx, CKCID_3DOBJECT);
}
CKObject *CreateStubCamera(CKContext *ctx) {
    return new StubTargetCamera(ctx, CKCID_CAMERA);
}
CKObject *CreateStubTargetCamera(CKContext *ctx) {
    return new StubTargetCamera(ctx, CKCID_TARGETCAMERA);
}

CKSTRING StubRenderObjectName() { return const_cast<CKSTRING>("RenderObject"); }
CKSTRING Stub3dEntityName() { return const_cast<CKSTRING>("3DEntity"); }
CKSTRING Stub3dObjectName() { return const_cast<CKSTRING>("3DObject"); }
CKSTRING StubCameraName() { return const_cast<CKSTRING>("Camera"); }
CKSTRING StubTargetCameraName() { return const_cast<CKSTRING>("TargetCamera"); }

void RegisterStub3dClasses() {
    CKClassRegister(CKCID_RENDEROBJECT, CKCID_BEOBJECT, nullptr, nullptr, StubRenderObjectName,
                    nullptr, nullptr);
    CKClassRegister(CKCID_3DENTITY, CKCID_RENDEROBJECT, nullptr, CreateStub3dEntity,
                    Stub3dEntityName, nullptr, nullptr);
    CKClassRegister(CKCID_3DOBJECT, CKCID_3DENTITY, nullptr, CreateStub3dObject, Stub3dObjectName,
                    nullptr, nullptr);
    CKClassRegister(CKCID_CAMERA, CKCID_3DENTITY, nullptr, CreateStubCamera, StubCameraName,
                    nullptr, nullptr);
    CKClassRegister(CKCID_TARGETCAMERA, CKCID_CAMERA, nullptr, CreateStubTargetCamera,
                    StubTargetCameraName, nullptr, nullptr);
    CKBuildClassHierarchyTable();
}

class DualBallControlBehaviorTest : public ::testing::Test {
protected:
    void SetUp() override {
        g_Host.Reset();
        ASSERT_EQ(CKStartUp(), CK_OK);
        RegisterStub3dClasses();
        ASSERT_EQ(CKCreateContext(&m_CK, nullptr, 0,
                                  CK_CONFIG_DISABLEDINPUT | CK_CONFIG_DISABLEDSOUND),
                  CK_OK);
        ASSERT_NE(m_CK, nullptr);
        g_Host.EngineContext = m_CK;
        BML::Test::MockBehavior21::ContextPtr() = m_CK;
        BML::Test::MockBehavior21::CallCounter() = 0;

        ASSERT_EQ(BML::Mod::Detail::Export<DualBallControl>::CreateWithOwner(
                      g_Host.ValidContext, g_Host.OwnerId, &m_Slot),
                  BML_OK);
        m_Gen = static_cast<BML::Mod::Detail::ModSlot<DualBallControl> *>(m_Slot)->Base.Generation;
        m_Mod = &static_cast<BML::Mod::Detail::ModSlot<DualBallControl> *>(m_Slot)->ModInstance;
    }

    void TearDown() override {
        for (auto &t : g_Host.Timers) {
            if (t.Release)
                t.Release(t.UserData);
        }
        g_Host.Timers.clear();
        if (m_Slot) {
            (void)BML::Mod::Detail::Export<DualBallControl>::OnUnload(m_Slot, g_Host.ValidContext);
            BML::Mod::Detail::Export<DualBallControl>::Destroy(m_Slot);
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

    struct SceneFixtures {
        CKParameter *NearestTrafo = nullptr;
        CKBehavior *DynPos = nullptr;
    };

    SceneFixtures BuildSwitchScene() {
        const auto ctx = Ctx();
        auto *ingame = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Gameplay_Ingame")));
        EXPECT_NE(ingame, nullptr);
        ingame->UseGraph();

        auto *ballMgr =
            CKBehavior::Cast(m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("BallManager")));
        EXPECT_NE(ballMgr, nullptr);
        ballMgr->UseGraph();
        ballMgr->AddOutput("Out");
        ingame->AddSubBehavior(ballMgr);

        auto *deact = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Deactivate Ball")));
        EXPECT_NE(deact, nullptr);
        deact->UseFunction();
        deact->AddInput("In");
        ballMgr->AddSubBehavior(deact);

        auto *dynPos = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("TT Set Dynamic Position")));
        EXPECT_NE(dynPos, nullptr);
        dynPos->UseFunction();
        dynPos->AddInput("On");
        dynPos->AddInput("Off");
        ingame->AddSubBehavior(dynPos);

        auto *bmToDyn = CKBehaviorLink::Cast(m_CK->CreateObject(CKCID_BEHAVIORLINK));
        EXPECT_NE(bmToDyn, nullptr);
        bmToDyn->SetInBehaviorIO(ballMgr->GetOutput(0));
        bmToDyn->SetOutBehaviorIO(dynPos->GetInput(0));
        ingame->AddSubBehaviorLink(bmToDyn);

        auto *trafoMgr = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Trafo Manager")));
        EXPECT_NE(trafoMgr, nullptr);
        trafoMgr->UseGraph();
        ingame->AddSubBehavior(trafoMgr);

        auto *setNewBall = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("set new Ball")));
        EXPECT_NE(setNewBall, nullptr);
        setNewBall->UseGraph();
        setNewBall->AddInput("In");
        trafoMgr->AddSubBehavior(setNewBall);

        auto *sop = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Switch On Parameter")));
        EXPECT_NE(sop, nullptr);
        sop->UseFunction();
        setNewBall->AddSubBehavior(sop);
        auto *sopPin0 = sop->CreateInputParameter("Trafo", CKPGUID_STRING);
        auto *curTrafo = setNewBall->CreateLocalParameter("CurTrafo", CKPGUID_STRING);
        EXPECT_NE(curTrafo, nullptr);
        sopPin0->SetDirectSource(curTrafo);

        auto *gnig = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Get Nearest In Group")));
        EXPECT_NE(gnig, nullptr);
        gnig->UseFunction();
        trafoMgr->AddSubBehavior(gnig);
        (void)gnig->CreateOutputParameter("NearestObj", CKPGUID_3DENTITY);
        auto *nearestTrafo = gnig->CreateOutputParameter("NearestDist", CKPGUID_FLOAT);
        EXPECT_NE(nearestTrafo, nullptr);
        float dist = 10.0f;
        nearestTrafo->SetValue(&dist, sizeof(dist));

        auto *mainBall =
            CK3dObject::Cast(m_CK->CreateObject(CKCID_3DOBJECT, const_cast<char *>("Ball_Paper")));
        EXPECT_NE(mainBall, nullptr);
        auto *dualBall = CK3dObject::Cast(
            m_CK->CreateObject(CKCID_3DOBJECT, const_cast<char *>("Ball_Paper_Dual")));
        EXPECT_NE(dualBall, nullptr);

        auto *curLevel =
            CKDataArray::Cast(m_CK->CreateObject(CKCID_DATAARRAY, const_cast<char *>("CurLevel")));
        EXPECT_NE(curLevel, nullptr);
        curLevel->InsertColumn(-1, CKARRAYTYPE_INT, const_cast<char *>("Id"));
        curLevel->InsertColumn(-1, CKARRAYTYPE_OBJECT, const_cast<char *>("Ball"));
        curLevel->AddRow();
        curLevel->SetElementObject(0, 1, mainBall);
        EXPECT_EQ(curLevel->GetElementObject(0, 1), mainBall);

        auto *camTarget =
            CK3dEntity::Cast(m_CK->CreateObject(CKCID_3DENTITY, const_cast<char *>("Cam_Target")));
        EXPECT_NE(camTarget, nullptr);
        auto *inGameCam = CKTargetCamera::Cast(
            m_CK->CreateObject(CKCID_TARGETCAMERA, const_cast<char *>("InGameCam")));
        EXPECT_NE(inGameCam, nullptr);
        auto *camPos =
            CK3dEntity::Cast(m_CK->CreateObject(CKCID_3DENTITY, const_cast<char *>("Cam_Pos")));
        EXPECT_NE(camPos, nullptr);

        DualBallControlTestAccess::BindSwitchScene(
            *m_Mod, ctx, ingame, curLevel, camTarget, inGameCam, camPos, mainBall, dualBall);
        return {nearestTrafo, dynPos};
    }

    uint32_t FireTimerAt(size_t index) {
        auto &t = g_Host.Timers.at(index);
        uint32_t cont = 0;
        BML_TimerEvent ev{};
        ev.StructSize = sizeof(ev);
        ev.Handle = t.Handle;
        ev.State = BML_TIMER_RUNNING;
        ev.Type = t.Type;
        ev.TimeBase = BML_TIMER_TIMEBASE_TICK;
        EXPECT_EQ(t.Callback(t.UserData, g_Host.ValidContext, &ev, &cont), BML_OK);
        return cont;
    }

    CKContext *m_CK = nullptr;
    void *m_Slot = nullptr;
    uint64_t m_Gen = 0;
    DualBallControl *m_Mod = nullptr;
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
    else if (std::strcmp(id, BML_GAMEPLAY_INTERFACE_ID) == 0)
        table = &g_GameplayApi;
    else if (std::strcmp(id, BML_ENGINE_INTERFACE_ID) == 0)
        table = &g_EngineApi;
    else if (std::strcmp(id, BML_SCENE_INTERFACE_ID) == 0)
        table = &g_SceneApi;
    else if (std::strcmp(id, BML_TIMER_INTERFACE_ID) == 0)
        table = &g_TimerApi;
    else if (std::strcmp(id, BML_BEHAVIOR_INTERFACE_ID) == 0) {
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

TEST_F(DualBallControlBehaviorTest, FailedAfterTicksDoesNotDeactivateDynamicPosition) {
    auto scene = BuildSwitchScene();
    const auto ctx = Ctx();
    g_Host.Keys[BML_KEY_X].Pressed = 1;

    m_Mod->OnProcess(ctx);
    ASSERT_EQ(g_Host.Timers.size(), 1u);

    g_Host.FailOnceTimerRegister = true;
    (void)FireTimerAt(0);
    EXPECT_EQ(g_Host.Timers.size(), 1u);
    EXPECT_EQ(BML::Test::MockBehavior21::CallCounter(), 0);
    EXPECT_FALSE(scene.DynPos->IsInputActive(1));
    EXPECT_FLOAT_EQ(DualBallControlTestAccess::SwitchProgress(*m_Mod), 0.0f);
    EXPECT_FALSE(g_Host.Logs.empty());
}

TEST_F(DualBallControlBehaviorTest, FailedEveryTicksRollsBackSwitchProgressAndRestoresDynamicPosition) {
    auto scene = BuildSwitchScene();
    const auto ctx = Ctx();
    g_Host.Keys[BML_KEY_X].Pressed = 1;

    m_Mod->OnProcess(ctx);
    ASSERT_EQ(g_Host.Timers.size(), 1u);
    (void)FireTimerAt(0);
    ASSERT_EQ(g_Host.Timers.size(), 2u);
    EXPECT_TRUE(scene.DynPos->IsInputActive(1));
    scene.DynPos->ActivateInput(1, FALSE);

    g_Host.FailIntervalTimerRegister = true;
    (void)FireTimerAt(1);
    EXPECT_EQ(g_Host.Timers.size(), 2u);
    EXPECT_FLOAT_EQ(DualBallControlTestAccess::SwitchProgress(*m_Mod), 0.0f);
    EXPECT_TRUE(scene.DynPos->IsInputActive(0));
    EXPECT_FALSE(g_Host.Logs.empty());
}

TEST_F(DualBallControlBehaviorTest, MissingBorrowInEveryTicksResetsSwitchProgressAndStopsTimer) {
    auto scene = BuildSwitchScene();
    const auto ctx = Ctx();
    g_Host.Keys[BML_KEY_X].Pressed = 1;

    m_Mod->OnProcess(ctx);
    ASSERT_EQ(g_Host.Timers.size(), 1u);
    (void)FireTimerAt(0);
    ASSERT_EQ(g_Host.Timers.size(), 2u);
    (void)FireTimerAt(1);
    ASSERT_EQ(g_Host.Timers.size(), 3u);
    EXPECT_FLOAT_EQ(DualBallControlTestAccess::SwitchProgress(*m_Mod), 1.0f);

    scene.DynPos->ActivateInput(0, FALSE);
    DualBallControlTestAccess::ClearCamTarget(*m_Mod);
    EXPECT_EQ(FireTimerAt(2), 0u);
    EXPECT_FLOAT_EQ(DualBallControlTestAccess::SwitchProgress(*m_Mod), 0.0f);
    EXPECT_TRUE(scene.DynPos->IsInputActive(0));
}

} // namespace
