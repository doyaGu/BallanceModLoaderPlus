#include "ScriptStringInterop.h"
#include "ScriptRuntimeScope.h"

#include <algorithm>
#include <new>
#include <variant>
#include <cmath>

#include "Api/ConfigApi.h"
#include "Api/ModApi.h"
#include "BML/Config.hpp"
#include "BML/DataShare.hpp"
#include "BML/Input.hpp"
#include "BML/Command.hpp"
#include "BML/Gameplay.hpp"
#include "BML/HUD.hpp"
#include "BML/Log.hpp"
#include "BML/Menu.hpp"
#include "BML/Mods.hpp"
#include "BML/Resources.hpp"
#include "BML/Engine.hpp"
#include "BML/Scene.hpp"
#include "BML/Speedrun.hpp"
#include "BML/Time.hpp"
#include "BML/Gameplay.h"
#include "BML/Scene.h"
#include "BML/Time.h"
#include "BML/Speedrun.h"
#include "BML/UI.h"
#include "Api/GameplayRegistrationApi.h"
#include "Api/BuiltinCapabilities.h"
#include "ScriptDataShareService.h"
#include "ScriptEventService.h"
#include "ScriptMod.h"
#include "ScriptModRuntime.h"
#include "StringUtils.h"

// CK headers define GetObject as a Win32 alias.
#undef GetObject

namespace BML {
namespace {
asIScriptEngine *g_Engine = nullptr;
const CKAngelScriptAdapter::Api *g_Api = nullptr;
std::string g_Error;

bool Check(int code, const char *declaration, const char **error) {
    if (code >= 0)
        return true;
    g_Error = std::string("Script author declaration failed: ") + declaration + " (" +
              std::to_string(code) + ")";
    if (error)
        *error = g_Error.c_str();
    return false;
}

BML::Context Native(const ScriptRuntimeAccess &access) {
    return Mod::Detail::ContextAccess::Make(access.Handle());
}

template <class T> int Publish(Result<T> result, T &out) {
    if (!result)
        return result.Code();
    out = std::move(result.Value());
    return BML_OK;
}

class ScriptView {
public:
    explicit ScriptView(const std::shared_ptr<ScriptRuntimeScope> &scope) : Ticket(scope) {}
    void AddRef() {
        ++m_References;
    }
    void Release() {
        if (!--m_References)
            delete this;
    }
    bool IsValid() const {
        return ScriptRuntimeAccess(Ticket).Code() == BML_OK;
    }
    virtual ~ScriptView() = default;
    ScriptControlTicket Ticket;

private:
    unsigned m_References = 1;
};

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
    int ReadBoolean(bool &out) const try { return Read(out); } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadInteger(int &out) const try { return Read(out); } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadFloat(float &out) const try { return Read(out); } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadKey(CKKEYBOARD &out) const try {
        uint32_t value = 0;
        int code = Read(value);
        if (code == BML_OK)
            out = static_cast<CKKEYBOARD>(value);
        return code;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

int ReadStrings(const void *array, std::vector<std::string> &out) try {
    out.clear();
    if (!array)
        return BML_OK;
    if (!g_Api || !CKAngelScriptAdapter::IsArrayOf(*g_Api, array, "string", ""))
        return BML_ERROR_TYPE_MISMATCH;
    CKDWORD count = 0;
    if (g_Api->ArrayGetSize(const_cast<void *>(array), &count) != CKAS_OK)
        return BML_ERROR_FAIL;
    out.reserve(count);
    for (CKDWORD i = 0; i < count; ++i) {
        const void *address = nullptr;
        if (g_Api->ArrayGetConstElementAddress(array, i, &address) != CKAS_OK || !address)
            return BML_ERROR_FAIL;
        std::string value;
        if (!ScriptStringInterop::ReadStringObject(g_Engine, address, value))
            return BML_ERROR_TYPE_MISMATCH;
        out.push_back(std::move(value));
    }
    return BML_OK;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}

struct PropertyDefinition {
    std::string Category, Key;
    ConfigValue DefaultValue;
    std::string Comment;
    uint32_t Editor = BML_CONFIG_EDITOR_DEFAULT;
    void *Choices = nullptr;
    PropertyDefinition() {
        if (g_Api && g_Api->CreateArrayByType && g_Engine &&
            g_Api->CreateArrayByType(g_Engine->GetTypeInfoByDecl("array<string>"), 0, &Choices) !=
                CKAS_OK)
            throw std::bad_alloc();
    }
    ~PropertyDefinition() {
        if (Choices && g_Api)
            g_Api->ArrayRelease(Choices);
    }
    PropertyDefinition(const PropertyDefinition &other)
        : Category(other.Category), Key(other.Key), DefaultValue(other.DefaultValue),
          Comment(other.Comment), Editor(other.Editor), Choices(other.Choices) {
        if (Choices)
            g_Api->ArrayAddRef(Choices);
    }
    PropertyDefinition &operator=(const PropertyDefinition &other) {
        if (this != &other) {
            PropertyDefinition copy(other);
            std::swap(Category, copy.Category);
            std::swap(Key, copy.Key);
            std::swap(DefaultValue, copy.DefaultValue);
            std::swap(Comment, copy.Comment);
            std::swap(Editor, copy.Editor);
            std::swap(Choices, copy.Choices);
        }
        return *this;
    }
    void *GetChoices() const {
        if (Choices)
            g_Api->ArrayAddRef(Choices);
        return Choices;
    }
    void SetChoices(void *array) {
        if (array)
            g_Api->ArrayAddRef(array);
        if (Choices)
            g_Api->ArrayRelease(Choices);
        Choices = array;
    }
    int Encode(Config::PropertyDefinition &out) const try {
        out = {Category, Key, DefaultValue.Value, Comment, Editor, {}};
        return ReadStrings(Choices, out.Choices);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Decode(const Config::PropertyDefinition &value) try {
        Category = value.Category;
        Key = value.Key;
        DefaultValue.Value = value.DefaultValue;
        Comment = value.Comment;
        Editor = value.Editor;
        if (!Choices || !g_Api)
            return BML_ERROR_UNAVAILABLE;
        if (g_Api->ArrayClear(Choices) != CKAS_OK)
            return BML_ERROR_FAIL;
        for (const auto &choice : value.Choices) {
            ScriptStringInterop::ScriptStringObject text(g_Engine, choice);
            if (!text.Get() || g_Api->ArrayInsertLast(Choices, text.Get()) != CKAS_OK)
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
};

class ConfigProperty final : public ScriptView {
public:
    using ScriptView::ScriptView;
    Config::Property Property;
    bool IsValid() const {
        return ScriptView::IsValid() && Property.IsValid();
    }
    int Read(PropertyInfo &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto result = Property.Read();
        if (!result)
            return result.Code();
        PropertyInfo value;
        value.Handle = result.Value().Handle;
        int code = value.Definition.Decode(result.Value().Definition);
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
        int code = ReadStrings(array, values);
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
    std::string GetString(const std::string &fallback) const {
        return Get(fallback);
    }
    bool GetBoolean(bool fallback) const {
        return Get(fallback);
    }
    int GetInteger(int fallback) const try {
        return Get(fallback);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    float GetFloat(float fallback) const {
        return Get(fallback);
    }
    CKKEYBOARD GetKey(CKKEYBOARD fallback) const {
        return static_cast<CKKEYBOARD>(Get(uint32_t(fallback)));
    }
};

class ModRef final : public ScriptView {
public:
    using ScriptView::ScriptView;
    Mod::View Mod;
    int Read(Mod::Info &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Publish(Mod.Read(), out) : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    bool IsValid() const {
        Mod::Info info;
        return Read(info) == BML_OK;
    }
    int CheckDependencies(bool &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto result = Mod.Read();
        if (!result)
            return result.Code();
        auto *record = access.Context().GetModLoader().ResolveModHandle(result.Value().Handle);
        if (!record)
            return BML_ERROR_INVALID_HANDLE;
        out = access.Context().GetModLoader().CheckDependencies(record) != 0;
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

template <class T, const char *OutOfBoundsMessage>
class ScriptSnapshotList final {
public:
    explicit ScriptSnapshotList(std::vector<T> items) : m_Items(std::move(items)) {}
    void AddRef() { ++m_References; }
    void Release() {
        if (!--m_References)
            delete this;
    }
    uint32_t Length() const { return static_cast<uint32_t>(m_Items.size()); }
    bool IsEmpty() const { return m_Items.empty(); }
    int Get(uint32_t index, T &out) const try {
        if (index >= m_Items.size())
            return BML_ERROR_NOT_FOUND;
        out = m_Items[index];
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    T OpIndex(uint32_t index) const {
        if (index >= m_Items.size()) {
            ScriptStringInterop::RaiseActiveException(OutOfBoundsMessage);
            return {};
        }
        return m_Items[index];
    }

private:
    unsigned m_References = 1;
    std::vector<T> m_Items;
};

inline constexpr char kModListOutOfBoundsMessage[] = "ModList index out of bounds.";
inline constexpr char kCommandListOutOfBoundsMessage[] = "CommandList index out of bounds.";
using ScriptModList = ScriptSnapshotList<Mod::Info, kModListOutOfBoundsMessage>;
using ScriptCommandList = ScriptSnapshotList<CommandInfo, kCommandListOutOfBoundsMessage>;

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
        int code = value.Definition.Decode(result.Value().Definition);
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
        int code = ReadStrings(array, values);
        return code == BML_OK ? Handle.SetChoices(values).Code() : code;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

class KeyboardState {
public:
    std::shared_ptr<const Api::InputApi::Keyboard> Value;
    void AddRef() {
        ++m_References;
    }
    void Release() {
        if (!--m_References)
            delete this;
    }
    bool IsValid() const {
        return Value != nullptr;
    }
    bool Attached() const {
        return Value && Value->Attached;
    }
    bool RepetitionEnabled() const {
        return Value && Value->Repetition;
    }
    uint32_t KeyCount() const {
        return Value ? uint32_t(Value->Keys.size()) : 0;
    }
    uint32_t EventCount() const {
        return Value ? uint32_t(Value->Events.size()) : 0;
    }
    int ReadKey(uint32_t key, BML_InputKeyState &out) const try {
        if (!Value)
            return BML_ERROR_INVALID_HANDLE;
        if (key >= Value->Keys.size())
            return BML_ERROR_INVALID_PARAMETER;
        out = Value->Keys[key];
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadEvent(uint32_t index, BML_InputKeyEvent &out) const try {
        if (!Value)
            return BML_ERROR_INVALID_HANDLE;
        if (index >= Value->Events.size())
            return BML_ERROR_NOT_FOUND;
        out = Value->Events[index];
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    bool IsKeyDown(uint32_t key) const {
        return Value && key < 256 && Value->Keys[key].Down;
    }
    bool IsKeyUp(uint32_t key) const {
        return !Value || key >= 256 || Value->Keys[key].Up;
    }
    bool IsKeyPressed(uint32_t key) const {
        return Value && key < 256 && Value->Keys[key].Pressed;
    }
    bool IsKeyReleased(uint32_t key) const {
        return Value && key < 256 && Value->Keys[key].Released;
    }
    bool IsKeyToggled(uint32_t key) const {
        return Value && key < 256 && Value->Keys[key].Toggled;
    }

private:
    unsigned m_References = 1;
};

class InputBlock final {
public:
    explicit InputBlock(const std::shared_ptr<ScriptRuntimeScope> &scope)
        : Control(std::make_shared<ScriptControlTicket>(scope)) {}
    void AddRef() {
        ++m_References;
    }
    void Release() {
        if (!--m_References)
            delete this;
    }

private:
    unsigned m_References = 1;

public:
    BML_InputBlockHandle Handle = 0;
    std::shared_ptr<ScriptControlTicket> Control;
    bool IsValid() const {
        return Control && !Control->Terminal && ScriptRuntimeAccess(*Control).Code() == BML_OK;
    }
    int ReleaseBlock() try {
        ScriptRuntimeAccess access(*Control, true);
        if (access.Code() != BML_OK || Control->Terminal)
            return access.Code();
        int code = access.Context().GetInputApi().ReleaseBlock(
            access.Context(), access.Owner().Registration(), Handle);
        if (code == BML_OK) {
            Control->Terminal = true;
            auto &blocks = access.Scope()->Blocks;
            blocks.erase(std::remove_if(blocks.begin(), blocks.end(),
                                        [&](const auto &entry) { return entry.first == Handle; }),
                         blocks.end());
        }
        return code;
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
        if (access.Code() != BML_OK)
            return access.Code();
        if (!access.Scope()->Accepting)
            return BML_ERROR_FROZEN;
        Config::PropertyDefinition native;
        int code = definition.Encode(native);
        if (code != BML_OK)
            return code;
        auto value = std::make_unique<ConfigProperty>(access.Scope());
        auto result = Native(access).Config().DeclareProperty(native);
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
        auto result = Native(access).Config().FindProperty(category, key);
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
        return access.Code() == BML_OK ? Publish(Native(access).Config().HasCategory(category), out)
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int HasKey(const std::string &category, const std::string &key, bool &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Publish(Native(access).Config().HasKey(category, key), out)
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SetCategoryComment(const std::string &category, const std::string &comment) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? Native(access).Config().SetCategoryComment(category, comment).Code()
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
            return new (std::nothrow) ScriptConfigBoolView(
                Ticket.Scope.lock(), Config::Bool());
        return new (std::nothrow) ScriptConfigBoolView(
            access.Scope(), Native(access).Config().Bool(category, key, defaultValue, comment));
    } catch (...) {
        return nullptr;
    }
    ScriptConfigIntView *Int(const std::string &category, const std::string &key,
                             int defaultValue, const std::string &comment) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return new (std::nothrow) ScriptConfigIntView(
                Ticket.Scope.lock(), Config::Int());
        return new (std::nothrow) ScriptConfigIntView(
            access.Scope(), Native(access).Config().Int(category, key, defaultValue, comment));
    } catch (...) {
        return nullptr;
    }
    ScriptConfigFloatView *Float(const std::string &category, const std::string &key,
                                 float defaultValue, const std::string &comment) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return new (std::nothrow) ScriptConfigFloatView(
                Ticket.Scope.lock(), Config::Float());
        return new (std::nothrow) ScriptConfigFloatView(
            access.Scope(), Native(access).Config().Float(category, key, defaultValue, comment));
    } catch (...) {
        return nullptr;
    }
    ScriptConfigKeyView *Key(const std::string &category, const std::string &key,
                             uint32_t defaultValue, const std::string &comment) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return new (std::nothrow) ScriptConfigKeyView(
                Ticket.Scope.lock(), Config::Key());
        return new (std::nothrow) ScriptConfigKeyView(
            access.Scope(),
            Native(access).Config().Key(category, key, static_cast<BML::Key>(defaultValue),
                                        comment));
    } catch (...) {
        return nullptr;
    }
    ScriptConfigStringView *String(const std::string &category, const std::string &key,
                                   const std::string &defaultValue,
                                   const std::string &comment) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return new (std::nothrow) ScriptConfigStringView(
                Ticket.Scope.lock(), Config::String());
        return new (std::nothrow) ScriptConfigStringView(
            access.Scope(),
            Native(access).Config().String(category, key, defaultValue, comment));
    } catch (...) {
        return nullptr;
    }
    ScriptConfigChoiceView *ChoiceWithList(const std::string &category, const std::string &key,
                                           const std::string &defaultValue, const void *array,
                                           const std::string &comment) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return new (std::nothrow) ScriptConfigChoiceView(
                Ticket.Scope.lock(), Config::Choice());
        std::vector<std::string> choices;
        if (array)
            (void)ReadStrings(array, choices);
        return new (std::nothrow) ScriptConfigChoiceView(
            access.Scope(),
            Native(access).Config().Choice(category, key, defaultValue,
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

class ScriptInputView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    int ReadKeyboard(KeyboardState *&out, uint32_t flags) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto value = std::make_unique<KeyboardState>();
        int code =
            access.Context().GetInputApi().ShareKeyboard(access.Context(), flags, value->Value);
        if (code == BML_OK)
            out = value.release();
        return code;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadMouse(BML_InputMouseState &out, uint32_t flags) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? Publish(Native(access).Input().Mouse(static_cast<Input::ReadFlags>(flags)),
                             out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadJoystick(uint32_t index, BML_InputJoystickState &out, uint32_t flags) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? Publish(Native(access).Input().Joystick(index,
                                                             static_cast<Input::ReadFlags>(flags)),
                             out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int GetKeyName(uint32_t key, std::string &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? Publish(Native(access).Input().KeyName(static_cast<Key>(key)), out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int GetKeyFromName(const std::string &name, uint32_t &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto result = Native(access).Input().KeyFromName(name);
        if (!result)
            return result.Code();
        out = static_cast<uint32_t>(result.Value());
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int EnableKeyboardRepetition(bool enabled) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? Native(access).Input().EnableKeyboardRepetition(enabled).Code()
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int AcquireBlock(uint32_t mask, InputBlock *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!access.Scope()->Accepting)
            return BML_ERROR_FROZEN;
        auto value = std::make_unique<InputBlock>(access.Scope());
        auto &blocks = access.Scope()->Blocks;
        blocks.reserve(blocks.size() + 1);
        int code = access.Context().GetInputApi().AcquireBlock(
            access.Context(), access.Owner().Registration(), mask, &value->Handle);
        if (code == BML_OK) {
            blocks.emplace_back(value->Handle, value->Control);
            out = value.release();
        }
        return code;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int BlockCount(uint32_t device, uint32_t &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? Publish(Native(access).Input().BlockCount(static_cast<InputDevice>(device)),
                             out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    bool IsKeyDown(uint32_t key, uint32_t flags) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK &&
               Native(access).Input().IsKeyDown(static_cast<BML::Key>(key),
                                                static_cast<Input::ReadFlags>(flags));
    }
    bool IsKeyUp(uint32_t key, uint32_t flags) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() != BML_OK ||
               Native(access).Input().IsKeyUp(static_cast<BML::Key>(key),
                                              static_cast<Input::ReadFlags>(flags));
    }
    bool IsKeyPressed(uint32_t key, uint32_t flags) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK &&
               Native(access).Input().IsKeyPressed(static_cast<BML::Key>(key),
                                                   static_cast<Input::ReadFlags>(flags));
    }
    bool IsKeyReleased(uint32_t key, uint32_t flags) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK &&
               Native(access).Input().IsKeyReleased(static_cast<BML::Key>(key),
                                                    static_cast<Input::ReadFlags>(flags));
    }
    bool IsKeyToggled(uint32_t key, uint32_t flags) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK &&
               Native(access).Input().IsKeyToggled(static_cast<BML::Key>(key),
                                                   static_cast<Input::ReadFlags>(flags));
    }
    int SetPaused(bool enabled) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).Input().SetPaused(enabled).Code()
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadCursor(BML_InputCursorState &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Publish(Native(access).Input().Cursor(), out)
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ShowCursor(bool enabled) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).Input().ShowCursor(enabled).Code()
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SetSystemCursor(uint32_t shape) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? Native(access).Input().SetSystemCursor(static_cast<CursorShape>(shape)).Code()
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

class ScriptTimersView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    int RegisterWithSignature(const ScriptTimerDefinition &definition, asIScriptFunction *callback,
                              bool returnsBool, ScriptTimerRef *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        return access.Owner().TimersForAuthoring().Register(definition, callback, returnsBool, out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RegisterOnce(const ScriptTimerDefinition &definition, asIScriptFunction *callback,
                     ScriptTimerRef *&out) const {
        return RegisterWithSignature(definition, callback, false, out);
    }
    int RegisterOnceNoHandle(const ScriptTimerDefinition &definition,
                             asIScriptFunction *callback) const {
        ScriptTimerRef *out = nullptr;
        const int code = RegisterOnce(definition, callback, out);
        if (out)
            out->Release();
        return code;
    }
    int RegisterLoop(const ScriptTimerDefinition &definition, asIScriptFunction *callback,
                     ScriptTimerRef *&out) const {
        return RegisterWithSignature(definition, callback, true, out);
    }
    int RegisterLoopNoHandle(const ScriptTimerDefinition &definition,
                             asIScriptFunction *callback) const {
        ScriptTimerRef *out = nullptr;
        const int code = RegisterLoop(definition, callback, out);
        if (out)
            out->Release();
        return code;
    }
    int Set(double ms, uint64_t ticks, bool tick, bool interval, asIScriptFunction *callback,
            ScriptTimerRef *&out, const std::string &name) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        ScriptTimerDefinition definition;
        definition.Name = name;
        definition.Type = interval ? BML_TIMER_INTERVAL : BML_TIMER_ONCE;
        definition.TimeBase = tick ? BML_TIMER_TIMEBASE_TICK : BML_TIMER_TIMEBASE_TIME;
        definition.DelayMs = ms;
        definition.DelayTicks = ticks;
        return access.Owner().TimersForAuthoring().Register(definition, callback, interval, out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int AfterWithHandle(double ms, asIScriptFunction *cb, ScriptTimerRef *&out,
                        const std::string &name) const {
        return Set(ms, 0, false, false, cb, out, name);
    }
    int AfterNoHandle(double ms, asIScriptFunction *cb, const std::string &name) const {
        ScriptTimerRef *out = nullptr;
        const int code = Set(ms, 0, false, false, cb, out, name);
        if (out)
            out->Release();
        return code;
    }
    int EveryWithHandle(double ms, asIScriptFunction *cb, ScriptTimerRef *&out,
                        const std::string &name) const {
        return Set(ms, 0, false, true, cb, out, name);
    }
    int EveryNoHandle(double ms, asIScriptFunction *cb, const std::string &name) const {
        ScriptTimerRef *out = nullptr;
        const int code = Set(ms, 0, false, true, cb, out, name);
        if (out)
            out->Release();
        return code;
    }
    int AfterTicksWithHandle(uint64_t ticks, asIScriptFunction *cb, ScriptTimerRef *&out,
                             const std::string &name) const {
        return Set(0, ticks, true, false, cb, out, name);
    }
    int AfterTicksNoHandle(uint64_t ticks, asIScriptFunction *cb, const std::string &name) const {
        ScriptTimerRef *out = nullptr;
        const int code = Set(0, ticks, true, false, cb, out, name);
        if (out)
            out->Release();
        return code;
    }
    int EveryTicksWithHandle(uint64_t ticks, asIScriptFunction *cb, ScriptTimerRef *&out,
                             const std::string &name) const {
        return Set(0, ticks, true, true, cb, out, name);
    }
    int EveryTicksNoHandle(uint64_t ticks, asIScriptFunction *cb, const std::string &name) const {
        ScriptTimerRef *out = nullptr;
        const int code = Set(0, ticks, true, true, cb, out, name);
        if (out)
            out->Release();
        return code;
    }
};

class ScriptCommandsView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    int Register(const ScriptCommandDefinition &definition, asIScriptFunction *execute,
                 ScriptCommandRef *&out, asIScriptFunction *complete) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!access.Scope()->Accepting ||
            !Api::AcceptsModWork(access.Context(), access.Owner().Registration()))
            return BML_ERROR_FROZEN;
        if (!BML::Detail::IsText(definition.Name) || !BML::Detail::IsText(definition.Alias) ||
            !BML::Detail::IsText(definition.Description) ||
            !BML::Detail::IsText(definition.Usage) || !BML::Detail::IsText(definition.Category) ||
            !utils::IsValidUtf8(definition.Description) || !utils::IsValidUtf8(definition.Usage) ||
            !utils::IsValidUtf8(definition.Category))
            return BML_ERROR_INVALID_PARAMETER;
        if (access.Context().FindCommand(definition.Name.c_str()) ||
            (!definition.Alias.empty() && access.Context().FindCommand(definition.Alias.c_str())))
            return BML_ERROR_ALREADY_EXISTS;
        return access.Owner().CommandsForAuthoring().Register(definition, execute, complete, out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RegisterNoHandle(const ScriptCommandDefinition &definition, asIScriptFunction *execute,
                         asIScriptFunction *complete) const {
        ScriptCommandRef *out = nullptr;
        const int code = Register(definition, execute, out, complete);
        if (out)
            out->Release();
        return code;
    }
    int RegisterShortWithHandle(const std::string &name, const std::string &description,
                                asIScriptFunction *execute, ScriptCommandRef *&out) const {
        ScriptCommandDefinition definition;
        definition.Name = name;
        definition.Description = description;
        return Register(definition, execute, out, nullptr);
    }
    int RegisterShortNoHandle(const std::string &name, const std::string &description,
                              asIScriptFunction *execute) const {
        ScriptCommandDefinition definition;
        definition.Name = name;
        definition.Description = description;
        return RegisterNoHandle(definition, execute, nullptr);
    }
    int Find(const std::string &name, CommandInfo &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!BML::Detail::IsText(name) || !CommandContext::IsValidCommandAlias(name))
            return BML_ERROR_INVALID_PARAMETER;
        CommandInfo value;
        if (!access.Context().FindCommandInfo(name.c_str(), value))
            return BML_ERROR_NOT_FOUND;
        out = std::move(value);
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int List(ScriptCommandList *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto items = access.Context().GetCommandContext().GetCommandSnapshot();
        out = new (std::nothrow) ScriptCommandList(std::move(items));
        return out ? BML_OK : BML_ERROR_OUT_OF_MEMORY;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Execute(const std::string &line, int &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        return Publish(Native(access).Commands().Execute(line), out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

class ScriptLogView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    void Info(const std::string &message) const noexcept {
        LogMessage(BML_LOG_INFO, message);
    }
    void Warn(const std::string &message) const noexcept {
        LogMessage(BML_LOG_WARN, message);
    }
    void Error(const std::string &message) const noexcept {
        LogMessage(BML_LOG_ERROR, message);
    }

private:
    void LogMessage(uint32_t level, const std::string &message) const noexcept {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK || !BML::Detail::IsText(message))
            return;
        (void)Api::ModContextInterface().Log(access.Handle(), level, message.data(), message.size());
    }
};

class ScriptEventsView final : public ScriptView {
public:
    using ScriptView::ScriptView;

    int OnWithHandle(int event, asIScriptFunction *callback, ScriptEventHandle *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? access.Owner().EventsForAuthoring().On(static_cast<ScriptGameEvent>(event),
                                                            callback, out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int OnNoHandle(int event, asIScriptFunction *callback) const {
        ScriptEventHandle *out = nullptr;
        const int code = OnWithHandle(event, callback, out);
        if (out)
            out->Release();
        return code;
    }
    int OnAnyGameEventWithHandle(asIScriptFunction *callback, ScriptEventHandle *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? access.Owner().EventsForAuthoring().OnAnyGameEvent(callback, out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int OnAnyGameEventNoHandle(asIScriptFunction *callback) const {
        ScriptEventHandle *out = nullptr;
        const int code = OnAnyGameEventWithHandle(callback, out);
        if (out)
            out->Release();
        return code;
    }

#define BML_AS_EVENT_FORWARD(Name, ServiceMethod)                                              \
    int Name##WithHandle(asIScriptFunction *callback, ScriptEventHandle *&out) const try {    \
        out = nullptr;                                                                         \
        ScriptRuntimeAccess access(Ticket);                                                    \
        return access.Code() == BML_OK                                                         \
                   ? access.Owner().EventsForAuthoring().ServiceMethod(callback, out)          \
                   : access.Code();                                                            \
    } catch (const std::bad_alloc &) {                                                         \
        return BML_ERROR_OUT_OF_MEMORY;                                                        \
    } catch (...) {                                                                            \
        return BML_ERROR_FAIL;                                                                 \
    }                                                                                          \
    int Name##NoHandle(asIScriptFunction *callback) const {                                    \
        ScriptEventHandle *out = nullptr;                                                      \
        const int code = Name##WithHandle(callback, out);                                      \
        if (out)                                                                               \
            out->Release();                                                                    \
        return code;                                                                           \
    }

    BML_AS_EVENT_FORWARD(OnCheatChanged, OnCheatChanged)
    BML_AS_EVENT_FORWARD(OnLoadObject, OnLoadObject)
    BML_AS_EVENT_FORWARD(OnLoadScript, OnLoadScript)
    BML_AS_EVENT_FORWARD(OnCommand, OnCommand)
    BML_AS_EVENT_FORWARD(OnPreCommand, OnPreCommand)
    BML_AS_EVENT_FORWARD(OnPostCommand, OnPostCommand)
    BML_AS_EVENT_FORWARD(OnConfigChanged, OnConfigChanged)
    BML_AS_EVENT_FORWARD(OnPhysicalize, OnPhysicalize)
    BML_AS_EVENT_FORWARD(OnUnphysicalize, OnUnphysicalize)
    BML_AS_EVENT_FORWARD(OnGUI, OnGUI)
#undef BML_AS_EVENT_FORWARD

    template <ScriptGameEvent Event>
    int OnFixedWithHandle(asIScriptFunction *callback, ScriptEventHandle *&out) const {
        return OnWithHandle(static_cast<int>(Event), callback, out);
    }
    template <ScriptGameEvent Event>
    int OnFixedNoHandle(asIScriptFunction *callback) const {
        return OnNoHandle(static_cast<int>(Event), callback);
    }
};

class ScriptHudView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    void ShowMessage(const std::string &message) const noexcept {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() == BML_OK && BML::Detail::IsText(message))
            Native(access).HUD().ShowMessage(message);
    }
    int ClearMessages() const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).HUD().ClearMessages().Code()
                                       : access.Code();
    }
    int ConfiguredMode(int &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto mode = Native(access).HUD().ConfiguredMode();
        if (!mode)
            return mode.Code();
        out = static_cast<int>(mode.Value());
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int EffectiveMode(int &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto mode = Native(access).HUD().EffectiveMode();
        if (!mode)
            return mode.Code();
        out = static_cast<int>(mode.Value());
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Mode(int &out) const { return ConfiguredMode(out); }
    int ReadState(BML_UIHUDState &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto state = Native(access).HUD().ReadState();
        if (!state)
            return state.Code();
        out.StructSize = sizeof(out);
        out.ConfiguredMode = static_cast<int>(state.Value().ConfiguredMode);
        out.EffectiveMode = static_cast<int>(state.Value().EffectiveMode);
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SetMode(int mode) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? Native(access).HUD().SetMode(static_cast<BML::HudFlags>(mode)).Code()
                   : access.Code();
    }
    int ShowTitle(bool visible) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).HUD().ShowTitle(visible).Code()
                                       : access.Code();
    }
    int ShowFPS(bool visible) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).HUD().ShowFPS(visible).Code()
                                       : access.Code();
    }
    int ShowSRTimer(bool visible) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).HUD().ShowSRTimer(visible).Code()
                                       : access.Code();
    }
    int ClearTitleOverride() const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).HUD().ClearTitleOverride().Code()
                                       : access.Code();
    }
    int ClearFPSOverride() const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).HUD().ClearFPSOverride().Code()
                                       : access.Code();
    }
    int ClearSRTimerOverride() const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).HUD().ClearSRTimerOverride().Code()
                                       : access.Code();
    }
    int ClearOverrides() const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).HUD().ClearOverrides().Code()
                                       : access.Code();
    }
    int ReadInputCapture(HUD::InputCapture &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Publish(Native(access).HUD().ReadInputCapture(), out)
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

class ScriptMenuView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    int RegisterPageWithHandle(const ScriptMenuPageDefinition &definition, asIScriptFunction *draw,
                               ScriptMenuPageRef *&out, asIScriptFunction *enter,
                               asIScriptFunction *leave) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!access.Scope()->Accepting ||
            !Api::AcceptsModWork(access.Context(), access.Owner().Registration()))
            return BML_ERROR_FROZEN;
        if (!BML::Detail::IsText(definition.Description))
            return BML_ERROR_INVALID_PARAMETER;
        return access.Owner().MenuPagesForAuthoring().Register(definition, draw, enter, leave, out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RegisterPageNoHandle(const ScriptMenuPageDefinition &definition, asIScriptFunction *draw,
                             asIScriptFunction *enter, asIScriptFunction *leave) const {
        ScriptMenuPageRef *out = nullptr;
        const int code = RegisterPageWithHandle(definition, draw, out, enter, leave);
        if (out)
            out->Release();
        return code;
    }
    int OpenModsMenu() const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).Menu().OpenModsMenu().Code()
                                       : access.Code();
    }
    int CloseModsMenu() const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).Menu().CloseModsMenu().Code()
                                       : access.Code();
    }
    int OpenMapMenu() const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).Menu().OpenMapMenu().Code()
                                       : access.Code();
    }
    int CloseMapMenu() const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).Menu().CloseMapMenu().Code()
                                       : access.Code();
    }
};

