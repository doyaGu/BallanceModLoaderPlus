#include "ScriptModRuntime.h"

#include <cstdio>
#include <utility>

#include "AngelScriptImGuiBindings.h"
#include "ScriptMod.h"
#include "UI/Overlay.h"

namespace BML {

namespace {
thread_local ScriptMod *g_CurrentScriptMod = nullptr;

void ReplaceAll(std::string &value, const std::string &from, const std::string &to) {
    if (from.empty())
        return;

    size_t pos = 0;
    while ((pos = value.find(from, pos)) != std::string::npos) {
        value.replace(pos, from.size(), to);
        pos += to.size();
    }
}

void ReplaceCompilerMessageSection(ScriptDiagnostic &diagnostic,
                                   const std::string &from,
                                   const std::string &to) {
    if (from.empty())
        return;
    for (ScriptCompilerMessage &message : diagnostic.CompilerMessages) {
        if (message.Section == from)
            message.Section = to;
    }
}

std::string CopyCkasString(const char *value) {
    return value ? value : "";
}

template <typename Function>
CKAS_STATUS CaptureCkasEnumeration(Function &&function) noexcept {
    try {
        std::forward<Function>(function)();
        return CKAS_OK;
    } catch (...) {
        return CKAS_EXECUTIONFAILED;
    }
}

CKAS_STATUS BML_CDECL CaptureImportedFunction(const CKAngelScriptImportEntry *entry, void *userData) {
    if (!entry || !userData)
        return CKAS_INVALIDARGUMENT;

    return CaptureCkasEnumeration([&]() {
        auto *items = static_cast<std::vector<ScriptRuntimeImportInfo> *>(userData);
        ScriptRuntimeImportInfo item;
        item.Index = entry->Index;
        item.Declaration = CopyCkasString(entry->Declaration);
        item.SourceModuleName = CopyCkasString(entry->SourceModuleName);
        items->push_back(std::move(item));
    });
}

CKAS_STATUS BML_CDECL CaptureBoundImportEdge(const CKAngelScriptBoundImportEdge *edge, void *userData) {
    if (!edge || !userData)
        return CKAS_INVALIDARGUMENT;

    return CaptureCkasEnumeration([&]() {
        auto *items = static_cast<std::vector<ScriptRuntimeBoundImportInfo> *>(userData);
        ScriptRuntimeBoundImportInfo item;
        item.ImportModuleName = CopyCkasString(edge->ImportModuleName);
        item.ImportIndex = edge->ImportIndex;
        item.SourceModuleName = CopyCkasString(edge->SourceModuleName);
        item.FunctionDecl = CopyCkasString(edge->FunctionDecl);
        items->push_back(std::move(item));
    });
}

CKAS_STATUS BML_CDECL CaptureIncludeEdge(const CKAngelScriptIncludeEdge *edge, void *userData) {
    if (!edge || !userData)
        return CKAS_INVALIDARGUMENT;

    return CaptureCkasEnumeration([&]() {
        auto *items = static_cast<std::vector<ScriptRuntimeIncludeInfo> *>(userData);
        ScriptRuntimeIncludeInfo item;
        item.ModuleName = CopyCkasString(edge->ModuleName);
        item.FromSection = CopyCkasString(edge->FromSection);
        item.ToSection = CopyCkasString(edge->ToSection);
        item.ResolvedFromSnapshot = edge->ResolvedFromSnapshot != 0;
        items->push_back(std::move(item));
    });
}

} // namespace

ScriptCurrentModScope::ScriptCurrentModScope(ScriptMod *owner)
    : m_Previous(g_CurrentScriptMod) {
    if (owner)
        g_CurrentScriptMod = owner;
}

ScriptCurrentModScope::~ScriptCurrentModScope() {
    g_CurrentScriptMod = m_Previous;
}

class ScriptRuntimeCallScope {
public:
    explicit ScriptRuntimeCallScope(ScriptMod *owner) : m_Owner(owner) {
        if (m_Owner)
            m_Entered = m_Owner->EnterScriptCall();
    }

