// Type-safe C++ authoring for Command.h. The C interface remains the complete
// ABI seam; this layer owns C++ strings, views, exception containment, and
// ModSlot-managed registration lifetime without introducing another command vtable.
#ifndef BML_COMMAND_HPP
#define BML_COMMAND_HPP

#include "BML/Command.h"
#include "BML/Context.hpp"
#include "BML/Detail/Format.hpp"
#include "BML/Detail/ModRuntime.hpp"
#include "BML/Types.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace BML::Command {

struct Definition {
    std::string Name;
    std::string Alias;
    std::string Description;
    std::string Usage;
    std::string Category;
    bool Cheat = false;
    bool Hidden = false;
    bool Enabled = true;
};

class View;

struct Info {
    Info() = default;

    BML_CommandHandle Handle = BML_COMMAND_INVALID_HANDLE;
    std::string Name;
    std::string Alias;
    std::string Description;
    std::string Usage;
    std::string Category;
    bool Cheat = false;
    bool Hidden = false;
    bool Enabled = true;

private:
    explicit Info(const BML_CommandInfo &value)
        : Handle(value.Handle),
          Name(value.Name ? value.Name : ""),
          Alias(value.Alias ? value.Alias : ""),
          Description(value.Description ? value.Description : ""),
          Usage(value.Usage ? value.Usage : ""),
          Category(value.Category ? value.Category : ""),
          Cheat((value.Flags & BML_COMMAND_CHEAT) != 0),
          Hidden((value.Flags & BML_COMMAND_HIDDEN) != 0),
          Enabled((value.Flags & BML_COMMAND_DISABLED) == 0) {}

    friend class View;
};

// Borrowed execution context valid only for the current Execute invocation.
class BML_DETAIL_MODULE_LOCAL Call final {
public:
    [[nodiscard]] const BML::Context &Context() const noexcept { return m_Context; }

    [[nodiscard]] std::string_view Name() const noexcept {
        return m_Value && m_Value->Name ? m_Value->Name : "";
    }

    [[nodiscard]] std::string_view InvokedAs() const noexcept {
        return m_Value && m_Value->InvokedAs ? m_Value->InvokedAs : "";
    }

    [[nodiscard]] std::span<const char *const> Args() const noexcept {
        if (!m_Value || !m_Value->Arguments)
            return {};
        return {m_Value->Arguments, m_Value->ArgumentCount};
    }

    [[nodiscard]] std::string_view Arg(std::size_t index) const noexcept {
        const auto args = Args();
        return index < args.size() && args[index] ? args[index] : "";
    }

    [[nodiscard]] std::string_view Input() const noexcept {
        if (!m_Value || !m_Value->Input)
            return {};
        return {m_Value->Input, m_Value->InputLength};
    }

    [[nodiscard]] bool HasInput() const noexcept { return m_Value && m_Value->Input; }

    // Best-effort reply sinks returning void so inline replies never trigger [[nodiscard]].
    void ReplyRaw(std::string_view text) const noexcept { (void)TryReply(text); }

    void Reply(std::string_view text) const noexcept { (void)TryReply(text); }

#if BML_HAS_STD_FORMAT
    template <class... Args>
        requires (sizeof...(Args) > 0)
    void Reply(std::format_string<Args...> fmt, Args &&...args) const noexcept {
        BML::Detail::FormatTo([this](std::string_view text) noexcept { ReplyRaw(text); }, fmt,
                              std::forward<Args>(args)...);
    }
#endif

    [[nodiscard]] Result<void> TryReply(std::string_view text) const noexcept {
        if (!m_Value || !m_Value->Write)
            return BML::Detail::ToResult(BML_ERROR_UNAVAILABLE);
        if (!BML::Detail::IsText(text))
            return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
        return BML::Detail::ToResult(
            m_Value->Write(m_Value->OutputContext, text.data(), text.size()));
    }

private:
    friend class View;

    Call(const BML::Context &context, const BML_CommandInvocation *value) noexcept
        : m_Context(context), m_Value(value) {}

    BML::Context m_Context;
    const BML_CommandInvocation *m_Value = nullptr;
};

