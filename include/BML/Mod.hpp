#ifndef BML_MOD_HPP
#define BML_MOD_HPP

#include "BML/Context.hpp"
#include "BML/Detail/ModRuntime.hpp"
#include "BML/Events.hpp"
#include "BML/Log.hpp"
#include "BML/Mod.h"
#include "BML/Mods.hpp"
#include "BML/Resources.hpp"
#include "BML/Types.hpp"

#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace BML::Mod {

// Transitional Phase 1 Mod::Instance interface: legacy discrete event virtuals
// remain available until all in-tree consumers migrate to ctx.Events() in Phase 2.
class BML_DETAIL_MODULE_LOCAL Instance {
public:
    virtual ~Instance() noexcept = default;

    virtual void OnLoad(const Context &) {}

    virtual void OnUnload(const Context &) {}

    virtual void OnProcess(const Context &) {}

    virtual void OnRender(const Context &, const RenderEvent &) {}

    virtual void OnGameEvent(const Context &, GameEvent);

    virtual void OnCheatEnabled(const Context &, const CheatEvent &) {}

    virtual void OnLoadObject(const Context &, const LoadObjectEvent &) {}

    virtual void OnLoadScript(const Context &, const LoadScriptEvent &) {}

    virtual void OnCommandEvent(const Context &ctx, const CommandEvent &event) {
        if (event.Phase == BML_COMMAND_EVENT_PRE)
            OnPreCommandExecute(ctx, event);
        else if (event.Phase == BML_COMMAND_EVENT_POST)
            OnPostCommandExecute(ctx, event);
    }

    virtual void OnModifyConfig(const Context &, const ConfigEvent &) {}

    virtual void OnPhysicalize(const Context &, const PhysicalizeEvent &) {}

    virtual void OnUnphysicalize(const Context &, const ObjectEvent &) {}

    virtual void OnPreCommandExecute(const Context &, const CommandEvent &) {}

    virtual void OnPostCommandExecute(const Context &, const CommandEvent &) {}

    virtual void OnPreStartMenu(const Context &) {}

    virtual void OnPostStartMenu(const Context &) {}

    virtual void OnExitGame(const Context &) {}

    virtual void OnPreLoadLevel(const Context &) {}

    virtual void OnPostLoadLevel(const Context &) {}

    virtual void OnStartLevel(const Context &) {}

    virtual void OnPreResetLevel(const Context &) {}

    virtual void OnPostResetLevel(const Context &) {}

    virtual void OnPauseLevel(const Context &) {}

    virtual void OnUnpauseLevel(const Context &) {}

    virtual void OnPreExitLevel(const Context &) {}

    virtual void OnPostExitLevel(const Context &) {}

    virtual void OnPreNextLevel(const Context &) {}

    virtual void OnPostNextLevel(const Context &) {}

    virtual void OnDead(const Context &) {}

    virtual void OnPreEndLevel(const Context &) {}

    virtual void OnPostEndLevel(const Context &) {}

    virtual void OnCounterActive(const Context &) {}

    virtual void OnCounterInactive(const Context &) {}

    virtual void OnBallNavActive(const Context &) {}

    virtual void OnBallNavInactive(const Context &) {}

    virtual void OnCamNavActive(const Context &) {}

    virtual void OnCamNavInactive(const Context &) {}

    virtual void OnBallOff(const Context &) {}

    virtual void OnPreCheckpointReached(const Context &) {}

    virtual void OnPostCheckpointReached(const Context &) {}

    virtual void OnLevelFinish(const Context &) {}

    virtual void OnGameOver(const Context &) {}

    virtual void OnExtraPoint(const Context &) {}

    virtual void OnPreSubLife(const Context &) {}

    virtual void OnPostSubLife(const Context &) {}

    virtual void OnPreLifeUp(const Context &) {}

    virtual void OnPostLifeUp(const Context &) {}
};

