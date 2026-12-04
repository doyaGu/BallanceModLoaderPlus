#ifndef BML_LOADER_MOD_DATA_PATH_REGISTRY_H
#define BML_LOADER_MOD_DATA_PATH_REGISTRY_H

#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>

class CKPathManager;
class ModRecord;

namespace BML {

class ModDataPathRegistry {
public:
    using ErrorCallback = std::function<void(const std::string &message)>;

    void Set(CKPathManager *pathManager, const ModRecord *mod, const std::string &rootUtf8,
             const ErrorCallback &onError = {});
    void Remove(CKPathManager *pathManager, const ModRecord *mod);
    void Clear() noexcept;

private:
    using ModDataPathKey = std::pair<int, std::string>;
    struct ModDataPathRegistration {
        std::size_t Owners = 0;
        bool Added = false;
    };

    void Release(CKPathManager *pathManager, const ModDataPathKey &path);

    std::map<ModDataPathKey, ModDataPathRegistration> m_Registrations;
    std::unordered_map<const ModRecord *, std::array<ModDataPathKey, 5>> m_ModPaths;
};

#ifdef BML_TEST
struct ModDataPathTestHooks {
    bool FailRenamePath = false;
    bool FailAddPath = false;
};

class ScopedModDataPathTestHooks {
public:
    explicit ScopedModDataPathTestHooks(const ModDataPathTestHooks &hooks);
    ~ScopedModDataPathTestHooks();
    ScopedModDataPathTestHooks(const ScopedModDataPathTestHooks &) = delete;
    ScopedModDataPathTestHooks &operator=(const ScopedModDataPathTestHooks &) = delete;

private:
    const ModDataPathTestHooks *m_Previous = nullptr;
    ModDataPathTestHooks m_Current;
};
#endif

} // namespace BML

#endif // BML_LOADER_MOD_DATA_PATH_REGISTRY_H
