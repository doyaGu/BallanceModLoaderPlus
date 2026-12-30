// The loader's side of Interface.h: the thunks the interface structs point at,
// the structs themselves, and the table BML_GetInterface looks in.
//
// Each built-in struct is one static const instance shared by every Mod. Native
// base Mods may add provider-owned instances to the registry below. The rules
// for changing either kind after it ships are in Interface.h.
#include "BML/Gameplay.h"
#include "BML/Imc.h"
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
#include "Behavior/Calls.h"
#include "Api/CommandApi.h"
#include "Api/InterfaceRegistry.h"
#include "Loader/ModContext.h"

#include <intrin.h>
#include <new>
#include <string>

namespace {

// No thunk may unwind into a Mod's own C++ runtime, and none may touch loader
// state before the built-in Mods are there, so both checks live here instead of
// being repeated in every thunk. Before that point the interface is still handed
// out, because the table is static, and answers BML_ERROR_FAIL.
template <typename Body>
int Serve(Body &&body) {
    ModContextLease context;
    if (!context || !context->AreModsLoaded())
        return BML_ERROR_FAIL;
    try {
        return body(*context);
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

// Time, speedrun, gameplay, scene, and UI all read or mutate state owned by
// the game thread, so they refuse calls from anywhere else rather than racing a
// frame. Keeping one rule per interface also makes reads and writes predictable.
template <typename Body>
int ServeOnMainThread(Body &&body) {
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

int BML_CDECL SpeedrunSetTimerVisible(int visible) {
    return ServeOnMainThread([visible](ModContext &context) {
        context.ShowSRTimer(visible != 0);
        return BML_OK;
    });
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

int BML_CDECL UIReadHUDState(BML_UIHUDState *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    return ServeOnMainThread([out](ModContext &context) {
        out->Mode = context.GetHUD();
        return BML_OK;
    });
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

int BML_CDECL UIOpenModsMenu() {
    return ServeOnMainThread([](ModContext &context) {
        return context.OpenModsMenu();
    });
}

int BML_CDECL UICloseModsMenu() {
    return ServeOnMainThread([](ModContext &context) {
        return context.CloseModsMenu();
    });
}

int BML_CDECL UIOpenMapMenu() {
    return ServeOnMainThread([](ModContext &context) {
        return context.OpenMapMenu();
    });
}

int BML_CDECL UICloseMapMenu() {
    return ServeOnMainThread([](ModContext &context) {
        return context.CloseMapMenu();
    });
}

int BML_CDECL UISetHUDMode(int mode) {
    return ServeOnMainThread([mode](ModContext &context) {
        context.SetHUD(mode);
        return BML_OK;
    });
}

int BML_CDECL UIShowTitle(int visible) {
    return ServeOnMainThread([visible](ModContext &context) {
        context.ShowTitle(visible != 0);
        return BML_OK;
    });
}

int BML_CDECL UIShowFPS(int visible) {
    return ServeOnMainThread([visible](ModContext &context) {
        context.ShowFPS(visible != 0);
        return BML_OK;
    });
}

int BML_CDECL ModMenuRegisterPage(
    const char *ownerId, const BML_ModMenuPage *page) {
    const void *const callerAddress = _ReturnAddress();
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

        const std::string owner = context->GetNativeModOwnerId(callerAddress, ownerId);
        if (owner.empty() || (ownerId && owner != ownerId))
            return BML_ERROR_ACCESS_DENIED;
        if (!context->NativeModOwnsAddress(owner, reinterpret_cast<const void *>(page->Draw)))
            return BML_ERROR_ACCESS_DENIED;
        if (page->Enter &&
            !context->NativeModOwnsAddress(owner, reinterpret_cast<const void *>(page->Enter))) {
            return BML_ERROR_ACCESS_DENIED;
        }
        if (page->Leave &&
            !context->NativeModOwnsAddress(owner, reinterpret_cast<const void *>(page->Leave))) {
            return BML_ERROR_ACCESS_DENIED;
        }
        if (page->Release &&
            !context->NativeModOwnsAddress(
                owner, reinterpret_cast<const void *>(page->Release))) {
            return BML_ERROR_ACCESS_DENIED;
        }
        return context->GetModMenuPages().Register(owner, *page);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

int BML_CDECL ModMenuUnregisterPage(const char *ownerId, const char *pageId) {
    const void *const callerAddress = _ReturnAddress();
    try {
        if (!pageId || pageId[0] == '\0')
            return BML_ERROR_INVALID_PARAMETER;

        ModContextLease context;
        if (!context || !context->AreModsLoaded())
            return BML_ERROR_FAIL;
        if (!context->IsMainThread())
            return BML_ERROR_WRONG_THREAD;

        const std::string owner = context->GetNativeModOwnerId(callerAddress, ownerId);
        if (owner.empty() || (ownerId && owner != ownerId))
            return BML_ERROR_ACCESS_DENIED;
        return context->GetModMenuPages().Unregister(owner, pageId);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

const BML_TimeInterface kTimeInterface = {
    BML_IFACE_HEADER(BML_TimeInterface, BML_TIME_INTERFACE_ID, BML_TIME_INTERFACE_MAJOR,
                     BML_TIME_INTERFACE_MINOR),
    &TimeReadClock,
};

const BML_SpeedrunInterface kSpeedrunInterface = {
    BML_IFACE_HEADER(BML_SpeedrunInterface, BML_SPEEDRUN_INTERFACE_ID, BML_SPEEDRUN_INTERFACE_MAJOR,
                     BML_SPEEDRUN_INTERFACE_MINOR),
    &SpeedrunReadTimerState,
    &SpeedrunSetTimerVisible,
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
};

const BML_SceneInterface kSceneInterface = {
    BML_IFACE_HEADER(BML_SceneInterface, BML_SCENE_INTERFACE_ID, BML_SCENE_INTERFACE_MAJOR,
                     BML_SCENE_INTERFACE_MINOR),
    &SceneReadObject,
    &SceneReadEntityTransform,
    &SceneFindObject,
    &SceneFindObjectOfClass,
};

const BML_UIInterface kUIInterface = {
    BML_IFACE_HEADER(BML_UIInterface, BML_UI_INTERFACE_ID, BML_UI_INTERFACE_MAJOR,
                     BML_UI_INTERFACE_MINOR),
    &UIReadHUDState,
    &UIAddMessage,
    &UIClearMessages,
    &UIOpenModsMenu,
    &UICloseModsMenu,
    &UIOpenMapMenu,
    &UICloseMapMenu,
    &UISetHUDMode,
    &UIShowTitle,
    &UIShowFPS,
};

const BML_ModMenuInterface ModMenuInterface = {
    BML_IFACE_HEADER(BML_ModMenuInterface, BML_MOD_MENU_INTERFACE_ID,
                     BML_MOD_MENU_INTERFACE_MAJOR, BML_MOD_MENU_INTERFACE_MINOR),
    &ModMenuRegisterPage,
    &ModMenuUnregisterPage,
};

struct InterfaceEntry {
    const char *Id;
    uint16_t MajorVersion;
    const void *Interface;
};

int BML_CDECL AcquireBehaviorContext(uintptr_t mod, BML_ModContextHandle *out) {
    if (!out || !mod)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    const auto caller = _ReturnAddress();
    try {
        ModContextLease host;
        if (!host || !host->AreModsLoaded())
            return BML_ERROR_FROZEN;
        if (!host->IsMainThread())
            return BML_ERROR_WRONG_THREAD;
        auto id = host->GetModLoader().GetBehaviorOwnerId(caller, mod);
        if (!id.empty())
            *out = host->BehaviorOwner(id);
        return *out ? BML_OK : BML_ERROR_ACCESS_DENIED;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

template <class T, class F>
int BehaviorObject(BML_ModContextHandle token, T *out, F fn) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = {};
    ModContextLease host;
    if (!host)
        return BML_ERROR_FROZEN;
    if (!host->IsMainThread())
        return BML_ERROR_WRONG_THREAD;
    if (!host->HasBehaviorOwner(token))
        return BML_ERROR_INVALID_HANDLE;
    return fn(*host);
}

const BML_BehaviorContextInterface kBehaviorContext = {
    BML_IFACE_HEADER(BML_BehaviorContextInterface, BML_BEHAVIOR_CONTEXT_ID, BML_BEHAVIOR_CONTEXT_MAJOR, 0),
    AcquireBehaviorContext,
    [](BML_ModContextHandle token, uint32_t id, BML_ObjectRef *out) {
        return BehaviorObject(token, out, [&](ModContext &host) {
            *out = host.ObjectRefs().Issue(host.GetCKContext()->GetObject(id));
            return host.ObjectRefs().Resolve(*out) ? BML_OK : BML_ERROR_OBJECT_INVALID;
        });
    },
    [](BML_ModContextHandle token, BML_ObjectRef ref, uint32_t *out) {
        return BehaviorObject(token, out, [&](ModContext &host) {
            auto *object = host.ObjectRefs().Resolve(ref);
            if (!object)
                return BML_ERROR_OBJECT_INVALID;
            *out = object->GetID();
            return BML_OK;
        });
    }
};

int BML_CDECL OpenImcClient(BML_ModContextHandle token, BML_ImcClient *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = nullptr;
    try {
        ModContextLease host;
        if (!host || !host->AreModsLoaded())
            return BML_ERROR_FROZEN;
        if (!host->IsMainThread())
            return BML_ERROR_WRONG_THREAD;
        const auto *owner = host->FindContextOwner(token);
        return owner ? host->GetImcRuntime().OpenClient(*owner, out) : BML_ERROR_INVALID_HANDLE;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

const BML_Imc kImc = {
    BML_IFACE_HEADER(BML_Imc, BML_IMC_INTERFACE_ID, BML_IMC_INTERFACE_MAJOR, BML_IMC_INTERFACE_MINOR),
    OpenImcClient,
    BML_Imc_CloseClient,
    BML_Imc_GetRpcId,
    BML_Imc_GetTopicId,
    BML_Imc_GetPayloadTypeId,
    BML_Imc_IsRpcAvailable,
    BML_Imc_RegisterRpc,
    BML_Imc_UnregisterRpc,
    BML_Imc_CallRpc,
    BML_Imc_ResponseReserve,
    BML_Imc_ResponseCommit,
    BML_Imc_ResponseWrite,
    BML_Imc_FutureGetState,
    BML_Imc_FutureAwait,
    BML_Imc_FutureCancel,
    BML_Imc_FutureGetResult,
    BML_Imc_FutureGetError,
    BML_Imc_FutureOnComplete,
    BML_Imc_FutureRelease,
    BML_Imc_Subscribe,
    BML_Imc_Unsubscribe,
    BML_Imc_GetSubscriptionDroppedCount,
    BML_Imc_Publish,
    BML_Imc_GetTopicSubscriberCount,
    BML_Imc_GetStats,
};

const InterfaceEntry kInterfaces[] = {
    {BML_IMC_INTERFACE_ID, BML_IMC_INTERFACE_MAJOR, &kImc},
    {BML_BEHAVIOR_INTERFACE_ID, BML_BEHAVIOR_INTERFACE_MAJOR,
     &BML::BehaviorRuntime::Calls()},
    {BML_BEHAVIOR_CONTEXT_ID, BML_BEHAVIOR_CONTEXT_MAJOR, &kBehaviorContext},
    {BML_COMMAND_INTERFACE_ID, BML_COMMAND_INTERFACE_MAJOR,
     &BML::Api::CommandInterface()},
    {BML_GAMEPLAY_INTERFACE_ID, BML_GAMEPLAY_INTERFACE_MAJOR, &kGameplayInterface},
    {BML_MOD_MENU_INTERFACE_ID, BML_MOD_MENU_INTERFACE_MAJOR, &ModMenuInterface},
    {BML_TIME_INTERFACE_ID, BML_TIME_INTERFACE_MAJOR, &kTimeInterface},
    {BML_SCENE_INTERFACE_ID, BML_SCENE_INTERFACE_MAJOR, &kSceneInterface},
    {BML_SPEEDRUN_INTERFACE_ID, BML_SPEEDRUN_INTERFACE_MAJOR, &kSpeedrunInterface},
    {BML_UI_INTERFACE_ID, BML_UI_INTERFACE_MAJOR, &kUIInterface},
};

BML::Api::InterfaceRegistry kModInterfaces;

bool IsBuiltinInterfaceId(const char *interfaceId) {
    if (!interfaceId)
        return false;
    for (const InterfaceEntry &entry : kInterfaces) {
        if (std::strcmp(entry.Id, interfaceId) == 0)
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
    if (idExists)
        return BML_ERROR_VERSION_MISMATCH;

    return kModInterfaces.Find(interfaceId, majorVersion, out);
}

int BML_CDECL BML_RegisterInterface(
    const char *ownerId, const void *interfacePtr) {
    const void *const callerAddress = _ReturnAddress();
    try {
        if (!interfacePtr)
            return BML_ERROR_INVALID_PARAMETER;

        ModContextLease context;
        if (!context)
            return BML_ERROR_FROZEN;
        if (!context->IsMainThread())
            return BML_ERROR_WRONG_THREAD;

        const std::string resolved =
            context->GetNativeModOwnerId(callerAddress, ownerId);
        if (resolved.empty() || (ownerId && resolved != ownerId))
            return BML_ERROR_ACCESS_DENIED;

        // The registry returns this address directly and cannot copy an
        // unknown interface struct. Requiring both the struct and its id to
        // live in the provider DLL rules out stack/heap registrations and
        // makes automatic cleanup before FreeLibrary a sound lifetime rule.
        if (!context->NativeModOwnsAddress(resolved, interfacePtr))
            return BML_ERROR_INVALID_PARAMETER;
        const auto *header =
            static_cast<const BML_InterfaceHeader *>(interfacePtr);
        if (header->StructSize < sizeof(BML_InterfaceHeader) ||
            header->MajorVersion == 0 || !header->InterfaceId)
            return BML_ERROR_INVALID_PARAMETER;
        if (!context->NativeModOwnsAddress(resolved, header->InterfaceId) ||
            header->InterfaceId[0] == '\0') {
            return BML_ERROR_INVALID_PARAMETER;
        }
        if (IsBuiltinInterfaceId(header->InterfaceId))
            return BML_ERROR_ALREADY_EXISTS;
        return kModInterfaces.Register(resolved, interfacePtr);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

int BML_CDECL BML_UnregisterInterface(
    const char *ownerId, const char *interfaceId, uint16_t majorVersion) {
    const void *const callerAddress = _ReturnAddress();
    try {
        if (!interfaceId || interfaceId[0] == '\0' || majorVersion == 0)
            return BML_ERROR_INVALID_PARAMETER;
        if (IsBuiltinInterfaceId(interfaceId))
            return BML_ERROR_ACCESS_DENIED;

        ModContextLease context;
        if (!context)
            return BML_ERROR_FROZEN;
        if (!context->IsMainThread())
            return BML_ERROR_WRONG_THREAD;

        const std::string resolved =
            context->GetNativeModOwnerId(callerAddress, ownerId);
        if (resolved.empty() || (ownerId && resolved != ownerId))
            return BML_ERROR_ACCESS_DENIED;
        return kModInterfaces.Unregister(
            resolved, interfaceId, majorVersion);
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
