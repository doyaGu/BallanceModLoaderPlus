#pragma once

#include "CKAngelScriptAdapter.h"
#include <angelscript.h>
#include <cstdio>

namespace BML {

class ScriptPreflightScope {
public:
    ScriptPreflightScope() = default;
    ScriptPreflightScope(const ScriptPreflightScope &) = delete;
    ScriptPreflightScope &operator=(const ScriptPreflightScope &) = delete;

    CKAS_STATUS Begin(const CKAngelScriptAdapter::Api &api, CKAngelScript *runtime,
                      CKAngelScriptResult &result) {
        api.InitResult(&result);
        if (m_End || !runtime)
            return CKAS_INVALIDSTATE;
        if (!api.BeginGarbageCollectionSuppression || !api.EndGarbageCollectionSuppression) {
            result.ErrorMessage = "Script preflight requires CKAngelScript GC suppression support.";
            return CKAS_UNSUPPORTED;
        }
        const auto status = api.BeginGarbageCollectionSuppression(runtime, &result);
        if (status == CKAS_OK) {
            m_Runtime = runtime;
            m_End = api.EndGarbageCollectionSuppression;
        }
        return status;
    }

    ~ScriptPreflightScope() {
        if (m_End && m_End(m_Runtime, nullptr) != CKAS_OK)
            std::fputs("BML: Failed to end AngelScript GC suppression.\n", stderr);
    }

private:
    CKAngelScript *m_Runtime = nullptr;
    CKAngelScriptAdapter::GarbageCollectionSuppressionFn m_End = nullptr;
};

inline asITypeInfo *FindCandidateType(asIScriptModule *module, const std::string &classNamespace,
                                      const std::string &className) {
    asITypeInfo *entryType = nullptr;
    const asUINT typeCount = module->GetObjectTypeCount();
    for (asUINT i = 0; i < typeCount; ++i) {
        asITypeInfo *candidate = module->GetObjectTypeByIndex(i);
        if (!candidate)
            continue;
        const char *ns = candidate->GetNamespace();
        const char *name = candidate->GetName();
        if (name && className == name && classNamespace == (ns ? ns : "")) {
            entryType = candidate;
            break;
        }
    }
    return entryType;
}

inline bool HasPublicDefaultFactory(asITypeInfo *entryType) {
    const asUINT factoryCount = entryType->GetFactoryCount();
    for (asUINT i = 0; i < factoryCount; ++i) {
        asIScriptFunction *factory = entryType->GetFactoryByIndex(i);
        if (factory && factory->GetParamCount() == 0 && !factory->IsPrivate() &&
            !factory->IsProtected()) {
            return true;
        }
    }
    return false;
}

// Only the build itself should see this engine-wide property changed.
template <class Engine, class Build>
CKAS_STATUS CompileWithoutGlobals(Engine &engine, Build build) {
    const auto previous = engine.GetEngineProperty(asEP_INIT_GLOBAL_VARS_AFTER_BUILD);
    if (engine.SetEngineProperty(asEP_INIT_GLOBAL_VARS_AFTER_BUILD, false) < 0)
        return CKAS_INVALIDSTATE;
    struct Restore {
        Engine &Host;
        asPWORD Previous;
        ~Restore() { Host.SetEngineProperty(asEP_INIT_GLOBAL_VARS_AFTER_BUILD, Previous); }
    } restore{engine, previous};
    return build();
}

} // namespace BML
