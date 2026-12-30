#pragma once

#include "ScriptStringInterop.h"
#include "ScriptBehavior.h"
#include "ScriptFunctionSupport.h"
#include "ScriptMod.h"
#include <BML/Behavior.hpp>
#include <stdexcept>
#include <vector>

namespace BML::ScriptBehaviorSupport {
using namespace ScriptStringInterop;

class ScopedScriptNamespace {
    asIScriptEngine *engine;
    std::string previous;
    int status;
public:
    ScopedScriptNamespace(asIScriptEngine *e, const char *name)
        : engine(e), previous(e->GetDefaultNamespace()), status(e->SetDefaultNamespace(name)) {}
    ~ScopedScriptNamespace() { engine->SetDefaultNamespace(previous.c_str()); }
    int Status() const { return status; }
};

struct ScriptRegistrationContext {
    asIScriptEngine *engine;
    const char **error;
    asIScriptEngine *Engine() const { return engine; }

    int Fail(const std::string &detail) {
        if (error) {
            static thread_local std::string message;
            message = "BML Behavior registration failed for " + detail;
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
    return reg.Engine()->RegisterObjectBehaviour(name, asBEHAVE_RELEASE, "void f()",
                                                asMETHOD(T, Release), asCALL_THISCALL);
}
} // namespace Bindings
using Owner = BML_ModContextHandle;
using Ref = BML_ObjectRef;
using Fn = asIScriptFunction;
using S = const std::string &;

inline Owner ScriptExecutionOwner() {
    auto *mod = ScriptModRuntime::GetCurrentScriptMod();
    return mod ? mod->Behaviors().Handle() : 0;
}

inline ScriptMod *Current(Owner id) {
    return id && id == ScriptExecutionOwner() ? ScriptModRuntime::GetCurrentScriptMod() : nullptr;
}

template <class T> struct Handle {
    int refs = 1;
    Owner owner;
    T value;

    Handle(Owner c, T v) : owner(c), value(std::move(v)) {}

    void AddRef() { ++refs; }

    void Release() {
        if (!--refs)
            delete this;
    }

    bool Active() const { return Current(owner) != nullptr; }
};

template <class T> int Publish(Result<T> result, Owner owner, Handle<T> *&out) {
    out = nullptr;
    if (!result)
        return result.Code();
    out = new Handle<T>(owner, result.Take());
    return BML_OK;
}

struct Delegate {
    Owner issuer;
    ScriptMod *owner;
    std::shared_ptr<Fn> fn;

    Delegate(Owner c, Fn *f) : issuer(c), owner(Current(c)) {
        if (!owner || !f)
            throw std::invalid_argument("Missing callback");
        f->AddRef();
        fn = std::shared_ptr<Fn>(f, [](Fn *x) { x->Release(); });
    }

    template <class Prepare> int Invoke(Prepare prepare) const {
        if (!fn || owner->Behaviors().Handle() != issuer ||
            (!Current(issuer) && !owner->CanDispatchScriptServiceCallback()))
            throw std::runtime_error("Expired Behavior callback");
        struct Args {
            Prepare &prepare;
            ScriptModContextView *context;
            int result = 0;
        } args{prepare, owner->BorrowContextView()};
        ScriptFunctionCall call;
        call.Owner = owner;
        call.Function = fn.get();
        call.FailurePrefix = "Behavior callback failed";
        call.UserData = &args;
        call.WriteArgs = [](asIScriptContext *vm, void *ptr) -> int {
            auto &a = *static_cast<Args *>(ptr);
            return a.prepare(*vm, *a.context) ? asSUCCESS : asERROR;
        };
        if (fn->GetReturnTypeId() == asTYPEID_INT32)
            call.ReadResult = [](asIScriptContext *vm, void *ptr) -> int {
                static_cast<Args *>(ptr)->result = static_cast<int>(vm->GetReturnDWord());
                return asSUCCESS;
            };
        ScriptDiagnostic diagnostic;
        if (!ExecuteScriptFunction(call, diagnostic)) {
            owner->RecordScriptDiagnostic(diagnostic);
            throw std::runtime_error(diagnostic.Message);
        }
        return args.result;
    }