// Borrowed completion context valid only for the current Complete invocation.
class BML_DETAIL_MODULE_LOCAL CompleteContext final {
public:
    [[nodiscard]] const BML::Context &Context() const noexcept { return m_Context; }

    [[nodiscard]] std::string_view Name() const noexcept {
        return m_Request && m_Request->Name ? m_Request->Name : "";
    }

    [[nodiscard]] std::string_view InvokedAs() const noexcept {
        return m_Request && m_Request->InvokedAs ? m_Request->InvokedAs : "";
    }

    [[nodiscard]] std::span<const char *const> Args() const noexcept {
        if (!m_Request || !m_Request->Arguments)
            return {};
        return {m_Request->Arguments, m_Request->ArgumentCount};
    }

    [[nodiscard]] std::string_view Arg(std::size_t index) const noexcept {
        const auto args = Args();
        return index < args.size() && args[index] ? args[index] : "";
    }

    [[nodiscard]] std::size_t ActiveArgument() const noexcept {
        return m_Request ? m_Request->ActiveArgument : 0;
    }

    [[nodiscard]] std::string_view Prefix() const noexcept {
        return m_Request && m_Request->Prefix ? m_Request->Prefix : "";
    }

    [[nodiscard]] Result<void> AddCandidate(std::string_view value) const noexcept {
        if (!m_Completion || !m_Completion->Add)
            return BML::Detail::ToResult(BML_ERROR_UNAVAILABLE);
        if (!BML::Detail::IsText(value))
            return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
        return BML::Detail::ToResult(
            m_Completion->Add(m_Completion->Context, value.data(), value.size()));
    }

private:
    friend class View;

    CompleteContext(const BML::Context &context, const BML_CommandCompletionRequest *request,
                    const BML_CommandCompletion *completion) noexcept
        : m_Context(context), m_Request(request), m_Completion(completion) {}

    BML::Context m_Context;
    const BML_CommandCompletionRequest *m_Request = nullptr;
    const BML_CommandCompletion *m_Completion = nullptr;
};

namespace Detail {

inline const BML_CommandInterface *Api() noexcept {
    constexpr size_t kMinSize = offsetof(BML_CommandInterface, ExecuteLine) +
                                sizeof(((BML_CommandInterface *)0)->ExecuteLine);
    return BML::Detail::Bind<BML_CommandInterface>(
        BML_COMMAND_INTERFACE_ID, BML_COMMAND_INTERFACE_MAJOR, kMinSize,
        +[](const BML_CommandInterface *table) {
            return BML_IFACE_HAS(table, BML_CommandInterface, Register) &&
                   BML_IFACE_HAS(table, BML_CommandInterface, Unregister) &&
                   BML_IFACE_HAS(table, BML_CommandInterface, SetEnabled) &&
                   BML_IFACE_HAS(table, BML_CommandInterface, Visit) &&
                   BML_IFACE_HAS(table, BML_CommandInterface, Find) &&
                   BML_IFACE_HAS(table, BML_CommandInterface, ExecuteLine);
        });
}

using ExecCallback = std::function<int(const Call &)>;
using CompleteCallback = std::function<int(const CompleteContext &)>;

struct BML_DETAIL_MODULE_LOCAL CommandControlState {
    ExecCallback Execute;
    CompleteCallback Complete;
    const BML_CommandInterface *Api = nullptr;
    BML_ModContextHandle ContextHandle = 0;
    uint64_t SlotGeneration = 0;
    std::string OwnerId;
    BML_CommandHandle HostHandle = BML_COMMAND_INVALID_HANDLE;
};

struct BML_DETAIL_MODULE_LOCAL CancelCommandHost {
    int operator()(const CommandControlState &state) const noexcept {
        if (!state.Api || state.HostHandle == BML_COMMAND_INVALID_HANDLE)
            return BML_ERROR_INVALID_HANDLE;
        const char *ownerId = state.OwnerId.empty() ? nullptr : state.OwnerId.c_str();
        return state.Api->Unregister(ownerId, state.HostHandle);
    }
};

using CommandControl =
    Mod::Detail::HostRegistrationControl<CommandControlState, CancelCommandHost>;

} // namespace Detail

