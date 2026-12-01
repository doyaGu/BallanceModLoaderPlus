#ifndef BML_EVENTS_HPP
#define BML_EVENTS_HPP

#include "BML/Context.hpp"
#include "BML/Detail/ModRuntime.hpp"
#include "BML/Types.hpp"

#include <cstdint>
#include <functional>
#include <new>
#include <type_traits>
#include <utility>

namespace BML::Events {

class BML_DETAIL_MODULE_LOCAL Handle final {
public:
    Handle() noexcept = default;

    [[nodiscard]] bool IsValid() const noexcept {
        if (m_Ticket.ListenerId == 0 || m_Ticket.SlotGeneration == 0)
            return false;
        const int status = Mod::Detail::ModSlotMap::Instance().WithGameThreadSlot(
            m_Ticket.SlotHandle, m_Ticket.SlotGeneration,
            [&](Mod::Detail::ModSlotBase &slot) noexcept -> int {
                return slot.Events.HasListener(m_Ticket) ? BML_OK : BML_ERROR_INVALID_HANDLE;
            });
        return status == BML_OK;
    }

    [[nodiscard]] Result<void> Cancel() noexcept {
        if (m_Ticket.ListenerId == 0 || m_Ticket.SlotGeneration == 0)
            return Result<void>::Failure(BML_ERROR_INVALID_HANDLE);
        const int status = Mod::Detail::ModSlotMap::Instance().WithGameThreadSlot(
            m_Ticket.SlotHandle, m_Ticket.SlotGeneration,
            [&](Mod::Detail::ModSlotBase &slot) noexcept -> int {
                return slot.Events.Cancel(m_Ticket) ? BML_OK : BML_ERROR_INVALID_HANDLE;
            });
        return BML::Detail::ToResult(status);
    }

private:
    friend class View;

    explicit Handle(Mod::Detail::EventTicket ticket) noexcept : m_Ticket(ticket) {}

    Mod::Detail::EventTicket m_Ticket{};
};

class BML_DETAIL_MODULE_LOCAL View final {
public:
    explicit View(const Mod::Context &context) noexcept : m_Context(context) {}

