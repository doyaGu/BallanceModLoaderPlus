#pragma once

#include "ScriptModDefinition.h"

namespace BML {

// Prepare before unloading anything. On commit the same buffer takes ownership
// of the old list, so even a later batch rollback needs no further allocations.
class ScriptDependencyExchange {
public:
    bool Prepare(const ScriptModDefinition &definition) noexcept {
        try {
            std::vector<ModDependency> next;
            next.reserve(definition.Dependencies.size());
            for (const auto &dep : definition.Dependencies) {
                if (dep.Id.empty())
                    continue;
                next.emplace_back(dep.Id.c_str(), dep.MinVersion, dep.Optional);
                if (!next.back().id)
                    return false;
            }
            m_Entries.swap(next);
            return true;
        } catch (...) {
            return false;
        }
    }

    void Exchange(std::vector<ModDependency> &live) noexcept {
        live.swap(m_Entries);
    }

private:
    std::vector<ModDependency> m_Entries;
};

} // namespace BML
