#include "ScriptEventService.h"

#include <mutex>
#include <new>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "AngelScriptImGuiBindings.h"
#include "Api/EventApi.h"
#include "Api/EventRegistry.h"
#include "Api/ModApi.h"
#include "BML/Detail/Api.hpp"
#include "Loader/ModContext.h"
#include "Loader/ModRecord.h"
#include "Loader/ModResourceRegistry.h"
#include "ScriptAngelScriptHandle.h"
#include "ScriptDiagnostic.h"
#include "ScriptFunctionSupport.h"
#include "ScriptMod.h"
#include "ScriptModContextView.h"
#include "ScriptModRuntime.h"

namespace BML {

namespace {

struct TrackedBinding {
    Api::EventFamily Family = Api::EventFamily::Game;
    asIScriptFunction *Callback = nullptr;
    std::shared_ptr<ScriptControlTicket> Ticket;
};

struct ScriptEventBinding {
    std::weak_ptr<ScriptEventServiceState> State;
    Api::EventFamily Family = Api::EventFamily::Game;
    bool WildcardGame = false;
    bool GuiTakesFrame = true;
    asIScriptFunction *Callback = nullptr;
    bool OwnsFunctionRef = false;
    std::function<bool(ScriptUiFrameView *, ScriptDiagnostic &)> EntryGuiInvoker;
    std::shared_ptr<ScriptControlTicket> Ticket;
    BML_EventHandle HostHandle = BML_EVENT_INVALID_HANDLE;
#ifdef BML_TEST
    std::function<void()> TestCallback;
#endif

    ScriptEventBinding() = default;
    ScriptEventBinding(const ScriptEventBinding &) = delete;
    ScriptEventBinding &operator=(const ScriptEventBinding &) = delete;

    ~ScriptEventBinding() {
        if (OwnsFunctionRef && Callback) {
            Callback->Release();
            Callback = nullptr;
            OwnsFunctionRef = false;
        }
    }
};

} // namespace

class ScriptEventServiceState {
public:
    mutable std::mutex Mutex;
    ModContext *Context = nullptr;
    ScriptMod *Owner = nullptr;
    ModRecord *OwnerRecord = nullptr;
    ScriptModRuntime *Runtime = nullptr;
    ScriptModContextView *ContextView = nullptr;
    Api::EventRegistry *Registry = nullptr;
    BML_ModContextHandle OwnerContext = 0;
    bool Active = false;
    bool Accepting = false;
    std::unordered_map<BML_EventHandle, TrackedBinding> ActiveBindings;
#ifdef BML_TEST
    // Declared so destruction runs TestRegistry -> TestResources -> TestOwnerRecord.
    std::unique_ptr<ModRecord> TestOwnerRecord;
    std::unique_ptr<ModResourceRegistry> TestResources;
    std::unique_ptr<Api::EventRegistry> TestRegistry;
#endif
};

namespace {

void BML_CDECL ReleaseScriptBinding(void *userData) noexcept {
    auto *binding = static_cast<ScriptEventBinding *>(userData);
    if (!binding)
        return;
    if (auto state = binding->State.lock()) {
        std::lock_guard<std::mutex> guard(state->Mutex);
        if (binding->HostHandle != BML_EVENT_INVALID_HANDLE)
            state->ActiveBindings.erase(binding->HostHandle);
    }
    if (binding->Ticket)
        binding->Ticket->Terminal = true;
    delete binding;
}

template <class WriteArgsFn>
int ExecuteScriptEventCallback(ScriptMod *owner,
                               asIScriptFunction *callback,
                               const char *failurePrefix,
                               WriteArgsFn &&writeArgs) noexcept {
    try {
        struct ArgsPayload {
            const std::decay_t<WriteArgsFn> *Writer;
        } argsPayload{&writeArgs};

        ScriptFunctionCall call;
        call.Function = callback;
        call.Object = nullptr;
        call.Owner = owner;
        call.Phase = ScriptDiagnosticPhase::Callback;
        call.FailurePrefix = failurePrefix;
        call.InvalidStateMessage = "Event listener has invalid runtime state.";
        call.ContextFailureMessage = "Unable to create AngelScript context for event listener.";
        call.SuspendedMessage = "script event listener suspended";
        call.WriteArgs = [](asIScriptContext *ctx, void *userdata) -> int {
            auto *p = static_cast<ArgsPayload *>(userdata);
            return (*p->Writer)(ctx);
        };
        call.UserData = &argsPayload;

        ScriptDiagnostic diagnostic;
        if (!ExecuteScriptFunction(call, diagnostic)) {
            if (owner)
                owner->ReportCallbackFailure(diagnostic);
            return BML_ERROR_SCRIPT_EXECUTION;
        }
        return BML_OK;
    } catch (...) {
        if (owner) {
            owner->ReportCallbackFailure(MakeScriptDiagnostic(
                ScriptDiagnosticPhase::Callback,
                std::string(failurePrefix ? failurePrefix : "Event listener failed") +
                    ": unexpected host exception."));
        }
        return BML_ERROR_SCRIPT_EXECUTION;
    }
}

int InvokeScriptBinding(void *userData, BML_ModContextHandle, const void *payload) noexcept {
    auto *binding = static_cast<ScriptEventBinding *>(userData);
    if (!binding || !payload)
        return BML_OK;

    auto state = binding->State.lock();
    if (!state)
        return BML_OK;

    ScriptMod *owner = nullptr;
    ScriptModContextView *contextView = nullptr;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        if (!state->Active)
            return BML_OK;
        owner = state->Owner;
        contextView = state->ContextView;
    }

#ifdef BML_TEST
    if (binding->TestCallback) {
        try {
            binding->TestCallback();
            return BML_OK;
        } catch (...) {
            return BML_ERROR_FAIL;
        }
    }
#endif

