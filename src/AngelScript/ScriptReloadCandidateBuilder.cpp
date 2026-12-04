#include "ScriptPathUtils.h"
#include "ScriptReloadCandidateBuilder.h"

#include <algorithm>
#include <atomic>
#include <cwchar>
#include <utility>
#include <vector>

#include <angelscript.h>

#include "Loader/ModContext.h"
#include "ScriptLibraryServices.h"
#include "ScriptModDefinitionBuilder.h"
#include "ScriptSourceSnapshotBuilder.h"
#include "Utils/PathUtils.h"
#include "Utils/StringUtils.h"

namespace BML {

static std::string MakeReloadModuleName(const ScriptModRuntime &runtime) {
    static std::atomic<unsigned long> s_ReloadSerial{1};
    std::string base = runtime.GetModuleName();
    for (;;) {
        const size_t marker = base.rfind(".reload.");
        if (marker == std::string::npos)
            break;

        const size_t suffixStart = marker + 8;
        if (suffixStart == base.size())
            break;

        bool numericSuffix = true;
        for (size_t i = suffixStart; i < base.size(); ++i) {
            if (base[i] < '0' || base[i] > '9') {
                numericSuffix = false;
                break;
            }
        }
        if (!numericSuffix)
            break;
        base.resize(marker);
    }
    return base + ".reload." + std::to_string(s_ReloadSerial.fetch_add(1, std::memory_order_relaxed));
}

static bool EndsWithInsensitiveW(const std::wstring &value, const wchar_t *suffix) {
    if (!suffix)
        return false;
    const size_t suffixLength = std::wcslen(suffix);
    if (value.size() < suffixLength)
        return false;
    return ScriptPathCaseCompare(value.c_str() + value.size() - suffixLength, suffix) == 0;
}

static ScriptModEntry MakeFilesystemCommitEntry(const ScriptModEntry &currentEntry,
                                                const ScriptModLoadCandidate &compileCandidate,
                                                const ScriptModEntry &compileEntry) {
    ScriptModEntry commitEntry = currentEntry;
    if (currentEntry.SourceKind != ScriptModEntrySourceKind::Directory ||
        currentEntry.RootDirectory.empty() ||
        compileCandidate.RootDirectory.empty() ||
        compileEntry.EntryPath.empty() ||
        !utils::IsPathInsideRootW(compileEntry.EntryPath, compileCandidate.RootDirectory)) {
        return commitEntry;
    }

    const std::wstring relativeEntry = utils::MakeRelativePathW(compileEntry.EntryPath,
                                                               compileCandidate.RootDirectory);
    if (relativeEntry.empty() || relativeEntry == L".")
        return commitEntry;

    commitEntry.EntryPath = utils::CombinePathW(currentEntry.RootDirectory, relativeEntry);
    commitEntry.EntryFilename = utils::Utf16ToUtf8(utils::GetFileNameW(commitEntry.EntryPath));
    return commitEntry;
}

static bool CopyScriptSourceSnapshotContentsW(const std::wstring &source,
                                              const std::wstring &dest) {
    if (source.empty() || dest.empty())
        return false;

    if (!utils::CreateFileTreeW(dest))
        return false;

    std::vector<std::wstring> sourceFiles;
    if (!utils::ListFilePathsRecursiveW(source, sourceFiles))
        return false;

    for (const std::wstring &sourceFile : sourceFiles) {
        if (!EndsWithInsensitiveW(sourceFile, L".as"))
            continue;

        const std::wstring relative = utils::MakeRelativePathW(sourceFile, source);
        const std::wstring target = utils::CombinePathW(dest, relative);
        if (relative.empty() || !utils::CopyFileW(sourceFile, target))
            return false;
    }

    return true;
}

static std::wstring MakeReloadSnapshotRoot(const ScriptModEntry &entry) {
    static std::atomic<unsigned long> s_ReloadSnapshotSerial{1};
    const std::wstring tempRoot = utils::CombinePathW(utils::GetTempPathW(), L"BMLScriptReload");

    std::wstring baseName;
    if (!entry.EntryPath.empty()) {
        baseName = utils::RemoveExtensionW(utils::RemoveExtensionW(utils::GetFileNameW(entry.EntryPath)));
    }
    if (baseName.empty() && !entry.RootDirectory.empty())
        baseName = utils::GetFileNameW(entry.RootDirectory);
    if (baseName.empty())
        baseName = L"script-mod";

    for (int attempt = 0; attempt < 128; ++attempt) {
        const unsigned long serial = s_ReloadSnapshotSerial.fetch_add(1, std::memory_order_relaxed);
        std::wstring candidate = utils::CombinePathW(tempRoot, baseName + L".snapshot." + std::to_wstring(serial));
        if (!utils::PathExistsW(candidate))
            return candidate;
    }

    return {};
}

static std::wstring MakeZipReloadStagingRoot(const ScriptModEntry &entry) {
    static std::atomic<unsigned long> s_ZipReloadSerial{1};
    const std::wstring &currentRoot = entry.ReloadStagingRoot.empty()
        ? entry.RootDirectory : entry.ReloadStagingRoot;
    const std::wstring parent = utils::GetDirectoryW(currentRoot.empty() ? entry.SourcePath : currentRoot);
    std::wstring baseName = utils::RemoveExtensionW(utils::GetFileNameW(entry.SourcePath));
    if (baseName.empty())
        baseName = L"script-package";

    for (int attempt = 0; attempt < 128; ++attempt) {
        const unsigned long serial = s_ZipReloadSerial.fetch_add(1, std::memory_order_relaxed);
        std::wstring candidate = utils::CombinePathW(parent, baseName + L".reload." + std::to_wstring(serial));
        if (!utils::PathExistsW(candidate))
            return candidate;
    }

    return {};
}

static ScriptModLoadCandidate MakeReloadCandidate(const ScriptModEntry &entry) {
    ScriptModLoadCandidate candidate;
    candidate.SourceKind = entry.SourceKind;
    candidate.SourcePath = entry.SourcePath;
    candidate.RootDirectory = entry.RootDirectory;
    candidate.ResourceRootDirectory = entry.ResourceRootDirectory;
    candidate.SyntheticId = entry.SyntheticId;
    if (entry.SourceKind == ScriptModEntrySourceKind::Directory) {
        candidate.EntryPaths = FindScriptModEntryPaths(entry.RootDirectory);
    }
    if (candidate.EntryPaths.empty() && !entry.EntryPath.empty())
        candidate.EntryPaths.push_back(entry.EntryPath);
    return candidate;
}

static bool PrepareFilesystemReloadCandidate(const ScriptModEntry &entry,
                                             ScriptModLoadCandidate &candidate,
                                             std::wstring &stagingRoot,
                                             ScriptDiagnostic &diagnostic) {
    candidate = ScriptModLoadCandidate();
    stagingRoot.clear();

    if (entry.EntryPath.empty() || !utils::FileExistsW(entry.EntryPath)) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Entry, "Script entry file no longer exists.");
        diagnostic.EntryPath = utils::Utf16ToUtf8(entry.EntryPath);
        return false;
    }

    stagingRoot = MakeReloadSnapshotRoot(entry);
    if (stagingRoot.empty()) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Entry, "Failed to allocate script reload snapshot directory.");
        diagnostic.EntryPath = utils::Utf16ToUtf8(entry.EntryPath);
        return false;
    }
    if (utils::PathExistsW(stagingRoot) && !utils::DeleteDirectoryW(stagingRoot)) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Entry, "Failed to clear script reload snapshot directory.");
        diagnostic.EntryPath = utils::Utf16ToUtf8(stagingRoot);
        stagingRoot.clear();
        return false;
    }
    if (!utils::CreateFileTreeW(stagingRoot)) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Entry, "Failed to create script reload snapshot directory.");
        diagnostic.EntryPath = utils::Utf16ToUtf8(stagingRoot);
        stagingRoot.clear();
        return false;
    }

    if (entry.SourceKind == ScriptModEntrySourceKind::SingleFile) {
        const std::wstring stagedEntry = utils::CombinePathW(stagingRoot, utils::GetFileNameW(entry.EntryPath));
        if (!utils::CopyFileW(entry.EntryPath, stagedEntry)) {
            diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Entry, "Failed to copy script entry into reload snapshot.");
            diagnostic.EntryPath = utils::Utf16ToUtf8(entry.EntryPath);
            utils::DeleteDirectoryW(stagingRoot);
            stagingRoot.clear();
            return false;
        }

        const std::wstring resourceRootName = utils::GetFileNameW(entry.ResourceRootDirectory);
        const std::wstring stagedResourceRoot = resourceRootName.empty()
                                                    ? stagingRoot
                                                    : utils::CombinePathW(stagingRoot, resourceRootName);
        if (!entry.ResourceRootDirectory.empty() &&
            utils::DirectoryExistsW(entry.ResourceRootDirectory) &&
            !CopyScriptSourceSnapshotContentsW(entry.ResourceRootDirectory, stagedResourceRoot)) {
            diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Entry, "Failed to copy script resource directory into reload snapshot.");
            diagnostic.EntryPath = utils::Utf16ToUtf8(entry.ResourceRootDirectory);
            utils::DeleteDirectoryW(stagingRoot);
            stagingRoot.clear();
            return false;
        }

        candidate.SourceKind = ScriptModEntrySourceKind::SingleFile;
        candidate.SourcePath = entry.SourcePath;
        candidate.RootDirectory = stagedResourceRoot;
        candidate.ResourceRootDirectory = stagedResourceRoot;
        candidate.EntryPaths.push_back(stagedEntry);
        candidate.SyntheticId = entry.SyntheticId;
        return true;
    }

    if (entry.RootDirectory.empty() || !utils::DirectoryExistsW(entry.RootDirectory)) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Entry, "Script mod directory no longer exists.");
        diagnostic.EntryPath = utils::Utf16ToUtf8(entry.RootDirectory);
        utils::DeleteDirectoryW(stagingRoot);
        stagingRoot.clear();
        return false;
    }

    if (!CopyScriptSourceSnapshotContentsW(entry.RootDirectory, stagingRoot)) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Entry, "Failed to copy script mod directory into reload snapshot.");
        diagnostic.EntryPath = utils::Utf16ToUtf8(entry.RootDirectory);
        utils::DeleteDirectoryW(stagingRoot);
        stagingRoot.clear();
        return false;
    }

    candidate = MakeDirectoryScriptModCandidate(stagingRoot, entry.SourceKind, entry.SourcePath);
    candidate.SyntheticId = entry.SyntheticId;
    return true;
}

