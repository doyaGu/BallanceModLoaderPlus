#ifndef BML_CONFIGSTORE_H
#define BML_CONFIGSTORE_H

#include <cstddef>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class Config;
class IMod;

// Owns the config registry and keeps its id index consistent. ModContext
// serializes access with m_Mutex; this class enforces owner identity and
// container invariants, not synchronization.
class ConfigStore {
public:
    bool Contains(const std::string &modId) const;
    Config *Add(const std::string &modId, IMod *owner, std::unique_ptr<Config> config);
    std::unique_ptr<Config> Remove(const std::string &modId, IMod *owner, Config *config);
    Config *Find(const std::string &modId, const IMod *owner) const;
    std::vector<Config *> Snapshot() const;
    void RetainUnsaved(std::unique_ptr<Config> config);
    std::vector<Config *> Unsaved() const;

private:
    std::vector<std::unique_ptr<Config>> m_Configs;
    struct RetainedConfig {
        std::unique_ptr<Config> Values;
        bool RetryAllowed;
    };
    std::unordered_map<std::string, RetainedConfig> m_Unsaved;
    std::unordered_map<std::string, std::size_t> m_Index;
};

#endif // BML_CONFIGSTORE_H
