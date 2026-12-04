#include "CKAngelScriptAdapter.h"

#include "ScriptRuntimeModule.h"

#include <cstring>
#include <sstream>
#include <string_view>

static_assert(ANGELSCRIPT_VERSION == 23900 &&
              std::string_view(ANGELSCRIPT_VERSION_STRING) == "2.39.0",
              "BML requires AngelScript 2.39.0 headers");

// BML's required public surface (module fingerprint/graph/bytecode, source
// sections, object-handle args, ...) landed in CKAngelScript API 6. Current
// CKAngelScript headers may define CKAS_API_VERSION 7 for an async host-call
// flag BML does not use; do not treat the compile-time header version as the
// runtime floor.
static constexpr CKDWORD MinimumCkAngelScriptApiVersion = 6;

static constexpr CKAS_FEATURE kRequiredFeatures[] = {
    CKAS_FEATURE_MODULE_LIFECYCLE,
    CKAS_FEATURE_RAW_ANGELSCRIPT_ACCESS,
    CKAS_FEATURE_OBJECT_HANDLE,
    CKAS_FEATURE_SYNC_OBJECT_METHOD_CALL,
    CKAS_FEATURE_TYPED_ARG_READER_WRITER,
    CKAS_FEATURE_STACK_TRACE,
    CKAS_FEATURE_ENGINE_EXTENSION,
    CKAS_FEATURE_PUBLIC_STRUCT_INITIALIZERS,
    CKAS_FEATURE_STATUS_TEXT,
    CKAS_FEATURE_METADATA_REFLECTION,
    CKAS_FEATURE_OBJECT_TYPE_NAMESPACE,
    CKAS_FEATURE_OBJECT_METHOD_CONTEXT_ACCESS,
    CKAS_FEATURE_SCRIPT_ARRAY_ACCESS,
    CKAS_FEATURE_ACTIVE_CONTEXT_EXCEPTION,
    CKAS_FEATURE_SOURCE_SECTIONS,
    CKAS_FEATURE_OBJECT_HANDLE_ARGS,
    CKAS_FEATURE_MODULE_IMPORTS,
    CKAS_FEATURE_MODULE_BYTECODE,
    CKAS_FEATURE_MODULE_REPLACE_TRANSACTION,
    CKAS_FEATURE_MODULE_GRAPH,
    CKAS_FEATURE_MODULE_FINGERPRINT,
};

template <typename T>
static bool Resolve(void *module, const char *name, T &out, std::string &missingExport) {
    out = reinterpret_cast<T>(BML::ScriptRuntimeSymbol(module, name));
    if (out)
        return true;

    missingExport = name;
    return false;
}

static std::string MakeMissingFeatureDiagnostic(CKAS_FEATURE feature) {
    std::string message = std::string("CKAngelScript is missing required BML script feature ") +
        CKAngelScriptAdapter::FeatureName(feature) + ".";
    if (feature == CKAS_FEATURE_OBJECT_TYPE_NAMESPACE) {
        message += " The installed CKAngelScript build is too old for namespaced script mod classes; "
                   "install a CKAS v3 build that supports CKAngelScriptObjectOptions::ClassNamespace.";
    } else if (feature == CKAS_FEATURE_OBJECT_METHOD_CONTEXT_ACCESS) {
        message += " BML requires generic object-method context access for script-side value marshalling.";
    } else if (feature == CKAS_FEATURE_SCRIPT_ARRAY_ACCESS) {
        message += " BML requires generic CKAngelScript array object access for script-side value marshalling.";
    } else if (feature == CKAS_FEATURE_ACTIVE_CONTEXT_EXCEPTION) {
        message += " BML requires CKAngelScript to set host API exceptions on the current script context.";
    } else if (feature == CKAS_FEATURE_SOURCE_SECTIONS) {
        message += " BML requires CKAngelScript source-section loading for consistent script hot reload snapshots.";
    } else if (feature == CKAS_FEATURE_OBJECT_HANDLE_ARGS) {
        message += " BML requires CKAngelScript object-handle argument writing for script hot reload state migration.";
    } else if (feature == CKAS_FEATURE_MODULE_IMPORTS) {
        message += " BML requires CKAngelScript module import APIs for script library module binding.";
    } else if (feature == CKAS_FEATURE_MODULE_BYTECODE) {
        message += " BML requires CKAngelScript module bytecode APIs for future script module cache and rollback support.";
    } else if (feature == CKAS_FEATURE_MODULE_REPLACE_TRANSACTION) {
        message += " BML requires CKAngelScript transactional module replacement for safe script hot reload.";
    } else if (feature == CKAS_FEATURE_MODULE_GRAPH) {
        message += " BML requires CKAngelScript module graph APIs for script dependency diagnostics.";
    } else if (feature == CKAS_FEATURE_MODULE_FINGERPRINT) {
        message += " BML requires CKAngelScript module fingerprint APIs for script cache diagnostics.";
    }
    return message;
}

