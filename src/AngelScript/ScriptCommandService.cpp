#include "ScriptStringInterop.h"
#include "Api/ModApi.h"
#include "BML/Detail/Api.hpp"

#include "ScriptCommandService.h"

#include <new>
#include <optional>
#include <utility>
#include <vector>

#include "Console/CommandContext.h"
#include "Console/Shell/ShellIo.h"
#include "Console/Shell/ShellTypes.h"
#include "ScriptAngelScriptHandle.h"
#include "ScriptFunctionSupport.h"
#include "Loader/ModContext.h"
#include "ScriptCallbackEvents.h"
#include "ScriptMod.h"
#include "ScriptModContextView.h"
#include "ScriptModRuntime.h"
#include "StringUtils.h"

namespace BML {

class ScriptCommand;

struct ScriptCommandEntry {
    ScriptCommandEntry() = default;
    ScriptCommandEntry(const ScriptCommandEntry &) = delete;
    ScriptCommandEntry &operator=(const ScriptCommandEntry &) = delete;
    ScriptCommandEntry(ScriptCommandEntry &&other) noexcept;
    ~ScriptCommandEntry();

    std::shared_ptr<ScriptControlTicket> Ticket;
    std::string Name;
    std::string Alias;
    std::string Description;
    std::string Usage;
    std::string Category;
    bool Cheat = false;
    bool Hidden = false;
    bool Enabled = true;
    bool ReturnsInt = true;
    unsigned int Generation = 0;
    int ActiveCalls = 0;
    asIScriptFunction *ExecuteMethod = nullptr;
    asIScriptFunction *CompleteMethod = nullptr;
    bool OwnsFunctionRefs = false;
    std::shared_ptr<ScriptCommand> Command;
#ifdef BML_TEST
    std::function<void(const std::vector<std::string> &)> TestExecute;
#endif
};

class ScriptCommandServiceState {
public:
    ModContext *Context = nullptr;
    ScriptMod *Owner = nullptr;
    ScriptModContextView *ContextView = nullptr;
    bool Active = false;
    bool Accepting = false;
    bool Staged = false;
    bool HostBound = false;
    unsigned int NextGeneration = 1;
    std::unordered_map<std::string, std::shared_ptr<ScriptCommandEntry>> Commands;
};

struct CommandCallArgs {
    ScriptMod *Owner = nullptr;
    ScriptModContextView *ContextView = nullptr;
    void *Event = nullptr;
    int *Result = nullptr;
    ScriptCommandCompletion *Completion = nullptr;
};

static bool IsCommandExecuteSignature(asIScriptFunction *callback, bool &returnsInt) {
    const ScriptFunctionParam params[] = {
        {"BML::CommandCall", asTM_INREF | asTM_CONST},
    };
    if (ScriptFunctionHasSignature(callback, asTYPEID_INT32, params, 1)) {
        returnsInt = true;
        return true;
    }
    if (ScriptFunctionHasSignature(callback, asTYPEID_VOID, params, 1)) {
        returnsInt = false;
        return true;
    }
    return false;
}

static bool IsCommandCompleteSignature(asIScriptFunction *callback) {
    const ScriptFunctionParam params[] = {
        {"BML::Context", asTM_INREF | asTM_CONST},
        {"BML::CommandCompletionRequest", asTM_INREF | asTM_CONST},
        {"BML::CommandCompletion", asTM_INREF | asTM_CONST},
    };
    return ScriptFunctionHasSignature(callback, asTYPEID_INT32, params, 3);
}

static bool ValidateCommandNames(ScriptMod *owner, const ScriptCommandEntry &entry) {
    if (entry.Name.empty()) {
        if (owner) {
            owner->RecordScriptDiagnostic(MakeScriptDiagnostic(ScriptDiagnosticPhase::Runtime,
                                                               "Command name cannot be empty."));
        }
        return false;
    }
    if (!CommandContext::IsValidCommandName(entry.Name)) {
        if (owner) {
            owner->RecordScriptDiagnostic(MakeScriptDiagnostic(
                ScriptDiagnosticPhase::Runtime, "Command name is invalid: " + entry.Name));
        }
        return false;
    }
    if (!entry.Alias.empty() && !CommandContext::IsValidCommandAlias(entry.Alias)) {
        if (owner) {
            owner->RecordScriptDiagnostic(MakeScriptDiagnostic(
                ScriptDiagnosticPhase::Runtime, "Command alias is invalid: " + entry.Alias));
        }
        return false;
    }
    return true;
}

static ScriptDiagnostic MakeAngelScriptDiagnostic(ScriptDiagnosticPhase phase, int code,
                                                  asIScriptContext *context,
                                                  const std::string &prefix) {
    ScriptDiagnostic diagnostic;
    diagnostic.Phase = phase;
    diagnostic.AngelScriptCode = code;
    diagnostic.Message = prefix;
    if (!diagnostic.Message.empty())
        diagnostic.Message += ": ";

    if (code == asEXECUTION_EXCEPTION && context) {
        const char *exception = context->GetExceptionString();
        diagnostic.Message += exception ? exception : "AngelScript exception";
        asIScriptFunction *function = context->GetExceptionFunction();
        if (function) {
            diagnostic.StackTrace = function->GetDeclaration(true, true, true);
            int column = 0;
            const int line = context->GetExceptionLineNumber(&column);
            if (line > 0) {
                diagnostic.StackTrace += ":";
                diagnostic.StackTrace += std::to_string(line);
                if (column > 0) {
                    diagnostic.StackTrace += ":";
                    diagnostic.StackTrace += std::to_string(column);
                }
            }
        }
    } else if (code == asEXECUTION_SUSPENDED) {
        diagnostic.Message += "script command callback suspended";
    } else {
        diagnostic.Message += "AngelScript call failed with code ";
        diagnostic.Message += std::to_string(code);
    }
    return diagnostic;
}

struct CommandFunctionCallArgs {
    const CommandCallArgs *Args = nullptr;
    bool Completion = false;
    bool ReturnsInt = true;
};

static int WriteCommandFunctionArgs(asIScriptContext *context, void *userdata) {
    auto *callArgs = static_cast<CommandFunctionCallArgs *>(userdata);
    const CommandCallArgs *args = callArgs ? callArgs->Args : nullptr;
    if (callArgs && callArgs->Completion) {
        int code = context->SetArgObject(0, args ? args->ContextView : nullptr);
        if (code >= 0)
            code = context->SetArgObject(1, args ? args->Event : nullptr);
        if (code >= 0)
            code = context->SetArgObject(2, args ? args->Completion : nullptr);
        return code;
    }
    return context->SetArgObject(0, args ? args->Event : nullptr);
}

static bool ExecutePreparedMethod(asIScriptObject *object, asIScriptFunction *method,
                                  const CommandCallArgs &args, bool completion, bool returnsInt,
                                  const char *failurePrefix, ScriptDiagnostic &diagnostic) {
    if (!method || !args.ContextView || !args.Event) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Callback,
                                          "Command callback has invalid runtime state.");
        return false;
    }

    CommandFunctionCallArgs functionArgs = {&args, completion, returnsInt};
    ScriptFunctionCall call;
    call.Function = method;
    call.Object = object;
    call.Owner = args.Owner;
    call.Phase = ScriptDiagnosticPhase::Callback;
    call.FailurePrefix = failurePrefix;
    call.InvalidStateMessage = "Command callback has invalid runtime state.";
    call.ContextFailureMessage = "Unable to create AngelScript context for command callback.";
    call.SuspendedMessage = "script command callback suspended";
    call.WriteArgs = WriteCommandFunctionArgs;
    call.ReadResult = [](asIScriptContext *ctx, void *data) -> int {
        const auto *a = static_cast<CommandFunctionCallArgs *>(data);
        if (a->Args->Result) {
            *a->Args->Result =
                a->ReturnsInt ? static_cast<int>(ctx->GetReturnDWord()) : Shell::Status::Ok;
        }
        return asSUCCESS;
    };
    call.UserData = &functionArgs;
    return ExecuteScriptFunction(call, diagnostic);
}

