#include "Config/ConfigStore.h"

#include "Config/Config.h"

bool ConfigStore::Contains(const std::string &modId) const {
    return m_Index.find(modId) != m_Index.end();
}

Config *ConfigStore::Add(const std::string &modId, ModRecord *owner,
                         std::unique_ptr<Config> config) {
    if (!owner || !config || config->GetMod() != owner || Contains(modId) ||
        m_Owners.contains(owner))
        return nullptr;

    Config *rawConfig = config.get();
    const std::size_t position = m_Configs.size();
    m_Configs.push_back(std::move(config));
    bool indexed = false;
    try {
        const bool inserted = m_Index.emplace(modId, position).second;
        if (!inserted) {
            m_Configs.pop_back();
            return nullptr;
        }
        indexed = true;
        m_Owners.emplace(owner, rawConfig);
    } catch (...) {
        if (indexed)
            m_Index.erase(modId);
        m_Configs.pop_back();
        throw;
    }
    return rawConfig;
}

std::unique_ptr<Config> ConfigStore::Remove(const std::string &modId, ModRecord *owner,
                                            Config *config) {
    const auto it = m_Index.find(modId);
    if (it == m_Index.end() || it->second >= m_Configs.size() ||
        m_Configs[it->second].get() != config || m_Configs[it->second]->GetMod() != owner) {
        return nullptr;
    }

    const std::size_t position = it->second;
    std::unique_ptr<Config> removed = std::move(m_Configs[position]);
    m_Owners.erase(owner);
    m_Configs.erase(m_Configs.begin() + static_cast<std::ptrdiff_t>(position));
    m_Index.erase(it);
    for (auto &entry : m_Index) {
        if (entry.second > position)
            --entry.second;
    }
    return removed;
}

Config *ConfigStore::Find(const std::string &modId, const ModRecord *owner) const {
    const auto it = m_Index.find(modId);
    if (it == m_Index.end() || it->second >= m_Configs.size() ||
        m_Configs[it->second]->GetMod() != owner) {
        return nullptr;
    }
    return m_Configs[it->second].get();
}

Config *ConfigStore::Find(const ModRecord *owner) const noexcept {
    const auto found = m_Owners.find(owner);
    return found == m_Owners.end() ? nullptr : found->second;
}

std::vector<Config *> ConfigStore::Snapshot() const {
    std::vector<Config *> configs;
    configs.reserve(m_Configs.size());
    for (const auto &config : m_Configs)
        configs.push_back(config.get());
    return configs;
}

void ConfigStore::ReserveDetached() {
    m_Detached.reserve(m_Detached.size() + 1);
}

void ConfigStore::StoreDetached(std::unique_ptr<Config> config) {
    m_Detached.push_back(std::move(config));
}

std::unique_ptr<Config> ConfigStore::TakeDetached(const std::string &id) {
    for (auto it = m_Detached.begin(); it != m_Detached.end(); ++it) {
        if ((*it)->GetModID() == id) {
            auto config = std::move(*it);
            m_Detached.erase(it);
            return config;
        }
    }
    return {};
}

void ConfigStore::SaveDetached(const std::function<bool(Config &)> &save) {
    for (auto it = m_Detached.begin(); it != m_Detached.end();) {
        if (save(**it))
            it = m_Detached.erase(it);
        else
            ++it;
    }
}
