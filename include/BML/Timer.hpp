#ifndef BML_TIMER_HPP
#define BML_TIMER_HPP

#include "BML/Context.hpp"
#include "BML/Detail/ModRuntime.hpp"
#include "BML/Timer.h"
#include "BML/Types.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace BML::Timer {

// Timer scheduling and control definitions.
// Note: BML_TIMER_DEBOUNCE and BML_TIMER_THROTTLE currently return
// BML_ERROR_NOT_IMPLEMENTED in the host TimerRegistry.
struct Definition {
    std::string Name;
    uint32_t Type = BML_TIMER_ONCE;
    uint32_t TimeBase = BML_TIMER_TIMEBASE_TIME;
    bool StartPaused = false;
    int32_t Priority = 0;
    double DelayMs = 0.0;
    uint64_t DelayTicks = 0;
    uint64_t RepeatCount = 0;
};

struct Event {
    BML_TimerHandle Handle = 0;
    std::string_view Name;
    uint32_t State = 0;
    uint32_t Type = 0;
    uint32_t TimeBase = 0;
    uint64_t CompletedIterations = 0;
    int64_t RemainingIterations = 0;
    float Progress = 0.0f;
};

struct Info {
    BML_TimerHandle Handle = 0;
    std::string Name;
    uint32_t State = 0;
    uint32_t Type = 0;
    uint32_t TimeBase = 0;
    uint64_t CompletedIterations = 0;
    int64_t RemainingIterations = 0;
    float Progress = 0.0f;
};

using Callback = std::function<bool(const Mod::Context &, const Event &)>;

namespace Detail {

inline const BML_TimerInterface *Api() noexcept {
    return BML::Detail::Bind<BML_TimerInterface>(
        BML_TIMER_INTERFACE_ID, BML_TIMER_INTERFACE_MAJOR, BML_TIMER_INTERFACE_1_0_SIZE,
        +[](const BML_TimerInterface *table) {
            return BML_IFACE_HAS(table, BML_TimerInterface, Register) &&
                   BML_IFACE_HAS(table, BML_TimerInterface, Read) &&
                   BML_IFACE_HAS(table, BML_TimerInterface, Pause) &&
                   BML_IFACE_HAS(table, BML_TimerInterface, Resume) &&
                   BML_IFACE_HAS(table, BML_TimerInterface, Cancel);
        });
}

struct BML_DETAIL_MODULE_LOCAL TimerControlState {
    Callback Fn;
    const BML_TimerInterface *Api = nullptr;
    BML_ModContextHandle ContextHandle = 0;
    uint64_t SlotGeneration = 0;
    BML_TimerHandle HostHandle = 0;
};

struct BML_DETAIL_MODULE_LOCAL CancelTimerHost {
    int operator()(const TimerControlState &state) const noexcept {
        if (!state.Api || state.HostHandle == 0)
            return BML_ERROR_INVALID_HANDLE;
        return state.Api->Cancel(state.ContextHandle, state.HostHandle);
    }
};

using TimerControl = Mod::Detail::HostRegistrationControl<TimerControlState, CancelTimerHost>;

BML_DETAIL_MODULE_LOCAL inline int BML_CDECL InvokeTimer(void *userData,
                                                         BML_ModContextHandle contextHandle,
                                                         const BML_TimerEvent *record,
                                                         uint32_t *continueLoop) noexcept {
    if (!userData || !record || !continueLoop || record->StructSize < BML_TIMER_EVENT_1_0_SIZE)
        return BML_ERROR_INVALID_PARAMETER;
    auto control = static_cast<TimerControl *>(userData)->weak_from_this().lock();
    TimerControl::CallbackScope scope(control);
    if (!scope.Entered()) {
        *continueLoop = 0;
        return BML_OK;
    }
    return Mod::Detail::GuardCallback(contextHandle, [&] {
        const Mod::Context ctx =
            Mod::Detail::ContextAccess::Make(contextHandle, control->StateRef().SlotGeneration);
        const Event event{record->Handle,
                          record->Name ? record->Name : "",
                          record->State,
                          record->Type,
                          record->TimeBase,
                          record->CompletedIterations,
                          record->RemainingIterations,
                          record->Progress};
        *continueLoop = control->StateRef().Fn(ctx, event) ? 1u : 0u;
        return BML_OK;
    });
}

BML_DETAIL_MODULE_LOCAL inline void BML_CDECL ReleaseTimer(void *userData) noexcept {
    if (userData)
        static_cast<TimerControl *>(userData)->OnHostRelease();
}

} // namespace Detail