    ~ScriptRuntimeCallScope() {
        if (m_Owner && m_Entered)
            m_Owner->LeaveScriptCall();
    }

    bool Entered() const { return m_Entered; }

    ScriptRuntimeCallScope(const ScriptRuntimeCallScope &) = delete;
    ScriptRuntimeCallScope &operator=(const ScriptRuntimeCallScope &) = delete;

private:
    ScriptMod *m_Owner = nullptr;
    bool m_Entered = false;
};

CKAS_STATUS ScriptPreflightScope::Begin(const CKAngelScriptAdapter::Api &api,
                                       CKAngelScript *runtime, CKAngelScriptResult &result) {
    api.InitResult(&result);
    if (m_End) {
        result.Status = CKAS_INVALIDSTATE;
        result.ErrorMessage = "This preflight scope is already active.";
        return result.Status;
    }
    if (!api.BeginGarbageCollectionSuppression || !api.EndGarbageCollectionSuppression) {
        result.Status = CKAS_UNSUPPORTED;
        result.ErrorMessage = "Install a CKAngelScript build with garbage collection suppression.";
        return result.Status;
    }

    const CKAS_STATUS status = api.BeginGarbageCollectionSuppression(runtime, &result);
    if (status == CKAS_OK) {
        m_Runtime = runtime;
        m_End = api.EndGarbageCollectionSuppression;
    }
    return status;
}

ScriptPreflightScope::~ScriptPreflightScope() {
    // Leave the preceding CKAS operation's diagnostic intact.
    if (m_End && m_End(m_Runtime, nullptr) != CKAS_OK)
        std::fputs("BML: CKAngelScript could not end preflight garbage collection suppression.\n", stderr);
}

ScriptModRuntime::ScriptModRuntime() = default;

ScriptModRuntime::ScriptModRuntime(std::string moduleName)
    : m_ModuleName(std::move(moduleName)) {
}

ScriptModRuntime::~ScriptModRuntime() {
    if (m_SuppressDestructorRelease)
        return;
    try {
        Release(nullptr, nullptr);
    } catch (...) {
    }
}

ScriptModRuntime::ScriptModRuntime(ScriptModRuntime &&other) noexcept
    : m_ModuleName(std::move(other.m_ModuleName)),
      m_Adapter(std::move(other.m_Adapter)),
      m_AngelScript(other.m_AngelScript),
      m_Api(nullptr),
      m_Object(other.m_Object),
      m_ModuleLoaded(other.m_ModuleLoaded),
      m_GlobalsPending(other.m_GlobalsPending),
      m_Preflight(other.m_Preflight),
      m_SuppressDestructorRelease(other.m_SuppressDestructorRelease),
      m_Owner(other.m_Owner) {
    RebindCachedPointersAfterMove();
    other.ResetMovedFrom();
}

ScriptModRuntime &ScriptModRuntime::operator=(ScriptModRuntime &&other) noexcept {
    if (this == &other)
        return *this;

    if (!m_SuppressDestructorRelease &&
        (m_Object || (m_ModuleLoaded && !m_ModuleName.empty())))
        Release(nullptr, nullptr);

    m_ModuleName = std::move(other.m_ModuleName);
    m_Adapter = std::move(other.m_Adapter);
    m_AngelScript = other.m_AngelScript;
    m_Api = nullptr;
    m_Object = other.m_Object;
    m_ModuleLoaded = other.m_ModuleLoaded;
    m_GlobalsPending = other.m_GlobalsPending;
    m_Preflight = other.m_Preflight;
    m_SuppressDestructorRelease = other.m_SuppressDestructorRelease;
    m_Owner = other.m_Owner;

    RebindCachedPointersAfterMove();
    other.ResetMovedFrom();
    return *this;
}

void ScriptModRuntime::RebindCachedPointersAfterMove() noexcept {
    m_Api = m_AngelScript ? &m_Adapter.GetApi() : nullptr;
}

void ScriptModRuntime::ResetMovedFrom() noexcept {
    m_AngelScript = nullptr;
    m_Api = nullptr;
    m_Object = nullptr;
    m_ModuleLoaded = false;
    m_GlobalsPending = false;
    m_SuppressDestructorRelease = false;
    m_Preflight = false;
    m_Owner = nullptr;
}

ScriptMod *ScriptModRuntime::GetCurrentScriptMod() {
    return g_CurrentScriptMod;
}

bool ScriptModRuntime::Refresh(CKContext *context, ScriptDiagnostic &diagnostic) {
    if (m_Adapter.Refresh(context))
        return true;
    diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::CkasHost, m_Adapter.GetDiagnostic());
    return false;
}

