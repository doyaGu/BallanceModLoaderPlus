#include "Loader/ModDefinitionValidation.h"

#include "BML/SemVer.hpp"

#include <algorithm>
#include <charconv>
#include <vector>

namespace BML {

bool IsModId(std::string_view value) noexcept {
    return !value.empty() && value != "." && value != ".." &&
           std::ranges::all_of(value, [](char ch) {
               return SemVer::Detail::IsIdentifierCharacter(ch) || ch == '_' || ch == '.';
           });
}

bool ParseLoaderVersion(std::string_view text, BMLVersion &version) noexcept {
    std::array<std::string_view, 3> fields;
    if (!SemVer::Detail::ParseCore(text, fields))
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
    const auto parsed = SemVer::Version::Parse(text);
    if (!parsed)
        return std::nullopt;
    return ModVersion({parsed->Major(), parsed->Minor(), parsed->Patch()},
                      parsed->Prerelease(),
                      parsed->Precedence());
}

std::strong_ordering ModVersion::ComparePrecedence(const ModVersion &other) const noexcept {
    for (std::size_t index = 0; index < m_Core.size(); ++index) {
        const auto order = SemVer::Detail::CompareNumbers(m_Core[index], other.m_Core[index]);
        if (order != 0)
            return order;
    }

    if (m_Prerelease.empty() || other.m_Prerelease.empty())
        return m_Prerelease.empty() <=> other.m_Prerelease.empty();
    auto left = SemVer::Detail::Identifiers(m_Prerelease);
    auto right = SemVer::Detail::Identifiers(other.m_Prerelease);
    return std::lexicographical_compare_three_way(
        left.begin(), left.end(), right.begin(), right.end(),
        SemVer::Detail::ComparePrereleaseIdentifiers);
}

bool MeetsModVersion(const ModVersion &provided, std::string_view minimum) noexcept {
    if (minimum.empty())
        return true;
    const auto required = ModVersion::Parse(minimum);
    return required && provided.ComparePrecedence(*required) >= 0;
}

namespace {
struct CanonicalDependencyKey {
    std::string_view Id;
    bool Optional = false;
    bool HasFloor = false;
    bool ValidFloor = true;
    std::string_view Floor;

    auto operator<=>(const CanonicalDependencyKey &) const noexcept = default;
};

CanonicalDependencyKey MakeCanonicalDependencyKey(const ModDependency &dependency) noexcept {
    CanonicalDependencyKey key{dependency.Id, dependency.Optional, false, true, {}};
    if (dependency.MinVersion.empty())
        return key;
    key.HasFloor = true;
    if (const auto parsed = SemVer::Version::Parse(dependency.MinVersion)) {
        key.ValidFloor = true;
        key.Floor = parsed->Precedence();
    } else {
        key.ValidFloor = false;
        key.Floor = dependency.MinVersion;
    }
    return key;
}
} // namespace

bool SameModDependencySet(std::span<const ModDependency> left,
                          std::span<const ModDependency> right) {
    if (left.size() != right.size())
        return false;

    std::vector<CanonicalDependencyKey> leftKeys;
    std::vector<CanonicalDependencyKey> rightKeys;
    leftKeys.reserve(left.size());
    rightKeys.reserve(right.size());
    for (const auto &dependency : left)
        leftKeys.push_back(MakeCanonicalDependencyKey(dependency));
    for (const auto &dependency : right)
        rightKeys.push_back(MakeCanonicalDependencyKey(dependency));

    std::sort(leftKeys.begin(), leftKeys.end());
    std::sort(rightKeys.begin(), rightKeys.end());
    return leftKeys == rightKeys;
}

} // namespace BML
