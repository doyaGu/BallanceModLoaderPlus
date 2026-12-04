#include "ScriptCallbackDispatcher.h"

#include <angelscript.h>
#include <array>
#include <string>
#include <unordered_set>

#include "ScriptFunctionSupport.h"
#include "ScriptCallbackEvents.h"
#include "ScriptEventService.h"
#include "ScriptModContextView.h"
#include "ScriptModRuntime.h"

namespace BML {

namespace {

enum class LegacyEventParamKind {
    ContextOnly,
    GameEvent,
    CheatEvent,
    LoadObjectEvent,
    LoadScriptEvent,
    CommandEvent,
    ConfigEvent,
    PhysicalizeEvent,
    ObjectEvent,
};

struct LegacyEventMethodSpec {
    const char *Name;
    LegacyEventParamKind ParamKind;
};

static const LegacyEventMethodSpec kLegacyEventMethodSpecs[] = {
    {"OnGameEvent", LegacyEventParamKind::GameEvent},
    {"OnPreStartMenu", LegacyEventParamKind::ContextOnly},
    {"OnPostStartMenu", LegacyEventParamKind::ContextOnly},
    {"OnExitGame", LegacyEventParamKind::ContextOnly},
    {"OnPreLoadLevel", LegacyEventParamKind::ContextOnly},
    {"OnPostLoadLevel", LegacyEventParamKind::ContextOnly},
    {"OnStartLevel", LegacyEventParamKind::ContextOnly},
    {"OnPreResetLevel", LegacyEventParamKind::ContextOnly},
    {"OnPostResetLevel", LegacyEventParamKind::ContextOnly},
    {"OnPauseLevel", LegacyEventParamKind::ContextOnly},
    {"OnUnpauseLevel", LegacyEventParamKind::ContextOnly},
    {"OnPreExitLevel", LegacyEventParamKind::ContextOnly},
    {"OnPostExitLevel", LegacyEventParamKind::ContextOnly},
    {"OnPreNextLevel", LegacyEventParamKind::ContextOnly},
    {"OnPostNextLevel", LegacyEventParamKind::ContextOnly},
    {"OnDead", LegacyEventParamKind::ContextOnly},
    {"OnPreEndLevel", LegacyEventParamKind::ContextOnly},
    {"OnPostEndLevel", LegacyEventParamKind::ContextOnly},
    {"OnCounterActive", LegacyEventParamKind::ContextOnly},
    {"OnCounterInactive", LegacyEventParamKind::ContextOnly},
    {"OnBallNavActive", LegacyEventParamKind::ContextOnly},
    {"OnBallNavInactive", LegacyEventParamKind::ContextOnly},
    {"OnCamNavActive", LegacyEventParamKind::ContextOnly},
    {"OnCamNavInactive", LegacyEventParamKind::ContextOnly},
    {"OnBallOff", LegacyEventParamKind::ContextOnly},
    {"OnPreCheckpointReached", LegacyEventParamKind::ContextOnly},
    {"OnPostCheckpointReached", LegacyEventParamKind::ContextOnly},
    {"OnLevelFinish", LegacyEventParamKind::ContextOnly},
    {"OnGameOver", LegacyEventParamKind::ContextOnly},
    {"OnExtraPoint", LegacyEventParamKind::ContextOnly},
    {"OnPreSubLife", LegacyEventParamKind::ContextOnly},
    {"OnPostSubLife", LegacyEventParamKind::ContextOnly},
    {"OnPreLifeUp", LegacyEventParamKind::ContextOnly},
    {"OnPostLifeUp", LegacyEventParamKind::ContextOnly},
    {"OnCheatEnabled", LegacyEventParamKind::CheatEvent},
    {"OnLoadObject", LegacyEventParamKind::LoadObjectEvent},
    {"OnLoadScript", LegacyEventParamKind::LoadScriptEvent},
    {"OnCommandEvent", LegacyEventParamKind::CommandEvent},
    {"OnPreCommandExecute", LegacyEventParamKind::CommandEvent},
    {"OnPostCommandExecute", LegacyEventParamKind::CommandEvent},
    {"OnModifyConfig", LegacyEventParamKind::ConfigEvent},
    {"OnPhysicalize", LegacyEventParamKind::PhysicalizeEvent},
    {"OnUnphysicalize", LegacyEventParamKind::ObjectEvent},
};

struct ContextOnlyCallArgs {
    const ::CKAngelScriptAdapter::Api *Api = nullptr;
    void *ContextView = nullptr;
    void **OutThisPointer = nullptr;
};

struct EventCallArgs {
    const ::CKAngelScriptAdapter::Api *Api = nullptr;
    void *ContextView = nullptr;
    void *EventView = nullptr;
};

static CKAS_STATUS CaptureContextThisPointer(asIScriptContext *context, void *userData) {
    auto *args = static_cast<ContextOnlyCallArgs *>(userData);
    if (context && args && args->OutThisPointer)
        *args->OutThisPointer = context->GetThisPointer();
    return CKAS_OK;
}

static CKAS_STATUS WriteContextOnlyArgs(CKAngelScriptArgWriter *writer, void *userData) {
    auto *args = static_cast<ContextOnlyCallArgs *>(userData);
    if (!args || !args->ContextView || !args->Api || !args->Api->ArgSetBorrowedObject)
        return CKAS_INVALIDARGUMENT;
    return args->Api->ArgSetBorrowedObject(writer, 0, args->ContextView);
}

static CKAS_STATUS WriteEventObjectArgs(CKAngelScriptArgWriter *writer, void *userData) {
    auto *args = static_cast<EventCallArgs *>(userData);
    if (!args || !args->ContextView || !args->EventView || !args->Api ||
        !args->Api->ArgSetBorrowedObject) {
        return CKAS_INVALIDARGUMENT;
    }

    CKAS_STATUS status = args->Api->ArgSetBorrowedObject(writer, 0, args->ContextView);
    if (status != CKAS_OK)
        return status;
    return args->Api->ArgSetBorrowedObject(writer, 1, args->EventView);
}

static CKAS_STATUS ConfigureGuiEventArgs(asIScriptContext *context, void *userData) {
    auto *args = static_cast<EventCallArgs *>(userData);
    if (!context || !args || !args->ContextView || !args->EventView)
        return CKAS_INVALIDARGUMENT;
    if (context->SetArgObject(0, args->ContextView) < 0)
        return CKAS_TYPEMISMATCH;
    if (context->SetArgObject(1, args->EventView) < 0)
        return CKAS_TYPEMISMATCH;
    return CKAS_OK;
}

static const ScriptCallbackDescriptor *FindCallbackDescriptor(ScriptCallbackId id) {
    for (const ScriptCallbackDescriptor &descriptor : ScriptApiSurface::Callbacks()) {
        if (descriptor.Id == id)
            return &descriptor;
    }
    return nullptr;
}

static const LegacyEventMethodSpec *FindLegacyEventMethodSpec(const char *name) {
    if (!name || name[0] == '\0')
        return nullptr;
    for (const auto &spec : kLegacyEventMethodSpecs) {
        if (std::string(spec.Name) == name)
            return &spec;
    }
    return nullptr;
}

static bool HasLegacyEventMethodSignature(asIScriptFunction *func, LegacyEventParamKind kind) {
    if (!func)
        return false;
    switch (kind) {
    case LegacyEventParamKind::ContextOnly: {
        const ScriptFunctionParam params[] = {
            {"BML::Context", asTM_INREF | asTM_CONST},
        };
        return ScriptFunctionHasSignature(func, asTYPEID_VOID, params, 1);
    }
    case LegacyEventParamKind::GameEvent: {
        const ScriptFunctionParam params[] = {
            {"BML::Context", asTM_INREF | asTM_CONST},
            {"BML::GameEvent", 0},
        };
        return ScriptFunctionHasSignature(func, asTYPEID_VOID, params, 2);
    }
    case LegacyEventParamKind::CheatEvent: {
        const ScriptFunctionParam params[] = {
            {"BML::Context", asTM_INREF | asTM_CONST},
            {"BML::CheatEvent", asTM_INREF | asTM_CONST},
        };
        return ScriptFunctionHasSignature(func, asTYPEID_VOID, params, 2);
    }
    case LegacyEventParamKind::LoadObjectEvent: {
        const ScriptFunctionParam params[] = {
            {"BML::Context", asTM_INREF | asTM_CONST},
            {"BML::LoadObjectEvent", asTM_INREF | asTM_CONST},
        };
        return ScriptFunctionHasSignature(func, asTYPEID_VOID, params, 2);
    }
    case LegacyEventParamKind::LoadScriptEvent: {
        const ScriptFunctionParam params[] = {
            {"BML::Context", asTM_INREF | asTM_CONST},
            {"BML::LoadScriptEvent", asTM_INREF | asTM_CONST},
        };
        return ScriptFunctionHasSignature(func, asTYPEID_VOID, params, 2);
    }
    case LegacyEventParamKind::CommandEvent: {
        const ScriptFunctionParam params[] = {
            {"BML::Context", asTM_INREF | asTM_CONST},
            {"BML::CommandEvent", asTM_INREF | asTM_CONST},
        };
        return ScriptFunctionHasSignature(func, asTYPEID_VOID, params, 2);
    }
    case LegacyEventParamKind::ConfigEvent: {
        const ScriptFunctionParam params[] = {
            {"BML::Context", asTM_INREF | asTM_CONST},
            {"BML::ConfigEvent", asTM_INREF | asTM_CONST},
        };
        return ScriptFunctionHasSignature(func, asTYPEID_VOID, params, 2);
    }
    case LegacyEventParamKind::PhysicalizeEvent: {
        const ScriptFunctionParam params[] = {
            {"BML::Context", asTM_INREF | asTM_CONST},
            {"BML::PhysicalizeEvent", asTM_INREF | asTM_CONST},
        };
        return ScriptFunctionHasSignature(func, asTYPEID_VOID, params, 2);
    }
    case LegacyEventParamKind::ObjectEvent: {
        const ScriptFunctionParam params[] = {
            {"BML::Context", asTM_INREF | asTM_CONST},
            {"BML::ObjectEvent", asTM_INREF | asTM_CONST},
        };
        return ScriptFunctionHasSignature(func, asTYPEID_VOID, params, 2);
    }
    }
    return false;
}

static asIScriptModule *ResolveScriptModule(ScriptModRuntime *runtime, CKContext *context) {
    if (!runtime || !context)
        return nullptr;
    asIScriptEngine *engine = runtime->BorrowEngine(context);
    if (!engine)
        return nullptr;
    const std::string &moduleName = runtime->GetModuleName();
    if (moduleName.empty())
        return nullptr;
    return engine->GetModule(moduleName.c_str());
}

static asITypeInfo *ResolveEntryType(asIScriptModule *module, const std::string &entryTypeName) {
    if (!module || entryTypeName.empty())
        return nullptr;
    asITypeInfo *entryType = module->GetTypeInfoByDecl(entryTypeName.c_str());
    if (!entryType)
        entryType = module->GetTypeInfoByName(entryTypeName.c_str());
    return entryType;
}

static bool InspectEntryGUIMethods(
    asITypeInfo *entryType,
    asIScriptFunction *&outCtxOnly,
    asIScriptFunction *&outCtxAndFrame,
    std::string &outError,
    const std::function<void(const ScriptDiagnostic &)> *reportWarning) {
    outCtxOnly = nullptr;
    outCtxAndFrame = nullptr;
    outError.clear();
    if (!entryType)
        return true;

    const ScriptFunctionParam ctxOnlyParams[] = {
        {"BML::Context", asTM_INREF | asTM_CONST},
    };
    const ScriptFunctionParam ctxAndFrameParams[] = {
        {"BML::Context", asTM_INREF | asTM_CONST},
        {"BML::UiFrame", asTM_INOUTREF},
    };

    bool warnedBadSignature = false;
    const asUINT count = entryType->GetMethodCount();
    for (asUINT i = 0; i < count; ++i) {
        asIScriptFunction *func = entryType->GetMethodByIndex(i, false);
        if (!func || func->IsPrivate() || func->IsProtected())
            continue;
        const char *name = func->GetName();
        if (!name || std::string(name) != "OnGUI")
            continue;

        if (!func->IsReadOnly() &&
            ScriptFunctionHasSignature(func, asTYPEID_VOID, ctxAndFrameParams, 2)) {
            outCtxAndFrame = func;
        } else if (!func->IsReadOnly() &&
                   ScriptFunctionHasSignature(func, asTYPEID_VOID, ctxOnlyParams, 1)) {
            outCtxOnly = func;
        } else if (!warnedBadSignature && reportWarning && *reportWarning) {
            warnedBadSignature = true;
            ScriptDiagnostic diag;
            diag.Phase = ScriptDiagnosticPhase::MethodLookup;
            diag.Message =
                "Public method 'OnGUI' has an unsupported signature; expected "
                "'void OnGUI(const BML::Context &in)' or "
                "'void OnGUI(const BML::Context &in, BML::UiFrame &inout)'.";
            (*reportWarning)(diag);
        }
    }

    if (outCtxOnly && outCtxAndFrame) {
        outError =
            "Entry class declares multiple public OnGUI overloads; declare only one of "
            "'void OnGUI(const BML::Context &in)' or "
            "'void OnGUI(const BML::Context &in, BML::UiFrame &inout)'.";
        return false;
    }

    return true;
}

} // namespace

void ScriptCallbackDispatcher::Bind(CKContext *context,
                                    ScriptModRuntime &runtime,
                                    ScriptModContextView &contextView) {
    m_Context = context;
    m_Runtime = &runtime;
    m_ContextView = &contextView;
    m_EntryScriptObject = nullptr;
}

bool ScriptCallbackDispatcher::Cache(ScriptDiagnostic &diagnostic) {
    if (!RequireBound(diagnostic))
        return false;

    if (!Release(&diagnostic))
        return false;

    for (const ScriptCallbackDescriptor &descriptor : ScriptApiSurface::Callbacks()) {
        m_Methods[descriptor.Id] =
            m_Runtime->FindMethod(m_Context, descriptor.Declaration, diagnostic);
        if (!m_Methods[descriptor.Id] && diagnostic.Status != CKAS_OK &&
            !diagnostic.Message.empty()) {
            diagnostic.Phase = ScriptDiagnosticPhase::MethodLookup;
            diagnostic.Message =
                std::string("Method lookup failed for ") + descriptor.Name + ": " +
                diagnostic.Message;
            Release(nullptr);
            return false;
        }
    }

    return true;
}

bool ScriptCallbackDispatcher::Release(ScriptDiagnostic *diagnostic, bool *outRetryable) {
    if (outRetryable)
        *outRetryable = false;
    m_EntryScriptObject = nullptr;
    if (!m_Runtime) {
        for (auto &method : m_Methods)
            method = nullptr;
        m_EntryGuiMethod = nullptr;
        m_EntryGuiTakesFrame = false;
        return true;
    }

    bool ok = true;
    bool allFailuresRetryable = true;
    ScriptDiagnostic firstFailure;
    for (CKAngelScriptMethod *&method : m_Methods) {
        ScriptDiagnostic releaseDiagnostic;
        if (!m_Runtime->ReleaseMethod(m_Context, method, &releaseDiagnostic)) {
            if (ok)
                firstFailure = releaseDiagnostic;
            allFailuresRetryable = allFailuresRetryable && (releaseDiagnostic.Status == CKAS_INUSE);
            ok = false;
        }
    }
    if (m_EntryGuiMethod) {
        ScriptDiagnostic releaseDiagnostic;
        if (!m_Runtime->ReleaseMethod(m_Context, m_EntryGuiMethod, &releaseDiagnostic)) {
            if (ok)
                firstFailure = releaseDiagnostic;
            allFailuresRetryable = allFailuresRetryable && (releaseDiagnostic.Status == CKAS_INUSE);
            ok = false;
        }
    }
    if (!m_EntryGuiMethod)
        m_EntryGuiTakesFrame = false;

    if (!ok) {
        if (outRetryable)
            *outRetryable = allFailuresRetryable;
        if (diagnostic && firstFailure.Message.empty())
            firstFailure = MakeScriptDiagnostic(ScriptDiagnosticPhase::Unload,
                                                "Failed to release script callback handles");
        if (diagnostic)
            *diagnostic = firstFailure;
    }
    return ok;
}

bool ScriptCallbackDispatcher::HasCallback(ScriptCallbackId id) const {
    return id >= 0 && id < ScriptCallbackCount && m_Methods[id] != nullptr;
}

void ScriptCallbackDispatcher::GetCallbackNames(std::vector<std::string> &out) const {
    out.clear();
    for (const ScriptCallbackDescriptor &descriptor : ScriptApiSurface::Callbacks()) {
        if (m_Methods[descriptor.Id])
            out.emplace_back(descriptor.Name);
    }
    if (m_EntryGuiMethod)
        out.emplace_back("OnGUI");
}

bool ScriptCallbackDispatcher::ValidateEntryGUI(const std::string &entryTypeName,
                                                std::string &outError) const {
    outError.clear();
    asIScriptModule *module = ResolveScriptModule(m_Runtime, m_Context);
    asITypeInfo *entryType = ResolveEntryType(module, entryTypeName);
    asIScriptFunction *ctxOnly = nullptr;
    asIScriptFunction *ctxAndFrame = nullptr;
    return InspectEntryGUIMethods(entryType, ctxOnly, ctxAndFrame, outError, nullptr);
}

bool ScriptCallbackDispatcher::DiscoverEntryGUI(
    const ScriptEventService *events,
    const std::string &entryTypeName,
    bool &outFound,
    bool &outTakesFrame,
    std::string &outError,
    const std::function<void(const ScriptDiagnostic &)> &reportWarning) const {
    outFound = false;
    outTakesFrame = false;
    outError.clear();

    asIScriptModule *module = ResolveScriptModule(m_Runtime, m_Context);
    asITypeInfo *entryType = ResolveEntryType(module, entryTypeName);
    if (!entryType)
        return true;

    asIScriptFunction *ctxOnlyFunc = nullptr;
    asIScriptFunction *ctxAndFrameFunc = nullptr;
    if (!InspectEntryGUIMethods(entryType, ctxOnlyFunc, ctxAndFrameFunc, outError, &reportWarning))
        return false;

    asIScriptFunction *matched = ctxAndFrameFunc ? ctxAndFrameFunc : ctxOnlyFunc;
    if (!matched)
        return true;

    // Avoid duplicate invocation if OnLoad explicitly subscribed this same entry method to OnGUI.
    if (events && events->HasRegisteredGUIDelegate(matched, m_EntryScriptObject))
        return true;

    outFound = true;
    outTakesFrame = (matched == ctxAndFrameFunc);
    return true;
}

bool ScriptCallbackDispatcher::BindEntryGUI(bool takesFrame, ScriptDiagnostic &diagnostic) {
    if (!RequireBound(diagnostic))
        return false;

    if (m_EntryGuiMethod) {
        if (!m_Runtime->ReleaseMethod(m_Context, m_EntryGuiMethod, &diagnostic))
            return false;
    }

    const char *decl = takesFrame
                           ? "void OnGUI(const BML::Context &in, BML::UiFrame &inout)"
                           : "void OnGUI(const BML::Context &in)";
    m_EntryGuiMethod = m_Runtime->FindMethod(m_Context, decl, diagnostic, false);
    if (!m_EntryGuiMethod) {
        if (diagnostic.Message.empty()) {
            diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::MethodLookup,
                                              std::string("Method lookup failed for ") + decl);
        }
        return false;
    }
    m_EntryGuiTakesFrame = takesFrame;
    return true;
}

