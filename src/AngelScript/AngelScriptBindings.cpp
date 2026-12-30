#include "AngelScriptBindings.h"

#include "Loader/ModContext.h"

#include <string>

#include "BML/BML.h"
#include "BML/Bui.h"
#include "BML/DataShare.h"
#include "BML/IConfig.h"
#include "BML/Types.h"
#include "BML/InputHook.h"
#include "BML/ILogger.h"

#if BML_ENABLE_ANGELSCRIPT

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <new>
#include <span>
#include <string_view>
#include <vector>
#include <utility>

#include "Bindings/ScriptBindingHelpers.h"

#include <angelscript.h>

#include "AngelScript/generated/BMLImGuiAngelScriptBindings.h"
#include "AngelScriptImGuiBindings.h"
#include "Mods/BMLMod.h"
#include "CKAngelScriptAdapter.h"
#include "ScriptApiSurface.h"
#include "ScriptAvailabilityLogLimiter.h"
#include "ScriptCallbackEvents.h"
#include "ScriptFacadeAccess.h"
#include "ScriptFunctionSupport.h"
#include "ScriptHookBlockService.h"
#include "ScriptImcRecord.h"
#include "ScriptImcService.h"
#include "ScriptMenuPageService.h"
#include "ScriptMod.h"
#include "ScriptModContextView.h"
#include "ScriptBuiltinFacade.h"
#include "ScriptBehavior.h"
#include "ScriptModRuntime.h"
#include "ScriptStateBag.h"
#include "ScriptTimerService.h"
#include "UI/GameFontCatalog.h"
#include "Behavior/World.h"
#include "BML/BB/Physics.hpp"
#include "UI/Overlay.h"

static constexpr const char *kExtensionName = "BML";
static constexpr const char *kBehaviorTypes = "BML.BehaviorTypes";
static constexpr CKDWORD kRegistrationRetryTicks = 300;

static CKAngelScriptAdapter g_AngelScriptHost;
static std::string g_LastRegistrationError;
static BML::ScriptAvailabilityLogLimiter g_UnavailableLogLimiter;
static CKDWORD g_NextRegistrationAttemptTick = 0;

static ModContext *GetActiveContext() {
    ModContext *context = BML_GetModContext();
    return context && context->IsInited() ? context : nullptr;
}

static bool RequireContext(ModContext *&context) {
    context = GetActiveContext();
    return context != nullptr;
}

static bool RequireLoadedContext(ModContext *&context) {
    return RequireContext(context) && context->AreModsLoaded();
}

static std::string CopyAndFree(char *value) {
    if (!value)
        return {};
    std::string result(value);
    BML_FreeString(value);
    return result;
}

bool ShouldLogAngelScriptUnavailable(CKAngelScriptAdapter::State state, const std::string &diagnostic) {
    return g_UnavailableLogLimiter.ShouldLog(state, diagnostic);
}

void ResetAngelScriptUnavailableLog() {
    g_UnavailableLogLimiter.Reset();
}

bool IsForbiddenRegistrationDeclaration(const char *declaration, const char **matchedToken) {
    const char *forbiddenTokens[] = {
        "CKBehaviorContext",
        "CKBehaviorPrototype",
        "CKBehaviorIO",
        "CKBehaviorLink",
        "CKBehaviorPin",
        "CKObjectDeclaration",
        "CKParameter@",
        "CKParameterIn",
        "CKParameterOut",
        "CKBehaviorSlot",
        "BehaviorSlot",
        "InputParameter",
        "OutputParameter",
        "RegisterBehavior",
        "RegisterBB",
        "BB_",
        "generated helper",
        "GeneratedHelper",
    };

    if (!declaration)
        return false;

    for (const char *token : forbiddenTokens) {
        if (std::strstr(declaration, token)) {
            if (matchedToken)
                *matchedToken = token;
            return true;
        }
    }
    return false;
}

bool CheckRegistrationSurfaceText(const char *category, const char *owner, const char *text) {
    const char *matchedToken = nullptr;
    if (!IsForbiddenRegistrationDeclaration(text, &matchedToken))
        return true;

    g_LastRegistrationError = "BML AngelScript ";
    g_LastRegistrationError += category ? category : "registration text";
    if (owner && owner[0]) {
        g_LastRegistrationError += " for ";
        g_LastRegistrationError += owner;
    }
    g_LastRegistrationError += " exposes forbidden symbol '";
    g_LastRegistrationError += matchedToken ? matchedToken : "<unknown>";
    g_LastRegistrationError += "': ";
    g_LastRegistrationError += text ? text : "<unknown>";
    return false;
}

