#include "AngelScript/Bindings/ScriptBindingsConfig.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <new>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "AngelScript/Bindings/ScriptBindingContext.h"
#include "AngelScript/Bindings/ScriptBindingHelpers.h"
#include "AngelScript/ScriptCallbackEvents.h"
#include "AngelScript/ScriptFunctionSupport.h"
#include "AngelScript/ScriptMod.h"
#include "AngelScript/ScriptRuntimeScope.h"
#include "AngelScript/ScriptStringInterop.h"
#include "BML/Config.hpp"
#include "BML/Input.hpp"
#include "Loader/ModContext.h"

namespace BML {
namespace {

using Bindings::GetField;
using Bindings::NativeContext;
using Bindings::PublishResult;
using Bindings::RegisterRefMethods;
using Bindings::RegisterValueMethods;
using Bindings::RegisterValueType;
using Bindings::SetField;
using Bindings::SetScalar;

struct ConfigValue {
    Config::Value Value;
    ConfigValue() = default;
    explicit ConfigValue(const std::string &value) : Value(value) {
        if (!BML::Detail::IsText(value))
            throw std::invalid_argument("ConfigValue string contains NUL");
    }
    explicit ConfigValue(bool value) : Value(value) {}
    explicit ConfigValue(int value) : Value(int32_t(value)) {}
    explicit ConfigValue(float value) : Value(value) {}
    explicit ConfigValue(CKKEYBOARD value) : Value(uint32_t(value)) {}
    int Type() const {
        static constexpr uint32_t types[]{BML_CONFIG_TYPE_NONE,    BML_CONFIG_TYPE_STRING,
                                          BML_CONFIG_TYPE_BOOLEAN, BML_CONFIG_TYPE_INTEGER,
                                          BML_CONFIG_TYPE_FLOAT,   BML_CONFIG_TYPE_KEY};
        return types[Value.index()];
    }
    template <class T> int Read(T &out) const {
        const auto *value = std::get_if<T>(&Value);
        if (!value)
            return BML_ERROR_TYPE_MISMATCH;
        out = *value;
        return BML_OK;
    }
    int ReadString(std::string &out) const try {
        return Read(out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadBoolean(bool &out) const try {
        return Read(out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadInteger(int &out) const try {
        return Read(out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadFloat(float &out) const try {
        return Read(out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadKey(CKKEYBOARD &out) const try {
        uint32_t value = 0;
        const int code = Read(value);
        if (code == BML_OK)
            out = static_cast<CKKEYBOARD>(value);
        return code;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

struct PropertyDefinition {
    std::string Category;
    std::string Key;
    ConfigValue DefaultValue;
    std::string Comment;
    uint32_t Editor = BML_CONFIG_EDITOR_DEFAULT;
    std::shared_ptr<ScriptExtensionState> State;
    void *Choices = nullptr;

    PropertyDefinition() = default;
    explicit PropertyDefinition(std::shared_ptr<ScriptExtensionState> state)
        : State(std::move(state)) {
        if (!EnsureChoices())
            throw std::bad_alloc();
    }
    ~PropertyDefinition() { ReleaseChoices(); }
    PropertyDefinition(const PropertyDefinition &other)
        : Category(other.Category),
          Key(other.Key),
          DefaultValue(other.DefaultValue),
          Comment(other.Comment),
          Editor(other.Editor),
          State(other.State),
          Choices(other.Choices) {
        if (Choices && State && State->Adapter.GetApi().ArrayAddRef)
            State->Adapter.GetApi().ArrayAddRef(Choices);
        else
            Choices = nullptr;
    }
    PropertyDefinition &operator=(const PropertyDefinition &other) {
        if (this != &other) {
            PropertyDefinition copy(other);
            std::swap(Category, copy.Category);
            std::swap(Key, copy.Key);
            std::swap(DefaultValue, copy.DefaultValue);
            std::swap(Comment, copy.Comment);
            std::swap(Editor, copy.Editor);
            std::swap(State, copy.State);
            std::swap(Choices, copy.Choices);
        }
        return *this;
    }

    void ReleaseChoices() noexcept {
        if (Choices && State && State->Adapter.GetApi().ArrayRelease)
            State->Adapter.GetApi().ArrayRelease(Choices);
        Choices = nullptr;
    }

    bool EnsureChoices(std::shared_ptr<ScriptExtensionState> fallback = {}) {
        if (!State && fallback)
            State = std::move(fallback);
        if (Choices)
            return true;
        if (!State || !State->Engine)
            return false;
        const CKAngelScriptAdapter::Api &api = State->Adapter.GetApi();
        if (!api.CreateArrayByType)
            return false;
        asITypeInfo *arrayType = State->Engine->GetTypeInfoByDecl("array<string>");
        if (!arrayType)
            return false;
        return api.CreateArrayByType(arrayType, 0, &Choices) == CKAS_OK && Choices != nullptr;
    }

    void *GetChoices() const {
        if (Choices && State && State->Adapter.GetApi().ArrayAddRef)
            State->Adapter.GetApi().ArrayAddRef(Choices);
        return Choices;
    }

    void SetChoices(asIScriptEngine *engine, void *array) {
        if (!State && engine)
            State = ScriptExtensionState::SharedFromEngine(engine);
        const CKAngelScriptAdapter::Api *api = State ? &State->Adapter.GetApi() : nullptr;
        if (array && api && api->ArrayAddRef)
            api->ArrayAddRef(array);
        ReleaseChoices();
        Choices = (api && api->ArrayRelease) ? array : nullptr;
    }

    int Encode(Config::PropertyDefinition &out, const ScriptExtensionState *fallbackState) const try {
        out = {Category, Key, DefaultValue.Value, Comment, Editor, {}};
        const ScriptExtensionState *activeState = State ? State.get() : fallbackState;
        return ReadScriptStringArray(activeState, Choices, out.Choices);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }

    int Decode(const Config::PropertyDefinition &value,
               std::shared_ptr<ScriptExtensionState> fallbackState) try {
        Category = value.Category;
        Key = value.Key;
        DefaultValue.Value = value.DefaultValue;
        Comment = value.Comment;
        Editor = value.Editor;
        if (!EnsureChoices(std::move(fallbackState)) || !State || !State->Engine)
            return BML_ERROR_UNAVAILABLE;
        const CKAngelScriptAdapter::Api &api = State->Adapter.GetApi();
        if (!api.ArrayClear || !api.ArrayInsertLast)
            return BML_ERROR_UNAVAILABLE;
        if (api.ArrayClear(Choices) != CKAS_OK)
            return BML_ERROR_FAIL;
        for (const auto &choice : value.Choices) {
            ScriptStringInterop::ScriptStringObject text(State->Engine, choice);
            if (!text.Get() || api.ArrayInsertLast(Choices, text.Get()) != CKAS_OK)
                return BML_ERROR_OUT_OF_MEMORY;
        }
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

struct PropertyInfo {
    uint64_t Handle = 0;
    PropertyDefinition Definition;
    ConfigValue CurrentValue;

    PropertyInfo() = default;
    explicit PropertyInfo(std::shared_ptr<ScriptExtensionState> state)
        : Definition(std::move(state)) {}
};

void ConstructPropertyDefinition(asIScriptGeneric *gen) {
    ScriptStringInterop::InvokeGenericBinding("ConfigPropertyDefinition constructor", [&] {
        new (ScriptStringInterop::GenericObject(gen)) PropertyDefinition(
            ScriptExtensionState::SharedFromEngine(gen->GetEngine()));
    });
}

void ConstructPropertyInfo(asIScriptGeneric *gen) {
    ScriptStringInterop::InvokeGenericBinding("ConfigPropertyInfo constructor", [&] {
        new (ScriptStringInterop::GenericObject(gen)) PropertyInfo(
            ScriptExtensionState::SharedFromEngine(gen->GetEngine()));
    });
}

void SetPropertyDefinitionChoices(asIScriptGeneric *gen) {
    ScriptStringInterop::InvokeGenericBinding("ConfigPropertyDefinition::set_Choices", [&] {
        auto *self = static_cast<PropertyDefinition *>(ScriptStringInterop::GenericObject(gen));
        void *array = gen->GetArgObject(0);
        if (self)
            self->SetChoices(gen->GetEngine(), array);
    });
}

class ConfigProperty final : public ScriptView {
public:
    using ScriptView::ScriptView;
    Config::Property Property;
    bool IsValid() const { return ScriptView::IsValid() && Property.IsValid(); }
    int Read(PropertyInfo &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto result = Property.Read();
        if (!result)
            return result.Code();
        PropertyInfo value;
        value.Handle = result.Value().Handle;
        const int code = value.Definition.Decode(
            result.Value().Definition, ScriptExtensionState::SharedFromHost(&access.Context()));
        if (code != BML_OK)
            return code;
        value.CurrentValue.Value = result.Value().CurrentValue;
        out = std::move(value);
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Set(const ConfigValue &value) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Property.Set(value.Value).Code() : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SetDefault(const ConfigValue &value) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Property.SetDefault(value.Value).Code() : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SetComment(const std::string &value) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Property.SetComment(value).Code() : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SetEditor(uint32_t value) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Property.SetEditor(value).Code() : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SetChoices(const void *array) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        std::vector<std::string> values;
        const int code =
            ReadScriptStringArray(access.Context().GetScriptExtensionState(), array, values);
        return code == BML_OK ? Property.SetChoices(values).Code() : code;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    template <class T> T Get(T fallback) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Property.Get<T>(std::move(fallback)) : fallback;
    }
    std::string GetString(const std::string &fallback) const { return Get(fallback); }
    bool GetBoolean(bool fallback) const { return Get(fallback); }
    int GetInteger(int fallback) const try {
        return Get(fallback);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    float GetFloat(float fallback) const { return Get(fallback); }
    CKKEYBOARD GetKey(CKKEYBOARD fallback) const {
        return static_cast<CKKEYBOARD>(Get(uint32_t(fallback)));
    }
};

template <class NativeHandle, class ValueT>
class TypedConfigView : public ScriptView {
public:
    TypedConfigView(const std::shared_ptr<ScriptRuntimeScope> &scope, NativeHandle handle)
        : ScriptView(scope), Handle(std::move(handle)) {}

    bool IsValid() const { return ScriptView::IsValid() && Handle.IsValid(); }

    int ErrorCode() const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Handle.Status() : access.Code();
    }

    ValueT Get() const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Handle.Get() : Handle.Fallback();
    }

    int TryGet(ValueT &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto result = Handle.TryGet();
        if (!result)
            return result.Code();
        out = std::move(result.Value());
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }

    int Set(const ValueT &value) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Handle.Set(value).Code() : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }

    int SetDefault(const ValueT &value) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Handle.SetDefault(value).Code() : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }

    int SetComment(const std::string &comment) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Handle.SetComment(comment).Code() : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }

    int Read(PropertyInfo &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto result = Handle.Read();
        if (!result)
            return result.Code();
        PropertyInfo value;
        value.Handle = result.Value().Handle;
        const int code = value.Definition.Decode(
            result.Value().Definition, ScriptExtensionState::SharedFromHost(&access.Context()));
        if (code != BML_OK)
            return code;
        value.CurrentValue.Value = result.Value().CurrentValue;
        out = std::move(value);
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }

    mutable NativeHandle Handle;
};

using ScriptConfigBoolView = TypedConfigView<Config::Bool, bool>;
using ScriptConfigIntView = TypedConfigView<Config::Int, int32_t>;
using ScriptConfigFloatView = TypedConfigView<Config::Float, float>;
using ScriptConfigStringView = TypedConfigView<Config::String, std::string>;

class ScriptConfigKeyView final : public TypedConfigView<Config::Key, BML::Key> {
public:
    using TypedConfigView<Config::Key, BML::Key>::TypedConfigView;

    uint32_t GetKeyValue() const { return static_cast<uint32_t>(Get()); }
    int TryGetKeyValue(uint32_t &out) const {
        BML::Key value = BML::Key::None;
        const int code = TryGet(value);
        if (code == BML_OK)
            out = static_cast<uint32_t>(value);
        return code;
    }
    int SetKeyValue(uint32_t value) const { return Set(static_cast<BML::Key>(value)); }
    int SetDefaultKeyValue(uint32_t value) const {
        return SetDefault(static_cast<BML::Key>(value));
    }
};

class ScriptConfigChoiceView final : public TypedConfigView<Config::Choice, std::string> {
public:
    using TypedConfigView<Config::Choice, std::string>::TypedConfigView;

    int SetChoices(const void *array) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        std::vector<std::string> values;
        const int code =
            ReadScriptStringArray(access.Context().GetScriptExtensionState(), array, values);
        return code == BML_OK ? Handle.SetChoices(values).Code() : code;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

} // namespace

class ScriptConfigView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    int DeclareProperty(const PropertyDefinition &definition, ConfigProperty *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (const int admission = access.CheckMutatingAdmission(); admission != BML_OK)
            return admission;
        Config::PropertyDefinition native;
        const int code = definition.Encode(native, access.Context().GetScriptExtensionState());
        if (code != BML_OK)
            return code;
        auto value = std::make_unique<ConfigProperty>(access.Scope());
        auto result = NativeContext(access).Config().DeclareProperty(native);
        if (!result)
            return result.Code();
        value->Property = std::move(result.Value());
        out = value.release();
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int FindProperty(const std::string &category, const std::string &key,
                     ConfigProperty *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto value = std::make_unique<ConfigProperty>(access.Scope());
        auto result = NativeContext(access).Config().FindProperty(category, key);
        if (!result)
            return result.Code();
        value->Property = std::move(result.Value());
        out = value.release();
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int HasCategory(const std::string &category, bool &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? PublishResult(NativeContext(access).Config().HasCategory(category), out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int HasKey(const std::string &category, const std::string &key, bool &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? PublishResult(NativeContext(access).Config().HasKey(category, key), out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SetCategoryComment(const std::string &category, const std::string &comment) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? NativeContext(access).Config().SetCategoryComment(category, comment).Code()
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    ScriptConfigBoolView *Bool(const std::string &category, const std::string &key,
                               bool defaultValue, const std::string &comment) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return new (std::nothrow) ScriptConfigBoolView(Ticket.Scope.lock(), Config::Bool());
        return new (std::nothrow) ScriptConfigBoolView(
            access.Scope(), NativeContext(access).Config().Bool(category, key, defaultValue, comment));
    } catch (...) {
        return nullptr;
    }
    ScriptConfigIntView *Int(const std::string &category, const std::string &key,
                             int defaultValue, const std::string &comment) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return new (std::nothrow) ScriptConfigIntView(Ticket.Scope.lock(), Config::Int());
        return new (std::nothrow) ScriptConfigIntView(
            access.Scope(), NativeContext(access).Config().Int(category, key, defaultValue, comment));
    } catch (...) {
        return nullptr;
    }
    ScriptConfigFloatView *Float(const std::string &category, const std::string &key,
                                 float defaultValue, const std::string &comment) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return new (std::nothrow) ScriptConfigFloatView(Ticket.Scope.lock(), Config::Float());
        return new (std::nothrow) ScriptConfigFloatView(
            access.Scope(), NativeContext(access).Config().Float(category, key, defaultValue, comment));
    } catch (...) {
        return nullptr;
    }
    ScriptConfigKeyView *Key(const std::string &category, const std::string &key,
                             uint32_t defaultValue, const std::string &comment) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return new (std::nothrow) ScriptConfigKeyView(Ticket.Scope.lock(), Config::Key());
        return new (std::nothrow) ScriptConfigKeyView(
            access.Scope(),
            NativeContext(access).Config().Key(category, key, static_cast<BML::Key>(defaultValue),
                                               comment));
    } catch (...) {
        return nullptr;
    }
    ScriptConfigStringView *String(const std::string &category, const std::string &key,
                                   const std::string &defaultValue,
                                   const std::string &comment) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return new (std::nothrow) ScriptConfigStringView(Ticket.Scope.lock(), Config::String());
        return new (std::nothrow) ScriptConfigStringView(
            access.Scope(),
            NativeContext(access).Config().String(category, key, defaultValue, comment));
    } catch (...) {
        return nullptr;
    }
    ScriptConfigChoiceView *ChoiceWithList(const std::string &category, const std::string &key,
                                           const std::string &defaultValue, const void *array,
                                           const std::string &comment) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return new (std::nothrow) ScriptConfigChoiceView(Ticket.Scope.lock(), Config::Choice());
        std::vector<std::string> choices;
        if (array)
            (void)ReadScriptStringArray(access.Context().GetScriptExtensionState(), array, choices);
        return new (std::nothrow) ScriptConfigChoiceView(
            access.Scope(),
            NativeContext(access).Config().Choice(category, key, defaultValue,
                                                  std::span<const std::string>(choices), comment));
    } catch (...) {
        return nullptr;
    }
    ScriptConfigChoiceView *ChoiceNoList(const std::string &category, const std::string &key,
                                         const std::string &defaultValue,
                                         const std::string &comment) const {
        return ChoiceWithList(category, key, defaultValue, nullptr, comment);
    }
};

namespace {

ConfigProperty *EventProperty(const ScriptConfigEventView *event) {
    if (!event)
        return nullptr;
    ScriptRuntimeAccess access(event->PropertyScope());
    if (access.Code() != BML_OK || !event->PropertyHandle() || !access.Scope()->Config)
        return nullptr;
    ConfigProperty *out = nullptr;
    if (access.Scope()->Config->FindProperty(event->GetCategory(), event->GetKey(), out) != BML_OK)
        return nullptr;
    auto info = out->Property.Read();
    if (!info || info.Value().Handle != event->PropertyHandle()) {
        out->Release();
        return nullptr;
    }
    return out;
}

} // namespace

ScriptConfigView *AttachScriptConfigView(ScriptRuntimeScope &scope,
                                         const std::shared_ptr<ScriptRuntimeScope> &self) {
    return Bindings::AttachOwnedView(scope, self, &ScriptRuntimeScope::Config);
}

int RegisterScriptConfigTypes(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

    if (RegisterValueType<ConfigValue>(reg, "ConfigValue") < 0)
        return asERROR;
    if (RegisterValueType<PropertyDefinition>(reg, "ConfigPropertyDefinition") < 0)
        return asERROR;
    if (RegisterValueType<PropertyInfo>(reg, "ConfigPropertyInfo") < 0)
        return asERROR;

    BML_AS_REQUIRE(reg, engine->RegisterObjectType("Config", 0, asOBJ_REF), "class Config");
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("ConfigBool", 0, asOBJ_REF), "class ConfigBool");
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("ConfigInt", 0, asOBJ_REF), "class ConfigInt");
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("ConfigFloat", 0, asOBJ_REF), "class ConfigFloat");
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("ConfigKey", 0, asOBJ_REF), "class ConfigKey");
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("ConfigString", 0, asOBJ_REF), "class ConfigString");
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("ConfigChoice", 0, asOBJ_REF), "class ConfigChoice");
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("ConfigProperty", 0, asOBJ_REF), "class ConfigProperty");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript config types.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript config types.", asERROR);
}

int RegisterScriptConfigMembers(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

    if (RegisterValueMethods<ConfigValue>(reg, "ConfigValue") < 0)
        return asERROR;
    if (RegisterValueMethods<PropertyDefinition>(reg, "ConfigPropertyDefinition",
                                                 &ConstructPropertyDefinition) < 0)
        return asERROR;
    if (RegisterValueMethods<PropertyInfo>(reg, "ConfigPropertyInfo",
                                           &ConstructPropertyInfo) < 0)
        return asERROR;

    if (RegisterRefMethods<ScriptConfigView>(reg, "Config") < 0)
        return asERROR;
    if (RegisterRefMethods<ScriptConfigBoolView>(reg, "ConfigBool") < 0)
        return asERROR;
    if (RegisterRefMethods<ScriptConfigIntView>(reg, "ConfigInt") < 0)
        return asERROR;
    if (RegisterRefMethods<ScriptConfigFloatView>(reg, "ConfigFloat") < 0)
        return asERROR;
    if (RegisterRefMethods<ScriptConfigKeyView>(reg, "ConfigKey") < 0)
        return asERROR;
    if (RegisterRefMethods<ScriptConfigStringView>(reg, "ConfigString") < 0)
        return asERROR;
    if (RegisterRefMethods<ScriptConfigChoiceView>(reg, "ConfigChoice") < 0)
        return asERROR;
    if (RegisterRefMethods<ConfigProperty>(reg, "ConfigProperty") < 0)
        return asERROR;

    BML_AS_REQUIRE(
        reg,
        engine->RegisterObjectBehaviour(
            "ConfigValue", asBEHAVE_CONSTRUCT, "void f(const string &in value)",
            asFUNCTION((+[](asIScriptGeneric *gen) {
                ScriptStringInterop::InvokeGenericBinding("ConfigValue constructor", [&] {
                    bool ok = true;
                    ScriptStringInterop::GenericArg<const std::string &> arg(gen, 0, ok);
                    if (!ok)
                        throw std::invalid_argument("ConfigValue argument");
                    new (ScriptStringInterop::GenericObject(gen)) ConfigValue(arg.Get());
                });
            })),
            asCALL_GENERIC),
        "ConfigValue constructor(string)");
    BML_AS_REQUIRE(
        reg,
        engine->RegisterObjectBehaviour(
            "ConfigValue", asBEHAVE_CONSTRUCT, "void f(bool value)",
            asFUNCTION((+[](asIScriptGeneric *gen) {
                ScriptStringInterop::InvokeGenericBinding("ConfigValue constructor", [&] {
                    bool ok = true;
                    ScriptStringInterop::GenericArg<bool> arg(gen, 0, ok);
                    if (!ok)
                        throw std::invalid_argument("ConfigValue argument");
                    new (ScriptStringInterop::GenericObject(gen)) ConfigValue(arg.Get());
                });
            })),
            asCALL_GENERIC),
        "ConfigValue constructor(bool)");
    BML_AS_REQUIRE(
        reg,
        engine->RegisterObjectBehaviour(
            "ConfigValue", asBEHAVE_CONSTRUCT, "void f(int value)",
            asFUNCTION((+[](asIScriptGeneric *gen) {
                ScriptStringInterop::InvokeGenericBinding("ConfigValue constructor", [&] {
                    bool ok = true;
                    ScriptStringInterop::GenericArg<int> arg(gen, 0, ok);
                    if (!ok)
                        throw std::invalid_argument("ConfigValue argument");
                    new (ScriptStringInterop::GenericObject(gen)) ConfigValue(arg.Get());
                });
            })),
            asCALL_GENERIC),
        "ConfigValue constructor(int)");
    BML_AS_REQUIRE(
        reg,
        engine->RegisterObjectBehaviour(
            "ConfigValue", asBEHAVE_CONSTRUCT, "void f(float value)",
            asFUNCTION((+[](asIScriptGeneric *gen) {
                ScriptStringInterop::InvokeGenericBinding("ConfigValue constructor", [&] {
                    bool ok = true;
                    ScriptStringInterop::GenericArg<float> arg(gen, 0, ok);
                    if (!ok)
                        throw std::invalid_argument("ConfigValue argument");
                    new (ScriptStringInterop::GenericObject(gen)) ConfigValue(arg.Get());
                });
            })),
            asCALL_GENERIC),
        "ConfigValue constructor(float)");
    BML_AS_REQUIRE(
        reg,
        engine->RegisterObjectBehaviour(
            "ConfigValue", asBEHAVE_CONSTRUCT, "void f(CKKEYBOARD value)",
            asFUNCTION((+[](asIScriptGeneric *gen) {
                ScriptStringInterop::InvokeGenericBinding("ConfigValue constructor", [&] {
                    bool ok = true;
                    ScriptStringInterop::GenericArg<CKKEYBOARD> arg(gen, 0, ok);
                    if (!ok)
                        throw std::invalid_argument("ConfigValue argument");
                    new (ScriptStringInterop::GenericObject(gen)) ConfigValue(arg.Get());
                });
            })),
            asCALL_GENERIC),
        "ConfigValue constructor(CKKEYBOARD)");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigValue", "ConfigPropertyType get_Type() const",
                                                BML_AS_GENERIC_METHOD(&ConfigValue::Type),
                                                asCALL_GENERIC),
                   "ConfigValue::get_Type");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigValue", "int ReadString(string &out value) const",
                                                BML_AS_GENERIC_METHOD(&ConfigValue::ReadString),
                                                asCALL_GENERIC),
                   "ConfigValue::ReadString");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigValue", "int ReadBoolean(bool &out value) const",
                                                BML_AS_GENERIC_METHOD(&ConfigValue::ReadBoolean),
                                                asCALL_GENERIC),
                   "ConfigValue::ReadBoolean");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigValue", "int ReadInteger(int &out value) const",
                                                BML_AS_GENERIC_METHOD(&ConfigValue::ReadInteger),
                                                asCALL_GENERIC),
                   "ConfigValue::ReadInteger");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigValue", "int ReadFloat(float &out value) const",
                                                BML_AS_GENERIC_METHOD(&ConfigValue::ReadFloat),
                                                asCALL_GENERIC),
                   "ConfigValue::ReadFloat");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigValue", "int ReadKey(CKKEYBOARD &out value) const",
                                                BML_AS_GENERIC_METHOD(&ConfigValue::ReadKey),
                                                asCALL_GENERIC),
                   "ConfigValue::ReadKey");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "ConfigPropertyDefinition", "string get_Category() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<PropertyDefinition, std::string, &PropertyDefinition::Category>>(),
                       asCALL_GENERIC),
                   "ConfigPropertyDefinition::Category");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "ConfigPropertyDefinition", "void set_Category(const string &in)",
                       BML_AS_STRING_FIELD_SETTER(PropertyDefinition, Category), asCALL_GENERIC),
                   "ConfigPropertyDefinition::Category setter");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "ConfigPropertyDefinition", "string get_Key() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<PropertyDefinition, std::string, &PropertyDefinition::Key>>(),
                       asCALL_GENERIC),
                   "ConfigPropertyDefinition::Key");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "ConfigPropertyDefinition", "void set_Key(const string &in)",
                       BML_AS_STRING_FIELD_SETTER(PropertyDefinition, Key), asCALL_GENERIC),
                   "ConfigPropertyDefinition::Key setter");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "ConfigPropertyDefinition", "ConfigValue get_DefaultValue() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<PropertyDefinition, ConfigValue, &PropertyDefinition::DefaultValue>>(),
                       asCALL_GENERIC),
                   "ConfigPropertyDefinition::DefaultValue");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "ConfigPropertyDefinition", "void set_DefaultValue(const ConfigValue &in)",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &SetField<PropertyDefinition, ConfigValue, &PropertyDefinition::DefaultValue>>(),
                       asCALL_GENERIC),
                   "ConfigPropertyDefinition::DefaultValue setter");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "ConfigPropertyDefinition", "string get_Comment() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<PropertyDefinition, std::string, &PropertyDefinition::Comment>>(),
                       asCALL_GENERIC),
                   "ConfigPropertyDefinition::Comment");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "ConfigPropertyDefinition", "void set_Comment(const string &in)",
                       BML_AS_STRING_FIELD_SETTER(PropertyDefinition, Comment), asCALL_GENERIC),
                   "ConfigPropertyDefinition::Comment setter");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "ConfigPropertyDefinition", "ConfigPropertyEditor get_Editor() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<PropertyDefinition, uint32_t, &PropertyDefinition::Editor>>(),
                       asCALL_GENERIC),
                   "ConfigPropertyDefinition::Editor");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "ConfigPropertyDefinition", "void set_Editor(ConfigPropertyEditor)",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &SetScalar<PropertyDefinition, uint32_t, &PropertyDefinition::Editor>>(),
                       asCALL_GENERIC),
                   "ConfigPropertyDefinition::Editor setter");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "ConfigPropertyDefinition", "array<string>@ get_Choices() const",
                       BML_AS_GENERIC_METHOD(&PropertyDefinition::GetChoices), asCALL_GENERIC),
                   "ConfigPropertyDefinition::Choices");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "ConfigPropertyDefinition", "void set_Choices(array<string>@+ value)",
                       asFUNCTION(SetPropertyDefinitionChoices), asCALL_GENERIC),
                   "ConfigPropertyDefinition::Choices setter");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "ConfigPropertyInfo", "uint64 get_Handle() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<PropertyInfo, uint64_t, &PropertyInfo::Handle>>(),
                       asCALL_GENERIC),
                   "ConfigPropertyInfo::Handle");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "ConfigPropertyInfo", "ConfigPropertyDefinition get_Definition() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<PropertyInfo, PropertyDefinition, &PropertyInfo::Definition>>(),
                       asCALL_GENERIC),
                   "ConfigPropertyInfo::Definition");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "ConfigPropertyInfo", "ConfigValue get_CurrentValue() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<PropertyInfo, ConfigValue, &PropertyInfo::CurrentValue>>(),
                       asCALL_GENERIC),
                   "ConfigPropertyInfo::CurrentValue");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("Config", "bool IsValid() const",
                                                BML_AS_GENERIC_METHOD(&ScriptConfigView::IsValid),
                                                asCALL_GENERIC),
                   "Config::IsValid");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Config",
                       "int DeclareProperty(const ConfigPropertyDefinition &in definition, "
                       "ConfigProperty@ &out property) const",
                       BML_AS_GENERIC_METHOD(&ScriptConfigView::DeclareProperty), asCALL_GENERIC),
                   "Config::DeclareProperty");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Config",
                       "int FindProperty(const string &in category, const string &in key, "
                       "ConfigProperty@ &out property) const",
                       BML_AS_GENERIC_METHOD(&ScriptConfigView::FindProperty), asCALL_GENERIC),
                   "Config::FindProperty");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Config", "int HasCategory(const string &in category, bool &out exists) const",
                       BML_AS_GENERIC_METHOD(&ScriptConfigView::HasCategory), asCALL_GENERIC),
                   "Config::HasCategory");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Config",
                       "int HasKey(const string &in category, const string &in key, bool &out exists) const",
                       BML_AS_GENERIC_METHOD(&ScriptConfigView::HasKey), asCALL_GENERIC),
                   "Config::HasKey");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Config",
                       "int SetCategoryComment(const string &in category, const string &in comment) const",
                       BML_AS_GENERIC_METHOD(&ScriptConfigView::SetCategoryComment), asCALL_GENERIC),
                   "Config::SetCategoryComment");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Config",
                       "ConfigBool@ Bool(const string &in category, const string &in key, "
                       "bool defaultValue = false, const string &in comment = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptConfigView::Bool), asCALL_GENERIC),
                   "Config::Bool");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Config",
                       "ConfigInt@ Int(const string &in category, const string &in key, "
                       "int defaultValue = 0, const string &in comment = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptConfigView::Int), asCALL_GENERIC),
                   "Config::Int");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Config",
                       "ConfigFloat@ Float(const string &in category, const string &in key, "
                       "float defaultValue = 0.0f, const string &in comment = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptConfigView::Float), asCALL_GENERIC),
                   "Config::Float");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Config",
                       "ConfigKey@ Key(const string &in category, const string &in key, "
                       "Key defaultValue = Key::None, const string &in comment = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptConfigView::Key), asCALL_GENERIC),
                   "Config::Key");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Config",
                       "ConfigString@ String(const string &in category, const string &in key, "
                       "const string &in defaultValue = \"\", const string &in comment = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptConfigView::String), asCALL_GENERIC),
                   "Config::String");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Config",
                       "ConfigChoice@ Choice(const string &in category, const string &in key, "
                       "const string &in defaultValue, const array<string> &in choices, "
                       "const string &in comment = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptConfigView::ChoiceWithList), asCALL_GENERIC),
                   "Config::Choice(choices)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Config",
                       "ConfigChoice@ Choice(const string &in category, const string &in key, "
                       "const string &in defaultValue = \"\", const string &in comment = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptConfigView::ChoiceNoList), asCALL_GENERIC),
                   "Config::Choice");

