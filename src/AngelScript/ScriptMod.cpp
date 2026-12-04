#include "ScriptMod.h"
#include "ScriptRuntimeScope.h"

#include <algorithm>
#include <iomanip>
#include <iterator>
#include <memory>
#include <new>
#include <set>
#include <sstream>
#include <utility>
#include <vector>

#include "Config/Config.h"
#include "Hooks/InputHook.h"
#include "Loader/ModContext.h"
#include "Loader/ModDefinitionValidation.h"
#include "ScriptDevToolsService.h"
#include "ScriptModReloadCandidateInternal.h"
#include "ScriptModReloadTransaction.h"
#include "ScriptReloadCandidateBuilder.h"
#include "ScriptReloadStateValidator.h"
#include "ScriptStateBag.h"
#include "ScriptStateMigration.h"
#include "Utils/PathUtils.h"
#include "Utils/StringUtils.h"

namespace BML {

static constexpr const char *kReloadDependencyBoundary =
    "Hot reload never reorders the dependency graph and never cascades reload into dependent mods; restart or reload dependents explicitly.";

class ScriptModReloadLeaseGuard final {
public:
    explicit ScriptModReloadLeaseGuard(ScriptMod &mod)
        : m_Mod(mod), m_Acquired(m_Mod.TryAcquireReloadLease(m_Diagnostic)) {
    }

    ~ScriptModReloadLeaseGuard() {
        if (m_Acquired)
            m_Mod.ReleaseReloadLease();
    }

    ScriptModReloadLeaseGuard(const ScriptModReloadLeaseGuard &) = delete;
    ScriptModReloadLeaseGuard &operator=(const ScriptModReloadLeaseGuard &) = delete;

    bool Acquired() const { return m_Acquired; }
    const std::string &Diagnostic() const { return m_Diagnostic; }

private:
    ScriptMod &m_Mod;
    std::string m_Diagnostic;
    bool m_Acquired = false;
};

static void AddReloadField(std::vector<ScriptModReloadDiagnosticField> *fields,
                           const std::string &key,
                           const std::string &value) {
    if (fields)
        fields->push_back({key, value});
}

static void AddReloadBoundary(std::vector<ScriptModReloadDiagnosticField> *fields,
                              const char *boundary,
                              const char *action) {
    AddReloadField(fields, "boundary", boundary ? boundary : "");
    AddReloadField(fields, "action", action ? action : "");
}

static void AppendHostRegistrationPart(std::ostringstream &stream, const std::string &value) {
    stream << value.size() << ':' << value << ';';
}

static void AppendHostRegistrationPart(std::ostringstream &stream, const char *value) {
    AppendHostRegistrationPart(stream, std::string(value ? value : ""));
}

static void AppendHostRegistrationPart(std::ostringstream &stream, bool value) {
    stream << (value ? "1;" : "0;");
}

static void AppendHostRegistrationPart(std::ostringstream &stream, float value) {
    stream << std::setprecision(9) << value << ';';
}

template<typename... Args>
static std::string MakeHostRegistrationKey(const Args &... args) {
    std::ostringstream stream;
    (AppendHostRegistrationPart(stream, args), ...);
    return stream.str();
}

static std::vector<std::string> CanonicalHostRegistrations(const std::vector<ScriptModHostRegistration> &items) {
    std::vector<std::string> canonical;
    canonical.reserve(items.size());
    for (const auto &item : items)
        canonical.push_back(item.Kind + "\n" + item.Key);
    std::sort(canonical.begin(), canonical.end());
    return canonical;
}

static std::string FormatHostRegistrationForDiagnostic(const std::string &canonical) {
    const size_t separator = canonical.find('\n');
    if (separator == std::string::npos)
        return canonical;
    std::string key = canonical.substr(separator + 1);
    std::replace(key.begin(), key.end(), '\n', '|');
    return canonical.substr(0, separator) + "(" + key + ")";
}

static void AppendHostRegistrationDiff(std::string &diagnostic,
                                       const char *label,
                                       const std::vector<std::string> &items) {
    if (items.empty())
        return;
    diagnostic += " ";
    diagnostic += label ? label : "changed";
    diagnostic += ": ";
    constexpr size_t kMaxItems = 6;
    for (size_t i = 0; i < items.size() && i < kMaxItems; ++i) {
        if (i != 0)
            diagnostic += ", ";
        diagnostic += FormatHostRegistrationForDiagnostic(items[i]);
    }
    if (items.size() > kMaxItems) {
        diagnostic += ", ... +";
        diagnostic += std::to_string(items.size() - kMaxItems);
    }
    diagnostic += ".";
}

ScriptModReloadCandidate::ScriptModReloadCandidate()
    : m_State(new (std::nothrow) State()) {
}

ScriptModReloadCandidate::~ScriptModReloadCandidate() {
    try {
        if (!m_State || !m_State->Owner)
            return;

        ScriptMod *owner = m_State->Owner;
        if (m_State->Prepared && !m_State->Committed) {
            bool retryable = false;
            if (!owner->ReleaseRuntimeOnly(m_State->CandidateRuntime, &retryable)) {
                m_State->Prepared = false;
                owner->RetainPendingReleaseRuntime(std::move(m_State->CandidateRuntime));
                const std::string reason = owner->m_State.GetLastDiagnosticText().empty()
                                               ? "Failed to release prepared AngelScript candidate runtime."
                                               : owner->m_State.GetLastDiagnosticText();
                owner->EnterPartiallyReleased(reason, retryable);
            } else {
                m_State->Prepared = false;
            }
        }

        if (m_State->OldRuntimeRetained) {
            bool retryable = false;
            if (!owner->ReleaseRuntimeOnly(m_State->OldRuntime, &retryable)) {
                m_State->OldRuntimeRetained = false;
                owner->RetainPendingReleaseRuntime(std::move(m_State->OldRuntime));
                const std::string reason = owner->m_State.GetLastDiagnosticText().empty()
                                               ? "Failed to release previous AngelScript runtime after reload."
                                               : owner->m_State.GetLastDiagnosticText();
                owner->EnterPartiallyReleased(reason, retryable);
                return;
            }
            m_State->OldRuntimeRetained = false;
            if (!m_State->OldEntry.ReloadStagingRoot.empty() &&
                m_State->OldEntry.ReloadStagingRoot != owner->m_Entry.ReloadStagingRoot) {
                if (!utils::DeleteDirectoryUtf8(m_State->OldEntry.ReloadStagingRoot)) {
                    const std::string oldRoot = m_State->OldEntry.ReloadStagingRoot;
                    owner->Record(MakeScriptDiagnostic(ScriptDiagnosticPhase::Runtime,
                                                       "Failed to remove previous script package reload staging directory: " + oldRoot));
                    if (owner->m_Context && owner->m_Context->GetLogger()) {
                        owner->m_Context->GetLogger()->Warn("Failed to remove previous script package reload staging directory: %s",
                                                            oldRoot.c_str());
                    }
                }
            }
        }
    } catch (...) {
    }
}

ScriptModReloadCandidate::ScriptModReloadCandidate(ScriptModReloadCandidate &&other) noexcept = default;
ScriptModReloadCandidate &ScriptModReloadCandidate::operator=(ScriptModReloadCandidate &&other) noexcept = default;

static size_t CountReloadSnapshotSourceBytes(const ScriptModReloadSourceSnapshot &snapshot) {
    size_t bytes = 0;
    for (const ScriptSourceSection &section : snapshot.SourceSections)
        bytes += section.Code.size();
    return bytes;
}

static std::vector<ScriptModReloadDiagnosticField> BuildReloadSnapshotFields(const ScriptModReloadSourceSnapshot &snapshot) {
    return {
        {"sourceSections", std::to_string(snapshot.SourceSections.size())},
        {"sourceBytes", std::to_string(CountReloadSnapshotSourceBytes(snapshot))},
        {"sourceLibraries", std::to_string(snapshot.SourceLibraries.size())},
        {"sourceIncludeEdges", std::to_string(snapshot.SourceIncludeEdges.size())},
    };
}

static std::vector<ScriptDevEventField> BuildReloadSnapshotEventFields(const ScriptModReloadSourceSnapshot &snapshot) {
    return {
        {"sourceSections", std::to_string(snapshot.SourceSections.size())},
        {"sourceBytes", std::to_string(CountReloadSnapshotSourceBytes(snapshot))},
        {"sourceLibraries", std::to_string(snapshot.SourceLibraries.size())},
        {"sourceIncludeEdges", std::to_string(snapshot.SourceIncludeEdges.size())},
    };
}

static void AppendReloadFields(std::vector<ScriptModReloadDiagnosticField> &fields,
                               std::vector<ScriptModReloadDiagnosticField> extra) {
    fields.insert(fields.end(),
                  std::make_move_iterator(extra.begin()),
                  std::make_move_iterator(extra.end()));
}

static void ReplaceAllText(std::string &value, const std::string &from, const std::string &to) {
    if (from.empty())
        return;

    size_t pos = 0;
    while ((pos = value.find(from, pos)) != std::string::npos) {
        value.replace(pos, from.size(), to);
        pos += to.size();
    }
}

static void ReplacePathPrefixText(std::string &value, const std::string &from, const std::string &to) {
    if (value.empty() || from.empty() || from == to)
        return;

    ReplaceAllText(value, from, to);
    std::string slashFrom = from;
    std::replace(slashFrom.begin(), slashFrom.end(), '\\', '/');
    if (slashFrom != from)
        ReplaceAllText(value, slashFrom, to);
}

class ScriptModCallScope {
public:
    explicit ScriptModCallScope(const ScriptMod *mod) : m_Mod(mod) {
        if (m_Mod)
            m_Entered = m_Mod->EnterScriptCall();
    }

    ~ScriptModCallScope() {
        if (m_Mod && m_Entered)
            m_Mod->LeaveScriptCall();
    }

    bool Entered() const { return m_Entered; }