bool CheckRegistrationDeclaration(const char *declaration) {
    return CheckRegistrationSurfaceText("declaration", nullptr, declaration);
}

bool UsesScriptStringType(const char *declaration) {
    return declaration && std::strstr(declaration, "string") != nullptr;
}

bool CheckNoNativeScriptStringBoundary(const char *category,
                                       const char *owner,
                                       const char *declaration,
                                       asDWORD callConvention) {
    if (!UsesScriptStringType(declaration) || callConvention == asCALL_GENERIC)
        return true;

    g_LastRegistrationError = "BML AngelScript ";
    g_LastRegistrationError += category ? category : "registration";
    if (owner && owner[0]) {
        g_LastRegistrationError += " for ";
        g_LastRegistrationError += owner;
    }
    g_LastRegistrationError += " uses script string through a native calling convention: ";
    g_LastRegistrationError += declaration ? declaration : "<unknown>";
    return false;
}

bool CheckNoDirectScriptStringProperty(const char *owner, const char *declaration) {
    if (!UsesScriptStringType(declaration))
        return true;

    g_LastRegistrationError = "BML AngelScript object property for ";
    g_LastRegistrationError += owner ? owner : "<unknown>";
    g_LastRegistrationError += " exposes script string through a direct native field: ";
    g_LastRegistrationError += declaration ? declaration : "<unknown>";
    return false;
}

bool CheckRegistration(int code, const char *declaration, const char *owner = nullptr) {
    if (code >= 0)
        return true;

    g_LastRegistrationError = "Failed to register BML AngelScript declaration: ";
    g_LastRegistrationError += BML::RegistrationFailure(code, declaration, owner);
    return false;
}

bool RequireType(asIScriptEngine *engine, const char *typeName, const char **errorMessage) {
    if (engine->GetTypeInfoByName(typeName))
        return true;

    g_LastRegistrationError = "BML AngelScript registration requires type ";
    g_LastRegistrationError += typeName;
    if (errorMessage)
        *errorMessage = g_LastRegistrationError.c_str();
    return false;
}

#define BML_AS_REGISTER(expr, declaration) BML_AS_REGISTER_FOR(nullptr, expr, declaration)
#define BML_AS_REGISTER_FOR(owner, expr, declaration)             \
    do {                                                          \
        if (!CheckRegistrationDeclaration(declaration)) {          \
            engine->SetDefaultNamespace("");                      \
            if (errorMessage) *errorMessage = g_LastRegistrationError.c_str(); \
            return asERROR;                                       \
        }                                                         \
        const int bmlAsResult = (expr);                           \
        if (!CheckRegistration(bmlAsResult, declaration, owner)) { \
            engine->SetDefaultNamespace("");                      \
            if (errorMessage) *errorMessage = g_LastRegistrationError.c_str(); \
            return bmlAsResult;                                   \
        }                                                         \
    } while (false)

