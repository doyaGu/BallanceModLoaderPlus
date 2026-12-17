#ifndef BML_MOD_MENU_SETTINGS_H
#define BML_MOD_MENU_SETTINGS_H

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "ModMenu/ModMenuSession.h"

struct ModMenuSettingsSnapshot {
    std::uint64_t schemaRevision = 0;
    std::uint64_t valueRevision = 0;
    std::string diagnostic;
    std::vector<ModMenuCategoryDocument> categories;
};

struct ModMenuSettingsApplyResult {
    bool ok = false;
    std::uint64_t valueRevision = 0;
    std::string error;
};

// Generic external settings backend for a Mod whose configuration is owned
// outside BML's standard ModLoader/Configs/<id>.cfg store.
class IModMenuSettingsProvider {
public:
    virtual ~IModMenuSettingsProvider() = default;

    virtual bool QueryRevisions(std::uint64_t &schemaRevision,
                                std::uint64_t &valueRevision) const = 0;
    virtual bool BuildSettings(const ModMenuOwner &owner,
                               ModMenuSettingsSnapshot &outSnapshot) const = 0;
    virtual ModMenuSettingsApplyResult ApplyEdits(const ModMenuEditBatch &batch) = 0;
};

class ModMenuSettings final {
public:
    struct LookupResult {
        std::uint64_t generation = 0;
        std::shared_ptr<IModMenuSettingsProvider> provider;

        explicit operator bool() const noexcept { return provider != nullptr; }
    };

    bool Register(std::string owner,
                  std::shared_ptr<IModMenuSettingsProvider> provider);
    bool Unregister(std::string_view owner);
    std::size_t RemoveOwner(std::string_view owner);

    std::uint64_t Generation(std::string_view owner) const noexcept;
    LookupResult Find(std::string_view owner) const;

private:
    struct Entry {
        std::string owner;
        std::uint64_t generation = 0;
        std::shared_ptr<IModMenuSettingsProvider> provider;
    };

    mutable std::mutex m_Mutex;
    std::vector<Entry> m_Entries;
    std::uint64_t m_NextGeneration = 1;
};

#endif // BML_MOD_MENU_SETTINGS_H