#define BML_AS_REGISTER_TYPED_CONFIG(ScriptName, CppClass, ValDecl)                                \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod(ScriptName, "bool IsValid() const",           \
                   BML_AS_GENERIC_METHOD(&CppClass::IsValid), asCALL_GENERIC),                     \
                   ScriptName "::IsValid");                                                        \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod(ScriptName, "int get_ErrorCode() const",      \
                   BML_AS_GENERIC_METHOD(&CppClass::ErrorCode), asCALL_GENERIC),                   \
                   ScriptName "::ErrorCode");                                                      \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod(ScriptName, ValDecl " Get() const",           \
                   BML_AS_GENERIC_METHOD(&CppClass::Get), asCALL_GENERIC),                         \
                   ScriptName "::Get");                                                            \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod(ScriptName, "int TryGet(" ValDecl " &out value) const", \
                   BML_AS_GENERIC_METHOD(&CppClass::TryGet), asCALL_GENERIC),                      \
                   ScriptName "::TryGet");                                                         \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod(ScriptName, "int Set(" ValDecl " value) const", \
                   BML_AS_GENERIC_METHOD(&CppClass::Set), asCALL_GENERIC),                         \
                   ScriptName "::Set");                                                            \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod(ScriptName, "int SetDefault(" ValDecl " value) const", \
                   BML_AS_GENERIC_METHOD(&CppClass::SetDefault), asCALL_GENERIC),                  \
                   ScriptName "::SetDefault");                                                     \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod(ScriptName, "int SetComment(const string &in comment) const", \
                   BML_AS_GENERIC_METHOD(&CppClass::SetComment), asCALL_GENERIC),                  \
                   ScriptName "::SetComment");                                                     \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod(ScriptName, "int Read(ConfigPropertyInfo &out info) const", \
                   BML_AS_GENERIC_METHOD(&CppClass::Read), asCALL_GENERIC),                        \
                   ScriptName "::Read")

    BML_AS_REGISTER_TYPED_CONFIG("ConfigBool", ScriptConfigBoolView, "bool");
    BML_AS_REGISTER_TYPED_CONFIG("ConfigInt", ScriptConfigIntView, "int");
    BML_AS_REGISTER_TYPED_CONFIG("ConfigFloat", ScriptConfigFloatView, "float");