namespace {

using BMLAS_CommandDefinition = BML::ScriptCommandDefinition;
using BMLAS_MenuPageDefinition = BML::ScriptMenuPageDefinition;
using BMLAS_ConfigEvent = BML::ScriptConfigEventView;
using BMLAS_HookBlockEvent = BML::ScriptHookBlockEventView;

struct ScriptFunction {
    const char *Declaration;
    asSFuncPtr Function;
    asDWORD CallConvention;
};

struct ScriptFunctionGroup {
    const char *Owner;
    std::span<const ScriptFunction> Functions;
};

struct ScriptEnumValue {
    const char *Name;
    int Value;
};

namespace Access = BML::ScriptFacadeAccess;

// Each module keeps adapters next to their script declarations. Both validation
// and registration walk the same groups after all types have been declared.
#include "Bindings/Core.inl"
#include "Bindings/Input.inl"
#include "Bindings/Config.inl"
#include "Bindings/Engine.inl"
#include "Bindings/Gameplay.inl"
#include "Bindings/Services.inl"
#include "Bindings/Events.inl"
#include "Bindings/Mods.inl"
#include "Bindings/Ui.inl"
#include "Bindings/Imc.inl"
#include "Bindings/Types.inl"

static const ScriptFunctionGroup kMethods[] = {
    {"ObjectLoadResult", kObjectLoadResultMethods},
    {"Logger", kLoggerMethods},
    {"Config", kConfigMethods},
    {"ConfigProperty", kConfigPropertyMethods},
    {"ModContext", kModContextMethods},
    {"StateBag", kStateBagMethods},
    {"TimerRef", kTimerRefMethods},
    {"TimerEvent", kTimerEventMethods},
    {"DataShareEvent", kDataShareEventMethods},
    {"DataShareRequestRef", kDataShareRequestRefMethods},
    {"ImcRequestRef", kImcRequestRefMethods},
    {"ImcSubscriptionRef", kImcSubscriptionRefMethods},
    {"HookBlockEvent", kHookBlockEventMethods},
    {"HookBlockRef", kHookBlockRefMethods},
    {"InputHook", kInputHookMethods},
    {"ModRef", kModRefMethods},
    {"RenderEvent", kRenderEventMethods},
    {"CheatEvent", kCheatEventMethods},
    {"LoadObjectEvent", kLoadObjectEventMethods},
    {"LoadScriptEvent", kLoadScriptEventMethods},
    {"CommandEvent", kCommandEventMethods},
    {"ConfigEvent", kConfigEventMethods},
    {"CommandCompletion", kCommandCompletionMethods},
    {"CommandRef", kCommandRefMethods},
    {"MenuPageFrame", kMenuPageFrameMethods},
    {"MenuPageRef", kMenuPageRefMethods},
    {"PhysicalizeEvent", kPhysicalizeEventMethods},
    {"ObjectEvent", kObjectEventMethods},
};

static const ScriptFunctionGroup kGlobals[] = {
    {"BML", kGlobalFunctions},
    {"BML::Detail", ImcBridge::Functions},
    {"BML::Path", kPathFunctions},
    {"BML::Speedrun", kSpeedrunFunctions},
    {"BML::CK", kCkFunctions},
    {"BML::Physics", kPhysicsFunctions},
    {"BML::Text", kTextFunctions},
    {"BML::Hook", kHookFunctions},
    {"BML::UI", kUiFunctions},
};

bool CheckScriptApiRegistrationSurface() {
    for (const BML::ScriptCallbackDescriptor &callback : BML::ScriptApiSurface::Callbacks()) {
        if (!CheckRegistrationSurfaceText("callback name", nullptr, callback.Name) ||
            !CheckRegistrationSurfaceText("callback declaration", callback.Name, callback.Declaration) ||
            !CheckRegistrationSurfaceText("callback diagnostic", callback.Name, callback.FailurePrefix)) {
            return false;
        }
    }

    for (const BML::ScriptTypedefDescriptor &type : BML::ScriptApiSurface::Typedefs()) {
        if (!CheckRegistrationSurfaceText("typedef name", nullptr, type.Name) ||
            !CheckRegistrationSurfaceText("typedef target", type.Name, type.TargetType) ||
            !CheckRegistrationSurfaceText("typedef declaration", type.Name, type.Declaration)) {
            return false;
        }
    }

    for (const BML::ScriptIntegerConstantDescriptor &constant : BML::ScriptApiSurface::GameEventConstants()) {
        if (!CheckRegistrationSurfaceText("integer constant", nullptr, constant.Declaration))
            return false;
    }

    for (const BML::ScriptEnumDescriptor &enumInfo : BML::ScriptApiSurface::Enums()) {
        if (!CheckRegistrationSurfaceText("enum name", nullptr, enumInfo.Name) ||
            !CheckRegistrationSurfaceText("enum declaration", enumInfo.Name, enumInfo.Declaration)) {
            return false;
        }
        for (const BML::ScriptEnumValueDescriptor &value : BML::ScriptDescriptorSpan<BML::ScriptEnumValueDescriptor>{enumInfo.Values, enumInfo.ValueCount}) {
            if (!CheckRegistrationSurfaceText("enum value", enumInfo.Name, value.Name) ||
                !CheckRegistrationSurfaceText("enum value diagnostic", enumInfo.Name, value.DiagnosticName)) {
                return false;
            }
        }
    }

    for (const BML::ScriptEventTypeDescriptor &eventType : BML::ScriptApiSurface::EventTypes()) {
        if (!CheckRegistrationSurfaceText("event type name", nullptr, eventType.Name) ||
            !CheckRegistrationSurfaceText("event type declaration", eventType.Name, eventType.Declaration)) {
            return false;
        }
        for (const BML::ScriptEventMemberDescriptor &member : BML::ScriptDescriptorSpan<BML::ScriptEventMemberDescriptor>{eventType.Members, eventType.MemberCount}) {
            if (!CheckRegistrationSurfaceText("event member declaration", eventType.Name, member.Declaration) ||
                !CheckRegistrationSurfaceText("event member diagnostic", eventType.Name, member.DiagnosticName)) {
                return false;
            }
        }
    }

    return true;
}

bool CheckScriptFacadeRegistrationSurface() {
    if (!CheckScriptApiRegistrationSurface())
        return false;
    for (const auto &type : kTypes)
        if (!CheckRegistrationDeclaration(type.Name))
            return false;
    for (const auto &name : kInterfaces)
        if (!CheckRegistrationDeclaration(name))
            return false;
    for (const auto &method : kInterfaceMethods)
        if (!CheckRegistrationDeclaration(method.Owner) ||
            !CheckRegistrationSurfaceText("interface method", method.Owner, method.Declaration))
            return false;
    for (const auto &decl : kFuncdefs)
        if (!CheckRegistrationDeclaration(decl))
            return false;
    for (const auto &field : kProperties)
        if (!CheckRegistrationDeclaration(field.Owner) ||
            !CheckRegistrationSurfaceText("object property", field.Owner, field.Declaration) ||
            !CheckNoDirectScriptStringProperty(field.Owner, field.Declaration))
            return false;
    for (const auto &field : kStringFields)
        if (!CheckRegistrationDeclaration(field.Owner) ||
            !CheckRegistrationSurfaceText("string accessor", field.Owner, field.Declaration))
            return false;
    for (const auto &values : {std::span<const ScriptEnumValue>(kFontTypeRegistrations),
                               std::span<const ScriptEnumValue>(kUiButtonTypeRegistrations)})
        for (const auto &value : values)
            if (!CheckRegistrationDeclaration(value.Name))
                return false;

    auto check = [](const char *category, std::span<const ScriptFunctionGroup> groups) {
        for (const auto &[owner, functions] : groups) {
            if (!CheckRegistrationDeclaration(owner))
                return false;
            for (const auto &[decl, fn, convention] : functions)
                if (!CheckRegistrationSurfaceText(category, owner, decl) ||
                    !CheckNoNativeScriptStringBoundary(category, owner, decl, convention))
                    return false;
        }
        return true;
    };
    return check("object method", kMethods) && check("IMC method", kImcMethods) &&
           check("global function", kGlobals);
}

int RegisterScriptEnumsAndConstants(asIScriptEngine *engine, const char **errorMessage) {
    for (const BML::ScriptTypedefDescriptor &type : BML::ScriptApiSurface::Typedefs()) {
        BML_AS_REGISTER(engine->RegisterTypedef(type.Name, type.TargetType), type.Declaration);
    }
    for (const BML::ScriptIntegerConstantDescriptor &constant : BML::ScriptApiSurface::GameEventConstants()) {
        BML_AS_REGISTER(engine->RegisterGlobalProperty(constant.Declaration, const_cast<int *>(&constant.Value)), constant.Declaration);
    }
    for (const BML::ScriptIntegerConstantDescriptor &constant : BML::ScriptApiSurface::ErrorConstants()) {
        BML_AS_REGISTER(engine->RegisterGlobalProperty(constant.Declaration, const_cast<int *>(&constant.Value)), constant.Declaration);
    }
    for (const BML::ScriptEnumDescriptor &enumInfo : BML::ScriptApiSurface::Enums()) {
        BML_AS_REGISTER(engine->RegisterEnum(enumInfo.Name), enumInfo.Declaration);
        for (const BML::ScriptEnumValueDescriptor &value : BML::ScriptDescriptorSpan<BML::ScriptEnumValueDescriptor>{enumInfo.Values, enumInfo.ValueCount}) {
            BML_AS_REGISTER(engine->RegisterEnumValue(enumInfo.Name, value.Name, value.Value), value.DiagnosticName);
        }
    }
    BML_AS_REGISTER(engine->RegisterEnum("FontType"), "enum FontType");
    for (const auto &registration : kFontTypeRegistrations) {
        BML_AS_REGISTER_FOR("FontType", engine->RegisterEnumValue("FontType", registration.Name, registration.Value), registration.Name);
    }
    return asSUCCESS;
}

int RegisterScriptFacade(asIScriptEngine *engine, const char **errorMessage) {
    if (!CheckScriptFacadeRegistrationSurface()) {
        if (errorMessage)
            *errorMessage = g_LastRegistrationError.c_str();
        return asERROR;
    }
    const int enums = RegisterScriptEnumsAndConstants(engine, errorMessage);
    if (enums < 0)
        return enums;

    for (const auto &type : kTypes)
        BML_AS_REGISTER(engine->RegisterObjectType(type.Name, type.Size, type.Flags), type.Name);
    for (const auto &[owner, decl, offset] : kProperties)
        BML_AS_REGISTER_FOR(owner, engine->RegisterObjectProperty(owner, decl, offset), decl);
    for (const auto &name : kInterfaces)
        BML_AS_REGISTER(engine->RegisterInterface(name), name);
    for (const auto &[owner, decl] : kInterfaceMethods)
        BML_AS_REGISTER_FOR(owner, engine->RegisterInterfaceMethod(owner, decl), decl);
    for (const auto &decl : kFuncdefs)
        BML_AS_REGISTER(engine->RegisterFuncdef(decl), decl);

    // Scoped objects and the StateBag factory have individual ownership rules.
    BML_AS_REGISTER(engine->RegisterObjectBehaviour("ModContext", asBEHAVE_FACTORY, "ModContext@ f()",
                    asFUNCTION(BMLAS_CreateInvalidModContext), asCALL_CDECL), "ModContext@ ModContext factory");
    BML_AS_REGISTER(engine->RegisterObjectBehaviour("ModContext", asBEHAVE_RELEASE, "void f()",
                    asFUNCTION(BMLAS_ReleaseModContext), asCALL_CDECL_OBJLAST), "void ModContext release");
    BML_AS_REGISTER(engine->RegisterObjectBehaviour("CommandCompletion", asBEHAVE_FACTORY, "CommandCompletion@ f()",
                    asFUNCTION(BMLAS_CreateInvalidCommandCompletion), asCALL_CDECL), "CommandCompletion@ factory");
    BML_AS_REGISTER(engine->RegisterObjectBehaviour("CommandCompletion", asBEHAVE_RELEASE, "void f()",
                    asFUNCTION(BMLAS_ReleaseCommandCompletion), asCALL_CDECL_OBJLAST), "void CommandCompletion release");
    BML_AS_REGISTER(engine->RegisterObjectBehaviour("MenuPageFrame", asBEHAVE_FACTORY, "MenuPageFrame@ f()",
                    asFUNCTION(BMLAS_CreateInvalidMenuPageFrame), asCALL_CDECL), "MenuPageFrame@ factory");
    BML_AS_REGISTER(engine->RegisterObjectBehaviour("MenuPageFrame", asBEHAVE_RELEASE, "void f()",
                    asFUNCTION(BMLAS_ReleaseMenuPageFrame), asCALL_CDECL_OBJLAST), "void MenuPageFrame release");
    BML_AS_REGISTER(engine->RegisterObjectBehaviour("StateBag", asBEHAVE_FACTORY, "StateBag@ f()",
                    asFUNCTION(BMLAS_CreateStateBag), asCALL_CDECL), "StateBag@ StateBag factory");

    for (const auto &[owner, decl, fn] : kStringFields)
        BML_AS_REGISTER_FOR(owner, engine->RegisterObjectMethod(owner, decl, fn, asCALL_GENERIC), decl);

    BML::ScriptRegistrationContext reg{engine, errorMessage, "facade"};
    try {
        for (const auto &type : kTypes)
            if (type.Bind)
                type.Bind(reg, type.Name);
    } catch (const std::exception &e) {
        return reg.Fail(e.what());
    }

    const int imc = RegisterScriptImcBridge(engine, errorMessage);
    if (imc < 0)
        return imc;
    for (const auto &[owner, methods] : kMethods)
        for (const auto &[decl, fn, convention] : methods)
            BML_AS_REGISTER_FOR(owner, engine->RegisterObjectMethod(owner, decl, fn, convention), decl);

    {
        BML::ScopedScriptNamespace ns(engine, "BML::UI");
        BML_AS_REGISTER(ns.Status(), "BML::UI");
        BML_AS_REGISTER(engine->RegisterEnum("ButtonType"), "ButtonType");
        for (const auto &[name, value] : kUiButtonTypeRegistrations)
            BML_AS_REGISTER_FOR("BML::UI::ButtonType", engine->RegisterEnumValue("ButtonType", name, value), name);
    }
    for (const auto &[owner, functions] : kGlobals) {
        BML::ScopedScriptNamespace ns(engine, owner);
        BML_AS_REGISTER(ns.Status(), owner);
        for (const auto &[decl, fn, convention] : functions)
            BML_AS_REGISTER_FOR(owner, engine->RegisterGlobalFunction(decl, fn, convention), decl);
    }
    return RegisterScriptBuiltinFacade(engine, errorMessage);
}

} // namespace

