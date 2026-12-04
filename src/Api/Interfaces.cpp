// The loader's side of Interface.h: the thunks the interface structs point at,
// the structs themselves, and the table BML_GetInterface looks in.
//
// Each built-in struct is one static const instance shared by every Mod. Native
// base Mods may add provider-owned instances to the registry below. The rules
// for changing either kind after it ships are in Interface.h.
#include "BML/Gameplay.h"
#include "BML/Behavior.h"
#include "BML/Interface.h"
#include "BML/ModMenu.h"
#include "BML/Time.h"
#include "BML/Scene.h"
#include "BML/Speedrun.h"
#include "BML/UI.h"

#include <cstdint>
#include <cstring>
#include <iterator>

#include "Api/BuiltinCapabilities.h"
#include "Api/BehaviorApi.h"
#include "Api/CommandApi.h"
#include "Api/EventApi.h"
#include "Api/ModApi.h"
#include "Api/BuiApi.h"
#include "Api/InteropApi.h"
#include "Api/GameplayRegistrationApi.h"
#include "Api/InterfaceRegistry.h"
#if BML_ENABLE_BEHAVIOR_TEST_INTERFACE
#include "Api/BehaviorTestApi.h"
#endif
#include "Loader/ModContext.h"
#include "UI/Overlay.h"

#include "Platform/Module.h"
#include <new>
#include <string>

