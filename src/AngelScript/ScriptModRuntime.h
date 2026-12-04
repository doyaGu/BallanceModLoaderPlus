#ifndef BML_SCRIPTMODRUNTIME_H
#define BML_SCRIPTMODRUNTIME_H

#include <memory>
#include <string>
#include <vector>

#include "CKAngelScriptAdapter.h"
#include "ScriptDiagnostic.h"
#include "ScriptModLifecycle.h"

namespace BML {

class ScriptMod;

class ScriptCurrentModScope {
public:
    explicit ScriptCurrentModScope(ScriptMod *owner);
    ~ScriptCurrentModScope();

    ScriptCurrentModScope(const ScriptCurrentModScope &) = delete;
    ScriptCurrentModScope &operator=(const ScriptCurrentModScope &) = delete;

private:
    ScriptMod *m_Previous = nullptr;
};

struct ScriptMethodCall {
    CKAngelScriptMethod *Method = nullptr;
    CKAngelScriptWriteArgsCallback WriteArgs = nullptr;
    CKAngelScriptReadResultCallback ReadResult = nullptr;
    CKAngelScriptContextCallback ConfigureContext = nullptr;
    CKAngelScriptContextCallback ReadContextResult = nullptr;
    void *UserData = nullptr;
    ScriptDiagnosticPhase Phase = ScriptDiagnosticPhase::Callback;
    const char *FailurePrefix = nullptr;
};

struct ScriptSourceSection {
    std::string Name;
    std::string Code;
};

struct ScriptRuntimeImportInfo {
    CKDWORD Index = 0;
    std::string Declaration;
    std::string SourceModuleName;
};

struct ScriptRuntimeBoundImportInfo {
    std::string ImportModuleName;
    CKDWORD ImportIndex = 0;
    std::string SourceModuleName;
    std::string FunctionDecl;
};

struct ScriptRuntimeIncludeInfo {
    std::string ModuleName;
    std::string FromSection;
    std::string ToSection;
    bool ResolvedFromSnapshot = false;
};

struct ScriptRuntimeModuleFingerprintInfo {
    bool Present = false;
    CKAS_MODULEKIND Kind = CKAS_MODULEKIND_UNKNOWN;
    CKDWORD Generation = 0;
    CKDWORD ApiVersion = 0;
    std::string AngelScriptVersion;
    std::string AngelScriptOptions;
    unsigned long long SourceHash = 0;
    unsigned long long IncludeHash = 0;
    unsigned long long DeclaredImportHash = 0;
    unsigned long long BoundImportHash = 0;
    unsigned long long CombinedHash = 0;
    CKDWORD Flags = 0;
};

struct ScriptRuntimeModuleInfo {
    std::string ModuleName;
    bool ModuleLoaded = false;
    ScriptRuntimeModuleFingerprintInfo Fingerprint;
    std::vector<ScriptRuntimeImportInfo> DeclaredImports;
    std::vector<ScriptRuntimeBoundImportInfo> BoundImports;
    std::vector<ScriptRuntimeIncludeInfo> IncludeEdges;
};

// Ends on the calling thread without running the collector.
class ScriptPreflightScope final {
public:
    ScriptPreflightScope() = default;
    ~ScriptPreflightScope();
    ScriptPreflightScope(const ScriptPreflightScope &) = delete;
    ScriptPreflightScope &operator=(const ScriptPreflightScope &) = delete;

    CKAS_STATUS Begin(const CKAngelScriptAdapter::Api &api, CKAngelScript *runtime,
                      CKAngelScriptResult &result);

private:
    CKAngelScript *m_Runtime = nullptr;
    CKAngelScriptAdapter::GarbageCollectionSuppressionFn m_End = nullptr;
};

class ScriptModRuntime {
public:
    ScriptModRuntime();
    explicit ScriptModRuntime(std::string moduleName);
    ~ScriptModRuntime();
    ScriptModRuntime(ScriptModRuntime &&other) noexcept;
    ScriptModRuntime &operator=(ScriptModRuntime &&other) noexcept;

    ScriptModRuntime(const ScriptModRuntime &) = delete;
    ScriptModRuntime &operator=(const ScriptModRuntime &) = delete;

    const std::string &GetModuleName() const { return m_ModuleName; }
    CKAngelScriptObject *GetObject() const { return m_Object; }
    const ::CKAngelScriptAdapter::Api &GetApi() const { return m_Adapter.GetApi(); }
    CKAngelScript *GetAngelScript() const { return m_Adapter.GetAngelScript(); }
    void SetOwner(ScriptMod *owner) { m_Owner = owner; }
    ScriptMod *GetOwner() const { return m_Owner; }
    static ScriptMod *GetCurrentScriptMod();
    bool IsModuleLoaded() const { return m_ModuleLoaded; }
    bool HasObject() const { return m_Object != nullptr; }

