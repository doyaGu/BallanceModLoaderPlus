#include "Api/EventApi.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <memory>

#include "Api/ModApi.h"
#include "Config/Config.h"
#include "Console/CommandRecord.h"
#include "Engine/Text.h"
#include "Loader/ModContext.h"
#include "Logging/Logger.h"
#include "StringUtils.h"
#include "UI/ImGuiStateRecovery.h"
#include "UI/Overlay.h"

namespace BML::Api {

namespace {

struct PayloadFrame {
    BML_GameEventPayload Game{};
    BML_CheatEvent Cheat{};
    BML_LoadObjectEvent LoadObject{};
    BML_LoadScriptEvent LoadScript{};
    BML_CommandEvent Command{};
    BML_PhysicalizeEvent Physicalize{};
    BML_ObjectEvent Object{};
    std::array<std::string, 3> Text;
    std::vector<BML_ObjectRef> Objects;
    std::vector<BML_ObjectRef> Convex;
    std::vector<BML_ObjectRef> Concave;
    std::vector<BML_Vec3> Centers;
    std::vector<float> Radii;
    std::vector<std::string> Arguments;
    std::vector<const char *> ArgumentViews;
};

struct PayloadPool {
    std::vector<std::unique_ptr<PayloadFrame>> Frames;
    size_t Depth = 0;

    PayloadFrame &Acquire() {
        if (Depth == Frames.size())
            Frames.push_back(std::make_unique<PayloadFrame>());
        return *Frames[Depth++];
    }