    if ((!binding->Callback && !binding->EntryGuiInvoker) || !contextView)
        return BML_OK;

    struct CallScopeGuard {
        ScriptMod *Owner = nullptr;
        bool Entered = false;
        explicit CallScopeGuard(ScriptMod *mod) : Owner(mod) {
            if (Owner)
                Entered = Owner->EnterScriptCall();
        }
        ~CallScopeGuard() {
            if (Owner && Entered)
                Owner->LeaveScriptCall();
        }
    } callScope(owner);

    if (owner) {
        if (!callScope.Entered)
            return BML_OK;
        if (!owner->CanDispatchScriptCallback())
            return BML_OK;
    }

    switch (binding->Family) {
    case Api::EventFamily::Game: {
        const auto &game = *static_cast<const BML_GameEventPayload *>(payload);
        const ScriptGameEvent scriptEvent = static_cast<ScriptGameEvent>(game.Event);
        return ExecuteScriptEventCallback(
            owner, binding->Callback, GetScriptGameEventName(static_cast<int>(scriptEvent)),
            [contextView, wildcard = binding->WildcardGame,
             scriptEvent](asIScriptContext *ctx) -> int {
                int code = ctx->SetArgObject(0, contextView);
                if (code >= 0 && wildcard)
                    code = ctx->SetArgDWord(1, static_cast<asDWORD>(scriptEvent));
                return code;
            });
    }
    case Api::EventFamily::Cheat: {
        const auto &cheat = *static_cast<const BML_CheatEvent *>(payload);
        ScriptCheatEventView view(cheat.Enabled != 0);
        return ExecuteScriptEventCallback(
            owner, binding->Callback, "OnCheatChanged listener failed",
            [contextView, &view](asIScriptContext *ctx) -> int {
                int code = ctx->SetArgObject(0, contextView);
                if (code >= 0)
                    code = ctx->SetArgObject(1, &view);
                return code;
            });
    }
    case Api::EventFamily::LoadObject: {
        const auto &loadObj = *static_cast<const BML_LoadObjectEvent *>(payload);
        ScriptLoadObjectEventView view(loadObj);
        return ExecuteScriptEventCallback(
            owner, binding->Callback, "OnLoadObject listener failed",
            [contextView, &view](asIScriptContext *ctx) -> int {
                int code = ctx->SetArgObject(0, contextView);
                if (code >= 0)
                    code = ctx->SetArgObject(1, &view);
                return code;
            });
    }
    case Api::EventFamily::LoadScript: {
        const auto &loadScript = *static_cast<const BML_LoadScriptEvent *>(payload);
        ScriptLoadScriptEventView view(loadScript);
        return ExecuteScriptEventCallback(
            owner, binding->Callback, "OnLoadScript listener failed",
            [contextView, &view](asIScriptContext *ctx) -> int {
                int code = ctx->SetArgObject(0, contextView);
                if (code >= 0)
                    code = ctx->SetArgObject(1, &view);
                return code;
            });
    }
    case Api::EventFamily::Command: {
        const auto &cmd = *static_cast<const BML_CommandEvent *>(payload);
        ScriptCommandEventView view(cmd);
        const char *prefix = (cmd.Phase == BML_COMMAND_EVENT_PRE)
                                 ? "OnPreCommand listener failed"
                                 : "OnPostCommand listener failed";
        return ExecuteScriptEventCallback(
            owner, binding->Callback, prefix, [contextView, &view](asIScriptContext *ctx) -> int {
                int code = ctx->SetArgObject(0, contextView);
                if (code >= 0)
                    code = ctx->SetArgObject(1, &view);
                return code;
            });
    }
    case Api::EventFamily::Config: {
        const auto &cfg = *static_cast<const BML_ConfigEvent *>(payload);
        ScriptConfigEventView view(cfg, contextView->RuntimeScope());
        return ExecuteScriptEventCallback(
            owner, binding->Callback, "OnConfigChanged listener failed",
            [contextView, &view](asIScriptContext *ctx) -> int {
                int code = ctx->SetArgObject(0, contextView);
                if (code >= 0)
                    code = ctx->SetArgObject(1, &view);
                return code;
            });
    }
    case Api::EventFamily::Physicalize: {
        const auto &phys = *static_cast<const BML_PhysicalizeEvent *>(payload);
        ScriptPhysicalizeEventView view(phys);
        return ExecuteScriptEventCallback(
            owner, binding->Callback, "OnPhysicalize listener failed",
            [contextView, &view](asIScriptContext *ctx) -> int {
                int code = ctx->SetArgObject(0, contextView);
                if (code >= 0)
                    code = ctx->SetArgObject(1, &view);
                return code;
            });
    }
    case Api::EventFamily::Unphysicalize: {
        const auto &obj = *static_cast<const BML_ObjectEvent *>(payload);
        ScriptObjectEventView view(obj);
        return ExecuteScriptEventCallback(
            owner, binding->Callback, "OnUnphysicalize listener failed",
            [contextView, &view](asIScriptContext *ctx) -> int {
                int code = ctx->SetArgObject(0, contextView);
                if (code >= 0)
                    code = ctx->SetArgObject(1, &view);
                return code;
            });
    }
    case Api::EventFamily::UiDraw: {
        const auto &draw = *static_cast<const BML_GUIEvent *>(payload);
        ScriptUiFrameView view(
            draw, contextView ? contextView->RuntimeScope() : std::weak_ptr<ScriptRuntimeScope>{});
        struct InvalidateGuard {
            ScriptUiFrameView &View;
            ~InvalidateGuard() { View.Invalidate(); }
        } invalidateGuard{view};
        ScriptCurrentModScope currentMod(owner);
        BMLImGuiASCallbackRecoveryScope recovery;
        recovery.Begin();
        int status = BML_OK;
        if (binding->EntryGuiInvoker) {
            try {
                ScriptDiagnostic diagnostic;
                if (!binding->EntryGuiInvoker(&view, diagnostic)) {
                    if (owner)
                        owner->ReportCallbackFailure(diagnostic);
                    status = BML_ERROR_SCRIPT_EXECUTION;
                }
            } catch (...) {
                if (owner) {
                    try {
                        owner->ReportCallbackFailure(MakeScriptDiagnostic(
                            ScriptDiagnosticPhase::Callback,
                            "OnGUI failed: unexpected host exception."));
                    } catch (...) {
                    }
                }
                status = BML_ERROR_SCRIPT_EXECUTION;
            }
        } else if (binding->GuiTakesFrame) {
            status = ExecuteScriptEventCallback(
                owner, binding->Callback, "OnGUI listener failed",
                [contextView, &view](asIScriptContext *ctx) -> int {
                    int code = ctx->SetArgObject(0, contextView);
                    if (code >= 0)
                        code = ctx->SetArgObject(1, &view);
                    return code;
                });
        } else {
            status = ExecuteScriptEventCallback(
                owner, binding->Callback, "OnGUI listener failed",
                [contextView](asIScriptContext *ctx) -> int {
                    return ctx->SetArgObject(0, contextView);
                });
        }
        recovery.End(owner ? owner->GetID() : nullptr, "OnGUI");
        return status;
    }
    default:
        return BML_OK;
    }
}

bool HasGUISignature(asIScriptFunction *callback) {
    if (!callback)
        return false;
    const ScriptFunctionParam params[] = {
        {"BML::Context", asTM_INREF | asTM_CONST},
        {"BML::UiFrame", asTM_INOUTREF},
    };
    return ScriptFunctionHasSignature(callback, asTYPEID_VOID, params, 2);
}

bool HasContextAndEventSignature(asIScriptFunction *callback, const char *eventTypeDecl) {
    if (!callback)
        return false;
    const ScriptFunctionParam params[] = {
        {"BML::Context", asTM_INREF | asTM_CONST},
        {eventTypeDecl, asTM_INREF | asTM_CONST},
    };
    return ScriptFunctionHasSignature(callback, asTYPEID_VOID, params, 2);
}

bool HasGameEventSignature(asIScriptFunction *callback, bool wildcard) {
    if (!callback)
        return false;
    if (wildcard) {
        const ScriptFunctionParam params[] = {
            {"BML::Context", asTM_INREF | asTM_CONST},
            {"BML::GameEvent", 0},
        };
        return ScriptFunctionHasSignature(callback, asTYPEID_VOID, params, 2);
    }
    const ScriptFunctionParam params[] = {
        {"BML::Context", asTM_INREF | asTM_CONST},
    };
    return ScriptFunctionHasSignature(callback, asTYPEID_VOID, params, 1);
}

int CancelTrackedHandle(const std::shared_ptr<ScriptEventServiceState> &state,
                        BML_EventHandle hostHandle) {
    if (!state || hostHandle == BML_EVENT_INVALID_HANDLE)
        return BML_ERROR_INVALID_HANDLE;

    Api::EventRegistry *registry = nullptr;
    BML_ModContextHandle ownerContext = 0;
    bool isMainThread = true;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        if (!state->Active || !state->Registry || state->OwnerContext == 0)
            return BML_ERROR_INVALID_HANDLE;
        const auto it = state->ActiveBindings.find(hostHandle);
        if (it == state->ActiveBindings.end())
            return BML_ERROR_INVALID_HANDLE;
        if (it->second.Ticket)
            it->second.Ticket->Terminal = true;
        state->ActiveBindings.erase(it);
        registry = state->Registry;
        ownerContext = state->OwnerContext;
        if (state->Context)
            isMainThread = state->Context->IsMainThread();
    }

