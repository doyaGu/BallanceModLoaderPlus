#ifndef BML_SCRIPTDEVTOOLSSERVICE_H
#define BML_SCRIPTDEVTOOLSSERVICE_H

#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "BML/Bui.h"
#include "ScriptDevEvents.h"
#include "ScriptMod.h"

class IBML;
class ModContext;

namespace BML {

class ScriptModHotReloadService;

struct ScriptDependencySnapshot {
    std::string Id;
    std::string MinVersion;
    bool Optional = false;
    bool Satisfied = false;
};

struct ScriptSourceLibrarySnapshot {
    std::string Id;
    std::string Version;
    std::string RootDirectory;
    std::string VirtualRoot;
};

struct ScriptSourceDependencySnapshot {
    std::string VirtualSection;
    std::string PhysicalPath;
    std::string ContentHash;
    bool LibraryOwned = false;
    std::string LibraryId;
    std::string LibraryVersion;
};

struct ScriptSourceIncludeEdgeSnapshot {
    std::string FromSection;
    std::string Include;
    std::string ToSection;
    size_t Line = 0;
    bool LibraryOwned = false;
    std::string LibraryId;
    std::string LibraryVersion;
};

struct ScriptResourceSnapshot {
    size_t Timers = 0;
    size_t Commands = 0;
    size_t DataShareRequests = 0;
    size_t HostRegistrations = 0;
    size_t Callbacks = 0;
    int ActiveCalls = 0;
};

struct ScriptDiagnosticSnapshot {
    bool Present = false;
    std::string Phase;
    std::string Status;
    int AngelScriptCode = 0;
    std::string Summary;
    std::string EntryFile;
    std::string RawMessage;
    std::string StackTrace;
    std::vector<ScriptCompilerMessage> CompilerMessages;
};

struct ScriptModSnapshot {
    std::string Id;
    std::string Name;
    std::string Version;
    std::string State;
    std::string ReloadPolicy;
    std::string SourceKind;
    std::string SourcePath;
    std::string EntryPath;
    std::string LastDiagnostic;
    std::string LastReloadDiagnostic;
    ScriptDiagnosticSnapshot LastDiagnosticInfo;
    ScriptDiagnosticSnapshot LastReloadDiagnosticInfo;
    size_t LoadOrder = 0;
    unsigned int ModGeneration = 0;
    unsigned int RuntimeGeneration = 0;
    unsigned int ReloadAttemptId = 0;
    std::vector<ScriptDependencySnapshot> Dependencies;
    std::vector<ScriptSourceLibrarySnapshot> SourceLibraries;
    std::vector<ScriptSourceDependencySnapshot> SourceDependencies;
    std::vector<ScriptSourceIncludeEdgeSnapshot> SourceIncludeEdges;
    std::vector<std::string> Callbacks;
    ScriptResourceSnapshot Resources;
    ScriptRuntimeModuleInfo RuntimeModule;
    ScriptDiagnosticSnapshot RuntimeModuleDiagnostic;
};

struct ScriptDevStatusSnapshot {
    std::string HotReloadStatus;
    size_t ModCount = 0;
    size_t LoadedCount = 0;
    size_t FailedCount = 0;
    size_t ReloadingCount = 0;
    size_t PendingActions = 0;
    uint64_t DroppedActions = 0;
    uint64_t DroppedEvents = 0;
    uint64_t EventCount = 0;
};

enum class ScriptDevActionKind {
    Reload,
    ReloadAll,
    Watch,
    ClearEvents,
    TogglePanel,
};

struct ScriptDevAction {
    ScriptDevActionKind Kind = ScriptDevActionKind::Reload;
    std::string ModId;
    ScriptModReloadOptions ReloadOptions;
    bool WatchEnabled = false;

    static bool ParseReload(const std::vector<std::string> &args, ScriptDevAction &action) {
        action = {};
        size_t i = 2;
        if (i < args.size() && args[i] == "--id") {
            if (++i == args.size() || args[i].empty())
                return false;
            action.ModId = args[i++];
        } else if (i < args.size() && !args[i].empty() && args[i][0] != '-') {
            if (args[i] != "all")
                action.ModId = args[i];
            ++i;
        }
        if (action.ModId.empty())
            action.Kind = ScriptDevActionKind::ReloadAll;
        auto &options = action.ReloadOptions;
        for (; i < args.size(); ++i) {
            if (args[i] == "--dry-run")
                options.DryRun = true;
            else if (args[i] == "--check-state")
                options.CheckStateHooks = true;
            else
                return false;
        }
        return !options.CheckStateHooks || options.DryRun;
    }
};

class ScriptDevToolsService final : public Bui::Window {
public:
    explicit ScriptDevToolsService(ModContext *context);
    ~ScriptDevToolsService() override;

    void SetHotReload(ScriptModHotReloadService &hotReload) { m_HotReload = &hotReload; }

    void ProcessActions();
    void RenderPanel();

    void PublishEvent(ScriptDevEventSeverity severity,
                      const std::string &code,
                      const std::string &modId,
                      const std::string &phase,
                      const std::string &sourcePath,
                      const std::string &message,
                      const std::vector<ScriptDevEventField> &fields = {},
                      unsigned int reloadAttemptId = 0);
    void PublishDiagnostic(ScriptDevEventSeverity severity,
                           const std::string &code,
                           const std::string &modId,
                           const ScriptDiagnostic &diagnostic,
                           unsigned int reloadAttemptId = 0);
    void PublishLogLine(const char *level, const char *source, const std::string &message);