int RegisterImGuiBindings(asIScriptEngine *engine, const char **errorMessage) {
    BML_AS_REGISTER(engine->SetDefaultNamespace(""), "SetDefaultNamespace(empty)");
    const int imguiResult = RegisterBMLImGuiAngelScriptBindings(engine, errorMessage);
    if (imguiResult < 0) {
        engine->SetDefaultNamespace("");
        if (errorMessage && *errorMessage) {
            g_LastRegistrationError = *errorMessage;
        } else {
            CheckRegistration(imguiResult, "RegisterBMLImGuiAngelScriptBindings(engine)");
            if (errorMessage)
                *errorMessage = g_LastRegistrationError.c_str();
        }
        return imguiResult;
    }

    return asSUCCESS;
}

int RegisterBMLAngelScript(asIScriptEngine *engine,
                           CKAngelScript *,
                           void *userData,
                           const char **errorMessage) {
    auto *context = static_cast<ModContext *>(userData);
    if (!engine || !context) {
        g_LastRegistrationError = "BML AngelScript registration received a null engine or context.";
        if (errorMessage)
            *errorMessage = g_LastRegistrationError.c_str();
        return asERROR;
    }

    context->SetAngelScriptBindingsRegistered(false);

    const char *requiredTypes[] = {
        "CKContext",
        "CKRenderContext",
        "CKAttributeManager",
        "CKBehaviorManager",
        "CKCollisionManager",
        "CKMessageManager",
        "CKPathManager",
        "CKParameterManager",
        "CKRenderManager",
        "CKSoundManager",
        "CKTimeManager",
        "CKObject",
        "CKDataArray",
        "CKGroup",
        "CKMaterial",
        "CKMesh",
        "CK2dEntity",
        "CK3dEntity",
        "CK3dObject",
        "CKCamera",
        "CKTargetCamera",
        "CKLight",
        "CKTargetLight",
        "CKSound",
        "CKTexture",
        "CKBehavior",
        "CKBeObject",
        "CKKEYBOARD",
        "CK_MOUSEBUTTON",
        "CK_OBJECT_SHOWOPTION",
        "Vx2DVector",
        "VxVector",
    };

    for (const char *typeName : requiredTypes) {
        if (!RequireType(engine, typeName, errorMessage))
            return asERROR;
    }

    const int imguiResult = RegisterImGuiBindings(engine, errorMessage);
    if (imguiResult < 0) {
        engine->SetDefaultNamespace("");
        return imguiResult;
    }

    BML_AS_REGISTER(engine->SetDefaultNamespace("BML"), "namespace BML");

    const int facadeResult = RegisterScriptFacade(engine, errorMessage);
    if (facadeResult < 0) {
        engine->SetDefaultNamespace("");
        return facadeResult;
    }

    const int behaviorResult = BML::RegisterScriptBehavior(engine, errorMessage);
    if (behaviorResult < 0) {
        engine->SetDefaultNamespace("");
        return behaviorResult;
    }

    engine->SetDefaultNamespace("");
    context->SetAngelScriptBindingsRegistered(true);
    return asSUCCESS;
}

