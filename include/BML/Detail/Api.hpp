#ifndef BML_DETAIL_API_HPP
#define BML_DETAIL_API_HPP

#include "BML/Interface.h"
#include "BML/Result.hpp"

#include <new>
#include <atomic>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#define BML_DETAIL_MODULE_LOCAL
#elif defined(__GNUC__) || defined(__clang__)
#define BML_DETAIL_MODULE_LOCAL __attribute__((visibility("hidden")))
#else
#define BML_DETAIL_MODULE_LOCAL
#endif

namespace BML::Detail {

template <class Interface>
const Interface *Bind(const char *id, uint16_t major = 1, size_t minimumSize = sizeof(Interface),
                      bool (*accept)(const Interface *) = nullptr) noexcept {
    // Host tables have process lifetime. A failed lookup is not cached, allowing
    // a later, declared provider to become available during activation.
    static std::atomic<const Interface *> cached{nullptr};
    if (const auto *table = cached.load(std::memory_order_acquire))
        return table->Header.StructSize >= minimumSize ? table : nullptr;
    const void *table = nullptr;
    if (BML_GetInterface(id, major, &table) != BML_OK)
        return nullptr;
    const auto *typed = static_cast<const Interface *>(table);
    if (!typed || typed->Header.StructSize < minimumSize || typed->Header.MajorVersion != major ||
        !typed->Header.InterfaceId || std::strcmp(typed->Header.InterfaceId, id) != 0)
        return nullptr;
    if (accept && !accept(typed))
        return nullptr;
    cached.store(typed, std::memory_order_release);
    return typed;
}

inline bool IsText(std::string_view text) noexcept {
    return text.find('\0') == std::string_view::npos;
}

template <class Body> int Guard(Body &&body) noexcept {
    try {
        return body();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

// Status-only C operations have the same Result contract as value-producing calls.
inline Result<void> ToResult(int code) noexcept {
    return code == BML_OK ? Result<void>::Success() : Result<void>::Failure(code);
}

} // namespace BML::Detail
#endif
