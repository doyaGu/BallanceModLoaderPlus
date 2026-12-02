#ifndef BML_CONFIG_HPP
#define BML_CONFIG_HPP

#include "BML/Config.h"
#include "BML/Context.hpp"
#include "BML/Mods.hpp"
#include "BML/Types.hpp"

#include <concepts>
#include <cstdio>
#include <initializer_list>
#include <mutex>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace BML::Config {

using Value = std::variant<std::monostate, std::string, bool, int32_t, float, uint32_t>;

struct PropertyDefinition {
    std::string Category;
    std::string Key;
    Value DefaultValue;
    std::string Comment;
    uint32_t Editor = 0;
    std::vector<std::string> Choices;
};

struct PropertyInfo {
    BML_ConfigPropertyHandle Handle = 0;
    PropertyDefinition Definition;
    Value CurrentValue;
};

namespace Detail {

inline bool Encode(const Value &value, BML_ConfigValue &out) noexcept {
    out = {};
    out.StructSize = sizeof(out);
    switch (value.index()) {
    case 0:
        out.Type = BML_CONFIG_TYPE_NONE;
        break;
    case 1: {
        const auto &text = std::get<std::string>(value);
        if (!BML::Detail::IsText(text))
            return false;
        out.Type = BML_CONFIG_TYPE_STRING;
        out.Data.String = text.c_str();
        break;
    }
    case 2:
        out.Type = BML_CONFIG_TYPE_BOOLEAN;
        out.Data.Boolean = std::get<bool>(value) ? 1u : 0u;
        break;
    case 3:
        out.Type = BML_CONFIG_TYPE_INTEGER;
        out.Data.Integer = std::get<int32_t>(value);
        break;
    case 4:
        out.Type = BML_CONFIG_TYPE_FLOAT;
        out.Data.Float = std::get<float>(value);
        break;
    case 5:
        out.Type = BML_CONFIG_TYPE_KEY;
        out.Data.Key = std::get<uint32_t>(value);
        break;
    default:
        return false;
    }
    return true;
}

inline Value Decode(const BML_ConfigValue &value) {
    switch (value.Type) {
    case BML_CONFIG_TYPE_STRING:
        return std::string(value.Data.String ? value.Data.String : "");
    case BML_CONFIG_TYPE_BOOLEAN:
        return value.Data.Boolean != 0;
    case BML_CONFIG_TYPE_INTEGER:
        return value.Data.Integer;
    case BML_CONFIG_TYPE_FLOAT:
        return value.Data.Float;
    case BML_CONFIG_TYPE_KEY:
        return value.Data.Key;
    default:
        return {};
    }
}

inline const BML_ConfigInterface *Api() noexcept {
    return BML::Detail::Bind<BML_ConfigInterface>(
        BML_CONFIG_INTERFACE_ID, 1, BML_CONFIG_INTERFACE_1_0_SIZE,
        +[](const BML_ConfigInterface *table) {
            return BML_IFACE_HAS(table, BML_ConfigInterface, DeclareProperty) &&
                   BML_IFACE_HAS(table, BML_ConfigInterface, FindProperty) &&
                   BML_IFACE_HAS(table, BML_ConfigInterface, ReadProperty) &&
                   BML_IFACE_HAS(table, BML_ConfigInterface, SetValue) &&
                   BML_IFACE_HAS(table, BML_ConfigInterface, SetDefaultValue) &&
                   BML_IFACE_HAS(table, BML_ConfigInterface, SetComment) &&
                   BML_IFACE_HAS(table, BML_ConfigInterface, SetEditor) &&
                   BML_IFACE_HAS(table, BML_ConfigInterface, SetChoices) &&
                   BML_IFACE_HAS(table, BML_ConfigInterface, SetCategoryComment) &&
                   BML_IFACE_HAS(table, BML_ConfigInterface, HasCategory) &&
                   BML_IFACE_HAS(table, BML_ConfigInterface, HasKey);
        });
}

BML_DETAIL_MODULE_LOCAL inline void LogDeclareFailure(const Mod::Context &ctx,
                                                      std::string_view category,
                                                      std::string_view key, int code) noexcept {
    try {
        std::string_view owner = ctx.Mods().Id();
        if (owner.empty())
            owner = "<unknown>";
        {
            static std::mutex mutex;
            static std::unordered_set<std::string> loggedKeys;
            std::string dedupeKey;
            dedupeKey.reserve(owner.size() + category.size() + key.size() + 16);
            dedupeKey.append(owner);
            dedupeKey.push_back('\x1f');
            dedupeKey.append(category);
            dedupeKey.push_back('\x1f');
            dedupeKey.append(key);
            dedupeKey.push_back('\x1f');
            dedupeKey.append(std::to_string(code));
            std::lock_guard lock(mutex);
            if (loggedKeys.size() >= 256 || !loggedKeys.emplace(std::move(dedupeKey)).second)
                return;
        }
        const auto appendSanitized = [](std::string &out, std::string_view text) {
            for (const char ch : text) {
                if (ch == '\0')
                    out.append("\\0");
                else
                    out.push_back(ch);
            }
        };
        std::string message;
        message.reserve(64 + owner.size() + category.size() + key.size());
        message.append("Config declare failed for owner='");
        appendSanitized(message, owner);
        message.append("' category='");
        appendSanitized(message, category);
        message.append("' key='");
        appendSanitized(message, key);
        message.append("' code=");
        message.append(std::to_string(code));
        const char *errorText = BML_GetErrorString(code);
        if (errorText && *errorText) {
            message.append(" (");
            message.append(errorText);
            message.push_back(')');
        }
        (void)Mod::Detail::ContextAccess::WriteLog(ctx, BML_LOG_WARN, message);
    } catch (...) {
    }
}

template <class T> struct ValueTraits;

template <> struct ValueTraits<bool> {
    static constexpr uint32_t ConfigType = BML_CONFIG_TYPE_BOOLEAN;
    static void Fill(const bool &v, BML_ConfigValue &out) noexcept {
        out = {sizeof(out), BML_CONFIG_TYPE_BOOLEAN, {}};
        out.Data.Boolean = v ? 1u : 0u;
    }
    static bool Extract(const BML_ConfigValue &v, bool &out) noexcept {
        if (v.Type != BML_CONFIG_TYPE_BOOLEAN)
            return false;
        out = v.Data.Boolean != 0;
        return true;
    }
};

template <> struct ValueTraits<int32_t> {
    static constexpr uint32_t ConfigType = BML_CONFIG_TYPE_INTEGER;
    static void Fill(int32_t v, BML_ConfigValue &out) noexcept {
        out = {sizeof(out), BML_CONFIG_TYPE_INTEGER, {}};
        out.Data.Integer = v;
    }
    static bool Extract(const BML_ConfigValue &v, int32_t &out) noexcept {
        if (v.Type != BML_CONFIG_TYPE_INTEGER)
            return false;
        out = v.Data.Integer;
        return true;
    }
};

template <> struct ValueTraits<float> {
    static constexpr uint32_t ConfigType = BML_CONFIG_TYPE_FLOAT;
    static void Fill(float v, BML_ConfigValue &out) noexcept {
        out = {sizeof(out), BML_CONFIG_TYPE_FLOAT, {}};
        out.Data.Float = v;
    }
    static bool Extract(const BML_ConfigValue &v, float &out) noexcept {
        if (v.Type != BML_CONFIG_TYPE_FLOAT)
            return false;
        out = v.Data.Float;
        return true;
    }
};

template <> struct ValueTraits<std::string> {
    static constexpr uint32_t ConfigType = BML_CONFIG_TYPE_STRING;
    static bool Extract(const BML_ConfigValue &v, std::string &out) {
        if (v.Type != BML_CONFIG_TYPE_STRING)
            return false;
        out = v.Data.String ? v.Data.String : "";
        return true;
    }
};

template <> struct ValueTraits<BML::Key> {
    static constexpr uint32_t ConfigType = BML_CONFIG_TYPE_KEY;
    static void Fill(BML::Key v, BML_ConfigValue &out) noexcept {
        out = {sizeof(out), BML_CONFIG_TYPE_KEY, {}};
        out.Data.Key = static_cast<uint32_t>(v);
    }
    static bool Extract(const BML_ConfigValue &v, BML::Key &out) noexcept {
        if (v.Type != BML_CONFIG_TYPE_KEY)
            return false;
        out = static_cast<BML::Key>(v.Data.Key);
        return true;
    }
};

template <class T>
struct BML_DETAIL_MODULE_LOCAL TypedReadState {
    T Value{};
    bool TypeMatched = true;
};

template <class T>
inline int ReadTypedValue(const BML_ConfigInterface *api, BML_ModContextHandle contextHandle,
                          BML_ConfigPropertyHandle handle, T &out) noexcept {
    if (!api)
        return BML_ERROR_UNAVAILABLE;
    if (handle == 0)
        return BML_ERROR_INVALID_HANDLE;
    TypedReadState<T> state;
    const int code = api->ReadProperty(
        contextHandle, handle,
        BML::Detail::Cdecl<[](void *data, const BML_ConfigPropertyInfo *info) -> int {
            return BML::Detail::Guard([&] {
                if (!info || !info->Value)
                    return BML_ERROR_FAIL;
                auto &target = *static_cast<TypedReadState<T> *>(data);
                target.TypeMatched = ValueTraits<T>::Extract(*info->Value, target.Value);
                return target.TypeMatched ? BML_OK : BML_ERROR_TYPE_MISMATCH;
            });
        }>::Call,
        &state);
    if (code != BML_OK)
        return code;
    if (!state.TypeMatched)
        return BML_ERROR_TYPE_MISMATCH;
    out = std::move(state.Value);
    return BML_OK;
}

template <class T>
inline Result<PropertyInfo> ReadPropertyInfo(const BML_ConfigInterface *api,
                                             BML_ModContextHandle contextHandle,
                                             BML_ConfigPropertyHandle handle) try {
    PropertyInfo value;
    const int code =
        api
            ? api->ReadProperty(
                  contextHandle, handle,
                  BML::Detail::Cdecl<[](void *data, const BML_ConfigPropertyInfo *info) -> int {
                      return BML::Detail::Guard([&] {
                          auto &out = *static_cast<PropertyInfo *>(data);
                          const auto &d = *info->Definition;
                          out.Handle = info->Handle;
                          out.Definition = {d.Category,
                                            d.Key,
                                            Decode(*d.DefaultValue),
                                            d.Comment ? d.Comment : "",
                                            d.Editor,
                                            {}};
                          for (size_t i = 0; i < d.ChoiceCount; ++i)
                              out.Definition.Choices.emplace_back(d.Choices[i]);
                          out.CurrentValue = Decode(*info->Value);
                          return BML_OK;
                      });
                  }>::Call,
                  &value)
            : BML_ERROR_UNAVAILABLE;
    return code == BML_OK ? Result<PropertyInfo>::Success(std::move(value))
                          : Result<PropertyInfo>::Failure(code);
} catch (const std::bad_alloc &) {
    return Result<PropertyInfo>::Failure(BML_ERROR_OUT_OF_MEMORY);
} catch (...) {
    return Result<PropertyInfo>::Failure(BML_ERROR_FAIL);
}

} // namespace Detail