#undef BML_AS_REGISTER_FOR
#undef BML_AS_REGISTER

static bool UnregisterBindingGroups(const CKAngelScriptAdapter::Api &api, CKAngelScript *runtime,
                                    ModContext *context) {
    for (const char *name : {kExtensionName, kBehaviorTypes}) {
        CKAngelScriptResult result = {};
        api.InitResult(&result);
        const auto status = api.UnregisterEngineExtension(runtime, name, &result);
        if (status != CKAS_OK && status != CKAS_NOTFOUND) {
            if (context->GetLogger())
                context->GetLogger()->Warn("Failed to unregister BML AngelScript bindings: %s",
                    CKAngelScriptAdapter::FormatResult(status, result).c_str());
            return false;
        }
    }
    return true;
}

bool BML_TryRegisterAngelScriptBindings(ModContext *context) {
    if (!context || !context->IsInited() || context->IsAngelScriptExtensionRegistered())
        return false;

    CKTimeManager *timeManager = context->GetTimeManager();
    const CKDWORD now = timeManager ? timeManager->GetMainTickCount() : 0;
    if (timeManager && g_NextRegistrationAttemptTick != 0 && now < g_NextRegistrationAttemptTick)
        return false;

    if (!g_AngelScriptHost.Refresh(context->GetCKContext())) {
        if (context->GetLogger() &&
            ShouldLogAngelScriptUnavailable(g_AngelScriptHost.GetState(), g_AngelScriptHost.GetDiagnostic())) {
            context->GetLogger()->Warn("BML AngelScript bindings unavailable: %s",
                                       g_AngelScriptHost.GetDiagnostic().c_str());
        }
        if (timeManager)
            g_NextRegistrationAttemptTick = now + kRegistrationRetryTicks;
        return false;
    }

    CKAngelScript *angelScript = g_AngelScriptHost.GetAngelScript();
    const CKAngelScriptAdapter::Api &api = g_AngelScriptHost.GetApi();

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
    // array<T> specializations retain T's registration group. Register element
    // types first so methods using their arrays can be removed before them.
    auto types = extension;
    types.Name = kBehaviorTypes;
    types.Register = [](asIScriptEngine *engine, CKAngelScript *, void *, const char **) -> int {
        return BML::RegisterBehaviorSnapshots(engine) ? asSUCCESS : asERROR;
    };
    g_LastRegistrationError.clear();
    const auto registered = api.RegisterEngineExtension(angelScript, &types, &result);
    if (registered != CKAS_OK) {
        if (context->GetLogger())
            context->GetLogger()->Warn("Failed to register BML Behavior types: %s",
                                        CKAngelScriptAdapter::FormatResult(registered, result).c_str());
        if (timeManager)
            g_NextRegistrationAttemptTick = now + kRegistrationRetryTicks;
        return false;
    }
    const CKAS_STATUS status = api.RegisterEngineExtension(angelScript, &extension, &result);
    if (status == CKAS_OK) {
        ResetAngelScriptUnavailableLog();
        g_NextRegistrationAttemptTick = 0;
        context->SetAngelScriptExtensionRegistered(true);
        context->SetAngelScriptBindingsRegistered(true);
        if (context->GetLogger())
            context->GetLogger()->Info("Registered BML AngelScript bindings");
        return true;
    }

    context->SetAngelScriptExtensionRegistered(!UnregisterBindingGroups(api, angelScript, context));
    context->SetAngelScriptBindingsRegistered(false);
    if (status == CKAS_EXECUTIONFAILED) {
        if (context->GetLogger()) {
            const char *message = !g_LastRegistrationError.empty()
                                      ? g_LastRegistrationError.c_str()
                                      : result.ErrorMessage;
            context->GetLogger()->Warn("Failed to register BML AngelScript declarations: code=%d %s",
                                       result.AngelScriptCode,
                                       message ? message : "");
        }
        if (timeManager)
            g_NextRegistrationAttemptTick = now + kRegistrationRetryTicks;
        return false;
    }

    if (context->GetLogger()) {
        context->GetLogger()->Warn("Failed to register BML AngelScript bindings: %s",
                                   CKAngelScriptAdapter::FormatResult(status, result).c_str());
    }
    if (timeManager)
        g_NextRegistrationAttemptTick = now + kRegistrationRetryTicks;
    return false;
}