inline void Instance::OnGameEvent(const Context &ctx, GameEvent event) {
    switch (event) {
    case BML_GAME_EVENT_PRE_START_MENU:
        OnPreStartMenu(ctx);
        break;
    case BML_GAME_EVENT_POST_START_MENU:
        OnPostStartMenu(ctx);
        break;
    case BML_GAME_EVENT_EXIT_GAME:
        OnExitGame(ctx);
        break;
    case BML_GAME_EVENT_PRE_LOAD_LEVEL:
        OnPreLoadLevel(ctx);
        break;
    case BML_GAME_EVENT_POST_LOAD_LEVEL:
        OnPostLoadLevel(ctx);
        break;
    case BML_GAME_EVENT_START_LEVEL:
        OnStartLevel(ctx);
        break;
    case BML_GAME_EVENT_PRE_RESET_LEVEL:
        OnPreResetLevel(ctx);
        break;
    case BML_GAME_EVENT_POST_RESET_LEVEL:
        OnPostResetLevel(ctx);
        break;
    case BML_GAME_EVENT_PAUSE_LEVEL:
        OnPauseLevel(ctx);
        break;
    case BML_GAME_EVENT_UNPAUSE_LEVEL:
        OnUnpauseLevel(ctx);
        break;
    case BML_GAME_EVENT_PRE_EXIT_LEVEL:
        OnPreExitLevel(ctx);
        break;
    case BML_GAME_EVENT_POST_EXIT_LEVEL:
        OnPostExitLevel(ctx);
        break;
    case BML_GAME_EVENT_PRE_NEXT_LEVEL:
        OnPreNextLevel(ctx);
        break;
    case BML_GAME_EVENT_POST_NEXT_LEVEL:
        OnPostNextLevel(ctx);
        break;
    case BML_GAME_EVENT_DEAD:
        OnDead(ctx);
        break;
    case BML_GAME_EVENT_PRE_END_LEVEL:
        OnPreEndLevel(ctx);
        break;
    case BML_GAME_EVENT_POST_END_LEVEL:
        OnPostEndLevel(ctx);
        break;
    case BML_GAME_EVENT_COUNTER_ACTIVE:
        OnCounterActive(ctx);
        break;
    case BML_GAME_EVENT_COUNTER_INACTIVE:
        OnCounterInactive(ctx);
        break;
    case BML_GAME_EVENT_BALL_NAV_ACTIVE:
        OnBallNavActive(ctx);
        break;
    case BML_GAME_EVENT_BALL_NAV_INACTIVE:
        OnBallNavInactive(ctx);
        break;
    case BML_GAME_EVENT_CAM_NAV_ACTIVE:
        OnCamNavActive(ctx);
        break;
    case BML_GAME_EVENT_CAM_NAV_INACTIVE:
        OnCamNavInactive(ctx);
        break;
    case BML_GAME_EVENT_BALL_OFF:
        OnBallOff(ctx);
        break;
    case BML_GAME_EVENT_PRE_CHECKPOINT_REACHED:
        OnPreCheckpointReached(ctx);
        break;
    case BML_GAME_EVENT_POST_CHECKPOINT_REACHED:
        OnPostCheckpointReached(ctx);
        break;
    case BML_GAME_EVENT_LEVEL_FINISH:
        OnLevelFinish(ctx);
        break;
    case BML_GAME_EVENT_GAME_OVER:
        OnGameOver(ctx);
        break;
    case BML_GAME_EVENT_EXTRA_POINT:
        OnExtraPoint(ctx);
        break;
    case BML_GAME_EVENT_PRE_SUB_LIFE:
        OnPreSubLife(ctx);
        break;
    case BML_GAME_EVENT_POST_SUB_LIFE:
        OnPostSubLife(ctx);
        break;
    case BML_GAME_EVENT_PRE_LIFE_UP:
        OnPreLifeUp(ctx);
        break;
    case BML_GAME_EVENT_POST_LIFE_UP:
        OnPostLifeUp(ctx);
        break;
    default:
        break;
    }
}

namespace Detail {

struct DefinitionStorage {
    const Definition Value;
    std::vector<BML_ModDependency> Dependencies;
    BML_ModDefinition Record{};

