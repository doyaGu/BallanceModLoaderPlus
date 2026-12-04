#include "AngelScriptBindings.h"

#if BML_ENABLE_ANGELSCRIPT

#include <string>
#include <string_view>
#include <vector>

#include <angelscript.h>

#include "AngelScript/AngelScriptImGuiBindings.h"
#include "AngelScript/Bindings/ScriptBindingContext.h"
#include "AngelScript/Bindings/ScriptBindingsCommands.h"
#include "AngelScript/Bindings/ScriptBindingsConfig.h"
#include "AngelScript/Bindings/ScriptBindingsCore.h"
#include "AngelScript/Bindings/ScriptBindingsDataShare.h"
#include "AngelScript/Bindings/ScriptBindingsEngine.h"
#include "AngelScript/Bindings/ScriptBindingsEvents.h"
#include "AngelScript/Bindings/ScriptBindingsGameplay.h"
#include "AngelScript/Bindings/ScriptBindingsImc.h"
#include "AngelScript/Bindings/ScriptBindingsInput.h"
#include "AngelScript/Bindings/ScriptBindingsTimers.h"
#include "AngelScript/Bindings/ScriptBindingsUi.h"
#include "AngelScript/CKAngelScriptAdapter.h"
#include "AngelScript/ScriptBehavior.h"
#include "AngelScript/generated/BMLImGuiAngelScriptBindings.h"
#include "Loader/ModContext.h"
#include "Logging/Logger.h"