bool ScriptCallbackDispatcher::CallEntryGUI(ScriptUiFrameView *frameView,
                                            ScriptDiagnostic &diagnostic) {
    if (!RequireBound(diagnostic))
        return false;
    if (!m_EntryGuiMethod)
        return true;

    ScriptMethodCall call;
    call.Method = m_EntryGuiMethod;
    call.Phase = ScriptDiagnosticPhase::Callback;
    call.FailurePrefix = "OnGUI failed";

    if (m_EntryGuiTakesFrame) {
        if (!frameView) {
            diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Callback,
                                              "Invalid OnGUI frame payload.");
            return false;
        }
        EventCallArgs args;
        args.Api = &m_Runtime->GetApi();
        args.ContextView = m_ContextView;
        args.EventView = frameView;
        call.ConfigureContext = ConfigureGuiEventArgs;
        call.UserData = &args;
        return m_Runtime->CallGuiMethod(m_Context, call, diagnostic);
    }

    ContextOnlyCallArgs args;
    args.Api = &m_Runtime->GetApi();
    args.ContextView = m_ContextView;
    call.WriteArgs = WriteContextOnlyArgs;
    call.UserData = &args;
    return m_Runtime->CallGuiMethod(m_Context, call, diagnostic);
}

void ScriptCallbackDispatcher::DiagnoseLegacyEventMethods(
    const ScriptEventService *events,
    const std::string &entryTypeName,
    const std::function<void(const ScriptDiagnostic &)> &report) const {
    if (!report)
        return;

    asIScriptModule *module = ResolveScriptModule(m_Runtime, m_Context);
    if (!module)
        return;

    std::unordered_set<std::string> warnedNames;
    auto checkFunction = [&](asIScriptFunction *func) {
        if (!func || func->IsPrivate() || func->IsProtected())
            return;
        if (events && events->HasRegisteredDelegate(func))
            return;
        const char *name = func->GetName();
        const LegacyEventMethodSpec *spec = FindLegacyEventMethodSpec(name);
        if (!spec || !HasLegacyEventMethodSignature(func, spec->ParamKind))
            return;
        if (!warnedNames.insert(name).second)
            return;

        ScriptDiagnostic diagnostic;
        diagnostic.Phase = ScriptDiagnosticPhase::MethodLookup;
        diagnostic.Message =
            std::string("Legacy event callback method '") + name +
            "' is no longer invoked automatically; subscribe via ctx.Events() in OnLoad().";
        report(diagnostic);
    };

    if (asITypeInfo *entryType = ResolveEntryType(module, entryTypeName)) {
        const asUINT count = entryType->GetMethodCount();
        for (asUINT i = 0; i < count; ++i)
            checkFunction(entryType->GetMethodByIndex(i, false));
    }

    const asUINT funcCount = module->GetFunctionCount();
    for (asUINT i = 0; i < funcCount; ++i)
        checkFunction(module->GetFunctionByIndex(i));
}