    explicit DefinitionStorage(Definition value) : Value(std::move(value)) {
        const auto valid = [](const std::string &text) {
            if (!BML::Detail::IsText(text))
                throw std::invalid_argument("embedded NUL in Mod definition");
        };
        valid(Value.Id);
        valid(Value.Name);
        valid(Value.Version);
        valid(Value.Author);
        valid(Value.Description);
        valid(Value.MinimumLoaderVersion);
        Dependencies.reserve(Value.Dependencies.size());
        for (const auto &dep : Value.Dependencies) {
            valid(dep.Id);
            valid(dep.MinimumVersion);
            Dependencies.push_back({sizeof(BML_ModDependency), dep.Id.c_str(),
                                    dep.MinimumVersion.c_str(), dep.Optional ? 1u : 0u});
        }
        Record = {sizeof(Record),
                  Value.Id.c_str(),
                  Value.Name.c_str(),
                  Value.Version.c_str(),
                  Value.Author.c_str(),
                  Value.Description.c_str(),
                  Value.MinimumLoaderVersion.c_str(),
                  Dependencies.data(),
                  Dependencies.size(),
                  sizeof(BML_ModDependency)};
    }

    DefinitionStorage(const DefinitionStorage &) = delete;
    DefinitionStorage &operator=(const DefinitionStorage &) = delete;
};

template <class T> struct BML_DETAIL_MODULE_LOCAL Export {
    static_assert(std::is_base_of_v<Instance, T> && std::is_default_constructible_v<T>);

    static constexpr bool HasLegacyGameEventOverride() noexcept {
        return !std::is_same_v<decltype(&T::OnGameEvent), decltype(&Instance::OnGameEvent)> ||
               !std::is_same_v<decltype(&T::OnPreStartMenu), decltype(&Instance::OnPreStartMenu)> ||
               !std::is_same_v<decltype(&T::OnPostStartMenu), decltype(&Instance::OnPostStartMenu)> ||
               !std::is_same_v<decltype(&T::OnExitGame), decltype(&Instance::OnExitGame)> ||
               !std::is_same_v<decltype(&T::OnPreLoadLevel), decltype(&Instance::OnPreLoadLevel)> ||
               !std::is_same_v<decltype(&T::OnPostLoadLevel), decltype(&Instance::OnPostLoadLevel)> ||
               !std::is_same_v<decltype(&T::OnStartLevel), decltype(&Instance::OnStartLevel)> ||
               !std::is_same_v<decltype(&T::OnPreResetLevel), decltype(&Instance::OnPreResetLevel)> ||
               !std::is_same_v<decltype(&T::OnPostResetLevel),
                               decltype(&Instance::OnPostResetLevel)> ||
               !std::is_same_v<decltype(&T::OnPauseLevel), decltype(&Instance::OnPauseLevel)> ||
               !std::is_same_v<decltype(&T::OnUnpauseLevel), decltype(&Instance::OnUnpauseLevel)> ||
               !std::is_same_v<decltype(&T::OnPreExitLevel), decltype(&Instance::OnPreExitLevel)> ||
               !std::is_same_v<decltype(&T::OnPostExitLevel), decltype(&Instance::OnPostExitLevel)> ||
               !std::is_same_v<decltype(&T::OnPreNextLevel), decltype(&Instance::OnPreNextLevel)> ||
               !std::is_same_v<decltype(&T::OnPostNextLevel), decltype(&Instance::OnPostNextLevel)> ||
               !std::is_same_v<decltype(&T::OnDead), decltype(&Instance::OnDead)> ||
               !std::is_same_v<decltype(&T::OnPreEndLevel), decltype(&Instance::OnPreEndLevel)> ||
               !std::is_same_v<decltype(&T::OnPostEndLevel), decltype(&Instance::OnPostEndLevel)> ||
               !std::is_same_v<decltype(&T::OnCounterActive), decltype(&Instance::OnCounterActive)> ||
               !std::is_same_v<decltype(&T::OnCounterInactive),
                               decltype(&Instance::OnCounterInactive)> ||
               !std::is_same_v<decltype(&T::OnBallNavActive), decltype(&Instance::OnBallNavActive)> ||
               !std::is_same_v<decltype(&T::OnBallNavInactive),
                               decltype(&Instance::OnBallNavInactive)> ||
               !std::is_same_v<decltype(&T::OnCamNavActive), decltype(&Instance::OnCamNavActive)> ||
               !std::is_same_v<decltype(&T::OnCamNavInactive),
                               decltype(&Instance::OnCamNavInactive)> ||
               !std::is_same_v<decltype(&T::OnBallOff), decltype(&Instance::OnBallOff)> ||
               !std::is_same_v<decltype(&T::OnPreCheckpointReached),
                               decltype(&Instance::OnPreCheckpointReached)> ||
               !std::is_same_v<decltype(&T::OnPostCheckpointReached),
                               decltype(&Instance::OnPostCheckpointReached)> ||
               !std::is_same_v<decltype(&T::OnLevelFinish), decltype(&Instance::OnLevelFinish)> ||
               !std::is_same_v<decltype(&T::OnGameOver), decltype(&Instance::OnGameOver)> ||
               !std::is_same_v<decltype(&T::OnExtraPoint), decltype(&Instance::OnExtraPoint)> ||
               !std::is_same_v<decltype(&T::OnPreSubLife), decltype(&Instance::OnPreSubLife)> ||
               !std::is_same_v<decltype(&T::OnPostSubLife), decltype(&Instance::OnPostSubLife)> ||
               !std::is_same_v<decltype(&T::OnPreLifeUp), decltype(&Instance::OnPreLifeUp)> ||
               !std::is_same_v<decltype(&T::OnPostLifeUp), decltype(&Instance::OnPostLifeUp)>;
    }

    static constexpr bool HasLegacyCommandOverride() noexcept {
        return !std::is_same_v<decltype(&T::OnCommandEvent), decltype(&Instance::OnCommandEvent)> ||
               !std::is_same_v<decltype(&T::OnPreCommandExecute),
                               decltype(&Instance::OnPreCommandExecute)> ||
               !std::is_same_v<decltype(&T::OnPostCommandExecute),
                               decltype(&Instance::OnPostCommandExecute)>;
    }

    static int CreateWithOwner(BML_ModContextHandle contextHandle, std::string_view ownerId,
                               void **out) noexcept {
        if (!out)
            return BML_ERROR_INVALID_PARAMETER;
        *out = nullptr;
        return BML::Detail::Guard([&] {
            auto slot = std::make_unique<ModSlot<T>>();
            slot->Base.OwnerId.assign(ownerId);
            uint64_t generation = 0;
            const int status = ModSlotMap::Instance().Insert(contextHandle, &slot->Base, generation);
            if (status != BML_OK)
                return status;
            *out = slot.release();
            return BML_OK;
        });
    }

    static int BML_CDECL Create(BML_ModContextHandle contextHandle, void **out) noexcept {
        return CreateWithOwner(contextHandle, {}, out);
    }

    static void BML_CDECL Destroy(void *instance) noexcept {
        if (!instance)
            return;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        // Precondition (v3 §3.2): Destroy only deletes after RetirementComplete == true
        // or when no executable host registrations were published.
        ModSlotMap::Instance().Remove(slot->Base.Handle, &slot->Base, slot->Base.Generation);
        delete slot;
    }

    template <class Body> static int Callback(BML_ModContextHandle handle, Body &&body) noexcept {
        try {
            return body();
        } catch (const BML::ResultError &error) {
            (void)ContextAccess::Make(handle).LogError(error.what());
            return error.Code();
        } catch (const std::bad_alloc &) {
            (void)ContextAccess::Make(handle).LogError("Native callback ran out of memory");
            return BML_ERROR_OUT_OF_MEMORY;
        } catch (const std::exception &error) {
            (void)ContextAccess::Make(handle).LogError(error.what());
            return BML_ERROR_FAIL;
        } catch (...) {
            (void)ContextAccess::Make(handle).LogError(
                "Native callback threw an unknown exception");
            return BML_ERROR_FAIL;
        }
    }

    static int BML_CDECL OnLoad(void *instance, BML_ModContextHandle contextHandle) noexcept {
        if (!instance)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        slot->Base.State = SlotState::Loading;
        const int status = Callback(contextHandle, [&] {
            slot->ModInstance.OnLoad(ContextAccess::Make(contextHandle, slot->Base.Generation));
            return BML_OK;
        });
        if (status == BML_OK && slot->Base.State == SlotState::Loading)
            slot->Base.State = SlotState::Active;
        return status;
    }

    static int BML_CDECL OnUnload(void *instance, BML_ModContextHandle contextHandle) noexcept {
        if (!instance)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        slot->Base.State = SlotState::Retiring;
        slot->Base.Owned.Freeze();

        int userStatus = BML_OK;
        if (!slot->Base.UserUnloadSucceeded) {
            userStatus = Callback(contextHandle, [&] {
                slot->ModInstance.OnUnload(
                    ContextAccess::Make(contextHandle, slot->Base.Generation));
                return BML_OK;
            });
            if (userStatus == BML_OK)
                slot->Base.UserUnloadSucceeded = true;
        }

        const int retireStatus = slot->Base.RetireAll();
        if (retireStatus != BML_OK)
            return retireStatus;
        return userStatus;
    }

    static int BML_CDECL OnProcess(void *instance, BML_ModContextHandle contextHandle) noexcept {
        if (!instance)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        return Callback(contextHandle, [&] {
            slot->ModInstance.OnProcess(ContextAccess::Make(contextHandle, slot->Base.Generation));
            return BML_OK;
        });
    }

    static int BML_CDECL OnGameEvent(void *instance, BML_ModContextHandle contextHandle,
                                     BML_GameEvent eventId) noexcept {
        if (!instance)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        return Callback(contextHandle, [&] {
            const Context ctx = ContextAccess::Make(contextHandle, slot->Base.Generation);
            const bool dispatched = slot->Base.Events.DispatchGameEvent(ctx, eventId);
            if (!dispatched) {
                if constexpr (HasLegacyGameEventOverride())
                    slot->ModInstance.OnGameEvent(ctx, eventId);
            }
            return BML_OK;
        });
    }

    static int BML_CDECL OnRender(void *instance, BML_ModContextHandle contextHandle,
                                  const BML_RenderEvent *record) noexcept {
        if (!instance || !record || record->StructSize < BML_RENDER_EVENT_1_0_SIZE)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        return Callback(contextHandle, [&] {
            const RenderEvent event{record->Flags};
            slot->ModInstance.OnRender(ContextAccess::Make(contextHandle, slot->Base.Generation),
                                       event);
            return BML_OK;
        });
    }

    static int BML_CDECL OnCheatEnabled(void *instance, BML_ModContextHandle contextHandle,
                                        const BML_CheatEvent *record) noexcept {
        if (!instance || !record || record->StructSize < BML_CHEAT_EVENT_1_0_SIZE)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        return Callback(contextHandle, [&] {
            const Context ctx = ContextAccess::Make(contextHandle, slot->Base.Generation);
            const CheatEvent event{record->Enabled != 0};
            const bool dispatched = slot->Base.Events.DispatchCheatChanged(ctx, event);
            if (!dispatched) {
                if constexpr (!std::is_same_v<decltype(&T::OnCheatEnabled),
                                              decltype(&Instance::OnCheatEnabled)>) {
                    slot->ModInstance.OnCheatEnabled(ctx, event);
                }
            }
            return BML_OK;
        });
    }

    static int BML_CDECL OnLoadObject(void *instance, BML_ModContextHandle contextHandle,
                                      const BML_LoadObjectEvent *record) noexcept {
        if (!instance || !record || record->StructSize < BML_LOAD_OBJECT_EVENT_1_0_SIZE)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        return Callback(contextHandle, [&] {
            const Context ctx = ContextAccess::Make(contextHandle, slot->Base.Generation);
            const LoadObjectEvent event{Text(record->Filename),
                                        record->IsMap != 0,
                                        Text(record->MasterName),
                                        record->FilterClass,
                                        record->AddToScene != 0,
                                        record->ReuseMeshes != 0,
                                        record->ReuseMaterials != 0,
                                        record->Dynamic != 0,
                                        {record->Objects, record->ObjectCount},
                                        record->MasterObject};
            const bool dispatched = slot->Base.Events.DispatchLoadObject(ctx, event);
            if (!dispatched) {
                if constexpr (!std::is_same_v<decltype(&T::OnLoadObject),
                                              decltype(&Instance::OnLoadObject)>) {
                    slot->ModInstance.OnLoadObject(ctx, event);
                }
            }
            return BML_OK;
        });
    }

    static int BML_CDECL OnLoadScript(void *instance, BML_ModContextHandle contextHandle,
                                      const BML_LoadScriptEvent *record) noexcept {
        if (!instance || !record || record->StructSize < BML_LOAD_SCRIPT_EVENT_1_0_SIZE)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        return Callback(contextHandle, [&] {
            const Context ctx = ContextAccess::Make(contextHandle, slot->Base.Generation);
            const LoadScriptEvent event{Text(record->Filename), record->Script};
            const bool dispatched = slot->Base.Events.DispatchLoadScript(ctx, event);
            if (!dispatched) {
                if constexpr (!std::is_same_v<decltype(&T::OnLoadScript),
                                              decltype(&Instance::OnLoadScript)>) {
                    slot->ModInstance.OnLoadScript(ctx, event);
                }
            }
            return BML_OK;
        });
    }

    static int BML_CDECL OnCommandEvent(void *instance, BML_ModContextHandle contextHandle,
                                        const BML_CommandEvent *record) noexcept {
        if (!instance || !record || record->StructSize < BML_COMMAND_EVENT_1_0_SIZE)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        return Callback(contextHandle, [&] {
            const Context ctx = ContextAccess::Make(contextHandle, slot->Base.Generation);
            const CommandEvent event{record->Phase,
                                     Text(record->Name),
                                     Text(record->InvokedAs),
                                     {record->Arguments, record->ArgumentCount},
                                     record->Cheat != 0};
            const bool dispatched = slot->Base.Events.DispatchCommand(ctx, event);
            if (!dispatched) {
                if constexpr (HasLegacyCommandOverride())
                    slot->ModInstance.OnCommandEvent(ctx, event);
            }
            return BML_OK;
        });
    }

    static int BML_CDECL OnModifyConfig(void *instance, BML_ModContextHandle contextHandle,
                                        const BML_ConfigEvent *record) noexcept {
        if (!instance || !record || record->StructSize < BML_CONFIG_EVENT_1_0_SIZE)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        return Callback(contextHandle, [&] {
            const Context ctx = ContextAccess::Make(contextHandle, slot->Base.Generation);
            const ConfigEvent event{record->Mod,       Text(record->ModId), Text(record->Category),
                                    Text(record->Key), record->Type,        record->Property};
            const bool dispatched = slot->Base.Events.DispatchConfigChanged(ctx, event);
            if (!dispatched) {
                if constexpr (!std::is_same_v<decltype(&T::OnModifyConfig),
                                              decltype(&Instance::OnModifyConfig)>) {
                    slot->ModInstance.OnModifyConfig(ctx, event);
                }
            }
            return BML_OK;
        });
    }

    static int BML_CDECL OnPhysicalize(void *instance, BML_ModContextHandle contextHandle,
                                       const BML_PhysicalizeEvent *record) noexcept {
        if (!instance || !record || record->StructSize < BML_PHYSICALIZE_EVENT_1_0_SIZE)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        return Callback(contextHandle, [&] {
            const Context ctx = ContextAccess::Make(contextHandle, slot->Base.Generation);
            const PhysicalizeEvent event{
                record->Target,
                record->Fixed != 0,
                record->Friction,
                record->Elasticity,
                record->Mass,
                record->CollisionGroup ? std::optional<std::string_view>(record->CollisionGroup)
                                       : std::nullopt,
                record->StartFrozen != 0,
                record->EnableCollision != 0,
                record->CalcMassCenter != 0,
                record->LinearDamp,
                record->RotDamp,
                record->CollisionSurface ? std::optional<std::string_view>(record->CollisionSurface)
                                         : std::nullopt,
                record->MassCenter,
                {record->ConvexMeshes, record->ConvexCount},
                {record->SphereCenters, record->SphereCount},
                {record->SphereRadii, record->SphereCount},
                {record->ConcaveMeshes, record->ConcaveCount}};
            const bool dispatched = slot->Base.Events.DispatchPhysicalize(ctx, event);
            if (!dispatched) {
                if constexpr (!std::is_same_v<decltype(&T::OnPhysicalize),
                                              decltype(&Instance::OnPhysicalize)>) {
                    slot->ModInstance.OnPhysicalize(ctx, event);
                }
            }
            return BML_OK;
        });
    }

    static int BML_CDECL OnUnphysicalize(void *instance, BML_ModContextHandle contextHandle,
                                         const BML_ObjectEvent *record) noexcept {
        if (!instance || !record || record->StructSize < BML_OBJECT_EVENT_1_0_SIZE)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        return Callback(contextHandle, [&] {
            const Context ctx = ContextAccess::Make(contextHandle, slot->Base.Generation);
            const ObjectEvent event{record->Object};
            const bool dispatched = slot->Base.Events.DispatchUnphysicalize(ctx, event);
            if (!dispatched) {
                if constexpr (!std::is_same_v<decltype(&T::OnUnphysicalize),
                                              decltype(&Instance::OnUnphysicalize)>) {
                    slot->ModInstance.OnUnphysicalize(ctx, event);
                }
            }
            return BML_OK;
        });
    }

    static constexpr BML_ModCallbacks Callbacks() noexcept {
        return {
            sizeof(BML_ModCallbacks),
            (!std::is_same_v<decltype(&T::OnLoad), decltype(&Instance::OnLoad)>) ? &OnLoad
                                                                                 : nullptr,
            // Always publish the SDK unload trampoline so managed registrations
            // retire cleanly even when the author does not override OnUnload.
            &OnUnload,
            (!std::is_same_v<decltype(&T::OnProcess), decltype(&Instance::OnProcess)>) ? &OnProcess
                                                                                       : nullptr,
            (!std::is_same_v<decltype(&T::OnRender), decltype(&Instance::OnRender)>) ? &OnRender
                                                                                     : nullptr,
            &OnGameEvent,
            &OnCheatEnabled,
            &OnLoadObject,
            &OnLoadScript,
            &OnCommandEvent,
            &OnModifyConfig,
            &OnPhysicalize,
            &OnUnphysicalize};
    }
};

inline Definition ResolveDefinition(Definition definition) {
    return definition;
}

template <class Factory>
    requires std::is_invocable_r_v<Definition, Factory>
Definition ResolveDefinition(Factory &&factory) {
    return std::invoke(std::forward<Factory>(factory));
}

template <class T, auto Factory>
struct BML_DETAIL_MODULE_LOCAL InterfaceBinding final {
    static const DefinitionStorage &Metadata() {
        static const DefinitionStorage metadata(Factory());
        return metadata;
    }