static ScriptModLoadCandidate MakeZipReloadCandidate(const ScriptModEntry &entry,
                                                     const std::wstring &stagingRoot) {
    std::vector<ScriptModLoadCandidate> packageCandidates;

    std::vector<std::wstring> rootEntries = FindScriptModEntryPaths(stagingRoot);
    if (!rootEntries.empty()) {
        ScriptModLoadCandidate rootCandidate =
            MakeDirectoryScriptModCandidate(stagingRoot, ScriptModEntrySourceKind::ZipPackage, entry.SourcePath);
        rootCandidate.EntryPaths = std::move(rootEntries);
        rootCandidate.SyntheticId = entry.SyntheticId;
        packageCandidates.push_back(std::move(rootCandidate));
    }

    std::vector<ScriptModLoadCandidate> nestedCandidates;
    FindScriptModCandidates(stagingRoot, nestedCandidates);
    for (auto &nestedCandidate : nestedCandidates) {
        if (nestedCandidate.SourceKind != ScriptModEntrySourceKind::Directory)
            continue;
        nestedCandidate.SourceKind = ScriptModEntrySourceKind::ZipPackage;
        nestedCandidate.SourcePath = entry.SourcePath;
        nestedCandidate.SyntheticId = entry.SyntheticId;
        packageCandidates.push_back(std::move(nestedCandidate));
    }

    if (packageCandidates.size() == 1 && packageCandidates.front().EntryPaths.size() == 1)
        return std::move(packageCandidates.front());

    ScriptModLoadCandidate aggregate =
        MakeDirectoryScriptModCandidate(stagingRoot, ScriptModEntrySourceKind::ZipPackage, entry.SourcePath);
    aggregate.EntryPaths.clear();
    aggregate.SyntheticId = entry.SyntheticId;
    for (const auto &packageCandidate : packageCandidates) {
        aggregate.EntryPaths.insert(aggregate.EntryPaths.end(),
                                    packageCandidate.EntryPaths.begin(),
                                    packageCandidate.EntryPaths.end());
    }
    return aggregate;
}

