#ifndef BML_EVENTS_HPP
#define BML_EVENTS_HPP

#include "BML/Bui.hpp"
#include "BML/Context.hpp"
#include "BML/Detail/ModRuntime.hpp"
#include "BML/Events.h"
#include "BML/Types.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace BML::Events {

namespace Detail {

using Callback = std::function<void(const BML::Context &, const void *)>;

inline const BML_EventInterface *Api() noexcept {
    return BML::Detail::Bind<BML_EventInterface>(
        BML_EVENT_INTERFACE_ID, BML_EVENT_INTERFACE_MAJOR, BML_EVENT_INTERFACE_1_0_SIZE,
        +[](const BML_EventInterface *table) {
            return BML_IFACE_HAS(table, BML_EventInterface, SubscribeGame) &&
                   BML_IFACE_HAS(table, BML_EventInterface, SubscribeCheat) &&
                   BML_IFACE_HAS(table, BML_EventInterface, SubscribeLoadObject) &&
                   BML_IFACE_HAS(table, BML_EventInterface, SubscribeLoadScript) &&
                   BML_IFACE_HAS(table, BML_EventInterface, SubscribeCommand) &&
                   BML_IFACE_HAS(table, BML_EventInterface, SubscribeConfig) &&
                   BML_IFACE_HAS(table, BML_EventInterface, SubscribePhysicalize) &&
                   BML_IFACE_HAS(table, BML_EventInterface, SubscribeUnphysicalize) &&
                   BML_IFACE_HAS(table, BML_EventInterface, Unsubscribe);
        });
}

struct BML_DETAIL_MODULE_LOCAL EventControlState {
    Callback Fn;
    const BML_EventInterface *Api = nullptr;
    BML_ModContextHandle ContextHandle = 0;
    uint64_t SlotGeneration = 0;
    BML_EventHandle HostHandle = BML_EVENT_INVALID_HANDLE;
};

struct BML_DETAIL_MODULE_LOCAL CancelEventHost {
    int operator()(const EventControlState &state) const noexcept {
        if (!state.Api || state.HostHandle == BML_EVENT_INVALID_HANDLE)
            return BML_ERROR_INVALID_HANDLE;
        return state.Api->Unsubscribe(state.ContextHandle, state.HostHandle);
    }
};

using EventControl = Mod::Detail::HostRegistrationControl<EventControlState, CancelEventHost>;

BML_DETAIL_MODULE_LOCAL inline int InvokeEventImpl(void *userData,
                                                   BML_ModContextHandle contextHandle,
                                                   const void *payload) noexcept {
    if (!userData || !payload)
        return BML_ERROR_INVALID_PARAMETER;
    auto control = static_cast<EventControl *>(userData)->weak_from_this().lock();
    EventControl::CallbackScope scope(control);
    if (!scope.Entered())
        return BML_OK;
    return Mod::Detail::GuardCallback(contextHandle, [&] {
        const BML::Context ctx =
            Mod::Detail::ContextAccess::Make(contextHandle, control->StateRef().SlotGeneration);
        control->StateRef().Fn(ctx, payload);
        return BML_OK;
    });
}

BML_DETAIL_MODULE_LOCAL inline int BML_CDECL InvokeGame(void *userData,
                                                        BML_ModContextHandle contextHandle,
                                                        const BML_GameEventPayload *record) noexcept {
    if (!record || record->StructSize < BML_GAME_EVENT_PAYLOAD_1_0_SIZE)
        return BML_ERROR_INVALID_PARAMETER;
    const BML::GameEvent event = static_cast<BML::GameEvent>(record->Event);
    return InvokeEventImpl(userData, contextHandle, &event);
}

BML_DETAIL_MODULE_LOCAL inline int BML_CDECL InvokeCheat(void *userData,
                                                         BML_ModContextHandle contextHandle,
                                                         const BML_CheatEvent *record) noexcept {
    if (!record || record->StructSize < BML_CHEAT_EVENT_1_0_SIZE)
        return BML_ERROR_INVALID_PARAMETER;
    const Mod::CheatEvent event{record->Enabled != 0};
    return InvokeEventImpl(userData, contextHandle, &event);
}

BML_DETAIL_MODULE_LOCAL inline int BML_CDECL InvokeLoadObject(
    void *userData, BML_ModContextHandle contextHandle,
    const BML_LoadObjectEvent *record) noexcept {
    if (!record || record->StructSize < BML_LOAD_OBJECT_EVENT_1_0_SIZE)
        return BML_ERROR_INVALID_PARAMETER;
    const Mod::LoadObjectEvent event{Mod::Detail::Text(record->Filename),
                                     record->IsMap != 0,
                                     Mod::Detail::Text(record->MasterName),
                                     record->FilterClass,
                                     record->AddToScene != 0,
                                     record->ReuseMeshes != 0,
                                     record->ReuseMaterials != 0,
                                     record->Dynamic != 0,
                                     {record->Objects, record->ObjectCount},
                                     record->MasterObject};
    return InvokeEventImpl(userData, contextHandle, &event);
}

BML_DETAIL_MODULE_LOCAL inline int BML_CDECL InvokeLoadScript(
    void *userData, BML_ModContextHandle contextHandle,
    const BML_LoadScriptEvent *record) noexcept {
    if (!record || record->StructSize < BML_LOAD_SCRIPT_EVENT_1_0_SIZE)
        return BML_ERROR_INVALID_PARAMETER;
    const Mod::LoadScriptEvent event{Mod::Detail::Text(record->Filename), record->Script};
    return InvokeEventImpl(userData, contextHandle, &event);
}

BML_DETAIL_MODULE_LOCAL inline int BML_CDECL InvokeCommand(
    void *userData, BML_ModContextHandle contextHandle, const BML_CommandEvent *record) noexcept {
    if (!record || record->StructSize < BML_COMMAND_EVENT_1_0_SIZE)
        return BML_ERROR_INVALID_PARAMETER;
    const Mod::CommandEvent event{static_cast<Mod::CommandEventPhase>(record->Phase),
                                  Mod::Detail::Text(record->Name),
                                  Mod::Detail::Text(record->InvokedAs),
                                  {record->Arguments, record->ArgumentCount},
                                  record->Cheat != 0};
    return InvokeEventImpl(userData, contextHandle, &event);
}

BML_DETAIL_MODULE_LOCAL inline int BML_CDECL InvokeConfig(void *userData,
                                                          BML_ModContextHandle contextHandle,
                                                          const BML_ConfigEvent *record) noexcept {
    if (!record || record->StructSize < BML_CONFIG_EVENT_1_0_SIZE)
        return BML_ERROR_INVALID_PARAMETER;
    const Mod::ConfigEvent event{record->Mod,
                                 Mod::Detail::Text(record->ModId),
                                 Mod::Detail::Text(record->Category),
                                 Mod::Detail::Text(record->Key),
                                 record->Type,
                                 record->Property};
    return InvokeEventImpl(userData, contextHandle, &event);
}

BML_DETAIL_MODULE_LOCAL inline int BML_CDECL InvokePhysicalize(
    void *userData, BML_ModContextHandle contextHandle,
    const BML_PhysicalizeEvent *record) noexcept {
    if (!record || record->StructSize < BML_PHYSICALIZE_EVENT_1_0_SIZE)
        return BML_ERROR_INVALID_PARAMETER;
    const Mod::PhysicalizeEvent event{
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
    return InvokeEventImpl(userData, contextHandle, &event);
}

BML_DETAIL_MODULE_LOCAL inline int BML_CDECL InvokeUnphysicalize(
    void *userData, BML_ModContextHandle contextHandle, const BML_ObjectEvent *record) noexcept {
    if (!record || record->StructSize < BML_OBJECT_EVENT_1_0_SIZE)
        return BML_ERROR_INVALID_PARAMETER;
    const Mod::ObjectEvent event{record->Object};
    return InvokeEventImpl(userData, contextHandle, &event);
}

BML_DETAIL_MODULE_LOCAL inline int BML_CDECL InvokeGUI(
    void *userData, BML_ModContextHandle contextHandle, const BML_GUIEvent *record) noexcept {
    if (!userData || !record || record->StructSize < BML_GUI_EVENT_1_0_SIZE)
        return BML_ERROR_INVALID_PARAMETER;
    auto control = static_cast<EventControl *>(userData)->weak_from_this().lock();
    EventControl::CallbackScope scope(control);
    if (!scope.Entered())
        return BML_OK;
    return Mod::Detail::GuardCallback(contextHandle, [&] {
        const BML::Context ctx =
            Mod::Detail::ContextAccess::Make(contextHandle, control->StateRef().SlotGeneration);
        BML::Bui::Detail::FrameAccess::ScopedFrame scopedFrame(
            ctx, record->Frame, record->FrameSequence, record->ViewportPos, record->ViewportSize,
            record->WantCaptureMouse != 0, record->WantCaptureKeyboard != 0);
        control->StateRef().Fn(ctx, &scopedFrame.Get());
        return BML_OK;
    });
}

BML_DETAIL_MODULE_LOCAL inline void BML_CDECL ReleaseEvent(void *userData) noexcept {
    if (userData)
        static_cast<EventControl *>(userData)->OnHostRelease();
}

} // namespace Detail

class View;

// Copyable weak handle to a ModSlot-managed host event subscription. Active
// subscriptions are unsubscribed and drained automatically when the Mod unloads.
class BML_DETAIL_MODULE_LOCAL Handle final {
public:
    Handle() noexcept = default;