// Copyable weak handle to a ModSlot-managed command registration.
class BML_DETAIL_MODULE_LOCAL Handle final {
public:
    Handle() noexcept = default;

    [[nodiscard]] bool IsValid() const noexcept {
        std::shared_ptr<Detail::CommandControl> control;
        return m_Ticket.WithControl(control) == BML_OK && control->IsActive();
    }

    [[nodiscard]] BML_CommandHandle NativeHandle() const noexcept {
        std::shared_ptr<Detail::CommandControl> control;
        if (m_Ticket.WithControl(control) != BML_OK || !control->IsActive())
            return BML_COMMAND_INVALID_HANDLE;
        return control->InspectState(
            [](const Detail::CommandControlState &s) { return s.HostHandle; });
    }

    [[nodiscard]] Result<void> SetEnabled(bool enabled) const noexcept {
        std::shared_ptr<Detail::CommandControl> control;
        const int check = m_Ticket.WithControl(control);
        if (check != BML_OK)
            return BML::Detail::ToResult(check);
        if (!control->IsActive())
            return BML::Detail::ToResult(BML_ERROR_INVALID_HANDLE);
        const BML_CommandInterface *api = nullptr;
        BML_CommandHandle handle = BML_COMMAND_INVALID_HANDLE;
        std::string ownerId;
        try {
            control->InspectState([&](const Detail::CommandControlState &s) {
                api = s.Api;
                handle = s.HostHandle;
                ownerId = s.OwnerId;
            });
        } catch (const std::bad_alloc &) {
            return BML::Detail::ToResult(BML_ERROR_OUT_OF_MEMORY);
        } catch (...) {
            return BML::Detail::ToResult(BML_ERROR_FAIL);
        }
        if (!api || handle == BML_COMMAND_INVALID_HANDLE)
            return BML::Detail::ToResult(BML_ERROR_INVALID_HANDLE);
        const char *owner = ownerId.empty() ? nullptr : ownerId.c_str();
        return BML::Detail::ToResult(api->SetEnabled(owner, handle, enabled ? 1 : 0));
    }

    [[nodiscard]] Result<void> Cancel() noexcept {
        std::shared_ptr<Detail::CommandControl> control;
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

    [[nodiscard]] Result<void> Unregister() noexcept { return Cancel(); }

private:
    friend class View;

    explicit Handle(Mod::Detail::RegistrationTicket ticket) noexcept : m_Ticket(ticket) {}

    Mod::Detail::RegistrationTicket m_Ticket;
};

// Game-thread command authoring and shell execution view.
class BML_DETAIL_MODULE_LOCAL View final {
public:
    explicit View(const BML::Context &context) noexcept : m_Context(context) {}