static bool PrepareZipReloadCandidate(const ScriptModEntry &entry,
                                      ScriptModLoadCandidate &candidate,
                                      std::wstring &stagingRoot,
                                      ScriptDiagnostic &diagnostic) {
    candidate = ScriptModLoadCandidate();
    stagingRoot.clear();
    if (entry.SourceKind != ScriptModEntrySourceKind::ZipPackage) {
        candidate = MakeReloadCandidate(entry);
        return true;
    }

    if (entry.SourcePath.empty() || entry.RootDirectory.empty()) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Entry, "Zip script mod reload is missing source or root path.");
        return false;
    }
    if (!utils::FileExistsW(entry.SourcePath)) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Entry, "Zip script package no longer exists.");
        diagnostic.EntryPath = utils::Utf16ToUtf8(entry.SourcePath);
        return false;
    }

    stagingRoot = MakeZipReloadStagingRoot(entry);
    if (stagingRoot.empty()) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Entry, "Failed to allocate script package reload staging directory.");
        diagnostic.EntryPath = utils::Utf16ToUtf8(entry.SourcePath);
        return false;
    }
    if (utils::PathExistsW(stagingRoot) && !utils::DeleteDirectoryW(stagingRoot)) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Entry, "Failed to clear script package reload staging directory.");
        diagnostic.EntryPath = utils::Utf16ToUtf8(stagingRoot);
        stagingRoot.clear();
        return false;
    }
    if (!utils::CreateFileTreeW(stagingRoot) || !utils::ExtractZipW(entry.SourcePath, stagingRoot)) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Entry, "Failed to extract script package for reload.");
        diagnostic.EntryPath = utils::Utf16ToUtf8(entry.SourcePath);
        if (!stagingRoot.empty())
            utils::DeleteDirectoryW(stagingRoot);
        stagingRoot.clear();
        return false;
    }

    candidate = MakeZipReloadCandidate(entry, stagingRoot);
    return true;
}