class ScriptGameplayView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    bool IsIngame() const noexcept {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK && Native(access).Gameplay().IsIngame();
    }
    bool IsInLevel() const noexcept {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK && Native(access).Gameplay().IsInLevel();
    }
    bool IsPlaying() const noexcept {
        Gameplay::State state{};
        return ReadState(state) == BML_OK && state.Playing;
    }
    bool IsPaused() const noexcept {
        Gameplay::State state{};
        return ReadState(state) == BML_OK && state.Paused;
    }
    int ReadState(Gameplay::State &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Publish(Native(access).Gameplay().ReadState(), out)
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadCheatEnabled(bool &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Publish(Native(access).Gameplay().CheatEnabled(), out)
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int EnableCheat(bool enabled) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Api::EnableCheat(access.Handle(), enabled) : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ExitGame() const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Api::ExitGame(access.Handle()) : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RegisterBallType(const Gameplay::BallTypeDefinition &d) const try {
        ScriptRuntimeAccess a(Ticket);
        if (a.Code() != BML_OK)
            return a.Code();
        if (!a.Owner().IsInLoadCallback())
            return BML_ERROR_ACCESS_DENIED;
        if (!BML::Detail::IsText(d.BallFile) || !BML::Detail::IsText(d.BallId) ||
            !BML::Detail::IsText(d.BallName) || !BML::Detail::IsText(d.ObjectName) ||
            !BML::Detail::IsText(d.CollisionGroup) || !std::isfinite(d.Friction) ||
            !std::isfinite(d.Elasticity) || !std::isfinite(d.Mass) ||
            !std::isfinite(d.LinearDamp) || !std::isfinite(d.RotDamp) ||
            !std::isfinite(d.Force) || !std::isfinite(d.Radius))
            return BML_ERROR_INVALID_PARAMETER;
        return a.Owner().RegisterScriptBallType(d.BallFile, d.BallId, d.BallName, d.ObjectName,
                                                d.Friction, d.Elasticity, d.Mass, d.CollisionGroup,
                                                d.LinearDamp, d.RotDamp, d.Force, d.Radius)
                   ? BML_OK
                   : BML_ERROR_INVALID_PARAMETER;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RegisterFloorType(const Gameplay::FloorTypeDefinition &d) const try {
        ScriptRuntimeAccess a(Ticket);
        if (a.Code() != BML_OK)
            return a.Code();
        if (!a.Owner().IsInLoadCallback())
            return BML_ERROR_ACCESS_DENIED;
        if (!BML::Detail::IsText(d.Name) || !BML::Detail::IsText(d.CollisionGroup) ||
            !std::isfinite(d.Friction) || !std::isfinite(d.Elasticity) || !std::isfinite(d.Mass))
            return BML_ERROR_INVALID_PARAMETER;
        return a.Owner().RegisterScriptFloorType(d.Name, d.Friction, d.Elasticity, d.Mass,
                                                 d.CollisionGroup, d.EnableCollision)
                   ? BML_OK
                   : BML_ERROR_INVALID_PARAMETER;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RegisterModulBall(const Gameplay::ModulBallDefinition &d) const try {
        ScriptRuntimeAccess a(Ticket);
        if (a.Code() != BML_OK)
            return a.Code();
        if (!a.Owner().IsInLoadCallback())
            return BML_ERROR_ACCESS_DENIED;
        if (!BML::Detail::IsText(d.Name) || !BML::Detail::IsText(d.CollisionGroup) ||
            !std::isfinite(d.Friction) || !std::isfinite(d.Elasticity) || !std::isfinite(d.Mass) ||
            !std::isfinite(d.LinearDamp) || !std::isfinite(d.RotDamp) || !std::isfinite(d.Radius))
            return BML_ERROR_INVALID_PARAMETER;
        return a.Owner().RegisterScriptModulBall(d.Name, d.Fixed, d.Friction, d.Elasticity, d.Mass,
                                                 d.CollisionGroup, d.StartFrozen, d.EnableCollision,
                                                 d.CalcMassCenter, d.LinearDamp, d.RotDamp,
                                                 d.Radius)
                   ? BML_OK
                   : BML_ERROR_INVALID_PARAMETER;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RegisterModulConvex(const Gameplay::ModulConvexDefinition &d) const try {
        ScriptRuntimeAccess a(Ticket);
        if (a.Code() != BML_OK)
            return a.Code();
        if (!a.Owner().IsInLoadCallback())
            return BML_ERROR_ACCESS_DENIED;
        if (!BML::Detail::IsText(d.Name) || !BML::Detail::IsText(d.CollisionGroup) ||
            !std::isfinite(d.Friction) || !std::isfinite(d.Elasticity) || !std::isfinite(d.Mass) ||
            !std::isfinite(d.LinearDamp) || !std::isfinite(d.RotDamp))
            return BML_ERROR_INVALID_PARAMETER;
        return a.Owner().RegisterScriptModulConvex(d.Name, d.Fixed, d.Friction, d.Elasticity,
                                                   d.Mass, d.CollisionGroup, d.StartFrozen,
                                                   d.EnableCollision, d.CalcMassCenter,
                                                   d.LinearDamp, d.RotDamp)
                   ? BML_OK
                   : BML_ERROR_INVALID_PARAMETER;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RegisterTrafo(const Gameplay::TrafoDefinition &d) const try {
        ScriptRuntimeAccess a(Ticket);
        if (a.Code() != BML_OK)
            return a.Code();
        if (!a.Owner().IsInLoadCallback())
            return BML_ERROR_ACCESS_DENIED;
        if (!BML::Detail::IsText(d.Name))
            return BML_ERROR_INVALID_PARAMETER;
        return a.Owner().RegisterScriptTrafo(d.Name) ? BML_OK : BML_ERROR_INVALID_PARAMETER;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RegisterModul(const Gameplay::ModulDefinition &d) const try {
        ScriptRuntimeAccess a(Ticket);
        if (a.Code() != BML_OK)
            return a.Code();
        if (!a.Owner().IsInLoadCallback())
            return BML_ERROR_ACCESS_DENIED;
        if (!BML::Detail::IsText(d.Name))
            return BML_ERROR_INVALID_PARAMETER;
        return a.Owner().RegisterScriptModul(d.Name) ? BML_OK : BML_ERROR_INVALID_PARAMETER;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

class ScriptSceneView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    int FindObject(const std::string &name, BML_ObjectRef &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Publish(Native(access).Scene().FindObject(name), out)
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int FindObjectOfClass(const std::string &name, int classId, BML_ObjectRef &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? Publish(Native(access).Scene().FindObject(name, classId), out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadObject(const BML_ObjectRef &object, Scene::ObjectInfo &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Publish(Native(access).Scene().ReadObject(object), out)
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadEntityTransform(const BML_ObjectRef &object, BML_SceneEntityTransform &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? Publish(Native(access).Scene().ReadEntityTransform(object), out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SetIC(const BML_ObjectRef &object, bool hierarchy) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).Scene().SetIC(object, hierarchy).Code()
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RestoreIC(const BML_ObjectRef &object, bool hierarchy) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).Scene().RestoreIC(object, hierarchy).Code()
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Show(const BML_ObjectRef &object, uint32_t option, bool hierarchy) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? Native(access).Scene().Show(object, static_cast<BML::ShowOption>(option),
                                                 hierarchy)
                         .Code()
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SkipNextRender() const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).Scene().SkipNextRender().Code()
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SetWidescreenAdjustment(bool enabled) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? Native(access).Scene().SetWidescreenAdjustment(enabled).Code()
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

class ScriptSpeedrunView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    int ReadTimerState(BML_SpeedrunTimerState &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto elapsed = Native(access).Speedrun().Elapsed();
        if (!elapsed)
            return elapsed.Code();
        out.ElapsedTime = elapsed.Value();
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Elapsed(float &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Publish(Native(access).Speedrun().Elapsed(), out)
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SetVisible(bool visible) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).Speedrun().SetVisible(visible).Code()
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ClearVisibleOverride() const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).Speedrun().ClearVisibleOverride().Code()
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Start() const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).Speedrun().Start().Code() : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Pause() const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).Speedrun().Pause().Code() : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Reset() const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Native(access).Speedrun().Reset().Code() : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

class ScriptTimeView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    int ReadClock(BML_TimeClock &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Publish(Native(access).Time().Clock(), out)
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

class ScriptModsView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    std::string Id() const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return {};
        const char *id = access.Owner().GetID();
        return id ? std::string(id) : std::string();
    } catch (...) {
        return {};
    }
    int Owner(ModRef *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto ref = std::make_unique<ModRef>(access.Scope());
        auto result = Native(access).Mods().Owner();
        if (!result)
            return result.Code();
        ref->Mod = result.Value();
        out = ref.release();
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Self(Mod::Info &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Publish(Native(access).Mods().Self(), out) : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int CheckDependencies(bool &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? Publish(Native(access).Mods().CheckDependencies(), out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Find(const std::string &id, ModRef *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto ref = std::make_unique<ModRef>(access.Scope());
        auto result = Native(access).Mods().Find(id);
        if (!result)
            return result.Code();
        ref->Mod = result.Value();
        out = ref.release();
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int List(ScriptModList *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto result = Native(access).Mods().List();
        if (!result)
            return result.Code();
        out = new (std::nothrow) ScriptModList(std::move(result.Value()));
        return out ? BML_OK : BML_ERROR_OUT_OF_MEMORY;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

class ScriptResourcesView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    int GetDirectory(uint32_t directory, std::string &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? Publish(Native(access).Resources().Directory(static_cast<Directory>(directory)),
                             out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int GetPath(const std::string &path, std::string &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Publish(Native(access).Resources().Path(path), out)
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Exists(const std::string &path, bool &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Publish(Native(access).Resources().Exists(path), out)
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadBytes(const std::string &path, void *array) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto bytes = Native(access).Resources().ReadBytes(path);
        if (!bytes)
            return bytes.Code();
        if (!array)
            return BML_ERROR_INVALID_PARAMETER;
        return g_Api ? CopyBytesToScriptArray(*g_Api, array, bytes.Value()) : BML_ERROR_UNAVAILABLE;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadText(const std::string &path, std::string &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Publish(Native(access).Resources().ReadText(path), out)
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

class ScriptDataShareView final : public ScriptView {
public:
    ScriptDataShareView(const std::shared_ptr<ScriptRuntimeScope> &scope, std::string scopeName)
        : ScriptView(scope), m_Scope(std::move(scopeName)) {}

    const std::string &Scope() const { return m_Scope; }

    int Has(const std::string &key, bool &out) const try {
        out = false;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!BML::Detail::IsText(m_Scope))
            return BML_ERROR_INVALID_PARAMETER;
        return Publish(Native(access).DataShare(m_Scope).Has(key), out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SizeOf(const std::string &key, uint32_t &out) const try {
        out = 0;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!BML::Detail::IsText(m_Scope))
            return BML_ERROR_INVALID_PARAMETER;
        auto res = Native(access).DataShare(m_Scope).SizeOf(key);
        if (!res)
            return res.Code();
        out = res.Value() > (std::numeric_limits<uint32_t>::max)()
                  ? (std::numeric_limits<uint32_t>::max)()
                  : static_cast<uint32_t>(res.Value());
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Remove(const std::string &key) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!BML::Detail::IsText(m_Scope))
            return BML_ERROR_INVALID_PARAMETER;
        return Native(access).DataShare(m_Scope).Remove(key).Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SetBytes(const std::string &key, const void *array) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!BML::Detail::IsText(m_Scope))
            return BML_ERROR_INVALID_PARAMETER;
        if (!array || !g_Api || !g_Api->ArrayGetSize || !g_Api->ArrayGetConstElementAddress)
            return array ? BML_ERROR_UNAVAILABLE : BML_ERROR_INVALID_PARAMETER;
        CKDWORD count = 0;
        if (g_Api->ArrayGetSize(const_cast<void *>(array), &count) != CKAS_OK)
            return BML_ERROR_FAIL;
        std::vector<uint8_t> bytes;
        bytes.reserve(count);
        for (CKDWORD i = 0; i < count; ++i) {
            const void *addr = nullptr;
            if (g_Api->ArrayGetConstElementAddress(array, i, &addr) != CKAS_OK || !addr)
                return BML_ERROR_FAIL;
            bytes.push_back(*static_cast<const uint8_t *>(addr));
        }
        return Native(access).DataShare(m_Scope).SetBytes(key, bytes).Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadBytes(const std::string &key, void *array) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!BML::Detail::IsText(m_Scope))
            return BML_ERROR_INVALID_PARAMETER;
        if (!array)
            return BML_ERROR_INVALID_PARAMETER;
        auto bytes = Native(access).DataShare(m_Scope).GetBytes(key);
        if (!bytes)
            return bytes.Code();
        return g_Api ? CopyBytesToScriptArray(*g_Api, array, bytes.Value()) : BML_ERROR_UNAVAILABLE;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SetString(const std::string &key, const std::string &value) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!BML::Detail::IsText(m_Scope))
            return BML_ERROR_INVALID_PARAMETER;
        return Native(access).DataShare(m_Scope).SetString(key, value).Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadString(const std::string &key, std::string &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!BML::Detail::IsText(m_Scope))
            return BML_ERROR_INVALID_PARAMETER;
        return Publish(Native(access).DataShare(m_Scope).GetString(key), out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    template <class T> int SetScalar(const std::string &key, T value) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!BML::Detail::IsText(m_Scope))
            return BML_ERROR_INVALID_PARAMETER;
        return Native(access).DataShare(m_Scope).template SetScalar<T>(key, value).Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    template <class T> int ReadScalar(const std::string &key, T &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!BML::Detail::IsText(m_Scope))
            return BML_ERROR_INVALID_PARAMETER;
        return Publish(Native(access).DataShare(m_Scope).template GetScalar<T>(key), out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RequestOnce3(const std::string &key, asIScriptFunction *callback,
                     ScriptDataShareHandle *&outHandle,
                     ScriptDataShareOutcome &outOutcome) const try {
        outHandle = nullptr;
        outOutcome = ScriptDataShareOutcome::AlreadyCompleted;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        return access.Owner().DataShareForAuthoring().RequestOnce(m_Scope, key, callback,
                                                                  outHandle, &outOutcome);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RequestOnce2(const std::string &key, asIScriptFunction *callback,
                     ScriptDataShareHandle *&outHandle) const {
        ScriptDataShareOutcome unused = ScriptDataShareOutcome::AlreadyCompleted;
        return RequestOnce3(key, callback, outHandle, unused);
    }
    int RequestOnce1(const std::string &key, asIScriptFunction *callback) const {
        ScriptDataShareHandle *handle = nullptr;
        const int code = RequestOnce2(key, callback, handle);
        if (handle)
            handle->Release();
        return code;
    }
    int Watch2(const std::string &key, asIScriptFunction *callback,
               ScriptDataShareHandle *&outHandle, bool emitInitial) const try {
        outHandle = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        return access.Owner().DataShareForAuthoring().Watch(m_Scope, key, callback,
                                                            emitInitial, outHandle);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Watch1(const std::string &key, asIScriptFunction *callback,
               bool emitInitial) const {
        ScriptDataShareHandle *handle = nullptr;
        const int code = Watch2(key, callback, handle, emitInitial);
        if (handle)
            handle->Release();
        return code;
    }

private:
    std::string m_Scope;
};

ScriptRuntimeScope::~ScriptRuntimeScope() {
    auto releaseView = [](auto *&view) {
        if (view) {
            view->Release();
            view = nullptr;
        }
    };
    releaseView(Log);
    releaseView(Config);
    releaseView(Input);
    releaseView(Events);
    releaseView(Timers);
    releaseView(Commands);
    releaseView(HUD);
    releaseView(Menu);
    releaseView(Gameplay);
    releaseView(Scene);
    releaseView(Speedrun);
    releaseView(Time);
    releaseView(Mods);
    releaseView(Resources);
}

int ValidateScriptGameplayView(const ScriptGameplayView *view, ModContext *&outContext) {
    outContext = nullptr;
    if (!view)
        return BML_ERROR_INVALID_HANDLE;
    ScriptRuntimeAccess access(view->Ticket);
    if (access.Code() != BML_OK)
        return access.Code();
    outContext = &access.Context();
    return BML_OK;
}

int CopyBytesToScriptArray(const CKAngelScriptAdapter::Api &api, void *array,
                           const std::vector<uint8_t> &bytes) {
    if (!array)
        return BML_ERROR_INVALID_PARAMETER;
    if (!api.ArrayResize || !api.ArrayGetElementAddress || !api.ArrayClear)
        return BML_ERROR_UNAVAILABLE;
    if (bytes.size() > UINT32_MAX || api.ArrayResize(array, CKDWORD(bytes.size())) != CKAS_OK)
        return BML_ERROR_OUT_OF_MEMORY;
    for (CKDWORD i = 0; i < bytes.size(); ++i) {
        void *out = nullptr;
        if (api.ArrayGetElementAddress(array, i, &out) != CKAS_OK || !out) {
            api.ArrayClear(array);
            return BML_ERROR_FAIL;
        }
        *static_cast<uint8_t *>(out) = bytes[i];
    }
    return BML_OK;
}

void ResetScriptAuthorRegistration() {
    g_Engine = nullptr;
    g_Api = nullptr;
    g_Error.clear();
}

bool BindScriptRuntime(ScriptMod &owner, std::shared_ptr<ScriptRuntimeScope> &scope) {
    if (!RetireScriptRuntime(scope))
        return false;
    try {
        auto state = std::make_shared<ScriptRuntimeScope>();
        auto &loader = owner.GetModContext()->GetModLoader();
        state->Owner = loader.GetModGeneration(&owner.Registration());
        if (state->Owner == 0)
            return false;
        state->Context = loader.IssueModContext(&owner.Registration());
        state->Log = new ScriptLogView(state);
        state->Config = new ScriptConfigView(state);
        state->Input = new ScriptInputView(state);
        state->Events = new ScriptEventsView(state);
        state->Timers = new ScriptTimersView(state);
        state->Commands = new ScriptCommandsView(state);
        state->HUD = new ScriptHudView(state);
        state->Menu = new ScriptMenuView(state);
        state->Gameplay = new ScriptGameplayView(state);
        state->Scene = new ScriptSceneView(state);
        state->Speedrun = new ScriptSpeedrunView(state);
        state->Time = new ScriptTimeView(state);
        state->Mods = new ScriptModsView(state);
        state->Resources = new ScriptResourcesView(state);
        owner.BorrowContextView()->BindRuntime(state, state->Owner);
        scope = std::move(state);
        return true;
    } catch (const std::bad_alloc &) {
        return false;
    }
}

namespace {
template <class T, T *ScriptRuntimeScope::*Member>
T *ContextService(const ScriptModContextView *view) {
    ScriptRuntimeAccess access(*view);
    if (access.Code() != BML_OK)
        return nullptr;
    auto *value = access.Scope().get()->*Member;
    if (value)
        value->AddRef();
    return value;
}
ScriptDataShareView *ContextDataShare(const ScriptModContextView *view, const std::string &scope) try {
    if (!view)
        return nullptr;
    ScriptRuntimeAccess access(*view);
    if (access.Code() != BML_OK)
        return new (std::nothrow) ScriptDataShareView(view->RuntimeScope().lock(), scope);
    return new (std::nothrow) ScriptDataShareView(access.Scope(), scope);
} catch (...) {
    return nullptr;
}
bool ContextValid(const ScriptModContextView *view) {
    return ScriptRuntimeAccess(view->RuntimeScope()).Code() == BML_OK;
}

int DependencyAt(const Mod::Definition *definition, unsigned index, Mod::Dependency &out) try {
    if (index >= definition->Dependencies.size())
        return BML_ERROR_NOT_FOUND;
    out = definition->Dependencies[index];
    return BML_OK;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}
unsigned DependencyCount(const Mod::Definition *definition) {
    return unsigned(definition->Dependencies.size());
}

ConfigProperty *EventProperty(const ScriptConfigEventView *event) {
    ScriptRuntimeAccess access(event->PropertyScope());
    if (access.Code() != BML_OK || !event->PropertyHandle())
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

bool ObjectIsNull(const BML_ObjectRef *value) {
    return !value->Domain;
}
int BorrowContext(const ScriptModContextView &view, CKContext *&out) try {
    out = nullptr;
    ScriptRuntimeAccess a(view);
    if (a.Code() != BML_OK)
        return a.Code();
    out = a.Context().GetCKContext();
    return out ? BML_OK : BML_ERROR_UNAVAILABLE;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}
int BorrowRenderContext(const ScriptModContextView &view, CKRenderContext *&out) try {
    out = nullptr;
    ScriptRuntimeAccess a(view);
    if (a.Code() != BML_OK)
        return a.Code();
    out = a.Context().GetRenderContext();
    return out ? BML_OK : BML_ERROR_UNAVAILABLE;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}
int ReferenceObject(const ScriptModContextView &view, CKObject *object, BML_ObjectRef &out) try {
    ScriptRuntimeAccess a(view);
    return a.Code() == BML_OK ? Publish(Engine::ReferenceObject(Native(a), object), out) : a.Code();
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}
int BorrowObject(const ScriptModContextView &view, const BML_ObjectRef &object, int type,
                 CKObject *&out) try {
    out = nullptr;
    ScriptRuntimeAccess a(view);
    if (a.Code() != BML_OK)
        return a.Code();
    const auto *api = Engine::Detail::Api();
    void *value = nullptr;
    const int code =
        api ? api->BorrowObject(a.Handle(), object, type, &value) : BML_ERROR_UNAVAILABLE;
    if (code == BML_OK)
        out = static_cast<CKObject *>(value);
    return code;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}
template <class T, class Getter>
int BorrowManagerImpl(const ScriptModContextView &view, T *&out, Getter &&getter) try {
    out = nullptr;
    ScriptRuntimeAccess a(view);
    if (a.Code() != BML_OK)
        return a.Code();
    auto *context = a.Context().GetCKContext();
    out = context ? getter(*context) : nullptr;
    return out ? BML_OK : BML_ERROR_UNAVAILABLE;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}
int BorrowAttributeManager(const ScriptModContextView &view, CKAttributeManager *&out) {
    return BorrowManagerImpl(view, out, [](CKContext &c) { return c.GetAttributeManager(); });
}
int BorrowBehaviorManager(const ScriptModContextView &view, CKBehaviorManager *&out) {
    return BorrowManagerImpl(view, out, [](CKContext &c) { return c.GetBehaviorManager(); });
}
int BorrowCollisionManager(const ScriptModContextView &view, CKCollisionManager *&out) {
    return BorrowManagerImpl(view, out, [](CKContext &c) {
        return static_cast<CKCollisionManager *>(c.GetManagerByGuid(COLLISION_MANAGER_GUID));
    });
}
int BorrowMessageManager(const ScriptModContextView &view, CKMessageManager *&out) {
    return BorrowManagerImpl(view, out, [](CKContext &c) { return c.GetMessageManager(); });
}
int BorrowPathManager(const ScriptModContextView &view, CKPathManager *&out) {
    return BorrowManagerImpl(view, out, [](CKContext &c) { return c.GetPathManager(); });
}
int BorrowParameterManager(const ScriptModContextView &view, CKParameterManager *&out) {
    return BorrowManagerImpl(view, out, [](CKContext &c) { return c.GetParameterManager(); });
}
int BorrowRenderManager(const ScriptModContextView &view, CKRenderManager *&out) {
    return BorrowManagerImpl(view, out, [](CKContext &c) { return c.GetRenderManager(); });
}
int BorrowSoundManager(const ScriptModContextView &view, CKSoundManager *&out) {
    return BorrowManagerImpl(view, out, [](CKContext &c) {
        return static_cast<CKSoundManager *>(c.GetManagerByGuid(SOUND_MANAGER_GUID));
    });
}
int BorrowTimeManager(const ScriptModContextView &view, CKTimeManager *&out) {
    return BorrowManagerImpl(view, out, [](CKContext &c) { return c.GetTimeManager(); });
}
template <class T> void Construct(asIScriptGeneric *gen) {
    ScriptStringInterop::InvokeGenericBinding("value constructor",
                                              [&] { new (gen->GetObject()) T(); });
}
template <class T> void Copy(asIScriptGeneric *gen) {
    ScriptStringInterop::InvokeGenericBinding("value copy", [&] {
        new (gen->GetObject()) T(*static_cast<const T *>(gen->GetArgAddress(0)));
    });
}
template <class T> void Destroy(asIScriptGeneric *gen) {
    static_cast<T *>(gen->GetObject())->~T();
}
template <class T> void Assign(asIScriptGeneric *gen) {
    ScriptStringInterop::InvokeGenericBinding("value assignment", [&] {
        auto *self = static_cast<T *>(gen->GetObject());
        *self = *static_cast<const T *>(gen->GetArgAddress(0));
        gen->SetReturnAddress(self);
    });
}
template <class T, class V, V T::*Member> V GetField(const T *self) {
    return self->*Member;
}
template <class T, class V, V T::*Member> uint32_t GetEnumField(const T *self) {
    return static_cast<uint32_t>(self->*Member);
}
template <class T, class V, V T::*Member> void SetField(T *self, const V &value) {
    self->*Member = value;
}
template <class T, class V, V T::*Member> void SetScalar(T *self, V value) {
    self->*Member = value;
}
template <class T, uint32_t T::*Member> bool GetBool(const T *self) {
    return (self->*Member) != 0;
}

#define REQUIRE(Code, Name)                                                                        \
    do {                                                                                           \
        if (!Check((Code), (Name), errorMessage))                                                  \
            return asERROR;                                                                        \
    } while (false)
template <class T>
int ValueType(asIScriptEngine *engine, const char *name, const char **errorMessage) {
    REQUIRE(engine->RegisterObjectType(name, sizeof(T), asOBJ_VALUE | asGetTypeTraits<T>()), name);
    return asSUCCESS;
}
template <class T>
int ValueMethods(asIScriptEngine *engine, const char *name, const char **errorMessage) {
    REQUIRE(engine->RegisterObjectBehaviour(name, asBEHAVE_CONSTRUCT, "void f()",
                                            asFUNCTION(Construct<T>), asCALL_GENERIC),
            name);
    const std::string copy = std::string("void f(const ") + name + " &in)";
    REQUIRE(engine->RegisterObjectBehaviour(name, asBEHAVE_CONSTRUCT, copy.c_str(),
                                            asFUNCTION(Copy<T>), asCALL_GENERIC),
            name);
    REQUIRE(engine->RegisterObjectBehaviour(name, asBEHAVE_DESTRUCT, "void f()",
                                            asFUNCTION(Destroy<T>), asCALL_GENERIC),
            name);
    const std::string assign = std::string(name) + " &opAssign(const " + name + " &in)";
    REQUIRE(
        engine->RegisterObjectMethod(name, assign.c_str(), asFUNCTION(Assign<T>), asCALL_GENERIC),
        name);
    return asSUCCESS;
}
template <class T>
int RefMethods(asIScriptEngine *engine, const char *name, const char **errorMessage) {
    REQUIRE(engine->RegisterObjectBehaviour(name, asBEHAVE_ADDREF, "void f()", asMETHOD(T, AddRef),
                                            asCALL_THISCALL),
            name);
    REQUIRE(engine->RegisterObjectBehaviour(name, asBEHAVE_RELEASE, "void f()",
                                            asMETHOD(T, Release), asCALL_THISCALL),
            name);
    return asSUCCESS;
}
} // namespace

int RegisterScriptAuthorTypes(asIScriptEngine *engine, const CKAngelScriptAdapter::Api &api,
                              const char **errorMessage) try {
    g_Engine = engine;
    g_Api = &api;
    if (ValueType<Mod::Dependency>(engine, "ModDependency", errorMessage) < 0)
        return asERROR;
    if (ValueType<Mod::Definition>(engine, "ModDefinition", errorMessage) < 0)
        return asERROR;
    if (ValueType<Mod::Info>(engine, "ModInfo", errorMessage) < 0)
        return asERROR;
    if (ValueType<ConfigValue>(engine, "ConfigValue", errorMessage) < 0)
        return asERROR;
    if (ValueType<PropertyDefinition>(engine, "ConfigPropertyDefinition", errorMessage) < 0)
        return asERROR;
    if (ValueType<PropertyInfo>(engine, "ConfigPropertyInfo", errorMessage) < 0)
        return asERROR;
    if (ValueType<BML_InputKeyState>(engine, "KeyState", errorMessage) < 0)
        return asERROR;
    if (ValueType<BML_InputKeyEvent>(engine, "KeyEvent", errorMessage) < 0)
        return asERROR;
    if (ValueType<BML_InputMouseState>(engine, "MouseState", errorMessage) < 0)
        return asERROR;
    if (ValueType<BML_InputJoystickState>(engine, "JoystickState", errorMessage) < 0)
        return asERROR;
    if (ValueType<BML_InputCursorState>(engine, "CursorState", errorMessage) < 0)
        return asERROR;
    if (ValueType<ScriptTimerDefinition>(engine, "TimerDefinition", errorMessage) < 0)
        return asERROR;
    if (ValueType<ScriptTimerInfo>(engine, "TimerInfo", errorMessage) < 0)
        return asERROR;
    if (ValueType<CommandInfo>(engine, "CommandInfo", errorMessage) < 0)
        return asERROR;
    if (ValueType<ScriptCommandInvocation>(engine, "CommandCall", errorMessage) < 0)
        return asERROR;
    if (ValueType<ScriptCommandCompletionRequest>(engine, "CommandCompletionRequest",
                                                  errorMessage) < 0)
        return asERROR;
    if (ValueType<ScriptCommandCompletion>(engine, "CommandCompletion", errorMessage) < 0)
        return asERROR;
    REQUIRE(engine->RegisterObjectType("Log", 0, asOBJ_REF), "Log");
    REQUIRE(engine->RegisterObjectType("Config", 0, asOBJ_REF), "Config");
    REQUIRE(engine->RegisterObjectType("ConfigBool", 0, asOBJ_REF), "ConfigBool");
    REQUIRE(engine->RegisterObjectType("ConfigInt", 0, asOBJ_REF), "ConfigInt");
    REQUIRE(engine->RegisterObjectType("ConfigFloat", 0, asOBJ_REF), "ConfigFloat");
    REQUIRE(engine->RegisterObjectType("ConfigKey", 0, asOBJ_REF), "ConfigKey");
    REQUIRE(engine->RegisterObjectType("ConfigString", 0, asOBJ_REF), "ConfigString");
    REQUIRE(engine->RegisterObjectType("ConfigChoice", 0, asOBJ_REF), "ConfigChoice");
    REQUIRE(engine->RegisterObjectType("ConfigProperty", 0, asOBJ_REF), "ConfigProperty");
    REQUIRE(engine->RegisterObjectType("Input", 0, asOBJ_REF), "Input");
    REQUIRE(engine->RegisterObjectType("InputBlockHandle", 0, asOBJ_REF), "InputBlockHandle");
    REQUIRE(engine->RegisterObjectType("KeyboardState", 0, asOBJ_REF), "KeyboardState");
    REQUIRE(engine->RegisterObjectType("Events", 0, asOBJ_REF), "Events");
    REQUIRE(engine->RegisterObjectType("Timers", 0, asOBJ_REF), "Timers");
    REQUIRE(engine->RegisterObjectType("Commands", 0, asOBJ_REF), "Commands");
    REQUIRE(engine->RegisterObjectType("HUD", 0, asOBJ_REF), "HUD");
    REQUIRE(engine->RegisterObjectType("Menu", 0, asOBJ_REF), "Menu");
    REQUIRE(engine->RegisterObjectType("Mods", 0, asOBJ_REF), "Mods");
    REQUIRE(engine->RegisterObjectType("Resources", 0, asOBJ_REF), "Resources");
    REQUIRE(engine->RegisterObjectType("DataShare", 0, asOBJ_REF), "DataShare");
    REQUIRE(engine->RegisterObjectType("ModRef", 0, asOBJ_REF), "ModRef");
    REQUIRE(engine->RegisterObjectType("ModList", 0, asOBJ_REF), "ModList");
    REQUIRE(engine->RegisterObjectType("CommandList", 0, asOBJ_REF), "CommandList");
    REQUIRE(engine->SetDefaultNamespace("BML"), "BML");
    if (ValueType<BML_ObjectRef>(engine, "ObjectRef", errorMessage) < 0)
        return asERROR;
    REQUIRE(engine->SetDefaultNamespace("BML::Gameplay"), "BML::Gameplay");
    REQUIRE(engine->RegisterObjectType("View", 0, asOBJ_REF), "BML::Gameplay::View");
    if (ValueType<Gameplay::State>(engine, "State", errorMessage) < 0)
        return asERROR;
    if (ValueType<Gameplay::BallTypeDefinition>(engine, "BallTypeDefinition", errorMessage) < 0)
        return asERROR;
    if (ValueType<Gameplay::FloorTypeDefinition>(engine, "FloorTypeDefinition", errorMessage) < 0)
        return asERROR;
    if (ValueType<Gameplay::ModulBallDefinition>(engine, "ModulBallDefinition", errorMessage) < 0)
        return asERROR;
    if (ValueType<Gameplay::ModulConvexDefinition>(engine, "ModulConvexDefinition", errorMessage) < 0)
        return asERROR;
    if (ValueType<Gameplay::TrafoDefinition>(engine, "TrafoDefinition", errorMessage) < 0)
        return asERROR;
    if (ValueType<Gameplay::ModulDefinition>(engine, "ModulDefinition", errorMessage) < 0)
        return asERROR;
    REQUIRE(engine->SetDefaultNamespace("BML::Scene"), "BML::Scene");
    REQUIRE(engine->RegisterObjectType("View", 0, asOBJ_REF), "BML::Scene::View");
    if (ValueType<Scene::ObjectInfo>(engine, "ObjectInfo", errorMessage) < 0)
        return asERROR;
    REQUIRE(engine->SetDefaultNamespace("BML::Scene"), "BML::Scene");
    if (ValueType<BML_SceneEntityTransform>(engine, "EntityTransform", errorMessage) < 0)
        return asERROR;
    REQUIRE(engine->SetDefaultNamespace("BML::Time"), "BML::Time");
    REQUIRE(engine->RegisterObjectType("View", 0, asOBJ_REF), "BML::Time::View");
    if (ValueType<BML_TimeClock>(engine, "Clock", errorMessage) < 0)
        return asERROR;
    REQUIRE(engine->SetDefaultNamespace("BML::Speedrun"), "BML::Speedrun");
    REQUIRE(engine->RegisterObjectType("View", 0, asOBJ_REF), "BML::Speedrun::View");
    if (ValueType<BML_SpeedrunTimerState>(engine, "TimerState", errorMessage) < 0)
        return asERROR;
    REQUIRE(engine->SetDefaultNamespace("BML"), "BML");
    if (ValueType<BML_UIHUDState>(engine, "HUDState", errorMessage) < 0)
        return asERROR;
    if (ValueType<HUD::InputCapture>(engine, "UIInputCapture", errorMessage) < 0)
        return asERROR;
    REQUIRE(engine->RegisterEnum("InputReadFlags"), "InputReadFlags");
    REQUIRE(engine->RegisterEnumValue("InputReadFlags", "INPUT_RAW", BML_INPUT_RAW), "INPUT_RAW");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}

int RegisterScriptAuthorMethods(asIScriptEngine *engine, const char **errorMessage) try {
    if (ValueMethods<Mod::Dependency>(engine, "ModDependency", errorMessage) < 0)
        return asERROR;
    if (ValueMethods<Mod::Definition>(engine, "ModDefinition", errorMessage) < 0)
        return asERROR;
    if (ValueMethods<Mod::Info>(engine, "ModInfo", errorMessage) < 0)
        return asERROR;
    if (ValueMethods<ConfigValue>(engine, "ConfigValue", errorMessage) < 0)
        return asERROR;
    if (ValueMethods<PropertyDefinition>(engine, "ConfigPropertyDefinition", errorMessage) < 0)
        return asERROR;
    if (ValueMethods<PropertyInfo>(engine, "ConfigPropertyInfo", errorMessage) < 0)
        return asERROR;
    if (ValueMethods<BML_InputKeyState>(engine, "KeyState", errorMessage) < 0)
        return asERROR;
    if (ValueMethods<BML_InputKeyEvent>(engine, "KeyEvent", errorMessage) < 0)
        return asERROR;
    if (ValueMethods<BML_InputMouseState>(engine, "MouseState", errorMessage) < 0)
        return asERROR;
    if (ValueMethods<BML_InputJoystickState>(engine, "JoystickState", errorMessage) < 0)
        return asERROR;
    if (ValueMethods<BML_InputCursorState>(engine, "CursorState", errorMessage) < 0)
        return asERROR;
    if (ValueMethods<ScriptTimerDefinition>(engine, "TimerDefinition", errorMessage) < 0)
        return asERROR;
    if (ValueMethods<ScriptTimerInfo>(engine, "TimerInfo", errorMessage) < 0)
        return asERROR;
    if (ValueMethods<CommandInfo>(engine, "CommandInfo", errorMessage) < 0)
        return asERROR;
    if (ValueMethods<ScriptCommandInvocation>(engine, "CommandCall", errorMessage) < 0)
        return asERROR;
    if (ValueMethods<ScriptCommandCompletionRequest>(engine, "CommandCompletionRequest",
                                                     errorMessage) < 0)
        return asERROR;
    if (ValueMethods<ScriptCommandCompletion>(engine, "CommandCompletion", errorMessage) < 0)
        return asERROR;
    if (RefMethods<ScriptLogView>(engine, "Log", errorMessage) < 0)
        return asERROR;
    if (RefMethods<ScriptConfigView>(engine, "Config", errorMessage) < 0)
        return asERROR;
    if (RefMethods<ScriptConfigBoolView>(engine, "ConfigBool", errorMessage) < 0)
        return asERROR;
    if (RefMethods<ScriptConfigIntView>(engine, "ConfigInt", errorMessage) < 0)
        return asERROR;
    if (RefMethods<ScriptConfigFloatView>(engine, "ConfigFloat", errorMessage) < 0)
        return asERROR;
    if (RefMethods<ScriptConfigKeyView>(engine, "ConfigKey", errorMessage) < 0)
        return asERROR;
    if (RefMethods<ScriptConfigStringView>(engine, "ConfigString", errorMessage) < 0)
        return asERROR;
    if (RefMethods<ScriptConfigChoiceView>(engine, "ConfigChoice", errorMessage) < 0)
        return asERROR;
    if (RefMethods<ConfigProperty>(engine, "ConfigProperty", errorMessage) < 0)
        return asERROR;
    if (RefMethods<ScriptInputView>(engine, "Input", errorMessage) < 0)
        return asERROR;
    if (RefMethods<InputBlock>(engine, "InputBlockHandle", errorMessage) < 0)
        return asERROR;
    if (RefMethods<KeyboardState>(engine, "KeyboardState", errorMessage) < 0)
        return asERROR;
    if (RefMethods<ScriptEventsView>(engine, "Events", errorMessage) < 0)
        return asERROR;
    if (RefMethods<ScriptTimersView>(engine, "Timers", errorMessage) < 0)
        return asERROR;
    if (RefMethods<ScriptCommandsView>(engine, "Commands", errorMessage) < 0)
        return asERROR;
    if (RefMethods<ScriptHudView>(engine, "HUD", errorMessage) < 0)
        return asERROR;
    if (RefMethods<ScriptMenuView>(engine, "Menu", errorMessage) < 0)
        return asERROR;
    REQUIRE(engine->SetDefaultNamespace("BML::Gameplay"), "BML::Gameplay");
    if (RefMethods<ScriptGameplayView>(engine, "View", errorMessage) < 0)
        return asERROR;
    REQUIRE(engine->SetDefaultNamespace("BML::Scene"), "BML::Scene");
    if (RefMethods<ScriptSceneView>(engine, "View", errorMessage) < 0)
        return asERROR;
    REQUIRE(engine->SetDefaultNamespace("BML::Speedrun"), "BML::Speedrun");
    if (RefMethods<ScriptSpeedrunView>(engine, "View", errorMessage) < 0)
        return asERROR;
    REQUIRE(engine->SetDefaultNamespace("BML::Time"), "BML::Time");
    if (RefMethods<ScriptTimeView>(engine, "View", errorMessage) < 0)
        return asERROR;
    REQUIRE(engine->SetDefaultNamespace("BML"), "BML");
    if (RefMethods<ScriptModsView>(engine, "Mods", errorMessage) < 0)
        return asERROR;
    if (RefMethods<ScriptResourcesView>(engine, "Resources", errorMessage) < 0)
        return asERROR;
    if (RefMethods<ScriptDataShareView>(engine, "DataShare", errorMessage) < 0)
        return asERROR;
    if (RefMethods<ModRef>(engine, "ModRef", errorMessage) < 0)
        return asERROR;
    if (RefMethods<ScriptModList>(engine, "ModList", errorMessage) < 0)
        return asERROR;
    if (RefMethods<ScriptCommandList>(engine, "CommandList", errorMessage) < 0)
        return asERROR;
    REQUIRE(engine->RegisterObjectMethod(
                "ModDependency", "string get_Id() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Dependency, std::string, &Mod::Dependency::Id>>(),
                asCALL_GENERIC),
            "ModDependency::Id");
    REQUIRE(engine->RegisterObjectMethod(
                "ModDependency", "string get_MinimumVersion() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Dependency, std::string, &Mod::Dependency::MinimumVersion>>(),
                asCALL_GENERIC),
            "ModDependency::MinimumVersion");
    REQUIRE(engine->RegisterObjectMethod(
                "ModDependency", "bool get_Optional() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Dependency, bool, &Mod::Dependency::Optional>>(),
                asCALL_GENERIC),
            "ModDependency::Optional");
    REQUIRE(engine->RegisterObjectMethod(
                "ModDefinition", "string get_Id() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Definition, std::string, &Mod::Definition::Id>>(),
                asCALL_GENERIC),
            "ModDefinition::Id");
    REQUIRE(engine->RegisterObjectMethod(
                "ModDefinition", "string get_Name() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Definition, std::string, &Mod::Definition::Name>>(),
                asCALL_GENERIC),
            "ModDefinition::Name");
    REQUIRE(engine->RegisterObjectMethod(
                "ModDefinition", "string get_Version() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Definition, std::string, &Mod::Definition::Version>>(),
                asCALL_GENERIC),
            "ModDefinition::Version");
    REQUIRE(engine->RegisterObjectMethod(
                "ModDefinition", "string get_Author() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Definition, std::string, &Mod::Definition::Author>>(),
                asCALL_GENERIC),
            "ModDefinition::Author");
    REQUIRE(engine->RegisterObjectMethod(
                "ModDefinition", "string get_Description() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Definition, std::string, &Mod::Definition::Description>>(),
                asCALL_GENERIC),
            "ModDefinition::Description");
    REQUIRE(
        engine->RegisterObjectMethod(
            "ModDefinition", "string get_MinimumLoaderVersion() const",
            ScriptStringInterop::GenericObjectFirstFunctionPtr<
                &GetField<Mod::Definition, std::string, &Mod::Definition::MinimumLoaderVersion>>(),
            asCALL_GENERIC),
        "ModDefinition::MinimumLoaderVersion");
    REQUIRE(engine->RegisterObjectMethod("ModDefinition", "uint get_DependencyCount() const",
                                         BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&DependencyCount),
                                         asCALL_GENERIC),
            "ModDefinition::uint get_DependencyCount");
    REQUIRE(engine->RegisterObjectMethod(
                "ModDefinition",
                "int ReadDependency(uint index, ModDependency &out dependency) const",
                BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&DependencyAt), asCALL_GENERIC),
            "ModDefinition::int ReadDependency");
    REQUIRE(engine->RegisterObjectMethod("ModInfo", "uint64 get_Handle() const",
                                         ScriptStringInterop::GenericObjectFirstFunctionPtr<
                                             &GetField<Mod::Info, uint64_t, &Mod::Info::Handle>>(),
                                         asCALL_GENERIC),
            "ModInfo::Handle");
    REQUIRE(engine->RegisterObjectMethod("ModInfo", "ModKind get_Kind() const",
                                         ScriptStringInterop::GenericObjectFirstFunctionPtr<
                                             &GetEnumField<Mod::Info, ModKind, &Mod::Info::Kind>>(),
                                         asCALL_GENERIC),
            "ModInfo::Kind");
    REQUIRE(engine->RegisterObjectMethod("ModInfo", "ModState get_State() const",
                                         ScriptStringInterop::GenericObjectFirstFunctionPtr<
                                             &GetEnumField<Mod::Info, ModState, &Mod::Info::State>>(),
                                         asCALL_GENERIC),
            "ModInfo::State");
    REQUIRE(engine->RegisterObjectMethod(
                "ModInfo", "ModDefinition get_Definition() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Info, Mod::Definition, &Mod::Info::Definition>>(),
                asCALL_GENERIC),
            "ModInfo::Definition");
    REQUIRE(engine->RegisterObjectMethod(
                "ModInfo", "string get_Diagnostic() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Info, std::string, &Mod::Info::Diagnostic>>(),
                asCALL_GENERIC),
            "ModInfo::Diagnostic");
    REQUIRE(engine->RegisterObjectBehaviour(
                "ConfigValue", asBEHAVE_CONSTRUCT, "void f(const string &in value)",
                asFUNCTION((+[](asIScriptGeneric *gen) {
                    ScriptStringInterop::InvokeGenericBinding("ConfigValue constructor", [&] {
                        bool ok = true;
                        ScriptStringInterop::GenericArg<const std::string &> arg(gen, 0, ok);
                        if (!ok)
                            throw std::invalid_argument("ConfigValue argument");
                        new (gen->GetObject()) ConfigValue(arg.Get());
                    });
                })),
                asCALL_GENERIC),
            "ConfigValue constructor");
    REQUIRE(engine->RegisterObjectBehaviour(
                "ConfigValue", asBEHAVE_CONSTRUCT, "void f(bool value)",
                asFUNCTION((+[](asIScriptGeneric *gen) {
                    ScriptStringInterop::InvokeGenericBinding("ConfigValue constructor", [&] {
                        bool ok = true;
                        ScriptStringInterop::GenericArg<bool> arg(gen, 0, ok);
                        if (!ok)
                            throw std::invalid_argument("ConfigValue argument");
                        new (gen->GetObject()) ConfigValue(arg.Get());
                    });
                })),
                asCALL_GENERIC),
            "ConfigValue constructor");
    REQUIRE(engine->RegisterObjectBehaviour(
                "ConfigValue", asBEHAVE_CONSTRUCT, "void f(int value)",
                asFUNCTION((+[](asIScriptGeneric *gen) {
                    ScriptStringInterop::InvokeGenericBinding("ConfigValue constructor", [&] {
                        bool ok = true;
                        ScriptStringInterop::GenericArg<int> arg(gen, 0, ok);
                        if (!ok)
                            throw std::invalid_argument("ConfigValue argument");
                        new (gen->GetObject()) ConfigValue(arg.Get());
                    });
                })),
                asCALL_GENERIC),
            "ConfigValue constructor");
    REQUIRE(engine->RegisterObjectBehaviour(
                "ConfigValue", asBEHAVE_CONSTRUCT, "void f(float value)",
                asFUNCTION((+[](asIScriptGeneric *gen) {
                    ScriptStringInterop::InvokeGenericBinding("ConfigValue constructor", [&] {
                        bool ok = true;
                        ScriptStringInterop::GenericArg<float> arg(gen, 0, ok);
                        if (!ok)
                            throw std::invalid_argument("ConfigValue argument");
                        new (gen->GetObject()) ConfigValue(arg.Get());
                    });
                })),
                asCALL_GENERIC),
            "ConfigValue constructor");
    REQUIRE(engine->RegisterObjectBehaviour(
                "ConfigValue", asBEHAVE_CONSTRUCT, "void f(CKKEYBOARD value)",
                asFUNCTION((+[](asIScriptGeneric *gen) {
                    ScriptStringInterop::InvokeGenericBinding("ConfigValue constructor", [&] {
                        bool ok = true;
                        ScriptStringInterop::GenericArg<CKKEYBOARD> arg(gen, 0, ok);
                        if (!ok)
                            throw std::invalid_argument("ConfigValue argument");
                        new (gen->GetObject()) ConfigValue(arg.Get());
                    });
                })),
                asCALL_GENERIC),
            "ConfigValue constructor");
    REQUIRE(engine->RegisterObjectMethod("ConfigValue", "ConfigPropertyType get_Type() const",
                                         BML_AS_GENERIC_METHOD(&ConfigValue::Type), asCALL_GENERIC),
            "ConfigValue::ConfigPropertyType get_Type");
    REQUIRE(engine->RegisterObjectMethod("ConfigValue", "int ReadString(string &out value) const",
                                         BML_AS_GENERIC_METHOD(&ConfigValue::ReadString),
                                         asCALL_GENERIC),
            "ConfigValue::int ReadString");
    REQUIRE(engine->RegisterObjectMethod("ConfigValue", "int ReadBoolean(bool &out value) const",
                                         BML_AS_GENERIC_METHOD(&ConfigValue::ReadBoolean),
                                         asCALL_GENERIC),
            "ConfigValue::int ReadBoolean");
    REQUIRE(engine->RegisterObjectMethod("ConfigValue", "int ReadInteger(int &out value) const",
                                         BML_AS_GENERIC_METHOD(&ConfigValue::ReadInteger),
                                         asCALL_GENERIC),
            "ConfigValue::int ReadInteger");
    REQUIRE(engine->RegisterObjectMethod("ConfigValue", "int ReadFloat(float &out value) const",
                                         BML_AS_GENERIC_METHOD(&ConfigValue::ReadFloat),
                                         asCALL_GENERIC),
            "ConfigValue::int ReadFloat");
    REQUIRE(engine->RegisterObjectMethod("ConfigValue", "int ReadKey(CKKEYBOARD &out value) const",
                                         BML_AS_GENERIC_METHOD(&ConfigValue::ReadKey),
                                         asCALL_GENERIC),
            "ConfigValue::int ReadKey");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigPropertyDefinition", "string get_Category() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<PropertyDefinition, std::string, &PropertyDefinition::Category>>(),
                asCALL_GENERIC),
            "ConfigPropertyDefinition::Category");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigPropertyDefinition", "void set_Category(const string &in)",
                BML_AS_STRING_FIELD_SETTER(PropertyDefinition, Category), asCALL_GENERIC),
            "ConfigPropertyDefinition::Category setter");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigPropertyDefinition", "string get_Key() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<PropertyDefinition, std::string, &PropertyDefinition::Key>>(),
                asCALL_GENERIC),
            "ConfigPropertyDefinition::Key");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigPropertyDefinition", "void set_Key(const string &in)",
                BML_AS_STRING_FIELD_SETTER(PropertyDefinition, Key), asCALL_GENERIC),
            "ConfigPropertyDefinition::Key setter");
    REQUIRE(
        engine->RegisterObjectMethod(
            "ConfigPropertyDefinition", "ConfigValue get_DefaultValue() const",
            ScriptStringInterop::GenericObjectFirstFunctionPtr<
                &GetField<PropertyDefinition, ConfigValue, &PropertyDefinition::DefaultValue>>(),
            asCALL_GENERIC),
        "ConfigPropertyDefinition::DefaultValue");
    REQUIRE(
        engine->RegisterObjectMethod(
            "ConfigPropertyDefinition", "void set_DefaultValue(const ConfigValue &in)",
            ScriptStringInterop::GenericObjectFirstFunctionPtr<
                &SetField<PropertyDefinition, ConfigValue, &PropertyDefinition::DefaultValue>>(),
            asCALL_GENERIC),
        "ConfigPropertyDefinition::DefaultValue setter");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigPropertyDefinition", "string get_Comment() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<PropertyDefinition, std::string, &PropertyDefinition::Comment>>(),
                asCALL_GENERIC),
            "ConfigPropertyDefinition::Comment");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigPropertyDefinition", "void set_Comment(const string &in)",
                BML_AS_STRING_FIELD_SETTER(PropertyDefinition, Comment), asCALL_GENERIC),
            "ConfigPropertyDefinition::Comment setter");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigPropertyDefinition", "ConfigPropertyEditor get_Editor() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<PropertyDefinition, uint32_t, &PropertyDefinition::Editor>>(),
                asCALL_GENERIC),
            "ConfigPropertyDefinition::Editor");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigPropertyDefinition", "void set_Editor(ConfigPropertyEditor)",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &SetScalar<PropertyDefinition, uint32_t, &PropertyDefinition::Editor>>(),
                asCALL_GENERIC),
            "ConfigPropertyDefinition::Editor setter");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigPropertyDefinition", "array<string>@ get_Choices() const",
                BML_AS_GENERIC_METHOD(&PropertyDefinition::GetChoices), asCALL_GENERIC),
            "ConfigPropertyDefinition::Choices");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigPropertyDefinition", "void set_Choices(array<string>@+ value)",
                BML_AS_GENERIC_METHOD(&PropertyDefinition::SetChoices), asCALL_GENERIC),
            "ConfigPropertyDefinition::Choices setter");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigPropertyInfo", "uint64 get_Handle() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<PropertyInfo, uint64_t, &PropertyInfo::Handle>>(),
                asCALL_GENERIC),
            "ConfigPropertyInfo::Handle");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigPropertyInfo", "ConfigPropertyDefinition get_Definition() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<PropertyInfo, PropertyDefinition, &PropertyInfo::Definition>>(),
                asCALL_GENERIC),
            "ConfigPropertyInfo::Definition");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigPropertyInfo", "ConfigValue get_CurrentValue() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<PropertyInfo, ConfigValue, &PropertyInfo::CurrentValue>>(),
                asCALL_GENERIC),
            "ConfigPropertyInfo::CurrentValue");
    REQUIRE(engine->RegisterObjectMethod("Log", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ScriptLogView::IsValid),
                                         asCALL_GENERIC),
            "Log::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod("Log", "void Info(const string &in message) const",
                                         BML_AS_GENERIC_METHOD(&ScriptLogView::Info),
                                         asCALL_GENERIC),
            "Log::void Info");
    REQUIRE(engine->RegisterObjectMethod("Log", "void Warn(const string &in message) const",
                                         BML_AS_GENERIC_METHOD(&ScriptLogView::Warn),
                                         asCALL_GENERIC),
            "Log::void Warn");
    REQUIRE(engine->RegisterObjectMethod("Log", "void Error(const string &in message) const",
                                         BML_AS_GENERIC_METHOD(&ScriptLogView::Error),
                                         asCALL_GENERIC),
            "Log::void Error");
    REQUIRE(engine->RegisterObjectMethod("Config", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ScriptConfigView::IsValid),
                                         asCALL_GENERIC),
            "Config::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod("Config",
                                         "int DeclareProperty(const ConfigPropertyDefinition &in "
                                         "definition, ConfigProperty@ &out property) const",
                                         BML_AS_GENERIC_METHOD(&ScriptConfigView::DeclareProperty),
                                         asCALL_GENERIC),
            "Config::int DeclareProperty");
    REQUIRE(engine->RegisterObjectMethod("Config",
                                         "int FindProperty(const string &in category, const string "
                                         "&in key, ConfigProperty@ &out property) const",
                                         BML_AS_GENERIC_METHOD(&ScriptConfigView::FindProperty),
                                         asCALL_GENERIC),
            "Config::int FindProperty");
    REQUIRE(engine->RegisterObjectMethod(
                "Config", "int HasCategory(const string &in category, bool &out exists) const",
                BML_AS_GENERIC_METHOD(&ScriptConfigView::HasCategory), asCALL_GENERIC),
            "Config::int HasCategory");
    REQUIRE(
        engine->RegisterObjectMethod(
            "Config",
            "int HasKey(const string &in category, const string &in key, bool &out exists) const",
            BML_AS_GENERIC_METHOD(&ScriptConfigView::HasKey), asCALL_GENERIC),
        "Config::int HasKey");
    REQUIRE(engine->RegisterObjectMethod(
                "Config",
                "int SetCategoryComment(const string &in category, const string &in comment) const",
                BML_AS_GENERIC_METHOD(&ScriptConfigView::SetCategoryComment), asCALL_GENERIC),
            "Config::int SetCategoryComment");
    REQUIRE(engine->RegisterObjectMethod(
                "Config",
                "ConfigBool@ Bool(const string &in category, const string &in key, bool "
                "defaultValue = false, const string &in comment = \"\") const",
                BML_AS_GENERIC_METHOD(&ScriptConfigView::Bool), asCALL_GENERIC),
            "Config::ConfigBool@ Bool");
    REQUIRE(engine->RegisterObjectMethod(
                "Config",
                "ConfigInt@ Int(const string &in category, const string &in key, int defaultValue "
                "= 0, const string &in comment = \"\") const",
                BML_AS_GENERIC_METHOD(&ScriptConfigView::Int), asCALL_GENERIC),
            "Config::ConfigInt@ Int");
    REQUIRE(engine->RegisterObjectMethod(
                "Config",
                "ConfigFloat@ Float(const string &in category, const string &in key, float "
                "defaultValue = 0.0f, const string &in comment = \"\") const",
                BML_AS_GENERIC_METHOD(&ScriptConfigView::Float), asCALL_GENERIC),
            "Config::ConfigFloat@ Float");
    REQUIRE(engine->RegisterObjectMethod(
                "Config",
                "ConfigKey@ Key(const string &in category, const string &in key, Key defaultValue "
                "= Key::None, const string &in comment = \"\") const",
                BML_AS_GENERIC_METHOD(&ScriptConfigView::Key), asCALL_GENERIC),
            "Config::ConfigKey@ Key");
    REQUIRE(engine->RegisterObjectMethod(
                "Config",
                "ConfigString@ String(const string &in category, const string &in key, const "
                "string &in defaultValue = \"\", const string &in comment = \"\") const",
                BML_AS_GENERIC_METHOD(&ScriptConfigView::String), asCALL_GENERIC),
            "Config::ConfigString@ String");
    REQUIRE(engine->RegisterObjectMethod(
                "Config",
                "ConfigChoice@ Choice(const string &in category, const string &in key, const "
                "string &in defaultValue, const array<string> &in choices, const string &in "
                "comment = \"\") const",
                BML_AS_GENERIC_METHOD(&ScriptConfigView::ChoiceWithList), asCALL_GENERIC),
            "Config::ConfigChoice@ Choice(choices)");
    REQUIRE(engine->RegisterObjectMethod(
                "Config",
                "ConfigChoice@ Choice(const string &in category, const string &in key, const "
                "string &in defaultValue = \"\", const string &in comment = \"\") const",
                BML_AS_GENERIC_METHOD(&ScriptConfigView::ChoiceNoList), asCALL_GENERIC),
            "Config::ConfigChoice@ Choice");