namespace {

constexpr const char *kExtensionName = "BML";
constexpr CKDWORD kRegistrationRetryTicks = 300;
constexpr std::string_view kScriptModulePrefix = "bml.script.entry.";
constexpr std::string_view kReplacementModulePrefix = "__ckas_replace_candidate_";
constexpr int kMaxGarbageCollectionPasses = 8;
constexpr asDWORD kGarbageCollectionFlags =
    asGC_FULL_CYCLE | asGC_DESTROY_GARBAGE | asGC_DETECT_GARBAGE;

bool IsBmlOwnedScriptModuleName(std::string_view moduleName) {
    return moduleName.starts_with(kScriptModulePrefix) ||
           (moduleName.starts_with(kReplacementModulePrefix) &&
            moduleName.find(kScriptModulePrefix) != std::string_view::npos);
}

void CollectScriptModuleNames(asIScriptEngine *engine, std::vector<std::string> &names) {
    names.clear();
    if (!engine)
        return;
    const asUINT count = engine->GetModuleCount();
    names.reserve(count);
    for (asUINT index = 0; index < count; ++index) {
        asIScriptModule *module = engine->GetModuleByIndex(index);
        const char *name = module ? module->GetName() : nullptr;
        if (name && name[0])
            names.emplace_back(name);
    }
}

void CollectGarbage(asIScriptEngine *engine) {
    if (!engine)
        return;
    for (int pass = 0; pass < kMaxGarbageCollectionPasses; ++pass) {
        if (engine->GarbageCollect(kGarbageCollectionFlags) == 0)
            break;
    }
}

bool ReleaseBmlOwnedScriptModules(const CKAngelScriptAdapter::Api &api,
                                  CKAngelScript *angelScript,
                                  asIScriptEngine *engine,
                                  ModContext *context) {
    if (!engine || !api.InitResult || !api.UnloadModule || !angelScript)
        return false;

    bool released = true;
    std::vector<std::string> names;
    CollectScriptModuleNames(engine, names);
    for (const std::string &name : names) {
        if (!IsBmlOwnedScriptModuleName(name))
            continue;

        CKAngelScriptResult result = {};
        api.InitResult(&result);
        const CKAS_STATUS status = api.UnloadModule(angelScript, name.c_str(), &result);
        if (status == CKAS_OK || status == CKAS_NOTFOUND)
            continue;

        // A failed public unload means CKAngelScript still owns live handles,
        // imports, components, or async work for this module. Bypassing that
        // state machine with asIScriptModule::Discard would leave its registry
        // pointing at discarded code.
        released = false;
        if (context && context->GetLogger()) {
            context->GetLogger()->Warn(
                "Failed to release BML AngelScript module '%s': %s", name.c_str(),
                CKAngelScriptAdapter::FormatResult(status, result).c_str());
        }
    }
    return released;
}

bool ReleaseAngelScriptBindingConsumers(const CKAngelScriptAdapter::Api &api,
                                        CKAngelScript *angelScript,
                                        ModContext *context,
                                        asIScriptEngine **outEngine) {
    if (outEngine)
        *outEngine = nullptr;
    if (!api.InitResult || !api.BorrowEngine || !angelScript) {
        if (context && context->GetLogger()) {
            context->GetLogger()->Warn(
                "Cannot release BML AngelScript modules: cleanup API is unavailable.");
        }
        return false;
    }

    asIScriptEngine *engine = nullptr;
    CKAngelScriptResult result = {};
    api.InitResult(&result);
    const CKAS_STATUS status = api.BorrowEngine(angelScript, &engine, &result);
    if (status != CKAS_OK || !engine) {
        if (context && context->GetLogger()) {
            context->GetLogger()->Warn(
                "Failed to borrow the AngelScript engine for BML cleanup: %s",
                CKAngelScriptAdapter::FormatResult(status, result).c_str());
        }
        return false;
    }

    if (outEngine)
        *outEngine = engine;
    CollectGarbage(engine);
    const bool released = ReleaseBmlOwnedScriptModules(api, angelScript, engine, context);
    CollectGarbage(engine);
    return released;
}

bool TeardownExtensionLocked(ModContext *context,
                             BML::ScriptExtensionState &state,
                             bool isRollback) {
    if (!context)
        return true;

    if (!context->IsMainThread()) {
        if (context->GetLogger()) {
            context->GetLogger()->Warn(
                "Cannot unregister BML AngelScript bindings off the game thread.");
        }
        return false;
    }

    if (!state.Adapter.Refresh(context->GetCKContext())) {
        if (context->GetLogger()) {
            context->GetLogger()->Warn(
                "Failed to refresh CKAngelScript while unregistering BML AngelScript bindings: %s",
                state.Adapter.GetDiagnostic().c_str());
        }
        return false;
    }

    const CKAngelScriptAdapter::Api &api = state.Adapter.GetApi();
    CKAngelScript *angelScript = state.Adapter.GetAngelScript();
    asIScriptEngine *engine = nullptr;
    if (!ReleaseAngelScriptBindingConsumers(api, angelScript, context, &engine))
        return false;

    CKAngelScriptResult result = {};
    if (api.InitResult)
        api.InitResult(&result);
    else
        result.Size = sizeof(result);

    const CKAS_STATUS status =
        api.UnregisterEngineExtension(angelScript, kExtensionName, &result);
    bool unregistered = (status == CKAS_OK || status == CKAS_NOTFOUND);
    if (unregistered && engine) {
        CollectGarbage(engine);
        if (state.RegisteredContextTypeId >= 0 &&
            engine->GetTypeInfoById(state.RegisteredContextTypeId)) {
            unregistered = false;
            if (context->GetLogger()) {
                context->GetLogger()->Warn(
                    "BML AngelScript declarations remained registered in the engine after unregistering extension.");
            }
        }
    }

    if (!unregistered) {
        if (status != CKAS_OK && status != CKAS_NOTFOUND && context->GetLogger()) {
            context->GetLogger()->Warn(
                isRollback
                    ? "Failed to roll back partial BML AngelScript registration: %s"
                    : "Failed to unregister BML AngelScript bindings: %s",
                CKAngelScriptAdapter::FormatResult(status, result).c_str());
        }
        return false;
    }

    if (engine)
        engine->SetUserData(nullptr, BML::ScriptExtensionState::kEngineUserDataType);
    if (isRollback) {
        state.RegisteredContextTypeId = -1;
        state.ExtensionRegistered = false;
        state.BindingsActive = false;
        state.Engine = nullptr;
        state.AngelScript = nullptr;
        state.CompletedSteps.clear();
    } else {
        state.ClearOnFullTeardown();
    }
    return true;
}

int RegisterImGuiBindings(BML::ScriptRegistrationContext &reg) {
    asIScriptEngine *engine = reg.Engine();
    BML::ScopedScriptNamespace ns(engine, "");
    if (!reg.Check(ns.Status(), "SetDefaultNamespace(empty)"))
        return ns.Status();
    const int imguiResult = RegisterBMLImGuiAngelScriptBindings(engine, reg.ErrorMessageOut());
    if (imguiResult < 0) {
        if (reg.State().LastError.empty())
            (void)reg.Check(imguiResult, "RegisterBMLImGuiAngelScriptBindings(engine)");
        else if (reg.ErrorMessageOut())
            *reg.ErrorMessageOut() = reg.State().LastError.c_str();
        return imguiResult;
    }
    return asSUCCESS;
}

int RegisterBMLAngelScript(asIScriptEngine *engine,
                           CKAngelScript *angelScript,
                           void *userData,
                           const char **errorMessage) {
    auto *context = static_cast<ModContext *>(userData);
    if (!engine || !context) {
        if (errorMessage)
            *errorMessage = "BML AngelScript registration received a null engine or context.";
        return asERROR;
    }

    BML::ScriptExtensionState &state = context->EnsureScriptExtensionState();
    state.LastError.clear();
    state.CompletedSteps.clear();
    state.RegisteredContextTypeId = -1;
    state.BindingsActive = false;
    state.Engine = engine;
    state.AngelScript = angelScript;
    engine->SetUserData(&state, BML::ScriptExtensionState::kEngineUserDataType);

    struct EngineUserDataGuard {
        asIScriptEngine *Engine = nullptr;
        bool Keep = false;
        ~EngineUserDataGuard() {
            if (Engine && !Keep)
                Engine->SetUserData(nullptr, BML::ScriptExtensionState::kEngineUserDataType);
        }
    } userDataGuard{engine, false};

    BML::ScriptRegistrationContext reg(state, engine, errorMessage);
    BML::ScopedScriptNamespace rootNamespace(engine, "");
    if (!reg.Check(rootNamespace.Status(), "namespace root"))
        return rootNamespace.Status();

    const char *requiredTypes[] = {
        "CKContext",          "CKRenderContext",     "CKAttributeManager",
        "CKBehaviorManager",  "CKCollisionManager",  "CKMessageManager",
        "CKPathManager",      "CKParameterManager",  "CKRenderManager",
        "CKSoundManager",     "CKTimeManager",       "CKObject",
        "CKDataArray",        "CKGroup",             "CKMaterial",
        "CKMesh",             "CK2dEntity",          "CK3dEntity",
        "CK3dObject",         "CKCamera",            "CKTargetCamera",
        "CKLight",            "CKTargetLight",       "CKSound",
        "CKTexture",          "CKBehavior",          "CKBeObject",
        "CKKEYBOARD",         "CK_MOUSEBUTTON",      "CK_OBJECT_SHOWOPTION",
        "CKGUID",             "Vx2DVector",          "VxVector",
        "VxQuaternion",       "VxRect",              "VxColor",
        "VxBbox",             "VxMatrix",            "array",
    };

    for (const char *typeName : requiredTypes) {
        if (!reg.RequireType(typeName))
            return asINVALID_TYPE;
    }

    if (!BML::CheckScriptApiRegistrationSurface(reg))
        return asERROR;

    struct RegistrationStep {
        const char *Name;
        int (*Run)(BML::ScriptRegistrationContext &);
    };

    // Strict two-phase registration:
    //   1. Prerequisite ImGui types & globals (ImVec2/3/4 used by BML::Bui).
    //   2. All domain enums, constants, value types, and ref types.
    //   3. All domain funcdefs (after every parameter type exists).
    //   4. All domain behaviors, properties, methods, and stateless functions,
    //      ending with Context view accessors once every view type exists.
    static constexpr RegistrationStep kSteps[] = {
        {"imgui", &RegisterImGuiBindings},
        {"types.core", &BML::RegisterScriptCoreTypes},
        {"types.config", &BML::RegisterScriptConfigTypes},
        {"types.input", &BML::RegisterScriptInputTypes},
        {"types.events", &BML::RegisterScriptEventsTypes},
        {"types.timers", &BML::RegisterScriptTimersTypes},
        {"types.commands", &BML::RegisterScriptCommandsTypes},
        {"types.datashare", &BML::RegisterScriptDataShareTypes},
        {"types.imc", &BML::RegisterScriptImcTypes},
        {"types.ui", &BML::RegisterScriptUiTypes},
        {"types.gameplay", &BML::RegisterScriptGameplayTypes},
        {"types.engine", &BML::RegisterScriptEngineTypes},
        {"types.behavior", &BML::RegisterScriptBehaviorTypes},
        {"funcdefs.events", &BML::RegisterScriptEventsFuncdefs},
        {"funcdefs.timers", &BML::RegisterScriptTimersFuncdefs},
        {"funcdefs.commands", &BML::RegisterScriptCommandsFuncdefs},
        {"funcdefs.datashare", &BML::RegisterScriptDataShareFuncdefs},
        {"funcdefs.imc", &BML::RegisterScriptImcFuncdefs},
        {"funcdefs.ui", &BML::RegisterScriptUiFuncdefs},
        {"funcdefs.engine", &BML::RegisterScriptEngineFuncdefs},
        {"members.core", &BML::RegisterScriptCoreMembers},
        {"members.config", &BML::RegisterScriptConfigMembers},
        {"members.input", &BML::RegisterScriptInputMembers},
        {"members.events", &BML::RegisterScriptEventsMembers},
        {"members.timers", &BML::RegisterScriptTimersMembers},
        {"members.commands", &BML::RegisterScriptCommandsMembers},
        {"members.datashare", &BML::RegisterScriptDataShareMembers},
        {"members.imc", &BML::RegisterScriptImcMembers},
        {"members.ui", &BML::RegisterScriptUiMembers},
        {"members.gameplay", &BML::RegisterScriptGameplayMembers},
        {"members.engine", &BML::RegisterScriptEngineMembers},
        {"members.behavior", &BML::RegisterScriptBehaviorMembers},
        {"members.context", &BML::RegisterScriptContextAccessors},
    };

    for (const RegistrationStep &step : kSteps) {
        if (!reg.EnterStep(step.Name))
            return asERROR;
        if (const int code = step.Run(reg); code < 0)
            return code;
    }

    userDataGuard.Keep = true;
    state.BindingsActive = true;
    return asSUCCESS;
}

} // namespace

