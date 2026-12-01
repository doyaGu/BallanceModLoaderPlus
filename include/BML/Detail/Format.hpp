#ifndef BML_DETAIL_FORMAT_HPP
#define BML_DETAIL_FORMAT_HPP

#include <string>
#include <string_view>
#include <utility>

#if defined(__has_include)
#if __has_include(<version>)
#include <version>
#endif
#endif

#if !defined(BML_NO_STD_FORMAT) && defined(__cpp_lib_format) && __cpp_lib_format >= 202110L
#if !defined(__has_include) || __has_include(<format>)
#include <format>
#define BML_HAS_STD_FORMAT 1
#endif
#endif

#ifndef BML_HAS_STD_FORMAT
#define BML_HAS_STD_FORMAT 0
#endif

namespace BML::Detail {

#if BML_HAS_STD_FORMAT
template <class Sink, class... Args>
inline void FormatTo(Sink &&sink, std::format_string<Args...> fmt, Args &&...args) noexcept {
    try {
        const std::string formatted = std::format(fmt, std::forward<Args>(args)...);
        sink(std::string_view(formatted));
    } catch (...) {
        // Non-formatting, non-recursive fallback: logging and HUD notices never terminate.
        sink(std::string_view("[format error]"));
    }
}
#endif

} // namespace BML::Detail

#endif // BML_DETAIL_FORMAT_HPP