    void Run(void *arg) const {
        Invoke([&](auto &vm, auto &ctx) {
            return vm.SetArgObject(0, &ctx) >= 0 && vm.SetArgObject(1, arg) >= 0;
        });
    }
};

using ScriptEventHandle = Handle<Events::Handle>;

// Weak references let cancellation release callbacks promptly. Unload must also
// break cycles through uncommitted edits and extractors held by the VM.
struct Registrations {
    Owner issuer;
    std::vector<std::weak_ptr<Delegate>> callbacks;
    ScriptMod *mod;
    Registrations(Owner id, ScriptMod *owner) : issuer(id), mod(owner) {}
    ~Registrations() {
        for (auto &weak : callbacks)
            if (auto d = weak.lock())
                d->fn.reset();
    }
};

template <class T> void *Array(Owner issuer, const char *decl, const std::vector<T> &items) {
    auto *state = Current(issuer);
    if (!state)
        return nullptr;
    ScriptDiagnostic diagnostic;
    auto *engine = state->GetRuntimeForFacade().BorrowEngine(diagnostic);
    const auto &api = state->GetRuntimeForFacade().GetApi();
    auto *info = engine ? engine->GetTypeInfoByDecl(decl) : nullptr;
    void *array = nullptr;
    if (!info ||
        api.CreateArrayByType(info, static_cast<CKDWORD>(items.size()), &array) != CKAS_OK ||
        !array)
        throw std::runtime_error("Cannot create Behavior array");
    for (CKDWORD i = 0; i < items.size(); ++i) {
        if (api.ArraySetElementValue(array, i, &items[i]) != CKAS_OK) {
            api.ArrayRelease(array);
            throw std::runtime_error("Cannot populate Behavior array");
        }
    }
    return array;
}

// Reuse the SDK binding marshaller, including CKAngelScript's string allocator.
struct Bind {
    ScriptRegistrationContext &reg;
    const char *name;

    template <class F, class R, class C, class... A, size_t... I>
    static void Call(asIScriptGeneric *g, R (*)(C *, A...), std::index_sequence<I...>) {
        bool ok = true;
        auto args = std::tuple<GenericArg<A>...>{GenericArg<A>(g, I, ok)...};
        if (!ok)
            throw std::runtime_error("Invalid Behavior arguments");
        auto *obj = static_cast<C *>(GenericObject(g));
        if constexpr (std::is_void_v<R>)
            F{}(obj, std::get<I>(args).Get()...);
        else {
            R result = F{}(obj, std::get<I>(args).Get()...);
            ok = SetGenericReturn<R>(g, result);
        }
        if (!ok || !WriteBackTuple(args, g, std::index_sequence<I...>{}))
            throw std::runtime_error("Invalid Behavior result");
    }

    template <class F, class R, class C, class... A>
    static void Apply(asIScriptGeneric *g, R (*fn)(C *, A...)) {
        Call<F>(g, fn, std::index_sequence_for<A...>{});
    }

    template <class F> void operator()(S decl, F) const {
        auto invoke = +[](asIScriptGeneric *g) {
            InvokeGenericBinding("Behavior", [g] { Apply<F>(g, +F{}); });
        };
        if (!reg.Check(reg.Engine()->RegisterObjectMethod(name, decl.c_str(), asFUNCTION(invoke),
                                                          asCALL_GENERIC),
                       decl.c_str()))
            throw std::runtime_error(decl);
    }
};

template <class T> void Value(ScriptRegistrationContext &reg, const char *name) {
    if (Bindings::RegisterValueType<T>(reg, name) < 0 ||
        Bindings::RegisterValueMethods<T>(reg, name) < 0)
        throw std::runtime_error(name);
}

template <class T> void Reference(ScriptRegistrationContext &reg, const char *name) {
    if (!reg.Check(reg.Engine()->RegisterObjectType(name, 0, asOBJ_REF), name) ||
        Bindings::RegisterRefMethods<T>(reg, name) < 0)
        throw std::runtime_error(name);
}

inline void Enum(ScriptRegistrationContext &reg, const char *name,
                 std::initializer_list<const char *> values) {
    if (!reg.Check(reg.Engine()->RegisterEnum(name), name))
        throw std::runtime_error(name);
    int n = 0;
    for (auto v : values)
        if (!reg.Check(reg.Engine()->RegisterEnumValue(name, v, n++), v))
            throw std::runtime_error(v);
}

} // namespace BML::ScriptBehaviorSupport
