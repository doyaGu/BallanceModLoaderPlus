#include "ScriptStateMigration.h"

#include <angelscript.h>
#include <cstring>
#include <thread>

#include "ScriptModRuntime.h"

namespace BML {

namespace {

struct StateOnlyArgs {
    const CKAngelScriptAdapter::Api *Api = nullptr;
    ScriptStateBag *State = nullptr;
};

struct MigrateStateArgs {
    const CKAngelScriptAdapter::Api *Api = nullptr;
    const std::string *FromVersion = nullptr;
    ScriptStateBag *State = nullptr;
};

class ScriptStateBagAccessScope {
public:
    ScriptStateBagAccessScope(ScriptStateBag *state,
                              const ScriptMod *owner,
                              ScriptModReloadPhase phase)
        : m_State(state),
          m_PreviousAuth(state ? state->GetAuthorization() : ScriptStateBagAuthorization{}) {
        if (m_State) {
            ScriptStateBagAuthorization auth;
            auth.Enabled = true;
            auth.AuthorizedOwner = owner;
            auth.AuthorizedPhase = phase;
            auth.AuthorizedThread = std::this_thread::get_id();
            m_State->SetAuthorization(auth);
        }
    }

    ~ScriptStateBagAccessScope() {
        if (m_State)
            m_State->SetAuthorization(m_PreviousAuth);
    }