#undef BML_AS_REGISTER_TYPED_CONFIG

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigKey", "bool IsValid() const",
                                                BML_AS_GENERIC_METHOD(&ScriptConfigKeyView::IsValid),
                                                asCALL_GENERIC),
                   "ConfigKey::IsValid");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigKey", "int get_ErrorCode() const",
                                                BML_AS_GENERIC_METHOD(&ScriptConfigKeyView::ErrorCode),
                                                asCALL_GENERIC),
                   "ConfigKey::ErrorCode");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigKey", "Key Get() const",
                                                BML_AS_GENERIC_METHOD(&ScriptConfigKeyView::GetKeyValue),
                                                asCALL_GENERIC),
                   "ConfigKey::Get");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigKey", "int TryGet(Key &out value) const",
                                                BML_AS_GENERIC_METHOD(&ScriptConfigKeyView::TryGetKeyValue),
                                                asCALL_GENERIC),
                   "ConfigKey::TryGet");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigKey", "int Set(Key value) const",
                                                BML_AS_GENERIC_METHOD(&ScriptConfigKeyView::SetKeyValue),
                                                asCALL_GENERIC),
                   "ConfigKey::Set");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigKey", "int SetDefault(Key value) const",
                                                BML_AS_GENERIC_METHOD(&ScriptConfigKeyView::SetDefaultKeyValue),
                                                asCALL_GENERIC),
                   "ConfigKey::SetDefault");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigKey", "int SetComment(const string &in comment) const",
                                                BML_AS_GENERIC_METHOD(&ScriptConfigKeyView::SetComment),
                                                asCALL_GENERIC),
                   "ConfigKey::SetComment");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigKey", "int Read(ConfigPropertyInfo &out info) const",
                                                BML_AS_GENERIC_METHOD(&ScriptConfigKeyView::Read),
                                                asCALL_GENERIC),
                   "ConfigKey::Read");