    const int status = registry->Unsubscribe(ownerContext, hostHandle);
    if (status == BML_OK && isMainThread)
        (void)registry->Resources().PumpFinalReleases();
    return status;
}

int RegisterScriptBinding(
    const std::shared_ptr<ScriptEventServiceState> &state,
    Api::EventFamily family,
    uint32_t filterCode,
    bool wildcardGame,
    asIScriptFunction *callback,
    bool guiTakesFrame,
    std::function<bool(ScriptUiFrameView *, ScriptDiagnostic &)> entryGuiInvoker,
    ScriptEventHandle **outHandle) {
    if (outHandle)
        *outHandle = nullptr;
    if (!state)
        return BML_ERROR_INVALID_HANDLE;
    if (!callback && !entryGuiInvoker)
        return BML_ERROR_INVALID_PARAMETER;

    ModContext *context = nullptr;
    ModRecord *ownerRecord = nullptr;
    Api::EventRegistry *registry = nullptr;
    BML_ModContextHandle ownerContext = 0;
    std::shared_ptr<ScriptRuntimeScope> authorScope;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        if (!state->Active || !state->Context || !state->Owner || !state->OwnerRecord ||
            !state->Registry || state->OwnerContext == 0) {
            return BML_ERROR_INVALID_HANDLE;
        }
        if (!state->Accepting)
            return BML_ERROR_FROZEN;
        context = state->Context;
        ownerRecord = state->OwnerRecord;
        registry = state->Registry;
        ownerContext = state->OwnerContext;
        authorScope = state->ContextView ? state->ContextView->RuntimeScope().lock() : nullptr;
    }

    if (!context->IsMainThread())
        return BML_ERROR_WRONG_THREAD;
    if (!Api::AcceptsModWork(*context, *ownerRecord))
        return BML_ERROR_FROZEN;

    auto *binding = new (std::nothrow) ScriptEventBinding();
    if (!binding)
        return BML_ERROR_OUT_OF_MEMORY;
    binding->State = state;
    binding->Family = family;
    binding->WildcardGame = wildcardGame;
    binding->GuiTakesFrame = guiTakesFrame;
    if (callback) {
        callback->AddRef();
        binding->Callback = callback;
        binding->OwnsFunctionRef = true;
    } else {
        binding->EntryGuiInvoker = std::move(entryGuiInvoker);
    }
    binding->Ticket = std::make_shared<ScriptControlTicket>(authorScope);

    Api::EventRegistry::RegisterRequest req;
    req.Family = family;
    req.Owner = ownerRecord;
    req.OwnerContext = ownerContext;
    req.FilterCode = filterCode;
    req.IsScript = true;
    req.Script = &InvokeScriptBinding;
    req.UserData = binding;
    req.Release = &ReleaseScriptBinding;

    BML_EventHandle hostHandle = BML_EVENT_INVALID_HANDLE;
    const int regStatus = registry->Register(std::move(req), hostHandle);
    if (regStatus != BML_OK) {
        delete binding;
        return regStatus;
    }
    binding->HostHandle = hostHandle;

    ScriptEventHandle *handle = nullptr;
    if (outHandle) {
        handle = new (std::nothrow) ScriptEventHandle(state, hostHandle);
        if (!handle) {
            (void)registry->Unsubscribe(ownerContext, hostHandle);
            (void)registry->Resources().PumpFinalReleases();
            return BML_ERROR_OUT_OF_MEMORY;
        }
        handle->Ticket = binding->Ticket;
    }

    int raceErr = BML_OK;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        if (!state->Active || !state->Accepting || state->Registry != registry ||
            state->OwnerContext != ownerContext) {
            raceErr = state->Active ? BML_ERROR_FROZEN : BML_ERROR_INVALID_HANDLE;
        } else {
            state->ActiveBindings.emplace(hostHandle,
                                          TrackedBinding{family, callback, binding->Ticket});
        }
    }
    if (raceErr != BML_OK) {
        delete handle;
        (void)registry->Unsubscribe(ownerContext, hostHandle);
        (void)registry->Resources().PumpFinalReleases();
        return raceErr;
    }

    if (outHandle)
        *outHandle = handle;
    return BML_OK;
}