    template <class Fn>
    [[nodiscard]] Result<Handle> On(BML::GameEvent event, Fn &&fn) const try {
        const uint32_t eventId = static_cast<uint32_t>(event);
        if (eventId >= BML::GameEventCount)
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        auto wrapped = WrapGameCallback(std::forward<Fn>(fn));
        return SubscribeImpl(Mod::Detail::EventChannelTag::GameEvent, eventId,
                             [&](Mod::Detail::ModSlotBase &slot) {
                                 return slot.Events.AddGameEvent(eventId, std::move(wrapped));
                             });
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnAnyGameEvent(Fn &&fn) const try {
        auto wrapped = WrapAnyGameCallback(std::forward<Fn>(fn));
        return SubscribeImpl(Mod::Detail::EventChannelTag::AnyGameEvent, 0,
                             [&](Mod::Detail::ModSlotBase &slot) {
                                 return slot.Events.AddAnyGameEvent(std::move(wrapped));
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
        auto wrapped = WrapPayloadCallback<Mod::CheatEvent>(std::forward<Fn>(fn));
        return SubscribeImpl(Mod::Detail::EventChannelTag::CheatChanged, 0,
                             [&](Mod::Detail::ModSlotBase &slot) {
                                 return slot.Events.AddCheatChanged(std::move(wrapped));
                             });
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnLoadObject(Fn &&fn) const try {
        auto wrapped = WrapPayloadCallback<Mod::LoadObjectEvent>(std::forward<Fn>(fn));
        return SubscribeImpl(Mod::Detail::EventChannelTag::LoadObject, 0,
                             [&](Mod::Detail::ModSlotBase &slot) {
                                 return slot.Events.AddLoadObject(std::move(wrapped));
                             });
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnLoadScript(Fn &&fn) const try {
        auto wrapped = WrapPayloadCallback<Mod::LoadScriptEvent>(std::forward<Fn>(fn));
        return SubscribeImpl(Mod::Detail::EventChannelTag::LoadScript, 0,
                             [&](Mod::Detail::ModSlotBase &slot) {
                                 return slot.Events.AddLoadScript(std::move(wrapped));
                             });
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnCommand(Fn &&fn) const try {
        auto wrapped = WrapPayloadCallback<Mod::CommandEvent>(std::forward<Fn>(fn));
        return SubscribeImpl(Mod::Detail::EventChannelTag::Command, 0,
                             [&](Mod::Detail::ModSlotBase &slot) {
                                 return slot.Events.AddCommand(std::move(wrapped));
                             });
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnPreCommand(Fn &&fn) const try {
        auto inner = WrapPayloadCallback<Mod::CommandEvent>(std::forward<Fn>(fn));
        auto filtered = [inner = std::move(inner)](const Mod::Context &ctx,
                                                   const Mod::CommandEvent &ev) {
            if (ev.Phase == BML_COMMAND_EVENT_PRE)
                inner(ctx, ev);
        };
        return SubscribeImpl(Mod::Detail::EventChannelTag::Command, 0,
                             [&](Mod::Detail::ModSlotBase &slot) {
                                 return slot.Events.AddCommand(std::move(filtered));
                             });
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnPostCommand(Fn &&fn) const try {
        auto inner = WrapPayloadCallback<Mod::CommandEvent>(std::forward<Fn>(fn));
        auto filtered = [inner = std::move(inner)](const Mod::Context &ctx,
                                                   const Mod::CommandEvent &ev) {
            if (ev.Phase == BML_COMMAND_EVENT_POST)
                inner(ctx, ev);
        };
        return SubscribeImpl(Mod::Detail::EventChannelTag::Command, 0,
                             [&](Mod::Detail::ModSlotBase &slot) {
                                 return slot.Events.AddCommand(std::move(filtered));
                             });
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnConfigChanged(Fn &&fn) const try {
        auto wrapped = WrapPayloadCallback<Mod::ConfigEvent>(std::forward<Fn>(fn));
        return SubscribeImpl(Mod::Detail::EventChannelTag::ConfigChanged, 0,
                             [&](Mod::Detail::ModSlotBase &slot) {
                                 return slot.Events.AddConfigChanged(std::move(wrapped));
                             });
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnPhysicalize(Fn &&fn) const try {
        auto wrapped = WrapPayloadCallback<Mod::PhysicalizeEvent>(std::forward<Fn>(fn));
        return SubscribeImpl(Mod::Detail::EventChannelTag::Physicalize, 0,
                             [&](Mod::Detail::ModSlotBase &slot) {
                                 return slot.Events.AddPhysicalize(std::move(wrapped));
                             });
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> OnUnphysicalize(Fn &&fn) const try {
        auto wrapped = WrapPayloadCallback<Mod::ObjectEvent>(std::forward<Fn>(fn));
        return SubscribeImpl(Mod::Detail::EventChannelTag::Unphysicalize, 0,
                             [&](Mod::Detail::ModSlotBase &slot) {
                                 return slot.Events.AddUnphysicalize(std::move(wrapped));
                             });
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

private:
    template <class Fn>
    static std::function<void(const Mod::Context &)> WrapGameCallback(Fn &&fn) {
        using Decayed = std::decay_t<Fn>;
        if constexpr (std::is_invocable_v<Decayed &, const Mod::Context &>) {
            return std::function<void(const Mod::Context &)>(std::forward<Fn>(fn));
        } else {
            static_assert(std::is_invocable_v<Decayed &>,
                          "Game event callback must take () or (const BML::Context &)");
            return [cb = std::forward<Fn>(fn)](const Mod::Context &) mutable {
                std::invoke(cb);
            };
        }
    }

    template <class Fn>
    static std::function<void(const Mod::Context &, BML::GameEvent)> WrapAnyGameCallback(Fn &&fn) {
        using Decayed = std::decay_t<Fn>;
        if constexpr (std::is_invocable_v<Decayed &, const Mod::Context &, BML::GameEvent>) {
            return std::function<void(const Mod::Context &, BML::GameEvent)>(std::forward<Fn>(fn));
        } else {
            static_assert(std::is_invocable_v<Decayed &, BML::GameEvent>,
                          "AnyGameEvent callback must take (const BML::Context &, BML::GameEvent) "
                          "or (BML::GameEvent)");
            return [cb = std::forward<Fn>(fn)](const Mod::Context &, BML::GameEvent ev) mutable {
                std::invoke(cb, ev);
            };
        }
    }

    template <class Event, class Fn>
    static std::function<void(const Mod::Context &, const Event &)> WrapPayloadCallback(Fn &&fn) {
        using Decayed = std::decay_t<Fn>;
        if constexpr (std::is_invocable_v<Decayed &, const Mod::Context &, const Event &>) {
            return std::function<void(const Mod::Context &, const Event &)>(std::forward<Fn>(fn));
        } else {
            static_assert(std::is_invocable_v<Decayed &, const Event &>,
                          "Structured event callback must take (const BML::Context &, const Event &) "
                          "or (const Event &)");
            return [cb = std::forward<Fn>(fn)](const Mod::Context &, const Event &ev) mutable {
                std::invoke(cb, ev);
            };
        }
    }

    template <class AddFn>
    [[nodiscard]] Result<Handle> SubscribeImpl(Mod::Detail::EventChannelTag channel,
                                               uint32_t eventIndex, AddFn &&addFn) const {
        const uint64_t expectedGen = Mod::Detail::ContextAccess::SlotGeneration(m_Context);
        Mod::Detail::EventTicket ticket{};
        const int status = Mod::Detail::ModSlotMap::Instance().WithGameThreadSlot(
            m_Context.Handle(), expectedGen, [&](Mod::Detail::ModSlotBase &slot) -> int {
                if (slot.State == Mod::Detail::SlotState::Retiring ||
                    slot.State == Mod::Detail::SlotState::Retired || slot.Owned.IsFrozen())
                    return BML_ERROR_FROZEN;
                const uint64_t listenerId = addFn(slot);
                if (listenerId == 0)
                    return BML_ERROR_INVALID_PARAMETER;
                ticket = {slot.Handle, slot.Generation, channel, eventIndex, listenerId};
                return BML_OK;
            });
        return status == BML_OK ? Result<Handle>::Success(Handle(ticket))
                                : Result<Handle>::Failure(status);
    }

    Mod::Context m_Context;
};

} // namespace BML::Events

namespace BML {
using EventHandle = Events::Handle;
} // namespace BML

inline BML::Events::View BML::Mod::Context::Events() const noexcept {
    return BML::Events::View(*this);
}

#endif // BML_EVENTS_HPP