static bool CaptureReloadSourceSnapshot(ModContext *context,
                                        const ScriptModEntry &entry,
                                        ScriptModReloadSourceSnapshot &snapshot,
                                        ScriptLibrarySourceCache *librarySourceCache,
                                        ScriptDiagnostic &diagnostic) {
    snapshot.Reset();

    ScriptModLoadCandidate candidate;
    std::wstring stagedRoot;
    if (entry.SourceKind == ScriptModEntrySourceKind::ZipPackage) {
        if (!PrepareZipReloadCandidate(entry, candidate, stagedRoot, diagnostic))
            return false;
    } else {
        if (!PrepareFilesystemReloadCandidate(entry, candidate, stagedRoot, diagnostic))
            return false;
    }

    snapshot.CompileCandidate = std::move(candidate);
    snapshot.StagedRoot = utils::Utf16ToUtf8(stagedRoot);
    snapshot.OwnsStagedRoot = !snapshot.StagedRoot.empty();
    if (entry.SourceKind == ScriptModEntrySourceKind::ZipPackage) {
        snapshot.DiagnosticDisplayRootUtf8 = utils::Utf16ToUtf8(entry.SourcePath.empty()
                                                                    ? entry.RootDirectory
                                                                    : entry.SourcePath);
    } else {
        snapshot.DiagnosticDisplayRootUtf8 = utils::Utf16ToUtf8(entry.SourceKind == ScriptModEntrySourceKind::SingleFile
                                                                    ? utils::GetDirectoryW(entry.EntryPath)
                                                                    : entry.RootDirectory);
    }

    if (snapshot.CompileCandidate.EntryPaths.size() != 1) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Entry,
                                          "Reload requires exactly one *.mod.as entry file.");
        diagnostic.EntryPath = utils::Utf16ToUtf8(snapshot.CompileCandidate.RootDirectory.empty()
                                                      ? snapshot.CompileCandidate.SourcePath
                                                      : snapshot.CompileCandidate.RootDirectory);
        RewriteReloadSnapshotDiagnosticPaths(snapshot, diagnostic);
        return false;
    }

    snapshot.CompileEntry = MakeScriptModEntry(snapshot.CompileCandidate,
                                               snapshot.CompileCandidate.EntryPaths.front());
    snapshot.CompileEntryPathUtf8 = utils::Utf16ToUtf8(snapshot.CompileEntry.EntryPath);

    if (entry.SourceKind == ScriptModEntrySourceKind::ZipPackage) {
        snapshot.CommitEntry = snapshot.CompileEntry;
        snapshot.CommitEntry.ReloadStagingRoot = utils::Utf8ToUtf16(snapshot.StagedRoot);
    } else {
        snapshot.CommitEntry = MakeFilesystemCommitEntry(entry,
                                                         snapshot.CompileCandidate,
                                                         snapshot.CompileEntry);
    }
    snapshot.CommitEntryPathUtf8 = utils::Utf16ToUtf8(snapshot.CommitEntry.EntryPath);

    ScriptLibraryRegistry registry = MakeInstalledScriptLibraryRegistry(context, diagnostic);
    if (!diagnostic.Message.empty())
        return false;

    ScriptSourceSnapshot sourceSnapshot;
    ScriptSourceSnapshotBuilder snapshotBuilder(std::move(registry));
    snapshotBuilder.SetLibrarySourceCache(librarySourceCache);
    if (!snapshotBuilder.Build(snapshot.CompileEntry, sourceSnapshot, diagnostic)) {
        RewriteReloadSnapshotDiagnosticPaths(snapshot, diagnostic);
        return false;
    }
    snapshot.EntrySectionNameUtf8 = sourceSnapshot.EntrySectionName;
    snapshot.SourceSections = std::move(sourceSnapshot.Sections);
    snapshot.SourceLibraries = std::move(sourceSnapshot.Libraries);
    snapshot.SourceDependencies = std::move(sourceSnapshot.Dependencies);
    snapshot.SourceIncludeEdges = std::move(sourceSnapshot.IncludeEdges);

    return true;
}