static constexpr std::string_view ScriptModulePrefix = "bml.script.entry.";
static constexpr std::string_view ReplacementModulePrefix =
    "__ckas_replace_candidate_";
static constexpr int MaximumGarbageCollectionPasses = 8;
static constexpr asDWORD GarbageCollectionFlags =
    asGC_FULL_CYCLE | asGC_DESTROY_GARBAGE | asGC_DETECT_GARBAGE;

static bool IsBmlOwnedScriptModuleName(std::string_view moduleName) {
    return moduleName.starts_with(ScriptModulePrefix) ||
           (moduleName.starts_with(ReplacementModulePrefix) &&
            moduleName.find(ScriptModulePrefix) != std::string_view::npos);
}

static void CollectScriptModuleNames(asIScriptEngine *engine,
                                     std::vector<std::string> &names) {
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

static void CollectGarbage(asIScriptEngine *engine) {
    if (!engine)
        return;
    for (int pass = 0; pass < MaximumGarbageCollectionPasses; ++pass) {
        if (engine->GarbageCollect(GarbageCollectionFlags) == 0)
            break;
    }
}

static bool ReleaseBmlOwnedScriptModules(const CKAngelScriptAdapter::Api &api,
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
        const CKAS_STATUS status = api.UnloadModule(
            angelScript, name.c_str(), &result);
        if (status == CKAS_OK || status == CKAS_NOTFOUND)
            continue;

        // A failed public unload means CKAngelScript still owns live handles,
        // imports, components, or async work for this module. Bypassing that
        // state machine with asIScriptModule::Discard would leave its registry
        // pointing at discarded code.
        released = false;
        if (context && context->GetLogger()) {
            context->GetLogger()->Warn(
                "Failed to release BML AngelScript module '%s': %s",
                name.c_str(),
                CKAngelScriptAdapter::FormatResult(status, result).c_str());
        }
    }
    return released;
}