class View;

class BML_DETAIL_MODULE_LOCAL Property {
public:
    Property() noexcept = default;

    [[nodiscard]] bool IsValid() const noexcept {
        return m_Api && m_Handle != 0 &&
               m_Api->ReadProperty(
                   m_Context.Handle(), m_Handle,
                   BML::Detail::Cdecl<[](void *, const BML_ConfigPropertyInfo *) -> int {
                       return BML_OK;
                   }>::Call,
                   nullptr) == BML_OK;
    }

    [[nodiscard]] BML_ConfigPropertyHandle Handle() const noexcept { return m_Handle; }

    [[nodiscard]] Result<PropertyInfo> Read() const {
        return Detail::ReadPropertyInfo<PropertyInfo>(m_Api, m_Context.Handle(), m_Handle);
    }

    [[nodiscard]] Result<void> Set(const Value &value) const {
        BML_ConfigValue record;
        if (!Detail::Encode(value, record))
            return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
        return BML::Detail::ToResult(m_Api ? m_Api->SetValue(m_Context.Handle(), m_Handle, &record)
                                           : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> SetDefault(const Value &value) const {
        BML_ConfigValue record;
        if (!Detail::Encode(value, record))
            return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
        return BML::Detail::ToResult(
            m_Api ? m_Api->SetDefaultValue(m_Context.Handle(), m_Handle, &record)
                  : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> SetComment(std::string_view comment) const try {
        if (!BML::Detail::IsText(comment))
            return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
        const std::string text(comment);
        return BML::Detail::ToResult(
            m_Api ? m_Api->SetComment(m_Context.Handle(), m_Handle, text.c_str())
                  : BML_ERROR_UNAVAILABLE);
    } catch (const std::bad_alloc &) {
        return BML::Detail::ToResult(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return BML::Detail::ToResult(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<void> SetEditor(uint32_t editor) const {
        return BML::Detail::ToResult(m_Api ? m_Api->SetEditor(m_Context.Handle(), m_Handle, editor)
                                           : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> SetChoices(std::span<const std::string> choices) const try {
        std::vector<const char *> views;
        views.reserve(choices.size());
        for (const auto &text : choices) {
            if (!BML::Detail::IsText(text))
                return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
            views.push_back(text.c_str());
        }
        return BML::Detail::ToResult(
            m_Api ? m_Api->SetChoices(m_Context.Handle(), m_Handle, views.data(), views.size())
                  : BML_ERROR_UNAVAILABLE);
    } catch (const std::bad_alloc &) {
        return BML::Detail::ToResult(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return BML::Detail::ToResult(BML_ERROR_FAIL);
    }

    template <class T> [[nodiscard]] T Get(T fallback = {}) const {
        static_assert(std::is_same_v<T, std::string> || std::is_same_v<T, bool> ||
                      std::is_same_v<T, int32_t> || std::is_same_v<T, float> ||
                      std::is_same_v<T, uint32_t>);
        T value = std::move(fallback);
        const int code =
            m_Api
                ? m_Api->ReadProperty(
                      m_Context.Handle(), m_Handle,
                      BML::Detail::Cdecl<[](void *data, const BML_ConfigPropertyInfo *info) -> int {
                          return BML::Detail::Guard([&] {
                              const auto &v = *info->Value;
                              if constexpr (std::is_same_v<T, std::string>) {
                                  if (v.Type == BML_CONFIG_TYPE_STRING)
                                      *static_cast<T *>(data) = v.Data.String;
                              } else if constexpr (std::is_same_v<T, bool>) {
                                  if (v.Type == BML_CONFIG_TYPE_BOOLEAN)
                                      *static_cast<T *>(data) = v.Data.Boolean != 0;
                              } else if constexpr (std::is_same_v<T, int32_t>) {
                                  if (v.Type == BML_CONFIG_TYPE_INTEGER)
                                      *static_cast<T *>(data) = v.Data.Integer;
                              } else if constexpr (std::is_same_v<T, float>) {
                                  if (v.Type == BML_CONFIG_TYPE_FLOAT)
                                      *static_cast<T *>(data) = v.Data.Float;
                              } else {
                                  if (v.Type == BML_CONFIG_TYPE_KEY)
                                      *static_cast<T *>(data) = v.Data.Key;
                              }
                              return BML_OK;
                          });
                      }>::Call,
                      &value)
                : BML_ERROR_UNAVAILABLE;
        (void)code;
        return value;
    }

private:
    friend class View;

    Property(Mod::Context ctx, BML_ConfigPropertyHandle handle) noexcept
        : m_Context(ctx), m_Handle(handle), m_Api(Detail::Api()) {}

    Mod::Context m_Context;
    BML_ConfigPropertyHandle m_Handle = 0;
    const BML_ConfigInterface *m_Api = nullptr;
};

namespace Detail {

template <class Derived, class T>
class BML_DETAIL_MODULE_LOCAL TypedHandleBase {
public:
    [[nodiscard]] bool IsValid() const noexcept {
        return m_Api && m_Handle != 0 &&
               m_Api->ReadProperty(
                   m_Context.Handle(), m_Handle,
                   BML::Detail::Cdecl<[](void *, const BML_ConfigPropertyInfo *) -> int {
                       return BML_OK;
                   }>::Call,
                   nullptr) == BML_OK;
    }

    [[nodiscard]] int Status() const noexcept { return m_Status; }
    [[nodiscard]] BML_ConfigPropertyHandle Handle() const noexcept { return m_Handle; }
    [[nodiscard]] const T &Fallback() const noexcept { return m_Fallback; }

    [[nodiscard]] Result<PropertyInfo> Read() const {
        if (m_Handle == 0)
            return Result<PropertyInfo>::Failure(m_Status);
        return ReadPropertyInfo<PropertyInfo>(m_Api, m_Context.Handle(), m_Handle);
    }

    [[nodiscard]] Result<void> SetComment(std::string_view comment) const try {
        if (m_Handle == 0)
            return BML::Detail::ToResult(m_Status);
        if (!BML::Detail::IsText(comment))
            return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
        const std::string text(comment);
        return BML::Detail::ToResult(
            m_Api ? m_Api->SetComment(m_Context.Handle(), m_Handle, text.c_str())
                  : BML_ERROR_UNAVAILABLE);
    } catch (const std::bad_alloc &) {
        return BML::Detail::ToResult(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return BML::Detail::ToResult(BML_ERROR_FAIL);
    }

protected:
    TypedHandleBase() noexcept = default;
    TypedHandleBase(Mod::Context ctx, const BML_ConfigInterface *api,
                    BML_ConfigPropertyHandle handle, int status, T fallback) noexcept
        : m_Context(ctx),
          m_Api(api),
          m_Handle(handle),
          m_Status(status),
          m_Fallback(std::move(fallback)) {}

    [[nodiscard]] T ReadOrFallback() const noexcept(std::is_nothrow_copy_constructible_v<T>) {
        if (m_Handle == 0)
            return m_Fallback;
        T live{};
        if (ReadTypedValue(m_Api, m_Context.Handle(), m_Handle, live) == BML_OK)
            return live;
        return m_Fallback;
    }

    [[nodiscard]] Result<T> TryReadTyped() const noexcept {
        if (m_Handle == 0)
            return Result<T>::Failure(m_Status);
        try {
            T live{};
            const int code = ReadTypedValue(m_Api, m_Context.Handle(), m_Handle, live);
            return code == BML_OK ? Result<T>::Success(std::move(live))
                                  : Result<T>::Failure(code);
        } catch (const std::bad_alloc &) {
            return Result<T>::Failure(BML_ERROR_OUT_OF_MEMORY);
        } catch (...) {
            return Result<T>::Failure(BML_ERROR_FAIL);
        }
    }

    [[nodiscard]] Result<void> SetTyped(const BML_ConfigValue &record,
                                        bool isDefault) const noexcept {
        if (m_Handle == 0)
            return BML::Detail::ToResult(m_Status);
        if (!m_Api)
            return BML::Detail::ToResult(BML_ERROR_UNAVAILABLE);
        const int code = isDefault ? m_Api->SetDefaultValue(m_Context.Handle(), m_Handle, &record)
                                   : m_Api->SetValue(m_Context.Handle(), m_Handle, &record);
        return BML::Detail::ToResult(code);
    }

    Mod::Context m_Context;
    const BML_ConfigInterface *m_Api = nullptr;
    BML_ConfigPropertyHandle m_Handle = 0;
    int m_Status = BML_ERROR_INVALID_HANDLE;
    T m_Fallback{};
};

template <class Derived>
class BML_DETAIL_MODULE_LOCAL TextHandleBase : public TypedHandleBase<Derived, std::string> {
public:
    [[nodiscard]] std::string Get() const { return this->ReadOrFallback(); }
    [[nodiscard]] Result<std::string> TryGet() const { return this->TryReadTyped(); }

    [[nodiscard]] Result<void> Set(std::string_view value) const try {
        if (!BML::Detail::IsText(value))
            return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
        const std::string text(value);
        BML_ConfigValue record{sizeof(record), BML_CONFIG_TYPE_STRING, {}};
        record.Data.String = text.c_str();
        return this->SetTyped(record, false);
    } catch (const std::bad_alloc &) {
        return BML::Detail::ToResult(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return BML::Detail::ToResult(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<void> SetDefault(std::string_view value) try {
        if (!BML::Detail::IsText(value))
            return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
        std::string text(value);
        BML_ConfigValue record{sizeof(record), BML_CONFIG_TYPE_STRING, {}};
        record.Data.String = text.c_str();
        auto result = this->SetTyped(record, true);
        if (result)
            this->m_Fallback = std::move(text);
        return result;
    } catch (const std::bad_alloc &) {
        return BML::Detail::ToResult(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return BML::Detail::ToResult(BML_ERROR_FAIL);
    }

protected:
    TextHandleBase() noexcept = default;
    TextHandleBase(Mod::Context ctx, const BML_ConfigInterface *api,
                   BML_ConfigPropertyHandle handle, int status, std::string fallback) noexcept
        : TypedHandleBase<Derived, std::string>(ctx, api, handle, status, std::move(fallback)) {}
};

} // namespace Detail

class BML_DETAIL_MODULE_LOCAL Bool final : public Detail::TypedHandleBase<Bool, bool> {
public:
    Bool() noexcept = default;

    [[nodiscard]] bool Get() const noexcept { return ReadOrFallback(); }
    [[nodiscard]] Result<bool> TryGet() const noexcept { return TryReadTyped(); }

    template <std::same_as<bool> B>
    [[nodiscard]] Result<void> Set(B value) const noexcept {
        BML_ConfigValue record{};
        Detail::ValueTraits<bool>::Fill(value, record);
        return SetTyped(record, false);
    }

    template <class Bad>
        requires (!std::same_as<std::remove_cvref_t<Bad>, bool>)
    Result<void> Set(Bad &&) const = delete;

    template <std::same_as<bool> B>
    [[nodiscard]] Result<void> SetDefault(B value) noexcept {
        BML_ConfigValue record{};
        Detail::ValueTraits<bool>::Fill(value, record);
        auto result = SetTyped(record, true);
        if (result)
            m_Fallback = value;
        return result;
    }

    template <class Bad>
        requires (!std::same_as<std::remove_cvref_t<Bad>, bool>)
    Result<void> SetDefault(Bad &&) = delete;

private:
    friend class View;
    using TypedHandleBase::TypedHandleBase;
};

class BML_DETAIL_MODULE_LOCAL Int final : public Detail::TypedHandleBase<Int, int32_t> {
public:
    Int() noexcept = default;

    [[nodiscard]] int32_t Get() const noexcept { return ReadOrFallback(); }
    [[nodiscard]] Result<int32_t> TryGet() const noexcept { return TryReadTyped(); }

    [[nodiscard]] Result<void> Set(int32_t value) const noexcept {
        BML_ConfigValue record{};
        Detail::ValueTraits<int32_t>::Fill(value, record);
        return SetTyped(record, false);
    }

    [[nodiscard]] Result<void> SetDefault(int32_t value) noexcept {
        BML_ConfigValue record{};
        Detail::ValueTraits<int32_t>::Fill(value, record);
        auto result = SetTyped(record, true);
        if (result)
            m_Fallback = value;
        return result;
    }

private:
    friend class View;
    using TypedHandleBase::TypedHandleBase;
};

class BML_DETAIL_MODULE_LOCAL Float final : public Detail::TypedHandleBase<Float, float> {
public:
    Float() noexcept = default;

    [[nodiscard]] float Get() const noexcept { return ReadOrFallback(); }
    [[nodiscard]] Result<float> TryGet() const noexcept { return TryReadTyped(); }

    [[nodiscard]] Result<void> Set(float value) const noexcept {
        BML_ConfigValue record{};
        Detail::ValueTraits<float>::Fill(value, record);
        return SetTyped(record, false);
    }

    [[nodiscard]] Result<void> SetDefault(float value) noexcept {
        BML_ConfigValue record{};
        Detail::ValueTraits<float>::Fill(value, record);
        auto result = SetTyped(record, true);
        if (result)
            m_Fallback = value;
        return result;
    }

private:
    friend class View;
    using TypedHandleBase::TypedHandleBase;
};

class BML_DETAIL_MODULE_LOCAL Key final : public Detail::TypedHandleBase<Key, BML::Key> {
public:
    Key() noexcept = default;

    [[nodiscard]] BML::Key Get() const noexcept { return ReadOrFallback(); }
    [[nodiscard]] Result<BML::Key> TryGet() const noexcept { return TryReadTyped(); }

    [[nodiscard]] Result<void> Set(BML::Key value) const noexcept {
        BML_ConfigValue record{};
        Detail::ValueTraits<BML::Key>::Fill(value, record);
        return SetTyped(record, false);
    }

    [[nodiscard]] Result<void> SetDefault(BML::Key value) noexcept {
        BML_ConfigValue record{};
        Detail::ValueTraits<BML::Key>::Fill(value, record);
        auto result = SetTyped(record, true);
        if (result)
            m_Fallback = value;
        return result;
    }

private:
    friend class View;
    using TypedHandleBase::TypedHandleBase;
};

class BML_DETAIL_MODULE_LOCAL String final : public Detail::TextHandleBase<String> {
public:
    String() noexcept = default;

private:
    friend class View;
    using TextHandleBase::TextHandleBase;
};

class BML_DETAIL_MODULE_LOCAL Choice final : public Detail::TextHandleBase<Choice> {
public:
    Choice() noexcept = default;

    [[nodiscard]] Result<std::vector<std::string>> Choices() const {
        auto info = Read();
        if (!info)
            return Result<std::vector<std::string>>::Failure(info.Code(), info.Error());
        return Result<std::vector<std::string>>::Success(std::move(info.Value().Definition.Choices));
    }

    [[nodiscard]] Result<void> SetChoices(std::span<const std::string_view> choices) const try {
        if (m_Handle == 0)
            return BML::Detail::ToResult(m_Status);
        if (!m_Api)
            return BML::Detail::ToResult(BML_ERROR_UNAVAILABLE);
        std::vector<std::string> owned;
        std::vector<const char *> ptrs;
        owned.reserve(choices.size());
        ptrs.reserve(choices.size());
        for (const auto choice : choices) {
            if (!BML::Detail::IsText(choice))
                return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
            owned.emplace_back(choice);
            ptrs.push_back(owned.back().c_str());
        }
        return BML::Detail::ToResult(
            m_Api->SetChoices(m_Context.Handle(), m_Handle, ptrs.data(), ptrs.size()));
    } catch (const std::bad_alloc &) {
        return BML::Detail::ToResult(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return BML::Detail::ToResult(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<void> SetChoices(std::span<const std::string> choices) const try {
        if (m_Handle == 0)
            return BML::Detail::ToResult(m_Status);
        if (!m_Api)
            return BML::Detail::ToResult(BML_ERROR_UNAVAILABLE);
        std::vector<const char *> ptrs;
        ptrs.reserve(choices.size());
        for (const auto &choice : choices) {
            if (!BML::Detail::IsText(choice))
                return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
            ptrs.push_back(choice.c_str());
        }
        return BML::Detail::ToResult(
            m_Api->SetChoices(m_Context.Handle(), m_Handle, ptrs.data(), ptrs.size()));
    } catch (const std::bad_alloc &) {
        return BML::Detail::ToResult(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return BML::Detail::ToResult(BML_ERROR_FAIL);
    }

private:
    friend class View;
    using TextHandleBase::TextHandleBase;
};

class BML_DETAIL_MODULE_LOCAL View {
public:
    explicit View(const Mod::Context &context) noexcept
        : m_Context(context), m_Api(Detail::Api()) {}

    [[nodiscard]] bool IsValid() const noexcept { return m_Api && m_Context.IsValid(); }

    // Typed persistent configuration properties.
    [[nodiscard]] Config::Bool Bool(std::string_view category, std::string_view key) const noexcept {
        return DeclareScalar<Config::Bool>(category, key, false, {});
    }

    template <std::same_as<bool> B>
    [[nodiscard]] Config::Bool Bool(std::string_view category, std::string_view key, B defaultValue,
                                    std::string_view comment = {}) const noexcept {
        return DeclareScalar<Config::Bool>(category, key, defaultValue, comment);
    }

    template <class Bad>
        requires (!std::same_as<std::remove_cvref_t<Bad>, bool>)
    Config::Bool Bool(std::string_view, std::string_view, Bad &&,
                      std::string_view = {}) const = delete;

    [[nodiscard]] Config::Int Int(std::string_view category, std::string_view key,
                                  int32_t defaultValue = 0,
                                  std::string_view comment = {}) const noexcept {
        return DeclareScalar<Config::Int>(category, key, defaultValue, comment);
    }

    [[nodiscard]] Config::Float Float(std::string_view category, std::string_view key,
                                      float defaultValue = 0.0f,
                                      std::string_view comment = {}) const noexcept {
        return DeclareScalar<Config::Float>(category, key, defaultValue, comment);
    }

    [[nodiscard]] Config::Key Key(std::string_view category, std::string_view key,
                                  BML::Key defaultValue = BML::Key::None,
                                  std::string_view comment = {}) const noexcept {
        return DeclareScalar<Config::Key>(category, key, defaultValue, comment);
    }

    [[nodiscard]] Config::String String(std::string_view category, std::string_view key,
                                        std::string_view defaultValue = {},
                                        std::string_view comment = {}) const noexcept {
        return DeclareText<Config::String>(category, key, defaultValue, BML_CONFIG_EDITOR_DEFAULT,
                                           {}, comment);
    }

    [[nodiscard]] Config::Choice Choice(std::string_view category, std::string_view key,
                                        std::string_view defaultValue,
                                        std::span<const std::string_view> choices,
                                        std::string_view comment = {}) const noexcept {
        return DeclareText<Config::Choice>(category, key, defaultValue, BML_CONFIG_EDITOR_CHOICE,
                                           choices, comment);
    }

    [[nodiscard]] Config::Choice Choice(std::string_view category, std::string_view key,
                                        std::string_view defaultValue,
                                        std::span<const std::string> choices,
                                        std::string_view comment = {}) const noexcept {
        std::vector<std::string_view> views;
        int errorCode = BML_OK;
        try {
            views.reserve(choices.size());
            for (const auto &item : choices)
                views.push_back(item);
        } catch (const std::bad_alloc &) {
            errorCode = BML_ERROR_OUT_OF_MEMORY;
        } catch (...) {
            errorCode = BML_ERROR_FAIL;
        }
        if (errorCode != BML_OK) {
            Detail::LogDeclareFailure(m_Context, category, key, errorCode);
            std::string fallback;
            try {
                if (BML::Detail::IsText(defaultValue))
                    fallback.assign(defaultValue);
            } catch (...) {
                fallback.clear();
            }
            return Config::Choice(m_Context, m_Api, 0, errorCode, std::move(fallback));
        }
        return DeclareText<Config::Choice>(category, key, defaultValue, BML_CONFIG_EDITOR_CHOICE,
                                           views, comment);
    }

    [[nodiscard]] Config::Choice Choice(std::string_view category, std::string_view key,
                                        std::string_view defaultValue,
                                        std::initializer_list<std::string_view> choices,
                                        std::string_view comment = {}) const noexcept {
        return Choice(category, key, defaultValue,
                      std::span<const std::string_view>(choices.begin(), choices.size()), comment);
    }

    [[nodiscard]] Result<Property> DeclareProperty(const PropertyDefinition &definition) const try {
        if (!BML::Detail::IsText(definition.Category) || !BML::Detail::IsText(definition.Key) ||
            !BML::Detail::IsText(definition.Comment))
            return Result<Property>::Failure(BML_ERROR_INVALID_PARAMETER);
        BML_ConfigValue initial;
        if (!Detail::Encode(definition.DefaultValue, initial))
            return Result<Property>::Failure(BML_ERROR_INVALID_PARAMETER);
        std::vector<const char *> choices;
        choices.reserve(definition.Choices.size());
        for (const auto &choice : definition.Choices) {
            if (!BML::Detail::IsText(choice))
                return Result<Property>::Failure(BML_ERROR_INVALID_PARAMETER);
            choices.push_back(choice.c_str());
        }
        const BML_ConfigPropertyDefinition record{sizeof(BML_ConfigPropertyDefinition),
                                                  definition.Category.c_str(),
                                                  definition.Key.c_str(),
                                                  &initial,
                                                  definition.Comment.c_str(),
                                                  definition.Editor,
                                                  choices.data(),
                                                  choices.size()};
        BML_ConfigPropertyHandle handle = 0;
        const int code = m_Api ? m_Api->DeclareProperty(m_Context.Handle(), &record, &handle)
                               : BML_ERROR_UNAVAILABLE;
        return code == BML_OK ? Result<Property>::Success(Property(m_Context, handle))
                              : Result<Property>::Failure(code);
    } catch (const std::bad_alloc &) {
        return Result<Property>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Property>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<Property> FindProperty(std::string_view category,
                                                std::string_view key) const try {
        if (!BML::Detail::IsText(category) || !BML::Detail::IsText(key))
            return Result<Property>::Failure(BML_ERROR_INVALID_PARAMETER);
        const std::string c(category), k(key);
        BML_ConfigPropertyHandle handle = 0;
        const int code =
            m_Api ? m_Api->FindProperty(m_Context.Handle(), c.c_str(), k.c_str(), &handle)
                  : BML_ERROR_UNAVAILABLE;
        return code == BML_OK ? Result<Property>::Success(Property(m_Context, handle))
                              : Result<Property>::Failure(code);
    } catch (const std::bad_alloc &) {
        return Result<Property>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Property>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<bool> HasCategory(std::string_view category) const try {
        if (!BML::Detail::IsText(category))
            return Result<bool>::Failure(BML_ERROR_INVALID_PARAMETER);
        const std::string c(category);
        uint32_t exists = 0;
        const int code = m_Api ? m_Api->HasCategory(m_Context.Handle(), c.c_str(), &exists)
                               : BML_ERROR_UNAVAILABLE;
        return code == BML_OK ? Result<bool>::Success(exists != 0) : Result<bool>::Failure(code);
    } catch (const std::bad_alloc &) {
        return Result<bool>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<bool>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<bool> HasKey(std::string_view category, std::string_view key) const try {
        if (!BML::Detail::IsText(category) || !BML::Detail::IsText(key))
            return Result<bool>::Failure(BML_ERROR_INVALID_PARAMETER);
        const std::string c(category), k(key);
        uint32_t exists = 0;
        const int code = m_Api ? m_Api->HasKey(m_Context.Handle(), c.c_str(), k.c_str(), &exists)
                               : BML_ERROR_UNAVAILABLE;
        return code == BML_OK ? Result<bool>::Success(exists != 0) : Result<bool>::Failure(code);
    } catch (const std::bad_alloc &) {
        return Result<bool>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<bool>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<void> SetCategoryComment(std::string_view category,
                                                  std::string_view comment) const try {
        if (!BML::Detail::IsText(category) || !BML::Detail::IsText(comment))
            return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
        const std::string c(category), text(comment);
        return BML::Detail::ToResult(
            m_Api ? m_Api->SetCategoryComment(m_Context.Handle(), c.c_str(), text.c_str())
                  : BML_ERROR_UNAVAILABLE);
    } catch (const std::bad_alloc &) {
        return BML::Detail::ToResult(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return BML::Detail::ToResult(BML_ERROR_FAIL);
    }

private:
    template <class HandleType, class T>
    HandleType DeclareScalar(std::string_view category, std::string_view key, T defaultValue,
                             std::string_view comment) const noexcept {
        BML_ConfigPropertyHandle handle = 0;
        int code = BML_OK;
        try {
            if (!m_Api) {
                code = BML_ERROR_UNAVAILABLE;
            } else if (!BML::Detail::IsText(category) || !BML::Detail::IsText(key) ||
                       !BML::Detail::IsText(comment)) {
                code = BML_ERROR_INVALID_PARAMETER;
            } else {
                const std::string c(category), k(key), text(comment);
                BML_ConfigValue initial{};
                Detail::ValueTraits<T>::Fill(defaultValue, initial);
                const BML_ConfigPropertyDefinition record{sizeof(BML_ConfigPropertyDefinition),
                                                          c.c_str(),
                                                          k.c_str(),
                                                          &initial,
                                                          text.c_str(),
                                                          BML_CONFIG_EDITOR_DEFAULT,
                                                          nullptr,
                                                          0};
                code = m_Api->DeclareProperty(m_Context.Handle(), &record, &handle);
            }
        } catch (const std::bad_alloc &) {
            code = BML_ERROR_OUT_OF_MEMORY;
        } catch (...) {
            code = BML_ERROR_FAIL;
        }
        if (code != BML_OK) {
            Detail::LogDeclareFailure(m_Context, category, key, code);
            handle = 0;
        }
        return HandleType(m_Context, m_Api, handle, code, defaultValue);
    }

    template <class HandleType>
    HandleType DeclareText(std::string_view category, std::string_view key,
                           std::string_view defaultValue, uint32_t editor,
                           std::span<const std::string_view> choices,
                           std::string_view comment) const noexcept {
        BML_ConfigPropertyHandle handle = 0;
        int code = BML_OK;
        std::string fallback;
        try {
            if (BML::Detail::IsText(defaultValue))
                fallback.assign(defaultValue);
            if (!m_Api) {
                code = BML_ERROR_UNAVAILABLE;
            } else if (!BML::Detail::IsText(category) || !BML::Detail::IsText(key) ||
                       !BML::Detail::IsText(defaultValue) || !BML::Detail::IsText(comment)) {
                code = BML_ERROR_INVALID_PARAMETER;
            } else {
                const std::string c(category), k(key), text(comment);
                std::vector<std::string> choiceStrings;
                std::vector<const char *> choicePtrs;
                choiceStrings.reserve(choices.size());
                choicePtrs.reserve(choices.size());
                for (const auto choice : choices) {
                    if (!BML::Detail::IsText(choice)) {
                        code = BML_ERROR_INVALID_PARAMETER;
                        break;
                    }
                    choiceStrings.emplace_back(choice);
                    choicePtrs.push_back(choiceStrings.back().c_str());
                }
                if (code == BML_OK) {
                    BML_ConfigValue initial{sizeof(initial), BML_CONFIG_TYPE_STRING, {}};
                    initial.Data.String = fallback.c_str();
                    const BML_ConfigPropertyDefinition record{
                        sizeof(BML_ConfigPropertyDefinition),
                        c.c_str(),
                        k.c_str(),
                        &initial,
                        text.c_str(),
                        editor,
                        choicePtrs.empty() ? nullptr : choicePtrs.data(),
                        choicePtrs.size()};
                    code = m_Api->DeclareProperty(m_Context.Handle(), &record, &handle);
                }
            }
        } catch (const std::bad_alloc &) {
            code = BML_ERROR_OUT_OF_MEMORY;
        } catch (...) {
            code = BML_ERROR_FAIL;
        }
        if (code != BML_OK) {
            Detail::LogDeclareFailure(m_Context, category, key, code);
            handle = 0;
        }
        return HandleType(m_Context, m_Api, handle, code, std::move(fallback));
    }

    Mod::Context m_Context;
    const BML_ConfigInterface *m_Api;
};

} // namespace BML::Config

inline BML::Config::View BML::Mod::Context::Config() const noexcept {
    return BML::Config::View(*this);
}

#endif // BML_CONFIG_HPP
