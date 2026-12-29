#ifndef BML_SCRIPTMODHOTRELOADSERVICE_H
#define BML_SCRIPTMODHOTRELOADSERVICE_H

#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "ScriptFileWatcherWin32.h"
#include "ScriptMod.h"

class ModContext;

namespace BML {

class ScriptLibraryReloadOperation;
class ScriptModReloadOperation;
class ScriptDevToolsService;

struct ScriptLibraryReloadPackage {
    std::string Id;
    std::string Version;
};

class ScriptModHotReloadService {
public:
    ScriptModHotReloadService(ModContext *context, ScriptDevToolsService &devTools);
    ~ScriptModHotReloadService();

    void RegisterMod(ScriptMod *mod);
    void UnregisterMod(ScriptMod *mod);
    void Start();
    void Stop();
    void Process();

    bool QueueReload(const std::string &id, const ScriptModReloadOptions &options, std::string &message);
    bool QueueReloadLibrary(const std::string &id,
                            const std::string &version,
                            const ScriptModReloadOptions &options,
                            std::string &message);
    size_t QueueReloadAll(const ScriptModReloadOptions &options);
    bool SetAutomaticEnabled(bool enabled);
    std::string GetStatus() const;

private:
    struct ModRecord {
        ScriptMod *Mod = nullptr;
        std::wstring WatchRoot;
        ScriptModReloadPolicy Policy = ScriptModReloadPolicy::Default;
    };

    struct PendingReload {
        ScriptModReloadOptions Options;
        std::chrono::steady_clock::time_point QueuedAt;
        std::chrono::steady_clock::time_point Due;
        std::chrono::steady_clock::time_point LastBlockedNotice;
        std::string Reason;
        size_t BlockedRetryCount = 0;
    };

    struct PendingLibraryReload {
        std::vector<ScriptLibraryReloadPackage> Packages;
        ScriptModReloadOptions Options;
        std::chrono::steady_clock::time_point QueuedAt;
        std::chrono::steady_clock::time_point Due;
        std::chrono::steady_clock::time_point LastBlockedNotice;
        std::string Reason;
        size_t BlockedRetryCount = 0;
    };

    struct WatchSpec {
        std::wstring Root;
        bool Recursive = true;
    };

    friend class ScriptLibraryReloadOperation;
    friend class ScriptModReloadOperation;

    ScriptMod *FindMod(const std::string &id) const;
    void RefreshRegisteredModOrder();
    void RebuildWatches(unsigned retry = 0);
    void CheckNewLibraryWatch();
    void ClearAutomaticPendingReloads();
    void QueueReloadNow(ScriptMod *mod, const ScriptModReloadOptions &options, const std::string &reason);
    void QueueReloadDebounced(ScriptMod *mod, const ScriptModReloadOptions &options, const std::string &reason);
    void QueueLibraryReloadNow(const std::string &id,
                               const std::string &version,
                               const ScriptModReloadOptions &options,
                               const std::string &reason);
    void QueueLibraryReloadDebounced(const std::string &id,
                                     const std::string &version,
                                     const ScriptModReloadOptions &options,
                                     const std::string &reason);
    void QueueLibraryReloadDebounced(const std::vector<ScriptLibraryReloadPackage> &packages,
                                     const ScriptModReloadOptions &options,
                                     const std::string &reason);
    bool ShouldWatch(const ScriptMod *mod, ScriptModReloadPolicy *outPolicy = nullptr) const;
    std::wstring GetWatchRoot(const ScriptMod *mod) const;
    std::wstring GetModsRoot() const;
    std::wstring GetScriptLibsRoot() const;
    std::wstring MakeWatchKey(const std::wstring &root) const;
    void AddDesiredWatch(std::unordered_map<std::wstring, WatchSpec> &desired,
                         const std::wstring &root,
                         bool recursive) const;
    bool EventOverflowCanAffectMod(const ScriptFileWatcherWin32::Event &event, const ScriptMod *mod) const;
    bool EventLooksRelevant(const ScriptFileWatcherWin32::Event &event, const ScriptMod *mod) const;
    std::vector<ScriptLibraryReloadPackage> GetActiveLibraryPackages(bool automaticOnly) const;
    std::vector<ScriptLibraryReloadPackage> GetEventAffectedLibraryPackages(const ScriptFileWatcherWin32::Event &event,
                                                                            const ScriptMod *mod) const;
    bool EventBelongsToKnownMod(const std::wstring &path, const ScriptMod *mod) const;
    bool ModUsesLibrary(const ScriptMod *mod, const std::string &id, const std::string &version) const;
    bool ModUsesAnyLibrary(const ScriptMod *mod, const std::vector<ScriptLibraryReloadPackage> &packages) const;
    std::vector<ScriptMod *> GetLibraryConsumers(const std::string &id,
                                                 const std::string &version,
                                                 bool automaticOnly) const;
    std::vector<ScriptMod *> GetLibraryConsumers(const std::vector<ScriptLibraryReloadPackage> &packages,
                                                 bool automaticOnly) const;
    size_t QueueLibraryConsumers(const std::string &id,
                                 const std::string &version,
                                 const ScriptModReloadOptions &options,
                                 const std::string &reason,
                                 bool debounced);
    bool ProcessLibraryReload(PendingLibraryReload &pending);
    void PublishReloadResult(const std::string &id,
                             const std::string &reason,
                             const ScriptModReloadOptions &options,
                             const ScriptModReloadResult &result);
    void PublishNewModRestartRequired(const ScriptFileWatcherWin32::Event &event);

    // Both pointers are non-owning; ModContext outlives this object and its dev tools.
    ModContext *m_Context = nullptr;
    ScriptDevToolsService *m_DevTools = nullptr;
    bool m_Started = false;
    bool m_AutomaticEnabled = true;
    std::vector<ModRecord> m_Mods;
    std::unordered_map<std::string, PendingReload> m_Pending;
    std::unordered_map<std::string, PendingLibraryReload> m_PendingLibraries;
    std::unordered_map<std::wstring, WatchSpec> m_ActiveWatches;
    unsigned m_WatchRetry = 0;
    std::chrono::steady_clock::time_point m_WatchRetryAt{};
    std::unordered_set<std::wstring> m_ReportedNewModRoots;
    ScriptFileWatcherWin32 m_Watcher;
    uint64_t m_LastWatcherDroppedEvents = 0;
};

} // namespace BML

#endif