static void ReleaseScriptCommandObject(ScriptCommandEntry &entry) {

    if (entry.OwnsFunctionRefs) {
        if (entry.ExecuteMethod)
            entry.ExecuteMethod->Release();
        if (entry.CompleteMethod)
            entry.CompleteMethod->Release();
        entry.ExecuteMethod = nullptr;
        entry.CompleteMethod = nullptr;
        entry.OwnsFunctionRefs = false;
    }
}

ScriptCommandEntry::ScriptCommandEntry(ScriptCommandEntry &&other) noexcept
    : Ticket(std::move(other.Ticket)), Name(std::move(other.Name)), Alias(std::move(other.Alias)),
      Description(std::move(other.Description)), Usage(std::move(other.Usage)),
      Category(std::move(other.Category)), Cheat(other.Cheat), Hidden(other.Hidden),
      Enabled(other.Enabled), ReturnsInt(other.ReturnsInt), Generation(other.Generation),
      ActiveCalls(other.ActiveCalls),
      ExecuteMethod(std::exchange(other.ExecuteMethod, nullptr)),
      CompleteMethod(std::exchange(other.CompleteMethod, nullptr)),
      OwnsFunctionRefs(std::exchange(other.OwnsFunctionRefs, false)),
#ifdef BML_TEST
      Command(std::move(other.Command)), TestExecute(std::move(other.TestExecute))
#else
      Command(std::move(other.Command))
#endif
{
}

