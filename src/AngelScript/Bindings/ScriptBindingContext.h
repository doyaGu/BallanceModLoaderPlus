#ifndef BML_ANGELSCRIPT_BINDINGS_CONTEXT_H
#define BML_ANGELSCRIPT_BINDINGS_CONTEXT_H

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <angelscript.h>

#include "AngelScript/CKAngelScriptAdapter.h"
#include "AngelScript/ScriptAvailabilityLogLimiter.h"

class ModContext;

namespace BML {

struct ScriptExtensionState final
    : std::enable_shared_from_this<ScriptExtensionState> {
    // Distinct from CKAngelScript's SCRIPT_MANAGER_TYPE (3000).
    static constexpr asPWORD kEngineUserDataType = 0x424D4C31u;

    CKAngelScriptAdapter Adapter;
    CKAngelScript *AngelScript = nullptr;
    asIScriptEngine *Engine = nullptr;
    ModContext *Host = nullptr;

    std::string LastError;
    ScriptAvailabilityLogLimiter LogLimiter;
    CKDWORD NextRegistrationAttemptTick = 0;

    int RegisteredContextTypeId = -1;
    bool ExtensionRegistered = false;
    bool BindingsActive = false;
    bool LoggedBuiOutsideFrame = false;
    bool LoggedImGuiOutsideFrame = false;
    std::vector<const char *> CompletedSteps;
    const char *FailAtStepForTest = nullptr;

    [[nodiscard]] static ScriptExtensionState *FromEngine(asIScriptEngine *engine) noexcept;
    [[nodiscard]] static std::shared_ptr<ScriptExtensionState> SharedFromEngine(
        asIScriptEngine *engine) noexcept;
    [[nodiscard]] static std::shared_ptr<ScriptExtensionState> SharedFromHost(
        ModContext *host) noexcept;

    void SetActiveContextException(const char *message) const;
    void ClearOnFullTeardown() noexcept;
};

class ScopedScriptNamespace final {
public:
    ScopedScriptNamespace(asIScriptEngine *engine, const char *ns) noexcept;
    ~ScopedScriptNamespace();

    ScopedScriptNamespace(const ScopedScriptNamespace &) = delete;
    ScopedScriptNamespace &operator=(const ScopedScriptNamespace &) = delete;

    [[nodiscard]] int Status() const noexcept { return m_Status; }

private:
    asIScriptEngine *m_Engine = nullptr;
    std::string m_Previous;
    int m_Status = asSUCCESS;
};

class ScriptRegistrationContext final {
public:
    ScriptRegistrationContext(ScriptExtensionState &state,
                              asIScriptEngine *engine,
                              const char **errorMessage) noexcept;
    ~ScriptRegistrationContext();

    ScriptRegistrationContext(const ScriptRegistrationContext &) = delete;
    ScriptRegistrationContext &operator=(const ScriptRegistrationContext &) = delete;

    [[nodiscard]] static ScriptRegistrationContext *Current() noexcept;

    [[nodiscard]] ScriptExtensionState &State() noexcept { return m_State; }
    [[nodiscard]] asIScriptEngine *Engine() const noexcept { return m_Engine; }
    [[nodiscard]] const CKAngelScriptAdapter::Api &Api() const noexcept {
        return m_State.Adapter.GetApi();
    }
    [[nodiscard]] const char **ErrorMessageOut() const noexcept { return m_ErrorMessage; }

    bool Check(int code, const char *what);
    int Fail(std::string message, int asCode = asERROR);
    bool RequireType(const char *typeName);
    bool EnterStep(const char *stepName);

    bool CheckSurfaceText(const char *category, const char *owner, const char *text);
    bool CheckDeclaration(const char *declaration);
    bool CheckNoNativeStringBoundary(const char *category,
                                     const char *owner,
                                     const char *declaration,
                                     asDWORD callConvention);
    bool CheckNoDirectStringProperty(const char *owner, const char *declaration);

    template <class T>
    int RegisterRefBehaviors(const char *typeName, const char *label) {
        const int addRef = m_Engine->RegisterObjectBehaviour(
            typeName, asBEHAVE_ADDREF, "void f()", asMETHOD(T, AddRef), asCALL_THISCALL);
        if (!Check(addRef, label))
            return addRef;
        const int release = m_Engine->RegisterObjectBehaviour(
            typeName, asBEHAVE_RELEASE, "void f()", asMETHOD(T, Release), asCALL_THISCALL);
        if (!Check(release, label))
            return release;
        return asSUCCESS;
    }

private:
    ScriptExtensionState &m_State;
    asIScriptEngine *m_Engine = nullptr;
    const char **m_ErrorMessage = nullptr;
    ScriptRegistrationContext *m_Previous = nullptr;
};

int ReadScriptStringArray(const ScriptExtensionState *state,
                          const void *array,
                          std::vector<std::string> &out);
int ReadScriptByteArray(const ScriptExtensionState *state,
                        const void *array,
                        std::vector<uint8_t> &out);
int WriteScriptByteArray(const ScriptExtensionState *state,
                         void *array,
                         const std::vector<uint8_t> &bytes);

} // namespace BML

#endif // BML_ANGELSCRIPT_BINDINGS_CONTEXT_H