class View;

// Copyable weak handle to a ModSlot-managed timer. Uncancelled timers are cancelled
// and drained automatically when the owning Mod unloads.
class BML_DETAIL_MODULE_LOCAL Handle final {
public:
    Handle() noexcept = default;

    [[nodiscard]] bool IsValid() const noexcept {
        std::shared_ptr<Detail::TimerControl> control;
        return m_Ticket.WithControl(control) == BML_OK && control->IsActive();
    }

    [[nodiscard]] BML_TimerHandle NativeHandle() const noexcept {
        std::shared_ptr<Detail::TimerControl> control;
        if (m_Ticket.WithControl(control) != BML_OK || !control->IsActive())
            return 0;
        return control->InspectState([](const Detail::TimerControlState &s) { return s.HostHandle; });
    }

    [[nodiscard]] Result<Info> Read() const try {
        std::shared_ptr<Detail::TimerControl> control;
        const int check = m_Ticket.WithControl(control);
        if (check != BML_OK)
            return Result<Info>::Failure(check);
        if (!control->IsActive())
            return Result<Info>::Failure(BML_ERROR_INVALID_HANDLE);
        const auto state = control->InspectState([](const Detail::TimerControlState &s) {
            return std::pair<const BML_TimerInterface *, BML_TimerHandle>{s.Api, s.HostHandle};
        });
        if (!state.first || state.second == 0)
            return Result<Info>::Failure(BML_ERROR_INVALID_HANDLE);
        Info value;
        const int code = state.first->Read(
            m_Ticket.SlotHandle, state.second,
            BML::Detail::Cdecl<[](void *data, const BML_TimerEvent *e) -> int {
                return BML::Detail::Guard([&] {
                    *static_cast<Info *>(data) = {e->Handle,
                                                  e->Name ? e->Name : "",
                                                  e->State,
                                                  e->Type,
                                                  e->TimeBase,
                                                  e->CompletedIterations,
                                                  e->RemainingIterations,
                                                  e->Progress};
                    return BML_OK;
                });
            }>::Call,
            &value);
        return code == BML_OK ? Result<Info>::Success(std::move(value))
                              : Result<Info>::Failure(code);
    } catch (const std::bad_alloc &) {
        return Result<Info>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Info>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<void> Pause() const noexcept {
        std::shared_ptr<Detail::TimerControl> control;
        const int check = m_Ticket.WithControl(control);
        if (check != BML_OK)
            return BML::Detail::ToResult(check);
        if (!control->IsActive())
            return BML::Detail::ToResult(BML_ERROR_INVALID_HANDLE);
        const auto state = control->InspectState([](const Detail::TimerControlState &s) {
            return std::pair<const BML_TimerInterface *, BML_TimerHandle>{s.Api, s.HostHandle};
        });
        return BML::Detail::ToResult((state.first && state.second != 0)
                                         ? state.first->Pause(m_Ticket.SlotHandle, state.second)
                                         : BML_ERROR_INVALID_HANDLE);
    }

    [[nodiscard]] Result<void> Resume() const noexcept {
        std::shared_ptr<Detail::TimerControl> control;
        const int check = m_Ticket.WithControl(control);
        if (check != BML_OK)
            return BML::Detail::ToResult(check);
        if (!control->IsActive())
            return BML::Detail::ToResult(BML_ERROR_INVALID_HANDLE);
        const auto state = control->InspectState([](const Detail::TimerControlState &s) {
            return std::pair<const BML_TimerInterface *, BML_TimerHandle>{s.Api, s.HostHandle};
        });
        return BML::Detail::ToResult((state.first && state.second != 0)
                                         ? state.first->Resume(m_Ticket.SlotHandle, state.second)
                                         : BML_ERROR_INVALID_HANDLE);
    }

    [[nodiscard]] Result<void> Cancel() noexcept {
        std::shared_ptr<Detail::TimerControl> control;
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

// Game-thread managed timer service view backed by ModSlot OwnedRegistry.
class BML_DETAIL_MODULE_LOCAL View final {
public:
    explicit View(const Mod::Context &context) noexcept : m_Context(context) {}

    template <class Fn>
    [[nodiscard]] Result<Handle> Register(const Definition &definition, Fn &&fn) const try {
        if constexpr (requires { static_cast<bool>(fn); }) {
            if (!static_cast<bool>(fn))
                return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        }
        return RegisterImpl(definition, AdaptLoop(std::forward<Fn>(fn)));
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Rep, class Period, class Fn>
    [[nodiscard]] Result<Handle> After(std::chrono::duration<Rep, Period> delay, Fn &&fn,
                                       std::string_view name = {}) const try {
        if constexpr (requires { static_cast<bool>(fn); }) {
            if (!static_cast<bool>(fn))
                return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        }
        if (!BML::Detail::IsText(name))
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        const double delayMs = std::chrono::duration<double, std::milli>(delay).count();
        if (!std::isfinite(delayMs) || delayMs < 0.0)
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        Definition def;
        def.Name = std::string(name);
        def.Type = BML_TIMER_ONCE;
        def.TimeBase = BML_TIMER_TIMEBASE_TIME;
        def.DelayMs = delayMs;
        return RegisterImpl(def, AdaptOnce(std::forward<Fn>(fn)));
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Rep, class Period, class Fn>
    [[nodiscard]] Result<Handle> Every(std::chrono::duration<Rep, Period> interval, Fn &&fn,
                                       std::string_view name = {}) const try {
        if constexpr (requires { static_cast<bool>(fn); }) {
            if (!static_cast<bool>(fn))
                return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        }
        if (!BML::Detail::IsText(name))
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        const double intervalMs = std::chrono::duration<double, std::milli>(interval).count();
        if (!std::isfinite(intervalMs) || intervalMs < 0.0)
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        Definition def;
        def.Name = std::string(name);
        def.Type = BML_TIMER_INTERVAL;
        def.TimeBase = BML_TIMER_TIMEBASE_TIME;
        def.DelayMs = intervalMs;
        return RegisterImpl(def, AdaptLoop(std::forward<Fn>(fn)));
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> AfterTicks(uint64_t ticks, Fn &&fn,
                                            std::string_view name = {}) const try {
        if constexpr (requires { static_cast<bool>(fn); }) {
            if (!static_cast<bool>(fn))
                return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        }
        if (!BML::Detail::IsText(name))
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        Definition def;
        def.Name = std::string(name);
        def.Type = BML_TIMER_ONCE;
        def.TimeBase = BML_TIMER_TIMEBASE_TICK;
        def.DelayTicks = ticks;
        return RegisterImpl(def, AdaptOnce(std::forward<Fn>(fn)));
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> EveryTicks(uint64_t ticks, Fn &&fn,
                                            std::string_view name = {}) const try {
        if constexpr (requires { static_cast<bool>(fn); }) {
            if (!static_cast<bool>(fn))
                return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        }
        if (!BML::Detail::IsText(name))
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        Definition def;
        def.Name = std::string(name);
        def.Type = BML_TIMER_INTERVAL;
        def.TimeBase = BML_TIMER_TIMEBASE_TICK;
        def.DelayTicks = ticks;
        return RegisterImpl(def, AdaptLoop(std::forward<Fn>(fn)));
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

private:
    template <class Fn>
    static decltype(auto) InvokeFn(Fn &fn, const Mod::Context &ctx, const Event &event) {
        if constexpr (std::is_invocable_v<Fn &, const Mod::Context &, const Event &>) {
            return std::invoke(fn, ctx, event);
        } else if constexpr (std::is_invocable_v<Fn &, const Mod::Context &>) {
            return std::invoke(fn, ctx);
        } else {
            static_assert(std::is_invocable_v<Fn &>,
                          "Timer callback must take (), (const Context &), or (const Context &, const Timer::Event &)");
            return std::invoke(fn);
        }
    }

    template <class Fn> static Callback AdaptOnce(Fn &&fn) {
        return [callback = std::forward<Fn>(fn)](const Mod::Context &ctx,
                                                 const Event &event) mutable {
            (void)InvokeFn(callback, ctx, event);
            return false;
        };
    }

    template <class Fn> static Callback AdaptLoop(Fn &&fn) {
        return [callback = std::forward<Fn>(fn)](const Mod::Context &ctx,
                                                 const Event &event) mutable {
            using Return = decltype(InvokeFn(callback, ctx, event));
            if constexpr (std::is_void_v<Return>) {
                InvokeFn(callback, ctx, event);
                return true;
            } else {
                static_assert(std::is_same_v<Return, bool>,
                              "Repeating timer callback must return bool or void");
                return InvokeFn(callback, ctx, event);
            }
        };
    }

    [[nodiscard]] Result<Handle> RegisterImpl(const Definition &definition, Callback callback) const {
        if (!callback || !BML::Detail::IsText(definition.Name))
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        if (definition.TimeBase != BML_TIMER_TIMEBASE_TICK &&
            (!std::isfinite(definition.DelayMs) || definition.DelayMs < 0.0))
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        const BML_TimerInterface *api = Detail::Api();
        if (!api)
            return Result<Handle>::Failure(BML_ERROR_UNAVAILABLE);

        const uint64_t slotGen = Mod::Detail::ContextAccess::SlotGeneration(m_Context);
        Mod::Detail::RegistrationTicket ticket{};
        const int code = Mod::Detail::ModSlotMap::Instance().WithGameThreadSlot(
            m_Context.Handle(), slotGen, [&](Mod::Detail::ModSlotBase &slot) -> int {
                Detail::TimerControlState initialState{std::move(callback), api, m_Context.Handle(),
                                                       slotGen, 0};
                auto control = std::make_shared<Detail::TimerControl>(std::move(initialState),
                                                                      Detail::CancelTimerHost{});
                uint64_t regId = 0;
                uint64_t regGen = 0;
                const int reserveStatus = slot.Owned.Reserve(control, regId, regGen);
                if (reserveStatus != BML_OK)
                    return reserveStatus;
                control->BindReservation(&slot.Owned, regId);
                control->ArmSelfHostReference();

                const BML_TimerDefinition record{
                    sizeof(BML_TimerDefinition),
                    definition.Name.c_str(),
                    definition.Type,
                    definition.TimeBase,
                    definition.StartPaused ? 1u : 0u,
                    definition.Priority,
                    definition.DelayMs,
                    definition.DelayTicks,
                    definition.RepeatCount,
                };
                BML_TimerHandle hostHandle = 0;
                const int status = api->Register(m_Context.Handle(), &record, &Detail::InvokeTimer,
                                                 control.get(), &Detail::ReleaseTimer, &hostHandle);
                if (status != BML_OK || hostHandle == 0) {
                    if (status == BML_OK) {
                        control->MarkRejectedWithHostOwnedRelease();
                        return BML_ERROR_MALFORMED_MESSAGE;
                    }
                    control->AbortBeforeHostOwnership();
                    return status;
                }
                control->MarkHostRegistered(
                    [&](Detail::TimerControlState &s) { s.HostHandle = hostHandle; });
                ticket = {m_Context.Handle(), slotGen, regId, regGen};
                return BML_OK;
            });

        return code == BML_OK ? Result<Handle>::Success(Handle(ticket))
                              : Result<Handle>::Failure(code);
    }

    Mod::Context m_Context;
};

} // namespace BML::Timer

namespace BML {
using TimerHandle = Timer::Handle;
} // namespace BML

inline BML::Timer::View BML::Mod::Context::Timers() const noexcept {
    return BML::Timer::View(*this);
}

#endif // BML_TIMER_HPP