ScriptReloadCandidateBuilder::ScriptReloadCandidateBuilder(ScriptMod &mod,
                                                           ScriptModReloadCandidate::State &state,
                                                           const ScriptModReloadOptions &options)
    : m_Mod(mod), m_State(state), m_Options(options) {
}

ScriptReloadCandidateBuilder::~ScriptReloadCandidateBuilder() {
    try {
        if (m_RuntimeOwned)
            DiscardPreparedCandidate();
    } catch (...) {
    }
}

bool ScriptReloadCandidateBuilder::FailWithDiagnostic(ScriptDiagnostic diagnostic,
                                                      Failure &failure,
                                                      bool rewriteSnapshotPaths) {
    if (rewriteSnapshotPaths)
        RewriteReloadSnapshotDiagnosticPaths(m_State.Snapshot, diagnostic);
    failure = Failure();
    failure.Diagnostic = diagnostic;
    failure.PublishDiagnostic = true;
    return false;
}

bool ScriptReloadCandidateBuilder::FailWithMessage(const std::string &message,
                                                   const ScriptDiagnostic &diagnostic,
                                                   const std::vector<ScriptModReloadDiagnosticField> &fields,
                                                   Failure &failure) {
    failure = Failure();
    failure.Diagnostic = diagnostic;
    failure.Fields = fields;
    failure.Message = message;
    failure.PublishDiagnostic = false;
    return false;
}