    bool Refresh(CKContext *context, ScriptDiagnostic &diagnostic);
    bool BeginPreflight(CKContext *context, ScriptPreflightScope &scope, ScriptDiagnostic &diagnostic);
    void AcceptPreparedModule() noexcept { m_Preflight = false; }
    bool LoadModule(CKContext *context, const std::string &entryPathUtf8, ScriptDiagnostic &diagnostic);
    bool LoadModuleFromCode(CKContext *context,
                            const std::string &sourceCode,
                            const std::string &entryPathUtf8,
                            ScriptDiagnostic &diagnostic);
    bool LoadModuleFromSections(CKContext *context,
                                const std::vector<ScriptSourceSection> &sections,
                                const std::string &entryPathUtf8,
                                ScriptDiagnostic &diagnostic);
    bool EnumerateMetadata(CKContext *context,
                           CKAngelScriptMetadataCallback callback,
                           void *userData,
                           ScriptDiagnostic &diagnostic);
    bool CaptureModuleInfo(CKContext *context,
                           ScriptRuntimeModuleInfo &info,
                           ScriptDiagnostic &diagnostic);
    bool CreateObject(CKContext *context,
                      const std::string &classNamespace,
                      const std::string &className,
                      ScriptDiagnostic &diagnostic);
    CKAngelScriptMethod *FindMethod(CKContext *context,
                                    const char *methodDecl,
                                    ScriptDiagnostic &diagnostic,
                                    bool optional = true);
    bool ReleaseMethod(CKContext *context,
                       CKAngelScriptMethod *&method,
                       ScriptDiagnostic *diagnostic = nullptr);
    bool CallMethod(CKContext *context,
                    CKAngelScriptMethod *method,
                    CKAngelScriptWriteArgsCallback writeArgs,
                    CKAngelScriptReadResultCallback readResult,
                    CKAngelScriptContextCallback configureContext,
                    CKAngelScriptContextCallback readContextResult,
                    void *userData,
                    ScriptDiagnosticPhase phase,
                    const char *failurePrefix,
                    ScriptDiagnostic &diagnostic);
    bool CallMethod(CKContext *context,
                    const ScriptMethodCall &call,
                    ScriptDiagnostic &diagnostic);
    bool CallGuiMethod(CKContext *context,
                       const ScriptMethodCall &call,
                       ScriptDiagnostic &diagnostic);
    bool Release(CKContext *context, ScriptDiagnostic *diagnostic = nullptr,
                 bool *outRetryable = nullptr);
    void SetSuppressDestructorRelease(bool suppress) noexcept {
        m_SuppressDestructorRelease = suppress;
    }
    bool IsDestructorReleaseSuppressed() const noexcept { return m_SuppressDestructorRelease; }
    asIScriptEngine *BorrowEngine(CKContext *context, ScriptDiagnostic *diagnostic = nullptr);

#ifdef BML_SCRIPT_RUNTIME_TEST_ACCESS
    void TestSetActiveCachedApi() {
        m_AngelScript = reinterpret_cast<CKAngelScript *>(1);
        m_Api = &m_Adapter.GetApi();
    }
    const ::CKAngelScriptAdapter::Api *TestCachedApi() const { return m_Api; }
    const ::CKAngelScriptAdapter::Api *TestAdapterApi() const { return &m_Adapter.GetApi(); }
    CKAngelScript *TestAngelScript() const { return m_AngelScript; }
#endif

private:
    bool ExecuteMethod(CKContext *context,
                       CKAngelScriptMethod *method,
                       CKAngelScriptWriteArgsCallback writeArgs,
                       CKAngelScriptReadResultCallback readResult,
                       CKAngelScriptContextCallback configureContext,
                       CKAngelScriptContextCallback readContextResult,
                       void *userData,
                       ScriptDiagnosticPhase phase,
                       const char *failurePrefix,
                       bool suspendUiDraw,
                       ScriptDiagnostic &diagnostic);
    void RebindCachedPointersAfterMove() noexcept;
    void ResetMovedFrom() noexcept;

    std::string m_ModuleName;
    ::CKAngelScriptAdapter m_Adapter;
    CKAngelScript *m_AngelScript = nullptr;
    const ::CKAngelScriptAdapter::Api *m_Api = nullptr;
    CKAngelScriptObject *m_Object = nullptr;
    bool m_ModuleLoaded = false;
    bool m_GlobalsPending = false;
    // A deferred discard must reacquire suppression after the prepare scope ends.
    bool m_Preflight = false;
    bool m_SuppressDestructorRelease = false;
    ScriptMod *m_Owner = nullptr;
};

} // namespace BML

#endif