bool ScriptModRuntime::BeginPreflight(CKContext *context, ScriptPreflightScope &scope,
                                     ScriptDiagnostic &diagnostic) {
    if (!Refresh(context, diagnostic))
        return false;
    const auto &api = m_Adapter.GetApi();
    CKAngelScript *runtime = m_Adapter.GetAngelScript();
    CKAngelScriptResult result = {};
    const CKAS_STATUS status = scope.Begin(api, runtime, result);
    if (status != CKAS_OK) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::CkasHost, status, result,
                                           "Cannot safely prepare an AngelScript candidate");
        return false;
    }
    m_Preflight = true;
    m_Api = &api;
    m_AngelScript = runtime;
    return true;
}

bool ScriptModRuntime::LoadModule(CKContext *context, const std::string &entryPathUtf8, ScriptDiagnostic &diagnostic) {
    if (m_ModuleLoaded)
        return true;
    if (!Refresh(context, diagnostic))
        return false;

    const ::CKAngelScriptAdapter::Api &api = m_Adapter.GetApi();
    CKAngelScript *angelScript = m_Adapter.GetAngelScript();
    const char *filenames[] = {entryPathUtf8.c_str()};

    CKAngelScriptResult result = {};
    api.InitResult(&result);
    CKAngelScriptLoadOptions loadOptions = {};
    api.InitLoadOptions(&loadOptions);
    loadOptions.ModuleName = m_ModuleName.c_str();
    loadOptions.Filenames = filenames;
    loadOptions.FileCount = 1;
    loadOptions.Flags = CKAS_LOAD_REPLACEEXISTING;

    const CKAS_STATUS status = api.LoadModule(angelScript, &loadOptions, &result);
    if (status != CKAS_OK) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Compile, status, result, "Compile failed");
        diagnostic.EntryPath = entryPathUtf8;
        ReplaceAll(diagnostic.RawMessage, m_ModuleName + "(", entryPathUtf8 + "(");
        ReplaceCompilerMessageSection(diagnostic, m_ModuleName, entryPathUtf8);
        return false;
    }

    m_ModuleLoaded = true;
    m_AngelScript = angelScript;
    m_Api = &api;
    return true;
}

bool ScriptModRuntime::LoadModuleFromCode(CKContext *context,
                                          const std::string &sourceCode,
                                          const std::string &entryPathUtf8,
                                          ScriptDiagnostic &diagnostic) {
    if (m_ModuleLoaded)
        return true;
    if (!Refresh(context, diagnostic))
        return false;

    const ::CKAngelScriptAdapter::Api &api = m_Adapter.GetApi();
    CKAngelScript *angelScript = m_Adapter.GetAngelScript();

    CKAngelScriptResult result = {};
    api.InitResult(&result);
    CKAngelScriptLoadOptions loadOptions = {};
    api.InitLoadOptions(&loadOptions);
    loadOptions.ModuleName = m_ModuleName.c_str();
    loadOptions.Code = sourceCode.c_str();
    loadOptions.Flags = CKAS_LOAD_REPLACEEXISTING;

    const CKAS_STATUS status = api.LoadModule(angelScript, &loadOptions, &result);
    if (status != CKAS_OK) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Compile, status, result, "Compile failed");
        diagnostic.EntryPath = entryPathUtf8;
        ReplaceAll(diagnostic.RawMessage, m_ModuleName + "(", entryPathUtf8 + "(");
        ReplaceCompilerMessageSection(diagnostic, m_ModuleName, entryPathUtf8);
        return false;
    }

    m_ModuleLoaded = true;
    m_AngelScript = angelScript;
    m_Api = &api;
    return true;
}