void ScriptReloadCandidateBuilder::ReleasePreparedHandles() {
    m_CandidateCallbacks.Release(nullptr);
}

static bool ValidateCandidateEntryType(CKContext *ckContext,
                                       ScriptModRuntime &runtime,
                                       const std::string &classNamespace,
                                       const std::string &className,
                                       ScriptDiagnostic &diagnostic) {
    asIScriptEngine *engine = runtime.BorrowEngine(ckContext);
    if (!engine) {
        diagnostic = MakeScriptDiagnostic(
            ScriptDiagnosticPhase::CreateObject,
            "AngelScript engine is unavailable while inspecting candidate entry class.");
        return false;
    }
    asIScriptModule *module = engine->GetModule(runtime.GetModuleName().c_str());
    if (!module) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::CreateObject,
                                          "Prepared candidate module is not loaded.");
        return false;
    }
    const std::string fullDecl =
        classNamespace.empty() ? className : (classNamespace + "::" + className);
    asITypeInfo *entryType = nullptr;
    const asUINT typeCount = module->GetObjectTypeCount();
    for (asUINT i = 0; i < typeCount; ++i) {
        asITypeInfo *candidate = module->GetObjectTypeByIndex(i);
        if (!candidate)
            continue;
        const char *ns = candidate->GetNamespace();
        const char *name = candidate->GetName();
        if (name && className == name && classNamespace == (ns ? ns : "")) {
            entryType = candidate;
            break;
        }
    }
    if (!entryType) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::CreateObject,
                                          "Script mod entry class was not found: " + fullDecl);
        return false;
    }
    const asQWORD flags = entryType->GetFlags();
    if ((flags & asOBJ_SCRIPT_OBJECT) == 0 || (flags & asOBJ_VALUE) != 0) {
        diagnostic = MakeScriptDiagnostic(
            ScriptDiagnosticPhase::CreateObject,
            "Script mod entry type must be a reference script class: " + fullDecl);
        return false;
    }
    bool hasDefaultFactory = false;
    const asUINT factoryCount = entryType->GetFactoryCount();
    for (asUINT i = 0; i < factoryCount; ++i) {
        asIScriptFunction *factory = entryType->GetFactoryByIndex(i);
        if (factory && factory->GetParamCount() == 0 && !factory->IsPrivate() &&
            !factory->IsProtected()) {
            hasDefaultFactory = true;
            break;
        }
    }
    if (!hasDefaultFactory) {
        diagnostic = MakeScriptDiagnostic(
            ScriptDiagnosticPhase::CreateObject,
            "Script mod entry class requires a public zero-argument constructor: " + fullDecl);
        return false;
    }
    return true;
}

void ScriptReloadCandidateBuilder::DiscardPreparedCandidate() {
    if (!m_CandidateCallbacks.Release(nullptr)) {
        m_Mod.Record(MakeScriptDiagnostic(ScriptDiagnosticPhase::Unload,
                                          "Prepared candidate callback handle release failed."));
    }
    if (m_RuntimeOwned) {
        bool retryable = false;
        if (!m_Mod.ReleaseRuntimeOnly(m_State.CandidateRuntime, &retryable)) {
            m_Mod.RetainPendingReleaseRuntime(std::move(m_State.CandidateRuntime));
            const std::string reason =
                m_Mod.m_State.GetLastDiagnosticText().empty()
                    ? std::string("Failed to release prepared AngelScript candidate runtime.")
                    : m_Mod.m_State.GetLastDiagnosticText();
            m_Mod.EnterPartiallyReleased(reason, retryable);
        }
        m_RuntimeOwned = false;
    }
}