#define BML_AS_REGISTER_TEXT_CONFIG(ScriptName, CppClass)                                          \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod(ScriptName, "bool IsValid() const",           \
                   BML_AS_GENERIC_METHOD(&CppClass::IsValid), asCALL_GENERIC),                     \
                   ScriptName "::IsValid");                                                        \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod(ScriptName, "int get_ErrorCode() const",      \
                   BML_AS_GENERIC_METHOD(&CppClass::ErrorCode), asCALL_GENERIC),                   \
                   ScriptName "::ErrorCode");                                                      \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod(ScriptName, "string Get() const",             \
                   BML_AS_GENERIC_METHOD(&CppClass::Get), asCALL_GENERIC),                         \
                   ScriptName "::Get");                                                            \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod(ScriptName, "int TryGet(string &out value) const", \
                   BML_AS_GENERIC_METHOD(&CppClass::TryGet), asCALL_GENERIC),                      \
                   ScriptName "::TryGet");                                                         \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod(ScriptName, "int Set(const string &in value) const", \
                   BML_AS_GENERIC_METHOD(&CppClass::Set), asCALL_GENERIC),                         \
                   ScriptName "::Set");                                                            \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod(ScriptName, "int SetDefault(const string &in value) const", \
                   BML_AS_GENERIC_METHOD(&CppClass::SetDefault), asCALL_GENERIC),                  \
                   ScriptName "::SetDefault");                                                     \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod(ScriptName, "int SetComment(const string &in comment) const", \
                   BML_AS_GENERIC_METHOD(&CppClass::SetComment), asCALL_GENERIC),                  \
                   ScriptName "::SetComment");                                                     \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod(ScriptName, "int Read(ConfigPropertyInfo &out info) const", \
                   BML_AS_GENERIC_METHOD(&CppClass::Read), asCALL_GENERIC),                        \
                   ScriptName "::Read")

    BML_AS_REGISTER_TEXT_CONFIG("ConfigString", ScriptConfigStringView);
    BML_AS_REGISTER_TEXT_CONFIG("ConfigChoice", ScriptConfigChoiceView);
