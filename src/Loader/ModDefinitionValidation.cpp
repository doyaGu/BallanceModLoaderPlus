#include "Loader/ModDefinitionValidation.h"

#include <algorithm>
#include <charconv>
#include <ranges>

namespace BML {
namespace {
bool IsDigit(char ch) noexcept {
    return ch >= '0' && ch <= '9';
}

bool IsIdentifierCharacter(char ch) noexcept {
    return IsDigit(ch) || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '-';
}

bool IsIdentifier(std::string_view text) noexcept {
    return !text.empty() && std::ranges::all_of(text, IsIdentifierCharacter);
}

bool IsNumericIdentifier(std::string_view text) noexcept {
    return !text.empty() && std::ranges::all_of(text, IsDigit);
}

bool HasLeadingZero(std::string_view text) noexcept {
    return text.size() > 1 && text.front() == '0';
}

auto Identifiers(std::string_view text) noexcept {
    return text | std::views::split('.') | std::views::transform([](auto token) {
        return std::string_view(token.begin(), token.end());
    });
}

bool ParseCore(std::string_view text, std::array<std::string_view, 3> &fields) noexcept {
    std::size_t count = 0;
    for (std::string_view token : Identifiers(text)) {
        if (count == fields.size() || !IsNumericIdentifier(token) || HasLeadingZero(token))
            return false;
        fields[count++] = token;
    }
    return count == fields.size();
}

// The core and numeric prerelease identifiers have no leading zeros, so their
// length gives magnitude without bounding the integer to a machine word.
std::strong_ordering CompareNumbers(std::string_view left, std::string_view right) noexcept {
    if (left.size() != right.size())
        return left.size() <=> right.size();
    return left <=> right;
}

std::strong_ordering ComparePrereleaseIdentifiers(std::string_view left, std::string_view right) noexcept {
    const bool leftNumeric = IsNumericIdentifier(left);
    const bool rightNumeric = IsNumericIdentifier(right);
    if (leftNumeric && rightNumeric)
        return CompareNumbers(left, right);
    if (leftNumeric != rightNumeric)
        return leftNumeric ? std::strong_ordering::less : std::strong_ordering::greater;
    return left <=> right;
}
} // namespace

bool IsModId(std::string_view value) noexcept {
    return !value.empty() && value != "." && value != ".." &&
           std::ranges::all_of(value, [](char ch) {
               return IsIdentifierCharacter(ch) || ch == '_' || ch == '.';
           });
}

bool ParseLoaderVersion(std::string_view text, BMLVersion &version) noexcept {
    std::array<std::string_view, 3> fields;
    if (!ParseCore(text, fields))
        return false;
    std::array<int, 3> numbers;
    for (std::size_t index = 0; index < fields.size(); ++index) {
        const auto &field = fields[index];
        if (std::from_chars(field.data(), field.data() + field.size(), numbers[index]).ec != std::errc{})
            return false;
    }
    version = BMLVersion(numbers[0], numbers[1], numbers[2]);
    return true;
}

std::optional<ModVersion> ModVersion::Parse(std::string_view text) noexcept {
    const auto plus = text.find('+');
    if (plus != std::string_view::npos) {
        const auto build = text.substr(plus + 1);
        if (build.empty() || !std::ranges::all_of(Identifiers(build), IsIdentifier))
            return std::nullopt;
        text = text.substr(0, plus);
    }

    std::string_view prerelease;
    const auto dash = text.find('-');
    if (dash != std::string_view::npos) {
        prerelease = text.substr(dash + 1);
        if (prerelease.empty() || !std::ranges::all_of(Identifiers(prerelease), [](std::string_view token) {
                return IsIdentifier(token) &&
                       !(HasLeadingZero(token) && IsNumericIdentifier(token));
            }))
            return std::nullopt;
        text = text.substr(0, dash);
    }

    std::array<std::string_view, 3> core;
    if (!ParseCore(text, core))
        return std::nullopt;
    return ModVersion(core, prerelease);
}

std::strong_ordering ModVersion::ComparePrecedence(const ModVersion &other) const noexcept {
    for (std::size_t index = 0; index < m_Core.size(); ++index) {
        const auto order = CompareNumbers(m_Core[index], other.m_Core[index]);
        if (order != 0)
            return order;
    }

    if (m_Prerelease.empty() || other.m_Prerelease.empty())
        return m_Prerelease.empty() <=> other.m_Prerelease.empty();
    auto left = Identifiers(m_Prerelease);
    auto right = Identifiers(other.m_Prerelease);
    return std::lexicographical_compare_three_way(
        left.begin(), left.end(), right.begin(), right.end(), ComparePrereleaseIdentifiers);
}

bool MeetsModVersion(const ModVersion &provided, std::string_view minimum) noexcept {
    if (minimum.empty())
        return true;
    const auto required = ModVersion::Parse(minimum);
    return required && provided.ComparePrecedence(*required) >= 0;
}
} // namespace BML