ScriptCommandEntry::~ScriptCommandEntry() {
    ReleaseScriptCommandObject(*this);
}

class ScriptCommand final {
public:
    ScriptCommand(std::weak_ptr<ScriptCommandServiceState> state,
                  std::weak_ptr<ScriptCommandEntry> entry, std::string name, std::string alias,
                  std::string description, bool cheat)
        : m_State(std::move(state)), m_Entry(std::move(entry)), m_Name(std::move(name)),
          m_Alias(std::move(alias)), m_Description(std::move(description)), m_Cheat(cheat) {}

    std::string GetName() { return m_Name; }

    std::string GetAlias() { return m_Alias; }

    std::string GetDescription() { return m_Description; }

    bool IsCheat() { return m_Cheat; }

    void Execute(ModContext *, const std::vector<std::string> &args) {
        std::shared_ptr<ScriptCommandServiceState> state = m_State.lock();
        if (!state || !state->Active || !state->ContextView)
            return;
        if (state->Owner && !state->Owner->CanDispatchScriptServiceCallback())
            return;

        const std::shared_ptr<ScriptCommandEntry> entry = m_Entry.lock();
        if (!entry || !entry->ExecuteMethod)
            return;

        struct ActiveCallGuard {
            std::shared_ptr<ScriptCommandEntry> Entry;
            explicit ActiveCallGuard(std::shared_ptr<ScriptCommandEntry> e)
                : Entry(std::move(e)) {
                ++Entry->ActiveCalls;
            }
            ~ActiveCallGuard() {
                if (Entry && Entry->ActiveCalls > 0)
                    --Entry->ActiveCalls;
            }
        } activeCallGuard(entry);

        auto frame = std::make_shared<ScriptCommandFrame>();
        frame->Name = entry->Name;
        frame->InvokedAs = args.empty() ? entry->Name : args.front();
        if (args.size() > 1)
            frame->Arguments.assign(args.begin() + 1, args.end());
        if (const auto *input = Shell::GetInput()) {
            frame->HasInput = true;
            frame->Input = *input;
        }
        frame->Context = state->Context;
        frame->ContextView = state->ContextView;

        struct Retire {
            std::shared_ptr<ScriptCommandFrame> Frame;

            ~Retire() {
                Frame->Active = false;
                Frame->Context = nullptr;
                Frame->ContextView = nullptr;
            }
        } retire{frame};

        ScriptCommandInvocation invocation;
        invocation.Frame = frame;
        int status = Shell::Status::Failure;
        CommandCallArgs callArgs = {state->Owner, state->ContextView, &invocation, &status,
                                    nullptr};
        ScriptDiagnostic diagnostic;
        const bool ok = ExecutePreparedMethod(nullptr, entry->ExecuteMethod, callArgs, false,
                                              entry->ReturnsInt, "Command callback failed",
                                              diagnostic);
        Shell::SetStatus(status);
        if (!ok) {
            Shell::SetStatus(Shell::Status::Failure);
            if (state->Owner)
                state->Owner->SetLoadFailure(diagnostic);
        }
    }

    const std::vector<std::string> GetTabCompletion(ModContext *,
                                                    const std::vector<std::string> &args) {
        std::shared_ptr<ScriptCommandServiceState> state = m_State.lock();
        if (!state || !state->Active || !state->ContextView)
            return {};
        if (state->Owner && !state->Owner->CanDispatchScriptServiceCallback())
            return {};

        const std::shared_ptr<ScriptCommandEntry> entry = m_Entry.lock();
        if (!entry || !entry->CompleteMethod)
            return {};

        struct ActiveCallGuard {
            std::shared_ptr<ScriptCommandEntry> Entry;
            explicit ActiveCallGuard(std::shared_ptr<ScriptCommandEntry> e)
                : Entry(std::move(e)) {
                ++Entry->ActiveCalls;
            }
            ~ActiveCallGuard() {
                if (Entry && Entry->ActiveCalls > 0)
                    --Entry->ActiveCalls;
            }
        } activeCallGuard(entry);

        std::vector<std::string> completions;
        auto frame = std::make_shared<ScriptCommandFrame>();
        frame->Name = entry->Name;
        frame->InvokedAs = args.empty() ? entry->Name : args.front();
        if (args.size() > 1)
            frame->Arguments.assign(args.begin() + 1, args.end());
        frame->ActiveArgument =
            frame->Arguments.empty() ? 0 : unsigned(frame->Arguments.size() - 1);
        frame->Prefix = frame->Arguments.empty() ? "" : frame->Arguments.back();
        frame->Items = &completions;

        struct Retire {
            std::shared_ptr<ScriptCommandFrame> Frame;

            ~Retire() {
                Frame->Active = false;
                Frame->Items = nullptr;
            }
        } retire{frame};

        ScriptCommandCompletion completion;
        completion.Frame = frame;
        ScriptCommandCompletionRequest request;
        request.Frame = frame;
        int status = BML_OK;
        CommandCallArgs callArgs = {state->Owner, state->ContextView, &request, &status,
                                    &completion};
        ScriptDiagnostic diagnostic;
        const bool ok = ExecutePreparedMethod(nullptr, entry->CompleteMethod, callArgs, true, true,
                                              "Command completion callback failed", diagnostic);
        if (!ok) {
            if (state->Owner)
                state->Owner->SetLoadFailure(diagnostic);
            return {};
        }
        return status == BML_OK && frame->Status == BML_OK ? completions
                                                           : std::vector<std::string>{};
    }

private:
    std::weak_ptr<ScriptCommandServiceState> m_State;
    std::weak_ptr<ScriptCommandEntry> m_Entry;
    std::string m_Name;
    std::string m_Alias;
    std::string m_Description;
    bool m_Cheat = false;
};