bool CKAngelScriptAdapter::Refresh(CKContext *context) {
    m_Context = context;
    m_AngelScript = nullptr;

    void *module = BML::FindScriptRuntimeModule();
    if (!module) {
        m_Module = nullptr;
        m_Api = Api();
        m_ApiVersion = 0;
        for (bool &feature : m_Features)
            feature = false;
        SetUnavailable(State::MissingModule, "A unique CKAngelScript plugin is not loaded; script mods are unavailable.");
        return false;
    }

    const bool needsValidation = m_State != State::Available || m_Module != module || !m_Api.GetAngelScript;
    if (needsValidation) {
        m_Module = module;
        m_Api = Api();
        m_ApiVersion = 0;
        for (bool &feature : m_Features)
            feature = false;

        if (!ResolveRequiredExports(module))
            return false;

        m_ApiVersion = m_Api.GetApiVersion();
        if (m_ApiVersion < MinimumCkAngelScriptApiVersion) {
            std::ostringstream message;
            message << "CKAngelScript API version " << m_ApiVersion
                    << " is too old; BML requires version "
                    << MinimumCkAngelScriptApiVersion << " or newer.";
            SetUnavailable(State::VersionTooOld, message.str());
            return false;
        }
    }

    CKAngelScript *angelScript = m_Api.GetAngelScript(context);
    if (!angelScript) {
        SetUnavailable(State::MissingRuntime, "CKAngelScript manager is not available from this CK context.");
        return false;
    }

    const char *version = m_Api.GetVersion(angelScript);
    if (!version || std::strcmp(version, ANGELSCRIPT_VERSION_STRING) != 0) {
        SetUnavailable(State::IncompatibleAngelScriptVersion,
                       std::string("BML requires AngelScript " ANGELSCRIPT_VERSION_STRING
                                   " but CKAngelScript reports ") +
                           (version && *version ? version : "an unknown version") + ".");
        return false;
    }
    if (needsValidation && !ValidateFeatures())
        return false;

    m_AngelScript = angelScript;
    m_State = State::Available;
    m_Diagnostic.clear();
    return true;
}

bool CKAngelScriptAdapter::IsAvailable() const {
    return m_State == State::Available && m_AngelScript != nullptr;
}

bool CKAngelScriptAdapter::HasFeature(CKAS_FEATURE feature) const {
    const int index = static_cast<int>(feature);
    return index >= 0 && index < kFeatureCount && m_Features[index];
}

CKAngelScriptAdapter::State CKAngelScriptAdapter::GetState() const {
    return m_State;
}

CKDWORD CKAngelScriptAdapter::GetApiVersion() const {
    return m_ApiVersion;
}

CKAngelScript *CKAngelScriptAdapter::GetAngelScript() const {
    return m_AngelScript;
}

const CKAngelScriptAdapter::Api &CKAngelScriptAdapter::GetApi() const {
    return m_Api;
}