int SubscribeScriptEvent(const std::shared_ptr<ScriptEventServiceState> &state,
                         Api::EventFamily family,
                         uint32_t filterCode,
                         bool wildcardGame,
                         asIScriptFunction *callback,
                         ScriptEventHandle *&outHandle,
                         bool guiTakesFrame = true) {
    return RegisterScriptBinding(state, family, filterCode, wildcardGame, callback, guiTakesFrame,
                                 {}, &outHandle);
}

bool MatchesScriptCallback(const asIScriptFunction *registered,
                           const asIScriptFunction *target,
                           const void *expectedObject) {
    if (!registered || !target)
        return false;
    if (registered == target)
        return expectedObject == nullptr;
    if (registered->GetFuncType() != asFUNC_DELEGATE)
        return false;
    if (expectedObject != nullptr && registered->GetDelegateObject() != expectedObject)
        return false;
    const asIScriptFunction *delegateFn = registered->GetDelegateFunction();
    if (!delegateFn)
        return false;
    if (delegateFn == target)
        return true;
    const asITypeInfo *regType = delegateFn->GetObjectType();
    const asITypeInfo *targetType = target->GetObjectType();
    if (!regType || regType != targetType)
        return false;
    const char *regDecl = delegateFn->GetDeclaration(true, true, false);
    const char *targetDecl = target->GetDeclaration(true, true, false);
    return regDecl && targetDecl && std::string(regDecl) == targetDecl;
}

} // namespace