    void EnqueueAction(const ScriptDevAction &action);
    std::vector<std::string> HandleCommand(const std::vector<std::string> &args);
    std::vector<std::string> CompleteCommand(const std::vector<std::string> &args);

    std::vector<std::string> GetScriptModIds();
    ScriptDevStatusSnapshot GetStatusSnapshot();
    std::vector<ScriptModSnapshot> GetModSnapshots(bool force = false);
    std::vector<ScriptDevEvent> GetEventSnapshot() const;
    uint64_t GetDroppedEventCount() const;

    ImGuiWindowFlags GetFlags() override;
    void OnPreBegin() override;
    void OnPostBegin() override;
    void OnPostEnd() override;
    void OnDraw() override;
    void OnShow() override;
    void OnHide() override;

private:
    static constexpr size_t kEventCapacity = 8192;
    static constexpr size_t kActionCapacity = 256;

    ScriptMod *FindScriptMod(const std::string &id) const;
    void RefreshSnapshotsIfNeeded(bool force);
    ScriptModSnapshot BuildSnapshot(ScriptMod *mod) const;
    std::string FormatStatus();
    std::vector<std::string> FormatLogs(const std::string &severity);
    std::vector<std::string> FormatList();
    std::vector<std::string> FormatInfo(const std::string &id);
    std::vector<std::string> FormatDiag(const std::string &id);
    std::vector<std::string> FormatDeps(const std::string &id);
    std::vector<std::string> FormatLibs(const std::string &idFilter);
    std::vector<std::string> FormatLibCheck(const std::string &id,
                                            const std::string &version,
                                            bool includeHashes,
                                            bool includeGraph,
                                            bool compile);
    std::vector<std::string> FormatResources(const std::string &id);
    const ScriptModSnapshot *FindSnapshot(const std::string &id);

    void ExecuteAction(const ScriptDevAction &action);
    void ExecuteReloadAction(const ScriptDevAction &action);
    void ExecuteReloadAllAction(const ScriptDevAction &action);
    void ClearEvents();
    void BlockGameInput();
    void UnblockGameInput();

    void DrawStatusBar();
    void DrawModList();
    void DrawDiagnosticsTab(const ScriptModSnapshot *selected);
    void DrawReloadTab(const ScriptModSnapshot *selected);
    void DrawResourcesTab(const ScriptModSnapshot *selected);
    void DrawDependenciesTab(const ScriptModSnapshot *selected);
    void DrawLogsTab();
    void DrawLogFilters();
    void RebuildLogCacheIfNeeded();
    void RebuildSortedLogCacheIfNeeded(ImGuiTableSortSpecs *sortSpecs);
    void DrawLogColumnsMenu();
    void DrawLogTable(float tableHeight);
    void DrawLogRow(const ScriptDevEvent &event);
    void DrawLogDetail(const ScriptDevEvent *selectedLog);
    const ScriptDevEvent *FindSelectedLog() const;
    void CopyLogToClipboard(const ScriptDevEvent &event) const;
    void CopyLogMessageToClipboard(const ScriptDevEvent &event) const;
    void DrawBottomBar(const ScriptModSnapshot *selected);

    // ModContext owns both objects and connects them before either is used.
    ModContext *m_Context = nullptr;
    ScriptModHotReloadService *m_HotReload = nullptr;

    mutable std::mutex m_EventMutex;
    ScriptDevEventRingBuffer m_EventStore;

    mutable std::mutex m_ActionMutex;
    std::deque<ScriptDevAction> m_Actions;
    uint64_t m_DroppedActions = 0;

    std::vector<ScriptModSnapshot> m_Snapshots;
    uint64_t m_SnapshotGeneration = 0;
    uint64_t m_LastObservedGeneration = 0;

    std::string m_SelectedModId;
    uint64_t m_SelectedEventSequence = 0;
    int m_EventSeverityFilter = 0;
    char m_EventCodeFilter[64] = {};
    char m_EventSourceFilter[128] = {};
    char m_EventAttemptFilter[32] = {};
    char m_EventSearch[128] = {};
    bool m_PauseEventScroll = false;
    uint64_t m_InputBlockToken = 0;
    bool m_LogSelectedModOnly = false;
    bool m_LogReloadOnly = false;
    bool m_ShowAdvancedLogFilters = false;
    bool m_LogColumnVisible[7] = {true, true, true, true, false, false, true};
    std::vector<ScriptDevEvent> m_FilteredEventCache;
    uint64_t m_FilteredEventCacheGeneration = 0;
    int m_FilteredEventSeverityFilter = -1;
    std::string m_FilteredEventCodeFilter;
    std::string m_FilteredEventSourceFilter;
    std::string m_FilteredEventAttemptFilter;
    std::string m_FilteredEventSearch;
    std::string m_FilteredEventSelectedModId;
    bool m_FilteredEventSelectedModOnly = false;
    bool m_FilteredEventReloadOnly = false;
    uint64_t m_FilteredEventCacheRevision = 0;
    std::vector<ScriptDevEvent> m_SortedEventCache;
    uint64_t m_SortedEventSourceRevision = 0;
    std::string m_SortedEventSortKey;
};

} // namespace BML

#endif