    [[nodiscard]] bool IsValid() const noexcept {
        std::shared_ptr<Detail::EventControl> control;
        return m_Ticket.WithControl(control) == BML_OK && control->IsActive();
    }

    [[nodiscard]] BML_EventHandle NativeHandle() const noexcept {
        std::shared_ptr<Detail::EventControl> control;
        if (m_Ticket.WithControl(control) != BML_OK || !control->IsActive())
            return BML_EVENT_INVALID_HANDLE;
        return control->InspectState(
            [](const Detail::EventControlState &s) { return s.HostHandle; });
    }

    [[nodiscard]] Result<void> Cancel() noexcept {
        std::shared_ptr<Detail::EventControl> control;
        const int check = m_Ticket.WithControl(control);
        if (check != BML_OK) {
            if (check == BML_ERROR_INVALID_HANDLE)
                m_Ticket.Clear();
            return BML::Detail::ToResult(check);
        }
        const int code = control->CancelFromHandle();
        if (code == BML_OK || code == BML_ERROR_INVALID_HANDLE)
            m_Ticket.Clear();
        return BML::Detail::ToResult(code);
    }

private:
    friend class View;

    explicit Handle(Mod::Detail::RegistrationTicket ticket) noexcept : m_Ticket(ticket) {}

    Mod::Detail::RegistrationTicket m_Ticket;
};

class BML_DETAIL_MODULE_LOCAL View final {
public:
    explicit View(const BML::Context &context) noexcept : m_Context(context) {}

