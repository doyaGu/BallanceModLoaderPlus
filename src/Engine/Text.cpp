#include "Engine/Text.h"

#include <algorithm>
#include <climits>
#include <vector>
#include "StringUtils.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace BML::CKText {
namespace {

constexpr unsigned kCodePageUtf8 = 65001u;
constexpr unsigned kCodePageGb18030 = 54936u;

bool ContainsNul(std::string_view text) noexcept {
    return text.find('\0') != std::string_view::npos;
}

bool IsAsciiNoNul(std::string_view text) noexcept {
    for (const char byte : text) {
        const auto ch = static_cast<unsigned char>(byte);
        if (ch == 0u || ch >= 0x80u)
            return false;
    }
    return true;
}

#ifdef BML_TEST
thread_local const EnginePathTestHooks *g_EnginePathTestHooks = nullptr;
#endif

#ifdef _WIN32
bool Widen(std::string_view text, unsigned codePage, DWORD flags, std::wstring &out) {
    if (text.empty()) {
        out.clear();
        return true;
    }
    if (text.size() > static_cast<std::size_t>(INT_MAX))
        return false;
    const int size = static_cast<int>(text.size());
    const int wideSize = MultiByteToWideChar(codePage, flags, text.data(), size, nullptr, 0);
    if (wideSize <= 0)
        return false;
    out.assign(static_cast<std::size_t>(wideSize), L'\0');
    return MultiByteToWideChar(codePage, flags, text.data(), size, out.data(), wideSize) == wideSize;
}

// An exact conversion fails instead of substituting a best-fit or default
// character. UTF-8 and GB18030 require WC_ERR_INVALID_CHARS with null
// lpUsedDefaultChar on Win32.
bool Narrow(const std::wstring &wide, unsigned codePage, bool exact, std::string &out) {
    if (wide.empty()) {
        out.clear();
        return true;
    }
    if (wide.size() > static_cast<std::size_t>(INT_MAX))
        return false;
    const int wideSize = static_cast<int>(wide.size());
    const bool unicodePage = (codePage == CP_UTF8 || codePage == kCodePageGb18030);
    const DWORD flags = unicodePage
                            ? (exact ? WC_ERR_INVALID_CHARS : 0)
                            : (exact ? WC_NO_BEST_FIT_CHARS : 0);
    BOOL usedDefault = FALSE;
    BOOL *defaulted = (exact && !unicodePage) ? &usedDefault : nullptr;
    const int size = WideCharToMultiByte(
        codePage, flags, wide.data(), wideSize, nullptr, 0, nullptr, defaulted);
    if (size <= 0 || usedDefault)
        return false;
    out.assign(static_cast<std::size_t>(size), '\0');
    usedDefault = FALSE;
    if (WideCharToMultiByte(codePage, flags, wide.data(), wideSize,
                            out.data(), size, nullptr, defaulted) != size ||
        usedDefault) {
        out.clear();
        return false;
    }
    if (exact) {
        std::wstring roundTrip;
        if (!Widen(out, codePage, unicodePage ? MB_ERR_INVALID_CHARS : 0, roundTrip) || roundTrip != wide) {
            out.clear();
            return false;
        }
    }
    return true;
}

bool WidePathExists(const std::wstring &path) {
    if (path.empty() || path.find(L'\0') != std::wstring::npos)
        return false;
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::wstring QueryWideShortPath(const std::wstring &path) {
    if (path.empty() || path.find(L'\0') != std::wstring::npos)
        return {};
    const DWORD required = GetShortPathNameW(path.c_str(), nullptr, 0);
    if (required == 0)
        return {};
    std::wstring result(required, L'\0');
    const DWORD written = GetShortPathNameW(path.c_str(), result.data(), required);
    if (written == 0 || written >= required)
        return {};
    result.resize(written);
    return result;
}
#endif

EnginePathResult MakePathFailure(std::string_view utf8Path, std::string_view boundary) {
    EnginePathResult result;
    result.Ok = false;
    result.Strategy = EnginePathStrategy::Failed;
    result.Diagnostic = "Cannot encode path '";
    result.Diagnostic.append(utf8Path);
    result.Diagnostic += "' for CK engine (";
    result.Diagnostic.append(boundary);
    result.Diagnostic += ")";
    return result;
}

} // namespace

#ifdef BML_TEST
ScopedEnginePathTestHooks::ScopedEnginePathTestHooks(const EnginePathTestHooks &hooks)
    : m_Previous(g_EnginePathTestHooks), m_Current(hooks) {
    g_EnginePathTestHooks = &m_Current;
}

ScopedEnginePathTestHooks::~ScopedEnginePathTestHooks() {
    g_EnginePathTestHooks = m_Previous;
}
#endif

#if BML_RUNTIME_SDL
bool EncodeNativeText(std::string_view utf8, std::string &native, unsigned codePage) {
    (void) codePage;
    if (!utils::IsValidUtf8(utf8))
        return false;
    native.assign(utf8);
    return true;
}

bool TryUtf8Text(std::string_view native, std::string &utf8, unsigned codePage) {
    (void) codePage;
    if (!utils::IsValidUtf8(native)) {
        utf8.clear();
        return false;
    }
    utf8.assign(native);
    return true;
}

std::string_view Utf8Text(std::string_view native, std::string &storage, unsigned codePage) {
    (void) codePage;
    if (utils::IsValidUtf8(native))
        return native;
    storage.clear();
    return storage;
}

#else
bool EncodeNativeText(std::string_view utf8, std::string &native, unsigned codePage) {
    if (!utils::IsValidUtf8(utf8))
        return false;
    if (utf8.empty()) {
        native.clear();
        return true;
    }
    const unsigned page = codePage == ActiveCodePage ? GetACP() : codePage;
    if (IsAsciiNoNul(utf8) || page == CP_UTF8) {
        native.assign(utf8);
        return true;
    }
    std::wstring wide;
    std::string converted;
    if (!Widen(utf8, CP_UTF8, MB_ERR_INVALID_CHARS, wide) ||
        !Narrow(wide, page, true, converted))
        return false;
    native.swap(converted);
    return true;
}

bool TryUtf8Text(std::string_view native, std::string &utf8, unsigned codePage) {
    if (ContainsNul(native)) {
        utf8.clear();
        return false;
    }
    if (native.empty()) {
        utf8.clear();
        return true;
    }
    if (IsAsciiNoNul(native)) {
        utf8.assign(native);
        return true;
    }
    const unsigned page = codePage == ActiveCodePage ? GetACP() : codePage;
    if (page == CP_UTF8) {
        if (!utils::IsValidUtf8(native)) {
            utf8.clear();
            return false;
        }
        utf8.assign(native);
        return true;
    }
    std::wstring wide;
    std::string converted;
    if (!Widen(native, page, MB_ERR_INVALID_CHARS, wide) ||
        !Narrow(wide, CP_UTF8, true, converted)) {
        utf8.clear();
        return false;
    }
    utf8.swap(converted);
    return true;
}

std::string_view Utf8Text(std::string_view native, std::string &storage, unsigned codePage) {
    if (ContainsNul(native)) {
        storage.clear();
        return storage;
    }
    if (native.empty() || IsAsciiNoNul(native))
        return native;
    const unsigned page = codePage == ActiveCodePage ? GetACP() : codePage;
    if (page == CP_UTF8) {
        if (utils::IsValidUtf8(native))
            return native;
        storage.clear();
        return storage;
    }
    if (!TryUtf8Text(native, storage, page)) {
        storage.clear();
    }
    return storage;
}
#endif

std::string DecodeEnginePath(std::string_view native, unsigned codePage) {
#ifdef _WIN32
    if (ContainsNul(native))
        return {};
    std::wstring wide;
    const unsigned page = codePage == ActiveCodePage ? GetACP() : codePage;
    if (!Widen(native, page, MB_ERR_INVALID_CHARS, wide))
        return {};
    return utils::Utf16ToUtf8(wide);
#else
    (void) codePage;
    return utils::IsValidUtf8(native) ? std::string(native) : std::string();
#endif
}

EnginePathResult EncodeEnginePath(std::string_view utf8Path, unsigned codePage) {
    if (utf8Path.empty())
        return MakePathFailure(utf8Path, "empty path");
    if (!utils::IsValidUtf8(utf8Path))
        return MakePathFailure(utf8Path, "invalid UTF-8 or embedded NUL");

#ifdef BML_TEST
    if (g_EnginePathTestHooks && g_EnginePathTestHooks->SimulateRetailWin32) {
        const auto &hooks = *g_EnginePathTestHooks;
        std::string encoded;
        if (hooks.TryEncodeAcp && hooks.TryEncodeAcp(utf8Path, codePage, encoded) && !encoded.empty()) {
            return {true, EnginePathStrategy::ActiveCodePage, std::move(encoded), {}};
        }
        if (!hooks.PathExists || !hooks.PathExists(utf8Path)) {
            return MakePathFailure(
                utf8Path,
                "active code page exact round-trip failed and path does not exist for 8.3 short-path fallback");
        }
        const std::string shortPath =
            hooks.ResolveShortPathUtf8 ? hooks.ResolveShortPathUtf8(utf8Path) : std::string();
        if (shortPath.empty()) {
            return MakePathFailure(
                utf8Path,
                "active code page exact round-trip failed and no 8.3 short path is available");
        }
        if (hooks.TryEncodeAcp && hooks.TryEncodeAcp(shortPath, codePage, encoded) && !encoded.empty()) {
            return {true, EnginePathStrategy::ShortPath, std::move(encoded), {}};
        }
        return MakePathFailure(
            utf8Path,
            "active code page exact round-trip failed and 8.3 short path also failed active code page round-trip");
    }
#endif

#ifndef _WIN32
    (void) codePage;
    return {true, EnginePathStrategy::Utf8, std::string(utf8Path), {}};
#else
    std::string path(utf8Path);
    if (path.find("://") == std::string::npos)
        std::replace(path.begin(), path.end(), '/', '\\');
    const unsigned page = codePage == ActiveCodePage ? GetACP() : codePage;
    if (page == CP_UTF8 || IsAsciiNoNul(path)) {
        return {true,
                page == CP_UTF8 ? EnginePathStrategy::Utf8 : EnginePathStrategy::ActiveCodePage,
                std::move(path),
                {}};
    }

    std::wstring widePath;
    if (!Widen(path, CP_UTF8, MB_ERR_INVALID_CHARS, widePath))
        return MakePathFailure(utf8Path, "UTF-8 to UTF-16 conversion failed");

    std::string encoded;
    if (Narrow(widePath, page, true, encoded) && !encoded.empty())
        return {true, EnginePathStrategy::ActiveCodePage, std::move(encoded), {}};

    if (!WidePathExists(widePath)) {
        return MakePathFailure(
            utf8Path,
            "active code page exact round-trip failed and path does not exist for 8.3 short-path fallback");
    }

    const std::wstring shortWide = QueryWideShortPath(widePath);
    if (shortWide.empty()) {
        return MakePathFailure(
            utf8Path,
            "active code page exact round-trip failed and no 8.3 short path is available");
    }

    if (Narrow(shortWide, page, true, encoded) && !encoded.empty())
        return {true, EnginePathStrategy::ShortPath, std::move(encoded), {}};

    return MakePathFailure(
        utf8Path,
        "active code page exact round-trip failed and 8.3 short path also failed active code page round-trip");
#endif
}

} // namespace BML::CKText