const std::string &CKAngelScriptAdapter::GetDiagnostic() const {
    return m_Diagnostic;
}

const char *CKAngelScriptAdapter::StatusName(CKAS_STATUS status) {
    switch (status) {
    case CKAS_OK:
        return "CKAS_OK";
    case CKAS_INVALIDARGUMENT:
        return "CKAS_INVALIDARGUMENT";
    case CKAS_NOTINITIALIZED:
        return "CKAS_NOTINITIALIZED";
    case CKAS_NOTFOUND:
        return "CKAS_NOTFOUND";
    case CKAS_COMPILEERROR:
        return "CKAS_COMPILEERROR";
    case CKAS_EXECUTIONFAILED:
        return "CKAS_EXECUTIONFAILED";
    case CKAS_SUSPENDED:
        return "CKAS_SUSPENDED";
    case CKAS_CANCELLED:
        return "CKAS_CANCELLED";
    case CKAS_STALEHANDLE:
        return "CKAS_STALEHANDLE";
    case CKAS_UNSUPPORTED:
        return "CKAS_UNSUPPORTED";
    case CKAS_TYPEMISMATCH:
        return "CKAS_TYPEMISMATCH";
    case CKAS_BUFFERTOOSMALL:
        return "CKAS_BUFFERTOOSMALL";
    case CKAS_INVALIDSTATE:
        return "CKAS_INVALIDSTATE";
    case CKAS_INUSE:
        return "CKAS_INUSE";
    case CKAS_ALREADYEXISTS:
        return "CKAS_ALREADYEXISTS";
    case CKAS_AMBIGUOUS:
        return "CKAS_AMBIGUOUS";
    case CKAS_FOREIGNHANDLE:
        return "CKAS_FOREIGNHANDLE";
    default:
        return "CKAS_UNKNOWN";
    }
}

const char *CKAngelScriptAdapter::FeatureName(CKAS_FEATURE feature) {
    switch (feature) {
    case CKAS_FEATURE_MODULE_LIFECYCLE:
        return "CKAS_FEATURE_MODULE_LIFECYCLE";
    case CKAS_FEATURE_RAW_ANGELSCRIPT_ACCESS:
        return "CKAS_FEATURE_RAW_ANGELSCRIPT_ACCESS";
    case CKAS_FEATURE_FUNCTION_HANDLE:
        return "CKAS_FEATURE_FUNCTION_HANDLE";
    case CKAS_FEATURE_FUNCTION_EXECUTION:
        return "CKAS_FEATURE_FUNCTION_EXECUTION";
    case CKAS_FEATURE_FUNCTION_EXECUTION_RESUME:
        return "CKAS_FEATURE_FUNCTION_EXECUTION_RESUME";
    case CKAS_FEATURE_OBJECT_HANDLE:
        return "CKAS_FEATURE_OBJECT_HANDLE";
    case CKAS_FEATURE_SYNC_OBJECT_METHOD_CALL:
        return "CKAS_FEATURE_SYNC_OBJECT_METHOD_CALL";
    case CKAS_FEATURE_TYPED_ARG_READER_WRITER:
        return "CKAS_FEATURE_TYPED_ARG_READER_WRITER";
    case CKAS_FEATURE_STACK_TRACE:
        return "CKAS_FEATURE_STACK_TRACE";
    case CKAS_FEATURE_ENGINE_EXTENSION:
        return "CKAS_FEATURE_ENGINE_EXTENSION";
    case CKAS_FEATURE_PUBLIC_STRUCT_INITIALIZERS:
        return "CKAS_FEATURE_PUBLIC_STRUCT_INITIALIZERS";
    case CKAS_FEATURE_STATUS_TEXT:
        return "CKAS_FEATURE_STATUS_TEXT";
    case CKAS_FEATURE_METADATA_REFLECTION:
        return "CKAS_FEATURE_METADATA_REFLECTION";
    case CKAS_FEATURE_OBJECT_TYPE_NAMESPACE:
        return "CKAS_FEATURE_OBJECT_TYPE_NAMESPACE";
    case CKAS_FEATURE_OBJECT_METHOD_CONTEXT_ACCESS:
        return "CKAS_FEATURE_OBJECT_METHOD_CONTEXT_ACCESS";
    case CKAS_FEATURE_SCRIPT_ARRAY_ACCESS:
        return "CKAS_FEATURE_SCRIPT_ARRAY_ACCESS";
    case CKAS_FEATURE_ACTIVE_CONTEXT_EXCEPTION:
        return "CKAS_FEATURE_ACTIVE_CONTEXT_EXCEPTION";
    case CKAS_FEATURE_SOURCE_SECTIONS:
        return "CKAS_FEATURE_SOURCE_SECTIONS";
    case CKAS_FEATURE_OBJECT_HANDLE_ARGS:
        return "CKAS_FEATURE_OBJECT_HANDLE_ARGS";
    case CKAS_FEATURE_MODULE_IMPORTS:
        return "CKAS_FEATURE_MODULE_IMPORTS";
    case CKAS_FEATURE_MODULE_BYTECODE:
        return "CKAS_FEATURE_MODULE_BYTECODE";
    case CKAS_FEATURE_MODULE_REPLACE_TRANSACTION:
        return "CKAS_FEATURE_MODULE_REPLACE_TRANSACTION";
    case CKAS_FEATURE_MODULE_GRAPH:
        return "CKAS_FEATURE_MODULE_GRAPH";
    case CKAS_FEATURE_MODULE_FINGERPRINT:
        return "CKAS_FEATURE_MODULE_FINGERPRINT";
    default:
        return "CKAS_FEATURE_UNKNOWN";
    }
}