#define BML_AS_REGISTER_TYPED_CONFIG(ScriptName, CppClass, ValDecl)                                \
    REQUIRE(engine->RegisterObjectMethod(ScriptName, "bool IsValid() const",                       \
                                         BML_AS_GENERIC_METHOD(&CppClass::IsValid),                \
                                         asCALL_GENERIC),                                          \
            ScriptName "::bool IsValid");                                                          \
    REQUIRE(engine->RegisterObjectMethod(ScriptName, "int get_ErrorCode() const",                  \
                                         BML_AS_GENERIC_METHOD(&CppClass::ErrorCode),              \
                                         asCALL_GENERIC),                                          \
            ScriptName "::int get_ErrorCode");                                                     \
    REQUIRE(engine->RegisterObjectMethod(ScriptName, ValDecl " Get() const",                       \
                                         BML_AS_GENERIC_METHOD(&CppClass::Get), asCALL_GENERIC),   \
            ScriptName "::Get");                                                                   \
    REQUIRE(engine->RegisterObjectMethod(ScriptName, "int TryGet(" ValDecl " &out value) const",   \
                                         BML_AS_GENERIC_METHOD(&CppClass::TryGet),                 \
                                         asCALL_GENERIC),                                          \
            ScriptName "::TryGet");                                                                \
    REQUIRE(engine->RegisterObjectMethod(ScriptName, "int Set(" ValDecl " value) const",           \
                                         BML_AS_GENERIC_METHOD(&CppClass::Set), asCALL_GENERIC),   \
            ScriptName "::Set");                                                                   \
    REQUIRE(engine->RegisterObjectMethod(ScriptName, "int SetDefault(" ValDecl " value) const",    \
                                         BML_AS_GENERIC_METHOD(&CppClass::SetDefault),             \
                                         asCALL_GENERIC),                                          \
            ScriptName "::SetDefault");                                                            \
    REQUIRE(engine->RegisterObjectMethod(ScriptName, "int SetComment(const string &in comment) const", \
                                         BML_AS_GENERIC_METHOD(&CppClass::SetComment),             \
                                         asCALL_GENERIC),                                          \
            ScriptName "::SetComment");                                                            \
    REQUIRE(engine->RegisterObjectMethod(ScriptName, "int Read(ConfigPropertyInfo &out info) const", \
                                         BML_AS_GENERIC_METHOD(&CppClass::Read), asCALL_GENERIC),  \
            ScriptName "::Read")
    BML_AS_REGISTER_TYPED_CONFIG("ConfigBool", ScriptConfigBoolView, "bool");
    BML_AS_REGISTER_TYPED_CONFIG("ConfigInt", ScriptConfigIntView, "int");
    BML_AS_REGISTER_TYPED_CONFIG("ConfigFloat", ScriptConfigFloatView, "float");