bool BML_RegisterAngelScriptBindingsForContext(ModContext *context) {
    if (!context)
        return false;

    BML::ScriptExtensionState &state = context->EnsureScriptExtensionState();
    if (state.ExtensionRegistered)
        return false;

    CKTimeManager *timeManager = context->GetTimeManager();
    const CKDWORD now = timeManager ? timeManager->GetMainTickCount() : 0;
    if (timeManager && state.NextRegistrationAttemptTick != 0 &&
        now < state.NextRegistrationAttemptTick)
        return false;

    if (!state.Adapter.Refresh(context->GetCKContext())) {
        if (context->GetLogger() &&
            state.LogLimiter.ShouldLog(state.Adapter.GetState(), state.Adapter.GetDiagnostic())) {
            context->GetLogger()->Warn("BML AngelScript bindings unavailable: %s",
                                       state.Adapter.GetDiagnostic().c_str());
        }
        if (timeManager)
            state.NextRegistrationAttemptTick = now + kRegistrationRetryTicks;
        return false;
    }

    CKAngelScript *angelScript = state.Adapter.GetAngelScript();
    const CKAngelScriptAdapter::Api &api = state.Adapter.GetApi();

    CKAngelScriptEngineExtension extension = {};
    if (api.InitEngineExtension)
        api.InitEngineExtension(&extension);
    else
        extension.Size = sizeof(extension);
    extension.Name = kExtensionName;
    extension.Register = RegisterBMLAngelScript;
    extension.UserData = context;
    extension.Flags = CKAS_ENGINEEXTENSION_DEFAULT;

    CKAngelScriptResult result = {};
    if (api.InitResult)
        api.InitResult(&result);
    else
        result.Size = sizeof(result);

    const CKAS_STATUS status = api.RegisterEngineExtension(angelScript, &extension, &result);
    if (status == CKAS_OK) {
        state.LogLimiter.Reset();
        state.NextRegistrationAttemptTick = 0;
        state.ExtensionRegistered = true;
        if (context->GetLogger())
            context->GetLogger()->Info("Registered BML AngelScript bindings");
        return true;
    }

    if (status == CKAS_EXECUTIONFAILED) {
        if (context->GetLogger()) {
            const char *message =
                !state.LastError.empty() ? state.LastError.c_str() : result.ErrorMessage;
            context->GetLogger()->Warn("Failed to register BML AngelScript declarations: code=%d %s",
                                       result.AngelScriptCode, message ? message : "");
        }

        if (!TeardownExtensionLocked(context, state, true)) {
            state.ExtensionRegistered = true;
            state.BindingsActive = false;
        }
        if (timeManager)
            state.NextRegistrationAttemptTick = now + kRegistrationRetryTicks;
        return false;
    }

    if (context->GetLogger()) {
        context->GetLogger()->Warn("Failed to register BML AngelScript bindings: %s",
                                   CKAngelScriptAdapter::FormatResult(status, result).c_str());
    }
    if (timeManager)
        state.NextRegistrationAttemptTick = now + kRegistrationRetryTicks;
    return false;
}

bool BML_TryRegisterAngelScriptBindings(ModContext *context) {
    if (!context || !context->IsInited() || context->IsAngelScriptExtensionRegistered())
        return false;
    return BML_RegisterAngelScriptBindingsForContext(context);
}

bool BML_UnregisterAngelScriptBindings(ModContext *context) {
    if (!context)
        return true;

    BML::ScriptExtensionState *state = context->GetScriptExtensionState();
    if (!state || (!state->ExtensionRegistered && !state->BindingsActive))
        return true;

    if (!TeardownExtensionLocked(context, *state, false))
        return false;

    if (context->GetLogger())
        context->GetLogger()->Info("Unregistered BML AngelScript bindings");
    return true;
}

#endif
