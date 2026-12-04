#include "ScriptStateMigration.h"

#include <string_view>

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

bool ScriptStateMigration::InspectHookDeclarations(CKContext *context,
                                                   ScriptModRuntime &runtime,
                                                   const std::string &classNamespace,
                                                   const std::string &className,
                                                   bool strict,
                                                   HookDeclarations &hooks,
                                                   ScriptDiagnostic &diagnostic) {
    auto *engine = runtime.BorrowEngine(context, &diagnostic);
    if (!engine)
        return false;
    auto *module = engine->GetModule(runtime.GetModuleName().c_str(), asGM_ONLY_IF_EXISTS);
    auto *type = FindModuleClassType(module, classNamespace, className);
    if (!type) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::MethodLookup,
                                          "Script mod entry class was not found in its module.");
        return false;
    }

    struct Hook {
        const char *Name;
        const char *Declaration;
        bool HookDeclarations::*Available;
    };
    constexpr Hook expected[] = {
        {"SaveState", SaveStateDecl, &HookDeclarations::Save},
        {"MigrateState", MigrateStateDecl, &HookDeclarations::Migrate},
        {"RestoreState", RestoreStateDecl, &HookDeclarations::Restore},
    };
    for (const auto &hook : expected) {
        const auto *match = type->GetMethodByDecl(hook.Declaration);
        hooks.*hook.Available = match != nullptr;
        if (!strict)
            continue;
        for (asUINT i = 0; i < type->GetMethodCount(); ++i) {
            const auto *method = type->GetMethodByIndex(i);
            if (method && method != match && std::string_view(method->GetName()) == hook.Name) {
                diagnostic = MakeScriptDiagnostic(
                    ScriptDiagnosticPhase::MethodLookup,
                    "State hook '" + std::string(method->GetDeclaration()) +
                        "' must have signature '" + hook.Declaration + "'.");
                return false;
            }
        }
    }
    return true;
}

} // namespace BML
