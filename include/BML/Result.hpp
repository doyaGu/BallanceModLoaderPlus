// C++ result for BML operations that report a status code and, optionally,
// a value. A module may supply its own diagnostic type without making the
// result container depend on that module. Failure always reports a negative
// BML error code, even if its caller accidentally passes a success code.
#ifndef BML_RESULT_HPP
#define BML_RESULT_HPP

#include "BML/Defines.h"

#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace BML {

namespace Detail {

inline constexpr int NormalizeFailureCode(int code) noexcept {
    return code < BML_OK ? code : BML_ERROR_FAIL;
}

template <class Status>
inline auto DiagnosticText(const Status &status, int) noexcept
    -> decltype(std::string_view(status.Message)) {
    return std::string_view(status.Message);
}

template <class Status>
inline auto DiagnosticText(const Status &status, long) noexcept
    -> decltype(std::string_view(status.message)) {
    return std::string_view(status.message);
}

template <class Status>
inline std::string_view DiagnosticText(const Status &, ...) noexcept {
    return {};
}

inline std::string FormatResultErrorMessage(int code, std::string_view text) {
    if (text.empty()) {
        const char *fallback = BML_GetErrorString(code);
        text = fallback ? std::string_view(fallback) : std::string_view("Unknown error");
    }
    return "BML operation failed (status " + std::to_string(code) + "): " + std::string(text);
}

} // namespace Detail

struct Error {
    int Code = BML_OK;
    std::string Message;

    [[nodiscard]] bool Ok() const noexcept { return Code == BML_OK; }
    [[nodiscard]] bool IsFailure() const noexcept { return Code < BML_OK; }

    [[nodiscard]] std::string_view Text() const noexcept {
        if (!Message.empty())
            return Message;
        const char *fallback = BML_GetErrorString(Code);
        return fallback ? std::string_view(fallback) : std::string_view("Unknown error");
    }
};

class ResultError final : public std::runtime_error {
public:
    explicit ResultError(BML::Error error)
        : std::runtime_error(Detail::FormatResultErrorMessage(
              Detail::NormalizeFailureCode(error.Code), error.Message)),
          m_Error(NormalizeError(std::move(error))) {}

    explicit ResultError(int code, std::string message = {})
        : ResultError(BML::Error{code, std::move(message)}) {}

    [[nodiscard]] int Code() const noexcept { return m_Error.Code; }
    [[nodiscard]] const BML::Error &GetError() const noexcept { return m_Error; }

private:
    static BML::Error NormalizeError(BML::Error error) noexcept {
        error.Code = Detail::NormalizeFailureCode(error.Code);
        return error;
    }

    BML::Error m_Error;
};

template <class T, class TStatus = BML::Error>
class [[nodiscard]] Result {
public:
    Result() noexcept(std::is_nothrow_default_constructible_v<TStatus>) : m_Code(BML_ERROR_FAIL) {
        if constexpr (std::is_same_v<TStatus, BML::Error>)
            m_Status.Code = BML_ERROR_FAIL;
    }

    Result(const Result &) = default;
    Result &operator=(const Result &) = default;

    Result(Result &&other) noexcept(
        std::is_nothrow_move_constructible_v<T> &&
        (std::is_copy_constructible_v<TStatus> ? std::is_nothrow_copy_constructible_v<TStatus>
                                               : std::is_nothrow_move_constructible_v<TStatus>))
        : m_Code(other.m_Code),
          m_Status(CopyOrMoveStatus(other.m_Status)) {
        if (other.m_Value.has_value()) {
            if constexpr (std::is_move_constructible_v<T>)
                m_Value.emplace(std::move(*other.m_Value));
            else
                m_Value.emplace(*other.m_Value);
            other.m_Value.reset();
        }
    }

    Result &operator=(Result &&other) noexcept(
        std::is_nothrow_move_assignable_v<T> && std::is_nothrow_move_constructible_v<T> &&
        (std::is_copy_assignable_v<TStatus> ? std::is_nothrow_copy_assignable_v<TStatus>
                                            : std::is_nothrow_move_assignable_v<TStatus>)) {
        if (this == &other)
            return *this;
        m_Code = other.m_Code;
        AssignStatus(other.m_Status);
        m_Value.reset();
        if (other.m_Value.has_value()) {
            if constexpr (std::is_move_constructible_v<T>)
                m_Value.emplace(std::move(*other.m_Value));
            else
                m_Value.emplace(*other.m_Value);
            other.m_Value.reset();
        }
        return *this;
    }

    [[nodiscard]] bool Ok() const noexcept { return m_Code == BML_OK && m_Value.has_value(); }
    [[nodiscard]] explicit operator bool() const noexcept { return Ok(); }
    [[nodiscard]] bool HasValue() const noexcept { return m_Value.has_value(); }
    [[nodiscard]] int Code() const noexcept { return m_Code; }

    [[nodiscard]] const TStatus &GetStatus() const noexcept { return m_Status; }

    template <class U = TStatus, std::enable_if_t<std::is_same_v<U, BML::Error>, int> = 0>
    [[nodiscard]] const BML::Error &Error() const noexcept {
        return m_Status;
    }

    [[nodiscard]] T &Value() & {
        RequireValue();
        return *m_Value;
    }

    [[nodiscard]] const T &Value() const & {
        RequireValue();
        return *m_Value;
    }

    [[nodiscard]] T Value() && {
        RequireValue();
        if constexpr (std::is_move_constructible_v<T>) {
            T value(std::move(*m_Value));
            m_Value.reset();
            return value;
        } else {
            T value(*m_Value);
            m_Value.reset();
            return static_cast<const T &>(value);
        }
    }