std::string CKAngelScriptAdapter::FormatResult(CKAS_STATUS status, const CKAngelScriptResult &result) {
    std::ostringstream message;
    message << StatusName(status);
    if (result.AngelScriptCode != 0)
        message << " code=" << result.AngelScriptCode;
    if (result.ErrorMessage && result.ErrorMessage[0])
        message << " " << result.ErrorMessage;
    if (result.StackTrace && result.StackTrace[0])
        message << "\n" << result.StackTrace;
    return message.str();
}

bool CKAngelScriptAdapter::ResolveRequiredExports(void *moduleHandle) {
    void *module = moduleHandle;
    std::string missing;

    const bool ok =
        Resolve(module, "CKGetAngelScript", m_Api.GetAngelScript, missing) &&
        Resolve(module, "CKAngelScriptGetApiVersion", m_Api.GetApiVersion, missing) &&
        Resolve(module, "CKAngelScriptGetVersion", m_Api.GetVersion, missing) &&
        Resolve(module, "CKAngelScriptHasFeature", m_Api.HasFeature, missing) &&
        Resolve(module, "CKAngelScriptInitResult", m_Api.InitResult, missing) &&
        Resolve(module, "CKAngelScriptInitLoadOptions", m_Api.InitLoadOptions, missing) &&
        Resolve(module, "CKAngelScriptInitImportBindOptions", m_Api.InitImportBindOptions, missing) &&
        Resolve(module, "CKAngelScriptInitBytecodeSaveOptions", m_Api.InitBytecodeSaveOptions, missing) &&
        Resolve(module, "CKAngelScriptInitBytecodeLoadOptions", m_Api.InitBytecodeLoadOptions, missing) &&
        Resolve(module, "CKAngelScriptInitModuleFingerprint", m_Api.InitModuleFingerprint, missing) &&
        Resolve(module, "CKAngelScriptInitObjectOptions", m_Api.InitObjectOptions, missing) &&
        Resolve(module, "CKAngelScriptInitMethodOptions", m_Api.InitMethodOptions, missing) &&
        Resolve(module, "CKAngelScriptInitObjectMethodExecuteOptions", m_Api.InitObjectMethodExecuteOptions, missing) &&
        Resolve(module, "CKAngelScriptInitEngineExtension", m_Api.InitEngineExtension, missing) &&
        Resolve(module, "CKAngelScriptGetStatusName", m_Api.GetStatusName, missing) &&
        Resolve(module, "CKAngelScriptGetStatusDescription", m_Api.GetStatusDescription, missing) &&
        Resolve(module, "CKAngelScriptLoadModule", m_Api.LoadModule, missing) &&
        Resolve(module, "CKAngelScriptCompileModule", m_Api.CompileModule, missing) &&
        Resolve(module, "CKAngelScriptUnloadModule", m_Api.UnloadModule, missing) &&
        Resolve(module, "CKAngelScriptHasModule", m_Api.HasModule, missing) &&
        Resolve(module, "CKAngelScriptGetModuleGeneration", m_Api.GetModuleGeneration, missing) &&
        Resolve(module, "CKAngelScriptEnumerateMetadata", m_Api.EnumerateMetadata, missing) &&
        Resolve(module, "CKAngelScriptGetImportedFunctionCount", m_Api.GetImportedFunctionCount, missing) &&
        Resolve(module, "CKAngelScriptEnumerateImportedFunctions", m_Api.EnumerateImportedFunctions, missing) &&
        Resolve(module, "CKAngelScriptBindImportedFunction", m_Api.BindImportedFunction, missing) &&
        Resolve(module, "CKAngelScriptBindAllImportedFunctions", m_Api.BindAllImportedFunctions, missing) &&
        Resolve(module, "CKAngelScriptUnbindImportedFunction", m_Api.UnbindImportedFunction, missing) &&
        Resolve(module, "CKAngelScriptUnbindAllImportedFunctions", m_Api.UnbindAllImportedFunctions, missing) &&
        Resolve(module, "CKAngelScriptSaveModuleBytecode", m_Api.SaveModuleBytecode, missing) &&
        Resolve(module, "CKAngelScriptLoadModuleBytecode", m_Api.LoadModuleBytecode, missing) &&
        Resolve(module, "CKAngelScriptEnumerateBoundImportEdges", m_Api.EnumerateBoundImportEdges, missing) &&
        Resolve(module, "CKAngelScriptEnumerateModuleIncludeEdges", m_Api.EnumerateModuleIncludeEdges, missing) &&
        Resolve(module, "CKAngelScriptGetModuleFingerprint", m_Api.GetModuleFingerprint, missing) &&
        Resolve(module, "CKAngelScriptCreateObject", m_Api.CreateObject, missing) &&
        Resolve(module, "CKAngelScriptReleaseObject", m_Api.ReleaseObject, missing) &&
        Resolve(module, "CKAngelScriptFindObjectMethod", m_Api.FindObjectMethod, missing) &&
        Resolve(module, "CKAngelScriptReleaseMethod", m_Api.ReleaseMethod, missing) &&
        Resolve(module, "CKAngelScriptBorrowEngine", m_Api.BorrowEngine, missing) &&
        Resolve(module, "CKAngelScriptBorrowActiveContext", m_Api.BorrowActiveContext, missing) &&
        Resolve(module, "CKAngelScriptSetActiveContextException", m_Api.SetActiveContextException, missing) &&
        Resolve(module, "CKAngelScriptAssignObjectHandle", m_Api.AssignObjectHandle, missing) &&
        Resolve(module, "CKAngelScriptArgSetBool", m_Api.ArgSetBool, missing) &&
        Resolve(module, "CKAngelScriptArgSetInt", m_Api.ArgSetInt, missing) &&
        Resolve(module, "CKAngelScriptArgSetFloat", m_Api.ArgSetFloat, missing) &&
        Resolve(module, "CKAngelScriptArgSetString", m_Api.ArgSetString, missing) &&
        Resolve(module, "CKAngelScriptArgSetBorrowedObject", m_Api.ArgSetBorrowedObject, missing) &&
        Resolve(module, "CKAngelScriptArgSetObjectHandle", m_Api.ArgSetObjectHandle, missing) &&
        Resolve(module, "CKAngelScriptResultGetBool", m_Api.ResultGetBool, missing) &&
        Resolve(module, "CKAngelScriptResultGetInt", m_Api.ResultGetInt, missing) &&
        Resolve(module, "CKAngelScriptResultGetFloat", m_Api.ResultGetFloat, missing) &&
        Resolve(module, "CKAngelScriptResultGetString", m_Api.ResultGetString, missing) &&
        Resolve(module, "CKAngelScriptResultGetStringView", m_Api.ResultGetStringView, missing) &&
        Resolve(module, "CKAngelScriptCallObjectMethod", m_Api.CallObjectMethod, missing) &&
        Resolve(module, "CKAngelScriptRegisterEngineExtension", m_Api.RegisterEngineExtension, missing) &&
        Resolve(module, "CKAngelScriptUnregisterEngineExtension", m_Api.UnregisterEngineExtension, missing) &&
        Resolve(module, "CKAngelScriptCreateArray", m_Api.CreateArray, missing) &&
        Resolve(module, "CKAngelScriptCreateArrayByType", m_Api.CreateArrayByType, missing) &&
        Resolve(module, "CKAngelScriptArrayAddRef", m_Api.ArrayAddRef, missing) &&
        Resolve(module, "CKAngelScriptArrayRelease", m_Api.ArrayRelease, missing) &&
        Resolve(module, "CKAngelScriptArrayGetRefCount", m_Api.ArrayGetRefCount, missing) &&
        Resolve(module, "CKAngelScriptArrayGetArrayType", m_Api.ArrayGetArrayType, missing) &&
        Resolve(module, "CKAngelScriptArrayGetArrayTypeId", m_Api.ArrayGetArrayTypeId, missing) &&
        Resolve(module, "CKAngelScriptArrayGetSize", m_Api.ArrayGetSize, missing) &&
        Resolve(module, "CKAngelScriptArrayResize", m_Api.ArrayResize, missing) &&
        Resolve(module, "CKAngelScriptArrayReserve", m_Api.ArrayReserve, missing) &&
        Resolve(module, "CKAngelScriptArrayGetElementTypeId", m_Api.ArrayGetElementTypeId, missing) &&
        Resolve(module, "CKAngelScriptArrayGetElementAddress", m_Api.ArrayGetElementAddress, missing) &&
        Resolve(module, "CKAngelScriptArrayGetConstElementAddress", m_Api.ArrayGetConstElementAddress, missing) &&
        Resolve(module, "CKAngelScriptArraySetElementValue", m_Api.ArraySetElementValue, missing) &&
        Resolve(module, "CKAngelScriptArrayInsertAt", m_Api.ArrayInsertAt, missing) &&
        Resolve(module, "CKAngelScriptArrayInsertLast", m_Api.ArrayInsertLast, missing) &&
        Resolve(module, "CKAngelScriptArrayRemoveAt", m_Api.ArrayRemoveAt, missing) &&
        Resolve(module, "CKAngelScriptArrayRemoveLast", m_Api.ArrayRemoveLast, missing) &&
        Resolve(module, "CKAngelScriptArrayClear", m_Api.ArrayClear, missing);

    if (ok) {
        // Older CKAS builds can still load and run mods. Preflight requires
        // both ends of the optional GC suppression API.
        m_Api.BeginGarbageCollectionSuppression = reinterpret_cast<GarbageCollectionSuppressionFn>(
            BML::ScriptRuntimeSymbol(module, "CKAngelScriptBeginGarbageCollectionSuppression"));
        m_Api.EndGarbageCollectionSuppression = reinterpret_cast<GarbageCollectionSuppressionFn>(
            BML::ScriptRuntimeSymbol(module, "CKAngelScriptEndGarbageCollectionSuppression"));
        return true;
    }

    SetUnavailable(State::MissingExport, std::string("AngelScript.dll is missing required export ") + missing + ".");
    return false;
}