#undef BML_AS_REGISTER_TYPED_CONFIG
    REQUIRE(engine->RegisterObjectMethod("ConfigKey", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ScriptConfigKeyView::IsValid),
                                         asCALL_GENERIC),
            "ConfigKey::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod("ConfigKey", "int get_ErrorCode() const",
                                         BML_AS_GENERIC_METHOD(&ScriptConfigKeyView::ErrorCode),
                                         asCALL_GENERIC),
            "ConfigKey::int get_ErrorCode");
    REQUIRE(engine->RegisterObjectMethod("ConfigKey", "Key Get() const",
                                         BML_AS_GENERIC_METHOD(&ScriptConfigKeyView::GetKeyValue),
                                         asCALL_GENERIC),
            "ConfigKey::Get");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigKey", "int TryGet(Key &out value) const",
                BML_AS_GENERIC_METHOD(&ScriptConfigKeyView::TryGetKeyValue), asCALL_GENERIC),
            "ConfigKey::TryGet");
    REQUIRE(engine->RegisterObjectMethod("ConfigKey", "int Set(Key value) const",
                                         BML_AS_GENERIC_METHOD(&ScriptConfigKeyView::SetKeyValue),
                                         asCALL_GENERIC),
            "ConfigKey::Set");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigKey", "int SetDefault(Key value) const",
                BML_AS_GENERIC_METHOD(&ScriptConfigKeyView::SetDefaultKeyValue), asCALL_GENERIC),
            "ConfigKey::SetDefault");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigKey", "int SetComment(const string &in comment) const",
                BML_AS_GENERIC_METHOD(&ScriptConfigKeyView::SetComment), asCALL_GENERIC),
            "ConfigKey::SetComment");
    REQUIRE(engine->RegisterObjectMethod("ConfigKey", "int Read(ConfigPropertyInfo &out info) const",
                                         BML_AS_GENERIC_METHOD(&ScriptConfigKeyView::Read),
                                         asCALL_GENERIC),
            "ConfigKey::Read");
#define BML_AS_REGISTER_TEXT_CONFIG(ScriptName, CppClass)                                          \
    REQUIRE(engine->RegisterObjectMethod(ScriptName, "bool IsValid() const",                       \
                                         BML_AS_GENERIC_METHOD(&CppClass::IsValid),                \
                                         asCALL_GENERIC),                                          \
            ScriptName "::bool IsValid");                                                          \
    REQUIRE(engine->RegisterObjectMethod(ScriptName, "int get_ErrorCode() const",                  \
                                         BML_AS_GENERIC_METHOD(&CppClass::ErrorCode),              \
                                         asCALL_GENERIC),                                          \
            ScriptName "::int get_ErrorCode");                                                     \
    REQUIRE(engine->RegisterObjectMethod(ScriptName, "string Get() const",                         \
                                         BML_AS_GENERIC_METHOD(&CppClass::Get), asCALL_GENERIC),   \
            ScriptName "::Get");                                                                   \
    REQUIRE(engine->RegisterObjectMethod(ScriptName, "int TryGet(string &out value) const",        \
                                         BML_AS_GENERIC_METHOD(&CppClass::TryGet),                 \
                                         asCALL_GENERIC),                                          \
            ScriptName "::TryGet");                                                                \
    REQUIRE(engine->RegisterObjectMethod(ScriptName, "int Set(const string &in value) const",      \
                                         BML_AS_GENERIC_METHOD(&CppClass::Set), asCALL_GENERIC),   \
            ScriptName "::Set");                                                                   \
    REQUIRE(engine->RegisterObjectMethod(                                                          \
                ScriptName, "int SetDefault(const string &in value) const",                        \
                BML_AS_GENERIC_METHOD(&CppClass::SetDefault), asCALL_GENERIC),                     \
            ScriptName "::SetDefault");                                                            \
    REQUIRE(engine->RegisterObjectMethod(                                                          \
                ScriptName, "int SetComment(const string &in comment) const",                      \
                BML_AS_GENERIC_METHOD(&CppClass::SetComment), asCALL_GENERIC),                     \
            ScriptName "::SetComment");                                                            \
    REQUIRE(engine->RegisterObjectMethod(ScriptName, "int Read(ConfigPropertyInfo &out info) const", \
                                         BML_AS_GENERIC_METHOD(&CppClass::Read), asCALL_GENERIC),  \
            ScriptName "::Read")
    BML_AS_REGISTER_TEXT_CONFIG("ConfigString", ScriptConfigStringView);
    BML_AS_REGISTER_TEXT_CONFIG("ConfigChoice", ScriptConfigChoiceView);
