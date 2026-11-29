#ifndef BML_MODDEFINITIONVALIDATION_H
#define BML_MODDEFINITIONVALIDATION_H

#include "Loader/ModVersion.h"

#include <array>
#include <compare>
#include <optional>
#include <string_view>

namespace BML {
bool IsModId(std::string_view value) noexcept;
bool ParseLoaderVersion(std::string_view text, BMLVersion &version) noexcept;

// Parsed views borrow from the input. Keep the input alive while comparing versions.
class ModVersion {
public:
    static std::optional<ModVersion> Parse(std::string_view text) noexcept;
    std::strong_ordering ComparePrecedence(const ModVersion &other) const noexcept;

private:
    ModVersion(std::array<std::string_view, 3> core, std::string_view prerelease) noexcept
        : m_Core(core), m_Prerelease(prerelease) {}

    std::array<std::string_view, 3> m_Core;
    std::string_view m_Prerelease;
};

bool MeetsModVersion(const ModVersion &provided, std::string_view minimum) noexcept;
} // namespace BML

#endif