bool CKAngelScriptAdapter::ValidateFeatures() {
    for (int index = 0; index < kFeatureCount; ++index) {
        const CKAS_FEATURE feature = static_cast<CKAS_FEATURE>(index);
        m_Features[index] = m_Api.HasFeature(feature) != 0;
    }

    for (CKAS_FEATURE feature : kRequiredFeatures) {
        const int index = static_cast<int>(feature);
        const bool supported = index >= 0 && index < kFeatureCount && m_Features[index];
        if (!supported) {
            SetUnavailable(State::MissingFeature, MakeMissingFeatureDiagnostic(feature));
            return false;
        }
    }

    return true;
}

void CKAngelScriptAdapter::SetUnavailable(State state, const std::string &diagnostic) {
    m_State = state;
    m_Diagnostic = diagnostic;
}

bool CKAngelScriptAdapter::IsArrayOf(const Api &api,
                                     const void *array,
                                     const char *elementName,
                                     const char *elementNamespace,
                                     asIScriptEngine *expectedEngine,
                                     bool expectHandle) {
    if (!array || !elementName || !api.ArrayGetArrayType)
        return false;

    asITypeInfo *type = nullptr;
    if (api.ArrayGetArrayType(const_cast<void *>(array), &type) != CKAS_OK ||
        !type) {
        return false;
    }
    if (expectedEngine && type->GetEngine() != expectedEngine)
        return false;

    const char *typeName = type->GetName();
    if (!typeName || std::strcmp(typeName, "array") != 0)
        return false;
    const char *arrayNamespace = type->GetNamespace();
    if (arrayNamespace && arrayNamespace[0] != '\0')
        return false;
    if (type->GetSubTypeCount() != 1)
        return false;

    const int subTypeId = type->GetSubTypeId(0);
    const bool isHandle = (subTypeId & asTYPEID_OBJHANDLE) != 0;
    if (isHandle != expectHandle)
        return false;

    asITypeInfo *element = type->GetSubType(0);
    if (!element) {
        if (elementNamespace && elementNamespace[0] != '\0')
            return false;
        switch (subTypeId) {
        case asTYPEID_BOOL:
            return std::strcmp(elementName, "bool") == 0;
        case asTYPEID_INT8:
            return std::strcmp(elementName, "int8") == 0;
        case asTYPEID_INT16:
            return std::strcmp(elementName, "int16") == 0;
        case asTYPEID_INT32:
            return std::strcmp(elementName, "int") == 0 || std::strcmp(elementName, "int32") == 0;
        case asTYPEID_INT64:
            return std::strcmp(elementName, "int64") == 0;
        case asTYPEID_UINT8:
            return std::strcmp(elementName, "uint8") == 0;
        case asTYPEID_UINT16:
            return std::strcmp(elementName, "uint16") == 0;
        case asTYPEID_UINT32:
            return std::strcmp(elementName, "uint") == 0 || std::strcmp(elementName, "uint32") == 0;
        case asTYPEID_UINT64:
            return std::strcmp(elementName, "uint64") == 0;
        case asTYPEID_FLOAT:
            return std::strcmp(elementName, "float") == 0;
        case asTYPEID_DOUBLE:
            return std::strcmp(elementName, "double") == 0;
        default:
            return false;
        }
    }

    const char *gotName = element->GetName();
    if (!gotName || std::strcmp(gotName, elementName) != 0)
        return false;

    const char *gotNamespace = element->GetNamespace();
    if (!elementNamespace || elementNamespace[0] == '\0')
        return !gotNamespace || gotNamespace[0] == '\0';
    return gotNamespace && std::strcmp(gotNamespace, elementNamespace) == 0;
}