static std::shared_ptr<ScriptCommand>
CreateScriptCommand(const std::shared_ptr<ScriptCommandServiceState> &state,
                    const std::shared_ptr<ScriptCommandEntry> &entry) {
    return std::make_shared<ScriptCommand>(state, entry, entry->Name, entry->Alias,
                                           entry->Description, entry->Cheat);
}

template <class RegisterHost>
static ScriptCommandRef *
RegisterCommandEntry(const std::shared_ptr<ScriptCommandServiceState> &state,
                     const std::string &key, ScriptCommandEntry &&entry,
                     RegisterHost &&registerHost, int *status = nullptr) {
    if (status)
        *status = BML_ERROR_FAIL;
    if (state->ContextView)
        entry.Ticket =
            std::make_shared<ScriptControlTicket>(state->ContextView->RuntimeScope().lock());
    const unsigned int generation = entry.Generation;
    std::shared_ptr<ScriptCommandEntry> stored;
    try {
        stored = std::make_shared<ScriptCommandEntry>(std::move(entry));
    } catch (const std::bad_alloc &) {
        if (status)
            *status = BML_ERROR_OUT_OF_MEMORY;
        if (state->Owner)
            state->Owner->RecordScriptDiagnostic(MakeScriptDiagnostic(
                ScriptDiagnosticPhase::Runtime, "Unable to retain registered command."));
        return nullptr;
    }

    try {
        stored->Command = CreateScriptCommand(state, stored);
    } catch (const std::bad_alloc &) {
        if (status)
            *status = BML_ERROR_OUT_OF_MEMORY;
        if (state->Owner)
            state->Owner->RecordScriptDiagnostic(MakeScriptDiagnostic(
                ScriptDiagnosticPhase::Runtime, "Unable to create command wrapper."));
        return nullptr;
    }

    auto ref = std::make_unique<ScriptCommandRef>(state, key, generation);
    ref->Ticket = stored->Ticket;

    // Prepare owned metadata before publishing either registration.
    CommandContext::CommandInfo info;
    info.Name = stored->Name;
    info.Alias = stored->Alias;
    info.Description = stored->Description;
    info.Usage = stored->Usage;
    info.Category = stored->Category;
    info.Cheat = stored->Cheat;
    info.Hidden = stored->Hidden;
    info.Enabled = stored->Enabled;

    auto [position, inserted] = state->Commands.emplace(key, stored);
    if (!inserted) {
        if (status)
            *status = BML_ERROR_ALREADY_EXISTS;
        return nullptr;
    }

    struct PendingCommand {
        ScriptCommandServiceState &State;
        const std::string &Key;
        bool Committed = false;

        ~PendingCommand() {
            if (!Committed)
                State.Commands.erase(Key);
        }
    } pending{*state, key};

    // The host retains the entry for acquired Execute/Complete callbacks.
    // Keep rollback active through host allocation, rejection and exceptions.
    if (!registerHost(stored, std::move(info))) {
        if (state->Owner)
            state->Owner->RecordScriptDiagnostic(MakeScriptDiagnostic(
                ScriptDiagnosticPhase::Runtime, "Command registration failed: " + stored->Name));
        return nullptr;
    }

    pending.Committed = true;
    if (status)
        *status = BML_OK;
    return ref.release();
}

#ifdef BML_TEST
static bool InvokeTestCommand(const std::shared_ptr<ScriptCommandServiceState> &state,
                              const std::string &key, const std::vector<std::string> &args) {
    if (!state || !state->Active)
        return false;

    auto it = state->Commands.find(key);
    if (it == state->Commands.end() || !it->second->Enabled || !it->second->TestExecute)
        return false;

    const std::shared_ptr<ScriptCommandEntry> entry = it->second;
    struct ActiveCallGuard {
        std::shared_ptr<ScriptCommandEntry> Entry;
        explicit ActiveCallGuard(std::shared_ptr<ScriptCommandEntry> e) : Entry(std::move(e)) {
            ++Entry->ActiveCalls;
        }
        ~ActiveCallGuard() {
            if (Entry && Entry->ActiveCalls > 0)
                --Entry->ActiveCalls;
        }
    } activeCallGuard(entry);
    entry->TestExecute(args);
    return true;
}
#endif