bool ScriptModRuntime::LoadModuleFromSections(CKContext *context,
                                              const std::vector<ScriptSourceSection> &sections,
                                              const std::string &entryPathUtf8,
                                              ScriptDiagnostic &diagnostic) {
    if (m_ModuleLoaded)
        return true;
    if (sections.empty()) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Compile,
                                          "Script source snapshot does not contain an entry section.");
        diagnostic.EntryPath = entryPathUtf8;
        return false;
    }
    asIScriptEngine *engine = BorrowEngine(context, &diagnostic);
    if (!engine)
        return false;

    const ::CKAngelScriptAdapter::Api &api = m_Adapter.GetApi();
    CKAngelScript *angelScript = m_Adapter.GetAngelScript();

    std::vector<CKAngelScriptSourceSection> sourceSections;
    sourceSections.reserve(sections.size());
    for (const ScriptSourceSection &section : sections) {
        CKAngelScriptSourceSection sourceSection = {};
        sourceSection.Size = sizeof(sourceSection);
        sourceSection.SectionName = section.Name.c_str();
        sourceSection.Code = section.Code.c_str();
        sourceSection.CodeSize = section.Code.size();
        sourceSections.push_back(sourceSection);
    }

    CKAngelScriptResult result = {};
    api.InitResult(&result);
    CKAngelScriptLoadOptions loadOptions = {};
    api.InitLoadOptions(&loadOptions);
    loadOptions.ModuleName = m_ModuleName.c_str();
    loadOptions.Sections = sourceSections.data();
    loadOptions.SectionCount = sourceSections.size();
    loadOptions.Flags = CKAS_LOAD_REPLACEEXISTING;

    // CKAS builds and reloads bytecode into its managed module during this call.
    // AngelScript uses this property for both operations.
    constexpr auto property = asEP_INIT_GLOBAL_VARS_AFTER_BUILD;
    const asPWORD previous = engine->GetEngineProperty(property);
    if (engine->SetEngineProperty(property, false) < 0) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Compile,
                                          "Unable to defer AngelScript global initialization.");
        diagnostic.EntryPath = entryPathUtf8;
        return false;
    }
    const auto status = [&] {
        struct RestoreEngineProperty {
            asIScriptEngine *Engine;
            asPWORD Value;
            ~RestoreEngineProperty() {
                Engine->SetEngineProperty(asEP_INIT_GLOBAL_VARS_AFTER_BUILD, Value);
            }
        } restore{engine, previous};
        return api.LoadModule(angelScript, &loadOptions, &result);
    }();
    if (status != CKAS_OK) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Compile, status, result, "Compile failed");
        diagnostic.EntryPath = entryPathUtf8;
        ReplaceAll(diagnostic.RawMessage, m_ModuleName + "(", entryPathUtf8 + "(");
        ReplaceCompilerMessageSection(diagnostic, m_ModuleName, entryPathUtf8);
        return false;
    }

    m_ModuleLoaded = true;
    m_GlobalsPending = true;
    m_AngelScript = angelScript;
    m_Api = &api;
    return true;
}

bool ScriptModRuntime::EnumerateMetadata(CKContext *context,
                                         CKAngelScriptMetadataCallback callback,
                                         void *userData,
                                         ScriptDiagnostic &diagnostic) {
    if (!Refresh(context, diagnostic))
        return false;

    CKAngelScriptResult result = {};
    m_Adapter.GetApi().InitResult(&result);
    const CKAS_STATUS status = m_Adapter.GetApi().EnumerateMetadata(m_Adapter.GetAngelScript(),
                                                                     m_ModuleName.c_str(),
                                                                     callback,
                                                                     userData,
                                                                     &result);
    if (status == CKAS_OK)
        return true;

    diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Metadata,
                                      status,
                                      result,
                                      "Metadata reflection failed");
    return false;
}

