#include "AngelScript/Bindings/ScriptBindingContext.h"

#include <cstring>
#include <limits>
#include <new>

#include "AngelScript/ScriptRuntimeScope.h"
#include "AngelScript/ScriptStringInterop.h"
#include "Loader/ModContext.h"

namespace BML {
namespace {

thread_local ScriptRegistrationContext *g_ActiveRegistrationContext = nullptr;

bool IsForbiddenSymbol(const char *text, const char **matchedToken) {
    static constexpr const char *kForbiddenTokens[] = {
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

    if (!text)
        return false;
    for (const char *token : kForbiddenTokens) {
        if (std::strstr(text, token)) {
            if (matchedToken)
                *matchedToken = token;
            return true;
        }
    }
    return false;
}

bool UsesScriptString(const char *declaration) {
    return declaration && std::strstr(declaration, "string") != nullptr;
}

} // namespace

ScriptExtensionState *ScriptExtensionState::FromEngine(asIScriptEngine *engine) noexcept {
    if (!engine)
        return nullptr;
    return static_cast<ScriptExtensionState *>(engine->GetUserData(kEngineUserDataType));
}

std::shared_ptr<ScriptExtensionState> ScriptExtensionState::SharedFromEngine(
    asIScriptEngine *engine) noexcept {
    if (ScriptExtensionState *state = FromEngine(engine)) {
        try {
            return state->shared_from_this();
        } catch (...) {
            return {};
        }
    }
    return {};
}

std::shared_ptr<ScriptExtensionState> ScriptExtensionState::SharedFromHost(
    ModContext *host) noexcept {
    return host ? host->GetScriptExtensionStateShared() : std::shared_ptr<ScriptExtensionState>{};
}

void ScriptExtensionState::SetActiveContextException(const char *message) const {
    const CKAngelScriptAdapter::Api &api = Adapter.GetApi();
    CKAngelScript *angelScript = AngelScript ? AngelScript : Adapter.GetAngelScript();
    if (!api.InitResult || !api.SetActiveContextException || !angelScript)
        return;

    CKAngelScriptResult result = {};
    api.InitResult(&result);
    api.SetActiveContextException(
        angelScript, message ? message : "AngelScript host call failed.", &result);
}

void ScriptExtensionState::ClearOnFullTeardown() noexcept {
    if (Engine)
        Engine->SetUserData(nullptr, kEngineUserDataType);
    Adapter = CKAngelScriptAdapter{};
    AngelScript = nullptr;
    Engine = nullptr;
    Host = nullptr;
    LastError.clear();
    LogLimiter.Reset();
    NextRegistrationAttemptTick = 0;
    RegisteredContextTypeId = -1;
    ExtensionRegistered = false;
    BindingsActive = false;
    LoggedBuiOutsideFrame = false;
    LoggedImGuiOutsideFrame = false;
    CompletedSteps.clear();
    FailAtStepForTest = nullptr;
}

ScopedScriptNamespace::ScopedScriptNamespace(asIScriptEngine *engine, const char *ns) noexcept
    : m_Engine(engine) {
    if (!m_Engine)
        return;
    const char *previous = m_Engine->GetDefaultNamespace();
    if (previous)
        m_Previous = previous;
    m_Status = m_Engine->SetDefaultNamespace(ns ? ns : "");
}

ScopedScriptNamespace::~ScopedScriptNamespace() {
    if (m_Engine)
        (void)m_Engine->SetDefaultNamespace(m_Previous.c_str());
}

ScriptRegistrationContext::ScriptRegistrationContext(ScriptExtensionState &state,
                                                     asIScriptEngine *engine,
                                                     const char **errorMessage) noexcept
    : m_State(state),
      m_Engine(engine),
      m_ErrorMessage(errorMessage),
      m_Previous(g_ActiveRegistrationContext) {
    g_ActiveRegistrationContext = this;
}

ScriptRegistrationContext::~ScriptRegistrationContext() {
    g_ActiveRegistrationContext = m_Previous;
}

ScriptRegistrationContext *ScriptRegistrationContext::Current() noexcept {
    return g_ActiveRegistrationContext;
}

int ScriptRegistrationContext::Fail(std::string message, int asCode) {
    m_State.LastError = std::move(message);
    if (m_ErrorMessage)
        *m_ErrorMessage = m_State.LastError.c_str();
    return asCode < 0 ? asCode : asERROR;
}

bool ScriptRegistrationContext::Check(int code, const char *what) {
    if (code >= 0)
        return true;
    std::string message = "Failed to register BML AngelScript declaration: ";
    message += what ? what : "<unknown>";
    message += " returned ";
    message += std::to_string(code);
    (void)Fail(std::move(message), code);
    return false;
}

bool ScriptRegistrationContext::RequireType(const char *typeName) {
    if (m_Engine && typeName && m_Engine->GetTypeInfoByName(typeName))
        return true;
    std::string message = "BML AngelScript registration requires type ";
    message += typeName ? typeName : "<unknown>";
    (void)Fail(std::move(message), asINVALID_TYPE);
    return false;
}

bool ScriptRegistrationContext::EnterStep(const char *stepName) {
    if (stepName)
        m_State.CompletedSteps.push_back(stepName);
#ifdef BML_TEST
    if (stepName && m_State.FailAtStepForTest &&
        std::strcmp(stepName, m_State.FailAtStepForTest) == 0) {
        m_State.FailAtStepForTest = nullptr;
        (void)Fail(std::string("Injected BML AngelScript registration failure at step: ") + stepName,
                   asERROR);
        return false;
    }
#endif
    return true;
}

bool ScriptRegistrationContext::CheckSurfaceText(const char *category,
                                                 const char *owner,
                                                 const char *text) {
    const char *matchedToken = nullptr;
    if (!IsForbiddenSymbol(text, &matchedToken))
        return true;
    std::string message = "BML AngelScript ";
    message += category ? category : "registration text";
    if (owner && owner[0]) {
        message += " for ";
        message += owner;
    }
    message += " exposes forbidden symbol '";
    message += matchedToken ? matchedToken : "<unknown>";
    message += "': ";
    message += text ? text : "<unknown>";
    (void)Fail(std::move(message), asERROR);
    return false;
}

bool ScriptRegistrationContext::CheckDeclaration(const char *declaration) {
    return CheckSurfaceText("declaration", nullptr, declaration);
}

bool ScriptRegistrationContext::CheckNoNativeStringBoundary(const char *category,
                                                            const char *owner,
                                                            const char *declaration,
                                                            asDWORD callConvention) {
    if (!UsesScriptString(declaration) || callConvention == asCALL_GENERIC)
        return true;
    std::string message = "BML AngelScript ";
    message += category ? category : "registration";
    if (owner && owner[0]) {
        message += " for ";
        message += owner;
    }
    message += " uses script string through a native calling convention: ";
    message += declaration ? declaration : "<unknown>";
    (void)Fail(std::move(message), asERROR);
    return false;
}

bool ScriptRegistrationContext::CheckNoDirectStringProperty(const char *owner,
                                                            const char *declaration) {
    if (!UsesScriptString(declaration))
        return true;
    std::string message = "BML AngelScript object property for ";
    message += owner ? owner : "<unknown>";
    message += " exposes script string through a direct native field: ";
    message += declaration ? declaration : "<unknown>";
    (void)Fail(std::move(message), asERROR);
    return false;
}

int CopyBytesToScriptArray(const CKAngelScriptAdapter::Api &api,
                           void *array,
                           const std::vector<uint8_t> &bytes) {
    if (!array || !api.ArrayResize || !api.ArrayGetElementAddress || !api.ArrayClear)
        return array ? BML_ERROR_UNAVAILABLE : BML_ERROR_INVALID_PARAMETER;
    if (bytes.size() > UINT32_MAX ||
        api.ArrayResize(array, static_cast<CKDWORD>(bytes.size())) != CKAS_OK) {
        return BML_ERROR_OUT_OF_MEMORY;
    }
    for (CKDWORD i = 0; i < bytes.size(); ++i) {
        void *out = nullptr;
        if (api.ArrayGetElementAddress(array, i, &out) != CKAS_OK || !out) {
            api.ArrayClear(array);
            return BML_ERROR_FAIL;
        }
        *static_cast<uint8_t *>(out) = bytes[i];
    }
    return BML_OK;
}

int ReadScriptStringArray(const ScriptExtensionState *state,
                          const void *array,
                          std::vector<std::string> &out) try {
    out.clear();
    if (!array)
        return BML_OK;
    if (!state || !state->Engine)
        return BML_ERROR_UNAVAILABLE;
    const CKAngelScriptAdapter::Api &api = state->Adapter.GetApi();
    if (!api.ArrayGetSize || !api.ArrayGetConstElementAddress ||
        !CKAngelScriptAdapter::IsArrayOf(api, array, "string", "", state->Engine, false)) {
        return BML_ERROR_TYPE_MISMATCH;
    }
    CKDWORD count = 0;
    if (api.ArrayGetSize(const_cast<void *>(array), &count) != CKAS_OK)
        return BML_ERROR_FAIL;
    out.reserve(count);
    for (CKDWORD i = 0; i < count; ++i) {
        const void *address = nullptr;
        if (api.ArrayGetConstElementAddress(array, i, &address) != CKAS_OK || !address)
            return BML_ERROR_FAIL;
        std::string value;
        if (!ScriptStringInterop::ReadStringObject(state->Engine, address, value))
            return BML_ERROR_TYPE_MISMATCH;
        out.push_back(std::move(value));
    }
    return BML_OK;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}

int ReadScriptByteArray(const ScriptExtensionState *state,
                        const void *array,
                        std::vector<uint8_t> &out) try {
    out.clear();
    if (!array)
        return BML_ERROR_INVALID_PARAMETER;
    if (!state || !state->Engine)
        return BML_ERROR_UNAVAILABLE;
    const CKAngelScriptAdapter::Api &api = state->Adapter.GetApi();
    if (!api.ArrayGetSize || !api.ArrayGetConstElementAddress)
        return BML_ERROR_UNAVAILABLE;
    if (!CKAngelScriptAdapter::IsArrayOf(api, array, "uint8", "", state->Engine, false))
        return BML_ERROR_TYPE_MISMATCH;
    CKDWORD count = 0;
    if (api.ArrayGetSize(const_cast<void *>(array), &count) != CKAS_OK)
        return BML_ERROR_FAIL;
    out.reserve(count);
    for (CKDWORD i = 0; i < count; ++i) {
        const void *addr = nullptr;
        if (api.ArrayGetConstElementAddress(array, i, &addr) != CKAS_OK || !addr)
            return BML_ERROR_FAIL;
        out.push_back(*static_cast<const uint8_t *>(addr));
    }
    return BML_OK;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}

int WriteScriptByteArray(const ScriptExtensionState *state,
                         void *array,
                         const std::vector<uint8_t> &bytes) {
    if (!array)
        return BML_ERROR_INVALID_PARAMETER;
    if (!state || !state->Engine)
        return BML_ERROR_UNAVAILABLE;
    const CKAngelScriptAdapter::Api &api = state->Adapter.GetApi();
    if (!CKAngelScriptAdapter::IsArrayOf(api, array, "uint8", "", state->Engine, false))
        return BML_ERROR_TYPE_MISMATCH;
    return CopyBytesToScriptArray(api, array, bytes);
}

} // namespace BML