namespace {

// No thunk may unwind into a Mod's own C++ runtime, and none may touch loader
// state before runtime Mod loading completes, so both checks live here instead of
// being repeated in every thunk. Before that point the interface is still handed
// out, because the table is static, and answers BML_ERROR_FAIL.
template <typename Body>
int Serve(Body &&body) noexcept {
    try {
        ModContextLease context;
        if (!context || !context->AreModsLoaded())
            return BML_ERROR_FAIL;
        return body(*context);
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

// Time, speedrun, gameplay, scene, and UI all read or mutate state owned by
// the game thread, so they refuse calls from anywhere else rather than racing a
// frame. Keeping one rule per interface also makes reads and writes predictable.
template <typename Body>
int ServeOnMainThread(Body &&body) noexcept {
    return Serve([&body](ModContext &context) {
        if (!context.IsMainThread())
            return BML_ERROR_WRONG_THREAD;
        return body(context);
    });
}

int BML_CDECL TimeReadClock(BML_TimeClock *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    return ServeOnMainThread([out](ModContext &context) {
        CKTimeManager *time = context.GetTimeManager();
        if (!time)
            return BML_ERROR_UNAVAILABLE;
        BML_TimeClock value{};
        value.TimeMs = time->GetTime();
        value.AbsoluteMs = time->GetAbsoluteTime();
        value.DeltaMs = time->GetLastDeltaTime();
        value.MainTickCount = static_cast<std::uint32_t>(time->GetMainTickCount());
        *out = value;
        return BML_OK;
    });
}

int BML_CDECL GameplayReadHighScore(int *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    return ServeOnMainThread([out](ModContext &context) {
        int value = 0;
        const int status = ReadBuiltinGameplayHighScore(context, value);
        if (status != BML_OK)
            return status;
        *out = value;
        return BML_OK;
    });
}

int BML_CDECL GameplayReadCheatEnabled(int *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    return ServeOnMainThread([out](ModContext &context) {
        *out = context.IsCheatEnabled() ? 1 : 0;
        return BML_OK;
    });
}

int BML_CDECL SpeedrunReadTimerState(BML_SpeedrunTimerState *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    return ServeOnMainThread([out](ModContext &context) {
        out->ElapsedTime = context.GetSRTime();
        return BML_OK;
    });
}

int BML_CDECL SpeedrunSetTimerVisible(BML_ModContextHandle ctx, uint32_t visible) {
    if (visible > 1)
        return BML_ERROR_INVALID_PARAMETER;
    return BML::Api::WithModContext(ctx, [visible](ModContext &context, ModRecord &owner) {
        if (!context.GetLoaderServices())
            return BML_ERROR_UNAVAILABLE;
        const std::string_view ownerId = owner.GetID() ? owner.GetID() : "";
        return context.SetHUDElementOverride(ownerId, BML_UI_HUD_SR, visible != 0)
                   ? BML_OK
                   : BML_ERROR_UNAVAILABLE;
    });
}

int BML_CDECL SpeedrunClearTimerVisibleOverride(BML_ModContextHandle ctx) {
    return BML::Api::WithModContext(
        ctx,
        [](ModContext &context, ModRecord &owner) {
            if (!context.GetLoaderServices())
                return BML_ERROR_UNAVAILABLE;
            const std::string_view ownerId = owner.GetID() ? owner.GetID() : "";
            return context.ClearHUDElementOverride(ownerId, BML_UI_HUD_SR)
                       ? BML_OK
                       : BML_ERROR_UNAVAILABLE;
        },
        true);
}

int BML_CDECL SpeedrunStartTimer() {
    return ServeOnMainThread([](ModContext &context) {
        context.StartSRTimer();
        return BML_OK;
    });
}

int BML_CDECL SpeedrunPauseTimer() {
    return ServeOnMainThread([](ModContext &context) {
        context.PauseSRTimer();
        return BML_OK;
    });
}

int BML_CDECL SpeedrunResetTimer() {
    return ServeOnMainThread([](ModContext &context) {
        context.ResetSRTimer();
        return BML_OK;
    });
}

int BML_CDECL GameplayReadLevel(BML_GameplayLevelState *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    return ServeOnMainThread([out](ModContext &context) {
        return ReadBuiltinGameplayLevel(context, *out);
    });
}

int BML_CDECL GameplayReadEnergy(BML_GameplayEnergyState *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    return ServeOnMainThread([out](ModContext &context) {
        return ReadBuiltinGameplayEnergy(context, *out);
    });
}

int BML_CDECL GameplayReadCatalogCount(size_t *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    return ServeOnMainThread([out](ModContext &context) {
        return ReadBuiltinGameplayCatalogCount(context, *out);
    });
}

int BML_CDECL GameplayReadCatalogEntry(size_t index, BML_GameplayCatalogEntry *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    return ServeOnMainThread([index, out](ModContext &context) {
        return ReadBuiltinGameplayCatalogEntry(context, index, *out);
    });
}

int BML_CDECL GameplayReadCheckpointCount(size_t *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    return ServeOnMainThread([out](ModContext &context) {
        return ReadBuiltinGameplayCheckpointCount(context, *out);
    });
}

int BML_CDECL GameplayReadCheckpoint(size_t index, BML_GameplayCheckpoint *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    return ServeOnMainThread([index, out](ModContext &context) {
        return ReadBuiltinGameplayCheckpoint(context, index, *out);
    });
}

int BML_CDECL GameplayReadResetpointCount(size_t *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    return ServeOnMainThread([out](ModContext &context) {
        return ReadBuiltinGameplayResetpointCount(context, *out);
    });
}

int BML_CDECL GameplayReadResetpoint(size_t index, BML_GameplayResetpoint *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    return ServeOnMainThread([index, out](ModContext &context) {
        return ReadBuiltinGameplayResetpoint(context, index, *out);
    });
}

int BML_CDECL SceneReadObject(BML_ObjectRef object, BML_SceneObjectInfo *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    return ServeOnMainThread([object, out](ModContext &context) {
        return ReadBuiltinSceneObject(context, object, *out);
    });
}

int BML_CDECL SceneReadEntityTransform(BML_ObjectRef object, BML_SceneEntityTransform *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    return ServeOnMainThread([object, out](ModContext &context) {
        return ReadBuiltinSceneEntityTransform(context, object, *out);
    });
}

int BML_CDECL SceneFindObject(const char *name, BML_ObjectRef *out) {
    if (!name || !out)
        return BML_ERROR_INVALID_PARAMETER;
    return ServeOnMainThread([name, out](ModContext &context) {
        return FindBuiltinSceneObject(context, name, *out);
    });
}

int BML_CDECL SceneFindObjectOfClass(const char *name, int classId, BML_ObjectRef *out) {
    if (!name || !out)
        return BML_ERROR_INVALID_PARAMETER;
    return ServeOnMainThread([name, classId, out](ModContext &context) {
        return FindBuiltinSceneObjectOfClass(context, name, classId, *out);
    });
}

bool IsSingleHUDElementBit(uint32_t element) noexcept {
    return element == BML_UI_HUD_TITLE || element == BML_UI_HUD_FPS || element == BML_UI_HUD_SR;
}

int BML_CDECL UIReadHUDState(BML_UIHUDState *out) {
    if (!out || out->StructSize < BML_UI_HUD_STATE_2_0_SIZE)
        return BML_ERROR_INVALID_PARAMETER;
    ModContextLease context;
    if (!context)
        return BML_ERROR_FROZEN;
    if (!context->IsMainThread())
        return BML_ERROR_WRONG_THREAD;
    const BML_UIHUDState value{sizeof(*out), context->GetConfiguredHUD(),
                               context->GetEffectiveHUD()};
    BML::Api::WriteOutput(out, value, BML_UI_HUD_STATE_2_0_SIZE);
    return BML_OK;
}

int BML_CDECL UIAddMessage(const char *message) {
    if (!message)
        return BML_ERROR_INVALID_PARAMETER;
    return ServeOnMainThread([message](ModContext &context) {
        context.SendIngameMessage(message);
        return BML_OK;
    });
}

int BML_CDECL UIClearMessages() {
    return ServeOnMainThread([](ModContext &context) {
        context.ClearIngameMessages();
        return BML_OK;
    });
}

int BML_CDECL UISetHUDMode(BML_ModContextHandle ctx, int mode) {
    const int validMask = BML_UI_HUD_TITLE | BML_UI_HUD_FPS | BML_UI_HUD_SR;
    if ((mode & ~validMask) != 0)
        return BML_ERROR_INVALID_PARAMETER;
    return BML::Api::WithModContext(ctx, [mode](ModContext &context, ModRecord &) {
        if (!context.GetLoaderServices())
            return BML_ERROR_UNAVAILABLE;
        context.SetHUD(mode);
        return BML_OK;
    });
}

int BML_CDECL UISetHUDElementOverride(BML_ModContextHandle ctx, uint32_t element,
                                      uint32_t visible) {
    if (!IsSingleHUDElementBit(element) || visible > 1)
        return BML_ERROR_INVALID_PARAMETER;
    return BML::Api::WithModContext(
        ctx, [element, visible](ModContext &context, ModRecord &owner) {
            if (!context.GetLoaderServices())
                return BML_ERROR_UNAVAILABLE;
            const std::string_view ownerId = owner.GetID() ? owner.GetID() : "";
            return context.SetHUDElementOverride(ownerId, static_cast<int>(element), visible != 0)
                       ? BML_OK
                       : BML_ERROR_UNAVAILABLE;
        });
}

int BML_CDECL UIClearHUDElementOverride(BML_ModContextHandle ctx, uint32_t element) {
    if (!IsSingleHUDElementBit(element))
        return BML_ERROR_INVALID_PARAMETER;
    return BML::Api::WithModContext(
        ctx,
        [element](ModContext &context, ModRecord &owner) {
            if (!context.GetLoaderServices())
                return BML_ERROR_UNAVAILABLE;
            const std::string_view ownerId = owner.GetID() ? owner.GetID() : "";
            return context.ClearHUDElementOverride(ownerId, static_cast<int>(element))
                       ? BML_OK
                       : BML_ERROR_UNAVAILABLE;
        },
        true);
}

int BML_CDECL UIClearAllHUDOverrides(BML_ModContextHandle ctx) {
    return BML::Api::WithModContext(
        ctx,
        [](ModContext &context, ModRecord &owner) {
            if (!context.GetLoaderServices())
                return BML_ERROR_UNAVAILABLE;
            const std::string_view ownerId = owner.GetID() ? owner.GetID() : "";
            context.ClearOwnerHUDOverrides(ownerId);
            return BML_OK;
        },
        true);
}

int BML_CDECL UIReadInputCapture(BML_UIInputCapture *out) {
    if (!out || out->StructSize < BML_UI_INPUT_CAPTURE_2_0_SIZE)
        return BML_ERROR_INVALID_PARAMETER;
    ModContextLease context;
    if (!context)
        return BML_ERROR_FROZEN;
    if (!context->IsMainThread())
        return BML_ERROR_WRONG_THREAD;
    const Overlay::InputCaptureSnapshot snapshot = Overlay::GetPublishedCaptureSnapshot();
    const BML_UIInputCapture value{sizeof(*out), snapshot.WantCaptureMouse ? 1u : 0u,
                                   snapshot.WantCaptureKeyboard ? 1u : 0u};
    BML::Api::WriteOutput(out, value, BML_UI_INPUT_CAPTURE_2_0_SIZE);
    return BML_OK;
}

int BML_CDECL ModMenuRegisterPage(
    BML_ModContextHandle ctx, const BML_ModMenuPage *page) {
    try {
        if (!page)
            return BML_ERROR_INVALID_PARAMETER;
        if (page->StructSize < BML_MOD_MENU_PAGE_1_0_SIZE)
            return BML_ERROR_VERSION_MISMATCH;
        if (!page->Draw)
            return BML_ERROR_INVALID_PARAMETER;

        ModContextLease context;
        if (!context || !context->AreModsLoaded())
            return BML_ERROR_FAIL;
        if (!context->IsMainThread())
            return BML_ERROR_WRONG_THREAD;

        auto &loader = context->GetModLoader();
        BML::ModResourceRegistry::OwnerLease lease;
        const int leaseStatus =
            BML::Api::AcquireModOwnerLease(*context, ctx, lease, false, false);
        if (leaseStatus != BML_OK)
            return leaseStatus;

        if (!loader.OwnerOwnsAddress(lease, reinterpret_cast<const void *>(page->Draw)))
            return BML_ERROR_ACCESS_DENIED;
        if (page->Enter && !loader.OwnerOwnsAddress(lease, reinterpret_cast<const void *>(page->Enter)))
            return BML_ERROR_ACCESS_DENIED;
        if (page->Leave && !loader.OwnerOwnsAddress(lease, reinterpret_cast<const void *>(page->Leave)))
            return BML_ERROR_ACCESS_DENIED;
        if (page->Release &&
            !loader.OwnerOwnsAddress(lease, reinterpret_cast<const void *>(page->Release))) {
            return BML_ERROR_ACCESS_DENIED;
        }
        return context->GetModMenuPages().Register(lease.OwnerId(), *page, ctx);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

int BML_CDECL ModMenuUnregisterPage(BML_ModContextHandle ctx, const char *pageId) {
    try {
        if (!pageId || pageId[0] == '\0')
            return BML_ERROR_INVALID_PARAMETER;

        ModContextLease context;
        if (!context || !context->AreModsLoaded())
            return BML_ERROR_FAIL;
        if (!context->IsMainThread())
            return BML_ERROR_WRONG_THREAD;

        BML::ModResourceRegistry::OwnerLease lease;
        const int leaseStatus =
            BML::Api::AcquireModOwnerLease(*context, ctx, lease, true, false);
        if (leaseStatus != BML_OK)
            return leaseStatus;
        return context->GetModMenuPages().Unregister(lease.OwnerId(), pageId);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

int BML_CDECL ModMenuOpenModsMenu(BML_ModContextHandle ctx) {
    return BML::Api::WithModContext(ctx, [](ModContext &context, ModRecord &) {
        if (!context.GetLoaderServices())
            return BML_ERROR_UNAVAILABLE;
        context.OpenModsMenu();
        return BML_OK;
    });
}

int BML_CDECL ModMenuCloseModsMenu(BML_ModContextHandle ctx) {
    return BML::Api::WithModContext(ctx, [](ModContext &context, ModRecord &) {
        if (!context.GetLoaderServices())
            return BML_ERROR_UNAVAILABLE;
        context.CloseModsMenu();
        return BML_OK;
    });
}

int BML_CDECL ModMenuOpenMapMenu(BML_ModContextHandle ctx) {
    return BML::Api::WithModContext(ctx, [](ModContext &context, ModRecord &) {
        if (!context.GetLoaderServices())
            return BML_ERROR_UNAVAILABLE;
        context.OpenMapMenu();
        return BML_OK;
    });
}

int BML_CDECL ModMenuCloseMapMenu(BML_ModContextHandle ctx) {
    return BML::Api::WithModContext(ctx, [](ModContext &context, ModRecord &) {
        if (!context.GetLoaderServices())
            return BML_ERROR_UNAVAILABLE;
        context.CloseMapMenu();
        return BML_OK;
    });
}

const BML_TimeInterface kTimeInterface = {
    BML_IFACE_HEADER(BML_TimeInterface, BML_TIME_INTERFACE_ID, BML_TIME_INTERFACE_MAJOR,
                     BML_TIME_INTERFACE_MINOR),
    &TimeReadClock,
};

const BML_SpeedrunInterfaceV2 kSpeedrunInterface = {
    BML_IFACE_HEADER(BML_SpeedrunInterfaceV2, BML_SPEEDRUN_INTERFACE_ID, BML_SPEEDRUN_INTERFACE_MAJOR,
                     BML_SPEEDRUN_INTERFACE_MINOR),
    &SpeedrunReadTimerState,
    &SpeedrunSetTimerVisible,
    &SpeedrunClearTimerVisibleOverride,
    &SpeedrunStartTimer,
    &SpeedrunPauseTimer,
    &SpeedrunResetTimer,
};

const BML_GameplayInterface kGameplayInterface = {
    BML_IFACE_HEADER(BML_GameplayInterface, BML_GAMEPLAY_INTERFACE_ID, BML_GAMEPLAY_INTERFACE_MAJOR,
                     BML_GAMEPLAY_INTERFACE_MINOR),
    &GameplayReadLevel,
    &GameplayReadEnergy,
    &GameplayReadCatalogCount,
    &GameplayReadCatalogEntry,
    &GameplayReadCheckpointCount,
    &GameplayReadCheckpoint,
    &GameplayReadResetpointCount,
    &GameplayReadResetpoint,
    &GameplayReadHighScore,
    &GameplayReadCheatEnabled,
    &BML::Api::RegisterBallType,
    &BML::Api::RegisterFloorType,
    &BML::Api::RegisterModulBall,
    &BML::Api::RegisterModulConvex,
    &BML::Api::RegisterTrafo,
    &BML::Api::RegisterModul,
    &BML::Api::ReadGameplayState,
    &BML::Api::EnableCheat,
    &BML::Api::ExitGame,
};

const BML_SceneInterface kSceneInterface = {
    BML_IFACE_HEADER(BML_SceneInterface, BML_SCENE_INTERFACE_ID, BML_SCENE_INTERFACE_MAJOR,
                     BML_SCENE_INTERFACE_MINOR),
    &SceneReadObject,
    &SceneReadEntityTransform,
    &SceneFindObject,
    &SceneFindObjectOfClass,
    &BML::Api::SetIC,
    &BML::Api::RestoreIC,
    &BML::Api::Show,
    &BML::Api::SkipNextRender,
    &BML::Api::SetWidescreenAdjustment,
};

const BML_UIInterfaceV2 kUIInterface = {
    BML_IFACE_HEADER(BML_UIInterfaceV2, BML_UI_INTERFACE_ID, BML_UI_INTERFACE_MAJOR,
                     BML_UI_INTERFACE_MINOR),
    &UIReadHUDState,
    &UIAddMessage,
    &UIClearMessages,
    &UISetHUDMode,
    &UISetHUDElementOverride,
    &UIClearHUDElementOverride,
    &UIClearAllHUDOverrides,
    &UIReadInputCapture,
};

const BML_ModMenuInterfaceV2 ModMenuInterface = {
    BML_IFACE_HEADER(BML_ModMenuInterfaceV2, BML_MOD_MENU_INTERFACE_ID,
                     BML_MOD_MENU_INTERFACE_MAJOR, BML_MOD_MENU_INTERFACE_MINOR),
    &ModMenuRegisterPage,
    &ModMenuUnregisterPage,
    &ModMenuOpenModsMenu,
    &ModMenuCloseModsMenu,
    &ModMenuOpenMapMenu,
    &ModMenuCloseMapMenu,
};

struct InterfaceEntry {
    const char *Id;
    uint16_t MajorVersion;
    const void *Interface;
};

const InterfaceEntry kInterfaces[] = {
    {BML_BUI_INTERFACE_ID, BML_BUI_INTERFACE_MAJOR, &BML::Api::BuiInterface()},
    {BML_ENGINE_INTERFACE_ID, BML_ENGINE_INTERFACE_MAJOR, &BML::Api::EngineInterface()},
    {BML_IMGUI_INTERFACE_ID, BML_IMGUI_INTERFACE_MAJOR, &BML::Api::ImGuiInterface()},
    {BML_INPUT_INTERFACE_ID, BML_INPUT_INTERFACE_MAJOR, &BML::Api::InputInterface()},
    {BML_TIMER_INTERFACE_ID, BML_TIMER_INTERFACE_MAJOR, &BML::Api::TimerInterface()},
    {BML_CONFIG_INTERFACE_ID, BML_CONFIG_INTERFACE_MAJOR, &BML::Api::ConfigInterface()},
    {BML_MOD_CONTEXT_INTERFACE_ID, BML_MOD_CONTEXT_INTERFACE_MAJOR,
     &BML::Api::ModContextInterface()},
#if BML_ENABLE_BEHAVIOR_TEST_INTERFACE
    {BML_BEHAVIOR_TEST_INTERFACE_ID, BML_BEHAVIOR_TEST_INTERFACE_MAJOR,
     &BML::Api::BehaviorTestInterface()},
#endif
    {BML_BEHAVIOR_INTERFACE_ID, BML_BEHAVIOR_INTERFACE_MAJOR, &BML::Api::BehaviorInterface()},
    {BML_COMMAND_INTERFACE_ID, BML_COMMAND_INTERFACE_MAJOR, &BML::Api::CommandInterface()},
    {BML_EVENT_INTERFACE_ID, BML_EVENT_INTERFACE_MAJOR, &BML::Api::EventInterface()},
    {BML_GAMEPLAY_INTERFACE_ID, BML_GAMEPLAY_INTERFACE_MAJOR, &kGameplayInterface},
    {BML_MOD_MENU_INTERFACE_ID, BML_MOD_MENU_INTERFACE_MAJOR, &ModMenuInterface},
    {BML_TIME_INTERFACE_ID, BML_TIME_INTERFACE_MAJOR, &kTimeInterface},
    {BML_SCENE_INTERFACE_ID, BML_SCENE_INTERFACE_MAJOR, &kSceneInterface},
    {BML_SPEEDRUN_INTERFACE_ID, BML_SPEEDRUN_INTERFACE_MAJOR, &kSpeedrunInterface},
    {BML_UI_INTERFACE_ID, BML_UI_INTERFACE_MAJOR, &kUIInterface},
};

BML::Api::InterfaceRegistry kModInterfaces;

bool IsReservedInterfaceId(const char *interfaceId) {
    if (!interfaceId)
        return false;
    for (const InterfaceEntry &entry : kInterfaces) {
        if (std::strcmp(entry.Id, interfaceId) == 0)
            return true;
    }
    // Retired ABI ids and the native bootstrap ids are reserved. They do not
    // resolve through either registry.
    constexpr const char *reserved[] = {
        "bml.behavior", "bml.command", "bml.mod-menu", "bml.speedrun", "bml.ui",
        "bml.mod", BML_MOD_INTERFACE_ID,
    };
    for (const char *id : reserved) {
        if (std::strcmp(id, interfaceId) == 0)
            return true;
    }
    return false;
}

} // namespace

int BML_CDECL BML_GetInterface(const char *interfaceId, uint16_t majorVersion, const void **out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = nullptr;
    if (!interfaceId || interfaceId[0] == '\0')
        return BML_ERROR_INVALID_PARAMETER;

    bool idExists = false;
    for (const InterfaceEntry &entry : kInterfaces) {
        if (std::strcmp(entry.Id, interfaceId) != 0)
            continue;
        idExists = true;
        if (entry.MajorVersion != majorVersion)
            continue;
        *out = entry.Interface;
        return BML_OK;
    }
    return idExists ? BML_ERROR_VERSION_MISMATCH : BML_ERROR_NOT_FOUND;
}

int BML_CDECL BML_GetModInterfaceFor(BML_ModContextHandle ctx,
                                     const char *interfaceId,
                                     uint16_t majorVersion,
                                     const void **out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = nullptr;
    if (!interfaceId || interfaceId[0] == '\0')
        return BML_ERROR_INVALID_PARAMETER;
    if (IsReservedInterfaceId(interfaceId))
        return BML_ERROR_NOT_FOUND;

    try {
        ModContextLease context;
        if (!context)
            return BML_ERROR_FROZEN;
        if (!context->IsMainThread())
            return BML_ERROR_WRONG_THREAD;

        auto &loader = context->GetModLoader();
        BML::ModResourceRegistry::OwnerLease lease;
        const int leaseStatus =
            BML::Api::AcquireModOwnerLease(*context, ctx, lease, false, false);
        if (leaseStatus != BML_OK)
            return leaseStatus;

        std::string providerId;
        const void *table = nullptr;
        const int code = kModInterfaces.Find(interfaceId, majorVersion, &table, &providerId);
        if (code != BML_OK)
            return code;
        ModRecord *provider = loader.FindMod(providerId.c_str());
        if (!loader.CanUseProvider(lease.Mod(), provider))
            return provider && !loader.CanDispatchOwner(provider) ? BML_ERROR_FROZEN
                                                                  : BML_ERROR_ACCESS_DENIED;
        *out = table;
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

int BML_CDECL BML_RegisterInterface(BML_ModContextHandle ctx, const void *interfacePtr) {
    try {
        if (!interfacePtr)
            return BML_ERROR_INVALID_PARAMETER;

        ModContextLease context;
        if (!context)
            return BML_ERROR_FROZEN;
        if (!context->IsMainThread())
            return BML_ERROR_WRONG_THREAD;

        auto &loader = context->GetModLoader();
        BML::ModResourceRegistry::OwnerLease lease;
        const int leaseStatus =
            BML::Api::AcquireModOwnerLease(*context, ctx, lease, false, true);
        if (leaseStatus != BML_OK)
            return leaseStatus;

        const std::string &resolved = lease.OwnerId();

        // The registry returns this address directly and cannot copy an
        // unknown interface struct. Requiring both the struct and its id to
        // live in the provider DLL rules out stack/heap registrations and
        // makes automatic cleanup before FreeLibrary a sound lifetime rule.
        if (!loader.NativeModOwnsAddress(resolved, interfacePtr))
            return BML_ERROR_INVALID_PARAMETER;
        const auto *header =
            static_cast<const BML_InterfaceHeader *>(interfacePtr);
        if (header->StructSize < sizeof(BML_InterfaceHeader) ||
            header->MajorVersion == 0 || !header->InterfaceId)
            return BML_ERROR_INVALID_PARAMETER;
        if (!loader.NativeModOwnsAddress(resolved, header->InterfaceId) ||
            header->InterfaceId[0] == '\0') {
            return BML_ERROR_INVALID_PARAMETER;
        }
        if (IsReservedInterfaceId(header->InterfaceId))
            return BML_ERROR_ALREADY_EXISTS;
        if (!BML::Api::AcceptsModWork(*context, *lease.Mod()))
            return BML_ERROR_FROZEN;
        return kModInterfaces.Register(resolved, interfacePtr);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

int BML_CDECL BML_UnregisterInterface(
    BML_ModContextHandle ctx, const char *interfaceId, uint16_t majorVersion) {
    try {
        if (!interfaceId || interfaceId[0] == '\0' || majorVersion == 0)
            return BML_ERROR_INVALID_PARAMETER;
        if (IsReservedInterfaceId(interfaceId))
            return BML_ERROR_ACCESS_DENIED;

        ModContextLease context;
        if (!context)
            return BML_ERROR_FROZEN;
        if (!context->IsMainThread())
            return BML_ERROR_WRONG_THREAD;

        auto &loader = context->GetModLoader();
        BML::ModResourceRegistry::OwnerLease lease;
        const int leaseStatus =
            BML::Api::AcquireModOwnerLease(*context, ctx, lease, true, true);
        if (leaseStatus != BML_OK)
            return leaseStatus;
        if (loader.HasLiveDependents(lease.Mod()))
            return BML_ERROR_BUSY;
        return kModInterfaces.Unregister(
            lease.OwnerId(), interfaceId, majorVersion);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

namespace BML::Api {

void UnregisterInterfacesForOwner(const std::string &ownerId) noexcept {
    try {
        (void) kModInterfaces.CleanupOwner(ownerId);
    } catch (...) {
    }
}

} // namespace BML::Api