#undef BML_AS_REGISTER_TEXT_CONFIG
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigChoice", "int SetChoices(const array<string> &in choices) const",
                BML_AS_GENERIC_METHOD(&ScriptConfigChoiceView::SetChoices), asCALL_GENERIC),
            "ConfigChoice::SetChoices");
    REQUIRE(engine->RegisterObjectMethod("ConfigProperty", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ConfigProperty::IsValid),
                                         asCALL_GENERIC),
            "ConfigProperty::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigProperty", "int Read(ConfigPropertyInfo &out info) const",
                BML_AS_GENERIC_METHOD(&ConfigProperty::Read), asCALL_GENERIC),
            "ConfigProperty::int Read");
    REQUIRE(
        engine->RegisterObjectMethod("ConfigProperty", "int Set(const ConfigValue &in value) const",
                                     BML_AS_GENERIC_METHOD(&ConfigProperty::Set), asCALL_GENERIC),
        "ConfigProperty::int Set");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigProperty", "int SetDefault(const ConfigValue &in value) const",
                BML_AS_GENERIC_METHOD(&ConfigProperty::SetDefault), asCALL_GENERIC),
            "ConfigProperty::int SetDefault");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigProperty", "int SetComment(const string &in comment) const",
                BML_AS_GENERIC_METHOD(&ConfigProperty::SetComment), asCALL_GENERIC),
            "ConfigProperty::int SetComment");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigProperty", "int SetEditor(ConfigPropertyEditor editor) const",
                BML_AS_GENERIC_METHOD(&ConfigProperty::SetEditor), asCALL_GENERIC),
            "ConfigProperty::int SetEditor");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigProperty", "int SetChoices(const array<string> &in choices) const",
                BML_AS_GENERIC_METHOD(&ConfigProperty::SetChoices), asCALL_GENERIC),
            "ConfigProperty::int SetChoices");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigProperty", "string GetString(const string &in fallback = \"\") const",
                BML_AS_GENERIC_METHOD(&ConfigProperty::GetString), asCALL_GENERIC),
            "ConfigProperty::string GetString");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigProperty", "bool GetBoolean(bool fallback = false) const",
                BML_AS_GENERIC_METHOD(&ConfigProperty::GetBoolean), asCALL_GENERIC),
            "ConfigProperty::bool GetBoolean");
    REQUIRE(engine->RegisterObjectMethod("ConfigProperty", "int GetInteger(int fallback = 0) const",
                                         BML_AS_GENERIC_METHOD(&ConfigProperty::GetInteger),
                                         asCALL_GENERIC),
            "ConfigProperty::int GetInteger");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigProperty", "float GetFloat(float fallback = 0.0f) const",
                BML_AS_GENERIC_METHOD(&ConfigProperty::GetFloat), asCALL_GENERIC),
            "ConfigProperty::float GetFloat");
    REQUIRE(engine->RegisterObjectMethod(
                "ConfigProperty", "CKKEYBOARD GetKey(CKKEYBOARD fallback = 0) const",
                BML_AS_GENERIC_METHOD(&ConfigProperty::GetKey), asCALL_GENERIC),
            "ConfigProperty::CKKEYBOARD GetKey");
    REQUIRE(engine->RegisterObjectMethod("Input", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ScriptInputView::IsValid),
                                         asCALL_GENERIC),
            "Input::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod(
                "Input", "int ReadKeyboard(KeyboardState@ &out state, uint flags = 0) const",
                BML_AS_GENERIC_METHOD(&ScriptInputView::ReadKeyboard), asCALL_GENERIC),
            "Input::int ReadKeyboard");
    REQUIRE(engine->RegisterObjectMethod(
                "Input", "int ReadMouse(MouseState &out state, uint flags = 0) const",
                BML_AS_GENERIC_METHOD(&ScriptInputView::ReadMouse), asCALL_GENERIC),
            "Input::int ReadMouse");
    REQUIRE(engine->RegisterObjectMethod(
                "Input",
                "int ReadJoystick(uint index, JoystickState &out state, uint flags = 0) const",
                BML_AS_GENERIC_METHOD(&ScriptInputView::ReadJoystick), asCALL_GENERIC),
            "Input::int ReadJoystick");
    REQUIRE(engine->RegisterObjectMethod(
                "Input", "int KeyName(Key key, string &out name) const",
                BML_AS_GENERIC_METHOD(&ScriptInputView::GetKeyName), asCALL_GENERIC),
            "Input::int KeyName");
    REQUIRE(engine->RegisterObjectMethod(
                "Input", "int KeyFromName(const string &in name, Key &out key) const",
                BML_AS_GENERIC_METHOD(&ScriptInputView::GetKeyFromName), asCALL_GENERIC),
            "Input::int KeyFromName");
    REQUIRE(engine->RegisterObjectMethod("Input", "bool IsKeyDown(Key key, uint flags = 0) const",
                                         BML_AS_GENERIC_METHOD(&ScriptInputView::IsKeyDown),
                                         asCALL_GENERIC),
            "Input::bool IsKeyDown");
    REQUIRE(engine->RegisterObjectMethod("Input", "bool IsKeyUp(Key key, uint flags = 0) const",
                                         BML_AS_GENERIC_METHOD(&ScriptInputView::IsKeyUp),
                                         asCALL_GENERIC),
            "Input::bool IsKeyUp");
    REQUIRE(engine->RegisterObjectMethod("Input", "bool IsKeyPressed(Key key, uint flags = 0) const",
                                         BML_AS_GENERIC_METHOD(&ScriptInputView::IsKeyPressed),
                                         asCALL_GENERIC),
            "Input::bool IsKeyPressed");
    REQUIRE(engine->RegisterObjectMethod(
                "Input", "bool IsKeyReleased(Key key, uint flags = 0) const",
                BML_AS_GENERIC_METHOD(&ScriptInputView::IsKeyReleased), asCALL_GENERIC),
            "Input::bool IsKeyReleased");
    REQUIRE(engine->RegisterObjectMethod("Input", "bool IsKeyToggled(Key key, uint flags = 0) const",
                                         BML_AS_GENERIC_METHOD(&ScriptInputView::IsKeyToggled),
                                         asCALL_GENERIC),
            "Input::bool IsKeyToggled");
    REQUIRE(engine->RegisterObjectMethod(
                "Input", "int EnableKeyboardRepetition(bool enable = true) const",
                BML_AS_GENERIC_METHOD(&ScriptInputView::EnableKeyboardRepetition), asCALL_GENERIC),
            "Input::int EnableKeyboardRepetition");
    REQUIRE(engine->RegisterObjectMethod(
                "Input", "int AcquireBlock(uint mask, InputBlockHandle@ &out block) const",
                BML_AS_GENERIC_METHOD(&ScriptInputView::AcquireBlock), asCALL_GENERIC),
            "Input::int AcquireBlock");
    REQUIRE(engine->RegisterObjectMethod(
                "Input", "int BlockCount(InputDevice device, uint &out count) const",
                BML_AS_GENERIC_METHOD(&ScriptInputView::BlockCount), asCALL_GENERIC),
            "Input::int BlockCount");
    REQUIRE(engine->RegisterObjectMethod("Input", "int SetPaused(bool pause) const",
                                         BML_AS_GENERIC_METHOD(&ScriptInputView::SetPaused),
                                         asCALL_GENERIC),
            "Input::int SetPaused");
    REQUIRE(engine->RegisterObjectMethod("Input", "int ReadCursor(CursorState &out state) const",
                                         BML_AS_GENERIC_METHOD(&ScriptInputView::ReadCursor),
                                         asCALL_GENERIC),
            "Input::int ReadCursor");
    REQUIRE(engine->RegisterObjectMethod("Input", "int ShowCursor(bool visible) const",
                                         BML_AS_GENERIC_METHOD(&ScriptInputView::ShowCursor),
                                         asCALL_GENERIC),
            "Input::int ShowCursor");
    REQUIRE(engine->RegisterObjectMethod("Input", "int SetSystemCursor(CursorPointer shape) const",
                                         BML_AS_GENERIC_METHOD(&ScriptInputView::SetSystemCursor),
                                         asCALL_GENERIC),
            "Input::int SetSystemCursor");
    REQUIRE(engine->RegisterObjectMethod("InputBlockHandle", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&InputBlock::IsValid),
                                         asCALL_GENERIC),
            "InputBlockHandle::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod("InputBlockHandle", "int Release()",
                                         BML_AS_GENERIC_METHOD(&InputBlock::ReleaseBlock),
                                         asCALL_GENERIC),
            "InputBlockHandle::int Release");
    REQUIRE(engine->RegisterObjectMethod("KeyboardState", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&KeyboardState::IsValid),
                                         asCALL_GENERIC),
            "KeyboardState::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod("KeyboardState", "bool get_Attached() const",
                                         BML_AS_GENERIC_METHOD(&KeyboardState::Attached),
                                         asCALL_GENERIC),
            "KeyboardState::bool get_Attached");
    REQUIRE(engine->RegisterObjectMethod("KeyboardState", "bool get_RepetitionEnabled() const",
                                         BML_AS_GENERIC_METHOD(&KeyboardState::RepetitionEnabled),
                                         asCALL_GENERIC),
            "KeyboardState::bool get_RepetitionEnabled");
    REQUIRE(engine->RegisterObjectMethod("KeyboardState", "uint get_KeyCount() const",
                                         BML_AS_GENERIC_METHOD(&KeyboardState::KeyCount),
                                         asCALL_GENERIC),
            "KeyboardState::uint get_KeyCount");
    REQUIRE(engine->RegisterObjectMethod("KeyboardState", "uint get_EventCount() const",
                                         BML_AS_GENERIC_METHOD(&KeyboardState::EventCount),
                                         asCALL_GENERIC),
            "KeyboardState::uint get_EventCount");
    REQUIRE(engine->RegisterObjectMethod(
                "KeyboardState", "int ReadKey(uint key, KeyState &out state) const",
                BML_AS_GENERIC_METHOD(&KeyboardState::ReadKey), asCALL_GENERIC),
            "KeyboardState::int ReadKey");
    REQUIRE(engine->RegisterObjectMethod(
                "KeyboardState", "int ReadKey(Key key, KeyState &out state) const",
                BML_AS_GENERIC_METHOD(&KeyboardState::ReadKey), asCALL_GENERIC),
            "KeyboardState::int ReadKey(Key)");
    REQUIRE(engine->RegisterObjectMethod(
                "KeyboardState", "int ReadEvent(uint index, KeyEvent &out event) const",
                BML_AS_GENERIC_METHOD(&KeyboardState::ReadEvent), asCALL_GENERIC),
            "KeyboardState::int ReadEvent");
    REQUIRE(engine->RegisterObjectMethod("KeyboardState", "bool IsKeyDown(uint key) const",
                                         BML_AS_GENERIC_METHOD(&KeyboardState::IsKeyDown),
                                         asCALL_GENERIC),
            "KeyboardState::bool IsKeyDown");
    REQUIRE(engine->RegisterObjectMethod("KeyboardState", "bool IsKeyDown(Key key) const",
                                         BML_AS_GENERIC_METHOD(&KeyboardState::IsKeyDown),
                                         asCALL_GENERIC),
            "KeyboardState::bool IsKeyDown(Key)");
    REQUIRE(engine->RegisterObjectMethod("KeyboardState", "bool IsKeyUp(uint key) const",
                                         BML_AS_GENERIC_METHOD(&KeyboardState::IsKeyUp),
                                         asCALL_GENERIC),
            "KeyboardState::bool IsKeyUp");
    REQUIRE(engine->RegisterObjectMethod("KeyboardState", "bool IsKeyUp(Key key) const",
                                         BML_AS_GENERIC_METHOD(&KeyboardState::IsKeyUp),
                                         asCALL_GENERIC),
            "KeyboardState::bool IsKeyUp(Key)");
    REQUIRE(engine->RegisterObjectMethod("KeyboardState", "bool IsKeyPressed(uint key) const",
                                         BML_AS_GENERIC_METHOD(&KeyboardState::IsKeyPressed),
                                         asCALL_GENERIC),
            "KeyboardState::bool IsKeyPressed");
    REQUIRE(engine->RegisterObjectMethod("KeyboardState", "bool IsKeyPressed(Key key) const",
                                         BML_AS_GENERIC_METHOD(&KeyboardState::IsKeyPressed),
                                         asCALL_GENERIC),
            "KeyboardState::bool IsKeyPressed(Key)");
    REQUIRE(engine->RegisterObjectMethod("KeyboardState", "bool IsKeyReleased(uint key) const",
                                         BML_AS_GENERIC_METHOD(&KeyboardState::IsKeyReleased),
                                         asCALL_GENERIC),
            "KeyboardState::bool IsKeyReleased");
    REQUIRE(engine->RegisterObjectMethod("KeyboardState", "bool IsKeyReleased(Key key) const",
                                         BML_AS_GENERIC_METHOD(&KeyboardState::IsKeyReleased),
                                         asCALL_GENERIC),
            "KeyboardState::bool IsKeyReleased(Key)");
    REQUIRE(engine->RegisterObjectMethod("KeyboardState", "bool IsKeyToggled(uint key) const",
                                         BML_AS_GENERIC_METHOD(&KeyboardState::IsKeyToggled),
                                         asCALL_GENERIC),
            "KeyboardState::bool IsKeyToggled");
    REQUIRE(engine->RegisterObjectMethod("KeyboardState", "bool IsKeyToggled(Key key) const",
                                         BML_AS_GENERIC_METHOD(&KeyboardState::IsKeyToggled),
                                         asCALL_GENERIC),
            "KeyboardState::bool IsKeyToggled(Key)");
    REQUIRE(engine->RegisterObjectMethod("Events", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ScriptEventsView::IsValid),
                                         asCALL_GENERIC),
            "Events::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod(
                "Events", "int On(GameEvent event, EventCallback@+ callback) const",
                BML_AS_GENERIC_METHOD(&ScriptEventsView::OnNoHandle), asCALL_GENERIC),
            "Events::On");
    REQUIRE(engine->RegisterObjectMethod(
                "Events",
                "int On(GameEvent event, EventCallback@+ callback, EventHandle@ &out handle) const",
                BML_AS_GENERIC_METHOD(&ScriptEventsView::OnWithHandle), asCALL_GENERIC),
            "Events::On(handle)");
    REQUIRE(engine->RegisterObjectMethod(
                "Events", "int OnAnyGameEvent(AnyGameEventCallback@+ callback) const",
                BML_AS_GENERIC_METHOD(&ScriptEventsView::OnAnyGameEventNoHandle), asCALL_GENERIC),
            "Events::OnAnyGameEvent");
    REQUIRE(engine->RegisterObjectMethod(
                "Events",
                "int OnAnyGameEvent(AnyGameEventCallback@+ callback, EventHandle@ &out handle) const",
                BML_AS_GENERIC_METHOD(&ScriptEventsView::OnAnyGameEventWithHandle), asCALL_GENERIC),
            "Events::OnAnyGameEvent(handle)");