std::string ScriptCommandInvocation::GetName() const {
    return Frame && Frame->Active ? Frame->Name : "";
}

std::string ScriptCommandInvocation::GetInvokedAs() const {
    return Frame && Frame->Active ? Frame->InvokedAs : "";
}

unsigned ScriptCommandInvocation::GetArgumentCount() const {
    return Frame && Frame->Active ? unsigned(Frame->Arguments.size()) : 0;
}

int ScriptCommandInvocation::ReadArgument(unsigned index, std::string &out) const try {
    if (!Frame || !Frame->Active)
        return BML_ERROR_INVALID_HANDLE;
    if (index >= Frame->Arguments.size())
        return BML_ERROR_NOT_FOUND;
    out = Frame->Arguments[index];
    return BML_OK;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}

std::string ScriptCommandInvocation::GetArg(unsigned index) const {
    std::string out;
    ReadArgument(index, out);
    return out;
}

bool ScriptCommandInvocation::BorrowContext(ScriptModContextView &out) const {
    if (!Frame || !Frame->Active || !Frame->ContextView)
        return false;
    out = *Frame->ContextView;
    return true;
}

bool ScriptCommandInvocation::HasInput() const {
    return Frame && Frame->Active && Frame->HasInput;
}

std::string ScriptCommandInvocation::GetInput() const {
    return HasInput() ? Frame->Input : "";
}

int ScriptCommandInvocation::Write(const std::string &text) const try {
    if (!Frame || !Frame->Active || !Frame->Context)
        return BML_ERROR_INVALID_HANDLE;
    if ((!BML::Detail::IsText(text) || !utils::IsValidUtf8(text)))
        return BML_ERROR_INVALID_PARAMETER;
    Frame->Context->SendIngameMessage(text.c_str());
    return BML_OK;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_COMMAND_EXECUTION;
}

unsigned ScriptCommandCompletionRequest::GetActiveArgument() const {
    return Frame && Frame->Active ? Frame->ActiveArgument : 0;
}

std::string ScriptCommandCompletionRequest::GetPrefix() const {
    return Frame && Frame->Active ? Frame->Prefix : "";
}

ScriptCommandCompletion::ScriptCommandCompletion(std::vector<std::string> *items)
    : Frame(std::make_shared<ScriptCommandFrame>()) {
    Frame->Items = items;
}

int ScriptCommandCompletion::Add(const std::string &value) const {
    if (!Frame || !Frame->Active || !Frame->Items)
        return BML_ERROR_INVALID_HANDLE;
    if (Frame->Status != BML_OK)
        return Frame->Status;
    if (value.empty() || value.size() > Shell::Limits::MaxCompletionBytes ||
        (!BML::Detail::IsText(value) || !utils::IsValidUtf8(value)))
        return Frame->Status = BML_ERROR_INVALID_PARAMETER;
    if (Frame->Items->size() >= Shell::Limits::MaxCompletionCandidates)
        return Frame->Status = BML_ERROR_WOULD_BLOCK;
    try {
        Frame->Items->push_back(value);
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return Frame->Status = BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return Frame->Status = BML_ERROR_COMMAND_EXECUTION;
    }
}

int ScriptCommandCompletion::ReadCount(unsigned &out) const {
    if (!Frame || !Frame->Active || !Frame->Items)
        return BML_ERROR_INVALID_HANDLE;
    out = unsigned(Frame->Items->size());
    return BML_OK;
}

int ScriptCommandCompletion::ReadCandidate(unsigned index, std::string &out) const try {
    if (!Frame || !Frame->Active || !Frame->Items)
        return BML_ERROR_INVALID_HANDLE;
    if (index >= Frame->Items->size())
        return BML_ERROR_NOT_FOUND;
    out = (*Frame->Items)[index];
    return BML_OK;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}

int ScriptCommandCompletion::GetCount() const {
    unsigned n = 0;
    ReadCount(n);
    return int(n);
}

std::string ScriptCommandCompletion::At(int index) const {
    std::string out;
    if (index >= 0)
        ReadCandidate(unsigned(index), out);
    return out;
}

ScriptCommandRef::ScriptCommandRef(std::weak_ptr<ScriptCommandServiceState> state, std::string key,
                                   unsigned int generation)
    : m_State(std::move(state)), m_Key(std::move(key)), m_Generation(generation) {}

void ScriptCommandRef::AddRef() {
    ++m_RefCount;
}

