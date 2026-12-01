#ifndef BML_LOG_HPP
#define BML_LOG_HPP

#include "BML/Context.hpp"
#include "BML/Detail/Format.hpp"

#include <string_view>
#include <utility>

namespace BML::Log {

// Diagnostic logging view. BML_ModContextInterface::Log validates main-thread
// ownership via WithModContext; this void wrapper is best-effort on the game
// thread and discards off-thread calls.
class BML_DETAIL_MODULE_LOCAL View final {
public:
    explicit View(const Mod::Context &context) noexcept : m_Context(context) {}

    void Info(std::string_view message) const noexcept {
        (void)Mod::Detail::ContextAccess::WriteLog(m_Context, BML_LOG_INFO, message);
    }

    void Warn(std::string_view message) const noexcept {
        (void)Mod::Detail::ContextAccess::WriteLog(m_Context, BML_LOG_WARN, message);
    }

    void Error(std::string_view message) const noexcept {
        (void)Mod::Detail::ContextAccess::WriteLog(m_Context, BML_LOG_ERROR, message);
    }

#if BML_HAS_STD_FORMAT
    template <class... Args>
        requires (sizeof...(Args) > 0)
    void Info(std::format_string<Args...> fmt, Args &&...args) const noexcept {
        BML::Detail::FormatTo([this](std::string_view text) noexcept { Info(text); },
                              fmt, std::forward<Args>(args)...);
    }

    template <class... Args>
        requires (sizeof...(Args) > 0)
    void Warn(std::format_string<Args...> fmt, Args &&...args) const noexcept {
        BML::Detail::FormatTo([this](std::string_view text) noexcept { Warn(text); },
                              fmt, std::forward<Args>(args)...);
    }

    template <class... Args>
        requires (sizeof...(Args) > 0)
    void Error(std::format_string<Args...> fmt, Args &&...args) const noexcept {
        BML::Detail::FormatTo([this](std::string_view text) noexcept { Error(text); },
                              fmt, std::forward<Args>(args)...);
    }
#endif

private:
    Mod::Context m_Context;
};

} // namespace BML::Log

inline BML::Log::View BML::Mod::Context::Log() const noexcept {
    return BML::Log::View(*this);
}

#endif // BML_LOG_HPP