#define BML_AS_REGISTER_EVENT_PAIR(MethodName, FuncdefType, CppBase)                               \
    REQUIRE(engine->RegisterObjectMethod("Events",                                                 \
                                         "int " MethodName "(" FuncdefType "@+ callback) const",   \
                                         BML_AS_GENERIC_METHOD(&ScriptEventsView::CppBase##NoHandle), \
                                         asCALL_GENERIC),                                          \
            "Events::" MethodName);                                                                \
    REQUIRE(engine->RegisterObjectMethod(                                                          \
                "Events",                                                                          \
                "int " MethodName "(" FuncdefType "@+ callback, EventHandle@ &out handle) const",  \
                BML_AS_GENERIC_METHOD(&ScriptEventsView::CppBase##WithHandle), asCALL_GENERIC),    \
            "Events::" MethodName "(handle)")
    BML_AS_REGISTER_EVENT_PAIR("OnCheatChanged", "CheatEventCallback", OnCheatChanged);
    BML_AS_REGISTER_EVENT_PAIR("OnLoadObject", "LoadObjectEventCallback", OnLoadObject);
    BML_AS_REGISTER_EVENT_PAIR("OnLoadScript", "LoadScriptEventCallback", OnLoadScript);
    BML_AS_REGISTER_EVENT_PAIR("OnCommand", "CommandEventCallback", OnCommand);
    BML_AS_REGISTER_EVENT_PAIR("OnPreCommand", "CommandEventCallback", OnPreCommand);
    BML_AS_REGISTER_EVENT_PAIR("OnPostCommand", "CommandEventCallback", OnPostCommand);
    BML_AS_REGISTER_EVENT_PAIR("OnConfigChanged", "ConfigEventCallback", OnConfigChanged);
    BML_AS_REGISTER_EVENT_PAIR("OnPhysicalize", "PhysicalizeEventCallback", OnPhysicalize);
    BML_AS_REGISTER_EVENT_PAIR("OnUnphysicalize", "ObjectEventCallback", OnUnphysicalize);
    BML_AS_REGISTER_EVENT_PAIR("OnGUI", "GUICallback", OnGUI);
    BML_AS_REGISTER_EVENT_PAIR("OnGUI", "EventCallback", OnGUI);
#undef BML_AS_REGISTER_EVENT_PAIR
#define BML_AS_REGISTER_GAME_EVENT_SHORTCUT(EventSuffix)                                           \
    REQUIRE(engine->RegisterObjectMethod(                                                          \
                "Events", "int On" #EventSuffix "(EventCallback@+ callback) const",                \
                BML_AS_GENERIC_METHOD(                                                             \
                    &ScriptEventsView::OnFixedNoHandle<ScriptGameEvent##EventSuffix>),             \
                asCALL_GENERIC),                                                                   \
            "Events::On" #EventSuffix);                                                            \
    REQUIRE(engine->RegisterObjectMethod(                                                          \
                "Events",                                                                          \
                "int On" #EventSuffix "(EventCallback@+ callback, EventHandle@ &out handle) const", \
                BML_AS_GENERIC_METHOD(                                                             \
                    &ScriptEventsView::OnFixedWithHandle<ScriptGameEvent##EventSuffix>),           \
                asCALL_GENERIC),                                                                   \
            "Events::On" #EventSuffix "(handle)")
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PreStartMenu);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PostStartMenu);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(ExitGame);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PreLoadLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PostLoadLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(StartLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PreResetLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PostResetLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PauseLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(UnpauseLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PreExitLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PostExitLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PreNextLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PostNextLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(Dead);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PreEndLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PostEndLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(CounterActive);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(CounterInactive);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(BallNavActive);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(BallNavInactive);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(CamNavActive);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(CamNavInactive);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(BallOff);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PreCheckpointReached);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PostCheckpointReached);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(LevelFinish);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(GameOver);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(ExtraPoint);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PreSubLife);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PostSubLife);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PreLifeUp);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PostLifeUp);
#undef BML_AS_REGISTER_GAME_EVENT_SHORTCUT
    REQUIRE(engine->RegisterObjectMethod("Timers", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ScriptTimersView::IsValid),
                                         asCALL_GENERIC),
            "Timers::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int Register(const TimerDefinition &in definition, TimerAction@+ callback) const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::RegisterOnceNoHandle), asCALL_GENERIC),
            "Timers::int Register(action)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int Register(const TimerDefinition &in definition, TimerAction@+ callback, "
                "TimerHandle@ &out timer) const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::RegisterOnce), asCALL_GENERIC),
            "Timers::int Register(action, handle)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int Register(const TimerDefinition &in definition, TimerCallback@+ callback) "
                "const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::RegisterOnceNoHandle), asCALL_GENERIC),
            "Timers::int Register(callback)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int Register(const TimerDefinition &in definition, TimerCallback@+ callback, "
                "TimerHandle@ &out timer) const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::RegisterOnce), asCALL_GENERIC),
            "Timers::int Register(callback, handle)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int Register(const TimerDefinition &in definition, TimerLoopAction@+ callback) "
                "const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::RegisterLoopNoHandle), asCALL_GENERIC),
            "Timers::int Register(loop action)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int Register(const TimerDefinition &in definition, TimerLoopAction@+ callback, "
                "TimerHandle@ &out timer) const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::RegisterLoop), asCALL_GENERIC),
            "Timers::int Register(loop action, handle)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int Register(const TimerDefinition &in definition, TimerLoopCallback@+ callback) "
                "const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::RegisterLoopNoHandle), asCALL_GENERIC),
            "Timers::int Register(loop callback)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int Register(const TimerDefinition &in definition, TimerLoopCallback@+ callback, "
                "TimerHandle@ &out timer) const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::RegisterLoop), asCALL_GENERIC),
            "Timers::int Register(loop callback, handle)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int After(double delayMs, TimerAction@+ callback, const string &in name = \"\") "
                "const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::AfterNoHandle), asCALL_GENERIC),
            "Timers::int After(action)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int After(double delayMs, TimerAction@+ callback, TimerHandle@ &out timer, const "
                "string &in name = \"\") const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::AfterWithHandle), asCALL_GENERIC),
            "Timers::int After(action, handle)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int After(double delayMs, TimerCallback@+ callback, const string &in name = "
                "\"\") const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::AfterNoHandle), asCALL_GENERIC),
            "Timers::int After(callback)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int After(double delayMs, TimerCallback@+ callback, TimerHandle@ &out timer, "
                "const string &in name = \"\") const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::AfterWithHandle), asCALL_GENERIC),
            "Timers::int After(callback, handle)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int AfterTicks(uint64 ticks, TimerAction@+ callback, const string &in name = "
                "\"\") const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::AfterTicksNoHandle), asCALL_GENERIC),
            "Timers::int AfterTicks(action)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int AfterTicks(uint64 ticks, TimerAction@+ callback, TimerHandle@ &out timer, "
                "const string &in name = \"\") const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::AfterTicksWithHandle), asCALL_GENERIC),
            "Timers::int AfterTicks(action, handle)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int AfterTicks(uint64 ticks, TimerCallback@+ callback, const string &in name = "
                "\"\") const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::AfterTicksNoHandle), asCALL_GENERIC),
            "Timers::int AfterTicks(callback)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int AfterTicks(uint64 ticks, TimerCallback@+ callback, TimerHandle@ &out timer, "
                "const string &in name = \"\") const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::AfterTicksWithHandle), asCALL_GENERIC),
            "Timers::int AfterTicks(callback, handle)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int Every(double delayMs, TimerLoopAction@+ callback, const string &in name = "
                "\"\") const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::EveryNoHandle), asCALL_GENERIC),
            "Timers::int Every(action)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int Every(double delayMs, TimerLoopAction@+ callback, TimerHandle@ &out timer, "
                "const string &in name = \"\") const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::EveryWithHandle), asCALL_GENERIC),
            "Timers::int Every(action, handle)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int Every(double delayMs, TimerLoopCallback@+ callback, const string &in name = "
                "\"\") const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::EveryNoHandle), asCALL_GENERIC),
            "Timers::int Every(callback)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int Every(double delayMs, TimerLoopCallback@+ callback, TimerHandle@ &out timer, "
                "const string &in name = \"\") const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::EveryWithHandle), asCALL_GENERIC),
            "Timers::int Every(callback, handle)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int EveryTicks(uint64 ticks, TimerLoopAction@+ callback, const string &in name = "
                "\"\") const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::EveryTicksNoHandle), asCALL_GENERIC),
            "Timers::int EveryTicks(action)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int EveryTicks(uint64 ticks, TimerLoopAction@+ callback, TimerHandle@ &out "
                "timer, const string &in name = \"\") const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::EveryTicksWithHandle), asCALL_GENERIC),
            "Timers::int EveryTicks(action, handle)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int EveryTicks(uint64 ticks, TimerLoopCallback@+ callback, const string &in name "
                "= \"\") const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::EveryTicksNoHandle), asCALL_GENERIC),
            "Timers::int EveryTicks(callback)");
    REQUIRE(engine->RegisterObjectMethod(
                "Timers",
                "int EveryTicks(uint64 ticks, TimerLoopCallback@+ callback, TimerHandle@ &out "
                "timer, const string &in name = \"\") const",
                BML_AS_GENERIC_METHOD(&ScriptTimersView::EveryTicksWithHandle), asCALL_GENERIC),
            "Timers::int EveryTicks(callback, handle)");
    REQUIRE(engine->RegisterObjectMethod("Commands", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ScriptCommandsView::IsValid),
                                         asCALL_GENERIC),
            "Commands::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod(
                "Commands",
                "int Register(const string &in name, const string &in description, "
                "CommandAction@+ execute) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandsView::RegisterShortNoHandle), asCALL_GENERIC),
            "Commands::int Register(short action)");
    REQUIRE(engine->RegisterObjectMethod(
                "Commands",
                "int Register(const string &in name, const string &in description, "
                "CommandAction@+ execute, CommandHandle@ &out command) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandsView::RegisterShortWithHandle),
                asCALL_GENERIC),
            "Commands::int Register(short action, handle)");
    REQUIRE(engine->RegisterObjectMethod(
                "Commands",
                "int Register(const string &in name, const string &in description, "
                "CommandHandler@+ execute) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandsView::RegisterShortNoHandle), asCALL_GENERIC),
            "Commands::int Register(short handler)");
    REQUIRE(engine->RegisterObjectMethod(
                "Commands",
                "int Register(const string &in name, const string &in description, "
                "CommandHandler@+ execute, CommandHandle@ &out command) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandsView::RegisterShortWithHandle),
                asCALL_GENERIC),
            "Commands::int Register(short handler, handle)");
    REQUIRE(engine->RegisterObjectMethod(
                "Commands",
                "int Register(const CommandDefinition &in definition, CommandAction@+ execute, "
                "CommandComplete@+ complete = null) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandsView::RegisterNoHandle), asCALL_GENERIC),
            "Commands::int Register(action)");
    REQUIRE(engine->RegisterObjectMethod(
                "Commands",
                "int Register(const CommandDefinition &in definition, CommandAction@+ execute, "
                "CommandHandle@ &out command, CommandComplete@+ complete = null) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandsView::Register), asCALL_GENERIC),
            "Commands::int Register(action, handle)");
    REQUIRE(engine->RegisterObjectMethod(
                "Commands",
                "int Register(const CommandDefinition &in definition, CommandHandler@+ execute, "
                "CommandComplete@+ complete = null) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandsView::RegisterNoHandle), asCALL_GENERIC),
            "Commands::int Register(handler)");
    REQUIRE(engine->RegisterObjectMethod(
                "Commands",
                "int Register(const CommandDefinition &in definition, CommandHandler@+ execute, "
                "CommandHandle@ &out command, CommandComplete@+ complete = null) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandsView::Register), asCALL_GENERIC),
            "Commands::int Register(handler, handle)");
    REQUIRE(engine->RegisterObjectMethod(
                "Commands", "int Find(const string &in name, CommandInfo &out info) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandsView::Find), asCALL_GENERIC),
            "Commands::int Find");
    REQUIRE(engine->RegisterObjectMethod(
                "Commands", "int List(CommandList@ &out commands) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandsView::List), asCALL_GENERIC),
            "Commands::int List");
    REQUIRE(engine->RegisterObjectMethod(
                "Commands", "int Execute(const string &in line, int &out commandStatus) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandsView::Execute), asCALL_GENERIC),
            "Commands::int Execute");
    REQUIRE(engine->RegisterObjectMethod("ModRef", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ModRef::IsValid), asCALL_GENERIC),
            "ModRef::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod("ModRef", "int Read(ModInfo &out info) const",
                                         BML_AS_GENERIC_METHOD(&ModRef::Read), asCALL_GENERIC),
            "ModRef::int Read");
    REQUIRE(engine->RegisterObjectMethod(
                "ModRef", "int CheckDependencies(bool &out satisfied) const",
                BML_AS_GENERIC_METHOD(&ModRef::CheckDependencies), asCALL_GENERIC),
            "ModRef::int CheckDependencies");
    REQUIRE(engine->RegisterObjectMethod("ModList", "uint get_Length() const",
                                         BML_AS_GENERIC_METHOD(&ScriptModList::Length),
                                         asCALL_GENERIC),
            "ModList::uint get_Length");
    REQUIRE(engine->RegisterObjectMethod("ModList", "bool get_IsEmpty() const",
                                         BML_AS_GENERIC_METHOD(&ScriptModList::IsEmpty),
                                         asCALL_GENERIC),
            "ModList::bool get_IsEmpty");
    REQUIRE(engine->RegisterObjectMethod(
                "ModList", "int Get(uint index, ModInfo &out mod) const",
                BML_AS_GENERIC_METHOD(&ScriptModList::Get), asCALL_GENERIC),
            "ModList::int Get");
    REQUIRE(engine->RegisterObjectMethod(
                "ModList", "ModInfo opIndex(uint index) const",
                BML_AS_GENERIC_METHOD(&ScriptModList::OpIndex), asCALL_GENERIC),
            "ModList::opIndex");
    REQUIRE(engine->RegisterObjectMethod("CommandList", "uint get_Length() const",
                                         BML_AS_GENERIC_METHOD(&ScriptCommandList::Length),
                                         asCALL_GENERIC),
            "CommandList::uint get_Length");
    REQUIRE(engine->RegisterObjectMethod("CommandList", "bool get_IsEmpty() const",
                                         BML_AS_GENERIC_METHOD(&ScriptCommandList::IsEmpty),
                                         asCALL_GENERIC),
            "CommandList::bool get_IsEmpty");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandList", "int Get(uint index, CommandInfo &out command) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandList::Get), asCALL_GENERIC),
            "CommandList::int Get");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandList", "CommandInfo opIndex(uint index) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandList::OpIndex), asCALL_GENERIC),
            "CommandList::opIndex");
    REQUIRE(engine->RegisterObjectMethod("TimerHandle", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ScriptTimerRef::IsValid),
                                         asCALL_GENERIC),
            "TimerHandle::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod("TimerHandle", "int Read(TimerInfo &out info) const",
                                         BML_AS_GENERIC_METHOD(&ScriptTimerRef::Read),
                                         asCALL_GENERIC),
            "TimerHandle::int Read");
    REQUIRE(engine->RegisterObjectMethod("TimerHandle", "int Pause()",
                                         BML_AS_GENERIC_METHOD(&ScriptTimerRef::Pause),
                                         asCALL_GENERIC),
            "TimerHandle::int Pause");
    REQUIRE(engine->RegisterObjectMethod("TimerHandle", "int Resume()",
                                         BML_AS_GENERIC_METHOD(&ScriptTimerRef::Resume),
                                         asCALL_GENERIC),
            "TimerHandle::int Resume");
    REQUIRE(engine->RegisterObjectMethod("TimerHandle", "int Cancel()",
                                         BML_AS_GENERIC_METHOD(&ScriptTimerRef::Cancel),
                                         asCALL_GENERIC),
            "TimerHandle::int Cancel");
    REQUIRE(engine->RegisterObjectMethod("TimerEvent", "int Read(TimerInfo &out info) const",
                                         BML_AS_GENERIC_METHOD(&ScriptTimerEventView::Read),
                                         asCALL_GENERIC),
            "TimerEvent::int Read");
    REQUIRE(engine->RegisterObjectMethod("CommandHandle", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ScriptCommandRef::IsValid),
                                         asCALL_GENERIC),
            "CommandHandle::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod("CommandHandle", "int Read(CommandInfo &out info) const",
                                         BML_AS_GENERIC_METHOD(&ScriptCommandRef::Read),
                                         asCALL_GENERIC),
            "CommandHandle::int Read");
    REQUIRE(engine->RegisterObjectMethod("CommandHandle", "int SetEnabled(bool enabled)",
                                         BML_AS_GENERIC_METHOD(&ScriptCommandRef::SetEnabled),
                                         asCALL_GENERIC),
            "CommandHandle::int SetEnabled");
    REQUIRE(engine->RegisterObjectMethod("CommandHandle", "int Cancel()",
                                         BML_AS_GENERIC_METHOD(&ScriptCommandRef::Unregister),
                                         asCALL_GENERIC),
            "CommandHandle::int Cancel");
    REQUIRE(engine->RegisterObjectMethod("CommandCall", "string get_Name() const",
                                         BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::GetName),
                                         asCALL_GENERIC),
            "CommandCall::string get_Name");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandCall", "string get_InvokedAs() const",
                BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::GetInvokedAs), asCALL_GENERIC),
            "CommandCall::string get_InvokedAs");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandCall", "uint get_ArgumentCount() const",
                BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::GetArgumentCount), asCALL_GENERIC),
            "CommandCall::uint get_ArgumentCount");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandCall", "int ReadArgument(uint index, string &out argument) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::ReadArgument), asCALL_GENERIC),
            "CommandCall::int ReadArgument");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandCall", "string GetArg(uint index) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::GetArg), asCALL_GENERIC),
            "CommandCall::string GetArg");
    REQUIRE(engine->RegisterObjectMethod("CommandCall", "bool HasInput() const",
                                         BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::HasInput),
                                         asCALL_GENERIC),
            "CommandCall::bool HasInput");
    REQUIRE(engine->RegisterObjectMethod("CommandCall", "string get_Input() const",
                                         BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::GetInput),
                                         asCALL_GENERIC),
            "CommandCall::string get_Input");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandCall", "int Write(const string &in text) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::Write), asCALL_GENERIC),
            "CommandCall::int Write");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandCall", "void Reply(const string &in text) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::Reply), asCALL_GENERIC),
            "CommandCall::void Reply");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandCall", "void ReplyRaw(const string &in text) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::ReplyRaw), asCALL_GENERIC),
            "CommandCall::void ReplyRaw");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandCall", "bool BorrowContext(Context &out context) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::BorrowContext), asCALL_GENERIC),
            "CommandCall::bool BorrowContext");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandCompletionRequest", "string get_Name() const",
                BML_AS_GENERIC_METHOD(&ScriptCommandCompletionRequest::GetName), asCALL_GENERIC),
            "CommandCompletionRequest::string get_Name");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandCompletionRequest", "string get_InvokedAs() const",
                BML_AS_GENERIC_METHOD(&ScriptCommandCompletionRequest::GetInvokedAs),
                asCALL_GENERIC),
            "CommandCompletionRequest::string get_InvokedAs");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandCompletionRequest", "uint get_ArgumentCount() const",
                BML_AS_GENERIC_METHOD(&ScriptCommandCompletionRequest::GetArgumentCount),
                asCALL_GENERIC),
            "CommandCompletionRequest::uint get_ArgumentCount");
    REQUIRE(
        engine->RegisterObjectMethod(
            "CommandCompletionRequest", "int ReadArgument(uint index, string &out argument) const",
            BML_AS_GENERIC_METHOD(&ScriptCommandCompletionRequest::ReadArgument), asCALL_GENERIC),
        "CommandCompletionRequest::int ReadArgument");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandCompletionRequest", "uint get_ActiveArgument() const",
                BML_AS_GENERIC_METHOD(&ScriptCommandCompletionRequest::GetActiveArgument),
                asCALL_GENERIC),
            "CommandCompletionRequest::uint get_ActiveArgument");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandCompletionRequest", "string get_Prefix() const",
                BML_AS_GENERIC_METHOD(&ScriptCommandCompletionRequest::GetPrefix), asCALL_GENERIC),
            "CommandCompletionRequest::string get_Prefix");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandCompletion", "int Add(const string &in candidate) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandCompletion::Add), asCALL_GENERIC),
            "CommandCompletion::int Add");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandCompletion", "int ReadCount(uint &out count) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandCompletion::ReadCount), asCALL_GENERIC),
            "CommandCompletion::int ReadCount");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandCompletion", "int ReadCandidate(uint index, string &out candidate) const",
                BML_AS_GENERIC_METHOD(&ScriptCommandCompletion::ReadCandidate), asCALL_GENERIC),
            "CommandCompletion::int ReadCandidate");
    REQUIRE(engine->RegisterObjectMethod(
                "KeyState", "uint get_Key() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_InputKeyState, uint32_t, &BML_InputKeyState::Key>>(),
                asCALL_GENERIC),
            "KeyState::Key");
    REQUIRE(
        engine->RegisterObjectMethod("KeyState", "bool get_Down() const",
                                     ScriptStringInterop::GenericObjectFirstFunctionPtr<
                                         &GetBool<BML_InputKeyState, &BML_InputKeyState::Down>>(),
                                     asCALL_GENERIC),
        "KeyState::Down");
    REQUIRE(engine->RegisterObjectMethod("KeyState", "bool get_Up() const",
                                         ScriptStringInterop::GenericObjectFirstFunctionPtr<
                                             &GetBool<BML_InputKeyState, &BML_InputKeyState::Up>>(),
                                         asCALL_GENERIC),
            "KeyState::Up");
    REQUIRE(engine->RegisterObjectMethod(
                "KeyState", "bool get_Toggled() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetBool<BML_InputKeyState, &BML_InputKeyState::Toggled>>(),
                asCALL_GENERIC),
            "KeyState::Toggled");
    REQUIRE(engine->RegisterObjectMethod(
                "KeyState", "bool get_Pressed() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetBool<BML_InputKeyState, &BML_InputKeyState::Pressed>>(),
                asCALL_GENERIC),
            "KeyState::Pressed");
    REQUIRE(engine->RegisterObjectMethod(
                "KeyState", "bool get_Released() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetBool<BML_InputKeyState, &BML_InputKeyState::Released>>(),
                asCALL_GENERIC),
            "KeyState::Released");
    REQUIRE(engine->RegisterObjectMethod(
                "KeyState", "uint get_DownTimestampMs() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_InputKeyState, uint32_t, &BML_InputKeyState::DownTimestampMs>>(),
                asCALL_GENERIC),
            "KeyState::DownTimestampMs");
    REQUIRE(
        engine->RegisterObjectMethod(
            "KeyState", "uint get_ToggledTimestampMs() const",
            ScriptStringInterop::GenericObjectFirstFunctionPtr<
                &GetField<BML_InputKeyState, uint32_t, &BML_InputKeyState::ToggledTimestampMs>>(),
            asCALL_GENERIC),
        "KeyState::ToggledTimestampMs");
    REQUIRE(engine->RegisterObjectMethod(
                "KeyEvent", "uint get_Key() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_InputKeyEvent, uint32_t, &BML_InputKeyEvent::Key>>(),
                asCALL_GENERIC),
            "KeyEvent::Key");
    REQUIRE(engine->RegisterObjectMethod(
                "KeyEvent", "InputKeyEvent get_State() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_InputKeyEvent, uint32_t, &BML_InputKeyEvent::State>>(),
                asCALL_GENERIC),
            "KeyEvent::State");
    REQUIRE(engine->RegisterObjectMethod(
                "KeyEvent", "uint get_TimestampMs() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_InputKeyEvent, uint32_t, &BML_InputKeyEvent::TimestampMs>>(),
                asCALL_GENERIC),
            "KeyEvent::TimestampMs");
    REQUIRE(engine->RegisterObjectMethod(
                "MouseState", "bool get_Attached() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetBool<BML_InputMouseState, &BML_InputMouseState::Attached>>(),
                asCALL_GENERIC),
            "MouseState::Attached");
    REQUIRE(
        engine->RegisterObjectMethod(
            "MouseState", "Vec2 get_ScreenPosition() const",
            ScriptStringInterop::GenericObjectFirstFunctionPtr<
                &GetField<BML_InputMouseState, BML_Vec2, &BML_InputMouseState::ScreenPosition>>(),
            asCALL_GENERIC),
        "MouseState::ScreenPosition");
    REQUIRE(
        engine->RegisterObjectMethod(
            "MouseState", "Vec2 get_WindowPosition() const",
            ScriptStringInterop::GenericObjectFirstFunctionPtr<
                &GetField<BML_InputMouseState, BML_Vec2, &BML_InputMouseState::WindowPosition>>(),
            asCALL_GENERIC),
        "MouseState::WindowPosition");
    REQUIRE(engine->RegisterObjectMethod(
                "MouseState", "Vec2 get_LastPosition() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_InputMouseState, BML_Vec2, &BML_InputMouseState::LastPosition>>(),
                asCALL_GENERIC),
            "MouseState::LastPosition");
    REQUIRE(
        engine->RegisterObjectMethod(
            "MouseState", "Vec3 get_RelativePosition() const",
            ScriptStringInterop::GenericObjectFirstFunctionPtr<
                &GetField<BML_InputMouseState, BML_Vec3, &BML_InputMouseState::RelativePosition>>(),
            asCALL_GENERIC),
        "MouseState::RelativePosition");
    REQUIRE(engine->RegisterObjectMethod(
                "MouseState", "uint get_DownMask() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_InputMouseState, uint32_t, &BML_InputMouseState::DownMask>>(),
                asCALL_GENERIC),
            "MouseState::DownMask");
    REQUIRE(engine->RegisterObjectMethod(
                "MouseState", "uint get_ClickedMask() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_InputMouseState, uint32_t, &BML_InputMouseState::ClickedMask>>(),
                asCALL_GENERIC),
            "MouseState::ClickedMask");
    REQUIRE(engine->RegisterObjectMethod(
                "MouseState", "uint get_ToggledMask() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_InputMouseState, uint32_t, &BML_InputMouseState::ToggledMask>>(),
                asCALL_GENERIC),
            "MouseState::ToggledMask");
    REQUIRE(engine->RegisterObjectMethod(
                "JoystickState", "bool get_Attached() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetBool<BML_InputJoystickState, &BML_InputJoystickState::Attached>>(),
                asCALL_GENERIC),
            "JoystickState::Attached");
    REQUIRE(
        engine->RegisterObjectMethod(
            "JoystickState", "Vec3 get_Position() const",
            ScriptStringInterop::GenericObjectFirstFunctionPtr<
                &GetField<BML_InputJoystickState, BML_Vec3, &BML_InputJoystickState::Position>>(),
            asCALL_GENERIC),
        "JoystickState::Position");
    REQUIRE(
        engine->RegisterObjectMethod(
            "JoystickState", "Vec3 get_Rotation() const",
            ScriptStringInterop::GenericObjectFirstFunctionPtr<
                &GetField<BML_InputJoystickState, BML_Vec3, &BML_InputJoystickState::Rotation>>(),
            asCALL_GENERIC),
        "JoystickState::Rotation");
    REQUIRE(
        engine->RegisterObjectMethod(
            "JoystickState", "Vec2 get_Sliders() const",
            ScriptStringInterop::GenericObjectFirstFunctionPtr<
                &GetField<BML_InputJoystickState, BML_Vec2, &BML_InputJoystickState::Sliders>>(),
            asCALL_GENERIC),
        "JoystickState::Sliders");
    REQUIRE(engine->RegisterObjectMethod(
                "JoystickState", "float get_PointOfViewAngle() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<&GetField<
                    BML_InputJoystickState, float, &BML_InputJoystickState::PointOfViewAngle>>(),
                asCALL_GENERIC),
            "JoystickState::PointOfViewAngle");
    REQUIRE(
        engine->RegisterObjectMethod(
            "JoystickState", "uint get_Buttons() const",
            ScriptStringInterop::GenericObjectFirstFunctionPtr<
                &GetField<BML_InputJoystickState, uint32_t, &BML_InputJoystickState::Buttons>>(),
            asCALL_GENERIC),
        "JoystickState::Buttons");
    REQUIRE(engine->RegisterObjectMethod(
                "CursorState", "bool get_Visible() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetBool<BML_InputCursorState, &BML_InputCursorState::Visible>>(),
                asCALL_GENERIC),
            "CursorState::Visible");
    REQUIRE(engine->RegisterObjectMethod(
                "CursorState", "CursorPointer get_Shape() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_InputCursorState, uint32_t, &BML_InputCursorState::Shape>>(),
                asCALL_GENERIC),
            "CursorState::Shape");
    REQUIRE(engine->RegisterObjectMethod(
                "TimerDefinition", "string get_Name() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<ScriptTimerDefinition, std::string, &ScriptTimerDefinition::Name>>(),
                asCALL_GENERIC),
            "TimerDefinition::Name");
    REQUIRE(engine->RegisterObjectMethod("TimerDefinition", "void set_Name(const string &in)",
                                         BML_AS_STRING_FIELD_SETTER(ScriptTimerDefinition, Name),
                                         asCALL_GENERIC),
            "TimerDefinition::Name setter");
    REQUIRE(engine->RegisterObjectMethod(
                "TimerDefinition", "TimerType get_Type() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<ScriptTimerDefinition, uint32_t, &ScriptTimerDefinition::Type>>(),
                asCALL_GENERIC),
            "TimerDefinition::Type");
    REQUIRE(engine->RegisterObjectMethod(
                "TimerDefinition", "void set_Type(TimerType)",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &SetScalar<ScriptTimerDefinition, uint32_t, &ScriptTimerDefinition::Type>>(),
                asCALL_GENERIC),
            "TimerDefinition::Type setter");
    REQUIRE(engine->RegisterObjectMethod(
                "TimerDefinition", "TimerTimeBase get_TimeBase() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<ScriptTimerDefinition, uint32_t, &ScriptTimerDefinition::TimeBase>>(),
                asCALL_GENERIC),
            "TimerDefinition::TimeBase");
    REQUIRE(
        engine->RegisterObjectMethod(
            "TimerDefinition", "void set_TimeBase(TimerTimeBase)",
            ScriptStringInterop::GenericObjectFirstFunctionPtr<
                &SetScalar<ScriptTimerDefinition, uint32_t, &ScriptTimerDefinition::TimeBase>>(),
            asCALL_GENERIC),
        "TimerDefinition::TimeBase setter");
    REQUIRE(engine->RegisterObjectMethod(
                "TimerDefinition", "bool get_StartPaused() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<ScriptTimerDefinition, bool, &ScriptTimerDefinition::StartPaused>>(),
                asCALL_GENERIC),
            "TimerDefinition::StartPaused");
    REQUIRE(engine->RegisterObjectMethod(
                "TimerDefinition", "void set_StartPaused(bool)",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &SetScalar<ScriptTimerDefinition, bool, &ScriptTimerDefinition::StartPaused>>(),
                asCALL_GENERIC),
            "TimerDefinition::StartPaused setter");
    REQUIRE(engine->RegisterObjectMethod(
                "TimerDefinition", "int get_Priority() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<ScriptTimerDefinition, int, &ScriptTimerDefinition::Priority>>(),
                asCALL_GENERIC),
            "TimerDefinition::Priority");
    REQUIRE(engine->RegisterObjectMethod(
                "TimerDefinition", "void set_Priority(int)",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &SetScalar<ScriptTimerDefinition, int, &ScriptTimerDefinition::Priority>>(),
                asCALL_GENERIC),
            "TimerDefinition::Priority setter");
    REQUIRE(engine->RegisterObjectMethod(
                "TimerDefinition", "double get_DelayMs() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<ScriptTimerDefinition, double, &ScriptTimerDefinition::DelayMs>>(),
                asCALL_GENERIC),
            "TimerDefinition::DelayMs");
    REQUIRE(engine->RegisterObjectMethod(
                "TimerDefinition", "void set_DelayMs(double)",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &SetScalar<ScriptTimerDefinition, double, &ScriptTimerDefinition::DelayMs>>(),
                asCALL_GENERIC),
            "TimerDefinition::DelayMs setter");
    REQUIRE(
        engine->RegisterObjectMethod(
            "TimerDefinition", "uint64 get_DelayTicks() const",
            ScriptStringInterop::GenericObjectFirstFunctionPtr<
                &GetField<ScriptTimerDefinition, uint64_t, &ScriptTimerDefinition::DelayTicks>>(),
            asCALL_GENERIC),
        "TimerDefinition::DelayTicks");
    REQUIRE(
        engine->RegisterObjectMethod(
            "TimerDefinition", "void set_DelayTicks(uint64)",
            ScriptStringInterop::GenericObjectFirstFunctionPtr<
                &SetScalar<ScriptTimerDefinition, uint64_t, &ScriptTimerDefinition::DelayTicks>>(),
            asCALL_GENERIC),
        "TimerDefinition::DelayTicks setter");
    REQUIRE(
        engine->RegisterObjectMethod(
            "TimerDefinition", "uint64 get_RepeatCount() const",
            ScriptStringInterop::GenericObjectFirstFunctionPtr<
                &GetField<ScriptTimerDefinition, uint64_t, &ScriptTimerDefinition::RepeatCount>>(),
            asCALL_GENERIC),
        "TimerDefinition::RepeatCount");
    REQUIRE(
        engine->RegisterObjectMethod(
            "TimerDefinition", "void set_RepeatCount(uint64)",
            ScriptStringInterop::GenericObjectFirstFunctionPtr<
                &SetScalar<ScriptTimerDefinition, uint64_t, &ScriptTimerDefinition::RepeatCount>>(),
            asCALL_GENERIC),
        "TimerDefinition::RepeatCount setter");
    REQUIRE(engine->RegisterObjectMethod(
                "TimerInfo", "uint64 get_Handle() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<ScriptTimerInfo, uint64_t, &ScriptTimerInfo::Handle>>(),
                asCALL_GENERIC),
            "TimerInfo::Handle");
    REQUIRE(engine->RegisterObjectMethod(
                "TimerInfo", "string get_Name() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<ScriptTimerInfo, std::string, &ScriptTimerInfo::Name>>(),
                asCALL_GENERIC),
            "TimerInfo::Name");
    REQUIRE(engine->RegisterObjectMethod(
                "TimerInfo", "TimerState get_State() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<ScriptTimerInfo, uint32_t, &ScriptTimerInfo::State>>(),
                asCALL_GENERIC),
            "TimerInfo::State");
    REQUIRE(engine->RegisterObjectMethod(
                "TimerInfo", "TimerType get_Type() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<ScriptTimerInfo, uint32_t, &ScriptTimerInfo::Type>>(),
                asCALL_GENERIC),
            "TimerInfo::Type");
    REQUIRE(engine->RegisterObjectMethod(
                "TimerInfo", "TimerTimeBase get_TimeBase() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<ScriptTimerInfo, uint32_t, &ScriptTimerInfo::TimeBase>>(),
                asCALL_GENERIC),
            "TimerInfo::TimeBase");
    REQUIRE(engine->RegisterObjectMethod(
                "TimerInfo", "uint64 get_CompletedIterations() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<ScriptTimerInfo, uint64_t, &ScriptTimerInfo::CompletedIterations>>(),
                asCALL_GENERIC),
            "TimerInfo::CompletedIterations");
    REQUIRE(engine->RegisterObjectMethod(
                "TimerInfo", "int64 get_RemainingIterations() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<ScriptTimerInfo, int64_t, &ScriptTimerInfo::RemainingIterations>>(),
                asCALL_GENERIC),
            "TimerInfo::RemainingIterations");
    REQUIRE(engine->RegisterObjectMethod(
                "TimerInfo", "float get_Progress() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<ScriptTimerInfo, float, &ScriptTimerInfo::Progress>>(),
                asCALL_GENERIC),
            "TimerInfo::Progress");
    REQUIRE(
        engine->RegisterObjectMethod("CommandInfo", "uint64 get_Handle() const",
                                     ScriptStringInterop::GenericObjectFirstFunctionPtr<
                                         &GetField<CommandInfo, uint64_t, &CommandInfo::Handle>>(),
                                     asCALL_GENERIC),
        "CommandInfo::Handle");
    REQUIRE(
        engine->RegisterObjectMethod("CommandInfo", "string get_Name() const",
                                     ScriptStringInterop::GenericObjectFirstFunctionPtr<
                                         &GetField<CommandInfo, std::string, &CommandInfo::Name>>(),
                                     asCALL_GENERIC),
        "CommandInfo::Name");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandInfo", "string get_Alias() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<CommandInfo, std::string, &CommandInfo::Alias>>(),
                asCALL_GENERIC),
            "CommandInfo::Alias");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandInfo", "string get_Description() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<CommandInfo, std::string, &CommandInfo::Description>>(),
                asCALL_GENERIC),
            "CommandInfo::Description");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandInfo", "string get_Usage() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<CommandInfo, std::string, &CommandInfo::Usage>>(),
                asCALL_GENERIC),
            "CommandInfo::Usage");
    REQUIRE(engine->RegisterObjectMethod(
                "CommandInfo", "string get_Category() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<CommandInfo, std::string, &CommandInfo::Category>>(),
                asCALL_GENERIC),
            "CommandInfo::Category");
    REQUIRE(engine->RegisterObjectMethod("CommandInfo", "bool get_Cheat() const",
                                         ScriptStringInterop::GenericObjectFirstFunctionPtr<
                                             &GetField<CommandInfo, bool, &CommandInfo::Cheat>>(),
                                         asCALL_GENERIC),
            "CommandInfo::Cheat");
    REQUIRE(engine->RegisterObjectMethod("CommandInfo", "bool get_Hidden() const",
                                         ScriptStringInterop::GenericObjectFirstFunctionPtr<
                                             &GetField<CommandInfo, bool, &CommandInfo::Hidden>>(),
                                         asCALL_GENERIC),
            "CommandInfo::Hidden");
    REQUIRE(engine->RegisterObjectMethod("CommandInfo", "bool get_Enabled() const",
                                         ScriptStringInterop::GenericObjectFirstFunctionPtr<
                                             &GetField<CommandInfo, bool, &CommandInfo::Enabled>>(),
                                         asCALL_GENERIC),
            "CommandInfo::Enabled");
    REQUIRE(engine->RegisterObjectMethod("HUD", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::IsValid),
                                         asCALL_GENERIC),
            "HUD::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod("HUD", "void ShowMessage(const string &in message) const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::ShowMessage),
                                         asCALL_GENERIC),
            "HUD::void ShowMessage");
    REQUIRE(engine->RegisterObjectMethod("HUD", "int ClearMessages() const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::ClearMessages),
                                         asCALL_GENERIC),
            "HUD::int ClearMessages");
    REQUIRE(engine->RegisterObjectMethod("HUD", "int ReadState(HUDState &out state) const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::ReadState),
                                         asCALL_GENERIC),
            "HUD::int ReadState");
    REQUIRE(engine->RegisterObjectMethod("HUD", "int ConfiguredMode(int &out mode) const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::ConfiguredMode),
                                         asCALL_GENERIC),
            "HUD::int ConfiguredMode");
    REQUIRE(engine->RegisterObjectMethod("HUD", "int EffectiveMode(int &out mode) const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::EffectiveMode),
                                         asCALL_GENERIC),
            "HUD::int EffectiveMode");
    REQUIRE(engine->RegisterObjectMethod("HUD", "int Mode(int &out mode) const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::Mode),
                                         asCALL_GENERIC),
            "HUD::int Mode");
    REQUIRE(engine->RegisterObjectMethod("HUD", "int SetMode(int mode) const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::SetMode),
                                         asCALL_GENERIC),
            "HUD::int SetMode");
    REQUIRE(engine->RegisterObjectMethod("HUD", "int ShowTitle(bool visible) const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::ShowTitle),
                                         asCALL_GENERIC),
            "HUD::int ShowTitle");
    REQUIRE(engine->RegisterObjectMethod("HUD", "int ShowFPS(bool visible) const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::ShowFPS),
                                         asCALL_GENERIC),
            "HUD::int ShowFPS");
    REQUIRE(engine->RegisterObjectMethod("HUD", "int ShowSRTimer(bool visible) const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::ShowSRTimer),
                                         asCALL_GENERIC),
            "HUD::int ShowSRTimer");
    REQUIRE(engine->RegisterObjectMethod("HUD", "int ClearTitleOverride() const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::ClearTitleOverride),
                                         asCALL_GENERIC),
            "HUD::int ClearTitleOverride");
    REQUIRE(engine->RegisterObjectMethod("HUD", "int ClearFPSOverride() const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::ClearFPSOverride),
                                         asCALL_GENERIC),
            "HUD::int ClearFPSOverride");
    REQUIRE(engine->RegisterObjectMethod("HUD", "int ClearSRTimerOverride() const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::ClearSRTimerOverride),
                                         asCALL_GENERIC),
            "HUD::int ClearSRTimerOverride");
    REQUIRE(engine->RegisterObjectMethod("HUD", "int ClearOverrides() const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::ClearOverrides),
                                         asCALL_GENERIC),
            "HUD::int ClearOverrides");
    REQUIRE(engine->RegisterObjectMethod(
                "HUD", "int ReadInputCapture(UIInputCapture &out capture) const",
                BML_AS_GENERIC_METHOD(&ScriptHudView::ReadInputCapture), asCALL_GENERIC),
            "HUD::int ReadInputCapture");
    REQUIRE(engine->RegisterObjectMethod("Menu", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ScriptMenuView::IsValid),
                                         asCALL_GENERIC),
            "Menu::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod(
                "Menu",
                "int RegisterPage(const MenuPageDefinition &in definition, MenuPageDraw@+ draw, "
                "MenuPageEnter@+ enter = null, MenuPageLeave@+ leave = null) const",
                BML_AS_GENERIC_METHOD(&ScriptMenuView::RegisterPageNoHandle), asCALL_GENERIC),
            "Menu::int RegisterPage");
    REQUIRE(engine->RegisterObjectMethod(
                "Menu",
                "int RegisterPage(const MenuPageDefinition &in definition, MenuPageDraw@+ draw, "
                "MenuPageHandle@ &out page, MenuPageEnter@+ enter = null, MenuPageLeave@+ leave = "
                "null) const",
                BML_AS_GENERIC_METHOD(&ScriptMenuView::RegisterPageWithHandle), asCALL_GENERIC),
            "Menu::int RegisterPage(handle)");
    REQUIRE(engine->RegisterObjectMethod("Menu", "int OpenModsMenu() const",
                                         BML_AS_GENERIC_METHOD(&ScriptMenuView::OpenModsMenu),
                                         asCALL_GENERIC),
            "Menu::int OpenModsMenu");
    REQUIRE(engine->RegisterObjectMethod("Menu", "int CloseModsMenu() const",
                                         BML_AS_GENERIC_METHOD(&ScriptMenuView::CloseModsMenu),
                                         asCALL_GENERIC),
            "Menu::int CloseModsMenu");
    REQUIRE(engine->RegisterObjectMethod("Menu", "int OpenMapMenu() const",
                                         BML_AS_GENERIC_METHOD(&ScriptMenuView::OpenMapMenu),
                                         asCALL_GENERIC),
            "Menu::int OpenMapMenu");
    REQUIRE(engine->RegisterObjectMethod("Menu", "int CloseMapMenu() const",
                                         BML_AS_GENERIC_METHOD(&ScriptMenuView::CloseMapMenu),
                                         asCALL_GENERIC),
            "Menu::int CloseMapMenu");
    REQUIRE(engine->SetDefaultNamespace("BML::Gameplay"), "BML::Gameplay");
    REQUIRE(engine->RegisterObjectMethod("View", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ScriptGameplayView::IsValid),
                                         asCALL_GENERIC),
            "Gameplay::View::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod("View", "bool IsIngame() const",
                                         BML_AS_GENERIC_METHOD(&ScriptGameplayView::IsIngame),
                                         asCALL_GENERIC),
            "Gameplay::View::bool IsIngame");
    REQUIRE(engine->RegisterObjectMethod("View", "bool IsInLevel() const",
                                         BML_AS_GENERIC_METHOD(&ScriptGameplayView::IsInLevel),
                                         asCALL_GENERIC),
            "Gameplay::View::bool IsInLevel");
    REQUIRE(engine->RegisterObjectMethod("View", "bool IsPlaying() const",
                                         BML_AS_GENERIC_METHOD(&ScriptGameplayView::IsPlaying),
                                         asCALL_GENERIC),
            "Gameplay::View::bool IsPlaying");
    REQUIRE(engine->RegisterObjectMethod("View", "bool IsPaused() const",
                                         BML_AS_GENERIC_METHOD(&ScriptGameplayView::IsPaused),
                                         asCALL_GENERIC),
            "Gameplay::View::bool IsPaused");
    REQUIRE(engine->RegisterObjectMethod(
                "View", "int ReadState(BML::Gameplay::State &out state) const",
                BML_AS_GENERIC_METHOD(&ScriptGameplayView::ReadState), asCALL_GENERIC),
            "Gameplay::View::int ReadState");
    REQUIRE(engine->RegisterObjectMethod(
                "View", "int ReadCheatEnabled(bool &out enabled) const",
                BML_AS_GENERIC_METHOD(&ScriptGameplayView::ReadCheatEnabled), asCALL_GENERIC),
            "Gameplay::View::int ReadCheatEnabled");
    REQUIRE(engine->RegisterObjectMethod(
                "View", "int EnableCheat(bool enabled) const",
                BML_AS_GENERIC_METHOD(&ScriptGameplayView::EnableCheat), asCALL_GENERIC),
            "Gameplay::View::int EnableCheat");
    REQUIRE(engine->RegisterObjectMethod("View", "int ExitGame() const",
                                         BML_AS_GENERIC_METHOD(&ScriptGameplayView::ExitGame),
                                         asCALL_GENERIC),
            "Gameplay::View::int ExitGame");
    REQUIRE(engine->RegisterObjectMethod(
                "View", "int RegisterBallType(const BML::Gameplay::BallTypeDefinition &in definition) const",
                BML_AS_GENERIC_METHOD(&ScriptGameplayView::RegisterBallType), asCALL_GENERIC),
            "Gameplay::View::int RegisterBallType");
    REQUIRE(engine->RegisterObjectMethod(
                "View", "int RegisterFloorType(const BML::Gameplay::FloorTypeDefinition &in definition) const",
                BML_AS_GENERIC_METHOD(&ScriptGameplayView::RegisterFloorType), asCALL_GENERIC),
            "Gameplay::View::int RegisterFloorType");
    REQUIRE(engine->RegisterObjectMethod(
                "View", "int RegisterModulBall(const BML::Gameplay::ModulBallDefinition &in definition) const",
                BML_AS_GENERIC_METHOD(&ScriptGameplayView::RegisterModulBall), asCALL_GENERIC),
            "Gameplay::View::int RegisterModulBall");
    REQUIRE(engine->RegisterObjectMethod(
                "View", "int RegisterModulConvex(const BML::Gameplay::ModulConvexDefinition &in definition) const",
                BML_AS_GENERIC_METHOD(&ScriptGameplayView::RegisterModulConvex), asCALL_GENERIC),
            "Gameplay::View::int RegisterModulConvex");
    REQUIRE(engine->RegisterObjectMethod(
                "View", "int RegisterTrafo(const BML::Gameplay::TrafoDefinition &in definition) const",
                BML_AS_GENERIC_METHOD(&ScriptGameplayView::RegisterTrafo), asCALL_GENERIC),
            "Gameplay::View::int RegisterTrafo");
    REQUIRE(engine->RegisterObjectMethod(
                "View", "int RegisterModul(const BML::Gameplay::ModulDefinition &in definition) const",
                BML_AS_GENERIC_METHOD(&ScriptGameplayView::RegisterModul), asCALL_GENERIC),
            "Gameplay::View::int RegisterModul");
    REQUIRE(engine->SetDefaultNamespace("BML::Scene"), "BML::Scene");
    REQUIRE(engine->RegisterObjectMethod("View", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ScriptSceneView::IsValid),
                                         asCALL_GENERIC),
            "Scene::View::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod(
                "View", "int FindObject(const string &in name, BML::ObjectRef &out object) const",
                BML_AS_GENERIC_METHOD(&ScriptSceneView::FindObject), asCALL_GENERIC),
            "Scene::View::int FindObject");
    REQUIRE(engine->RegisterObjectMethod(
                "View",
                "int FindObject(const string &in name, int classId, BML::ObjectRef &out object) const",
                BML_AS_GENERIC_METHOD(&ScriptSceneView::FindObjectOfClass), asCALL_GENERIC),
            "Scene::View::int FindObject(classId)");
    REQUIRE(engine->RegisterObjectMethod(
                "View",
                "int ReadObject(const BML::ObjectRef &in object, BML::Scene::ObjectInfo &out info) const",
                BML_AS_GENERIC_METHOD(&ScriptSceneView::ReadObject), asCALL_GENERIC),
            "Scene::View::int ReadObject");
    REQUIRE(engine->RegisterObjectMethod(
                "View",
                "int ReadEntityTransform(const BML::ObjectRef &in object, BML::Scene::EntityTransform "
                "&out transform) const",
                BML_AS_GENERIC_METHOD(&ScriptSceneView::ReadEntityTransform), asCALL_GENERIC),
            "Scene::View::int ReadEntityTransform");
    REQUIRE(engine->RegisterObjectMethod(
                "View", "int SetIC(const BML::ObjectRef &in object, bool hierarchy = false) const",
                BML_AS_GENERIC_METHOD(&ScriptSceneView::SetIC), asCALL_GENERIC),
            "Scene::View::int SetIC");
    REQUIRE(engine->RegisterObjectMethod(
                "View", "int RestoreIC(const BML::ObjectRef &in object, bool hierarchy = false) const",
                BML_AS_GENERIC_METHOD(&ScriptSceneView::RestoreIC), asCALL_GENERIC),
            "Scene::View::int RestoreIC");
    REQUIRE(engine->RegisterObjectMethod(
                "View",
                "int Show(const BML::ObjectRef &in object, BML::ShowOption option, bool hierarchy = false) const",
                BML_AS_GENERIC_METHOD(&ScriptSceneView::Show), asCALL_GENERIC),
            "Scene::View::int Show");
    REQUIRE(engine->RegisterObjectMethod("View", "int SkipNextRender() const",
                                         BML_AS_GENERIC_METHOD(&ScriptSceneView::SkipNextRender),
                                         asCALL_GENERIC),
            "Scene::View::int SkipNextRender");
    REQUIRE(engine->RegisterObjectMethod(
                "View", "int SetWidescreenAdjustment(bool enabled) const",
                BML_AS_GENERIC_METHOD(&ScriptSceneView::SetWidescreenAdjustment), asCALL_GENERIC),
            "Scene::View::int SetWidescreenAdjustment");
    REQUIRE(engine->SetDefaultNamespace("BML::Speedrun"), "BML::Speedrun");
    REQUIRE(engine->RegisterObjectMethod("View", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ScriptSpeedrunView::IsValid),
                                         asCALL_GENERIC),
            "Speedrun::View::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod(
                "View",
                "int ReadTimerState(BML::Speedrun::TimerState &out state) const",
                BML_AS_GENERIC_METHOD(&ScriptSpeedrunView::ReadTimerState), asCALL_GENERIC),
            "Speedrun::View::int ReadTimerState");
    REQUIRE(engine->RegisterObjectMethod("View", "int Elapsed(float &out elapsedMs) const",
                                         BML_AS_GENERIC_METHOD(&ScriptSpeedrunView::Elapsed),
                                         asCALL_GENERIC),
            "Speedrun::View::int Elapsed");
    REQUIRE(engine->RegisterObjectMethod("View", "int SetVisible(bool visible) const",
                                         BML_AS_GENERIC_METHOD(&ScriptSpeedrunView::SetVisible),
                                         asCALL_GENERIC),
            "Speedrun::View::int SetVisible");
    REQUIRE(engine->RegisterObjectMethod(
                "View", "int ClearVisibleOverride() const",
                BML_AS_GENERIC_METHOD(&ScriptSpeedrunView::ClearVisibleOverride), asCALL_GENERIC),
            "Speedrun::View::int ClearVisibleOverride");
    REQUIRE(engine->RegisterObjectMethod("View", "int Start() const",
                                         BML_AS_GENERIC_METHOD(&ScriptSpeedrunView::Start),
                                         asCALL_GENERIC),
            "Speedrun::View::int Start");
    REQUIRE(engine->RegisterObjectMethod("View", "int Pause() const",
                                         BML_AS_GENERIC_METHOD(&ScriptSpeedrunView::Pause),
                                         asCALL_GENERIC),
            "Speedrun::View::int Pause");
    REQUIRE(engine->RegisterObjectMethod("View", "int Reset() const",
                                         BML_AS_GENERIC_METHOD(&ScriptSpeedrunView::Reset),
                                         asCALL_GENERIC),
            "Speedrun::View::int Reset");
    REQUIRE(engine->SetDefaultNamespace("BML::Time"), "BML::Time");
    REQUIRE(engine->RegisterObjectMethod("View", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ScriptTimeView::IsValid),
                                         asCALL_GENERIC),
            "Time::View::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod(
                "View", "int ReadClock(BML::Time::Clock &out clock) const",
                BML_AS_GENERIC_METHOD(&ScriptTimeView::ReadClock), asCALL_GENERIC),
            "Time::View::int ReadClock");
    REQUIRE(engine->SetDefaultNamespace("BML"), "BML");
    REQUIRE(engine->RegisterObjectMethod("Mods", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ScriptModsView::IsValid),
                                         asCALL_GENERIC),
            "Mods::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod("Mods", "string Id() const",
                                         BML_AS_GENERIC_METHOD(&ScriptModsView::Id),
                                         asCALL_GENERIC),
            "Mods::string Id");
    REQUIRE(engine->RegisterObjectMethod("Mods", "int Owner(ModRef@ &out mod) const",
                                         BML_AS_GENERIC_METHOD(&ScriptModsView::Owner),
                                         asCALL_GENERIC),
            "Mods::int Owner");
    REQUIRE(engine->RegisterObjectMethod("Mods", "int Self(ModInfo &out info) const",
                                         BML_AS_GENERIC_METHOD(&ScriptModsView::Self),
                                         asCALL_GENERIC),
            "Mods::int Self");
    REQUIRE(engine->RegisterObjectMethod("Mods", "int CheckDependencies(bool &out satisfied) const",
                                         BML_AS_GENERIC_METHOD(&ScriptModsView::CheckDependencies),
                                         asCALL_GENERIC),
            "Mods::int CheckDependencies");
    REQUIRE(engine->RegisterObjectMethod(
                "Mods", "int Find(const string &in id, ModRef@ &out mod) const",
                BML_AS_GENERIC_METHOD(&ScriptModsView::Find), asCALL_GENERIC),
            "Mods::int Find");
    REQUIRE(engine->RegisterObjectMethod("Mods", "int List(ModList@ &out mods) const",
                                         BML_AS_GENERIC_METHOD(&ScriptModsView::List),
                                         asCALL_GENERIC),
            "Mods::int List");
    REQUIRE(engine->RegisterObjectMethod("Resources", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ScriptResourcesView::IsValid),
                                         asCALL_GENERIC),
            "Resources::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod(
                "Resources", "int GetDirectory(DirectoryType directory, string &out path) const",
                BML_AS_GENERIC_METHOD(&ScriptResourcesView::GetDirectory), asCALL_GENERIC),
            "Resources::int GetDirectory");
    REQUIRE(engine->RegisterObjectMethod(
                "Resources", "int GetPath(const string &in path, string &out absolutePath) const",
                BML_AS_GENERIC_METHOD(&ScriptResourcesView::GetPath), asCALL_GENERIC),
            "Resources::int GetPath");
    REQUIRE(engine->RegisterObjectMethod(
                "Resources", "int Exists(const string &in path, bool &out exists) const",
                BML_AS_GENERIC_METHOD(&ScriptResourcesView::Exists), asCALL_GENERIC),
            "Resources::int Exists");
    REQUIRE(engine->RegisterObjectMethod(
                "Resources", "int ReadBytes(const string &in path, array<uint8> &out bytes) const",
                BML_AS_GENERIC_METHOD(&ScriptResourcesView::ReadBytes), asCALL_GENERIC),
            "Resources::int ReadBytes");
    REQUIRE(engine->RegisterObjectMethod(
                "Resources", "int ReadText(const string &in path, string &out text) const",
                BML_AS_GENERIC_METHOD(&ScriptResourcesView::ReadText), asCALL_GENERIC),
            "Resources::int ReadText");
    REQUIRE(engine->RegisterObjectMethod("DataShare", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ScriptDataShareView::IsValid),
                                         asCALL_GENERIC),
            "DataShare::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod("DataShare", "string get_Scope() const",
                                         BML_AS_GENERIC_METHOD(&ScriptDataShareView::Scope),
                                         asCALL_GENERIC),
            "DataShare::string get_Scope");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int Has(const string &in key, bool &out exists) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::Has), asCALL_GENERIC),
            "DataShare::int Has");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int SizeOf(const string &in key, uint &out size) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::SizeOf), asCALL_GENERIC),
            "DataShare::int SizeOf");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int Remove(const string &in key) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::Remove), asCALL_GENERIC),
            "DataShare::int Remove");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int SetBytes(const string &in key, const array<uint8> &in bytes) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::SetBytes), asCALL_GENERIC),
            "DataShare::int SetBytes");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int ReadBytes(const string &in key, array<uint8> &out bytes) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::ReadBytes), asCALL_GENERIC),
            "DataShare::int ReadBytes");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int SetString(const string &in key, const string &in value) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::SetString), asCALL_GENERIC),
            "DataShare::int SetString");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int ReadString(const string &in key, string &out value) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::ReadString), asCALL_GENERIC),
            "DataShare::int ReadString");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int SetBool(const string &in key, bool value) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::SetScalar<bool>), asCALL_GENERIC),
            "DataShare::int SetBool");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int ReadBool(const string &in key, bool &out value) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::ReadScalar<bool>), asCALL_GENERIC),
            "DataShare::int ReadBool");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int SetInt(const string &in key, int value) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::SetScalar<int32_t>), asCALL_GENERIC),
            "DataShare::int SetInt");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int ReadInt(const string &in key, int &out value) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::ReadScalar<int32_t>), asCALL_GENERIC),
            "DataShare::int ReadInt");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int SetInt64(const string &in key, int64 value) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::SetScalar<int64_t>), asCALL_GENERIC),
            "DataShare::int SetInt64");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int ReadInt64(const string &in key, int64 &out value) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::ReadScalar<int64_t>), asCALL_GENERIC),
            "DataShare::int ReadInt64");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int SetUInt(const string &in key, uint value) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::SetScalar<uint32_t>), asCALL_GENERIC),
            "DataShare::int SetUInt");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int ReadUInt(const string &in key, uint &out value) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::ReadScalar<uint32_t>), asCALL_GENERIC),
            "DataShare::int ReadUInt");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int SetUInt64(const string &in key, uint64 value) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::SetScalar<uint64_t>), asCALL_GENERIC),
            "DataShare::int SetUInt64");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int ReadUInt64(const string &in key, uint64 &out value) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::ReadScalar<uint64_t>), asCALL_GENERIC),
            "DataShare::int ReadUInt64");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int SetFloat(const string &in key, float value) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::SetScalar<float>), asCALL_GENERIC),
            "DataShare::int SetFloat");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int ReadFloat(const string &in key, float &out value) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::ReadScalar<float>), asCALL_GENERIC),
            "DataShare::int ReadFloat");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int SetDouble(const string &in key, double value) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::SetScalar<double>), asCALL_GENERIC),
            "DataShare::int SetDouble");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare", "int ReadDouble(const string &in key, double &out value) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::ReadScalar<double>), asCALL_GENERIC),
            "DataShare::int ReadDouble");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare",
                "int RequestOnce(const string &in key, DataShareCallback@+ callback) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::RequestOnce1), asCALL_GENERIC),
            "DataShare::int RequestOnce");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare",
                "int RequestOnce(const string &in key, DataShareCallback@+ callback, "
                "DataShareHandle@ &out handle) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::RequestOnce2), asCALL_GENERIC),
            "DataShare::int RequestOnce(handle)");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare",
                "int RequestOnce(const string &in key, DataShareCallback@+ callback, "
                "DataShareHandle@ &out handle, DataShareOutcome &out outcome) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::RequestOnce3), asCALL_GENERIC),
            "DataShare::int RequestOnce(handle, outcome)");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare",
                "int Watch(const string &in key, DataShareCallback@+ callback, "
                "bool emitInitial = false) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::Watch1), asCALL_GENERIC),
            "DataShare::int Watch");
    REQUIRE(engine->RegisterObjectMethod(
                "DataShare",
                "int Watch(const string &in key, DataShareCallback@+ callback, "
                "DataShareHandle@ &out handle, bool emitInitial = false) const",
                BML_AS_GENERIC_METHOD(&ScriptDataShareView::Watch2), asCALL_GENERIC),
            "DataShare::int Watch(handle)");
    REQUIRE(engine->RegisterObjectMethod("Context", "bool IsValid() const",
                                         BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&ContextValid),
                                         asCALL_GENERIC),
            "Context::bool IsValid");
    REQUIRE(engine->RegisterObjectMethod(
                "Context", "Log@ Log() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &ContextService<ScriptLogView, &ScriptRuntimeScope::Log>>(),
                asCALL_GENERIC),
            "Context::Log@ Log");
    REQUIRE(engine->RegisterObjectMethod(
                "Context", "Config@ Config() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &ContextService<ScriptConfigView, &ScriptRuntimeScope::Config>>(),
                asCALL_GENERIC),
            "Context::Config@ Config");
    REQUIRE(engine->RegisterObjectMethod(
                "Context", "Input@ Input() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &ContextService<ScriptInputView, &ScriptRuntimeScope::Input>>(),
                asCALL_GENERIC),
            "Context::Input@ Input");
    REQUIRE(engine->RegisterObjectMethod(
                "Context", "Events@ Events() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &ContextService<ScriptEventsView, &ScriptRuntimeScope::Events>>(),
                asCALL_GENERIC),
            "Context::Events@ Events");
    REQUIRE(engine->RegisterObjectMethod(
                "Context", "Timers@ Timers() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &ContextService<ScriptTimersView, &ScriptRuntimeScope::Timers>>(),
                asCALL_GENERIC),
            "Context::Timers@ Timers");
    REQUIRE(engine->RegisterObjectMethod(
                "Context", "Commands@ Commands() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &ContextService<ScriptCommandsView, &ScriptRuntimeScope::Commands>>(),
                asCALL_GENERIC),
            "Context::Commands@ Commands");
    REQUIRE(engine->RegisterObjectMethod(
                "Context", "HUD@ HUD() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &ContextService<ScriptHudView, &ScriptRuntimeScope::HUD>>(),
                asCALL_GENERIC),
            "Context::HUD@ HUD");
    REQUIRE(engine->RegisterObjectMethod(
                "Context", "Menu@ Menu() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &ContextService<ScriptMenuView, &ScriptRuntimeScope::Menu>>(),
                asCALL_GENERIC),
            "Context::Menu@ Menu");
    REQUIRE(engine->RegisterObjectMethod(
                "Context", "BML::Gameplay::View@ Gameplay() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &ContextService<ScriptGameplayView, &ScriptRuntimeScope::Gameplay>>(),
                asCALL_GENERIC),
            "Context::Gameplay::View@ Gameplay");
    REQUIRE(engine->RegisterObjectMethod(
                "Context", "BML::Scene::View@ Scene() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &ContextService<ScriptSceneView, &ScriptRuntimeScope::Scene>>(),
                asCALL_GENERIC),
            "Context::Scene::View@ Scene");
    REQUIRE(engine->RegisterObjectMethod(
                "Context", "BML::Speedrun::View@ Speedrun() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &ContextService<ScriptSpeedrunView, &ScriptRuntimeScope::Speedrun>>(),
                asCALL_GENERIC),
            "Context::Speedrun::View@ Speedrun");
    REQUIRE(engine->RegisterObjectMethod(
                "Context", "BML::Time::View@ Time() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &ContextService<ScriptTimeView, &ScriptRuntimeScope::Time>>(),
                asCALL_GENERIC),
            "Context::Time::View@ Time");
    REQUIRE(engine->RegisterObjectMethod(
                "Context", "Mods@ Mods() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &ContextService<ScriptModsView, &ScriptRuntimeScope::Mods>>(),
                asCALL_GENERIC),
            "Context::Mods@ Mods");
    REQUIRE(engine->RegisterObjectMethod(
                "Context", "Resources@ Resources() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &ContextService<ScriptResourcesView, &ScriptRuntimeScope::Resources>>(),
                asCALL_GENERIC),
            "Context::Resources@ Resources");
    REQUIRE(engine->RegisterObjectMethod(
                "Context", "DataShare@ DataShare(const string &in scope = \"\") const",
                BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&ContextDataShare), asCALL_GENERIC),
            "Context::DataShare@ DataShare");
    REQUIRE(engine->RegisterObjectMethod("ConfigEvent", "ConfigProperty@ BorrowProperty() const",
                                         BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&EventProperty),
                                         asCALL_GENERIC),
            "ConfigEvent::ConfigProperty@ BorrowProperty");
    REQUIRE(engine->SetDefaultNamespace("BML"), "BML");
    if (ValueMethods<BML_ObjectRef>(engine, "ObjectRef", errorMessage) < 0)
        return asERROR;
    REQUIRE(engine->SetDefaultNamespace("BML::Gameplay"), "BML::Gameplay");
    if (ValueMethods<Gameplay::State>(engine, "State", errorMessage) < 0)
        return asERROR;
    if (ValueMethods<Gameplay::BallTypeDefinition>(engine, "BallTypeDefinition", errorMessage) < 0 ||
        ValueMethods<Gameplay::FloorTypeDefinition>(engine, "FloorTypeDefinition", errorMessage) < 0 ||
        ValueMethods<Gameplay::ModulBallDefinition>(engine, "ModulBallDefinition", errorMessage) < 0 ||
        ValueMethods<Gameplay::ModulConvexDefinition>(engine, "ModulConvexDefinition", errorMessage) < 0 ||
        ValueMethods<Gameplay::TrafoDefinition>(engine, "TrafoDefinition", errorMessage) < 0 ||
        ValueMethods<Gameplay::ModulDefinition>(engine, "ModulDefinition", errorMessage) < 0)
        return asERROR;