#undef BML_AS_REGISTER_TEXT_CONFIG

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "ConfigChoice", "int SetChoices(const array<string> &in choices) const",
                       BML_AS_GENERIC_METHOD(&ScriptConfigChoiceView::SetChoices), asCALL_GENERIC),
                   "ConfigChoice::SetChoices");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigProperty", "bool IsValid() const",
                                                BML_AS_GENERIC_METHOD(&ConfigProperty::IsValid),
                                                asCALL_GENERIC),
                   "ConfigProperty::IsValid");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigProperty", "int Read(ConfigPropertyInfo &out info) const",
                                                BML_AS_GENERIC_METHOD(&ConfigProperty::Read),
                                                asCALL_GENERIC),
                   "ConfigProperty::Read");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigProperty", "int Set(const ConfigValue &in value) const",
                                                BML_AS_GENERIC_METHOD(&ConfigProperty::Set),
                                                asCALL_GENERIC),
                   "ConfigProperty::Set");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigProperty", "int SetDefault(const ConfigValue &in value) const",
                                                BML_AS_GENERIC_METHOD(&ConfigProperty::SetDefault),
                                                asCALL_GENERIC),
                   "ConfigProperty::SetDefault");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigProperty", "int SetComment(const string &in comment) const",
                                                BML_AS_GENERIC_METHOD(&ConfigProperty::SetComment),
                                                asCALL_GENERIC),
                   "ConfigProperty::SetComment");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigProperty", "int SetEditor(ConfigPropertyEditor editor) const",
                                                BML_AS_GENERIC_METHOD(&ConfigProperty::SetEditor),
                                                asCALL_GENERIC),
                   "ConfigProperty::SetEditor");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigProperty", "int SetChoices(const array<string> &in choices) const",
                                                BML_AS_GENERIC_METHOD(&ConfigProperty::SetChoices),
                                                asCALL_GENERIC),
                   "ConfigProperty::SetChoices");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigProperty", "string GetString(const string &in fallback = \"\") const",
                                                BML_AS_GENERIC_METHOD(&ConfigProperty::GetString),
                                                asCALL_GENERIC),
                   "ConfigProperty::GetString");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigProperty", "bool GetBoolean(bool fallback = false) const",
                                                BML_AS_GENERIC_METHOD(&ConfigProperty::GetBoolean),
                                                asCALL_GENERIC),
                   "ConfigProperty::GetBoolean");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigProperty", "int GetInteger(int fallback = 0) const",
                                                BML_AS_GENERIC_METHOD(&ConfigProperty::GetInteger),
                                                asCALL_GENERIC),
                   "ConfigProperty::GetInteger");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigProperty", "float GetFloat(float fallback = 0.0f) const",
                                                BML_AS_GENERIC_METHOD(&ConfigProperty::GetFloat),
                                                asCALL_GENERIC),
                   "ConfigProperty::GetFloat");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigProperty", "CKKEYBOARD GetKey(CKKEYBOARD fallback = 0) const",
                                                BML_AS_GENERIC_METHOD(&ConfigProperty::GetKey),
                                                asCALL_GENERIC),
                   "ConfigProperty::GetKey");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigEvent", "ConfigProperty@ BorrowProperty() const",
                                                BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&EventProperty),
                                                asCALL_GENERIC),
                   "ConfigEvent::BorrowProperty");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript config members.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript config members.", asERROR);
}

} // namespace BML