void ScriptCommandRef::Release() {
    if (--m_RefCount == 0)
        delete this;
}

bool ScriptCommandRef::IsValid() const {
    std::optional<ScriptRuntimeAccess> access;
    if (Ticket) {
        access.emplace(*Ticket);
        if (access->Code() != BML_OK)
            return false;
    }
    std::shared_ptr<ScriptCommandServiceState> state = m_State.lock();
    if (!state || !state->Active)
        return false;
    if (Ticket && Ticket->Terminal)
        return false;
    auto it = state->Commands.find(m_Key);
    return it != state->Commands.end() && it->second->Generation == m_Generation;
}

std::string ScriptCommandRef::GetName() const {
    if (Ticket) {
        if (Ticket->Terminal)
            return {};
        ScriptRuntimeAccess access(*Ticket);
        if (access.Code() != BML_OK)
            return {};
    }
    std::shared_ptr<ScriptCommandServiceState> state = m_State.lock();
    if (!state || !state->Active)
        return {};
    auto it = state->Commands.find(m_Key);
    return it != state->Commands.end() && it->second->Generation == m_Generation ? it->second->Name
                                                                                 : std::string();
}

std::string ScriptCommandRef::GetAlias() const {
    if (Ticket) {
        if (Ticket->Terminal)
            return {};
        ScriptRuntimeAccess access(*Ticket);
        if (access.Code() != BML_OK)
            return {};
    }
    std::shared_ptr<ScriptCommandServiceState> state = m_State.lock();
    if (!state || !state->Active)
        return {};
    auto it = state->Commands.find(m_Key);
    return it != state->Commands.end() && it->second->Generation == m_Generation ? it->second->Alias
                                                                                 : std::string();
}

bool ScriptCommandRef::IsCheat() const {
    if (Ticket) {
        if (Ticket->Terminal)
            return false;
        ScriptRuntimeAccess access(*Ticket);
        if (access.Code() != BML_OK)
            return false;
    }
    std::shared_ptr<ScriptCommandServiceState> state = m_State.lock();
    if (!state || !state->Active)
        return false;
    auto it = state->Commands.find(m_Key);
    return it != state->Commands.end() && it->second->Generation == m_Generation &&
           it->second->Cheat;
}

bool ScriptCommandRef::IsEnabled() const {
    if (Ticket) {
        if (Ticket->Terminal)
            return false;
        ScriptRuntimeAccess access(*Ticket);
        if (access.Code() != BML_OK)
            return false;
    }
    std::shared_ptr<ScriptCommandServiceState> state = m_State.lock();
    if (!state || !state->Active)
        return false;
    auto it = state->Commands.find(m_Key);
    return it != state->Commands.end() && it->second->Generation == m_Generation &&
           it->second->Enabled;
}

int ScriptCommandRef::Read(CommandInfo &out) const try {
    if (!Ticket)
        return BML_ERROR_INVALID_HANDLE;
    ScriptRuntimeAccess access(*Ticket);
    if (access.Code() != BML_OK)
        return access.Code();
    auto state = m_State.lock();
    if (!state || !state->Active)
        return BML_ERROR_INVALID_HANDLE;
    auto it = state->Commands.find(m_Key);
    if (it == state->Commands.end() || it->second->Generation != m_Generation)
        return BML_ERROR_INVALID_HANDLE;
    if (Ticket->Terminal || it->second->Ticket != Ticket)
        return BML_ERROR_INVALID_HANDLE;
    const auto &e = *it->second;
    auto *record =
        state->Context->GetCommandContext().FindCommandByImplementation(e.Command.get());
    if (!record || record->UserData != e.Command.get())
        return BML_ERROR_INVALID_HANDLE;
    CommandInfo value = record->Info;
    out = std::move(value);
    return BML_OK;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}

int ScriptCommandRef::SetEnabled(bool enabled) try {
    if (!Ticket)
        return BML_ERROR_INVALID_HANDLE;
    ScriptRuntimeAccess access(*Ticket);
    if (access.Code() != BML_OK)
        return access.Code();
    auto state = m_State.lock();
    if (!state || !state->Active)
        return BML_ERROR_INVALID_HANDLE;
    auto it = state->Commands.find(m_Key);
    if (it == state->Commands.end() || it->second->Generation != m_Generation)
        return BML_ERROR_INVALID_HANDLE;
    if (Ticket->Terminal || it->second->Ticket != Ticket)
        return BML_ERROR_INVALID_HANDLE;
    if (!state->Context->SetCommandEnabled(it->second->Command.get(), enabled))
        return BML_ERROR_FAIL;
    it->second->Enabled = enabled;
    return BML_OK;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}