ScriptEventHandle::ScriptEventHandle(std::weak_ptr<ScriptEventServiceState> state,
                                     BML_EventHandle hostHandle)
    : m_State(std::move(state)), m_HostHandle(hostHandle) {}

void ScriptEventHandle::AddRef() {
    ++m_RefCount;
}

void ScriptEventHandle::Release() {
    if (--m_RefCount == 0)
        delete this;
}

bool ScriptEventHandle::IsValid() const {
    if (!Ticket || m_HostHandle == BML_EVENT_INVALID_HANDLE)
        return false;
    ScriptRuntimeAccess access(*Ticket);
    if (access.Code() != BML_OK)
        return false;
    auto state = m_State.lock();
    if (!state)
        return false;
    std::lock_guard<std::mutex> guard(state->Mutex);
    if (!state->Active || !state->Registry || state->OwnerContext == 0)
        return false;
    return state->ActiveBindings.find(m_HostHandle) != state->ActiveBindings.end() &&
           state->Registry->IsHandleActive(state->OwnerContext, m_HostHandle);
}

int ScriptEventHandle::Cancel() try {
    if (!Ticket)
        return BML_ERROR_INVALID_HANDLE;
    ScriptRuntimeAccess access(*Ticket, true);
    if (access.Code() != BML_OK)
        return access.Code();
    if (Ticket->Terminal)
        return BML_ERROR_INVALID_HANDLE;
    auto state = m_State.lock();
    if (!state)
        return BML_ERROR_INVALID_HANDLE;
    const int code = CancelTrackedHandle(state, m_HostHandle);
    if (code == BML_OK)
        Ticket->Terminal = true;
    return code;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}

ScriptEventService::ScriptEventService()
    : m_State(std::make_shared<ScriptEventServiceState>()) {}

ScriptEventService::~ScriptEventService() {
    try {
        (void)Release();
    } catch (...) {
    }
}

bool ScriptEventService::Bind(ModContext *context,
                              ScriptMod *owner,
                              ScriptModRuntime *runtime,
                              ScriptModContextView *contextView) {
    if (!Release())
        return false;
    try {
        m_State = std::make_shared<ScriptEventServiceState>();
    } catch (const std::bad_alloc &) {
        return false;
    }

    Api::EventRegistry *registry = nullptr;
    ModRecord *ownerRecord = nullptr;
    BML_ModContextHandle ownerContext = 0;

    if (context) {
        if (!owner || !contextView)
            return false;
        auto authorScope = contextView->RuntimeScope().lock();
        if (!authorScope || authorScope->Context == 0)
            return false;
        registry = &context->GetEventApi().Registry();
        ownerRecord = &owner->Registration();
        ownerContext = authorScope->Context;
    } else {
#ifdef BML_TEST
        m_State->TestOwnerRecord = std::make_unique<ModRecord>(nullptr);
        m_State->TestResources = std::make_unique<ModResourceRegistry>();
        m_State->TestRegistry = std::make_unique<Api::EventRegistry>(*m_State->TestResources);
        if (m_State->TestResources->IssueOwner("test.script", m_State->TestOwnerRecord.get(),
                                               nullptr, 1, OwnerKind::Script,
                                               ownerContext) != BML_OK) {
            return false;
        }
        registry = m_State->TestRegistry.get();
        ownerRecord = m_State->TestOwnerRecord.get();
#else
        return false;
#endif
    }

    std::lock_guard<std::mutex> guard(m_State->Mutex);
    m_State->Context = context;
    m_State->Owner = owner;
    m_State->OwnerRecord = ownerRecord;
    m_State->Runtime = runtime;
    m_State->ContextView = contextView;
    m_State->Registry = registry;
    m_State->OwnerContext = ownerContext;
    m_State->Active = true;
    m_State->Accepting = true;
    return true;
}

void ScriptEventService::Freeze() {
    std::shared_ptr<ScriptEventServiceState> state = m_State;
    if (!state)
        return;

    Api::EventRegistry *registry = nullptr;
    BML_ModContextHandle ownerContext = 0;
    bool isMainThread = true;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        state->Accepting = false;
        for (auto &entry : state->ActiveBindings) {
            if (entry.second.Ticket)
                entry.second.Ticket->Terminal = true;
        }
        state->ActiveBindings.clear();
        registry = state->Registry;
        ownerContext = state->OwnerContext;
        if (state->Context)
            isMainThread = state->Context->IsMainThread();
    }

    if (registry && ownerContext != 0) {
        registry->CancelContext(ownerContext);
        if (isMainThread)
            (void)registry->Resources().PumpFinalReleases();
    }
}