void ScriptReloadCandidateBuilder::KeepPreparedRuntime() {
    ReleasePreparedHandles();
    m_RuntimeOwned = false;
}

bool ScriptReloadCandidateBuilder::Build(ScriptModReloadResult &result, Failure &failure) {
    failure = Failure();

    ScriptDiagnostic diagnostic;
    if (!CaptureReloadSourceSnapshot(m_Mod.m_Context,
                                     m_Mod.m_Entry,
                                     m_State.Snapshot,
                                     m_Options.LibrarySourceCache,
                                     diagnostic))
        return FailWithDiagnostic(diagnostic, failure, false);
    result.SourcePath = m_State.Snapshot.CommitEntryPathUtf8;

    m_State.CandidateRuntime = ScriptModRuntime(MakeReloadModuleName(m_Mod.m_Runtime));
    m_RuntimeOwned = true;
    if (!m_State.CandidateRuntime.LoadModuleFromSections(m_Mod.m_Context ? m_Mod.m_Context->GetCKContext() : nullptr,
                                                         m_State.Snapshot.SourceSections,
                                                         m_State.Snapshot.EntrySectionNameUtf8,
                                                         diagnostic)) {
        return FailWithDiagnostic(diagnostic, failure);
    }

    ScriptModDefinitionBuilder builder;
    if (!builder.Build(m_Mod.m_Context ? m_Mod.m_Context->GetCKContext() : nullptr,
                       m_State.Snapshot.CommitEntry,
                       m_State.CandidateRuntime,
                       m_State.CandidateDefinition,
                       diagnostic)) {
        return FailWithDiagnostic(diagnostic, failure);
    }
    m_State.CandidateDefinition.SourceLibraries = m_State.Snapshot.SourceLibraries;
    m_State.CandidateDefinition.SourceDependencies = m_State.Snapshot.SourceDependencies;
    m_State.CandidateDefinition.SourceIncludeEdges = m_State.Snapshot.SourceIncludeEdges;

    m_State.CandidateRuntime.SetOwner(&m_Mod);
    CKContext *ckContext = m_Mod.m_Context ? m_Mod.m_Context->GetCKContext() : nullptr;
    if (!ValidateCandidateEntryType(ckContext,
                                    m_State.CandidateRuntime,
                                    m_State.CandidateDefinition.ClassNamespace,
                                    m_State.CandidateDefinition.ClassName,
                                    diagnostic)) {
        return FailWithDiagnostic(diagnostic, failure);
    }

    m_CandidateCallbacks.Bind(ckContext,
                              m_State.CandidateRuntime,
                              m_Mod.m_ContextView);

    const std::string entryTypeName =
        m_State.CandidateDefinition.ClassNamespace.empty()
            ? m_State.CandidateDefinition.ClassName
            : (m_State.CandidateDefinition.ClassNamespace + "::" +
               m_State.CandidateDefinition.ClassName);
    std::string entryGuiError;
    if (!m_CandidateCallbacks.ValidateEntryGUI(entryTypeName, entryGuiError)) {
        const ScriptDiagnostic entryGuiFailure =
            MakeScriptDiagnostic(ScriptDiagnosticPhase::MethodLookup, entryGuiError);
        return FailWithDiagnostic(entryGuiFailure, failure);
    }

    std::string validationDiagnostic;
    std::vector<ScriptModReloadDiagnosticField> validationFields;
    if (!m_Mod.ValidateReloadDefinition(m_State.CandidateDefinition,
                                        m_Options,
                                        validationDiagnostic,
                                        &validationFields)) {
        const ScriptDiagnostic validationFailure = MakeScriptDiagnostic(ScriptDiagnosticPhase::Metadata,
                                                                       validationDiagnostic);
        return FailWithMessage(validationDiagnostic, validationFailure, validationFields, failure);
    }

    return true;
}

} // namespace BML