    ScriptModCallScope(const ScriptModCallScope &) = delete;
    ScriptModCallScope &operator=(const ScriptModCallScope &) = delete;

private:
    const ScriptMod *m_Mod = nullptr;
    bool m_Entered = false;
};

ScriptMod::ScriptMod(ModContext *context, ScriptModDefinition definition, ScriptModEntry entry,
                     ScriptModRuntime runtime)
    : m_Context(context), m_Definition(std::move(definition)), m_Record(context),
      m_Entry(std::move(entry)), m_Runtime(std::move(runtime)) {
    m_Record.Bind(*this);
    RefreshPublishedMetadata(m_Definition);
    m_Record.Script = this;
    m_Runtime.SetOwner(this);
}

ScriptMod::~ScriptMod() {
    try {
        ReleaseRuntime();
    } catch (...) {
    }
}

const char *ScriptMod::GetID() {
    return m_Definition.Id.c_str();
}

const char *ScriptMod::GetVersion() {
    return m_Definition.Version.c_str();
}

const char *ScriptMod::GetName() {
    return m_Definition.Name.c_str();
}

const char *ScriptMod::GetAuthor() {
    return m_Definition.Author.c_str();
}

const char *ScriptMod::GetDescription() {
    return m_Definition.Description.c_str();
}

BMLVersion ScriptMod::GetBMLVersion() {
    return m_Definition.MinBmlVersion;
}

void ScriptMod::OnLoad() {
    LoadCurrentRuntime(false);
}

bool ScriptMod::LoadCurrentRuntime(bool validateHostRegistrations,
                                   bool failedLoadRecovery,
                                   ScriptStateBag *restoreState,
                                   const std::string &restoreFromVersion,
                                   bool migrateState,
                                   std::vector<ScriptModReloadDiagnosticField> *failureFields,
                                   bool stageActivation) {
    if (m_State.IsFailed() || m_State.IsPartiallyReleased() || m_State.IsDispatchDisabled())
        return false;

    if (!m_Definition.Enabled) {
        Record(MakeScriptDiagnostic(ScriptDiagnosticPhase::Runtime, "Script mod is disabled."));
        return false;
    }

    auto cleanupFailedPrepare = [&]() {
        const ScriptDiagnostic failure = m_State.GetLastDiagnostic();
        if (!ReleaseRuntime()) {
            TouchModGeneration();
            return;
        }
        if (!failure.Message.empty() ||
            !failure.RawMessage.empty() ||
            !failure.StackTrace.empty() ||
            !failure.CompilerMessages.empty() ||
            failure.Status != CKAS_OK) {
            m_State.Fail(failure);
            TouchModGeneration();
        }
    };

    if (!CompileAndCreate()) {
        cleanupFailedPrepare();
        return false;
    }
    m_Callbacks.Bind(m_Context ? m_Context->GetCKContext() : nullptr, m_Runtime, m_ContextView);

    ScriptDiagnostic diagnostic;
    if (!m_Callbacks.Cache(diagnostic)) {
        Fail(diagnostic);
        cleanupFailedPrepare();
        return false;
    }
    const std::string entryTypeName =
        m_Definition.ClassNamespace.empty()
            ? m_Definition.ClassName
            : (m_Definition.ClassNamespace + "::" + m_Definition.ClassName);
    std::string entryGuiError;
    if (!m_Callbacks.ValidateEntryGUI(entryTypeName, entryGuiError)) {
        Fail(MakeScriptDiagnostic(ScriptDiagnosticPhase::MethodLookup, entryGuiError));
        cleanupFailedPrepare();
        return false;
    }
    m_Staging = stageActivation;
    if (!RebindServices(stageActivation)) {
        m_Staging = false;
        cleanupFailedPrepare();
        return false;
    }
    m_State.MarkLoaded(true);

    if (restoreState) {
        auto setStateFailureFields = [&](const char *hook, const char *operation, bool executed) {
            if (failureFields)
                *failureFields = BuildStateMigrationFailureFields(hook, operation, executed, true, false);
        };
        bool restored = false;
        if (migrateState) {
            bool migrated = false;
            {
                ScriptModReloadPhaseScope statePhase(*this, ScriptModReloadPhase::MigrateState);
                if (!ScriptStateMigration::Migrate(m_Context ? m_Context->GetCKContext() : nullptr,
                                                   m_Runtime,
                                                   restoreFromVersion,
                                                   *restoreState,
                                                   migrated,
                                                   diagnostic)) {
                    Fail(diagnostic);
                    setStateFailureFields("MigrateState", "execute_candidate_migrate", true);
                    CleanupFailedLoad();
                    return false;
                }
            }

            bool restoreStateCalled = false;
            {
                ScriptModReloadPhaseScope statePhase(*this, ScriptModReloadPhase::RestoreState);
                if (!ScriptStateMigration::Restore(m_Context ? m_Context->GetCKContext() : nullptr,
                                                   m_Runtime,
                                                   *restoreState,
                                                   restoreStateCalled,
                                                   diagnostic)) {
                    Fail(diagnostic);
                    setStateFailureFields("RestoreState", "execute_candidate_restore", true);
                    CleanupFailedLoad();
                    return false;
                }
            }
            restored = migrated || restoreStateCalled;
        } else {
            ScriptModReloadPhaseScope statePhase(*this, ScriptModReloadPhase::RestoreState);
            if (!ScriptStateMigration::Restore(m_Context ? m_Context->GetCKContext() : nullptr,
                                               m_Runtime,
                                               *restoreState,
                                               restored,
                                               diagnostic)) {
                Fail(diagnostic);
                setStateFailureFields("RestoreState", "execute_rollback_restore", true);
                CleanupFailedLoad();
                return false;
            }
        }
        if (!restored) {
            const char *requiredHook = migrateState
                                           ? "RestoreState(StateBag@) or MigrateState(fromVersion, StateBag@)"
                                           : "RestoreState(StateBag@)";
            Fail(MakeScriptDiagnostic(ScriptDiagnosticPhase::Runtime,
                                      std::string("Script hot reload state was saved, but the runtime does not declare ")
                                          + requiredHook + "."));
            setStateFailureFields(requiredHook, migrateState ? "candidate_restore_not_called" : "rollback_restore_not_called", false);
            CleanupFailedLoad();
            return false;
        }
    }

    const HostRegistrationMode previousMode = m_HostRegistrationMode;
    m_HostRegistrationMode = validateHostRegistrations ? HostRegistrationMode::Validate : HostRegistrationMode::Capture;
    m_PendingHostRegistrations.clear();
    m_InLoadCallback = true;
    const bool onLoadOk = m_Callbacks.CallOnLoad(diagnostic);
    m_InLoadCallback = false;
    m_HostRegistrationMode = previousMode;
    if (!onLoadOk || m_State.IsFailed()) {
        if (!onLoadOk)
            Fail(diagnostic);
        CleanupFailedLoad();
        return false;
    }
    if (validateHostRegistrations) {
        std::string registrationDiagnostic;
        if (!ValidateHostRegistrationSet(registrationDiagnostic, failedLoadRecovery)) {
            Fail(MakeScriptDiagnostic(ScriptDiagnosticPhase::Runtime, registrationDiagnostic));
            CleanupFailedLoad();
            return false;
        }
    }
    auto reportWarning = [this](const ScriptDiagnostic &warnDiag) {
        Record(warnDiag);
        if (m_Context && m_Context->GetLogger()) {
            m_Context->GetLogger()->Warn("Script mod %s: %s", GetID(),
                                         warnDiag.Message.c_str());
        }
    };

    bool hasEntryGui = false;
    bool entryGuiTakesFrame = false;
    if (!m_Callbacks.DiscoverEntryGUI(&m_Events, entryTypeName, hasEntryGui, entryGuiTakesFrame,
                                      entryGuiError, reportWarning)) {
        Fail(MakeScriptDiagnostic(ScriptDiagnosticPhase::MethodLookup, entryGuiError));
        CleanupFailedLoad();
        return false;
    }
    if (hasEntryGui) {
        if (!m_Callbacks.BindEntryGUI(entryGuiTakesFrame, diagnostic)) {
            Fail(diagnostic);
            CleanupFailedLoad();
            return false;
        }
        const int guiRegStatus = m_Events.RegisterEntryGUI(
            [this](ScriptUiFrameView *frameView, ScriptDiagnostic &callDiag) {
                return m_Callbacks.CallEntryGUI(frameView, callDiag);
            });
        if (guiRegStatus != BML_OK) {
            Fail(MakeScriptDiagnostic(ScriptDiagnosticPhase::Runtime,
                                      "Failed to register entry OnGUI callback (status=" +
                                          std::to_string(guiRegStatus) + ")."));
            CleanupFailedLoad();
            return false;
        }
    }

    m_Callbacks.DiagnoseLegacyEventMethods(&m_Events, entryTypeName, reportWarning);
    m_PendingFailureCleanup.store(false, std::memory_order_release);
    TouchRuntimeGeneration();
    TouchModGeneration();
    return true;
}

void ScriptMod::OnUnload() {
    if (m_State.IsLoaded()) {
        ScriptDiagnostic diagnostic;
        FreezeScriptServices();
        if (!m_Callbacks.CallOnUnload(diagnostic)) {
            Record(diagnostic);
            if (m_Context && m_Context->GetLogger())
                m_Context->GetLogger()->Warn("Script mod %s cleanup failed: %s",
                                             GetID(),
                                             m_State.GetLastDiagnosticText().c_str());
        }
    }
    ReleaseRuntime();
    TouchModGeneration();
}

void ScriptMod::OnProcess() {
    ScriptModCallScope callScope(this);
    if (!callScope.Entered())
        return;
    if (!CanDispatchScriptCallback())
        return;
    if (!m_Callbacks.HasOnProcess())
        return;

    ScriptDiagnostic diagnostic;
    FailIfEventCallFailed(m_Callbacks.CallOnProcess(diagnostic), diagnostic);
}

void ScriptMod::OnRender(CK_RENDER_FLAGS flags) {
    ScriptModCallScope callScope(this);
    if (!callScope.Entered())
        return;
    if (!CanDispatchScriptCallback())
        return;
    if (!m_Callbacks.HasOnRender())
        return;

    ScriptDiagnostic diagnostic;
    FailIfEventCallFailed(m_Callbacks.CallRender(flags, diagnostic), diagnostic);
}

void ScriptMod::SetLoadFailure(const std::string &diagnostic) {
    SetLoadFailure(MakeScriptDiagnostic(ScriptDiagnosticPhase::Runtime, diagnostic));
}

void ScriptMod::SetLoadFailure(const ScriptDiagnostic &diagnostic) {
    FailIfEventCallFailed(false, diagnostic);
}

void ScriptMod::ReportCallbackFailure(const ScriptDiagnostic &diagnostic) {
    FailIfEventCallFailed(false, diagnostic);
}

void ScriptMod::RecordScriptDiagnostic(const ScriptDiagnostic &diagnostic) {
    Record(diagnostic);
}

std::string ScriptMod::GetRootDirectoryUtf8() const {
    return m_Entry.RootDirectory;
}

std::string ScriptMod::ResolveResourcePathUtf8(const std::string &relativePath) const {
    if (!utils::IsRelativePathUtf8(relativePath))
        return {};

    std::wstring relative = utils::Utf8ToUtf16(relativePath);
    for (wchar_t &ch : relative) {
        if (ch == L'/')
            ch = L'\\';
    }

    const std::wstring resourceRoot = utils::Utf8ToUtf16(m_Entry.ResourceRootDirectory.empty()
                                          ? m_Entry.RootDirectory
                                          : m_Entry.ResourceRootDirectory);
    const std::wstring path = utils::CombinePathW(resourceRoot, relative);
    if (!utils::IsPathInsideRootW(path, resourceRoot))
        return {};

    return utils::Utf16ToUtf8(utils::ResolvePathW(path));
}

bool ScriptMod::ModFileExistsUtf8(const std::string &relativePath) const {
    const std::string path = ResolveResourcePathUtf8(relativePath);
    return !path.empty() && BML_FileExistsUtf8(path.c_str()) != 0;
}

bool ScriptMod::ModDirectoryExistsUtf8(const std::string &relativePath) const {
    const std::string path = ResolveResourcePathUtf8(relativePath);
    return !path.empty() && BML_DirectoryExistsUtf8(path.c_str()) != 0;
}

std::string ScriptMod::ReadModTextFileUtf8(const std::string &relativePath,
                                           const std::string &defaultValue) const {
    const std::string path = ResolveResourcePathUtf8(relativePath);
    if (path.empty())
        return defaultValue;

    std::string text;
    if (!utils::ReadFileBytesUtf8(path, text))
        return defaultValue;
    return text;
}

void ScriptMod::LogInfo(const std::string &message) {
    if (Logger *logger = m_Record.GetLogger())
        logger->Info("%s", message.c_str());
}

void ScriptMod::LogWarn(const std::string &message) {
    if (Logger *logger = m_Record.GetLogger())
        logger->Warn("%s", message.c_str());
}

void ScriptMod::LogError(const std::string &message) {
    if (Logger *logger = m_Record.GetLogger())
        logger->Error("%s", message.c_str());
}

bool ScriptMod::CompileAndCreate() {
    if (m_Runtime.HasObject())
        return true;

    ScriptDiagnostic diagnostic;
    if (!m_Runtime.CreateObject(m_Context ? m_Context->GetCKContext() : nullptr,
                                m_Definition.ClassNamespace,
                                m_Definition.ClassName,
                                diagnostic)) {
        Fail(diagnostic);
        return false;
    }

    return true;
}

bool ScriptMod::CanHotReloadNow() const {
    if (m_State.IsPartiallyReleased() || m_State.IsDispatchDisabled())
        return false;
    std::lock_guard<std::mutex> lock(m_ReloadMutex);
    return !m_Reloading.load(std::memory_order_acquire) &&
           m_ActiveScriptCalls == 0 &&
           GetQueuedScriptServiceCallbackCount() == 0;
}

bool ScriptMod::TryAcquireReloadLease(std::string &diagnostic) {
    if (m_Context && !m_Context->IsMainThread()) {
        diagnostic = "Script reload must run on the game thread.";
        return false;
    }
    if (m_State.IsPartiallyReleased() || m_State.IsDispatchDisabled()) {
        diagnostic = !m_State.GetPartialReleaseReason().empty()
                         ? m_State.GetPartialReleaseReason()
                         : "Script mod is partially released; reload disabled.";
        return false;
    }
    std::lock_guard<std::mutex> lock(m_ReloadMutex);
    if (m_Reloading.load(std::memory_order_acquire)) {
        diagnostic = "Reload already in progress.";
        return false;
    }
    if (m_ActiveScriptCalls != 0) {
        diagnostic = "Script callback/export is active; reload deferred.";
        return false;
    }
    const size_t queuedCallbacks = GetQueuedScriptServiceCallbackCount();
    if (queuedCallbacks != 0) {
        diagnostic = "Script service callback is queued; reload deferred.";
        return false;
    }
    m_ReloadThreadId = std::this_thread::get_id();
    m_Reloading.store(true, std::memory_order_release);
    diagnostic.clear();
    return true;
}

void ScriptMod::ReleaseReloadLease() {
    std::lock_guard<std::mutex> lock(m_ReloadMutex);
    m_ReloadThreadId = std::thread::id();
    m_Reloading.store(false, std::memory_order_release);
}

bool ScriptMod::EnterScriptCall() const {
    std::lock_guard<std::mutex> lock(m_ReloadMutex);
    if (m_Reloading.load(std::memory_order_acquire) &&
        m_ReloadThreadId != std::this_thread::get_id()) {
        return false;
    }
    ++m_ActiveScriptCalls;
    return true;
}

void ScriptMod::LeaveScriptCall() const {
    std::lock_guard<std::mutex> lock(m_ReloadMutex);
    if (m_ActiveScriptCalls > 0)
        --m_ActiveScriptCalls;
}

int ScriptMod::GetActiveScriptCallCount() const {
    std::lock_guard<std::mutex> lock(m_ReloadMutex);
    return m_ActiveScriptCalls;
}

size_t ScriptMod::GetQueuedScriptServiceCallbackCount() const {
    return m_Imc.GetQueuedCallbackCount() + m_DataShareRequests.GetQueuedCallbackCount();
}

bool ScriptMod::RebindServices(bool staged) {
    if (BindScriptRuntime(*this, m_AuthorRuntime, staged) && m_Behavior.Bind(m_Context, this) &&
        m_Events.Bind(m_Context, this, &m_Runtime, &m_ContextView) &&
        m_Timers.Bind(m_Context, this, &m_Runtime, &m_ContextView) &&
        m_Commands.Bind(m_Context, this, &m_ContextView, staged) &&
        m_MenuPages.Bind(m_Context, this, staged) &&
        m_DataShareRequests.Bind(m_Context, this, &m_Runtime, &m_ContextView) &&
        m_Imc.Bind(m_Context, this) &&
        m_HookBlocks.Bind(m_Context, this, &m_ContextView, &m_Behavior)) {
        return true;
    }

    Fail(MakeScriptDiagnostic(ScriptDiagnosticPhase::Runtime,
                              "Script services could not allocate runtime state."));
    return false;
}

void ScriptMod::RefreshPublishedMetadata(const ScriptModDefinition &definition) {
    ScriptModDefinition published = definition;
    ScriptModEntry entry = m_Entry;
    m_PublishedDefinition = std::move(published);
    m_PublishedEntry = std::move(entry);
    m_Record.SetMetadata(m_PublishedDefinition.Id.c_str(), m_PublishedDefinition.Name.c_str(),
                         m_PublishedDefinition.Version.c_str(), m_PublishedDefinition.Author.c_str(),
                         m_PublishedDefinition.Description.c_str(), m_PublishedDefinition.MinBmlVersion);
}

bool ScriptMod::PublishStagedActivation() try {
    if (!m_Staging)
        return true;
    if (m_Context) {
        auto &loader = m_Context->GetModLoader();
        if (m_AuthorRuntime) {
            for (const auto &block : m_AuthorRuntime->Blocks) {
                if (!m_Context->GetInputApi().PublishBlock(*m_Context, m_Record, block.first))
                    return false;
            }
        }
        if (m_PublishedDefinition.Id != m_Definition.Id) {
            if (!loader.PublishFailedScriptModPlaceholder(this, m_Definition))
                return false;
        } else {
            RefreshPublishedMetadata(m_Definition);
        }
        if (m_AuthorRuntime && m_AuthorRuntime->Context != 0 &&
            !loader.PublishModContext(m_AuthorRuntime->Context))
            return false;
        if (!loader.ReplaceScriptModDependencies(&m_Record, m_Definition))
            return false;
        m_Commands.PublishStaged();
        m_MenuPages.PublishStaged();
        m_Context->SetModDataPath(
            &m_Record,
            m_Entry.ResourceRootDirectory.empty()
                                   ? m_Entry.RootDirectory
                                   : m_Entry.ResourceRootDirectory);
        loader.EnsureScriptModDispatchable(&m_Record);
        if (m_AuthorRuntime && m_AuthorRuntime->KeyboardRepetition) {
            if (auto *input = m_Context->GetInputManager())
                input->EnableKeyboardRepetition(*m_AuthorRuntime->KeyboardRepetition);
        }
    } else {
        RefreshPublishedMetadata(m_Definition);
    }
    m_Staging = false;
    TouchModGeneration();
    return true;
} catch (...) {
    return false;
}

bool ScriptMod::PublishCommittedCandidate(ScriptModReloadCandidate &candidate) {
    if (!candidate.m_State || candidate.m_State->Owner != this || !candidate.m_State->Committed)
        return false;
    if (m_State.IsPartiallyReleased() || m_State.IsDispatchDisabled() ||
        !PublishStagedActivation())
        return false;
    candidate.m_State->PendingPublication = false;
    return true;
}

bool ScriptMod::CanDispatchScriptCallback() {
    if (!m_State.IsLoaded() || m_State.IsFailed() || m_State.IsPartiallyReleased() ||
        m_State.IsDispatchDisabled() || m_Reloading.load(std::memory_order_acquire) || m_Staging)
        return false;

    if (!m_CallbackFenceActive.load(std::memory_order_acquire))
        return true;

    CKTimeManager *time = m_Context ? m_Context->GetTimeManager() : nullptr;
    if (!time)
        return false;

    const unsigned int currentFrame = static_cast<unsigned int>(time->GetMainTickCount());
    const unsigned int fencedFrame = m_CallbackFenceFrame.load(std::memory_order_acquire);
    if (currentFrame == fencedFrame)
        return false;

    m_CallbackFenceActive.store(false, std::memory_order_release);
    return true;
}

bool ScriptMod::CanDispatchScriptServiceCallback() {
    // Service callbacks own their lifetime and cancellation semantics. Do not
    // apply the same-frame reload fence here: Timer callbacks interpret a
    // false dispatch result as completion, which would silently cancel loop
    // timers registered by the freshly loaded runtime.
    return m_State.IsLoaded() && !m_State.IsFailed() && !m_State.IsPartiallyReleased() &&
           !m_State.IsDispatchDisabled() && !m_Reloading.load(std::memory_order_acquire) &&
           !m_Staging;
}

void ScriptMod::FenceCallbacksForCurrentFrame() {
    CKTimeManager *time = m_Context ? m_Context->GetTimeManager() : nullptr;
    if (!time)
        return;
    m_CallbackFenceFrame.store(static_cast<unsigned int>(time->GetMainTickCount()), std::memory_order_release);
    m_CallbackFenceActive.store(true, std::memory_order_release);
}

void ScriptMod::SetReloadDiagnostic(const std::string &diagnostic) {
    m_LastReloadDiagnostic = diagnostic;
    m_LastReloadDiagnosticInfo = diagnostic.empty()
                                     ? ScriptDiagnostic()
                                     : MakeScriptDiagnostic(ScriptDiagnosticPhase::Runtime, diagnostic);
    TouchModGeneration();
    if (!diagnostic.empty() && m_Context && m_Context->GetLogger())
        m_Context->GetLogger()->Warn("Script mod %s reload: %s", GetID(), diagnostic.c_str());
}

void ScriptMod::SetReloadDiagnostic(const ScriptDiagnostic &diagnostic) {
    m_LastReloadDiagnosticInfo = RewriteRuntimeDiagnosticPaths(diagnostic);
    m_LastReloadDiagnostic = FormatScriptDiagnostic(m_LastReloadDiagnosticInfo);
    TouchModGeneration();
    if (!m_LastReloadDiagnostic.empty() && m_Context && m_Context->GetLogger())
        m_Context->GetLogger()->Warn("Script mod %s reload: %s", GetID(), m_LastReloadDiagnostic.c_str());
}

ScriptDiagnostic ScriptMod::RewriteRuntimeDiagnosticPaths(ScriptDiagnostic diagnostic) const {
    if (m_RuntimeDiagnosticPathFrom.empty() || m_RuntimeDiagnosticPathTo.empty())
        return diagnostic;

    ReplacePathPrefixText(diagnostic.EntryPath, m_RuntimeDiagnosticPathFrom, m_RuntimeDiagnosticPathTo);
    ReplacePathPrefixText(diagnostic.RawMessage, m_RuntimeDiagnosticPathFrom, m_RuntimeDiagnosticPathTo);
    ReplacePathPrefixText(diagnostic.StackTrace, m_RuntimeDiagnosticPathFrom, m_RuntimeDiagnosticPathTo);
    for (ScriptCompilerMessage &message : diagnostic.CompilerMessages)
        ReplacePathPrefixText(message.Section, m_RuntimeDiagnosticPathFrom, m_RuntimeDiagnosticPathTo);
    return diagnostic;
}

void ScriptMod::SetRuntimeDiagnosticPathRewrite(std::string from, std::string to) {
    m_RuntimeDiagnosticPathFrom = std::move(from);
    m_RuntimeDiagnosticPathTo = std::move(to);
}

void ScriptMod::TouchModGeneration() {
    m_ModGeneration.fetch_add(1, std::memory_order_acq_rel);
}

void ScriptMod::TouchRuntimeGeneration() {
    m_RuntimeGeneration.fetch_add(1, std::memory_order_acq_rel);
}

bool ScriptMod::CaptureRuntimeModuleInfo(ScriptRuntimeModuleInfo &info, ScriptDiagnostic &diagnostic) {
    return m_Runtime.CaptureModuleInfo(m_Context ? m_Context->GetCKContext() : nullptr, info, diagnostic);
}

void ScriptMod::TouchReloadAttempt() {
    m_ReloadAttemptId.fetch_add(1, std::memory_order_acq_rel);
    TouchModGeneration();
}

void ScriptMod::SetReloadPhase(ScriptModReloadPhase phase) {
    const int oldPhase = m_ReloadPhase.exchange(static_cast<int>(phase), std::memory_order_acq_rel);
    if (oldPhase != static_cast<int>(phase))
        TouchModGeneration();
}

bool ScriptMod::ValidateHostRegistrationSet(std::string &diagnostic, bool failedLoadRecovery) {
    const auto expected = CanonicalHostRegistrations(m_HostRegistrations);
    const auto actual = CanonicalHostRegistrations(m_PendingHostRegistrations);
    if (expected == actual)
        return true;

    std::vector<std::string> added;
    std::vector<std::string> removed;
    std::set_difference(actual.begin(), actual.end(),
                        expected.begin(), expected.end(),
                        std::back_inserter(added));
    std::set_difference(expected.begin(), expected.end(),
                        actual.begin(), actual.end(),
                        std::back_inserter(removed));

    if (failedLoadRecovery && expected.empty() && !actual.empty()) {
        diagnostic = "Script mod failed-load recovery introduced ball/floor/module registrations. "
                     "Hot reload cannot create irreversible host registrations for a script mod that never loaded; "
                     "restart is required.";
        AppendHostRegistrationDiff(diagnostic, "added", added);
        return false;
    }

    diagnostic = "Script mod changed ball/floor/module registrations; restart is required.";
    AppendHostRegistrationDiff(diagnostic, "added", added);
    AppendHostRegistrationDiff(diagnostic, "removed", removed);
    return false;
}

bool ScriptMod::NoteHostRegistration(const char *kind, const std::string &key) {
    ScriptModHostRegistration registration{kind ? kind : "", key};
    if (m_HostRegistrationMode == HostRegistrationMode::Validate) {
        m_PendingHostRegistrations.push_back(std::move(registration));
        return true;
    }
    m_HostRegistrations.push_back(std::move(registration));
    return true;
}

bool ScriptMod::ValidateReloadDefinition(const ScriptModDefinition &candidate,
                                         const ScriptModReloadOptions &options,
                                         std::string &diagnostic,
                                         std::vector<ScriptModReloadDiagnosticField> *fields) const {
    const bool recoveringPlaceholder = IsFailedPlaceholder();
    if (candidate.Id != m_Definition.Id) {
        if (!recoveringPlaceholder) {
            diagnostic = "Script mod id changed from '" + m_Definition.Id + "' to '" + candidate.Id + "'.";
            AddReloadBoundary(fields, "mod_identity", "restart_required");
            AddReloadField(fields, "oldId", m_Definition.Id);
            AddReloadField(fields, "newId", candidate.Id);
            return false;
        }
    }
    if (!candidate.Enabled) {
        diagnostic = "Script mod reload candidate is disabled.";
        AddReloadBoundary(fields, "mod_enabled", "enable_candidate_or_restart");
        return false;
    }

    if (!recoveringPlaceholder &&
        !SameModDependencySet(m_Definition.Dependencies, candidate.Dependencies)) {
        diagnostic = "Script mod dependency declarations changed; restart is required. "
                     + std::string(kReloadDependencyBoundary);
        AddReloadBoundary(fields, "dependency_graph", "restart_required");
        AddReloadField(fields, "cascade", "false");
        return false;
    }

    BMLVersion currentBml;
    if (currentBml < candidate.MinBmlVersion) {
        diagnostic = "Script mod reload candidate requires newer BML.";
        AddReloadBoundary(fields, "bml_version", "upgrade_bml_or_restart");
        return false;
    }

    if (!m_Context || !m_Context->GetModLoader().ValidateScriptModReloadDependencies(
                          this, candidate, diagnostic, fields))
        return false;

    return true;
}

int ScriptMod::IsScriptImcRpcAvailable(const std::string &route,
                                       bool &available) {
    return m_Imc.IsRpcAvailable(route, available);
}

ScriptImcRequestRef *ScriptMod::CallScriptImc(
    const std::string &route, const std::string &requestPayload,
    const std::string &responsePayload, const ScriptImcRecord &request,
    asIScriptFunction *callback, unsigned int timeoutMs) {
    return m_Imc.Call(route, requestPayload, responsePayload, request,
                      callback, timeoutMs);
}

ScriptImcSubscriptionRef *ScriptMod::SubscribeScriptImc(
    const std::string &topic, const std::string &payload,
    asIScriptFunction *callback, unsigned int capacity) {
    return m_Imc.Subscribe(topic, payload, callback, capacity);
}

int ScriptMod::PublishScriptImc(const std::string &topic,
                                const std::string &payload,
                                const ScriptImcRecord &message,
                                std::uint64_t &delivered) {
    return m_Imc.Publish(topic, payload, message, delivered);
}

int ScriptMod::GetScriptImcSubscriberCount(const std::string &topic,
                                           std::uint64_t &count) {
    return m_Imc.GetSubscriberCount(topic, count);
}

ScriptImcProviderRef *ScriptMod::OpenScriptImcProvider() {
    return m_Imc.OpenProvider();
}

ScriptHookBlockRef *ScriptMod::CreateScriptHookBlock(CKBehavior *ownerScript,
                                                     asIScriptFunction *callback,
                                                     const std::string &name,
                                                     int inputCount,
                                                     int outputCount) {
    return m_HookBlocks.Create(ownerScript, callback, name, inputCount, outputCount);
}

ScriptHookBlockRef *ScriptMod::InsertScriptHookBlockAfter(CKBehavior *ownerScript,
                                                          CKBehavior *endpoint,
                                                          asIScriptFunction *callback,
                                                          const std::string &name,
                                                          int sourceOutput,
                                                          int targetInput) {
    return m_HookBlocks.InsertAfter(ownerScript, endpoint, callback, name, sourceOutput, targetInput);
}

ScriptHookBlockRef *ScriptMod::InsertScriptHookBlockBefore(CKBehavior *ownerScript,
                                                           CKBehavior *target,
                                                           asIScriptFunction *callback,
                                                           const std::string &name,
                                                           int sourceOutput,
                                                           int targetInput) {
    return m_HookBlocks.InsertBefore(ownerScript, target, callback, name, sourceOutput, targetInput);
}

ScriptHookBlockRef *ScriptMod::InsertScriptHookBlockBetween(CKBehavior *ownerScript,
                                                            CKBehavior *endpoint,
                                                            CKBehavior *target,
                                                            asIScriptFunction *callback,
                                                            const std::string &name,
                                                            int sourceOutput,
                                                            int targetInput) {
    return m_HookBlocks.InsertBetween(ownerScript, endpoint, target, callback, name, sourceOutput, targetInput);
}

void ScriptMod::ProcessQueuedScriptServiceCallbacks() {
    m_HookBlocks.ProcessFrame();
    m_DataShareRequests.ProcessQueuedCallbacks();
    m_Imc.ProcessQueuedCallbacks();
}

bool ScriptMod::RegisterScriptBallType(const std::string &ballFile,
                                       const std::string &ballId,
                                       const std::string &ballName,
                                       const std::string &objName,
                                       float friction,
                                       float elasticity,
                                       float mass,
                                       const std::string &collGroup,
                                       float linearDamp,
                                       float rotDamp,
                                       float force,
                                       float radius) {
    if (!m_InLoadCallback || !m_Context || ballFile.empty() || ballId.empty() || ballName.empty() || objName.empty())
        return false;
    if (!NoteHostRegistration("ball", MakeHostRegistrationKey(ballFile, ballId, ballName, objName, friction,
                                                              elasticity, mass, collGroup, linearDamp, rotDamp,
                                                              force, radius)))
        return false;
    if (m_HostRegistrationMode == HostRegistrationMode::Validate)
        return true;
    m_Context->RegisterBallType(Registration(), ballFile.c_str(), ballId.c_str(), ballName.c_str(), objName.c_str(), friction,
                                elasticity, mass, collGroup.c_str(), linearDamp, rotDamp, force, radius);
    return true;
}

bool ScriptMod::RegisterScriptFloorType(const std::string &floorName,
                                        float friction,
                                        float elasticity,
                                        float mass,
                                        const std::string &collGroup,
                                        bool enableColl) {
    if (!m_InLoadCallback || !m_Context || floorName.empty())
        return false;
    if (!NoteHostRegistration("floor", MakeHostRegistrationKey(floorName, friction, elasticity, mass, collGroup,
                                                               enableColl)))
        return false;
    if (m_HostRegistrationMode == HostRegistrationMode::Validate)
        return true;
    m_Context->RegisterFloorType(Registration(), floorName.c_str(), friction, elasticity, mass, collGroup.c_str(), enableColl);
    return true;
}

bool ScriptMod::RegisterScriptModulBall(const std::string &modulName,
                                        bool fixed,
                                        float friction,
                                        float elasticity,
                                        float mass,
                                        const std::string &collGroup,
                                        bool frozen,
                                        bool enableColl,
                                        bool calcMassCenter,
                                        float linearDamp,
                                        float rotDamp,
                                        float radius) {
    if (!m_InLoadCallback || !m_Context || modulName.empty())
        return false;
    if (!NoteHostRegistration("modul-ball", MakeHostRegistrationKey(modulName, fixed, friction, elasticity, mass,
                                                                     collGroup, frozen, enableColl, calcMassCenter,
                                                                     linearDamp, rotDamp, radius)))
        return false;
    if (m_HostRegistrationMode == HostRegistrationMode::Validate)
        return true;
    m_Context->RegisterModulBall(Registration(), modulName.c_str(), fixed, friction, elasticity, mass, collGroup.c_str(), frozen,
                                 enableColl, calcMassCenter, linearDamp, rotDamp, radius);
    return true;
}

bool ScriptMod::RegisterScriptModulConvex(const std::string &modulName,
                                          bool fixed,
                                          float friction,
                                          float elasticity,
                                          float mass,
                                          const std::string &collGroup,
                                          bool frozen,
                                          bool enableColl,
                                          bool calcMassCenter,
                                          float linearDamp,
                                          float rotDamp) {
    if (!m_InLoadCallback || !m_Context || modulName.empty())
        return false;
    if (!NoteHostRegistration("modul-convex", MakeHostRegistrationKey(modulName, fixed, friction, elasticity, mass,
                                                                       collGroup, frozen, enableColl, calcMassCenter,
                                                                       linearDamp, rotDamp)))
        return false;
    if (m_HostRegistrationMode == HostRegistrationMode::Validate)
        return true;
    m_Context->RegisterModulConvex(Registration(), modulName.c_str(), fixed, friction, elasticity, mass, collGroup.c_str(), frozen,
                                   enableColl, calcMassCenter, linearDamp, rotDamp);
    return true;
}

bool ScriptMod::RegisterScriptTrafo(const std::string &modulName) {
    if (!m_InLoadCallback || !m_Context || modulName.empty())
        return false;
    if (!NoteHostRegistration("trafo", MakeHostRegistrationKey(modulName)))
        return false;
    if (m_HostRegistrationMode == HostRegistrationMode::Validate)
        return true;
    m_Context->RegisterTrafo(Registration(), modulName.c_str());
    return true;
}

bool ScriptMod::RegisterScriptModul(const std::string &modulName) {
    if (!m_InLoadCallback || !m_Context || modulName.empty())
        return false;
    if (!NoteHostRegistration("modul", MakeHostRegistrationKey(modulName)))
        return false;
    if (m_HostRegistrationMode == HostRegistrationMode::Validate)
        return true;
    m_Context->RegisterModul(Registration(), modulName.c_str());
    return true;
}

void ScriptMod::CleanupFailedLoad() {
    const ScriptDiagnostic failureDiagnostic = m_State.GetLastDiagnostic();
    ScriptDiagnostic unloadDiagnostic;
    if (GetReloadPhase() == ScriptModReloadPhase::None) {
        FreezeScriptServices();
        m_Callbacks.CallOnUnload(unloadDiagnostic);
    } else {
        ScriptModReloadPhaseScope cleanupPhase(*this, ScriptModReloadPhase::Cleanup);
        FreezeScriptServices();
        m_Callbacks.CallOnUnload(unloadDiagnostic);
    }
    m_PendingFailureCleanup.store(false, std::memory_order_release);
    if (!ReleaseRuntime())
        return;
    m_State.MarkLoaded(false);
    m_State.Fail(failureDiagnostic);
}

void ScriptMod::FailIfEventCallFailed(bool ok, const ScriptDiagnostic &diagnostic) {
    if (!ok && diagnostic.Status == CKAS_INUSE && m_Reloading.load(std::memory_order_acquire))
        return;
    if (!ok) {
        const bool wasLoaded = m_State.IsLoaded();
        Fail(diagnostic);
        if (wasLoaded && !m_InLoadCallback && !m_Reloading.load(std::memory_order_acquire))
            ScheduleFailureCleanup();
    }
}

void ScriptMod::Record(const ScriptDiagnostic &diagnostic) {
    ScriptDiagnostic rewritten = RewriteRuntimeDiagnosticPaths(diagnostic);
    m_State.Record(rewritten);
    TouchModGeneration();
    if (m_Context && !rewritten.Message.empty() && rewritten.Message != "Export call succeeded.") {
        if (auto *devTools = m_Context->GetModLoader().GetScriptDevTools()) {
            devTools->PublishDiagnostic(ScriptDevEventSeverity::Info,
                                        "ScriptDiagnostic",
                                        GetID() ? GetID() : "",
                                        rewritten);
        }
    }
}

void ScriptMod::Fail(const std::string &diagnostic) {
    Fail(MakeScriptDiagnostic(ScriptDiagnosticPhase::Runtime, diagnostic));
}

void ScriptMod::Fail(const ScriptDiagnostic &diagnostic) {
    ScriptDiagnostic rewritten = RewriteRuntimeDiagnosticPaths(diagnostic);
    m_State.MarkLoaded(false);
    m_State.Fail(rewritten);
    if (m_Context)
        m_Context->StopModWork(&m_Record);
    TouchModGeneration();
    if (m_Context) {
        if (auto *devTools = m_Context->GetModLoader().GetScriptDevTools()) {
            devTools->PublishDiagnostic(ScriptDevEventSeverity::Error,
                                        rewritten.Phase == ScriptDiagnosticPhase::Callback
                                            ? "ScriptCallbackFailed"
                                            : "ScriptModFailed",
                                        GetID() ? GetID() : "",
                                        rewritten);
        }
    }
    if (m_Context && m_Context->GetLogger())
        m_Context->GetLogger()->Error("Script mod %s failed: %s", GetID(), m_State.GetLastDiagnosticText().c_str());
}

void ScriptMod::ScheduleFailureCleanup() {
    m_PendingFailureCleanup.store(true, std::memory_order_release);
}

void ScriptMod::ProcessFailureCleanup() {
    if (!m_PendingFailureCleanup.load(std::memory_order_acquire))
        return;

    {
        std::lock_guard<std::mutex> lock(m_ReloadMutex);
        if (m_Reloading.load(std::memory_order_acquire) || m_ActiveScriptCalls != 0)
            return;
        m_ReloadThreadId = std::this_thread::get_id();
        m_Reloading.store(true, std::memory_order_release);
    }

    auto clearGate = [&]() {
        std::lock_guard<std::mutex> lock(m_ReloadMutex);
        m_ReloadThreadId = std::thread::id();
        m_Reloading.store(false, std::memory_order_release);
    };

    if (!m_State.IsFailed()) {
        m_PendingFailureCleanup.store(false, std::memory_order_release);
        clearGate();
        return;
    }

    const ScriptDiagnostic failure = m_State.GetLastDiagnostic();
    m_PendingFailureCleanup.store(false, std::memory_order_release);
    if (!ReleaseRuntime()) {
        TouchModGeneration();
        clearGate();
        return;
    }
    m_State.Fail(failure);
    TouchModGeneration();

    if (m_Context && m_Context->GetModLoader().GetScriptDevTools()) {
        m_Context->GetModLoader().GetScriptDevTools()->PublishEvent(
            ScriptDevEventSeverity::Warn, "ScriptRuntimeResourcesReleased", GetID() ? GetID() : "",
            "runtime", failure.EntryPath,
            "Released BML-managed script resources after runtime failure.",
            {{"boundary", "bml_managed_resources"},
             {"notRestored", "game-world side effects made by script code"},
             {"action", "fix_script_and_reload_or_restart"}},
            GetReloadAttemptId());
    }
    clearGate();
}

void ScriptMod::RetainPendingReleaseRuntime(ScriptModRuntime &&runtime) {
    runtime.SetSuppressDestructorRelease(true);
    m_PendingReleaseRuntimes.push_back(std::move(runtime));
}

ScriptModReloadResult ScriptMod::MakePartiallyReleasedResult(unsigned int attemptId) const {
    ScriptModReloadResult result;
    result.Success = false;
    result.RetryLater = false;
    result.ReloadAttemptId = attemptId;
    result.Diagnostic = !m_State.GetPartialReleaseReason().empty()
                            ? m_State.GetPartialReleaseReason()
                            : "Script mod is partially released; reload disabled.";
    result.Fields = {
        {"state", "partially_released"},
        {"action", ScriptRecoveryActionName(m_State.GetRecoveryAction())},
        {"recovery", ScriptRecoveryActionName(m_State.GetRecoveryAction())},
    };
    return result;
}

void ScriptMod::EnterPartiallyReleased(const std::string &reason, bool retryable) {
    FreezeScriptServices();
    m_Runtime.SetSuppressDestructorRelease(true);
    for (ScriptModRuntime &pending : m_PendingReleaseRuntimes)
        pending.SetSuppressDestructorRelease(true);
    const ScriptRecoveryAction action =
        retryable ? ScriptRecoveryAction::RetryCleanup : ScriptRecoveryAction::RestartRequired;
    const bool wasPartiallyReleased = m_State.IsPartiallyReleased();
    const ScriptRecoveryAction prevAction = m_State.GetRecoveryAction();
    ScriptDiagnostic diag = MakeScriptDiagnostic(
        ScriptDiagnosticPhase::Unload,
        reason.empty() ? std::string("Script runtime resources could not be fully released.")
                       : reason);
    m_State.MarkPartiallyReleased(action, diag);
    if (m_Context)
        m_Context->StopModWork(&m_Record);
    TouchModGeneration();

    if (m_Context && m_Context->GetLogger()) {
        m_Context->GetLogger()->Error("Script mod %s entered partially_released (%s): %s",
                                      GetID() ? GetID() : "<unknown>",
                                      ScriptRecoveryActionName(action),
                                      m_State.GetPartialReleaseReason().c_str());
    }
    if ((!wasPartiallyReleased || prevAction != action) && m_Context &&
        m_Context->GetModLoader().GetScriptDevTools()) {
        m_Context->GetModLoader().GetScriptDevTools()->PublishEvent(
            ScriptDevEventSeverity::Error,
            "ScriptReloadPartiallyReleased",
            GetID() ? GetID() : "",
            "unload",
            m_Entry.EntryPath,
            m_State.GetPartialReleaseReason(),
            {{"state", "partially_released"},
             {"action", ScriptRecoveryActionName(action)},
             {"recovery", ScriptRecoveryActionName(action)},
             {"retryable", retryable ? "true" : "false"}},
            GetReloadAttemptId());
    }
}

bool ScriptMod::TryRetryPartialReleaseCleanup() {
    if (!m_State.IsPartiallyReleased())
        return true;
    if (m_State.GetRecoveryAction() != ScriptRecoveryAction::RetryCleanup)
        return false;

    {
        std::lock_guard<std::mutex> lock(m_ReloadMutex);
        if (m_Reloading.load(std::memory_order_acquire) || m_ActiveScriptCalls != 0)
            return false;
        m_ReloadThreadId = std::this_thread::get_id();
        m_Reloading.store(true, std::memory_order_release);
    }

    auto clearGate = [&]() {
        std::lock_guard<std::mutex> lock(m_ReloadMutex);
        m_ReloadThreadId = std::thread::id();
        m_Reloading.store(false, std::memory_order_release);
    };

    const bool ok = ReleaseRuntime();
    TouchModGeneration();
    clearGate();
    return ok && !m_State.IsPartiallyReleased();
}

bool ScriptMod::ReleaseRuntime() {
    CKContext *ckContext = m_Context ? m_Context->GetCKContext() : nullptr;

    bool servicesRetryable = false;
    std::string serviceDiag;
    const bool servicesOk = ReleaseScriptServices(&servicesRetryable, &serviceDiag);

    bool handlesRetryable = false;
    std::string handlesDiag;
    const bool handlesOk = ReleaseScriptMethodHandles(&handlesRetryable, &handlesDiag);

    if (!servicesOk || !handlesOk) {
        const bool retryable = (!servicesOk ? servicesRetryable : true) &&
                               (!handlesOk ? handlesRetryable : true);
        std::string reason = !serviceDiag.empty() ? serviceDiag : handlesDiag;
        if (!serviceDiag.empty() && !handlesDiag.empty())
            reason += "; " + handlesDiag;
        EnterPartiallyReleased(reason, retryable);
        return false;
    }

    ScriptDiagnostic diagnostic;
    for (auto it = m_PendingReleaseRuntimes.begin(); it != m_PendingReleaseRuntimes.end();) {
        bool pendingRetryable = false;
        if (it->Release(ckContext, &diagnostic, &pendingRetryable)) {
            it = m_PendingReleaseRuntimes.erase(it);
        } else {
            if (!diagnostic.Message.empty())
                Record(diagnostic);
            const std::string reason =
                !diagnostic.Message.empty()
                    ? diagnostic.Message
                    : (m_State.GetLastDiagnosticText().empty()
                           ? std::string("Previous AngelScript runtime release failed.")
                           : m_State.GetLastDiagnosticText());
            EnterPartiallyReleased(reason, pendingRetryable);
            return false;
        }
    }

    bool runtimeRetryable = false;
    const bool runtimeOk = m_Runtime.Release(ckContext, &diagnostic, &runtimeRetryable);
    if (!runtimeOk) {
        if (!diagnostic.Message.empty())
            Record(diagnostic);
        const std::string reason =
            !diagnostic.Message.empty()
                ? diagnostic.Message
                : (m_State.GetLastDiagnosticText().empty()
                       ? std::string("AngelScript runtime object/module release failed.")
                       : m_State.GetLastDiagnosticText());
        EnterPartiallyReleased(reason, runtimeRetryable);
        return false;
    }

    ReleaseScriptImGuiState();
    m_Staging = false;
    m_State.ClearPartiallyReleased();
    m_State.MarkLoaded(false);
    if (m_PendingPlaceholderRecovery) {
        const std::string candidateId = m_Definition.Id;
        ScriptModReloadTransaction transaction(*this, *m_PendingPlaceholderRecovery);
        if (!transaction.RestoreFailedPlaceholderAfterRejectedRecovery(candidateId)) {
            EnterPartiallyReleased("Script mod could not restore its failed-load placeholder.", false);
            return false;
        }
        m_PendingPlaceholderRecovery.reset();
    }
    return true;
}

void ScriptMod::ReleaseScriptImGuiState() {
    m_ScriptImGuiState.Release();
}

void ScriptMod::FreezeScriptServices() {
    if (m_AuthorRuntime) {
        m_AuthorRuntime->Accepting = false;
        if (m_Context && m_AuthorRuntime->Context != 0)
            m_Context->GetModLoader().Resources().FreezeOwner(m_AuthorRuntime->Context);
    }
    m_Events.Freeze();
    m_DataShareRequests.Freeze();
    m_Imc.Freeze();
    m_Timers.Freeze();
    m_Commands.Freeze();
    m_MenuPages.Freeze();
    m_HookBlocks.Freeze();
    m_Behavior.Freeze();
}

bool ScriptMod::ReleaseScriptServices(bool *outRetryable, std::string *outDiagnostic) {
    if (outRetryable)
        *outRetryable = false;
    if (outDiagnostic)
        outDiagnostic->clear();

    bool ok = true;
    bool allFailuresRetryable = true;
    std::string firstDiag;
    auto recordFailure = [&](const std::string &diag, bool retryable) {
        if (firstDiag.empty() && !diag.empty())
            firstDiag = diag;
        allFailuresRetryable = allFailuresRetryable && retryable;
        ok = false;
    };

    if (m_AuthorRuntime) {
        m_AuthorRuntime->Active = false;
        m_AuthorRuntime->Accepting = false;
    }

    bool eventRetryable = false;
    std::string eventDiag;
    if (!m_Events.Release(&eventRetryable, &eventDiag)) {
        const std::string msg =
            eventDiag.empty() ? std::string("Failed to release event listeners.") : eventDiag;
        Record(MakeScriptDiagnostic(ScriptDiagnosticPhase::Unload, msg));
        recordFailure(msg, eventRetryable);
    }

    // Pages must release their script delegates before the module is unloaded.
    bool menuRetryable = false;
    std::string menuDiag;
    if (!m_MenuPages.Release(&menuRetryable, &menuDiag)) {
        const std::string msg =
            menuDiag.empty() ? std::string("Failed to release Mod Menu pages.") : menuDiag;
        Record(MakeScriptDiagnostic(ScriptDiagnosticPhase::Unload, msg));
        recordFailure(msg, menuRetryable);
    }

    ScriptDiagnostic releaseDiagnostic;
    // Hook Blocks close their Patches and Instances through the Behavior
    // session, so they release while it is still open.
    bool hookRetryable = false;
    if (!m_HookBlocks.Release(&releaseDiagnostic, &hookRetryable)) {
        const std::string msg = !releaseDiagnostic.Message.empty()
                                    ? releaseDiagnostic.Message
                                    : std::string("Failed to release script HookBlocks.");
        Record(MakeScriptDiagnostic(ScriptDiagnosticPhase::Unload, msg));
        recordFailure(msg, hookRetryable);
    }
    releaseDiagnostic = ScriptDiagnostic();
    bool behaviorRetryable = false;
    if (!m_Behavior.Release(&releaseDiagnostic, &behaviorRetryable)) {
        const std::string msg = !releaseDiagnostic.Message.empty()
                                    ? releaseDiagnostic.Message
                                    : std::string("Failed to release Script Behavior resources.");
        Record(MakeScriptDiagnostic(ScriptDiagnosticPhase::Unload, msg));
        recordFailure(msg, behaviorRetryable);
    }
    releaseDiagnostic = ScriptDiagnostic();
    bool imcRetryable = false;
    if (!m_Imc.Release(&releaseDiagnostic, &imcRetryable)) {
        const std::string msg = !releaseDiagnostic.Message.empty()
                                    ? releaseDiagnostic.Message
                                    : std::string("Failed to release IMC resources.");
        Record(MakeScriptDiagnostic(ScriptDiagnosticPhase::Unload, msg));
        recordFailure(msg, imcRetryable);
    }
    releaseDiagnostic = ScriptDiagnostic();
    bool dataShareRetryable = false;
    if (!m_DataShareRequests.Release(&releaseDiagnostic, &dataShareRetryable)) {
        const std::string msg = !releaseDiagnostic.Message.empty()
                                    ? releaseDiagnostic.Message
                                    : std::string("Failed to release DataShare watches.");
        Record(MakeScriptDiagnostic(ScriptDiagnosticPhase::Unload, msg));
        recordFailure(msg, dataShareRetryable);
    }
    releaseDiagnostic = ScriptDiagnostic();
    bool timerRetryable = false;
    if (!m_Timers.Release(&releaseDiagnostic, &timerRetryable)) {
        const std::string msg = !releaseDiagnostic.Message.empty()
                                    ? releaseDiagnostic.Message
                                    : std::string("Failed to release timers.");
        Record(MakeScriptDiagnostic(ScriptDiagnosticPhase::Unload, msg));
        recordFailure(msg, timerRetryable);
    }
    releaseDiagnostic = ScriptDiagnostic();
    bool commandRetryable = false;
    if (!m_Commands.Release(&releaseDiagnostic, &commandRetryable)) {
        const std::string msg = !releaseDiagnostic.Message.empty()
                                    ? releaseDiagnostic.Message
                                    : std::string("Failed to release commands.");
        Record(MakeScriptDiagnostic(ScriptDiagnosticPhase::Unload, msg));
        recordFailure(msg, commandRetryable);
    }

    if (!Overlay::ImGuiDiscardDrawDataForOwner(GetID())) {
        const std::string msg =
            "Published ImGui draw data for this script mod is currently rendering.";
        Record(MakeScriptDiagnostic(ScriptDiagnosticPhase::Unload, msg));
        recordFailure(msg, true);
    }

    bool authorRetryable = false;
    std::string authorDiag;
    if (!RetireScriptRuntime(m_AuthorRuntime, &authorRetryable, &authorDiag)) {
        const std::string msg =
            authorDiag.empty() ? std::string("Failed to release author runtime blocks.") : authorDiag;
        Record(MakeScriptDiagnostic(ScriptDiagnosticPhase::Unload, msg));
        recordFailure(msg, authorRetryable);
    }

    if (!ok) {
        if (outRetryable)
            *outRetryable = allFailuresRetryable;
        if (outDiagnostic)
            *outDiagnostic = firstDiag;
    }
    return ok;
}

bool ScriptMod::ReleaseScriptMethodHandles(bool *outRetryable, std::string *outDiagnostic) {
    if (outRetryable)
        *outRetryable = false;
    if (outDiagnostic)
        outDiagnostic->clear();

    ScriptDiagnostic releaseDiagnostic;
    bool handlesRetryable = false;
    if (!m_Callbacks.Release(&releaseDiagnostic, &handlesRetryable)) {
        Record(releaseDiagnostic);
        if (outRetryable)
            *outRetryable = handlesRetryable;
        if (outDiagnostic)
            *outDiagnostic = releaseDiagnostic.Message;
        return false;
    }
    return true;
}

bool ScriptMod::ReleaseRuntimeOnly(ScriptModRuntime &runtime, bool *outRetryable) {
    CKContext *ckContext = m_Context ? m_Context->GetCKContext() : nullptr;
    ScriptDiagnostic diagnostic;
    const bool ok = runtime.Release(ckContext, &diagnostic, outRetryable);
    if (!ok) {
        if (!diagnostic.Message.empty())
            Record(diagnostic);
        if (m_Context && m_Context->GetLogger()) {
            m_Context->GetLogger()->Warn("Script mod %s runtime release failed: %s",
                                         GetID(),
                                         m_State.GetLastDiagnosticText().c_str());
        }
    }
    return ok;
}

std::unique_ptr<ScriptModReloadCandidate> ScriptMod::PrepareReloadCandidate(const ScriptModReloadOptions &options,
                                                                            ScriptModReloadResult &result) {
    result = ScriptModReloadResult();
    TouchReloadAttempt();
    result.ReloadAttemptId = GetReloadAttemptId();

    auto finishFailure = [&](const std::string &diagnostic,
                             const ScriptDiagnostic *structuredDiagnostic = nullptr,
                             const std::vector<ScriptModReloadDiagnosticField> *fields = nullptr) {
        result.Success = false;
        result.ReloadAttemptId = GetReloadAttemptId();
        result.Diagnostic = diagnostic;
        if (fields)
            result.Fields = *fields;
        if (structuredDiagnostic)
            SetReloadDiagnostic(*structuredDiagnostic);
        else
            SetReloadDiagnostic(diagnostic);
        return std::unique_ptr<ScriptModReloadCandidate>();
    };
    auto finishWithDiagnostic = [&](const ScriptDiagnostic &diagnostic) {
        if (result.SourcePath.empty())
            result.SourcePath = diagnostic.EntryPath;
        if (m_Context && m_Context->GetModLoader().GetScriptDevTools()) {
            m_Context->GetModLoader().GetScriptDevTools()->PublishDiagnostic(
                ScriptDevEventSeverity::Error,
                options.DryRun ? "ScriptReloadDryRunDiagnostic" : "ScriptReloadDiagnostic",
                GetID() ? GetID() : "", diagnostic, GetReloadAttemptId());
        }
        return finishFailure(FormatScriptDiagnostic(diagnostic), &diagnostic);
    };

    if (m_State.IsPartiallyReleased() || m_State.IsDispatchDisabled()) {
        const ScriptModReloadResult partial = MakePartiallyReleasedResult(GetReloadAttemptId());
        return finishFailure(partial.Diagnostic, &m_State.GetLastDiagnostic(), &partial.Fields);
    }
    auto finishWithDiagnosticFields = [&](const ScriptDiagnostic &diagnostic,
                                          const std::vector<ScriptModReloadDiagnosticField> &fields) {
        if (result.SourcePath.empty())
            result.SourcePath = diagnostic.EntryPath;
        if (m_Context && m_Context->GetModLoader().GetScriptDevTools()) {
            m_Context->GetModLoader().GetScriptDevTools()->PublishDiagnostic(
                ScriptDevEventSeverity::Error,
                options.DryRun ? "ScriptReloadDryRunDiagnostic" : "ScriptReloadDiagnostic",
                GetID() ? GetID() : "", diagnostic, GetReloadAttemptId());
        }
        return finishFailure(FormatScriptDiagnostic(diagnostic), &diagnostic, &fields);
    };

    std::unique_ptr<ScriptModReloadCandidate> candidate(new (std::nothrow) ScriptModReloadCandidate());
    if (!candidate || !candidate->m_State) {
        const ScriptDiagnostic failure = MakeScriptDiagnostic(ScriptDiagnosticPhase::Runtime,
                                                              "Script hot reload could not allocate a reload candidate.");
        return finishFailure(failure.Message, &failure);
    }
    ScriptModReloadCandidate::State &state = *candidate->m_State;
    state.Owner = this;

    ScriptReloadCandidateBuilder builder(*this, state, options);
    auto finishBuildFailure = [&](const ScriptReloadCandidateBuilder::Failure &failure) {
        if (failure.PublishDiagnostic) {
            if (!failure.Fields.empty())
                return finishWithDiagnosticFields(failure.Diagnostic, failure.Fields);
            return finishWithDiagnostic(failure.Diagnostic);
        }
        const std::string message = failure.Message.empty()
                                        ? failure.Diagnostic.Message
                                        : failure.Message;
        return finishFailure(message,
                             &failure.Diagnostic,
                             failure.Fields.empty() ? nullptr : &failure.Fields);
    };
    ScriptReloadCandidateBuilder::Failure buildFailure;
    if (!builder.Build(result, buildFailure))
        return finishBuildFailure(buildFailure);

    ScriptReloadStateValidation stateValidation;
    ScriptReloadStateValidator stateValidator(*this, state);
    auto finishStateValidationFailure = [&](const ScriptReloadStateValidator::Failure &failure) {
        if (failure.PublishDiagnostic)
            return finishWithDiagnosticFields(failure.Diagnostic, failure.Fields);
        const std::string message = failure.Message.empty()
                                        ? failure.Diagnostic.Message
                                        : failure.Message;
        return finishFailure(message,
                             &failure.Diagnostic,
                             failure.Fields.empty() ? nullptr : &failure.Fields);
    };
    ScriptReloadStateValidator::Failure stateValidationFailure;
    if (!stateValidator.Validate(options.DryRun && options.CheckStateHooks,
                                 stateValidation, stateValidationFailure))
        return finishStateValidationFailure(stateValidationFailure);

    builder.KeepPreparedRuntime();
    state.Prepared = true;
    result.Success = true;
    result.ReloadAttemptId = GetReloadAttemptId();
    result.Fields = BuildReloadSnapshotFields(state.Snapshot);
    if (options.DryRun) {
        AppendReloadFields(result.Fields, {
            {"stateHooksExecuted", "false"},
            {"stateHookValidation", stateValidation.CheckedSignatures ? "strict-signatures" :
                                         (stateValidation.CurrentSavesState ? "declarations-only" : "not-needed")},
        });
        result.Diagnostic = stateValidation.CheckedSignatures
                                ? "Reload dry-run passed. State hook signatures were checked."
                                : "Reload dry-run passed.";
    }
    SetReloadDiagnostic(std::string());
    if (m_Context && m_Context->GetModLoader().GetScriptDevTools()) {
        m_Context->GetModLoader().GetScriptDevTools()->PublishEvent(
            ScriptDevEventSeverity::Info, "ScriptReloadPrepared", GetID() ? GetID() : "", "reload",
            state.Snapshot.CommitEntry.EntryPath, "Script reload candidate prepared.",
            BuildReloadSnapshotEventFields(state.Snapshot), GetReloadAttemptId());
    }
    return candidate;
}

ScriptModReloadResult ScriptMod::CommitReloadCandidate(ScriptModReloadCandidate &candidate,
                                                       const ScriptModReloadOptions &options) {
    ScriptModReloadResult result;
    result.ReloadAttemptId = GetReloadAttemptId();
    if (m_State.IsPartiallyReleased() || m_State.IsDispatchDisabled()) {
        return MakePartiallyReleasedResult(GetReloadAttemptId());
    }
    if (!candidate.m_State || candidate.m_State->Owner != this || !candidate.m_State->Prepared ||
        candidate.m_State->Committed) {
        const ScriptDiagnostic failure = MakeScriptDiagnostic(ScriptDiagnosticPhase::Runtime,
                                                              "Script reload candidate is not valid for this mod.");
        result.Diagnostic = failure.Message;
        SetReloadDiagnostic(failure);
        return result;
    }

    ScriptModReloadCandidate::State &state = *candidate.m_State;
    result.SourcePath = state.Snapshot.CommitEntry.EntryPath;

    auto finish = [&](bool success,
                      const std::string &diagnostic,
                      const ScriptDiagnostic *structuredDiagnostic = nullptr,
                      const std::vector<ScriptModReloadDiagnosticField> *fields = nullptr,
                      bool retryLater = false) {
        result.Success = success;
        result.RetryLater = retryLater;
        result.ReloadAttemptId = GetReloadAttemptId();
        result.Diagnostic = diagnostic;
        if (fields)
            result.Fields = *fields;
        if (!success) {
            if (structuredDiagnostic)
                SetReloadDiagnostic(*structuredDiagnostic);
            else
                SetReloadDiagnostic(diagnostic);
        } else {
            SetReloadDiagnostic(std::string());
        }
        return result;
    };
    auto finishWithDiagnosticFields = [&](const ScriptDiagnostic &diagnostic,
                                          const std::vector<ScriptModReloadDiagnosticField> &fields,
                                          bool retryLater = false) {
        if (result.SourcePath.empty())
            result.SourcePath = diagnostic.EntryPath;
        if (m_Context && m_Context->GetModLoader().GetScriptDevTools()) {
            m_Context->GetModLoader().GetScriptDevTools()->PublishDiagnostic(
                ScriptDevEventSeverity::Error, "ScriptReloadDiagnostic", GetID() ? GetID() : "",
                diagnostic, GetReloadAttemptId());
        }
        return finish(false, FormatScriptDiagnostic(diagnostic), &diagnostic, &fields, retryLater);
    };
    auto finishTransactionFailure = [&](const ScriptModReloadTransaction::Failure &failure) {
        if (failure.PublishDiagnostic)
            return finishWithDiagnosticFields(failure.Diagnostic, failure.Fields, failure.RetryLater);
        return finish(false,
                      failure.Diagnostic.Message,
                      &failure.Diagnostic,
                      failure.Fields.empty() ? nullptr : &failure.Fields,
                      failure.RetryLater);
    };

    ScriptModReloadTransaction transaction(*this, candidate);
    ScriptStateBagHandle savedState;
    ScriptModReloadTransaction::Failure transactionFailure;
    if (!transaction.CaptureStateForCommit(savedState, transactionFailure))
        return finishTransactionFailure(transactionFailure);
    const bool stateSaved = state.StateSaved;

    const bool recoveringPlaceholder = IsFailedPlaceholder();
    const std::string candidateIdForRecovery = state.CandidateDefinition.Id;
    if (!transaction.PromoteFailedPlaceholder(transactionFailure))
        return finishTransactionFailure(transactionFailure);

    if (!transaction.InstallPreparedRuntimeForCommit(transactionFailure)) {
        if (state.RecoveryPromoted) {
            if (!transaction.RestoreFailedPlaceholderAfterRejectedRecovery(candidateIdForRecovery))
                m_State.DisableDispatch();
        }
        return finishTransactionFailure(transactionFailure);
    }
    bool liveRuntimeLoaded = false;
    std::vector<ScriptModReloadDiagnosticField> liveRuntimeFailureFields;
    const ScriptModReloadPhase loadPhase = recoveringPlaceholder
                                               ? ScriptModReloadPhase::Recovery
                                               : ScriptModReloadPhase::Load;
    liveRuntimeLoaded = transaction.LoadRuntimeForPhase(loadPhase,
                                                        recoveringPlaceholder,
                                                        savedState.Get(),
                                                        state.OldVersion,
                                                        true,
                                                        &liveRuntimeFailureFields,
                                                        true);

    if (liveRuntimeLoaded && !options.DeferPublication && !PublishStagedActivation()) {
        Fail(MakeScriptDiagnostic(ScriptDiagnosticPhase::Runtime,
                                  "Could not publish the script reload candidate."));
        liveRuntimeLoaded = false;
    }

    if (liveRuntimeLoaded) {
        if (state.Snapshot.CommitEntry.RootDirectory == state.Snapshot.CompileEntry.RootDirectory)
            state.Snapshot.KeepStagedRoot();
        FenceCallbacksForCurrentFrame();
        state.Prepared = false;
        state.Committed = true;
        state.PendingPublication = options.DeferPublication;
        std::vector<ScriptModReloadDiagnosticField> fields = BuildReloadSnapshotFields(state.Snapshot);
        fields.push_back({"stateSaved", stateSaved ? "true" : "false"});
        if (stateSaved && savedState)
            fields.push_back({"stateKeys", std::to_string(savedState->GetStoredCount())});
        return finish(true, std::string(), nullptr, &fields);
    }

    const ScriptDiagnostic reloadDiagnostic = m_State.GetLastDiagnostic();
    const std::string reloadFailure = m_State.GetLastDiagnosticText().empty()
                                          ? "Reload candidate OnLoad failed."
                                          : m_State.GetLastDiagnosticText();
    if (m_State.IsPartiallyReleased() || !ReleaseRuntime()) {
        if (recoveringPlaceholder && state.RecoveryPromoted)
            m_PendingPlaceholderRecovery = std::move(candidate.m_State);
        const std::string partialReason =
            m_State.GetPartialReleaseReason().empty()
                ? std::string("Reload failed and releasing failed candidate entered partially_released.")
                : m_State.GetPartialReleaseReason();
        std::vector<ScriptModReloadDiagnosticField> fields = {
            {"state", "partially_released"},
            {"action", ScriptRecoveryActionName(m_State.GetRecoveryAction())},
            {"recovery", ScriptRecoveryActionName(m_State.GetRecoveryAction())},
        };
        fields.push_back({"quarantined", "true"});
        AppendReloadFields(fields, std::move(liveRuntimeFailureFields));
        return finish(false, partialReason, &m_State.GetLastDiagnostic(), &fields);
    }

    if (recoveringPlaceholder) {
        const std::string candidateId = m_Definition.Id;
        const bool placeholderRestored =
            transaction.RestoreFailedPlaceholderAfterRejectedRecovery(candidateId);
        if (!placeholderRestored)
            m_State.DisableDispatch();
        ScriptDiagnostic failure = reloadDiagnostic;
        failure.Phase = ScriptDiagnosticPhase::Runtime;
        if (failure.Message.empty())
            failure.Message = "Failed-load recovery did not complete; fixed script was not loaded.";
        if (failure.RawMessage.empty() && failure.CompilerMessages.empty() && failure.StackTrace.empty())
            failure.RawMessage = reloadFailure;
        FenceCallbacksForCurrentFrame();
        std::vector<ScriptModReloadDiagnosticField> fields = {
            {"boundary", "failed_load_recovery"},
            {"candidateId", candidateId},
            {"action", placeholderRestored ? "fix_script_and_reload_again_or_restart" : "restart_required"},
        };
        if (!placeholderRestored)
            fields.push_back({"quarantined", "true"});
        AppendReloadFields(fields, std::move(liveRuntimeFailureFields));
        return finish(false, FormatScriptDiagnostic(failure), &failure, &fields);
    }

    transaction.RestoreRetainedRuntimeForRollback();

    bool rollbackLoaded = false;
    std::vector<ScriptModReloadDiagnosticField> rollbackRuntimeFailureFields;
    rollbackLoaded = transaction.LoadRuntimeForPhase(ScriptModReloadPhase::Rollback,
                                                     false,
                                                     state.RollbackState.Get(),
                                                     state.OldVersion,
                                                     false,
                                                     &rollbackRuntimeFailureFields,
                                                     true);

    if (rollbackLoaded && PublishStagedActivation()) {
        FenceCallbacksForCurrentFrame();
        ScriptDiagnostic failure = reloadDiagnostic;
        failure.Phase = ScriptDiagnosticPhase::Runtime;
        failure.Message = "Reload failed; rolled back to previous runtime. "
                          + std::string(ScriptReloadRollbackBoundary());
        if (failure.RawMessage.empty() && failure.CompilerMessages.empty() && failure.StackTrace.empty())
            failure.RawMessage = reloadFailure;
        std::vector<ScriptModReloadDiagnosticField> fields = {
            {"boundary", "rollback_scope"},
            {"rollback", "success"},
            {"restored", "BML-managed script resources and runtime handles"},
            {"notRestored", "game-world side effects made by script code"},
            {"action", "restart_if_game_world_state_changed"},
        };
        AppendReloadFields(fields, std::move(liveRuntimeFailureFields));
        return finish(false, FormatScriptDiagnostic(failure), &failure, &fields);
    }

    const std::string rollbackFailure = m_State.GetLastDiagnosticText().empty()
                                            ? "Rollback failed."
                                            : m_State.GetLastDiagnosticText();
    ScriptDiagnostic rollbackDiagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Runtime,
                                                               "Reload failed and rollback failed. "
                                                               + std::string(ScriptReloadRollbackBoundary()));
    rollbackDiagnostic.RawMessage = reloadFailure + "\n" + rollbackFailure;
    m_State.DisableDispatch();
    Fail(rollbackDiagnostic);
    const char *finalState = m_State.IsPartiallyReleased() ? "partially_released" : "failed";
    std::vector<ScriptModReloadDiagnosticField> fields = {
        {"boundary", "rollback_scope"},
        {"rollback", "failed"},
        {"state", finalState},
        {"quarantined", "true"},
        {"action", "restart_required"},
    };
    AppendReloadFields(fields, std::move(liveRuntimeFailureFields));
    AppendReloadFields(fields, std::move(rollbackRuntimeFailureFields));
    return finish(false, m_State.GetLastDiagnosticText(), &m_State.GetLastDiagnostic(), &fields);
}

