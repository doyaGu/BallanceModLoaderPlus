#ifndef BML_ENGINE_TEXT_H
#define BML_ENGINE_TEXT_H

#include <string>
#include <string_view>

// SDL uses UTF-8 for CK strings. Retail Virtools uses the active code page.
// Convert at the CK boundary so the rest of BML stays in UTF-8.
namespace BML::CKText {

// CP_ACP. Tests pass an explicit code page.
inline constexpr unsigned ActiveCodePage = 0;

// Returns false when the engine cannot represent the UTF-8 input.
bool EncodeNativeText(std::string_view utf8, std::string &native,
                      unsigned codePage = ActiveCodePage);

// Decodes engine text according to its runtime, even if ACP bytes happen to
// form a valid UTF-8 sequence. Returns false on invalid bytes or embedded NUL.
bool TryUtf8Text(std::string_view native, std::string &utf8,
                 unsigned codePage = ActiveCodePage);

// Convenience view wrapper over TryUtf8Text. Returns an empty view on failure.
std::string_view Utf8Text(std::string_view native, std::string &storage,
                          unsigned codePage = ActiveCodePage);

enum class EnginePathStrategy {
    Failed = 0,
    Utf8,
    ActiveCodePage,
    ShortPath,
};

struct EnginePathResult {
    bool Ok = false;
    EnginePathStrategy Strategy = EnginePathStrategy::Failed;
    std::string EncodedPath;
    // UTF-8 diagnostic containing the original UTF-8 path and failure boundary.
    std::string Diagnostic;
};

// Encodes a UTF-8 filesystem path for CKPathManager / CKContext APIs.
// On SDL (including Windows SDL), passes validated UTF-8 directly.
// On retail Win32 Virtools, requires exact active-code-page round-trip,
// falling back only to an existing 8.3 short path that passes the same check.
EnginePathResult EncodeEnginePath(std::string_view utf8Path,
                                  unsigned codePage = ActiveCodePage);

#ifdef BML_TEST
struct EnginePathTestHooks {
    bool SimulateRetailWin32 = false;
    bool (*TryEncodeAcp)(std::string_view utf8Path, unsigned codePage, std::string &encoded) = nullptr;
    bool (*PathExists)(std::string_view utf8Path) = nullptr;
    std::string (*ResolveShortPathUtf8)(std::string_view utf8Path) = nullptr;
};

class ScopedEnginePathTestHooks {
public:
    explicit ScopedEnginePathTestHooks(const EnginePathTestHooks &hooks);
    ~ScopedEnginePathTestHooks();
    ScopedEnginePathTestHooks(const ScopedEnginePathTestHooks &) = delete;
    ScopedEnginePathTestHooks &operator=(const ScopedEnginePathTestHooks &) = delete;

private:
    const EnginePathTestHooks *m_Previous = nullptr;
    EnginePathTestHooks m_Current;
};
#endif

} // namespace BML::CKText

#endif // BML_ENGINE_TEXT_H