bool ScriptModRuntime::CaptureModuleInfo(CKContext *context,
                                         ScriptRuntimeModuleInfo &info,
                                         ScriptDiagnostic &diagnostic) {
    info = ScriptRuntimeModuleInfo();
    info.ModuleName = m_ModuleName;
    info.ModuleLoaded = m_ModuleLoaded;
    if (!m_ModuleLoaded || m_ModuleName.empty())
        return true;
    if (!Refresh(context, diagnostic))
        return false;

    const ::CKAngelScriptAdapter::Api &api = m_Adapter.GetApi();
    CKAngelScript *angelScript = m_Adapter.GetAngelScript();
    CKAngelScriptResult result = {};

    api.InitResult(&result);
    CKAngelScriptModuleFingerprint fingerprint = {};
    api.InitModuleFingerprint(&fingerprint);
    CKAS_STATUS status = api.GetModuleFingerprint(angelScript,
                                                  m_ModuleName.c_str(),
                                                  &fingerprint,
                                                  &result);
    if (status != CKAS_OK) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::CkasHost,
                                          status,
                                          result,
                                          "Module fingerprint query failed");
        return false;
    }

    info.Fingerprint.Present = true;
    info.Fingerprint.Kind = fingerprint.Kind;
    info.Fingerprint.Generation = fingerprint.Generation;
    info.Fingerprint.ApiVersion = fingerprint.ApiVersion;
    info.Fingerprint.AngelScriptVersion = CopyCkasString(fingerprint.AngelScriptVersion);
    info.Fingerprint.AngelScriptOptions = CopyCkasString(fingerprint.AngelScriptOptions);
    info.Fingerprint.SourceHash = fingerprint.SourceHash;
    info.Fingerprint.IncludeHash = fingerprint.IncludeHash;
    info.Fingerprint.DeclaredImportHash = fingerprint.DeclaredImportHash;
    info.Fingerprint.BoundImportHash = fingerprint.BoundImportHash;
    info.Fingerprint.CombinedHash = fingerprint.CombinedHash;
    info.Fingerprint.Flags = fingerprint.Flags;

    api.InitResult(&result);
    status = api.EnumerateImportedFunctions(angelScript,
                                            m_ModuleName.c_str(),
                                            CaptureImportedFunction,
                                            &info.DeclaredImports,
                                            &result);
    if (status != CKAS_OK) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::CkasHost,
                                          status,
                                          result,
                                          "Imported function enumeration failed");
        return false;
    }

    api.InitResult(&result);
    status = api.EnumerateBoundImportEdges(angelScript,
                                           m_ModuleName.c_str(),
                                           CaptureBoundImportEdge,
                                           &info.BoundImports,
                                           &result);
    if (status != CKAS_OK) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::CkasHost,
                                          status,
                                          result,
                                          "Bound import edge enumeration failed");
        return false;
    }

    api.InitResult(&result);
    status = api.EnumerateModuleIncludeEdges(angelScript,
                                             m_ModuleName.c_str(),
                                             CaptureIncludeEdge,
                                             &info.IncludeEdges,
                                             &result);
    if (status != CKAS_OK) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::CkasHost,
                                          status,
                                          result,
                                          "Module include edge enumeration failed");
        return false;
    }

    return true;
}

