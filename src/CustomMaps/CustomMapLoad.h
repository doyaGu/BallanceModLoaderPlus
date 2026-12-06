#ifndef BML_CUSTOMMAPLOAD_H
#define BML_CUSTOMMAPLOAD_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace CustomMapLoad {

constexpr char NameKey[] = "CustomMapName";

struct ObjectLoadTicket {
    std::uint64_t Attempt;
    std::string SourcePath;
};

class ObjectLoadProgress {
public:
    enum class State { Waiting, Claimed, Loaded, Failed };

    ObjectLoadProgress(std::uint64_t attempt, std::string path)
        : m_Attempt(attempt), m_Path(std::move(path)) {}

    bool Claim(std::string_view path) noexcept {
        if (m_State != State::Waiting || path != m_Path)
            return false;
        m_State = State::Claimed;
        return true;
    }

    void Complete(std::uint64_t attempt, bool loaded) noexcept {
        if (attempt == m_Attempt && m_State == State::Claimed)
            m_State = loaded ? State::Loaded : State::Failed;
    }

    State GetState() const noexcept { return m_State; }

private:
    std::uint64_t m_Attempt;
    std::string m_Path;
    State m_State = State::Waiting;
};

inline std::uint64_t HashPathUtf8(std::string_view path) {
    std::uint64_t hash = 14695981039346656037ull;
    for (char ch : path) {
        const unsigned char value = ch == '/' ? static_cast<unsigned char>('\\')
                                              : static_cast<unsigned char>(ch);
        hash ^= value;
        hash *= 1099511628211ull;
    }
    return hash;
}

inline void AppendHexUtf8(std::string &text, std::uint64_t value) {
    constexpr char Digits[] = "0123456789ABCDEF";
    for (int shift = 60; shift >= 0; shift -= 4)
        text.push_back(Digits[(value >> shift) & 0x0fu]);
}

inline std::string MakeTempFileNameUtf8(std::string_view sourcePath,
                                        std::string_view extension,
                                        std::uint64_t attempt) {
    std::string name;
    name.reserve(16u + 1u + 16u + extension.size());
    AppendHexUtf8(name, HashPathUtf8(sourcePath));
    name.push_back('-');
    AppendHexUtf8(name, attempt);
    name.append(extension);
    return name;
}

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