int ScriptCommandRef::Unregister() try {
    if (!Ticket)
        return BML_ERROR_INVALID_HANDLE;
    ScriptRuntimeAccess access(*Ticket, true);
    if (access.Code() != BML_OK)
        return access.Code();
    if (Ticket->Terminal)
        return BML_ERROR_INVALID_HANDLE;
    auto state = m_State.lock();
    if (!state || !state->Active || !state->Owner)
        return BML_ERROR_INVALID_HANDLE;
    if (!state->Owner->CommandsForAuthoring().Unregister(m_Key))
        return BML_ERROR_FAIL;
    Ticket->Terminal = true;
    return BML_OK;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}

ScriptCommandService::ScriptCommandService()
    : m_State(std::make_shared<ScriptCommandServiceState>()) {}

ScriptCommandService::~ScriptCommandService() {
    try {
        Release(nullptr);
    } catch (...) {
    }
}

bool ScriptCommandService::Bind(ModContext *context, ScriptMod *owner,
                                ScriptModContextView *contextView, bool staged) {
    if (m_State && !m_State->Active && !Release(nullptr))
        return false;
    if (!m_State) {
        try {
            m_State = std::make_shared<ScriptCommandServiceState>();
        } catch (const std::bad_alloc &) {
            return false;
        }
    }
    m_State->Context = context;
    m_State->Owner = owner;
    m_State->ContextView = contextView;
    m_State->Active = true;
    m_State->Accepting = true;
    m_State->Staged = staged;
    m_State->HostBound = (context != nullptr);
    return true;
}

void ScriptCommandService::PublishStaged() {
    if (!m_State)
        return;
    m_State->Staged = false;
    if (m_State->Context)
        m_State->Context->GetCommandContext().PublishCommands(m_State.get());
}

void ScriptCommandService::Freeze() {
    if (m_State)
        m_State->Accepting = false;
}

int ScriptCommandService::Register(const ScriptCommandDefinition &definition,
                                   asIScriptFunction *execute, asIScriptFunction *complete,
                                   ScriptCommandRef *&out) try {
    out = nullptr;
    if (!m_State || !m_State->Active || !m_State->Context || !m_State->Owner)
        return BML_ERROR_INVALID_HANDLE;
    if (!m_State->Accepting)
        return BML_ERROR_FROZEN;
    if (!execute)
        return BML_ERROR_INVALID_PARAMETER;

    bool returnsInt = true;
    if (!IsCommandExecuteSignature(execute, returnsInt)) {
        m_State->Owner->RecordScriptDiagnostic(MakeScriptDiagnostic(
            ScriptDiagnosticPhase::Runtime,
            "RegisterCommand requires BML::CommandAction or BML::CommandHandler."));
        return BML_ERROR_INVALID_PARAMETER;
    }
    if (complete && !IsCommandCompleteSignature(complete)) {
        m_State->Owner->RecordScriptDiagnostic(
            MakeScriptDiagnostic(ScriptDiagnosticPhase::Runtime,
                                 "RegisterCommand completion requires BML::CommandComplete."));
        return BML_ERROR_INVALID_PARAMETER;
    }

    ScriptCommandEntry entry;
    entry.Name = definition.Name;
    entry.Alias = definition.Alias;
    entry.Description = definition.Description;
    entry.Usage = definition.Usage;
    entry.Category = definition.Category;
    entry.Cheat = definition.Cheat;
    entry.Hidden = definition.Hidden;
    entry.Enabled = definition.Enabled;
    entry.ReturnsInt = returnsInt;

    if (!ValidateCommandNames(m_State->Owner, entry))
        return BML_ERROR_INVALID_PARAMETER;

    const std::string key = CommandContext::NormalizeCommandName(entry.Name.c_str());
    if (m_State->Commands.find(key) != m_State->Commands.end()) {
        m_State->Owner->RecordScriptDiagnostic(MakeScriptDiagnostic(
            ScriptDiagnosticPhase::Runtime,
            "Command name is already registered by this script mod: " + entry.Name));
        return BML_ERROR_INVALID_PARAMETER;
    }
    if (m_State->Context->GetCommandContext().HasCommand(entry.Name.c_str())) {
        m_State->Owner->RecordScriptDiagnostic(MakeScriptDiagnostic(
            ScriptDiagnosticPhase::Runtime, "Command name is already registered: " + entry.Name));
        return BML_ERROR_INVALID_PARAMETER;
    }
    if (!entry.Alias.empty() &&
        m_State->Context->GetCommandContext().HasCommand(entry.Alias.c_str())) {
        m_State->Owner->RecordScriptDiagnostic(MakeScriptDiagnostic(
            ScriptDiagnosticPhase::Runtime, "Command alias is already registered: " + entry.Alias));
        return BML_ERROR_INVALID_PARAMETER;
    }

    execute->AddRef();
    if (complete)
        complete->AddRef();
    entry.ExecuteMethod = execute;
    entry.CompleteMethod = complete;
    entry.OwnsFunctionRefs = true;
    entry.Generation = m_State->NextGeneration++;

    int code = BML_ERROR_FAIL;
    out = RegisterCommandEntry(
        m_State, key, std::move(entry),
        [&](const auto &stored, CommandInfo info) {
            return m_State->Context->GetCommandContext().RegisterCommand(
                m_State.get(), stored->Command.get(), std::move(info), stored, m_State->Staged);
        },
        &code);
    return code;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}