bool ScriptModRuntime::CreateObject(CKContext *context,
                                    const std::string &classNamespace,
                                    const std::string &className,
                                    ScriptDiagnostic &diagnostic) {
    if (m_Object)
        return true;
    if (!Refresh(context, diagnostic))
        return false;

    if (m_GlobalsPending) {
        asIScriptEngine *engine = BorrowEngine(context, &diagnostic);
        if (!engine)
            return false;
        asIScriptModule *module = engine->GetModule(m_ModuleName.c_str(), asGM_ONLY_IF_EXISTS);
        const int status = module ? module->ResetGlobalVars(nullptr) : asNO_MODULE;
        if (status < 0) {
            diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::CreateObject,
                                              "AngelScript global initialization failed (status " +
                                                  std::to_string(status) + ").");
            return false;
        }
        m_GlobalsPending = false;
    }

    const ::CKAngelScriptAdapter::Api &api = m_Adapter.GetApi();
    CKAngelScriptObjectOptions objectOptions = {};
    api.InitObjectOptions(&objectOptions);
    objectOptions.ModuleName = m_ModuleName.c_str();
    objectOptions.ClassName = className.c_str();
    objectOptions.ClassNamespace = classNamespace.empty() ? nullptr : classNamespace.c_str();

    CKAngelScriptResult result = {};
    api.InitResult(&result);
    const CKAS_STATUS status = api.CreateObject(m_Adapter.GetAngelScript(), &objectOptions, &m_Object, &result);
    if (status == CKAS_OK && m_Object) {
        m_AngelScript = m_Adapter.GetAngelScript();
        m_Api = &m_Adapter.GetApi();
        return true;
    }

    diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::CreateObject,
                                      status,
                                      result,
                                      "Object creation failed");
    return false;
}

CKAngelScriptMethod *ScriptModRuntime::FindMethod(CKContext *context,
                                                  const char *methodDecl,
                                                  ScriptDiagnostic &diagnostic,
                                                  bool optional) {
    if (!Refresh(context, diagnostic))
        return nullptr;

    const ::CKAngelScriptAdapter::Api &api = m_Adapter.GetApi();
    CKAngelScriptMethodOptions options = {};
    api.InitMethodOptions(&options);
    options.Object = m_Object;
    options.MethodDecl = methodDecl;

    CKAngelScriptResult result = {};
    api.InitResult(&result);
    CKAngelScriptMethod *method = nullptr;
    const CKAS_STATUS status = api.FindObjectMethod(m_Adapter.GetAngelScript(), &options, &method, &result);
    if (status == CKAS_OK) {
        m_AngelScript = m_Adapter.GetAngelScript();
        m_Api = &m_Adapter.GetApi();
        return method;
    }
    if (status == CKAS_NOTFOUND && optional)
        return nullptr;

    diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::MethodLookup,
                                      status,
                                      result,
                                      std::string("Method lookup failed for ") + (methodDecl ? methodDecl : ""));
    return nullptr;
}

bool ScriptModRuntime::ReleaseMethod(CKContext *context,
                                     CKAngelScriptMethod *&method,
                                     ScriptDiagnostic *diagnostic) {
    if (!method)
        return true;

    if (!m_Api || m_Api != &m_Adapter.GetApi() || !m_AngelScript) {
        ScriptDiagnostic localDiagnostic;
        if (!Refresh(context, localDiagnostic)) {
            if (diagnostic)
                *diagnostic = localDiagnostic;
            return false;
        }
        m_Api = &m_Adapter.GetApi();
        m_AngelScript = m_Adapter.GetAngelScript();
    }

    CKAngelScriptResult result = {};
    m_Api->InitResult(&result);
    const CKAS_STATUS status = m_Api->ReleaseMethod(m_AngelScript, method, &result);
    if (status == CKAS_OK) {
        method = nullptr;
        return true;
    }

    if (diagnostic) {
        *diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Unload,
                                           status,
                                           result,
                                           "Method release failed");
    }
    return false;
}