ScriptModReloadResult ScriptMod::RollbackCommittedCandidate(ScriptModReloadCandidate &candidate) {
    ScriptModReloadResult result;
    result.ReloadAttemptId = GetReloadAttemptId();
    if (m_State.IsPartiallyReleased() || m_State.IsDispatchDisabled()) {
        return MakePartiallyReleasedResult(GetReloadAttemptId());
    }
    if (!candidate.m_State || candidate.m_State->Owner != this || !candidate.m_State->Committed ||
        !candidate.m_State->OldRuntimeRetained) {
        const ScriptDiagnostic failure = MakeScriptDiagnostic(ScriptDiagnosticPhase::Runtime,
                                                              "Script reload candidate has no committed runtime to roll back.");
        result.Diagnostic = failure.Message;
        SetReloadDiagnostic(failure);
        return result;
    }

    ScriptModReloadCandidate::State &state = *candidate.m_State;
    state.PendingPublication = false;
    result.SourcePath = state.Snapshot.CommitEntry.EntryPath;
    ScriptModReloadTransaction transaction(*this, candidate);
    const ScriptModEntry committedEntry = m_Entry;
    const std::string committedId = m_Definition.Id;
    ScriptModReloadTransaction::Failure rollbackFailure;
    if (!transaction.RestoreCommittedRuntimeToRetained(committedEntry, rollbackFailure)) {
        if (state.RecoveryPromoted)
            m_PendingPlaceholderRecovery = std::move(candidate.m_State);
        m_State.DisableDispatch();
        result.Diagnostic = !rollbackFailure.Diagnostic.Message.empty()
                                ? rollbackFailure.Diagnostic.Message
                                : m_State.GetPartialReleaseReason();
        result.Fields = std::move(rollbackFailure.Fields);
        result.Fields.push_back({"rollback", "failed"});
        result.Fields.push_back({"quarantined", "true"});
        SetReloadDiagnostic(rollbackFailure.Diagnostic);
        return result;
    }
    if (state.RecoveryPromoted) {
        if (transaction.RestoreFailedPlaceholderAfterRejectedRecovery(committedId)) {
            state.RolledBack = true;
            result.Success = true;
            result.Diagnostic = "Batch reload restored the failed-load placeholder.";
            result.Fields = {{"rollback", "success"}};
        } else {
            m_State.DisableDispatch();
            result.Diagnostic = "Batch reload could not restore the failed-load placeholder.";
            result.Fields = {{"rollback", "failed"}, {"quarantined", "true"}};
        }
        return result;
    }

    bool rollbackLoaded = false;
    std::vector<ScriptModReloadDiagnosticField> rollbackRuntimeFailureFields;
    rollbackLoaded = transaction.LoadRuntimeForPhase(ScriptModReloadPhase::Rollback,
                                                     false,
                                                     state.RollbackState.Get(),
                                                     state.OldVersion,
                                                     false,
                                                     &rollbackRuntimeFailureFields,
                                                     true);
    if (rollbackLoaded && PublishStagedActivation()) {
        FenceCallbacksForCurrentFrame();
        state.RolledBack = true;
        result.Success = true;
        result.Diagnostic = std::string("Batch reload rolled back to previous runtime. ") +
                            ScriptReloadRollbackBoundary();
        result.Fields = {
            {"boundary", "library_batch_commit"},
            {"rollback", "success"},
            {"restored", "BML-managed script resources and runtime handles"},
            {"notRestored", "game-world side effects made by script code"},
            {"action", "batch_rejected_previous_runtime_restored"},
        };
        SetReloadDiagnostic(std::string());
        return result;
    }

    ScriptDiagnostic rollbackDiagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Runtime,
                                                               "Library batch reload rollback failed. "
                                                               + std::string(ScriptReloadRollbackBoundary()));
    rollbackDiagnostic.RawMessage = m_State.GetLastDiagnosticText();
    m_State.DisableDispatch();
    Fail(rollbackDiagnostic);
    const char *finalState = m_State.IsPartiallyReleased() ? "partially_released" : "failed";
    result.Diagnostic = m_State.GetLastDiagnosticText();
    result.Fields = {
        {"boundary", "library_batch_commit"},
        {"rollback", "failed"},
        {"state", finalState},
        {"quarantined", "true"},
        {"action", "restart_required"},
    };
    AppendReloadFields(result.Fields, std::move(rollbackRuntimeFailureFields));
    SetReloadDiagnostic(m_State.GetLastDiagnostic());
    return result;
}

