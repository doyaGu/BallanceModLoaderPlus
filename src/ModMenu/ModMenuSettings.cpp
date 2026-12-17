#include "ModMenu/ModMenuSettings.h"

#include <utility>

bool ModMenuSettings::Register(std::string owner,
                               std::shared_ptr<IModMenuSettingsProvider> provider) {
    if (owner.empty() || !provider)
        return false;

    std::lock_guard<std::mutex> lock(m_Mutex);
    for (const Entry &entry : m_Entries) {
        if (entry.owner == owner)
            return false;
    }

    Entry entry;
    entry.owner = std::move(owner);
    entry.generation = m_NextGeneration++;
    entry.provider = std::move(provider);
    m_Entries.push_back(std::move(entry));
    return true;
}

bool ModMenuSettings::Unregister(std::string_view owner) {
    if (owner.empty())
        return false;

    std::shared_ptr<IModMenuSettingsProvider> removed;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        for (auto it = m_Entries.begin(); it != m_Entries.end(); ++it) {
            if (it->owner == owner) {
                removed = std::move(it->provider);
                m_Entries.erase(it);
                return true;
            }
        }
    }
    return false;
}

std::size_t ModMenuSettings::RemoveOwner(std::string_view owner) {
    return Unregister(owner) ? 1u : 0u;
}

std::uint64_t ModMenuSettings::Generation(std::string_view owner) const noexcept {
    if (owner.empty())
        return 0;

    std::lock_guard<std::mutex> lock(m_Mutex);
    for (const Entry &entry : m_Entries) {
        if (entry.owner == owner)
            return entry.generation;
    }
    return 0;
}

ModMenuSettings::LookupResult ModMenuSettings::Find(std::string_view owner) const {
    LookupResult result;
    if (owner.empty())
        return result;

    std::lock_guard<std::mutex> lock(m_Mutex);
    for (const Entry &entry : m_Entries) {
        if (entry.owner == owner) {
            result.generation = entry.generation;
            result.provider = entry.provider;
            return result;
        }
    }
    return result;
}