#define BML_AS_GP_PROP(TypeName, CppType, Decl, Field)                                             \
    REQUIRE(engine->RegisterObjectProperty(TypeName, Decl, asOFFSET(CppType, Field)),              \
            TypeName "::" Decl)
    BML_AS_GP_PROP("BallTypeDefinition", Gameplay::BallTypeDefinition, "float Friction", Friction);
    BML_AS_GP_PROP("BallTypeDefinition", Gameplay::BallTypeDefinition, "float Elasticity", Elasticity);
    BML_AS_GP_PROP("BallTypeDefinition", Gameplay::BallTypeDefinition, "float Mass", Mass);
    BML_AS_GP_PROP("BallTypeDefinition", Gameplay::BallTypeDefinition, "float LinearDamp", LinearDamp);
    BML_AS_GP_PROP("BallTypeDefinition", Gameplay::BallTypeDefinition, "float RotDamp", RotDamp);
    BML_AS_GP_PROP("BallTypeDefinition", Gameplay::BallTypeDefinition, "float Force", Force);
    BML_AS_GP_PROP("BallTypeDefinition", Gameplay::BallTypeDefinition, "float Radius", Radius);
    BML_AS_GP_PROP("FloorTypeDefinition", Gameplay::FloorTypeDefinition, "float Friction", Friction);
    BML_AS_GP_PROP("FloorTypeDefinition", Gameplay::FloorTypeDefinition, "float Elasticity", Elasticity);
    BML_AS_GP_PROP("FloorTypeDefinition", Gameplay::FloorTypeDefinition, "float Mass", Mass);
    BML_AS_GP_PROP("FloorTypeDefinition", Gameplay::FloorTypeDefinition, "bool EnableCollision", EnableCollision);
    BML_AS_GP_PROP("ModulBallDefinition", Gameplay::ModulBallDefinition, "bool Fixed", Fixed);
    BML_AS_GP_PROP("ModulBallDefinition", Gameplay::ModulBallDefinition, "float Friction", Friction);
    BML_AS_GP_PROP("ModulBallDefinition", Gameplay::ModulBallDefinition, "float Elasticity", Elasticity);
    BML_AS_GP_PROP("ModulBallDefinition", Gameplay::ModulBallDefinition, "float Mass", Mass);
    BML_AS_GP_PROP("ModulBallDefinition", Gameplay::ModulBallDefinition, "bool StartFrozen", StartFrozen);
    BML_AS_GP_PROP("ModulBallDefinition", Gameplay::ModulBallDefinition, "bool EnableCollision", EnableCollision);
    BML_AS_GP_PROP("ModulBallDefinition", Gameplay::ModulBallDefinition, "bool CalcMassCenter", CalcMassCenter);
    BML_AS_GP_PROP("ModulBallDefinition", Gameplay::ModulBallDefinition, "float LinearDamp", LinearDamp);
    BML_AS_GP_PROP("ModulBallDefinition", Gameplay::ModulBallDefinition, "float RotDamp", RotDamp);
    BML_AS_GP_PROP("ModulBallDefinition", Gameplay::ModulBallDefinition, "float Radius", Radius);
    BML_AS_GP_PROP("ModulConvexDefinition", Gameplay::ModulConvexDefinition, "bool Fixed", Fixed);
    BML_AS_GP_PROP("ModulConvexDefinition", Gameplay::ModulConvexDefinition, "float Friction", Friction);
    BML_AS_GP_PROP("ModulConvexDefinition", Gameplay::ModulConvexDefinition, "float Elasticity", Elasticity);
    BML_AS_GP_PROP("ModulConvexDefinition", Gameplay::ModulConvexDefinition, "float Mass", Mass);
    BML_AS_GP_PROP("ModulConvexDefinition", Gameplay::ModulConvexDefinition, "bool StartFrozen", StartFrozen);
    BML_AS_GP_PROP("ModulConvexDefinition", Gameplay::ModulConvexDefinition, "bool EnableCollision", EnableCollision);
    BML_AS_GP_PROP("ModulConvexDefinition", Gameplay::ModulConvexDefinition, "bool CalcMassCenter", CalcMassCenter);
    BML_AS_GP_PROP("ModulConvexDefinition", Gameplay::ModulConvexDefinition, "float LinearDamp", LinearDamp);
    BML_AS_GP_PROP("ModulConvexDefinition", Gameplay::ModulConvexDefinition, "float RotDamp", RotDamp);