bool ScriptCommandService::Unregister(const std::string &name) {
    if (!m_State || !m_State->Context)
        return false;
    const std::string key = CommandContext::NormalizeCommandName(name.c_str());
    auto it = m_State->Commands.find(key);
    if (it == m_State->Commands.end())
        return false;

    const auto result = m_State->Context->GetCommandContext().UnregisterCommand(
        m_State.get(), it->second->Name.c_str());
    if (result != CommandContext::UnregisterResult::Success &&
        result != CommandContext::UnregisterResult::NotFound) {
        return false;
    }
    if (it->second->Ticket)
        it->second->Ticket->Terminal = true;
    m_State->Commands.erase(it);
    return true;
}

bool ScriptCommandService::Release(ScriptDiagnostic *diagnostic, bool *outRetryable) {
    if (outRetryable)
        *outRetryable = false;
    if (!m_State)
        return true;

    std::shared_ptr<ScriptCommandServiceState> releasedState = m_State;
    releasedState->Accepting = false;
    releasedState->Active = false;
    if (releasedState->HostBound && !releasedState->Context && !releasedState->Commands.empty()) {
        if (diagnostic)
            *diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Unload,
                                               "Command service lost host context before cleanup.");
        return false;
    }

    bool allRetryable = true;
    size_t failureCount = 0;
    std::string firstFailureReason;
    for (auto it = releasedState->Commands.begin(); it != releasedState->Commands.end();) {
        auto &entry = it->second;
        if (entry->ActiveCalls > 0) {
            ++failureCount;
            if (firstFailureReason.empty())
                firstFailureReason = "command '" + entry->Name + "' is currently executing";
            ++it;
            continue;
        }
        if (releasedState->Context) {
            const auto result = releasedState->Context->GetCommandContext().UnregisterCommand(
                releasedState.get(), entry->Name.c_str());
            if (result != CommandContext::UnregisterResult::Success &&
                result != CommandContext::UnregisterResult::NotFound) {
                ++failureCount;
                const bool retryable = (result == CommandContext::UnregisterResult::Busy);
                allRetryable = allRetryable && retryable;
                if (firstFailureReason.empty()) {
                    firstFailureReason =
                        result == CommandContext::UnregisterResult::Busy
                            ? "command '" + entry->Name + "' is busy"
                            : "command '" + entry->Name + "' failed to unregister";
                }
                ++it;
                continue;
            }
        }
        if (entry->Ticket)
            entry->Ticket->Terminal = true;
        it = releasedState->Commands.erase(it);
    }

    if (!releasedState->Commands.empty()) {
        if (outRetryable)
            *outRetryable = failureCount > 0 && allRetryable;
        if (diagnostic) {
            *diagnostic = MakeScriptDiagnostic(
                ScriptDiagnosticPhase::Unload,
                "Failed to unregister " + std::to_string(releasedState->Commands.size()) +
                    " script command(s)" +
                    (firstFailureReason.empty() ? "." : ": " + firstFailureReason + "."));
        }
        return false;
    }

    m_State.reset();
    return true;
}

size_t ScriptCommandService::GetActiveCount() const {
    return m_State && m_State->Active ? m_State->Commands.size() : 0;
}

#ifdef BML_TEST
ScriptCommandRef *ScriptCommandService::AddTestCommandForRelease(
    const std::string &name, const std::string &alias,
    std::function<void(const std::vector<std::string> &)> execute,
    std::function<bool()> registerHost) {
    if (!m_State || name.empty())
        return nullptr;
    m_State->Active = true;

    ScriptCommandEntry entry;
    entry.Name = name;
    entry.Alias = alias;
    entry.Enabled = true;
    entry.Generation = m_State->NextGeneration++;
    entry.TestExecute = std::move(execute);

    const std::string key = CommandContext::NormalizeCommandName(entry.Name.c_str());
    return RegisterCommandEntry(m_State, key, std::move(entry), [&](const auto &, CommandInfo) {
        return !registerHost || registerHost();
    });
}

bool ScriptCommandService::InvokeTestCommandForRelease(const std::string &name,
                                                       const std::vector<std::string> &args) {
    return InvokeTestCommand(m_State, CommandContext::NormalizeCommandName(name.c_str()), args);
}
#endif

} // namespace BML
