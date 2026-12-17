#include "Config/ConfigStore.h"

#include "Config/Config.h"

void ConfigStore::RetainUnsaved(std::unique_ptr<Config> config) {
    if (!config || !config->IsDirty() || !config->CanSave() || config->GetModID().empty())
        return;
    config->DetachOwner();
    const auto id = config->GetModID();
    m_Unsaved.insert_or_assign(id, RetainedConfig{std::move(config), true});
}

std::vector<Config *> ConfigStore::Unsaved() const {
    std::vector<Config *> result;
    for (const auto &entry : m_Unsaved) {
        if (entry.second.RetryAllowed && entry.second.Values->IsDirty() && !Contains(entry.first))
            result.push_back(entry.second.Values.get());
    }
    return result;
}

bool ConfigStore::Contains(const std::string &modId) const {
    return m_Index.find(modId) != m_Index.end();
}

Config *ConfigStore::Add(const std::string &modId, IMod *owner, std::unique_ptr<Config> config) {
    if (!owner || !config || config->GetMod() != owner || Contains(modId))
        return nullptr;

    const auto pending = m_Unsaved.find(modId);
    if (pending != m_Unsaved.end() && pending->second.Values->IsDirty() && config->CanSave())
        config->RestoreUnsavedValues(*pending->second.Values);

    Config *rawConfig = config.get();
    const std::size_t position = m_Configs.size();
    m_Configs.push_back(std::move(config));
    try {
        const bool inserted = m_Index.emplace(modId, position).second;
        if (!inserted) {
            m_Configs.pop_back();
            return nullptr;
        }
    } catch (...) {
        m_Configs.pop_back();
        throw;
    }
    if (pending != m_Unsaved.end()) {
        if (rawConfig->CanSave())
            m_Unsaved.erase(pending);
        else
            pending->second.RetryAllowed = false; // Do not overwrite an unreadable file on shutdown.
    }
    return rawConfig;
}

std::unique_ptr<Config> ConfigStore::Remove(
    const std::string &modId, IMod *owner, Config *config) {
    const auto it = m_Index.find(modId);
    if (it == m_Index.end() || it->second >= m_Configs.size() ||
        m_Configs[it->second].get() != config ||
        m_Configs[it->second]->GetMod() != owner) {
        return nullptr;
    }

    const std::size_t position = it->second;
    std::unique_ptr<Config> removed = std::move(m_Configs[position]);
    m_Configs.erase(m_Configs.begin() + static_cast<std::ptrdiff_t>(position));
    m_Index.erase(it);
    for (auto &entry : m_Index) {
        if (entry.second > position)
            --entry.second;
    }
    return removed;
}

Config *ConfigStore::Find(const std::string &modId, const IMod *owner) const {
    const auto it = m_Index.find(modId);
    if (it == m_Index.end() || it->second >= m_Configs.size() ||
        m_Configs[it->second]->GetMod() != owner) {
        return nullptr;
    }
    return m_Configs[it->second].get();
}

std::vector<Config *> ConfigStore::Snapshot() const {
    std::vector<Config *> configs;
    configs.reserve(m_Configs.size());
    for (const auto &config : m_Configs)
        configs.push_back(config.get());
    return configs;
}