#undef BML_AS_GP_PROP

#define BML_AS_GP_STR(TypeName, CppType, Field)                                                    \
    REQUIRE(engine->RegisterObjectMethod(                                                          \
                TypeName, "string get_" #Field "() const",                                         \
                BML_AS_STRING_FIELD_GETTER(CppType, Field), asCALL_GENERIC),                       \
            TypeName "::get_" #Field);                                                             \
    REQUIRE(engine->RegisterObjectMethod(                                                          \
                TypeName, "void set_" #Field "(const string &in value)",                           \
                BML_AS_STRING_FIELD_SETTER(CppType, Field), asCALL_GENERIC),                       \
            TypeName "::set_" #Field)
    BML_AS_GP_STR("BallTypeDefinition", Gameplay::BallTypeDefinition, BallFile);
    BML_AS_GP_STR("BallTypeDefinition", Gameplay::BallTypeDefinition, BallId);
    BML_AS_GP_STR("BallTypeDefinition", Gameplay::BallTypeDefinition, BallName);
    BML_AS_GP_STR("BallTypeDefinition", Gameplay::BallTypeDefinition, ObjectName);
    BML_AS_GP_STR("BallTypeDefinition", Gameplay::BallTypeDefinition, CollisionGroup);
    BML_AS_GP_STR("FloorTypeDefinition", Gameplay::FloorTypeDefinition, Name);
    BML_AS_GP_STR("FloorTypeDefinition", Gameplay::FloorTypeDefinition, CollisionGroup);
    BML_AS_GP_STR("ModulBallDefinition", Gameplay::ModulBallDefinition, Name);
    BML_AS_GP_STR("ModulBallDefinition", Gameplay::ModulBallDefinition, CollisionGroup);
    BML_AS_GP_STR("ModulConvexDefinition", Gameplay::ModulConvexDefinition, Name);
    BML_AS_GP_STR("ModulConvexDefinition", Gameplay::ModulConvexDefinition, CollisionGroup);
    BML_AS_GP_STR("TrafoDefinition", Gameplay::TrafoDefinition, Name);
    BML_AS_GP_STR("ModulDefinition", Gameplay::ModulDefinition, Name);
#undef BML_AS_GP_STR
    REQUIRE(engine->SetDefaultNamespace("BML::Scene"), "BML::Scene");
    if (ValueMethods<Scene::ObjectInfo>(engine, "ObjectInfo", errorMessage) < 0)
        return asERROR;
    REQUIRE(engine->SetDefaultNamespace("BML::Scene"), "BML::Scene");
    if (ValueMethods<BML_SceneEntityTransform>(engine, "EntityTransform", errorMessage) < 0)
        return asERROR;
    REQUIRE(engine->SetDefaultNamespace("BML::Time"), "BML::Time");
    if (ValueMethods<BML_TimeClock>(engine, "Clock", errorMessage) < 0)
        return asERROR;
    REQUIRE(engine->SetDefaultNamespace("BML::Speedrun"), "BML::Speedrun");
    if (ValueMethods<BML_SpeedrunTimerState>(engine, "TimerState", errorMessage) < 0)
        return asERROR;
    REQUIRE(engine->SetDefaultNamespace("BML"), "BML");
    if (ValueMethods<BML_UIHUDState>(engine, "HUDState", errorMessage) < 0)
        return asERROR;
    if (ValueMethods<HUD::InputCapture>(engine, "UIInputCapture", errorMessage) < 0)
        return asERROR;
    REQUIRE(engine->RegisterObjectMethod(
                "ObjectRef", "uint get_Domain() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_ObjectRef, uint32_t, &BML_ObjectRef::Domain>>(),
                asCALL_GENERIC),
            "ObjectRef::Domain");
    REQUIRE(engine->RegisterObjectMethod(
                "ObjectRef", "uint get_Slot() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_ObjectRef, uint32_t, &BML_ObjectRef::Slot>>(),
                asCALL_GENERIC),
            "ObjectRef::Slot");
    REQUIRE(engine->RegisterObjectMethod(
                "ObjectRef", "uint get_Generation() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_ObjectRef, uint32_t, &BML_ObjectRef::Generation>>(),
                asCALL_GENERIC),
            "ObjectRef::Generation");
    REQUIRE(engine->SetDefaultNamespace("BML::Gameplay"), "BML::Gameplay");
    REQUIRE(engine->RegisterObjectMethod("State", "bool get_Ingame() const",
                                         ScriptStringInterop::GenericObjectFirstFunctionPtr<
                                             &GetBool<Gameplay::State, &Gameplay::State::Ingame>>(),
                                         asCALL_GENERIC),
            "State::Ingame");
    REQUIRE(engine->RegisterObjectMethod("State", "bool get_Paused() const",
                                         ScriptStringInterop::GenericObjectFirstFunctionPtr<
                                             &GetBool<Gameplay::State, &Gameplay::State::Paused>>(),
                                         asCALL_GENERIC),
            "State::Paused");
    REQUIRE(
        engine->RegisterObjectMethod("State", "bool get_Playing() const",
                                     ScriptStringInterop::GenericObjectFirstFunctionPtr<
                                         &GetBool<Gameplay::State, &Gameplay::State::Playing>>(),
                                     asCALL_GENERIC),
        "State::Playing");
    REQUIRE(engine->SetDefaultNamespace("BML::Scene"), "BML::Scene");
    REQUIRE(engine->RegisterObjectMethod(
                "ObjectInfo", "int get_Id() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Scene::ObjectInfo, int, &Scene::ObjectInfo::Id>>(),
                asCALL_GENERIC),
            "ObjectInfo::Id");
    REQUIRE(engine->RegisterObjectMethod(
                "ObjectInfo", "int get_ClassId() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Scene::ObjectInfo, int, &Scene::ObjectInfo::ClassId>>(),
                asCALL_GENERIC),
            "ObjectInfo::ClassId");
    REQUIRE(engine->RegisterObjectMethod(
                "ObjectInfo", "string get_Name() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Scene::ObjectInfo, std::string, &Scene::ObjectInfo::Name>>(),
                asCALL_GENERIC),
            "ObjectInfo::Name");
    REQUIRE(engine->RegisterObjectMethod(
                "ObjectInfo", "bool get_Visible() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Scene::ObjectInfo, bool, &Scene::ObjectInfo::Visible>>(),
                asCALL_GENERIC),
            "ObjectInfo::Visible");
    REQUIRE(engine->RegisterObjectMethod(
                "ObjectInfo", "bool get_Dynamic() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Scene::ObjectInfo, bool, &Scene::ObjectInfo::Dynamic>>(),
                asCALL_GENERIC),
            "ObjectInfo::Dynamic");
    REQUIRE(engine->RegisterObjectMethod(
                "ObjectInfo", "bool get_NameTruncated() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Scene::ObjectInfo, bool, &Scene::ObjectInfo::NameTruncated>>(),
                asCALL_GENERIC),
            "ObjectInfo::NameTruncated");
    REQUIRE(engine->SetDefaultNamespace("BML::Scene"), "BML::Scene");
    REQUIRE(engine->RegisterObjectMethod(
                "EntityTransform", "BML::Vec3 get_Position() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<&GetField<
                    BML_SceneEntityTransform, BML_Vec3, &BML_SceneEntityTransform::Position>>(),
                asCALL_GENERIC),
            "EntityTransform::Position");
    REQUIRE(
        engine->RegisterObjectMethod(
            "EntityTransform", "BML::Vec3 get_Scale() const",
            ScriptStringInterop::GenericObjectFirstFunctionPtr<
                &GetField<BML_SceneEntityTransform, BML_Vec3, &BML_SceneEntityTransform::Scale>>(),
            asCALL_GENERIC),
        "EntityTransform::Scale");
    REQUIRE(engine->RegisterObjectMethod(
                "EntityTransform", "BML::ObjectRef get_Parent() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<&GetField<
                    BML_SceneEntityTransform, BML_ObjectRef, &BML_SceneEntityTransform::Parent>>(),
                asCALL_GENERIC),
            "EntityTransform::Parent");
    REQUIRE(
        engine->RegisterObjectMethod(
            "EntityTransform", "int get_ChildCount() const",
            ScriptStringInterop::GenericObjectFirstFunctionPtr<
                &GetField<BML_SceneEntityTransform, int, &BML_SceneEntityTransform::ChildCount>>(),
            asCALL_GENERIC),
        "EntityTransform::ChildCount");
    REQUIRE(engine->SetDefaultNamespace("BML::Time"), "BML::Time");
    REQUIRE(
        engine->RegisterObjectMethod("Clock", "float get_TimeMs() const",
                                     ScriptStringInterop::GenericObjectFirstFunctionPtr<
                                         &GetField<BML_TimeClock, float, &BML_TimeClock::TimeMs>>(),
                                     asCALL_GENERIC),
        "Clock::TimeMs");
    REQUIRE(engine->RegisterObjectMethod(
                "Clock", "float get_AbsoluteMs() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_TimeClock, float, &BML_TimeClock::AbsoluteMs>>(),
                asCALL_GENERIC),
            "Clock::AbsoluteMs");
    REQUIRE(engine->RegisterObjectMethod(
                "Clock", "float get_DeltaMs() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_TimeClock, float, &BML_TimeClock::DeltaMs>>(),
                asCALL_GENERIC),
            "Clock::DeltaMs");
    REQUIRE(engine->RegisterObjectMethod(
                "Clock", "uint get_MainTickCount() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_TimeClock, uint32_t, &BML_TimeClock::MainTickCount>>(),
                asCALL_GENERIC),
            "Clock::MainTickCount");
    REQUIRE(engine->SetDefaultNamespace("BML::Speedrun"), "BML::Speedrun");
    REQUIRE(
        engine->RegisterObjectMethod(
            "TimerState", "float get_ElapsedTime() const",
            ScriptStringInterop::GenericObjectFirstFunctionPtr<
                &GetField<BML_SpeedrunTimerState, float, &BML_SpeedrunTimerState::ElapsedTime>>(),
            asCALL_GENERIC),
        "TimerState::ElapsedTime");
    REQUIRE(engine->SetDefaultNamespace("BML"), "BML");
    REQUIRE(engine->RegisterObjectMethod(
                "HUDState", "int get_ConfiguredMode() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_UIHUDState, int, &BML_UIHUDState::ConfiguredMode>>(),
                asCALL_GENERIC),
            "HUDState::ConfiguredMode");
    REQUIRE(engine->RegisterObjectMethod(
                "HUDState", "int get_EffectiveMode() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_UIHUDState, int, &BML_UIHUDState::EffectiveMode>>(),
                asCALL_GENERIC),
            "HUDState::EffectiveMode");
    REQUIRE(engine->RegisterObjectMethod(
                "HUDState", "int get_Mode() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_UIHUDState, int, &BML_UIHUDState::ConfiguredMode>>(),
                asCALL_GENERIC),
            "HUDState::Mode");
    REQUIRE(engine->RegisterObjectMethod(
                "UIInputCapture", "bool get_WantCaptureMouse() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<HUD::InputCapture, bool, &HUD::InputCapture::WantCaptureMouse>>(),
                asCALL_GENERIC),
            "UIInputCapture::WantCaptureMouse");
    REQUIRE(engine->RegisterObjectMethod(
                "UIInputCapture", "bool get_WantCaptureKeyboard() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<HUD::InputCapture, bool, &HUD::InputCapture::WantCaptureKeyboard>>(),
                asCALL_GENERIC),
            "UIInputCapture::WantCaptureKeyboard");
    REQUIRE(engine->RegisterObjectMethod("ObjectRef", "bool get_IsNull() const",
                                         BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&ObjectIsNull),
                                         asCALL_GENERIC),
            "ObjectRef::IsNull");
    REQUIRE(engine->SetDefaultNamespace("BML::Engine"), "BML::Engine");
    REQUIRE(engine->RegisterGlobalFunction(
                "int BorrowContext(const BML::Context &in ctx, CKContext@ &out context)",
                BML_AS_GENERIC_FUNCTION(&BorrowContext), asCALL_GENERIC),
            "BML::Engine::BorrowContext");
    REQUIRE(
        engine->RegisterGlobalFunction(
            "int BorrowRenderContext(const BML::Context &in ctx, CKRenderContext@ &out context)",
            BML_AS_GENERIC_FUNCTION(&BorrowRenderContext), asCALL_GENERIC),
        "BML::Engine::BorrowRenderContext");
    REQUIRE(engine->RegisterGlobalFunction("int ReferenceObject(const BML::Context &in ctx, "
                                           "CKObject@ object, BML::ObjectRef &out reference)",
                                           BML_AS_GENERIC_FUNCTION(&ReferenceObject),
                                           asCALL_GENERIC),
            "BML::Engine::ReferenceObject");
    REQUIRE(engine->RegisterGlobalFunction(
                "int BorrowObject(const BML::Context &in ctx, const BML::ObjectRef &in "
                "reference, int expectedClass, CKObject@ &out object)",
                BML_AS_GENERIC_FUNCTION(&BorrowObject), asCALL_GENERIC),
            "BML::Engine::BorrowObject");
    REQUIRE(engine->RegisterGlobalFunction("int BorrowAttributeManager(const BML::Context &in "
                                           "ctx, CKAttributeManager@ &out manager)",
                                           BML_AS_GENERIC_FUNCTION(&BorrowAttributeManager),
                                           asCALL_GENERIC),
            "BML::Engine::BorrowAttributeManager");
    REQUIRE(engine->RegisterGlobalFunction("int BorrowBehaviorManager(const BML::Context &in "
                                           "ctx, CKBehaviorManager@ &out manager)",
                                           BML_AS_GENERIC_FUNCTION(&BorrowBehaviorManager),
                                           asCALL_GENERIC),
            "BML::Engine::BorrowBehaviorManager");
    REQUIRE(engine->RegisterGlobalFunction("int BorrowCollisionManager(const BML::Context &in "
                                           "ctx, CKCollisionManager@ &out manager)",
                                           BML_AS_GENERIC_FUNCTION(&BorrowCollisionManager),
                                           asCALL_GENERIC),
            "BML::Engine::BorrowCollisionManager");
    REQUIRE(engine->RegisterGlobalFunction("int BorrowMessageManager(const BML::Context &in "
                                           "ctx, CKMessageManager@ &out manager)",
                                           BML_AS_GENERIC_FUNCTION(&BorrowMessageManager),
                                           asCALL_GENERIC),
            "BML::Engine::BorrowMessageManager");
    REQUIRE(engine->RegisterGlobalFunction(
                "int BorrowPathManager(const BML::Context &in ctx, CKPathManager@ &out manager)",
                BML_AS_GENERIC_FUNCTION(&BorrowPathManager), asCALL_GENERIC),
            "BML::Engine::BorrowPathManager");
    REQUIRE(engine->RegisterGlobalFunction("int BorrowParameterManager(const BML::Context &in "
                                           "ctx, CKParameterManager@ &out manager)",
                                           BML_AS_GENERIC_FUNCTION(&BorrowParameterManager),
                                           asCALL_GENERIC),
            "BML::Engine::BorrowParameterManager");
    REQUIRE(
        engine->RegisterGlobalFunction(
            "int BorrowRenderManager(const BML::Context &in ctx, CKRenderManager@ &out manager)",
            BML_AS_GENERIC_FUNCTION(&BorrowRenderManager), asCALL_GENERIC),
        "BML::Engine::BorrowRenderManager");
    REQUIRE(
        engine->RegisterGlobalFunction(
            "int BorrowSoundManager(const BML::Context &in ctx, CKSoundManager@ &out manager)",
            BML_AS_GENERIC_FUNCTION(&BorrowSoundManager), asCALL_GENERIC),
        "BML::Engine::BorrowSoundManager");
    REQUIRE(engine->RegisterGlobalFunction(
                "int BorrowTimeManager(const BML::Context &in ctx, CKTimeManager@ &out manager)",
                BML_AS_GENERIC_FUNCTION(&BorrowTimeManager), asCALL_GENERIC),
            "BML::Engine::BorrowTimeManager");
    REQUIRE(engine->SetDefaultNamespace("BML"), "BML");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}
#undef REQUIRE
} // namespace BML