ScriptModReloadResult ScriptMod::TryHotReloadDryRun(const ScriptModReloadOptions &options) {
    ScriptModReloadResult result;
    if (m_State.IsPartiallyReleased() || m_State.IsDispatchDisabled()) {
        return MakePartiallyReleasedResult(GetReloadAttemptId());
    }
    ScriptModReloadLeaseGuard lease(*this);
    if (!lease.Acquired()) {
        result.RetryLater = true;
        result.Diagnostic = lease.Diagnostic();
        return result;
    }

    ScriptModReloadOptions dryRunOptions = options;
    dryRunOptions.DryRun = true;

    std::unique_ptr<ScriptModReloadCandidate> candidate = PrepareReloadCandidate(dryRunOptions, result);
    candidate.reset();
    if (m_State.IsPartiallyReleased()) {
        const auto sourcePath = std::move(result.SourcePath);
        result = MakePartiallyReleasedResult(result.ReloadAttemptId);
        result.SourcePath = std::move(sourcePath);
    }
    return result;
}

ScriptModReloadResult ScriptMod::TryHotReload(const ScriptModReloadOptions &options) {
    ScriptModReloadResult result;
    if (m_State.IsPartiallyReleased() || m_State.IsDispatchDisabled()) {
        return MakePartiallyReleasedResult(GetReloadAttemptId());
    }
    ScriptModReloadLeaseGuard lease(*this);
    if (!lease.Acquired()) {
        result.RetryLater = true;
        result.Diagnostic = lease.Diagnostic();
        return result;
    }

    ScriptModReloadOptions commitOptions = options;
    commitOptions.DryRun = false;

    std::unique_ptr<ScriptModReloadCandidate> candidate = PrepareReloadCandidate(commitOptions, result);
    if (!candidate)
        return result;

    result = CommitReloadCandidate(*candidate, commitOptions);
    candidate.reset();
    if (result.Success && m_State.IsPartiallyReleased())
        result = MakePartiallyReleasedResult(result.ReloadAttemptId);
    return result;
}

std::wstring ScriptMod::GetEntryPath() const {
    if (m_Entry.EntryPath.empty())
        return {};
    return utils::Utf8ToUtf16(utils::ResolvePathUtf8(m_Entry.EntryPath));
}

bool IsFailedScriptMod(const ModRecord *mod) {
    auto *scriptMod = (mod ? mod->Script : nullptr);
    return scriptMod && scriptMod->IsFailed();
}

bool ScriptMod::IsFailedPlaceholder() const {
    return m_State.IsFailed() &&
           !m_Entry.SyntheticId.empty() &&
           m_Definition.Id == m_Entry.SyntheticId &&
           !m_State.IsLoaded();
}

} // namespace BML
