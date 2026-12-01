#ifndef BML_SEMVER_HPP
#define BML_SEMVER_HPP

#include <algorithm>
#include <array>
#include <compare>
#include <optional>
#include <ranges>
#include <string_view>

namespace BML::SemVer {

namespace Detail {

inline bool IsDigit(char ch) noexcept {
    return ch >= '0' && ch <= '9';
}

inline bool IsIdentifierCharacter(char ch) noexcept {
    return IsDigit(ch) || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '-';
}

inline bool IsIdentifier(std::string_view text) noexcept {
    return !text.empty() && std::ranges::all_of(text, IsIdentifierCharacter);
}

inline bool IsNumericIdentifier(std::string_view text) noexcept {
    return !text.empty() && std::ranges::all_of(text, IsDigit);
}

inline bool HasLeadingZero(std::string_view text) noexcept {
    return text.size() > 1 && text.front() == '0';
}

inline auto Identifiers(std::string_view text) noexcept {
    return text | std::views::split('.') | std::views::transform([](auto token) {
        return std::string_view(token.begin(), token.end());
    });
}

inline bool ParseCore(std::string_view text, std::array<std::string_view, 3> &fields) noexcept {
    std::size_t count = 0;
    for (std::string_view token : Identifiers(text)) {
        if (count == fields.size() || !IsNumericIdentifier(token) || HasLeadingZero(token))
            return false;
        fields[count++] = token;
    }
    return count == fields.size();
}

// Core and numeric prerelease identifiers have no leading zeros, so length
// orders magnitudes without bounding numbers to fixed machine word width.
inline std::strong_ordering CompareNumbers(std::string_view left, std::string_view right) noexcept {
    if (left.size() != right.size())
        return left.size() <=> right.size();
    return left <=> right;
}

inline std::strong_ordering ComparePrereleaseIdentifiers(std::string_view left,
                                                         std::string_view right) noexcept {
    const bool leftNumeric = IsNumericIdentifier(left);
    const bool rightNumeric = IsNumericIdentifier(right);
    if (leftNumeric && rightNumeric)
        return CompareNumbers(left, right);
    if (leftNumeric != rightNumeric)
        return leftNumeric ? std::strong_ordering::less : std::strong_ordering::greater;
    return left <=> right;
}

} // namespace Detail

// Parsed views borrow from the input string; keep the input alive across comparisons.
class Version {
public:
    static std::optional<Version> Parse(std::string_view text) noexcept {
        const auto plus = text.find('+');
        if (plus != std::string_view::npos) {
            const auto build = text.substr(plus + 1);
            if (build.empty() || !std::ranges::all_of(Detail::Identifiers(build), Detail::IsIdentifier))
                return std::nullopt;
            text = text.substr(0, plus);
        }

        const std::string_view precedence = text;
        std::string_view prerelease;
        const auto dash = text.find('-');
        if (dash != std::string_view::npos) {
            prerelease = text.substr(dash + 1);
            if (prerelease.empty() ||
                !std::ranges::all_of(Detail::Identifiers(prerelease), [](std::string_view token) {
                    return Detail::IsIdentifier(token) &&
                           !(Detail::HasLeadingZero(token) && Detail::IsNumericIdentifier(token));
                })) {
                return std::nullopt;
            }
            text = text.substr(0, dash);
        }

        std::array<std::string_view, 3> core;
        if (!Detail::ParseCore(text, core))
            return std::nullopt;
        return Version(core, prerelease, precedence);
    }

    [[nodiscard]] std::strong_ordering ComparePrecedence(const Version &other) const noexcept {
        for (std::size_t index = 0; index < m_Core.size(); ++index) {
            const auto order = Detail::CompareNumbers(m_Core[index], other.m_Core[index]);
            if (order != 0)
                return order;
        }

        if (m_Prerelease.empty() || other.m_Prerelease.empty())
            return m_Prerelease.empty() <=> other.m_Prerelease.empty();
        auto left = Detail::Identifiers(m_Prerelease);
        auto right = Detail::Identifiers(other.m_Prerelease);
        return std::lexicographical_compare_three_way(
            left.begin(), left.end(), right.begin(), right.end(),
            Detail::ComparePrereleaseIdentifiers);
    }

    [[nodiscard]] std::string_view Major() const noexcept { return m_Core[0]; }
    [[nodiscard]] std::string_view Minor() const noexcept { return m_Core[1]; }
    [[nodiscard]] std::string_view Patch() const noexcept { return m_Core[2]; }
    [[nodiscard]] std::string_view Prerelease() const noexcept { return m_Prerelease; }
    [[nodiscard]] std::string_view Precedence() const noexcept { return m_Precedence; }

private:
    Version(std::array<std::string_view, 3> core, std::string_view prerelease,
            std::string_view precedence) noexcept
        : m_Core(core), m_Prerelease(prerelease), m_Precedence(precedence) {}

    std::array<std::string_view, 3> m_Core;
    std::string_view m_Prerelease;
    std::string_view m_Precedence;
};

[[nodiscard]] inline bool IsValid(std::string_view text) noexcept {
    return Version::Parse(text).has_value();
}

[[nodiscard]] inline std::optional<std::strong_ordering> Compare(std::string_view left,
                                                                 std::string_view right) noexcept {
    const auto lhs = Version::Parse(left);
    const auto rhs = Version::Parse(right);
    if (!lhs || !rhs)
        return std::nullopt;
    return lhs->ComparePrecedence(*rhs);
}

[[nodiscard]] inline bool Meets(const Version &provided, std::string_view minimum) noexcept {
    if (minimum.empty())
        return true;
    const auto required = Version::Parse(minimum);
    return required && provided.ComparePrecedence(*required) >= 0;
}

[[nodiscard]] inline bool Meets(std::string_view provided, std::string_view minimum) noexcept {
    const auto parsed = Version::Parse(provided);
    return parsed && Meets(*parsed, minimum);
}

} // namespace BML::SemVer

#endif // BML_SEMVER_HPP