    template <class ExecFn>
    [[nodiscard]] Result<Handle> Register(const Definition &definition, ExecFn &&exec) const try {
        if constexpr (requires { static_cast<bool>(exec); }) {
            if (!static_cast<bool>(exec))
                return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        }
        return RegisterImpl(definition, AdaptExec(std::forward<ExecFn>(exec)), {});
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class ExecFn, class CompleteFn>
    [[nodiscard]] Result<Handle> Register(const Definition &definition, ExecFn &&exec,
                                          CompleteFn &&complete) const try {
        if constexpr (requires { static_cast<bool>(exec); }) {
            if (!static_cast<bool>(exec))
                return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        }
        Detail::CompleteCallback adaptedComplete;
        if constexpr (requires { static_cast<bool>(complete); }) {
            if (static_cast<bool>(complete))
                adaptedComplete = AdaptComplete(std::forward<CompleteFn>(complete));
        } else {
            adaptedComplete = AdaptComplete(std::forward<CompleteFn>(complete));
        }
        return RegisterImpl(definition, AdaptExec(std::forward<ExecFn>(exec)),
                            std::move(adaptedComplete));
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class ExecFn>
    [[nodiscard]] Result<Handle> Register(std::string_view name, std::string_view description,
                                          ExecFn &&exec) const try {
        Definition def;
        def.Name = std::string(name);
        def.Description = std::string(description);
        return Register(def, std::forward<ExecFn>(exec));
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    template <class ExecFn, class CompleteFn>
    [[nodiscard]] Result<Handle> Register(std::string_view name, std::string_view description,
                                          ExecFn &&exec, CompleteFn &&complete) const try {
        Definition def;
        def.Name = std::string(name);
        def.Description = std::string(description);
        return Register(def, std::forward<ExecFn>(exec), std::forward<CompleteFn>(complete));
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<Info> Find(std::string_view name) const try {
        const int ownerCheck = ValidateContext();
        if (ownerCheck != BML_OK)
            return Result<Info>::Failure(ownerCheck);
        if (name.empty() || name.size() > BML_COMMAND_MAX_NAME_BYTES || !BML::Detail::IsText(name))
            return Result<Info>::Failure(BML_ERROR_INVALID_PARAMETER);
        const BML_CommandInterface *api = Detail::Api();
        if (!api)
            return Result<Info>::Failure(BML_ERROR_UNAVAILABLE);
        Info info;
        const std::string terminated(name);
        const int code = api->Find(
            terminated.c_str(),
            BML::Detail::Cdecl<[](void *userData, const BML_CommandInfo *wire) -> int {
                if (!userData || !wire || wire->StructSize < BML_COMMAND_INFO_1_0_SIZE)
                    return BML_ERROR_MALFORMED_MESSAGE;
                return BML::Detail::Guard([&] {
                    *static_cast<Info *>(userData) = Info(*wire);
                    return BML_OK;
                });
            }>::Call,
            &info);
        return code == BML_OK ? Result<Info>::Success(std::move(info))
                              : Result<Info>::Failure(code);
    } catch (const std::bad_alloc &) {
        return Result<Info>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Info>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<std::vector<Info>> List() const try {
        const int ownerCheck = ValidateContext();
        if (ownerCheck != BML_OK)
            return Result<std::vector<Info>>::Failure(ownerCheck);
        const BML_CommandInterface *api = Detail::Api();
        if (!api)
            return Result<std::vector<Info>>::Failure(BML_ERROR_UNAVAILABLE);
        std::vector<Info> infos;
        const int code = api->Visit(
            BML::Detail::Cdecl<[](void *userData, const BML_CommandInfo *wire) -> int {
                if (!userData || !wire || wire->StructSize < BML_COMMAND_INFO_1_0_SIZE)
                    return BML_ERROR_MALFORMED_MESSAGE;
                return BML::Detail::Guard([&] {
                    static_cast<std::vector<Info> *>(userData)->push_back(Info(*wire));
                    return BML_OK;
                });
            }>::Call,
            &infos);
        return code == BML_OK ? Result<std::vector<Info>>::Success(std::move(infos))
                              : Result<std::vector<Info>>::Failure(code);
    } catch (const std::bad_alloc &) {
        return Result<std::vector<Info>>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<std::vector<Info>>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<int> Execute(std::string_view line) const try {
        const int ownerCheck = ValidateContext();
        if (ownerCheck != BML_OK)
            return Result<int>::Failure(ownerCheck);
        if (line.size() > BML_COMMAND_MAX_LINE_BYTES || !BML::Detail::IsText(line))
            return Result<int>::Failure(BML_ERROR_INVALID_PARAMETER);
        const BML_CommandInterface *api = Detail::Api();
        if (!api)
            return Result<int>::Failure(BML_ERROR_UNAVAILABLE);
        int commandStatus = BML_COMMAND_STATUS_FAILURE;
        const std::string terminated(line);
        const int code = api->ExecuteLine(terminated.c_str(), &commandStatus);
        return code == BML_OK ? Result<int>::Success(commandStatus) : Result<int>::Failure(code);
    } catch (const std::bad_alloc &) {
        return Result<int>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<int>::Failure(BML_ERROR_FAIL);
    }

private:
    template <class ExecFn> static Detail::ExecCallback AdaptExec(ExecFn &&fn) {
        static_assert(std::is_invocable_v<ExecFn &, const Call &>,
                      "Command Execute callback must take (const BML::Command::Call &)");
        return [callback = std::forward<ExecFn>(fn)](const Call &call) mutable -> int {
            using Return = std::invoke_result_t<decltype(callback) &, const Call &>;
            if constexpr (std::is_void_v<Return>) {
                std::invoke(callback, call);
                return BML_COMMAND_STATUS_SUCCESS;
            } else if constexpr (std::is_same_v<std::remove_cvref_t<Return>, BML::CommandStatus>) {
                return static_cast<int>(std::invoke(callback, call));
            } else {
                static_assert(std::is_convertible_v<Return, int>,
                              "Command Execute callback must return void, CommandStatus, or int");
                return static_cast<int>(std::invoke(callback, call));
            }
        };
    }

    template <class CompleteFn> static Detail::CompleteCallback AdaptComplete(CompleteFn &&fn) {
        static_assert(std::is_invocable_v<CompleteFn &, const CompleteContext &>,
                      "Command Complete callback must take (const BML::Command::CompleteContext &)");
        return [callback = std::forward<CompleteFn>(fn)](const CompleteContext &ctx) mutable -> int {
            using Return = std::invoke_result_t<decltype(callback) &, const CompleteContext &>;
            if constexpr (std::is_void_v<Return>) {
                std::invoke(callback, ctx);
                return BML_OK;
            } else if constexpr (std::is_same_v<std::remove_cvref_t<Return>, Result<void>>) {
                return std::invoke(callback, ctx).Code();
            } else {
                static_assert(std::is_convertible_v<Return, int>,
                              "Command Complete callback must return void, Result<void>, or int");
                return static_cast<int>(std::invoke(callback, ctx));
            }
        };
    }

    static int BML_CDECL InvokeExecute(void *userData,
                                       const BML_CommandInvocation *invocation) noexcept {
        if (!userData || !invocation || invocation->StructSize < BML_COMMAND_INVOCATION_1_0_SIZE)
            return BML_COMMAND_STATUS_FAILURE;
        auto control = static_cast<Detail::CommandControl *>(userData)->weak_from_this().lock();
        Detail::CommandControl::CallbackScope scope(control);
        if (!scope.Entered())
            return BML_COMMAND_STATUS_FAILURE;
        const auto &state = control->StateRef();
        const int status = Mod::Detail::GuardCommandCallback(
            state.ContextHandle, BML_COMMAND_STATUS_FAILURE, [&] {
                const BML::Context ctx =
                    Mod::Detail::ContextAccess::Make(state.ContextHandle, state.SlotGeneration);
                return state.Execute ? state.Execute(Call(ctx, invocation))
                                     : BML_COMMAND_STATUS_FAILURE;
            });
        return status;
    }

    static int BML_CDECL InvokeComplete(void *userData,
                                        const BML_CommandCompletionRequest *request,
                                        const BML_CommandCompletion *completion) noexcept {
        if (!userData || !request || !completion ||
            request->StructSize < BML_COMMAND_COMPLETION_REQUEST_1_0_SIZE ||
            completion->StructSize < BML_COMMAND_COMPLETION_1_0_SIZE)
            return BML_ERROR_INVALID_PARAMETER;
        auto control = static_cast<Detail::CommandControl *>(userData)->weak_from_this().lock();
        Detail::CommandControl::CallbackScope scope(control);
        if (!scope.Entered())
            return BML_ERROR_INVALID_HANDLE;
        const auto &state = control->StateRef();
        return Mod::Detail::GuardCallback(state.ContextHandle, [&] {
            const BML::Context ctx =
                Mod::Detail::ContextAccess::Make(state.ContextHandle, state.SlotGeneration);
            return state.Complete ? state.Complete(CompleteContext(ctx, request, completion))
                                  : BML_OK;
        });
    }

    static void BML_CDECL ReleaseControl(void *userData) noexcept {
        if (userData)
            static_cast<Detail::CommandControl *>(userData)->OnHostRelease();
    }

    [[nodiscard]] int ValidateContext() const noexcept {
        const auto *contextApi = Mod::Detail::ContextAccess::Api(m_Context);
        if (!contextApi || !contextApi->GetOwner)
            return BML_ERROR_UNAVAILABLE;
        BML_ModHandle owner = 0;
        return contextApi->GetOwner(m_Context.Handle(), &owner);
    }

    [[nodiscard]] Result<Handle> RegisterImpl(const Definition &definition,
                                              Detail::ExecCallback execute,
                                              Detail::CompleteCallback complete) const {
        if (!execute || definition.Name.empty() ||
            definition.Name.size() > BML_COMMAND_MAX_NAME_BYTES ||
            definition.Alias.size() > BML_COMMAND_MAX_NAME_BYTES ||
            !BML::Detail::IsText(definition.Name) || !BML::Detail::IsText(definition.Alias) ||
            !BML::Detail::IsText(definition.Description) ||
            !BML::Detail::IsText(definition.Usage) || !BML::Detail::IsText(definition.Category)) {
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        }
        const BML_CommandInterface *api = Detail::Api();
        if (!api)
            return Result<Handle>::Failure(BML_ERROR_UNAVAILABLE);

        const uint64_t slotGen = Mod::Detail::ContextAccess::SlotGeneration(m_Context);
        Mod::Detail::RegistrationTicket ticket{};
        const int code = Mod::Detail::ModSlotMap::Instance().WithGameThreadSlot(
            m_Context.Handle(), slotGen, [&](Mod::Detail::ModSlotBase &slot) -> int {
                const std::string ownerId = slot.OwnerId;
                const bool hasComplete = static_cast<bool>(complete);
                Detail::CommandControlState initialState{
                    std::move(execute),   std::move(complete), api,
                    m_Context.Handle(),   slotGen,             ownerId,
                    BML_COMMAND_INVALID_HANDLE};
                auto control = std::make_shared<Detail::CommandControl>(
                    std::move(initialState), Detail::CancelCommandHost{});
                uint64_t regId = 0;
                uint64_t regGen = 0;
                const int reserveStatus = slot.Owned.Reserve(control, regId, regGen);
                if (reserveStatus != BML_OK)
                    return reserveStatus;
                control->BindReservation(&slot.Owned, regId);
                control->ArmSelfHostReference();

                const BML_CommandDefinition wire{
                    sizeof(BML_CommandDefinition),
                    definition.Name.c_str(),
                    definition.Alias.c_str(),
                    definition.Description.c_str(),
                    definition.Usage.c_str(),
                    definition.Category.c_str(),
                    static_cast<BML_CommandFlags>((definition.Cheat ? BML_COMMAND_CHEAT : 0) |
                                                  (definition.Hidden ? BML_COMMAND_HIDDEN : 0) |
                                                  (definition.Enabled ? 0 : BML_COMMAND_DISABLED)),
                    control.get(),
                    &InvokeExecute,
                    hasComplete ? &InvokeComplete : nullptr,
                    &ReleaseControl,
                };
                BML_CommandHandle hostHandle = BML_COMMAND_INVALID_HANDLE;
                const char *ownerArg = ownerId.empty() ? nullptr : ownerId.c_str();
                const int status = api->Register(ownerArg, &wire, &hostHandle);
                if (status != BML_OK || hostHandle == BML_COMMAND_INVALID_HANDLE) {
                    if (status == BML_OK) {
                        control->MarkRejectedWithHostOwnedRelease();
                        return BML_ERROR_MALFORMED_MESSAGE;
                    }
                    control->AbortBeforeHostOwnership();
                    return status;
                }
                control->MarkHostRegistered(
                    [&](Detail::CommandControlState &s) { s.HostHandle = hostHandle; });
                ticket = {m_Context.Handle(), slotGen, regId, regGen};
                return BML_OK;
            });

        return code == BML_OK ? Result<Handle>::Success(Handle(ticket))
                              : Result<Handle>::Failure(code);
    }

    BML::Context m_Context;
};

} // namespace BML::Command

namespace BML {
using CommandHandle = Command::Handle;
} // namespace BML

inline BML::Command::View BML::Mod::Context::Commands() const noexcept {
    return BML::Command::View(*this);
}

#endif // BML_COMMAND_HPP