    ScriptStateBagAccessScope(const ScriptStateBagAccessScope &) = delete;
    ScriptStateBagAccessScope &operator=(const ScriptStateBagAccessScope &) = delete;

private:
    ScriptStateBag *m_State = nullptr;
    ScriptStateBagAuthorization m_PreviousAuth;
};

static CKAS_STATUS WriteStateOnlyArgs(CKAngelScriptArgWriter *writer, void *userData) {
    auto *args = static_cast<StateOnlyArgs *>(userData);
    if (!args || !args->Api || !args->Api->ArgSetObjectHandle || !args->State)
        return CKAS_INVALIDARGUMENT;
    return args->Api->ArgSetObjectHandle(writer, 0, args->State);
}

static CKAS_STATUS WriteMigrateStateArgs(CKAngelScriptArgWriter *writer, void *userData) {
    auto *args = static_cast<MigrateStateArgs *>(userData);
    if (!args || !args->Api || !args->Api->ArgSetString || !args->Api->ArgSetObjectHandle ||
        !args->FromVersion || !args->State) {
        return CKAS_INVALIDARGUMENT;
    }

    CKAS_STATUS status = args->Api->ArgSetString(writer, 0, args->FromVersion->c_str());
    if (status != CKAS_OK)
        return status;
    return args->Api->ArgSetObjectHandle(writer, 1, args->State);
}

static bool CallOptionalStateMethod(CKContext *context,
                                    ScriptModRuntime &runtime,
                                    const char *decl,
                                    ScriptModReloadPhase phase,
                                    ScriptStateBag &state,
                                    CKAngelScriptWriteArgsCallback writeArgs,
                                    void *userData,
                                    const char *failurePrefix,
                                    bool &called,
                                    ScriptDiagnostic &diagnostic) {
    called = false;
    CKAngelScriptMethod *method = runtime.FindMethod(context, decl, diagnostic);
    if (!method)
        return diagnostic.Status == CKAS_OK || diagnostic.Status == CKAS_NOTFOUND || diagnostic.Message.empty();

    ScriptMethodCall call;
    call.Method = method;
    call.WriteArgs = writeArgs;
    call.UserData = userData;
    call.Phase = ScriptDiagnosticPhase::Runtime;
    call.FailurePrefix = failurePrefix;
    ScriptStateBagAccessScope stateAccess(&state, runtime.GetOwner(), phase);
    const bool ok = runtime.CallMethod(context, call, diagnostic);
    called = ok;

    ScriptDiagnostic releaseDiagnostic;
    runtime.ReleaseMethod(context, method, &releaseDiagnostic);
    if (!ok)
        return false;
    if (!releaseDiagnostic.Message.empty()) {
        diagnostic = releaseDiagnostic;
        return false;
    }
    return true;
}

static asITypeInfo *FindModuleClassType(asIScriptModule *module,
                                        const std::string &classNamespace,
                                        const std::string &className) {
    if (!module || className.empty())
        return nullptr;
    const asUINT count = module->GetObjectTypeCount();
    for (asUINT i = 0; i < count; ++i) {
        asITypeInfo *type = module->GetObjectTypeByIndex(i);
        if (!type)
            continue;
        const char *ns = type->GetNamespace();
        const char *name = type->GetName();
        if (name && className == name &&
            classNamespace == (ns ? ns : "")) {
            return type;
        }
    }
    return nullptr;
}

static bool HasStateMethod(CKContext *context,
                           ScriptModRuntime &runtime,
                           const char *decl,
                           bool &available,
                           ScriptDiagnostic &diagnostic) {
    CKAngelScriptMethod *method = runtime.FindMethod(context, decl, diagnostic);
    if (!method)
        return diagnostic.Status == CKAS_OK || diagnostic.Status == CKAS_NOTFOUND || diagnostic.Message.empty();

    available = true;
    ScriptDiagnostic releaseDiagnostic;
    runtime.ReleaseMethod(context, method, &releaseDiagnostic);
    if (!releaseDiagnostic.Message.empty()) {
        diagnostic = releaseDiagnostic;
        return false;
    }
    return true;
}

} // namespace

bool ScriptStateMigration::Save(CKContext *context,
                                ScriptModRuntime &runtime,
                                ScriptStateBag &state,
                                bool &called,
                                ScriptDiagnostic &diagnostic) {
    StateOnlyArgs args = {&runtime.GetApi(), &state};
    return CallOptionalStateMethod(context,
                                   runtime,
                                   SaveStateDecl,
                                   ScriptModReloadPhase::SaveState,
                                   state,
                                   WriteStateOnlyArgs,
                                   &args,
                                   "SaveState failed",
                                   called,
                                   diagnostic);
}

bool ScriptStateMigration::Migrate(CKContext *context,
                                   ScriptModRuntime &runtime,
                                   const std::string &fromVersion,
                                   ScriptStateBag &state,
                                   bool &called,
                                   ScriptDiagnostic &diagnostic) {
    MigrateStateArgs args = {&runtime.GetApi(), &fromVersion, &state};
    return CallOptionalStateMethod(context,
                                   runtime,
                                   MigrateStateDecl,
                                   ScriptModReloadPhase::MigrateState,
                                   state,
                                   WriteMigrateStateArgs,
                                   &args,
                                   "MigrateState failed",
                                   called,
                                   diagnostic);
}

bool ScriptStateMigration::Restore(CKContext *context,
                                   ScriptModRuntime &runtime,
                                   ScriptStateBag &state,
                                   bool &called,
                                   ScriptDiagnostic &diagnostic) {
    StateOnlyArgs args = {&runtime.GetApi(), &state};
    return CallOptionalStateMethod(context,
                                   runtime,
                                   RestoreStateDecl,
                                   ScriptModReloadPhase::RestoreState,
                                   state,
                                   WriteStateOnlyArgs,
                                   &args,
                                   "RestoreState failed",
                                   called,
                                   diagnostic);
}

bool ScriptStateMigration::HasSaveHook(CKContext *context,
                                       ScriptModRuntime &runtime,
                                       bool &available,
                                       ScriptDiagnostic &diagnostic) {
    available = false;
    return HasStateMethod(context, runtime, SaveStateDecl, available, diagnostic);
}

bool ScriptStateMigration::HasRestoreState(CKContext *context,
                                           ScriptModRuntime &runtime,
                                           bool &available,
                                           ScriptDiagnostic &diagnostic) {
    available = false;
    return HasStateMethod(context, runtime, RestoreStateDecl, available, diagnostic);
}

bool ScriptStateMigration::HasRestoreHook(CKContext *context,
                                          ScriptModRuntime &runtime,
                                          bool &available,
                                          ScriptDiagnostic &diagnostic) {
    available = false;
    bool hasMigrate = false;
    if (!HasStateMethod(context, runtime, MigrateStateDecl, hasMigrate, diagnostic))
        return false;

    bool hasRestore = false;
    if (!HasStateMethod(context, runtime, RestoreStateDecl, hasRestore, diagnostic))
        return false;

    available = hasMigrate || hasRestore;
    return true;
}

bool ScriptStateMigration::HasRestoreHookOnType(CKContext *context,
                                                ScriptModRuntime &runtime,
                                                const std::string &classNamespace,
                                                const std::string &className,
                                                bool &available,
                                                ScriptDiagnostic &diagnostic) {
    available = false;
    if (runtime.HasObject())
        return HasRestoreHook(context, runtime, available, diagnostic);

    asIScriptEngine *engine = runtime.BorrowEngine(context, &diagnostic);
    if (!engine)
        return false;
    asIScriptModule *module = engine->GetModule(runtime.GetModuleName().c_str());
    if (!module) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::MethodLookup,
                                          "Candidate script module is not loaded.");
        return false;
    }
    asITypeInfo *type = FindModuleClassType(module, classNamespace, className);
    if (!type) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::MethodLookup,
                                          "Candidate script mod entry class was not found in module.");
        return false;
    }
    const bool hasMigrate = type->GetMethodByDecl(MigrateStateDecl) != nullptr;
    const bool hasRestore = type->GetMethodByDecl(RestoreStateDecl) != nullptr;
    available = hasMigrate || hasRestore;
    return true;
}

} // namespace BML
