#ifndef BML_CUSTOMMAPLOAD_H
#define BML_CUSTOMMAPLOAD_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace CustomMapLoad {

constexpr char NameKey[] = "CustomMapName";

// Each attempt owns a distinct progress object. A hook returning after rollback
// can only complete its original attempt, even if the same file is loaded again.
class ObjectLoadProgress {
public:
    enum class State { Waiting, Claimed, Loaded, Failed };

    ObjectLoadProgress(std::string loadPath, std::string sourcePath)
        : m_LoadPath(std::move(loadPath)), m_SourcePath(std::move(sourcePath)) {}

    bool Claim(bool matchesLoadNode, std::string_view path) noexcept {
        if (!matchesLoadNode || m_State != State::Waiting || path != m_LoadPath)
            return false;
        m_State = State::Claimed;
        return true;
    }

    void Complete(bool loaded) noexcept {
        if (m_State == State::Claimed)
            m_State = loaded ? State::Loaded : State::Failed;
    }

    State GetState() const noexcept { return m_State; }
    const std::string &SourcePath() const noexcept { return m_SourcePath; }

private:
    std::string m_LoadPath;
    std::string m_SourcePath;
    State m_State = State::Waiting;
};

inline std::uint64_t HashPath(std::wstring_view path) {
    std::uint64_t hash = 14695981039346656037ull;
    for (wchar_t character : path) {
        const std::uint16_t value = character == L'/'
            ? static_cast<std::uint16_t>(L'\\')
            : static_cast<std::uint16_t>(character);
        hash ^= value & 0xffu;
        hash *= 1099511628211ull;
        hash ^= value >> 8u;
        hash *= 1099511628211ull;
    }
    return hash;
}

inline void AppendHex(std::wstring &text, std::uint64_t value) {
    constexpr wchar_t Digits[] = L"0123456789ABCDEF";
    for (int shift = 60; shift >= 0; shift -= 4)
        text.push_back(Digits[(value >> shift) & 0x0fu]);
}

inline std::wstring MakeTempFileName(std::wstring_view sourcePath,
                                     std::wstring_view extension,
                                     std::uint64_t attempt) {
    std::wstring name;
    name.reserve(16u + 1u + 16u + extension.size());
    AppendHex(name, HashPath(sourcePath));
    name.push_back(L'-');
    AppendHex(name, attempt);
    name.append(extension);
    return name;
}

} // namespace CustomMapLoad

#endif // BML_CUSTOMMAPLOAD_H