static bool ReleaseAngelScriptBindingConsumers(
    const CKAngelScriptAdapter::Api &api,
    CKAngelScript *angelScript,
    ModContext *context) {
    if (!api.InitResult || !api.BorrowEngine || !angelScript) {
        if (context && context->GetLogger()) {
            context->GetLogger()->Warn(
                "Cannot release BML AngelScript modules: "
                "cleanup API is unavailable.");
        }
        return false;
    }

    asIScriptEngine *engine = nullptr;
    CKAngelScriptResult result = {};
    api.InitResult(&result);
    const CKAS_STATUS status = api.BorrowEngine(
        angelScript, &engine, &result);
    if (status != CKAS_OK || !engine) {
        if (context && context->GetLogger()) {
            context->GetLogger()->Warn(
                "Failed to borrow the AngelScript engine for BML cleanup: %s",
                CKAngelScriptAdapter::FormatResult(status, result).c_str());
        }
        return false;
    }

    CollectGarbage(engine);
    const bool released = ReleaseBmlOwnedScriptModules(
        api, angelScript, engine, context);
    CollectGarbage(engine);
    return released;
}

void BML_UnregisterAngelScriptBindings(ModContext *context) {
    if (!context || !context->IsAngelScriptExtensionRegistered())
        return;

    bool unregistered = false;
    if (g_AngelScriptHost.Refresh(context->GetCKContext())) {
        const CKAngelScriptAdapter::Api &api = g_AngelScriptHost.GetApi();
        CKAngelScript *angelScript = g_AngelScriptHost.GetAngelScript();
        if (!ReleaseAngelScriptBindingConsumers(api, angelScript, context))
            return;

        unregistered = UnregisterBindingGroups(api, angelScript, context);
    }

    if (!unregistered)
        return;
    context->SetAngelScriptExtensionRegistered(false);
    context->SetAngelScriptBindingsRegistered(false);
    g_NextRegistrationAttemptTick = 0;
}

#else

bool BML_TryRegisterAngelScriptBindings(ModContext *) {
    return false;
}

void BML_UnregisterAngelScriptBindings(ModContext *) {}

#endif
