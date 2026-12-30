#pragma once

#include "AngelScript/ScriptStringInterop.h"
#include <BML/Result.hpp>
#include <new>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

namespace BML {

class ScopedScriptNamespace {
    asIScriptEngine *engine;
    std::string previous;
    int status;

public:
    ScopedScriptNamespace(asIScriptEngine *e, const char *name)
        : engine(e), previous(e->GetDefaultNamespace()), status(e->SetDefaultNamespace(name)) {}
    ScopedScriptNamespace(const ScopedScriptNamespace &) = delete;
    ScopedScriptNamespace &operator=(const ScopedScriptNamespace &) = delete;
    ~ScopedScriptNamespace() { engine->SetDefaultNamespace(previous.c_str()); }
    int Status() const { return status; }
};

inline std::string RegistrationFailure(int code, const char *decl, const char *owner = nullptr) {
    std::string detail;
    if (owner && *owner)
        detail = std::string(owner) + " [";
    detail += decl ? decl : "<unknown>";
    if (owner && *owner)
        detail += "]";
    return detail + " (" + std::to_string(code) + ")";
}

struct ScriptRegistrationContext {
    asIScriptEngine *engine;
    const char **error;
    const char *surface;
    asIScriptEngine *Engine() const { return engine; }

    int Fail(const std::string &detail) {
        if (error) {
            static thread_local std::string message;
            message = std::string("BML ") + surface + " registration failed for " + detail;
            *error = message.c_str();
        }
        return asERROR;
    }
    void Check(int code, const char *decl, const char *owner = nullptr) {
        if (code < 0)
            throw std::runtime_error(RegistrationFailure(code, decl, owner));
    }
};

namespace Bindings {
using ScriptStringInterop::GenericObject;

template <class T>
inline int PublishResult(Result<T> result, T &out) {
    if (!result)
        return result.Code();
    out = std::move(result.Value());
    return BML_OK;
}

template <class T>
inline void ConstructGenericValue(asIScriptGeneric *gen) {
    ScriptStringInterop::InvokeGenericBinding("value constructor",
                                              [&] { new (GenericObject(gen)) T(); });
}

template <class T>
inline void CopyGenericValue(asIScriptGeneric *gen) {
    ScriptStringInterop::InvokeGenericBinding("value copy", [&] {
        new (GenericObject(gen)) T(*static_cast<const T *>(gen->GetArgAddress(0)));
    });
}

template <class T>
inline void DestroyGenericValue(asIScriptGeneric *gen) {
    static_cast<T *>(GenericObject(gen))->~T();
}

template <class T>
inline void AssignGenericValue(asIScriptGeneric *gen) {
    ScriptStringInterop::InvokeGenericBinding("value assignment", [&] {
        auto *self = static_cast<T *>(GenericObject(gen));
        *self = *static_cast<const T *>(gen->GetArgAddress(0));
        gen->SetReturnAddress(self);
    });
}

template <class T>
inline void RegisterValueType(ScriptRegistrationContext &reg, const char *name) {
    reg.Check(reg.Engine()->RegisterObjectType(name, sizeof(T), asOBJ_VALUE | asGetTypeTraits<T>()), name);
}

template <class T>
inline void RegisterValueMethods(ScriptRegistrationContext &reg, const char *name,
                                 asGENFUNC_t ctor = nullptr) {
    if constexpr (std::is_default_constructible_v<T>) {
        if (!ctor)
            ctor = &ConstructGenericValue<T>;
    }
    if (!ctor)
        throw std::runtime_error(std::string("Missing default constructor for ") + name);

    auto *engine = reg.Engine();
    auto behavior = [&](asEBehaviours kind, const char *decl, asGENFUNC_t fn) {
        reg.Check(engine->RegisterObjectBehaviour(name, kind, decl, asFUNCTION(fn), asCALL_GENERIC), decl, name);
    };
    behavior(asBEHAVE_CONSTRUCT, "void f()", ctor);
    const std::string copy = std::string("void f(const ") + name + " &in)";
    behavior(asBEHAVE_CONSTRUCT, copy.c_str(), CopyGenericValue<T>);
    behavior(asBEHAVE_DESTRUCT, "void f()", DestroyGenericValue<T>);
    const std::string assign = std::string(name) + " &opAssign(const " + name + " &in)";
    reg.Check(engine->RegisterObjectMethod(name, assign.c_str(), asFUNCTION(AssignGenericValue<T>),
                                           asCALL_GENERIC), assign.c_str(), name);
}

template <class T>
inline void RegisterValue(ScriptRegistrationContext &reg, const char *name) {
    RegisterValueType<T>(reg, name);
    RegisterValueMethods<T>(reg, name);
}

template <class T>
inline void RegisterRefMethods(ScriptRegistrationContext &reg, const char *name) {
    reg.Check(reg.Engine()->RegisterObjectBehaviour(name, asBEHAVE_ADDREF, "void f()",
                                                   asMETHOD(T, AddRef), asCALL_THISCALL), name);
    reg.Check(reg.Engine()->RegisterObjectBehaviour(name, asBEHAVE_RELEASE, "void f()",
                                                   asMETHOD(T, Release), asCALL_THISCALL), name);
}
} // namespace Bindings
} // namespace BML
