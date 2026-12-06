#ifndef BML_ANGELSCRIPT_BINDING_HELPERS_H
#define BML_ANGELSCRIPT_BINDING_HELPERS_H

#include <cstdint>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include <angelscript.h>

#include "AngelScript/Bindings/ScriptBindingContext.h"
#include "AngelScript/ScriptRuntimeScope.h"
#include "AngelScript/ScriptStringInterop.h"
#include "BML/Mod.hpp"

namespace BML::Bindings {

inline BML::Context NativeContext(const ScriptRuntimeAccess &access) {
    return Mod::Detail::ContextAccess::Make(access.Handle());
}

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
                                              [&] { new (ScriptStringInterop::GenericObject(gen)) T(); });
}

template <class T>
inline void CopyGenericValue(asIScriptGeneric *gen) {
    ScriptStringInterop::InvokeGenericBinding("value copy", [&] {
        new (ScriptStringInterop::GenericObject(gen)) T(*static_cast<const T *>(gen->GetArgAddress(0)));
    });
}

template <class T>
inline void DestroyGenericValue(asIScriptGeneric *gen) {
    static_cast<T *>(ScriptStringInterop::GenericObject(gen))->~T();
}

template <class T>
inline void AssignGenericValue(asIScriptGeneric *gen) {
    ScriptStringInterop::InvokeGenericBinding("value assignment", [&] {
        auto *self = static_cast<T *>(ScriptStringInterop::GenericObject(gen));
        *self = *static_cast<const T *>(gen->GetArgAddress(0));
        gen->SetReturnAddress(self);
    });
}

template <class T, class V, V T::*Member>
inline V GetField(const T *self) {
    return self->*Member;
}

template <class T, class V, V T::*Member>
inline uint32_t GetEnumField(const T *self) {
    return static_cast<uint32_t>(self->*Member);
}

template <class T, class V, V T::*Member>
inline void SetField(T *self, const V &value) {
    self->*Member = value;
}

template <class T, class V, V T::*Member>
inline void SetScalar(T *self, V value) {
    self->*Member = value;
}

template <class T, uint32_t T::*Member>
inline bool GetBoolField(const T *self) {
    return (self->*Member) != 0;
}

template <class T>
inline T *AttachOwnedView(ScriptRuntimeScope &scope,
                          const std::shared_ptr<ScriptRuntimeScope> &self,
                          ScriptViewHolder<T> ScriptRuntimeScope::*member) {
    T *view = new T(self);
    try {
        scope.OwnedViews.push_back(view);
    } catch (...) {
        view->Release();
        throw;
    }
    (scope.*member).Typed = view;
    (scope.*member).Base = view;
    return view;
}

template <class T>
inline int RegisterValueType(ScriptRegistrationContext &reg, const char *name) {
    if (!reg.CheckDeclaration(name))
        return asERROR;
    const int code = reg.Engine()->RegisterObjectType(
        name, sizeof(T), asOBJ_VALUE | asGetTypeTraits<T>());
    return reg.Check(code, name) ? asSUCCESS : code;
}

template <class T>
inline int RegisterValueMethods(ScriptRegistrationContext &reg,
                                const char *name,
                                asGENFUNC_t customDefaultConstruct = nullptr) {
    asIScriptEngine *engine = reg.Engine();
    const asGENFUNC_t ctor = customDefaultConstruct ? customDefaultConstruct
                                                    : &ConstructGenericValue<T>;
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
    return reg.RegisterRefBehaviors<T>(name, name);
}

template <class Item, const char *OutOfBoundsMessage>
class ScriptSnapshotList final {
public:
    explicit ScriptSnapshotList(std::vector<Item> items) : m_Items(std::move(items)) {}
    void AddRef() { ++m_References; }
    void Release() {
        if (!--m_References)
            delete this;
    }
    uint32_t Length() const { return static_cast<uint32_t>(m_Items.size()); }
    bool IsEmpty() const { return m_Items.empty(); }
    int Get(uint32_t index, Item &out) const try {
        if (index >= m_Items.size())
            return BML_ERROR_NOT_FOUND;
        out = m_Items[index];
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    Item OpIndex(uint32_t index) const {
        if (index >= m_Items.size()) {
            ScriptStringInterop::RaiseActiveException(OutOfBoundsMessage);
            return {};
        }
        return m_Items[index];
    }

private:
    unsigned m_References = 1;
    std::vector<Item> m_Items;
};

} // namespace BML::Bindings

#define BML_AS_REQUIRE(reg, expr, desc)                                                            \
    do {                                                                                           \
        if (!(reg).CheckDeclaration((desc)))                                                       \
            return asERROR;                                                                        \
        const int _bmlCode = (expr);                                                               \
        if (!(reg).Check(_bmlCode, (desc)))                                                        \
            return _bmlCode;                                                                       \
    } while (false)

#define BML_AS_CHECK_STR_METHOD(reg, owner, decl, conv)                                            \
    do {                                                                                           \
        if (!(reg).CheckNoNativeStringBoundary("object method", (owner), (decl), (conv)))          \
            return asERROR;                                                                        \
    } while (false)

#endif // BML_ANGELSCRIPT_BINDING_HELPERS_H