bool ScriptEventService::Release(bool *outRetryable, std::string *outDiagnostic) {
    if (outRetryable)
        *outRetryable = false;
    if (outDiagnostic)
        outDiagnostic->clear();

    std::shared_ptr<ScriptEventServiceState> state = m_State;
    if (!state)
        return true;

    Api::EventRegistry *registry = nullptr;
    BML_ModContextHandle ownerContext = 0;
    bool isMainThread = true;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        state->Accepting = false;
        state->Active = false;
        for (auto &entry : state->ActiveBindings) {
            if (entry.second.Ticket)
                entry.second.Ticket->Terminal = true;
        }
        state->ActiveBindings.clear();
        registry = state->Registry;
        ownerContext = state->OwnerContext;
        if (state->Context)
            isMainThread = state->Context->IsMainThread();
    }

    if (registry && ownerContext != 0) {
        registry->CancelContext(ownerContext);
        if (isMainThread)
            (void)registry->Resources().PumpFinalReleases();
        if (registry->HasLiveEntriesForContext(ownerContext)) {
            if (outRetryable)
                *outRetryable = true;
            if (outDiagnostic)
                *outDiagnostic = "Script event listeners still have active in-flight dispatch leases.";
            return false;
        }
    }

    std::lock_guard<std::mutex> guard(state->Mutex);
    state->Context = nullptr;
    state->Owner = nullptr;
    state->OwnerRecord = nullptr;
    state->Runtime = nullptr;
    state->ContextView = nullptr;
    state->Registry = nullptr;
    state->OwnerContext = 0;
#ifdef BML_TEST
    state->TestRegistry.reset();
    state->TestResources.reset();
    state->TestOwnerRecord.reset();
#endif
    return true;
}

int ScriptEventService::On(ScriptGameEvent event,
                           asIScriptFunction *callback,
                           ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (event < 0 || event >= ScriptGameEventCount || !HasGameEventSignature(callback, false))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, Api::EventFamily::Game, static_cast<uint32_t>(event),
                                false, callback, outHandle);
}

int ScriptEventService::OnAnyGameEvent(asIScriptFunction *callback,
                                       ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!HasGameEventSignature(callback, true))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, Api::EventFamily::Game, BML_GAME_EVENT_ANY, true,
                                callback, outHandle);
}

int ScriptEventService::OnCheatChanged(asIScriptFunction *callback,
                                       ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!HasContextAndEventSignature(callback, "BML::CheatEvent"))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, Api::EventFamily::Cheat, 0, false, callback, outHandle);
}

int ScriptEventService::OnLoadObject(asIScriptFunction *callback,
                                     ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!HasContextAndEventSignature(callback, "BML::LoadObjectEvent"))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, Api::EventFamily::LoadObject, 0, false, callback,
                                outHandle);
}

int ScriptEventService::OnLoadScript(asIScriptFunction *callback,
                                     ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!HasContextAndEventSignature(callback, "BML::LoadScriptEvent"))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, Api::EventFamily::LoadScript, 0, false, callback,
                                outHandle);
}

int ScriptEventService::OnCommand(asIScriptFunction *callback, ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!HasContextAndEventSignature(callback, "BML::CommandEvent"))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, Api::EventFamily::Command, BML_COMMAND_EVENT_PHASE_ANY,
                                false, callback, outHandle);
}

int ScriptEventService::OnPreCommand(asIScriptFunction *callback,
                                     ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!HasContextAndEventSignature(callback, "BML::CommandEvent"))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, Api::EventFamily::Command, BML_COMMAND_EVENT_PRE, false,
                                callback, outHandle);
}

int ScriptEventService::OnPostCommand(asIScriptFunction *callback,
                                      ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!HasContextAndEventSignature(callback, "BML::CommandEvent"))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, Api::EventFamily::Command, BML_COMMAND_EVENT_POST, false,
                                callback, outHandle);
}

int ScriptEventService::OnConfigChanged(asIScriptFunction *callback,
                                        ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!HasContextAndEventSignature(callback, "BML::ConfigEvent"))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, Api::EventFamily::Config, 0, false, callback, outHandle);
}

int ScriptEventService::OnPhysicalize(asIScriptFunction *callback,
                                      ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!HasContextAndEventSignature(callback, "BML::PhysicalizeEvent"))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, Api::EventFamily::Physicalize, 0, false, callback,
                                outHandle);
}

int ScriptEventService::OnUnphysicalize(asIScriptFunction *callback,
                                        ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!HasContextAndEventSignature(callback, "BML::ObjectEvent"))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, Api::EventFamily::Unphysicalize, 0, false, callback,
                                outHandle);
}

int ScriptEventService::OnGUI(asIScriptFunction *callback, ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (HasGUISignature(callback)) {
        return SubscribeScriptEvent(m_State, Api::EventFamily::UiDraw, 0, false, callback,
                                    outHandle, true);
    }
    if (HasGameEventSignature(callback, false)) {
        return SubscribeScriptEvent(m_State, Api::EventFamily::UiDraw, 0, false, callback,
                                    outHandle, false);
    }
    return BML_ERROR_INVALID_PARAMETER;
}

int ScriptEventService::RegisterEntryGUI(
    std::function<bool(ScriptUiFrameView *, ScriptDiagnostic &)> invoker) {
    return RegisterScriptBinding(m_State, Api::EventFamily::UiDraw, 0, false, nullptr, true,
                                 std::move(invoker), nullptr);
}