    [[nodiscard]] const T &&Value() const && = delete;

    template <class U = std::remove_cv_t<T>,
              std::enable_if_t<std::is_copy_constructible_v<T> && std::is_convertible_v<U &&, T>,
                               int> = 0>
    [[nodiscard]] T ValueOr(U &&fallback) const & {
        if (Ok())
            return *m_Value;
        return static_cast<T>(std::forward<U>(fallback));
    }

    template <class U = std::remove_cv_t<T>,
              std::enable_if_t<std::is_move_constructible_v<T> && std::is_convertible_v<U &&, T>,
                               int> = 0>
    [[nodiscard]] T ValueOr(U &&fallback) && {
        if (Ok()) {
            T value(std::move(*m_Value));
            m_Value.reset();
            return value;
        }
        return static_cast<T>(std::forward<U>(fallback));
    }

    template <class U = std::remove_cv_t<T>>
    [[nodiscard]] T ValueOr(U &&) const && = delete;

    // Transitional Phase 1 alias retained until Phase 4 cleanup.
    [[nodiscard]] T Take() { return std::move(*this).Value(); }

    [[nodiscard]] T *operator->() { return &Value(); }
    [[nodiscard]] const T *operator->() const { return &Value(); }
    [[nodiscard]] T &operator*() & { return Value(); }
    [[nodiscard]] const T &operator*() const & { return Value(); }
    [[nodiscard]] T operator*() && { return std::move(*this).Value(); }
    [[nodiscard]] const T &&operator*() const && = delete;

    static Result Success(T value, TStatus status = {}) {
        Result result;
        result.m_Code = BML_OK;
        result.m_Status = std::move(status);
        if constexpr (std::is_same_v<TStatus, BML::Error>)
            result.m_Status.Code = BML_OK;
        if constexpr (std::is_move_constructible_v<T>)
            result.m_Value.emplace(std::move(value));
        else
            result.m_Value.emplace(value);
        return result;
    }

    static Result Failure(int code, TStatus status = {}) {
        Result result;
        const int normalized = Detail::NormalizeFailureCode(code);
        result.m_Code = normalized;
        result.m_Status = std::move(status);
        if constexpr (std::is_same_v<TStatus, BML::Error>)
            result.m_Status.Code = normalized;
        return result;
    }

private:
    static TStatus CopyOrMoveStatus(TStatus &status) {
        if constexpr (std::is_copy_constructible_v<TStatus>)
            return status;
        else
            return std::move(status);
    }

    void AssignStatus(TStatus &status) {
        if constexpr (std::is_copy_assignable_v<TStatus>)
            m_Status = status;
        else
            m_Status = std::move(status);
    }

    void RequireValue() const {
        if (m_Code == BML_OK && m_Value.has_value())
            return;
        if (m_Code == BML_OK)
            throw ResultError(BML_ERROR_FAIL, "BML Result value was already consumed");
        if constexpr (std::is_same_v<TStatus, BML::Error>) {
            throw ResultError(BML::Error{m_Code, m_Status.Message});
        } else {
            const std::string_view detail = Detail::DiagnosticText(m_Status, 0);
            throw ResultError(m_Code, std::string(detail));
        }
    }

    int m_Code = BML_ERROR_FAIL;
    TStatus m_Status{};
    std::optional<T> m_Value;
};

template <class TStatus>
class [[nodiscard]] Result<void, TStatus> {
public:
    Result() noexcept(std::is_nothrow_default_constructible_v<TStatus>) : m_Code(BML_ERROR_FAIL) {
        if constexpr (std::is_same_v<TStatus, BML::Error>)
            m_Status.Code = BML_ERROR_FAIL;
    }

    Result(const Result &) = default;
    Result &operator=(const Result &) = default;
    Result(Result &&) = default;
    Result &operator=(Result &&) = default;

    [[nodiscard]] bool Ok() const noexcept { return m_Code == BML_OK; }
    [[nodiscard]] explicit operator bool() const noexcept { return Ok(); }
    [[nodiscard]] bool HasValue() const noexcept { return m_Code == BML_OK; }
    [[nodiscard]] int Code() const noexcept { return m_Code; }
    [[nodiscard]] const TStatus &GetStatus() const noexcept { return m_Status; }

    template <class U = TStatus, std::enable_if_t<std::is_same_v<U, BML::Error>, int> = 0>
    [[nodiscard]] const BML::Error &Error() const noexcept {
        return m_Status;
    }

    void Value() const {
        if (m_Code == BML_OK)
            return;
        if constexpr (std::is_same_v<TStatus, BML::Error>) {
            throw ResultError(BML::Error{m_Code, m_Status.Message});
        } else {
            const std::string_view detail = Detail::DiagnosticText(m_Status, 0);
            throw ResultError(m_Code, std::string(detail));
        }
    }

    // Transitional Phase 1 alias retained until Phase 4 cleanup.
    void Take() const { Value(); }

    static Result Success(TStatus status = {}) {
        Result result;
        result.m_Code = BML_OK;
        result.m_Status = std::move(status);
        if constexpr (std::is_same_v<TStatus, BML::Error>)
            result.m_Status.Code = BML_OK;
        return result;
    }

    static Result Failure(int code, TStatus status = {}) {
        Result result;
        const int normalized = Detail::NormalizeFailureCode(code);
        result.m_Code = normalized;
        result.m_Status = std::move(status);
        if constexpr (std::is_same_v<TStatus, BML::Error>)
            result.m_Status.Code = normalized;
        return result;
    }

private:
    int m_Code = BML_ERROR_FAIL;
    TStatus m_Status{};
};

} // namespace BML

#endif // BML_RESULT_HPP