    static int BML_CDECL Create(BML_ModContextHandle contextHandle, void **out) noexcept {
        return Export<T>::CreateWithOwner(contextHandle, Metadata().Value.Id, out);
    }
};

template <class T, auto Factory>
BML_DETAIL_MODULE_LOCAL int GetInterface(uint16_t major, const BML_ModInterface **out) noexcept {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = nullptr;
    if (major != BML_MOD_INTERFACE_MAJOR)
        return BML_ERROR_VERSION_MISMATCH;
    return BML::Detail::Guard([&] {
        // Function-local initialization retries after exceptions. Metadata views
        // are wired only after their owning strings have reached final storage.
        const DefinitionStorage &metadata = InterfaceBinding<T, Factory>::Metadata();
        static constexpr BML_ModCallbacks callbacks = Export<T>::Callbacks();
        static const BML_ModInterface table{
            BML_IFACE_HEADER(BML_ModInterface, BML_MOD_INTERFACE_ID, 1, 0), &metadata.Record,
            &callbacks, &InterfaceBinding<T, Factory>::Create, &Export<T>::Destroy};
        *out = &table;
        return BML_OK;
    });
}

} // namespace Detail

} // namespace BML::Mod

// Accept an inline Definition initializer or an existing no-argument factory.
// Both are evaluated lazily inside the exception-safe C entry, never at DLL load.
#define BML_DEFINE_MOD(Type, ...)                                                                  \
    BML_MOD_ENTRY(int) BML_GetModInterface(uint16_t major, const BML_ModInterface **out) {         \
        return ::BML::Mod::Detail::GetInterface<Type, []() -> ::BML::Mod::Definition {             \
            return ::BML::Mod::Detail::ResolveDefinition(__VA_ARGS__);                             \
        }>(major, out);                                                                            \
    }

// The common authoring surface is self-contained. Engine and ImGui remain opt-in.
#include "BML/Config.hpp"
#include "BML/Input.hpp"
#include "BML/Timer.hpp"
#include "BML/Command.hpp"
#endif // BML_MOD_HPP