    template <class Fn>
    [[nodiscard]] Result<Handle> On(BML::GameEvent event, Fn &&fn) const try {
        const uint32_t eventId = static_cast<uint32_t>(event);
        if (eventId >= BML::GameEventCount || !IsNonNullCallable(fn))
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        return SubscribeImpl(
            WrapGameCallback(std::forward<Fn>(fn)),
            [eventId](const BML_EventInterface *api, BML_ModContextHandle ctx, void *userData,
                      BML_EventReleaseCallback release, BML_EventHandle *outHandle) {
                const BML_GameEventSubscription sub{sizeof(BML_GameEventSubscription), eventId,
                                                    &Detail::InvokeGame, userData, release};
                return api->SubscribeGame(ctx, &sub, outHandle);
            });
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnAnyGameEvent(Fn &&fn) const try {
        if (!IsNonNullCallable(fn))
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        return SubscribeImpl(
            WrapAnyGameCallback(std::forward<Fn>(fn)),
            [](const BML_EventInterface *api, BML_ModContextHandle ctx, void *userData,
               BML_EventReleaseCallback release, BML_EventHandle *outHandle) {
                const BML_GameEventSubscription sub{sizeof(BML_GameEventSubscription),
                                                    BML_GAME_EVENT_ANY, &Detail::InvokeGame,
                                                    userData, release};
                return api->SubscribeGame(ctx, &sub, outHandle);
            });
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn> [[nodiscard]] Result<Handle> OnPreStartMenu(Fn &&fn) const { return On(BML::GameEvent::PreStartMenu, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnPostStartMenu(Fn &&fn) const { return On(BML::GameEvent::PostStartMenu, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnExitGame(Fn &&fn) const { return On(BML::GameEvent::ExitGame, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnPreLoadLevel(Fn &&fn) const { return On(BML::GameEvent::PreLoadLevel, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnPostLoadLevel(Fn &&fn) const { return On(BML::GameEvent::PostLoadLevel, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnStartLevel(Fn &&fn) const { return On(BML::GameEvent::StartLevel, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnPreResetLevel(Fn &&fn) const { return On(BML::GameEvent::PreResetLevel, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnPostResetLevel(Fn &&fn) const { return On(BML::GameEvent::PostResetLevel, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnPauseLevel(Fn &&fn) const { return On(BML::GameEvent::PauseLevel, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnUnpauseLevel(Fn &&fn) const { return On(BML::GameEvent::UnpauseLevel, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnPreExitLevel(Fn &&fn) const { return On(BML::GameEvent::PreExitLevel, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnPostExitLevel(Fn &&fn) const { return On(BML::GameEvent::PostExitLevel, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnPreNextLevel(Fn &&fn) const { return On(BML::GameEvent::PreNextLevel, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnPostNextLevel(Fn &&fn) const { return On(BML::GameEvent::PostNextLevel, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnDead(Fn &&fn) const { return On(BML::GameEvent::Dead, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnPreEndLevel(Fn &&fn) const { return On(BML::GameEvent::PreEndLevel, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnPostEndLevel(Fn &&fn) const { return On(BML::GameEvent::PostEndLevel, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnCounterActive(Fn &&fn) const { return On(BML::GameEvent::CounterActive, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnCounterInactive(Fn &&fn) const { return On(BML::GameEvent::CounterInactive, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnBallNavActive(Fn &&fn) const { return On(BML::GameEvent::BallNavActive, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnBallNavInactive(Fn &&fn) const { return On(BML::GameEvent::BallNavInactive, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnCamNavActive(Fn &&fn) const { return On(BML::GameEvent::CamNavActive, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnCamNavInactive(Fn &&fn) const { return On(BML::GameEvent::CamNavInactive, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnBallOff(Fn &&fn) const { return On(BML::GameEvent::BallOff, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnPreCheckpointReached(Fn &&fn) const { return On(BML::GameEvent::PreCheckpointReached, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnPostCheckpointReached(Fn &&fn) const { return On(BML::GameEvent::PostCheckpointReached, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnLevelFinish(Fn &&fn) const { return On(BML::GameEvent::LevelFinish, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnGameOver(Fn &&fn) const { return On(BML::GameEvent::GameOver, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnExtraPoint(Fn &&fn) const { return On(BML::GameEvent::ExtraPoint, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnPreSubLife(Fn &&fn) const { return On(BML::GameEvent::PreSubLife, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnPostSubLife(Fn &&fn) const { return On(BML::GameEvent::PostSubLife, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnPreLifeUp(Fn &&fn) const { return On(BML::GameEvent::PreLifeUp, std::forward<Fn>(fn)); }
    template <class Fn> [[nodiscard]] Result<Handle> OnPostLifeUp(Fn &&fn) const { return On(BML::GameEvent::PostLifeUp, std::forward<Fn>(fn)); }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnCheatChanged(Fn &&fn) const try {
        if (!IsNonNullCallable(fn))
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        return SubscribeImpl(
            WrapPayloadCallback<Mod::CheatEvent>(std::forward<Fn>(fn)),
            [](const BML_EventInterface *api, BML_ModContextHandle ctx, void *userData,
               BML_EventReleaseCallback release, BML_EventHandle *outHandle) {
                const BML_CheatEventSubscription sub{sizeof(BML_CheatEventSubscription),
                                                     &Detail::InvokeCheat, userData, release};
                return api->SubscribeCheat(ctx, &sub, outHandle);
            });
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnLoadObject(Fn &&fn) const try {
        if (!IsNonNullCallable(fn))
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        return SubscribeImpl(
            WrapPayloadCallback<Mod::LoadObjectEvent>(std::forward<Fn>(fn)),
            [](const BML_EventInterface *api, BML_ModContextHandle ctx, void *userData,
               BML_EventReleaseCallback release, BML_EventHandle *outHandle) {
                const BML_LoadObjectEventSubscription sub{sizeof(BML_LoadObjectEventSubscription),
                                                          &Detail::InvokeLoadObject, userData,
                                                          release};
                return api->SubscribeLoadObject(ctx, &sub, outHandle);
            });
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnLoadScript(Fn &&fn) const try {
        if (!IsNonNullCallable(fn))
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        return SubscribeImpl(
            WrapPayloadCallback<Mod::LoadScriptEvent>(std::forward<Fn>(fn)),
            [](const BML_EventInterface *api, BML_ModContextHandle ctx, void *userData,
               BML_EventReleaseCallback release, BML_EventHandle *outHandle) {
                const BML_LoadScriptEventSubscription sub{sizeof(BML_LoadScriptEventSubscription),
                                                          &Detail::InvokeLoadScript, userData,
                                                          release};
                return api->SubscribeLoadScript(ctx, &sub, outHandle);
            });
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnCommand(Fn &&fn) const try {
        return SubscribeCommandPhase(BML_COMMAND_EVENT_PHASE_ANY, std::forward<Fn>(fn));
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnPreCommand(Fn &&fn) const try {
        return SubscribeCommandPhase(BML_COMMAND_EVENT_PRE, std::forward<Fn>(fn));
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnPostCommand(Fn &&fn) const try {
        return SubscribeCommandPhase(BML_COMMAND_EVENT_POST, std::forward<Fn>(fn));
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnConfigChanged(Fn &&fn) const try {
        return OnConfigChanged(std::string_view{}, std::string_view{}, std::forward<Fn>(fn));
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnConfigChanged(std::string_view category, std::string_view key,
                                                 Fn &&fn) const try {
        if (!IsNonNullCallable(fn) || !BML::Detail::IsText(category) || !BML::Detail::IsText(key))
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        const std::string catOwned(category);
        const std::string keyOwned(key);
        return SubscribeImpl(
            WrapPayloadCallback<Mod::ConfigEvent>(std::forward<Fn>(fn)),
            [&catOwned, &keyOwned](const BML_EventInterface *api, BML_ModContextHandle ctx,
                                   void *userData, BML_EventReleaseCallback release,
                                   BML_EventHandle *outHandle) {
                const BML_ConfigEventSubscription sub{
                    sizeof(BML_ConfigEventSubscription),
                    catOwned.empty() ? nullptr : catOwned.c_str(),
                    keyOwned.empty() ? nullptr : keyOwned.c_str(),
                    &Detail::InvokeConfig,
                    userData,
                    release};
                return api->SubscribeConfig(ctx, &sub, outHandle);
            });
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnPhysicalize(Fn &&fn) const try {
        if (!IsNonNullCallable(fn))
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        return SubscribeImpl(
            WrapPayloadCallback<Mod::PhysicalizeEvent>(std::forward<Fn>(fn)),
            [](const BML_EventInterface *api, BML_ModContextHandle ctx, void *userData,
               BML_EventReleaseCallback release, BML_EventHandle *outHandle) {
                const BML_PhysicalizeEventSubscription sub{sizeof(BML_PhysicalizeEventSubscription),
                                                           &Detail::InvokePhysicalize, userData,
                                                           release};
                return api->SubscribePhysicalize(ctx, &sub, outHandle);
            });
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnUnphysicalize(Fn &&fn) const try {
        if (!IsNonNullCallable(fn))
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        return SubscribeImpl(
            WrapPayloadCallback<Mod::ObjectEvent>(std::forward<Fn>(fn)),
            [](const BML_EventInterface *api, BML_ModContextHandle ctx, void *userData,
               BML_EventReleaseCallback release, BML_EventHandle *outHandle) {
                const BML_ObjectEventSubscription sub{sizeof(BML_ObjectEventSubscription),
                                                      &Detail::InvokeUnphysicalize, userData,
                                                      release};
                return api->SubscribeUnphysicalize(ctx, &sub, outHandle);
            });
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnGUI(Fn &&fn) const try {
        if (!IsNonNullCallable(fn))
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        return SubscribeImpl(
            WrapGUICallback(std::forward<Fn>(fn)),
            [](const BML_EventInterface *api, BML_ModContextHandle ctx, void *userData,
               BML_EventReleaseCallback release, BML_EventHandle *outHandle) {
                if (!BML_IFACE_HAS(api, BML_EventInterface, SubscribeGUI))
                    return BML_ERROR_UNAVAILABLE;
                const BML_GUIEventSubscription sub{sizeof(BML_GUIEventSubscription),
                                                   &Detail::InvokeGUI, userData, release};
                return api->SubscribeGUI(ctx, &sub, outHandle);
            });
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

private:
    template <class Fn> static bool IsNonNullCallable(const Fn &fn) noexcept {
        if constexpr (requires { static_cast<bool>(fn); }) {
            return static_cast<bool>(fn);
        } else {
            return true;
        }
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> SubscribeCommandPhase(uint32_t phase, Fn &&fn) const {
        if (!IsNonNullCallable(fn))
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        return SubscribeImpl(
            WrapPayloadCallback<Mod::CommandEvent>(std::forward<Fn>(fn)),
            [phase](const BML_EventInterface *api, BML_ModContextHandle ctx, void *userData,
                    BML_EventReleaseCallback release, BML_EventHandle *outHandle) {
                const BML_CommandEventSubscription sub{sizeof(BML_CommandEventSubscription), phase,
                                                       &Detail::InvokeCommand, userData, release};
                return api->SubscribeCommand(ctx, &sub, outHandle);
            });
    }

    template <class Fn> static Detail::Callback WrapGameCallback(Fn &&fn) {
        using Decayed = std::decay_t<Fn>;
        if constexpr (std::is_invocable_v<Decayed &, const BML::Context &>) {
            return [cb = std::forward<Fn>(fn)](const BML::Context &ctx, const void *) mutable {
                std::invoke(cb, ctx);
            };
        } else {
            static_assert(std::is_invocable_v<Decayed &>,
                          "Game event callback must take () or (const BML::Context &)");
            return [cb = std::forward<Fn>(fn)](const BML::Context &, const void *) mutable {
                std::invoke(cb);
            };
        }
    }

    template <class Fn> static Detail::Callback WrapAnyGameCallback(Fn &&fn) {
        using Decayed = std::decay_t<Fn>;
        if constexpr (std::is_invocable_v<Decayed &, const BML::Context &, BML::GameEvent>) {
            return [cb = std::forward<Fn>(fn)](const BML::Context &ctx, const void *raw) mutable {
                std::invoke(cb, ctx, *static_cast<const BML::GameEvent *>(raw));
            };
        } else {
            static_assert(std::is_invocable_v<Decayed &, BML::GameEvent>,
                          "AnyGameEvent callback must take (const BML::Context &, BML::GameEvent) "
                          "or (BML::GameEvent)");
            return [cb = std::forward<Fn>(fn)](const BML::Context &, const void *raw) mutable {
                std::invoke(cb, *static_cast<const BML::GameEvent *>(raw));
            };
        }
    }

    template <class Event, class Fn> static Detail::Callback WrapPayloadCallback(Fn &&fn) {
        using Decayed = std::decay_t<Fn>;
        if constexpr (std::is_invocable_v<Decayed &, const BML::Context &, const Event &>) {
            return [cb = std::forward<Fn>(fn)](const BML::Context &ctx, const void *raw) mutable {
                std::invoke(cb, ctx, *static_cast<const Event *>(raw));
            };
        } else {
            static_assert(std::is_invocable_v<Decayed &, const Event &>,
                          "Structured event callback must take (const BML::Context &, const Event &) "
                          "or (const Event &)");
            return [cb = std::forward<Fn>(fn)](const BML::Context &, const void *raw) mutable {
                std::invoke(cb, *static_cast<const Event *>(raw));
            };
        }
    }

    template <class Fn> static Detail::Callback WrapGUICallback(Fn &&fn) {
        using Decayed = std::decay_t<Fn>;
        if constexpr (std::is_invocable_v<Decayed &, const BML::Context &, BML::Bui::Frame &>) {
            return [cb = std::forward<Fn>(fn)](const BML::Context &ctx, const void *raw) mutable {
                std::invoke(cb, ctx, *const_cast<BML::Bui::Frame *>(
                                         static_cast<const BML::Bui::Frame *>(raw)));
            };
        } else if constexpr (std::is_invocable_v<Decayed &, BML::Bui::Frame &>) {
            return [cb = std::forward<Fn>(fn)](const BML::Context &, const void *raw) mutable {
                std::invoke(cb, *const_cast<BML::Bui::Frame *>(
                                    static_cast<const BML::Bui::Frame *>(raw)));
            };
        } else if constexpr (std::is_invocable_v<Decayed &, const BML::Context &>) {
            return [cb = std::forward<Fn>(fn)](const BML::Context &ctx, const void *) mutable {
                std::invoke(cb, ctx);
            };
        } else {
            static_assert(std::is_invocable_v<Decayed &>,
                          "OnGUI callback must take (), (const BML::Context &), "
                          "(BML::Bui::Frame &), or (const BML::Context &, BML::Bui::Frame &)");
            return [cb = std::forward<Fn>(fn)](const BML::Context &, const void *) mutable {
                std::invoke(cb);
            };
        }
    }

    template <class SubscribeHostFn>
    [[nodiscard]] Result<Handle> SubscribeImpl(Detail::Callback callback,
                                               SubscribeHostFn &&subscribeHost) const {
        if (!callback)
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        const BML_EventInterface *api = Detail::Api();
        if (!api)
            return Result<Handle>::Failure(BML_ERROR_UNAVAILABLE);

        const uint64_t slotGen = Mod::Detail::ContextAccess::SlotGeneration(m_Context);
        Mod::Detail::RegistrationTicket ticket{};
        const int code = Mod::Detail::ModSlotMap::Instance().WithGameThreadSlot(
            m_Context.Handle(), slotGen, [&](Mod::Detail::ModSlotBase &slot) -> int {
                if (slot.State == Mod::Detail::SlotState::Retiring ||
                    slot.State == Mod::Detail::SlotState::Retired || slot.Owned.IsFrozen()) {
                    return BML_ERROR_FROZEN;
                }
                Detail::EventControlState initialState{
                    std::move(callback), api, m_Context.Handle(), slotGen,
                    BML_EVENT_INVALID_HANDLE};
                auto control = std::make_shared<Detail::EventControl>(std::move(initialState),
                                                                      Detail::CancelEventHost{});
                uint64_t regId = 0;
                uint64_t regGen = 0;
                const int reserveStatus = slot.Owned.Reserve(control, regId, regGen);
                if (reserveStatus != BML_OK)
                    return reserveStatus;
                control->BindReservation(&slot.Owned, regId);
                control->ArmSelfHostReference();

                BML_EventHandle hostHandle = BML_EVENT_INVALID_HANDLE;
                const int status = subscribeHost(api, m_Context.Handle(), control.get(),
                                                 &Detail::ReleaseEvent, &hostHandle);
                if (status != BML_OK || hostHandle == BML_EVENT_INVALID_HANDLE) {
                    if (status == BML_OK) {
                        control->MarkRejectedWithHostOwnedRelease();
                        return BML_ERROR_MALFORMED_MESSAGE;
                    }
                    control->AbortBeforeHostOwnership();
                    return status;
                }
                control->MarkHostRegistered(
                    [&](Detail::EventControlState &s) { s.HostHandle = hostHandle; });
                ticket = {m_Context.Handle(), slotGen, regId, regGen};
                return BML_OK;
            });

        return code == BML_OK ? Result<Handle>::Success(Handle(ticket))
                              : Result<Handle>::Failure(code);
    }

    BML::Context m_Context;
};

} // namespace BML::Events

namespace BML {
using EventHandle = Events::Handle;
} // namespace BML

inline BML::Events::View BML::Mod::Context::Events() const noexcept {
    return BML::Events::View(*this);
}

#endif // BML_EVENTS_HPP