bool ScriptCallbackDispatcher::CallOnLoad(ScriptDiagnostic &diagnostic) {
    return CallContextOnly(ScriptCallbackOnLoad, diagnostic);
}

bool ScriptCallbackDispatcher::CallOnUnload(ScriptDiagnostic &diagnostic) {
    return CallContextOnly(ScriptCallbackOnUnload, diagnostic);
}

bool ScriptCallbackDispatcher::CallOnProcess(ScriptDiagnostic &diagnostic) {
    return CallContextOnly(ScriptCallbackOnProcess, diagnostic);
}

bool ScriptCallbackDispatcher::CallRender(CK_RENDER_FLAGS flags, ScriptDiagnostic &diagnostic) {
    if (!HasCallback(ScriptCallbackOnRender))
        return true;
    ScriptRenderEventView event(flags);
    return CallWithEvent(ScriptCallbackOnRender, &event, diagnostic);
}

bool ScriptCallbackDispatcher::IsBound() const {
    return m_Runtime != nullptr && m_ContextView != nullptr;
}

bool ScriptCallbackDispatcher::RequireBound(ScriptDiagnostic &diagnostic) const {
    if (IsBound())
        return true;
    diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::MethodLookup,
                                      "Script callback dispatcher is not bound.");
    diagnostic.Status = CKAS_INVALIDARGUMENT;
    return false;
}