bool ScriptModRuntime::ExecuteMethod(CKContext *context,
                                     CKAngelScriptMethod *method,
                                     CKAngelScriptWriteArgsCallback writeArgs,
                                     CKAngelScriptReadResultCallback readResult,
                                     CKAngelScriptContextCallback configureContext,
                                     CKAngelScriptContextCallback readContextResult,
                                     void *userData,
                                     ScriptDiagnosticPhase phase,
                                     const char *failurePrefix,
                                     bool suspendUiDraw,
                                     ScriptDiagnostic &diagnostic) {
    diagnostic = ScriptDiagnostic();
    if (!method)
        return true;
    if (!m_Object) {
        diagnostic = MakeScriptDiagnostic(phase, "Script object is not available.");
        diagnostic.Status = CKAS_INVALIDARGUMENT;
        return false;
    }
    if (!m_Api || m_Api != &m_Adapter.GetApi() || !m_AngelScript) {
        if (!Refresh(context, diagnostic))
            return false;
        m_Api = &m_Adapter.GetApi();
        m_AngelScript = m_Adapter.GetAngelScript();
    }
    if (!m_Api || !m_AngelScript)
        return false;

    CKAngelScriptObjectMethodExecuteOptions options = {};
    m_Api->InitObjectMethodExecuteOptions(&options);
    options.Object = m_Object;
    options.Method = method;
    options.WriteArgs = writeArgs;
    options.ReadResult = readResult;
    options.ConfigureContext = configureContext;
    options.ReadContextResult = readContextResult;
    options.UserData = userData;
    options.Flags = CKAS_CALL_NO_SUSPEND;

    CKAngelScriptResult result = {};
    m_Api->InitResult(&result);
    ScriptRuntimeCallScope activeCallScope(m_Owner);
    if (m_Owner && !activeCallScope.Entered()) {
        diagnostic = MakeScriptDiagnostic(phase, "Script mod reload is in progress.");
        diagnostic.Status = CKAS_INUSE;
        return false;
    }
    ScriptCurrentModScope callScope(m_Owner);
    CKAS_STATUS status = CKAS_OK;
    if (suspendUiDraw) {
        Overlay::ScopedSuspendUiDraw suspendGuard;
        status = m_Api->CallObjectMethod(m_AngelScript, &options, &result);
    } else {
        status = m_Api->CallObjectMethod(m_AngelScript, &options, &result);
    }
    if (status == CKAS_OK)
        return true;

    diagnostic = MakeScriptDiagnostic(phase, status, result, failurePrefix);
    return false;
}

bool ScriptModRuntime::CallMethod(CKContext *context,
                                  CKAngelScriptMethod *method,
                                  CKAngelScriptWriteArgsCallback writeArgs,
                                  CKAngelScriptReadResultCallback readResult,
                                  CKAngelScriptContextCallback configureContext,
                                  CKAngelScriptContextCallback readContextResult,
                                  void *userData,
                                  ScriptDiagnosticPhase phase,
                                  const char *failurePrefix,
                                  ScriptDiagnostic &diagnostic) {
    return ExecuteMethod(context, method, writeArgs, readResult, configureContext,
                         readContextResult, userData, phase, failurePrefix, true, diagnostic);
}

bool ScriptModRuntime::CallGuiMethod(CKContext *context,
                                     const ScriptMethodCall &call,
                                     ScriptDiagnostic &diagnostic) {
    if (!call.Method) {
        diagnostic = MakeScriptDiagnostic(call.Phase, "Script object or method handle is null.");
        diagnostic.Status = CKAS_INVALIDARGUMENT;
        return false;
    }
    return ExecuteMethod(context, call.Method, call.WriteArgs, call.ReadResult,
                         call.ConfigureContext, call.ReadContextResult, call.UserData, call.Phase,
                         call.FailurePrefix, false, diagnostic);
}

bool ScriptModRuntime::CallMethod(CKContext *context,
                                  const ScriptMethodCall &call,
                                  ScriptDiagnostic &diagnostic) {
    return CallMethod(context,
                      call.Method,
                      call.WriteArgs,
                      call.ReadResult,
                      call.ConfigureContext,
                      call.ReadContextResult,
                      call.UserData,
                      call.Phase,
                      call.FailurePrefix,
                      diagnostic);
}

asIScriptEngine *ScriptModRuntime::BorrowEngine(CKContext *context, ScriptDiagnostic *diagnostic) {
    ScriptDiagnostic localDiagnostic;
    if (!m_Api || m_Api != &m_Adapter.GetApi() || !m_AngelScript) {
        if (!Refresh(context, localDiagnostic)) {
            if (diagnostic)
                *diagnostic = localDiagnostic;
            return nullptr;
        }
        m_Api = &m_Adapter.GetApi();
        m_AngelScript = m_Adapter.GetAngelScript();
    }
    if (!m_Api || !m_Api->InitResult || !m_Api->BorrowEngine || !m_AngelScript)
        return nullptr;

    CKAngelScriptResult result = {};
    m_Api->InitResult(&result);
    asIScriptEngine *engine = nullptr;
    const CKAS_STATUS status = m_Api->BorrowEngine(m_AngelScript, &engine, &result);
    if (status != CKAS_OK || !engine) {
        if (diagnostic) {
            *diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::MethodLookup, status, result,
                                               "Unable to borrow AngelScript engine");
        }
        return nullptr;
    }
    return engine;
}

