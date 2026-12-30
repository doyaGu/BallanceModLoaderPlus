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

struct ScriptRegistrationContext {
    asIScriptEngine *engine;
    const char **error;
    const char *surface = "Behavior";
    asIScriptEngine *Engine() const { return engine; }

    int Fail(const std::string &detail) {
        if (error) {
            static thread_local std::string message;
            message = std::string("BML ") + surface + " registration failed for " + detail;
            *error = message.c_str();
        }
        return asERROR;
    }
    bool Check(int code, const char *decl) {
        if (code < 0)
            throw std::runtime_error(std::string(decl) + " (" + std::to_string(code) + ")");
        return true;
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
inline int RegisterValueType(ScriptRegistrationContext &reg, const char *name) {
    const int code = reg.Engine()->RegisterObjectType(
        name, sizeof(T), asOBJ_VALUE | asGetTypeTraits<T>());
    return reg.Check(code, name) ? asSUCCESS : code;
}

template <class T>
inline int RegisterValueMethods(ScriptRegistrationContext &reg,
                                const char *name,
                                asGENFUNC_t customDefaultConstruct = nullptr) {
    asIScriptEngine *engine = reg.Engine();
    asGENFUNC_t ctor = customDefaultConstruct;
    if constexpr (std::is_default_constructible_v<T>) {
        if (!ctor)
            ctor = &ConstructGenericValue<T>;
    }
    if (!ctor)
        return reg.Fail(std::string("Missing default constructor for ") + name);
    int code = engine->RegisterObjectBehaviour(
        name, asBEHAVE_CONSTRUCT, "void f()", asFUNCTION(ctor), asCALL_GENERIC);
    if (!reg.Check(code, name))
        return code;
    const std::string copy = std::string("void f(const ") + name + " &in)";
    code = engine->RegisterObjectBehaviour(
        name, asBEHAVE_CONSTRUCT, copy.c_str(),
        asFUNCTION(CopyGenericValue<T>), asCALL_GENERIC);
    if (!reg.Check(code, name))
        return code;
    code = engine->RegisterObjectBehaviour(
        name, asBEHAVE_DESTRUCT, "void f()",
        asFUNCTION(DestroyGenericValue<T>), asCALL_GENERIC);
    if (!reg.Check(code, name))
        return code;
    const std::string assign = std::string(name) + " &opAssign(const " + name + " &in)";
    code = engine->RegisterObjectMethod(
        name, assign.c_str(), asFUNCTION(AssignGenericValue<T>), asCALL_GENERIC);
    return reg.Check(code, name) ? asSUCCESS : code;
}

template <class T>
inline int RegisterRefMethods(ScriptRegistrationContext &reg, const char *name) {
    reg.Check(reg.Engine()->RegisterObjectBehaviour(name, asBEHAVE_ADDREF, "void f()",
                                                    asMETHOD(T, AddRef), asCALL_THISCALL), name);
    reg.Check(reg.Engine()->RegisterObjectBehaviour(name, asBEHAVE_RELEASE, "void f()",
                                                    asMETHOD(T, Release), asCALL_THISCALL), name);
    return asSUCCESS;
}
} // namespace Bindings
} // namespace BML