bool ScriptEventService::HasRegisteredDelegate(const asIScriptFunction *callback) const {
    if (!callback || !m_State)
        return false;
    std::lock_guard<std::mutex> guard(m_State->Mutex);
    for (const auto &entry : m_State->ActiveBindings) {
        if (MatchesScriptCallback(entry.second.Callback, callback, nullptr))
            return true;
    }
    return false;
}

bool ScriptEventService::HasRegisteredGUIDelegate(const asIScriptFunction *callback,
                                                  const void *expectedObject) const {
    if (!callback || !m_State)
        return false;
    std::lock_guard<std::mutex> guard(m_State->Mutex);
    for (const auto &entry : m_State->ActiveBindings) {
        if (entry.second.Family != Api::EventFamily::UiDraw)
            continue;
        if (MatchesScriptCallback(entry.second.Callback, callback, expectedObject))
            return true;
    }
    return false;
}

size_t ScriptEventService::GetListenerCount() const {
    if (!m_State)
        return 0;
    std::lock_guard<std::mutex> guard(m_State->Mutex);
    return m_State->ActiveBindings.size();
}

#ifdef BML_TEST
int ScriptEventService::AddTestGameEventListener(ScriptGameEvent event,
                                                 bool wildcard,
                                                 std::function<void()> callback,
                                                 ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!m_State)
        return BML_ERROR_INVALID_HANDLE;
    if (!callback)
        return BML_ERROR_INVALID_PARAMETER;
    if (!wildcard && (event < 0 || event >= ScriptGameEventCount))
        return BML_ERROR_INVALID_PARAMETER;

    Api::EventRegistry *registry = nullptr;
    ModRecord *ownerRecord = nullptr;
    BML_ModContextHandle ownerContext = 0;
    std::shared_ptr<ScriptRuntimeScope> authorScope;
    {
        std::lock_guard<std::mutex> guard(m_State->Mutex);
        if (!m_State->Active || !m_State->Registry || !m_State->OwnerRecord ||
            m_State->OwnerContext == 0) {
            return BML_ERROR_INVALID_HANDLE;
        }
        if (!m_State->Accepting)
            return BML_ERROR_FROZEN;
        registry = m_State->Registry;
        ownerRecord = m_State->OwnerRecord;
        ownerContext = m_State->OwnerContext;
        authorScope = m_State->ContextView ? m_State->ContextView->RuntimeScope().lock() : nullptr;
    }

    auto *binding = new (std::nothrow) ScriptEventBinding();
    if (!binding)
        return BML_ERROR_OUT_OF_MEMORY;
    binding->State = m_State;
    binding->Family = Api::EventFamily::Game;
    binding->WildcardGame = wildcard;
    binding->TestCallback = std::move(callback);
    binding->Ticket = std::make_shared<ScriptControlTicket>(authorScope);

    Api::EventRegistry::RegisterRequest req;
    req.Family = Api::EventFamily::Game;
    req.Owner = ownerRecord;
    req.OwnerContext = ownerContext;
    req.FilterCode = wildcard ? BML_GAME_EVENT_ANY : static_cast<uint32_t>(event);
    req.IsScript = true;
    req.Script = &InvokeScriptBinding;
    req.UserData = binding;
    req.Release = &ReleaseScriptBinding;

    BML_EventHandle hostHandle = BML_EVENT_INVALID_HANDLE;
    const int regStatus = registry->Register(std::move(req), hostHandle);
    if (regStatus != BML_OK) {
        delete binding;
        return regStatus;
    }
    binding->HostHandle = hostHandle;

    auto *handle = new (std::nothrow) ScriptEventHandle(m_State, hostHandle);
    if (!handle) {
        (void)registry->Unsubscribe(ownerContext, hostHandle);
        (void)registry->Resources().PumpFinalReleases();
        return BML_ERROR_OUT_OF_MEMORY;
    }
    handle->Ticket = binding->Ticket;

    int raceErr = BML_OK;
    {
        std::lock_guard<std::mutex> guard(m_State->Mutex);
        if (!m_State->Active || !m_State->Accepting) {
            raceErr = m_State->Active ? BML_ERROR_FROZEN : BML_ERROR_INVALID_HANDLE;
        } else {
            m_State->ActiveBindings.emplace(
                hostHandle, TrackedBinding{Api::EventFamily::Game, nullptr, binding->Ticket});
        }
    }
    if (raceErr != BML_OK) {
        delete handle;
        (void)registry->Unsubscribe(ownerContext, hostHandle);
        (void)registry->Resources().PumpFinalReleases();
        return raceErr;
    }

    outHandle = handle;
    return BML_OK;
}