    void Release() noexcept {
        assert(Depth > 0);
        --Depth;
    }
};

thread_local PayloadPool s_PayloadPool;

struct ScopedPayloadFrame {
    PayloadFrame &Frame;
    ScopedPayloadFrame() : Frame(s_PayloadPool.Acquire()) {}
    ~ScopedPayloadFrame() { s_PayloadPool.Release(); }
};

bool IsValidOptionalUtf8(const char *text) noexcept {
    return !text || utils::IsValidUtf8(text);
}

int SubscribeNativeImpl(BML_ModContextHandle contextHandle,
                        EventFamily family,
                        uint32_t filterCode,
                        const char *filterCategory,
                        const char *filterKey,
                        EventRegistry::NativeCallback nativeFn,
                        const void *callbackAddress,
                        void *userData,
                        BML_EventReleaseCallback release,
                        BML_EventHandle *outHandle) noexcept {
    if (outHandle)
        *outHandle = BML_EVENT_INVALID_HANDLE;
    if (!outHandle || !callbackAddress)
        return BML_ERROR_INVALID_PARAMETER;
    if (!IsValidOptionalUtf8(filterCategory) || !IsValidOptionalUtf8(filterKey))
        return BML_ERROR_INVALID_PARAMETER;

    try {
        ModContextLease context;
        if (!context)
            return BML_ERROR_FROZEN;
        if (!context->IsMainThread())
            return BML_ERROR_WRONG_THREAD;

        ModResourceRegistry::OwnerLease lease;
        const int leaseStatus = AcquireModOwnerLease(*context, contextHandle, lease, false, false);
        if (leaseStatus != BML_OK)
            return leaseStatus;

        ModRecord *owner = lease.Mod();
        if (!owner || !AcceptsModWork(*context, *owner))
            return BML_ERROR_FROZEN;

        if (!context->GetModLoader().OwnerOwnsAddress(lease, callbackAddress))
            return BML_ERROR_ACCESS_DENIED;
        if (release &&
            !context->GetModLoader().OwnerOwnsAddress(lease, reinterpret_cast<const void *>(release))) {
            return BML_ERROR_ACCESS_DENIED;
        }

        EventRegistry::RegisterRequest req;
        req.Family = family;
        req.Owner = owner;
        req.OwnerContext = contextHandle;
        req.FilterCode = filterCode;
        if (filterCategory && *filterCategory)
            req.FilterCategory = filterCategory;
        if (filterKey && *filterKey)
            req.FilterKey = filterKey;
        req.IsScript = false;
        req.Native = nativeFn;
        req.UserData = userData;
        req.Release = release;

        BML_EventHandle handle = BML_EVENT_INVALID_HANDLE;
        const int status = context->GetEventApi().Registry().Register(std::move(req), handle);
        if (status != BML_OK)
            return status;
        *outHandle = handle;
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

int BML_CDECL SubscribeGame(BML_ModContextHandle context,
                            const BML_GameEventSubscription *sub,
                            BML_EventHandle *outHandle) {
    if (outHandle)
        *outHandle = BML_EVENT_INVALID_HANDLE;
    if (!sub || !outHandle || sub->StructSize < BML_GAME_EVENT_SUBSCRIPTION_1_0_SIZE ||
        !sub->Callback) {
        return BML_ERROR_INVALID_PARAMETER;
    }
    if (sub->Event != BML_GAME_EVENT_ANY && sub->Event >= BML_GAME_EVENT_COUNT)
        return BML_ERROR_INVALID_PARAMETER;
    EventRegistry::NativeCallback fn{};
    fn.Game = sub->Callback;
    return SubscribeNativeImpl(context, EventFamily::Game, sub->Event, nullptr, nullptr, fn,
                               reinterpret_cast<const void *>(sub->Callback), sub->UserData,
                               sub->Release, outHandle);
}

int BML_CDECL SubscribeCheat(BML_ModContextHandle context,
                             const BML_CheatEventSubscription *sub,
                             BML_EventHandle *outHandle) {
    if (outHandle)
        *outHandle = BML_EVENT_INVALID_HANDLE;
    if (!sub || !outHandle || sub->StructSize < BML_CHEAT_EVENT_SUBSCRIPTION_1_0_SIZE ||
        !sub->Callback) {
        return BML_ERROR_INVALID_PARAMETER;
    }
    EventRegistry::NativeCallback fn{};
    fn.Cheat = sub->Callback;
    return SubscribeNativeImpl(context, EventFamily::Cheat, 0, nullptr, nullptr, fn,
                               reinterpret_cast<const void *>(sub->Callback), sub->UserData,
                               sub->Release, outHandle);
}

int BML_CDECL SubscribeLoadObject(BML_ModContextHandle context,
                                  const BML_LoadObjectEventSubscription *sub,
                                  BML_EventHandle *outHandle) {
    if (outHandle)
        *outHandle = BML_EVENT_INVALID_HANDLE;
    if (!sub || !outHandle || sub->StructSize < BML_LOAD_OBJECT_EVENT_SUBSCRIPTION_1_0_SIZE ||
        !sub->Callback) {
        return BML_ERROR_INVALID_PARAMETER;
    }
    EventRegistry::NativeCallback fn{};
    fn.LoadObject = sub->Callback;
    return SubscribeNativeImpl(context, EventFamily::LoadObject, 0, nullptr, nullptr, fn,
                               reinterpret_cast<const void *>(sub->Callback), sub->UserData,
                               sub->Release, outHandle);
}

int BML_CDECL SubscribeLoadScript(BML_ModContextHandle context,
                                  const BML_LoadScriptEventSubscription *sub,
                                  BML_EventHandle *outHandle) {
    if (outHandle)
        *outHandle = BML_EVENT_INVALID_HANDLE;
    if (!sub || !outHandle || sub->StructSize < BML_LOAD_SCRIPT_EVENT_SUBSCRIPTION_1_0_SIZE ||
        !sub->Callback) {
        return BML_ERROR_INVALID_PARAMETER;
    }
    EventRegistry::NativeCallback fn{};
    fn.LoadScript = sub->Callback;
    return SubscribeNativeImpl(context, EventFamily::LoadScript, 0, nullptr, nullptr, fn,
                               reinterpret_cast<const void *>(sub->Callback), sub->UserData,
                               sub->Release, outHandle);
}

int BML_CDECL SubscribeCommand(BML_ModContextHandle context,
                               const BML_CommandEventSubscription *sub,
                               BML_EventHandle *outHandle) {
    if (outHandle)
        *outHandle = BML_EVENT_INVALID_HANDLE;
    if (!sub || !outHandle || sub->StructSize < BML_COMMAND_EVENT_SUBSCRIPTION_1_0_SIZE ||
        !sub->Callback) {
        return BML_ERROR_INVALID_PARAMETER;
    }
    if (sub->Phase != BML_COMMAND_EVENT_PHASE_ANY && sub->Phase != BML_COMMAND_EVENT_PRE &&
        sub->Phase != BML_COMMAND_EVENT_POST) {
        return BML_ERROR_INVALID_PARAMETER;
    }
    EventRegistry::NativeCallback fn{};
    fn.Command = sub->Callback;
    return SubscribeNativeImpl(context, EventFamily::Command, sub->Phase, nullptr, nullptr, fn,
                               reinterpret_cast<const void *>(sub->Callback), sub->UserData,
                               sub->Release, outHandle);
}

int BML_CDECL SubscribeConfig(BML_ModContextHandle context,
                              const BML_ConfigEventSubscription *sub,
                              BML_EventHandle *outHandle) {
    if (outHandle)
        *outHandle = BML_EVENT_INVALID_HANDLE;
    if (!sub || !outHandle || sub->StructSize < BML_CONFIG_EVENT_SUBSCRIPTION_1_0_SIZE ||
        !sub->Callback) {
        return BML_ERROR_INVALID_PARAMETER;
    }
    EventRegistry::NativeCallback fn{};
    fn.Config = sub->Callback;
    return SubscribeNativeImpl(context, EventFamily::Config, 0, sub->Category, sub->Key, fn,
                               reinterpret_cast<const void *>(sub->Callback), sub->UserData,
                               sub->Release, outHandle);
}

int BML_CDECL SubscribePhysicalize(BML_ModContextHandle context,
                                   const BML_PhysicalizeEventSubscription *sub,
                                   BML_EventHandle *outHandle) {
    if (outHandle)
        *outHandle = BML_EVENT_INVALID_HANDLE;
    if (!sub || !outHandle || sub->StructSize < BML_PHYSICALIZE_EVENT_SUBSCRIPTION_1_0_SIZE ||
        !sub->Callback) {
        return BML_ERROR_INVALID_PARAMETER;
    }
    EventRegistry::NativeCallback fn{};
    fn.Physicalize = sub->Callback;
    return SubscribeNativeImpl(context, EventFamily::Physicalize, 0, nullptr, nullptr, fn,
                               reinterpret_cast<const void *>(sub->Callback), sub->UserData,
                               sub->Release, outHandle);
}

int BML_CDECL SubscribeUnphysicalize(BML_ModContextHandle context,
                                     const BML_ObjectEventSubscription *sub,
                                     BML_EventHandle *outHandle) {
    if (outHandle)
        *outHandle = BML_EVENT_INVALID_HANDLE;
    if (!sub || !outHandle || sub->StructSize < BML_OBJECT_EVENT_SUBSCRIPTION_1_0_SIZE ||
        !sub->Callback) {
        return BML_ERROR_INVALID_PARAMETER;
    }
    EventRegistry::NativeCallback fn{};
    fn.Object = sub->Callback;
    return SubscribeNativeImpl(context, EventFamily::Unphysicalize, 0, nullptr, nullptr, fn,
                               reinterpret_cast<const void *>(sub->Callback), sub->UserData,
                               sub->Release, outHandle);
}

int BML_CDECL SubscribeGUI(BML_ModContextHandle context,
                           const BML_GUIEventSubscription *sub,
                           BML_EventHandle *outHandle) {
    if (outHandle)
        *outHandle = BML_EVENT_INVALID_HANDLE;
    if (!sub || !outHandle || sub->StructSize < BML_GUI_EVENT_SUBSCRIPTION_1_0_SIZE ||
        !sub->Callback) {
        return BML_ERROR_INVALID_PARAMETER;
    }
    EventRegistry::NativeCallback fn{};
    fn.UiDraw = sub->Callback;
    return SubscribeNativeImpl(context, EventFamily::UiDraw, 0, nullptr, nullptr, fn,
                               reinterpret_cast<const void *>(sub->Callback), sub->UserData,
                               sub->Release, outHandle);
}

int BML_CDECL UnsubscribeEvent(BML_ModContextHandle contextHandle, BML_EventHandle handle) {
    try {
        ModContextLease context;
        if (!context)
            return BML_ERROR_FROZEN;
        return context->GetEventApi().Unsubscribe(contextHandle, handle);
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

const BML_EventInterface kEventInterface{
    BML_IFACE_HEADER(BML_EventInterface, BML_EVENT_INTERFACE_ID, BML_EVENT_INTERFACE_MAJOR,
                     BML_EVENT_INTERFACE_MINOR),
    &SubscribeGame,
    &SubscribeCheat,
    &SubscribeLoadObject,
    &SubscribeLoadScript,
    &SubscribeCommand,
    &SubscribeConfig,
    &SubscribePhysicalize,
    &SubscribeUnphysicalize,
    &UnsubscribeEvent,
    &SubscribeGUI,
};

} // namespace

const BML_EventInterface &EventInterface() { return kEventInterface; }

EventApi::EventApi(ModContext &context)
    : m_Context(context), m_Registry(context.GetModLoader().Resources()) {}

int EventApi::SubscribeScript(EventFamily family,
                              ModRecord *owner,
                              BML_ModContextHandle ownerContext,
                              uint32_t filterCode,
                              EventRegistry::ScriptAdapterFn adapter,
                              void *userData,
                              BML_EventReleaseCallback release,
                              BML_EventHandle &outHandle) noexcept {
    outHandle = BML_EVENT_INVALID_HANDLE;
    if (!owner || ownerContext == 0 || !adapter)
        return BML_ERROR_INVALID_PARAMETER;
    if (!m_Context.IsMainThread())
        return BML_ERROR_WRONG_THREAD;

    ModResourceRegistry::OwnerLease lease;
    const int leaseStatus = AcquireModOwnerLease(m_Context, ownerContext, lease, false, false);
    if (leaseStatus != BML_OK)
        return leaseStatus;
    if (lease.Mod() != owner || lease.Kind() != OwnerKind::Script)
        return BML_ERROR_ACCESS_DENIED;
    if (!AcceptsModWork(m_Context, *owner))
        return BML_ERROR_FROZEN;

    EventRegistry::RegisterRequest req;
    req.Family = family;
    req.Owner = owner;
    req.OwnerContext = ownerContext;
    req.FilterCode = filterCode;
    req.IsScript = true;
    req.Script = adapter;
    req.UserData = userData;
    req.Release = release;
    return m_Registry.Register(std::move(req), outHandle);
}

int EventApi::Unsubscribe(BML_ModContextHandle ownerContext, BML_EventHandle handle) noexcept {
    if (ownerContext == 0 || handle == BML_EVENT_INVALID_HANDLE)
        return BML_ERROR_INVALID_HANDLE;
    ModResourceRegistry::OwnerLease lease;
    const int leaseStatus = AcquireModOwnerLease(m_Context, ownerContext, lease, true, false);
    if (leaseStatus != BML_OK)
        return leaseStatus;
    const int status = m_Registry.Unsubscribe(ownerContext, handle);
    lease.Release();
    if (status == BML_OK && m_Context.IsMainThread())
        (void)m_Context.GetModLoader().Resources().PumpFinalReleases();
    return status;
}

bool EventApi::CleanupOwner(const std::string &ownerId) noexcept {
    if (ownerId.empty())
        return true;
    return CleanupOwner(m_Context.GetModLoader().FindMod(ownerId.c_str()));
}

bool EventApi::CleanupOwner(ModRecord *owner) noexcept {
    if (!owner)
        return true;
    m_Registry.CancelOwner(owner);
    if (m_Context.IsMainThread())
        (void)m_Context.GetModLoader().Resources().PumpFinalReleases();
    return !m_Registry.HasLiveEntries(owner);
}

bool EventApi::CleanupContext(BML_ModContextHandle ownerContext) noexcept {
    if (ownerContext == 0)
        return true;
    m_Registry.CancelContext(ownerContext);
    if (m_Context.IsMainThread())
        (void)m_Context.GetModLoader().Resources().PumpFinalReleases();
    return !m_Registry.HasLiveEntriesForContext(ownerContext);
}

void EventApi::DispatchToOwners(EventFamily family,
                                const std::vector<ModRecord *> &owners,
                                const void *payload) {
    if (owners.empty() || !payload)
        return;

    // Ordinary event callbacks never inherit an enclosing UI draw capability.
    Overlay::ScopedSuspendUiDraw suspendUiDraw;

    auto &loader = m_Context.GetModLoader();
    auto &resources = loader.Resources();
    const char *familyName = EventFamilyName(family);

    std::vector<std::shared_ptr<EventRegistry::Entry>> candidates;
    for (ModRecord *owner : owners) {
        if (!owner || !loader.CanDispatchOwner(owner))
            continue;

        m_Registry.SnapshotOwnerCandidates(family, owner, candidates);
        if (candidates.empty())
            continue;

        const Overlay::ImGuiStateSnapshot imguiState = Overlay::CaptureImGuiState();
        try {
            loader.InvokeAs(owner, [&] {
                for (const auto &entry : candidates) {
                    if (!loader.CanDispatchOwner(owner))
                        break;
                    if (!EventRegistry::MatchesFilter(*entry, payload))
                        continue;

                    ModResourceRegistry::DispatchLease lease;
                    if (!resources.TryEnterDispatch(entry->Token, lease))
                        continue;

                    int code = BML_OK;
                    try {
                        code = EventRegistry::InvokeEntry(*entry, payload);
                    } catch (const std::exception &e) {
                        code = BML_ERROR_FAIL;
                        if (m_Context.GetLogger()) {
                            m_Context.GetLogger()->Error("Exception in mod %s %s callback: %s",
                                                         owner->GetID(), familyName, e.what());
                        }
                    } catch (...) {
                        code = BML_ERROR_FAIL;
                        if (m_Context.GetLogger()) {
                            m_Context.GetLogger()->Error(
                                "Unknown exception in mod %s %s callback", owner->GetID(),
                                familyName);
                        }
                    }
                    lease.Release();

                    if (code != BML_OK) {
                        if (!entry->IsScript) {
                            loader.FailOwner(owner, code, familyName);
                            if (const auto *native = loader.FindNativeMod(owner)) {
                                if (m_Context.GetLogger()) {
                                    m_Context.GetLogger()->Error("Mod %s failed in %s: %s",
                                                                 owner->GetID(), familyName,
                                                                 native->Diagnostic().c_str());
                                }
                            }
                        }
                        break;
                    }
                }
            });
        } catch (const std::exception &e) {
            if (m_Context.GetLogger()) {
                m_Context.GetLogger()->Error("Exception dispatching %s to mod %s: %s", familyName,
                                             owner->GetID(), e.what());
            }
        } catch (...) {
            if (m_Context.GetLogger()) {
                m_Context.GetLogger()->Error("Unknown exception dispatching %s to mod %s",
                                             familyName, owner->GetID());
            }
        }

        if (Overlay::RecoverImGuiState(imguiState) && m_Context.GetLogger()) {
            m_Context.GetLogger()->Warn(
                "Recovered unbalanced ImGui state after mod %s %s callback", owner->GetID(),
                familyName);
        }
    }

    if (m_Context.IsMainThread())
        (void)resources.PumpFinalReleases();
}

void EventApi::DispatchBroadcast(EventFamily family, const void *payload) {
    if (!m_Registry.HasActive(family))
        return;

    auto &loader = m_Context.GetModLoader();
    auto callScope = loader.EnterModCall();
    const auto owners = loader.SnapshotDispatchableOwners();
    if (!owners || owners->empty())
        return;
    DispatchToOwners(family, *owners, payload);
}

void EventApi::DispatchGame(BML_GameEvent event, const char *logMessage) {
    if (logMessage && m_Context.GetLogger())
        m_Context.GetLogger()->Info("On Message %s", logMessage);
    if (!m_Registry.HasActive(EventFamily::Game))
        return;
    ScopedPayloadFrame scoped;
    scoped.Frame.Game = {sizeof(BML_GameEventPayload), event};
    DispatchBroadcast(EventFamily::Game, &scoped.Frame.Game);
}

void EventApi::DispatchCheat(bool enabled) {
    if (!m_Registry.HasActive(EventFamily::Cheat))
        return;
    ScopedPayloadFrame scoped;
    scoped.Frame.Cheat = {sizeof(BML_CheatEvent), enabled ? 1u : 0u};
    DispatchBroadcast(EventFamily::Cheat, &scoped.Frame.Cheat);
}

void EventApi::DispatchLoadObject(const char *filename, CKBOOL isMap, const char *masterName,
                                  CK_CLASSID filterClass, CKBOOL addToScene, CKBOOL reuseMeshes,
                                  CKBOOL reuseMaterials, CKBOOL dynamic, XObjectArray *objects,
                                  CKObject *master) {
    if (!m_Registry.HasActive(EventFamily::LoadObject))
        return;
    ScopedPayloadFrame scoped;
    auto &f = scoped.Frame;
    f.Text[0] = filename ? filename : "";
    f.Text[1] = masterName ? masterName : "";
    f.Objects.clear();
    if (objects) {
        for (int i = 0; i < objects->Size(); ++i) {
            f.Objects.push_back(
                m_Context.ObjectRefs().Issue(objects->GetObject(m_Context.GetCKContext(), i)));
        }
    }
    f.LoadObject = {sizeof(BML_LoadObjectEvent),
                    f.Text[0].c_str(),
                    isMap ? 1u : 0u,
                    f.Text[1].c_str(),
                    static_cast<uint32_t>(filterClass),
                    addToScene ? 1u : 0u,
                    reuseMeshes ? 1u : 0u,
                    reuseMaterials ? 1u : 0u,
                    dynamic ? 1u : 0u,
                    f.Objects.data(),
                    f.Objects.size(),
                    m_Context.ObjectRefs().Issue(master)};
    DispatchBroadcast(EventFamily::LoadObject, &f.LoadObject);
}

void EventApi::DispatchLoadScript(const char *filename, CKBehavior *script) {
    if (!m_Registry.HasActive(EventFamily::LoadScript))
        return;
    ScopedPayloadFrame scoped;
    auto &f = scoped.Frame;
    f.Text[0] = filename ? filename : "";
    f.LoadScript = {sizeof(BML_LoadScriptEvent), f.Text[0].c_str(),
                    m_Context.ObjectRefs().Issue(script)};
    DispatchBroadcast(EventFamily::LoadScript, &f.LoadScript);
}

void EventApi::DispatchCommand(BML_CommandEventPhase phase, BML::CommandRecord *command,
                               const std::vector<std::string> &args) {
    if (!m_Registry.HasActive(EventFamily::Command))
        return;
    ScopedPayloadFrame scoped;
    auto &f = scoped.Frame;
    f.Text[0] = command ? command->Info.Name : "";
    f.Arguments = args;
    f.ArgumentViews.clear();
    for (size_t i = 1; i < f.Arguments.size(); ++i)
        f.ArgumentViews.push_back(f.Arguments[i].c_str());
    f.Command = {sizeof(BML_CommandEvent),
                 phase,
                 f.Text[0].c_str(),
                 f.Arguments.empty() ? "" : f.Arguments[0].c_str(),
                 f.ArgumentViews.data(),
                 f.ArgumentViews.size(),
                 command && command->Info.Cheat ? 1u : 0u};
    DispatchBroadcast(EventFamily::Command, &f.Command);
}

void EventApi::DispatchConfig(ModRecord *owner, const char *category, const char *key,
                              Property *property) {
    if (!owner || !m_Registry.HasActive(EventFamily::Config))
        return;

    const std::string catStr = category ? category : "";
    const std::string keyStr = key ? key : "";
    const auto activeKey = std::make_pair(owner, std::make_pair(catStr, keyStr));
    if (std::find(m_ActiveConfigEvents.begin(), m_ActiveConfigEvents.end(), activeKey) !=
        m_ActiveConfigEvents.end()) {
        return;
    }

    struct ConfigReentrancyGuard {
        std::vector<std::pair<ModRecord *, std::pair<std::string, std::string>>> &Active;
        std::pair<ModRecord *, std::pair<std::string, std::string>> Key;
        ~ConfigReentrancyGuard() {
            const auto it = std::find(Active.begin(), Active.end(), Key);
            if (it != Active.end())
                Active.erase(it);
        }
    } guard{m_ActiveConfigEvents, activeKey};
    m_ActiveConfigEvents.push_back(activeKey);

    auto &loader = m_Context.GetModLoader();
    auto callScope = loader.EnterModCall();
    const BML_ConfigEvent event{sizeof(BML_ConfigEvent),
                                loader.GetModGeneration(owner),
                                owner->GetID(),
                                catStr.c_str(),
                                keyStr.c_str(),
                                property ? static_cast<uint32_t>(property->GetType())
                                         : BML_CONFIG_TYPE_NONE,
                                m_Context.GetConfigApi().HandleFor(*owner, property)};
    const std::vector<ModRecord *> targets{owner};
    DispatchToOwners(EventFamily::Config, targets, &event);
}

void EventApi::DispatchPhysicalize(CK3dEntity *target, CKBOOL fixed, float friction,
                                   float elasticity, float mass, const char *group, CKBOOL frozen,
                                   CKBOOL collision, CKBOOL center, float linear, float rot,
                                   const char *surface, VxVector massCenter, int convexCount,
                                   CKMesh **convex, int sphereCount, VxVector *centers,
                                   float *radii, int concaveCount, CKMesh **concave) {
    if (!m_Registry.HasActive(EventFamily::Physicalize))
        return;
    ScopedPayloadFrame scoped;
    auto &f = scoped.Frame;
    const bool hasGroup = group && CKText::TryUtf8Text(group, f.Text[0]);
    const bool hasSurface = surface && CKText::TryUtf8Text(surface, f.Text[1]);
    f.Convex.clear();
    f.Concave.clear();
    f.Centers.clear();
    f.Radii.clear();
    for (int i = 0; i < convexCount; ++i)
        f.Convex.push_back(m_Context.ObjectRefs().Issue(convex[i]));
    for (int i = 0; i < concaveCount; ++i)
        f.Concave.push_back(m_Context.ObjectRefs().Issue(concave[i]));
    for (int i = 0; i < sphereCount; ++i) {
        f.Centers.push_back({centers[i].x, centers[i].y, centers[i].z});
        f.Radii.push_back(radii[i]);
    }
    f.Physicalize = {sizeof(BML_PhysicalizeEvent),
                     m_Context.ObjectRefs().Issue(target),
                     fixed ? 1u : 0u,
                     friction,
                     elasticity,
                     mass,
                     hasGroup ? f.Text[0].c_str() : nullptr,
                     frozen ? 1u : 0u,
                     collision ? 1u : 0u,
                     center ? 1u : 0u,
                     linear,
                     rot,
                     hasSurface ? f.Text[1].c_str() : nullptr,
                     {massCenter.x, massCenter.y, massCenter.z},
                     f.Convex.data(),
                     f.Convex.size(),
                     f.Centers.data(),
                     f.Radii.data(),
                     f.Centers.size(),
                     f.Concave.data(),
                     f.Concave.size()};
    DispatchBroadcast(EventFamily::Physicalize, &f.Physicalize);
}

void EventApi::DispatchUnphysicalize(CK3dEntity *object) {
    if (!m_Registry.HasActive(EventFamily::Unphysicalize))
        return;
    ScopedPayloadFrame scoped;
    scoped.Frame.Object = {sizeof(BML_ObjectEvent), m_Context.ObjectRefs().Issue(object)};
    DispatchBroadcast(EventFamily::Unphysicalize, &scoped.Frame.Object);
}

void EventApi::DispatchUiDraw(BML_Vec2 viewportPos, BML_Vec2 viewportSize,
                              bool wantCaptureMouse, bool wantCaptureKeyboard) {
    if (!m_Registry.HasActive(EventFamily::UiDraw) || !Overlay::IsImGuiFrameActive() ||
        Overlay::IsCurrentFrameCorrupted()) {
        return;
    }

    auto &loader = m_Context.GetModLoader();
    auto &resources = loader.Resources();
    auto callScope = loader.EnterModCall();
    const auto owners = loader.SnapshotDispatchableOwners();
    if (!owners || owners->empty())
        return;

    std::vector<std::shared_ptr<EventRegistry::Entry>> candidates;
    for (ModRecord *owner : *owners) {
        if (Overlay::IsCurrentFrameCorrupted())
            break;
        if (!owner || !loader.CanDispatchOwner(owner))
            continue;

        m_Registry.SnapshotOwnerCandidates(EventFamily::UiDraw, owner, candidates);
        if (candidates.empty())
            continue;

        const uint64_t ownerGeneration = loader.GetModGeneration(owner);
        try {
            loader.InvokeAs(owner, [&] {
                for (const auto &entry : candidates) {
                    if (Overlay::IsCurrentFrameCorrupted() || !loader.CanDispatchOwner(owner))
                        break;

                    ModResourceRegistry::DispatchLease lease;
                    if (!resources.TryEnterDispatch(entry->Token, lease))
                        continue;

                    Overlay::ImGuiContextScope imguiScope;
                    const Overlay::ImGuiStateSnapshot imguiState = Overlay::CaptureImGuiState();
                    int code = BML_OK;
                    {
                        Overlay::UiDrawCapabilityDesc capDesc;
                        capDesc.Owner = owner;
                        capDesc.OwnerContext = entry->OwnerContext;
                        capDesc.OwnerGeneration = ownerGeneration;
                        capDesc.ListenerId = entry->Handle;
                        capDesc.CanNavigatePage = false;

                        Overlay::UiDrawCapabilityScope capScope(capDesc);
                        if (!capScope.IsActive()) {
                            lease.Release();
                            break;
                        }

                        const BML_GUIEvent event{
                            sizeof(BML_GUIEvent),
                            capScope.Token(),
                            capScope.FrameSequence(),
                            viewportPos,
                            viewportSize,
                            wantCaptureMouse ? 1u : 0u,
                            wantCaptureKeyboard ? 1u : 0u,
                        };

                        try {
                            code = EventRegistry::InvokeEntry(*entry, &event);
                        } catch (const std::exception &e) {
                            code = BML_ERROR_FAIL;
                            if (m_Context.GetLogger()) {
                                m_Context.GetLogger()->Error(
                                    "Exception in mod %s OnGUI callback: %s", owner->GetID(),
                                    e.what());
                            }
                        } catch (...) {
                            code = BML_ERROR_FAIL;
                            if (m_Context.GetLogger()) {
                                m_Context.GetLogger()->Error(
                                    "Unknown exception in mod %s OnGUI callback",
                                    owner->GetID());
                            }
                        }
                    }
                    lease.Release();

                    const Overlay::ImGuiRecoveryStatus recovery =
                        Overlay::RecoverAndVerifyImGuiState(imguiState);
                    if (recovery == Overlay::ImGuiRecoveryStatus::Recovered) {
                        if (m_Context.GetLogger()) {
                            m_Context.GetLogger()->Warn(
                                "Recovered unbalanced ImGui state after mod %s OnGUI callback",
                                owner->GetID());
                        }
                    } else if (recovery == Overlay::ImGuiRecoveryStatus::Corrupted) {
                        Overlay::MarkCurrentFrameCorrupted(
                            owner->GetID(), "unrecoverable ImGui state corruption in OnGUI");
                        if (m_Context.GetLogger()) {
                            m_Context.GetLogger()->Error(
                                "Unrecoverable ImGui frame corruption after mod %s OnGUI "
                                "callback; discarding frame",
                                owner->GetID());
                        }
                        if (!entry->IsScript)
                            loader.FailOwner(owner, BML_ERROR_FAIL, "OnGUI");
                        break;
                    }

                    if (code != BML_OK) {
                        if (!entry->IsScript) {
                            loader.FailOwner(owner, code, "OnGUI");
                            if (const auto *native = loader.FindNativeMod(owner)) {
                                if (m_Context.GetLogger()) {
                                    m_Context.GetLogger()->Error("Mod %s failed in OnGUI: %s",
                                                                 owner->GetID(),
                                                                 native->Diagnostic().c_str());
                                }
                            }
                        }
                        break;
                    }
                }
            });
        } catch (const std::exception &e) {
            if (m_Context.GetLogger()) {
                m_Context.GetLogger()->Error("Exception dispatching OnGUI to mod %s: %s",
                                             owner->GetID(), e.what());
            }
        } catch (...) {
            if (m_Context.GetLogger()) {
                m_Context.GetLogger()->Error("Unknown exception dispatching OnGUI to mod %s",
                                             owner->GetID());
            }
        }
    }

    if (m_Context.IsMainThread())
        (void)resources.PumpFinalReleases();
}

} // namespace BML::Api