bool ScriptCallbackDispatcher::CallContextOnly(ScriptCallbackId id, ScriptDiagnostic &diagnostic) {
    if (!RequireBound(diagnostic))
        return false;
    if (!HasCallback(id))
        return true;

    const ScriptCallbackDescriptor *descriptor = FindCallbackDescriptor(id);
    if (!descriptor) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Callback,
                                          "Unknown script callback id.");
        return false;
    }

    ContextOnlyCallArgs args;
    args.Api = &m_Runtime->GetApi();
    args.ContextView = m_ContextView;

    ScriptMethodCall call;
    call.Method = m_Methods[id];
    call.WriteArgs = WriteContextOnlyArgs;
    if (id == ScriptCallbackOnLoad) {
        args.OutThisPointer = &m_EntryScriptObject;
        call.ConfigureContext = CaptureContextThisPointer;
    }
    call.UserData = &args;
    call.Phase = ScriptDiagnosticPhase::Callback;
    call.FailurePrefix = descriptor->FailurePrefix;
    return m_Runtime->CallMethod(m_Context, call, diagnostic);
}

bool ScriptCallbackDispatcher::CallWithEvent(ScriptCallbackId id,
                                             void *eventView,
                                             ScriptDiagnostic &diagnostic) {
    if (!RequireBound(diagnostic))
        return false;
    if (!HasCallback(id))
        return true;

    const ScriptCallbackDescriptor *descriptor = FindCallbackDescriptor(id);
    if (!descriptor || !eventView) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Callback,
                                          "Invalid script callback payload.");
        return false;
    }

    EventCallArgs args;
    args.Api = &m_Runtime->GetApi();
    args.ContextView = m_ContextView;
    args.EventView = eventView;

    ScriptMethodCall call;
    call.Method = m_Methods[id];
    call.WriteArgs = WriteEventObjectArgs;
    call.UserData = &args;
    call.Phase = ScriptDiagnosticPhase::Callback;
    call.FailurePrefix = descriptor->FailurePrefix;
    return m_Runtime->CallMethod(m_Context, call, diagnostic);
}

} // namespace BML