bool ScriptModRuntime::Release(CKContext *context, ScriptDiagnostic *diagnostic,
                               bool *outRetryable) {
    if (outRetryable)
        *outRetryable = true;
    const bool hasObject = m_Object != nullptr;
    bool moduleMayExist = m_ModuleLoaded && !m_ModuleName.empty();
    if (!hasObject && m_ModuleName.empty()) {
        m_ModuleLoaded = false;
        m_GlobalsPending = false;
        return true;
    }

    const ::CKAngelScriptAdapter::Api *api = m_Api;
    CKAngelScript *angelScript = m_AngelScript;
    if (!api || api != &m_Adapter.GetApi() || !angelScript) {
        ScriptDiagnostic localDiagnostic;
        if (!Refresh(context, localDiagnostic)) {
            if (!hasObject && !moduleMayExist) {
                m_ModuleLoaded = false;
                m_GlobalsPending = false;
                return true;
            }
            if (outRetryable)
                *outRetryable = false;
            if (diagnostic)
                *diagnostic = localDiagnostic;
            return false;
        }
        api = &m_Adapter.GetApi();
        angelScript = m_Adapter.GetAngelScript();
        m_Api = api;
        m_AngelScript = angelScript;
    }

    if (!moduleMayExist && api->HasModule && angelScript && !m_ModuleName.empty())
        moduleMayExist = api->HasModule(angelScript, m_ModuleName.c_str()) != 0;
    if (!hasObject && !moduleMayExist) {
        m_ModuleLoaded = false;
        m_GlobalsPending = false;
        m_AngelScript = nullptr;
        m_Api = nullptr;
        return true;
    }

    ScriptPreflightScope preflight;
    CKAngelScriptResult result = {};
    if (m_Preflight) {
        const CKAS_STATUS status = preflight.Begin(*api, angelScript, result);
        if (status != CKAS_OK) {
            if (outRetryable)
                *outRetryable = status == CKAS_INUSE;
            if (diagnostic)
                *diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Unload, status, result,
                                                    "Cannot safely discard an AngelScript candidate");
            return false;
        }
    }
    api->InitResult(&result);
    bool ok = true;
    bool retryable = true;

    if (m_Object) {
        const CKAS_STATUS status = api->ReleaseObject(angelScript, m_Object, &result);
        if (status == CKAS_OK) {
            m_Object = nullptr;
        } else {
            ok = false;
            retryable = status == CKAS_INUSE;
            if (diagnostic) {
                *diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Unload,
                                                   status,
                                                   result,
                                                   "Object release failed");
            }
        }
    }
    if (ok && moduleMayExist && !m_ModuleName.empty()) {
        api->InitResult(&result);
        const CKAS_STATUS status = api->UnloadModule(angelScript, m_ModuleName.c_str(), &result);
        if (status == CKAS_OK || status == CKAS_NOTFOUND) {
            m_ModuleLoaded = false;
            m_GlobalsPending = false;
        } else {
            ok = false;
            retryable = retryable && status == CKAS_INUSE;
            if (diagnostic) {
                *diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Unload,
                                                   status,
                                                   result,
                                                   "Module unload failed");
            }
        }
    }

    if (outRetryable)
        *outRetryable = retryable;
    if (ok) {
        m_ModuleLoaded = false;
        m_GlobalsPending = false;
        m_SuppressDestructorRelease = false;
        m_AngelScript = nullptr;
        m_Api = nullptr;
    }
    return ok;
}

} // namespace BML