bool ScriptEventService::DispatchGameEvent(ScriptGameEvent event) {
    if (!m_State)
        return true;

    Api::EventRegistry *registry = nullptr;
    ModRecord *ownerRecord = nullptr;
    {
        std::lock_guard<std::mutex> guard(m_State->Mutex);
        if (!m_State->Active || !m_State->Registry || !m_State->OwnerRecord)
            return true;
        registry = m_State->Registry;
        ownerRecord = m_State->OwnerRecord;
    }

    const BML_GameEventPayload payload{sizeof(BML_GameEventPayload), static_cast<uint32_t>(event)};
    std::vector<std::shared_ptr<Api::EventRegistry::Entry>> candidates;
    registry->SnapshotOwnerCandidates(Api::EventFamily::Game, ownerRecord, candidates);

    bool ok = true;
    auto &resources = registry->Resources();
    for (const auto &entry : candidates) {
        if (!Api::EventRegistry::MatchesFilter(*entry, &payload))
            continue;
        ModResourceRegistry::DispatchLease lease;
        if (!resources.TryEnterDispatch(entry->Token, lease))
            continue;
        int status = BML_ERROR_FAIL;
        try {
            status = Api::EventRegistry::InvokeEntry(*entry, &payload);
        } catch (...) {
        }
        lease.Release();
        if (status != BML_OK) {
            ok = false;
            break;
        }
    }
    (void)resources.PumpFinalReleases();
    return ok;
}

int ScriptEventService::AddTestGUIListener(std::function<void()> callback,
                                           ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!m_State)
        return BML_ERROR_INVALID_HANDLE;
    if (!callback)
        return BML_ERROR_INVALID_PARAMETER;

    Api::EventRegistry *registry = nullptr;
    ModRecord *ownerRecord = nullptr;
    BML_ModContextHandle ownerContext = 0;
    std::shared_ptr<ScriptRuntimeScope> authorScope;
    {
        std::lock_guard<std::mutex> guard(m_State->Mutex);
        if (!m_State->Active || !m_State->Registry || !m_State->OwnerRecord ||
            m_State->OwnerContext == 0) {
            return BML_ERROR_INVALID_HANDLE;
        }
        if (!m_State->Accepting)
            return BML_ERROR_FROZEN;
        registry = m_State->Registry;
        ownerRecord = m_State->OwnerRecord;
        ownerContext = m_State->OwnerContext;
        authorScope = m_State->ContextView ? m_State->ContextView->RuntimeScope().lock() : nullptr;
    }

    auto *binding = new (std::nothrow) ScriptEventBinding();
    if (!binding)
        return BML_ERROR_OUT_OF_MEMORY;
    binding->State = m_State;
    binding->Family = Api::EventFamily::UiDraw;
    binding->TestCallback = std::move(callback);
    binding->Ticket = std::make_shared<ScriptControlTicket>(authorScope);

    Api::EventRegistry::RegisterRequest req;
    req.Family = Api::EventFamily::UiDraw;
    req.Owner = ownerRecord;
    req.OwnerContext = ownerContext;
    req.FilterCode = 0;
    req.IsScript = true;
    req.Script = &InvokeScriptBinding;
    req.UserData = binding;
    req.Release = &ReleaseScriptBinding;

    BML_EventHandle hostHandle = BML_EVENT_INVALID_HANDLE;
    const int regStatus = registry->Register(std::move(req), hostHandle);
    if (regStatus != BML_OK) {
        delete binding;
        return regStatus;
    }
    binding->HostHandle = hostHandle;

    auto *handle = new (std::nothrow) ScriptEventHandle(m_State, hostHandle);
    if (!handle) {
        (void)registry->Unsubscribe(ownerContext, hostHandle);
        (void)registry->Resources().PumpFinalReleases();
        return BML_ERROR_OUT_OF_MEMORY;
    }
    handle->Ticket = binding->Ticket;

    int raceErr = BML_OK;
    {
        std::lock_guard<std::mutex> guard(m_State->Mutex);
        if (!m_State->Active || !m_State->Accepting) {
            raceErr = m_State->Active ? BML_ERROR_FROZEN : BML_ERROR_INVALID_HANDLE;
        } else {
            m_State->ActiveBindings.emplace(
                hostHandle, TrackedBinding{Api::EventFamily::UiDraw, nullptr, binding->Ticket});
        }
    }
    if (raceErr != BML_OK) {
        delete handle;
        (void)registry->Unsubscribe(ownerContext, hostHandle);
        (void)registry->Resources().PumpFinalReleases();
        return raceErr;
    }

    outHandle = handle;
    return BML_OK;
}

bool ScriptEventService::DispatchGUI(const BML_GUIEvent &event) {
    if (!m_State)
        return true;

    Api::EventRegistry *registry = nullptr;
    ModRecord *ownerRecord = nullptr;
    {
        std::lock_guard<std::mutex> guard(m_State->Mutex);
        if (!m_State->Active || !m_State->Registry || !m_State->OwnerRecord)
            return true;
        registry = m_State->Registry;
        ownerRecord = m_State->OwnerRecord;
    }

    std::vector<std::shared_ptr<Api::EventRegistry::Entry>> candidates;
    registry->SnapshotOwnerCandidates(Api::EventFamily::UiDraw, ownerRecord, candidates);

    bool ok = true;
    auto &resources = registry->Resources();
    for (const auto &entry : candidates) {
        ModResourceRegistry::DispatchLease lease;
        if (!resources.TryEnterDispatch(entry->Token, lease))
            continue;
        int status = BML_ERROR_FAIL;
        try {
            status = Api::EventRegistry::InvokeEntry(*entry, &event);
        } catch (...) {
        }
        lease.Release();
        if (status != BML_OK) {
            ok = false;
            break;
        }
    }
    (void)resources.PumpFinalReleases();
    return ok;
}
#endif

} // namespace BML
