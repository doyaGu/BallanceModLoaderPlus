#include "BML/Abi.h"
#include "Api/HandleSequence.h"
#include "Api/EventApi.h"
#include "Loader/ModLoader.h"
#include "Loader/ModContext.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <queue>
#include <stdexcept>
#include <system_error>
#include <unordered_set>

#if BML_RUNTIME_SDL
#include <SDL3/SDL_stdinc.h>
#else
#include <cstring>
#endif
#include "Platform/Module.h"
#include "Platform/ModAbi.h"

#include "Timer/TimerScheduler.h"
#include "Logging/Logger.h"
#include "UI/Overlay.h"
#include "Loader/ModDefinitionValidation.h"
#include "PathUtils.h"
#include "StringUtils.h"
#if BML_ENABLE_ANGELSCRIPT
#include "AngelScript/ScriptDevToolsService.h"
#include "AngelScript/ScriptMod.h"
#include "AngelScript/ScriptModEntryScanner.h"
#include "AngelScript/ScriptModHotReloadService.h"
#include "AngelScript/ScriptModLoader.h"
#include "AngelScript/ScriptModRuntime.h"
#include "AngelScript/ScriptReloadStagingCleanup.h"
#endif

using namespace BML;

namespace {
    constexpr wchar_t PACKAGES_DIRECTORY_NAME[] = L"Packages";

    void *ModuleFromAddress(const void *address) {
        return const_cast<void *>(BML::Platform::ModuleFromAddress(address));
    }
    std::wstring ModuleDirectory(const void *module) {
        return utils::GetParentDirectoryW(utils::Utf8ToUtf16(BML::Platform::ModulePath(module)));
    }

    std::wstring ModuleDirectoryFromAddress(const void *address) {
        return ModuleDirectory(ModuleFromAddress(address));
    }

    std::wstring BuildZipExtractionDirectory(const std::wstring &tempDirectory,
                                             const std::wstring &archivePath,
                                             std::size_t &nextPackage) {
        if (tempDirectory.empty() || archivePath.empty())
            return {};

        std::wstring archiveName = utils::GetFileNameW(archivePath);
        const size_t extension = archiveName.find_last_of(L'.');
        if (extension != std::wstring::npos && extension != 0)
            archiveName.resize(extension);

        if (archiveName.empty())
            return {};

        const std::wstring packages = utils::CombinePathW(tempDirectory, PACKAGES_DIRECTORY_NAME);
        for (;;) {
            const std::wstring slot = utils::CombinePathW(packages, std::to_wstring(++nextPackage));
            if (!utils::PathExistsW(slot))
                return utils::CombinePathW(slot, archiveName);
        }
    }

}

ModLoader::ModLoader(ModContext &context) : m_Context(context) {
#if BML_ENABLE_ANGELSCRIPT
    m_ScriptDevTools = std::make_unique<BML::ScriptDevToolsService>(&m_Context);
    m_ScriptHotReload = std::make_unique<BML::ScriptModHotReloadService>(&m_Context, *m_ScriptDevTools);
    m_ScriptDevTools->SetHotReload(*m_ScriptHotReload);
#endif
}

ModLoader::~ModLoader() {
    (void) Stop();
}

bool ModLoader::Start() {
    if (AreModsInited())
        return true;
    if (!m_Context.IsInited() || !m_Context.IsMainThread())
        return false;
    if (!m_Mods.empty()) {
        if (m_Context.GetLogger())
            m_Context.GetLogger()->Error("ModLoader cannot start while registrations from an earlier run remain.");
        return false;
    }

    m_ShuttingDown = false;
    m_PendingConfigFlushed = false;

    if ((!AreModsLoaded() && !LoadMods()) || !InitMods()) {
        (void) Stop();
        return false;
    }
    return true;
}

bool ModLoader::Stop() {
    if (!m_Context.IsMainThread()) {
        if (m_Context.GetLogger())
            m_Context.GetLogger()->Error("ModLoader::Stop must run on the game thread.");
        return false;
    }
    if (m_CallFrame.IsCallActiveOnCurrentThread()) {
        if (m_Context.GetLogger())
            m_Context.GetLogger()->Error("ModLoader::Stop cannot unload Mods from a Mod callback.");
        return false;
    }
    if (m_Context.IsCommandInvocationActiveOnCurrentThread()) {
        if (m_Context.GetLogger())
            m_Context.GetLogger()->Error("ModLoader::Stop cannot unload Mods from an active command.");
        return false;
    }
    if (Overlay::IsImGuiRenderingInFlight()) {
        if (m_Context.GetLogger())
            m_Context.GetLogger()->Error("ModLoader::Stop deferred while overlay rendering is in flight.");
        return false;
    }

    try {
        if (!Overlay::ImGuiDiscardDrawData()) {
            if (m_Context.GetLogger())
                m_Context.GetLogger()->Error("ModLoader::Stop deferred because overlay draw data is still in use.");
            return false;
        }
        if (!m_ModsInited && !m_ShuttingDown && (m_ModsLoaded || !m_Mods.empty())) {
            RollbackModActivation();
        }
        ShutdownMods();
        m_ShuttingDown = true;
        UnloadMods(false);
    } catch (const std::exception &e) {
        if (m_Context.GetLogger())
            m_Context.GetLogger()->Error("ModLoader::Stop failed: %s", e.what());
        return false;
    } catch (...) {
        if (m_Context.GetLogger())
            m_Context.GetLogger()->Error("ModLoader::Stop failed with an unknown exception.");
        return false;
    }
    return !m_ModsLoaded && !m_ModsInited && m_Mods.empty();
}

void ModLoader::Abandon() noexcept {
    m_ShuttingDown = true;
    m_Resources.AbandonAll();
#if BML_ENABLE_ANGELSCRIPT
    try {
        if (m_ScriptHotReload)
            m_ScriptHotReload->Stop();
    } catch (...) {
    }
#endif
}

void ModLoader::LogCallbackFailure(ModRecord *mod, const char *reason) const {
    if (!m_Context.GetLogger())
        return;
    if (reason)
        m_Context.GetLogger()->Error("Exception in mod %s callback: %s", mod->GetID(), reason);
    else
        m_Context.GetLogger()->Error("Unknown exception in mod %s callback", mod->GetID());
}

void ModLoader::LogImGuiRecovery(ModRecord *mod) const {
    if (m_Context.GetLogger())
        m_Context.GetLogger()->Warn("Recovered unbalanced ImGui state after mod %s callback", mod->GetID());
}

void ModLoader::LogMessage(const char *message) const {
    if (m_Context.GetLogger())
        m_Context.GetLogger()->Info("On Message %s", message);
}

NativeMod *ModLoader::FindNativeMod(const ModRecord *mod) const {
    const auto it = m_CNativeMods.find(const_cast<ModRecord *>(mod));
    return it == m_CNativeMods.end() ? nullptr : it->second.get();
}

BML_ModContextHandle ModLoader::IssueModContext(ModRecord *mod,
                                                BML::OwnerAdmission initialAdmission) {
    if (!mod)
        throw std::invalid_argument("Cannot issue capability handle for null Mod");
    const std::string ownerId = mod->GetID() ? mod->GetID() : "";
    std::shared_ptr<void> dll;
    std::uint64_t generation = 0;
    {
        std::shared_lock<std::shared_mutex> lock(m_ModRegistryMutex);
        const auto genIt = m_ModGenerations.find(mod);
        generation = genIt == m_ModGenerations.end() ? 0 : genIt->second;
        if (!mod->Script && !ownerId.empty())
            dll = m_NativeModRegistry.FindDllForMod(ownerId);
    }
    const auto kind = mod->Script ? BML::OwnerKind::Script : BML::OwnerKind::Native;
    BML_ModContextHandle handle = 0;
    const int status =
        m_Resources.IssueOwner(ownerId, mod, dll.get(), generation, kind, handle, initialAdmission);
    if (status != BML_OK || !handle)
        throw std::overflow_error("Mod context handles exhausted");
    return handle;
}

bool ModLoader::PublishModContext(BML_ModContextHandle context) noexcept {
    return m_Resources.PublishOwner(context);
}

bool ModLoader::RetireModContext(BML_ModContextHandle context) noexcept {
    if (!context)
        return true;
    m_Resources.FreezeOwner(context);
    (void)m_Resources.PumpFinalReleases();
    return m_Resources.TryRetireOwner(context) == BML_OK;
}

ModRecord *ModLoader::ResolveModContext(BML_ModContextHandle context) const {
    return m_Resources.FindActiveMod(context);
}

ModRecord *ModLoader::ResolveModHandle(BML_ModHandle handle) const {
    std::shared_lock lock(m_ModRegistryMutex);
    for (const auto &entry : m_ModGenerations)
        if (entry.second == handle)
            return const_cast<ModRecord *>(entry.first);
    return nullptr;
}

std::vector<ModDependency> ModLoader::ReadDependencies(const ModRecord *mod) const {
    std::lock_guard<std::mutex> lock(m_StateMutex);
    const auto it = m_ModDependencies.find(const_cast<ModRecord *>(mod));
    return it == m_ModDependencies.end() ? std::vector<ModDependency>{} : it->second;
}

std::optional<ModDependency> ModLoader::ReadDependency(const ModRecord *mod, int index) const {
    if (!mod || index < 0)
        return std::nullopt;
    std::lock_guard<std::mutex> lock(m_StateMutex);
    const auto it = m_ModDependencies.find(const_cast<ModRecord *>(mod));
    if (it == m_ModDependencies.end() || static_cast<std::size_t>(index) >= it->second.size())
        return std::nullopt;
    return it->second[static_cast<std::size_t>(index)];
}

std::string ModLoader::InvokedOwnerId() const {
    ModRecord *owner = ModInvocation::Current(this);
#if BML_ENABLE_ANGELSCRIPT
    if (!owner)
        if (auto *script = BML::ScriptModRuntime::GetCurrentScriptMod())
            owner = &script->Registration();
#endif
    return owner ? owner->GetID() : "BML";
}

bool ModLoader::CanDispatchOwner(const ModRecord *mod) const {
    if (!mod)
        return false;
    if (auto *native = FindNativeMod(mod))
        return native->IsLoading() || native->IsLoaded();
#if BML_ENABLE_ANGELSCRIPT
    if (auto *script = mod->Script) {
        return script->IsLoaded() && !script->IsFailed() && !script->IsPartiallyReleased() &&
               !script->IsDispatchDisabled() && !script->IsReloading() && !script->IsStaging();
    }
#endif
    return !m_ShuttingDown.load(std::memory_order_acquire);
}

bool ModLoader::AcceptsOwnerWork(const ModRecord *mod) const {
    if (!mod || m_ShuttingDown.load(std::memory_order_acquire))
        return false;
    if (auto *native = FindNativeMod(mod))
        return native->IsLoading() || native->IsLoaded();
#if BML_ENABLE_ANGELSCRIPT
    if (auto *script = mod->Script) {
        if (!script->IsLoaded() || script->IsFailed() || script->IsPartiallyReleased() ||
            script->IsDispatchDisabled()) {
            return false;
        }
        const auto phase = script->GetReloadPhase();
        if (phase == BML::ScriptModReloadPhase::Unload ||
            phase == BML::ScriptModReloadPhase::Cleanup ||
            phase == BML::ScriptModReloadPhase::SaveState ||
            phase == BML::ScriptModReloadPhase::MigrateState ||
            phase == BML::ScriptModReloadPhase::RestoreState) {
            return false;
        }
        return !script->IsReloading() || script->IsStaging() || script->IsInLoadCallback();
    }
#endif
    return true;
}

void ModLoader::FailOwner(ModRecord *mod, int code, const char *operation) {
    m_Context.StopModWork(mod);
    if (auto *native = FindNativeMod(mod))
        native->Fail(code < 0 ? code : BML_ERROR_FAIL, operation);
#if BML_ENABLE_ANGELSCRIPT
    else if (auto *script = mod->Script)
        script->SetLoadFailure(std::string(operation) + " returned " + std::to_string(code));
#endif
}

bool ModLoader::CanUseProvider(const ModRecord *consumer, const ModRecord *provider) const {
    if (!consumer || !provider || !CanDispatchOwner(provider))
        return false;
    if (consumer == provider)
        return true;
    const auto id = provider->GetID();
    std::lock_guard<std::mutex> lock(m_StateMutex);
    auto it = m_ModDependencies.find(const_cast<ModRecord *>(consumer));
    if (it == m_ModDependencies.end())
        return false;
    for (const auto &d : it->second)
        if (d.Id == id) {
            const char *text = provider->GetVersion();
            const auto version = text ? BML::ModVersion::Parse(text) : std::nullopt;
            return version && BML::MeetsModVersion(*version, d.MinVersion);
        }
    return false;
}

bool ModLoader::HasLiveDependents(const ModRecord *provider) const {
    if (!provider || !provider->GetID())
        return false;
    const std::string id = provider->GetID();
    for (const auto &entry : m_CNativeMods) {
        if (entry.first == provider)
            continue;
        if (!entry.second->HasInstance() &&
            !m_Resources.HasActiveLeasesById(entry.second->GetID()))
            continue;
        for (const auto &dep : entry.second->Dependencies())
            if (id == dep.Id)
                return true;
    }
    for (ModRecord *candidate : m_Mods) {
        if (!candidate || candidate == provider)
            continue;
        if (FindNativeMod(candidate))
            continue;
        bool live = false;
#if BML_ENABLE_ANGELSCRIPT
        if (auto *script = candidate->Script) {
            live = script->IsLoaded() || script->IsPartiallyReleased() ||
                   script->GetActiveScriptCallCount() > 0;
        }
#endif
        const char *candidateId = candidate->GetID();
        if (!live && candidateId && candidateId[0] != '\0')
            live = m_Resources.HasActiveLeasesById(candidateId);
        if (!live &&
            std::find(m_ActiveMods.begin(), m_ActiveMods.end(), candidate) != m_ActiveMods.end())
            live = true;
        if (!live)
            continue;
        for (const auto &d : ReadDependencies(candidate))
            if (d.Id == id)
                return true;
    }
    return false;
}

void ModLoader::ProcessFailedNativeMods() {
    if (!m_Context.IsMainThread() || IsModInvocationActiveOnCurrentThread() ||
        m_Context.IsCommandInvocationActiveOnCurrentThread() ||
        Overlay::IsImGuiRenderingInFlight())
        return;
    bool pending = false;
    for (const auto &entry : m_CNativeMods)
        if (entry.second->NeedsFailureCleanup()) {
            pending = true;
            break;
        }
    if (!pending)
        return;

    // Process in reverse registration/dependency order so failed consumers
    // retire before their providers.
    std::vector<ModRecord *> order;
    {
        std::shared_lock<std::shared_mutex> lock(m_ModRegistryMutex);
        order = m_Mods;
    }
    for (auto rit = order.rbegin(); rit != order.rend(); ++rit) {
        NativeMod *nativePtr = FindNativeMod(*rit);
        if (!nativePtr)
            continue;
        auto &native = *nativePtr;
        if (HasLiveDependents(&native.Registration()) || !native.NeedsFailureCleanup())
            continue;
        m_Context.StopModWork(&native.Registration());
        if (native.Context())
            m_Resources.FreezeOwner(native.Context());
        if (!Overlay::ImGuiDiscardDrawDataForOwner(native.GetID()))
            continue;
        (void)m_Resources.PumpFinalReleases();
        if (m_Resources.HasActiveLeasesById(native.GetID()))
            continue;
        if (!native.BeginFailureCleanup())
            continue;
        int unloadStatus = BML_OK;
        {
            ModInvocation invocation(this, &native.Registration());
            unloadStatus = native.Unload();
        }
        if (unloadStatus == BML_ERROR_BUSY && m_Resources.PumpFinalReleases() > 0) {
            ModInvocation invocation(this, &native.Registration());
            unloadStatus = native.Unload();
        }
        if (unloadStatus != BML_OK) {
            if (unloadStatus == BML_ERROR_BUSY)
                native.ResetFailureCleanupAttempt();
            continue;
        }
        if (!m_Context.PrepareModUnload(native.GetID()) ||
            (m_Resources.PumpFinalReleases(),
             m_Resources.TryRetireMod(&native.Registration()) != BML_OK)) {
            native.ResetFailureCleanupAttempt();
            continue;
        }
        if (::Config *config = m_Context.GetConfig(&native.Registration());
            config && !m_Context.RemoveConfig(config)) {
            native.ResetFailureCleanupAttempt();
            continue;
        }
        m_Context.GetConfigApi().CleanupOwner(native.Registration());
        native.Destroy();
        m_ActiveMods.erase(
            std::remove(m_ActiveMods.begin(), m_ActiveMods.end(), &native.Registration()),
            m_ActiveMods.end());
        RemoveDispatchableOwner(&native.Registration());
    }
}

std::shared_ptr<const std::vector<ModRecord *>> ModLoader::SnapshotDispatchableOwners() const {
    std::lock_guard<std::mutex> lock(m_StateMutex);
    return m_DispatchableOwners;
}

void ModLoader::AddDispatchableOwner(ModRecord *mod) {
    if (!mod)
        return;
    std::lock_guard<std::mutex> lock(m_StateMutex);
    auto next = m_DispatchableOwners ? std::make_shared<std::vector<ModRecord *>>(*m_DispatchableOwners)
                                     : std::make_shared<std::vector<ModRecord *>>();
    if (std::find(next->begin(), next->end(), mod) == next->end())
        next->push_back(mod);
    m_DispatchableOwners = std::move(next);
}

void ModLoader::RemoveDispatchableOwner(ModRecord *mod) {
    if (!mod)
        return;
    std::lock_guard<std::mutex> lock(m_StateMutex);
    if (!m_DispatchableOwners)
        return;
    auto next = std::make_shared<std::vector<ModRecord *>>(*m_DispatchableOwners);
    next->erase(std::remove(next->begin(), next->end(), mod), next->end());
    m_DispatchableOwners = std::move(next);
}

std::wstring ModLoader::GetModRootDirectory(const char *modId) const {
    if (!modId || !*modId)
        return {};

    std::shared_lock<std::shared_mutex> lock(m_ModRegistryMutex);
    ModRecord *mod = FindModLocked(modId);
    if (!mod)
        return {};

    const std::shared_ptr<void> nativeDll = m_NativeModRegistry.FindDllForMod(modId);
    if (nativeDll)
        return ModuleDirectory(nativeDll.get());

#if BML_ENABLE_ANGELSCRIPT
    for (const auto &scriptMod : m_ScriptMods) {
        if (&scriptMod->Registration() == mod)
            return scriptMod->GetEntry().RootDirectory;
    }
#endif

    return {};
}

#if BML_ENABLE_ANGELSCRIPT
void ModLoader::ProcessScriptState() {
    ProcessScriptModFailureCleanup();
    if (m_ScriptDevTools)
        m_ScriptDevTools->ProcessActions();
    if (m_ScriptHotReload)
        m_ScriptHotReload->Process();
    ProcessScriptModQueuedCallbacks();
}
#endif


bool ModLoader::LoadMods() {
    if (!m_Context.IsInited() || AreModsLoaded())
        return false;

    std::unordered_set<std::string> modSet;
    try {
        for (auto *mod : m_Mods) {
            const char *id = mod->GetID();
            modSet.emplace(id);
        }

        const char *loaderDir = m_Context.GetDirectoryUtf8(BML_DIR_LOADER);
        std::wstring path = loaderDir && *loaderDir
            ? utils::Utf8ToUtf16(utils::CombinePathUtf8(loaderDir, "Mods"))
            : std::wstring();
        if (utils::DirectoryExistsW(path)) {
#if BML_ENABLE_ANGELSCRIPT
            CleanupStaleScriptReloadArtifacts(path, m_Context.GetLogger());
#endif
            std::vector<std::wstring> modPaths;
            ModPackageDirectories packages;
            std::size_t nextPackage = 0;
            ExploreMods(path, modPaths, packages, nextPackage);

            for (auto &modPath : modPaths) {
                ModRecord *mod = LoadMod(modPath);
                if (mod) {
                    const char *id = mod->GetID();
                    if (modSet.find(id) != modSet.end()) {
                        m_Context.GetLogger()->Warn("Duplicate Mod: %s", id);
                        UnregisterMod(mod);
                        continue;
                    }
                    modSet.emplace(id);

                    m_Context.SetModDataPath(mod, utils::Utf16ToUtf8(utils::GetParentDirectoryW(modPath)));
                }
            }

#if BML_ENABLE_ANGELSCRIPT
            std::vector<BML::ScriptModLoadCandidate> scriptModCandidates;
            if (m_Context.AreAngelScriptBindingsRegistered()) {
                ExploreScriptMods(path, scriptModCandidates, packages);
                for (auto &scriptCandidate : scriptModCandidates) {
                    ModRecord *mod = LoadScriptMod(scriptCandidate);
                    if (mod) {
                        const char *id = mod->GetID();
                        if (modSet.find(id) != modSet.end()) {
                            m_Context.GetLogger()->Warn("Duplicate Mod: %s", id);
                            UnregisterMod(mod);
                            continue;
                        }
                        modSet.emplace(id);

                        m_Context.SetModDataPath(mod, utils::Utf16ToUtf8(
                            scriptCandidate.ResourceRootDirectory.empty()
                                ? scriptCandidate.RootDirectory
                                : scriptCandidate.ResourceRootDirectory));
                    }
                }
            }
#endif

            if (modPaths.empty()
#if BML_ENABLE_ANGELSCRIPT
                && scriptModCandidates.empty()
#endif
            ) {
                m_Context.GetLogger()->Info("No mod is found.");
            }
        }

        m_ModsLoaded = true;
        return true;
    } catch (const std::exception &e) {
        m_Context.GetLogger()->Error("Exception during mod loading: %s", e.what());
    } catch (...) {
        m_Context.GetLogger()->Error("Unknown exception during mod loading.");
    }
    return false;
}

void ModLoader::UnloadMods(bool runShutdown) {
    if (!m_Context.IsInited() && m_Mods.empty())
        return;
    if (!m_Context.IsMainThread()) {
        if (m_Context.GetLogger())
            m_Context.GetLogger()->Error("UnloadMods must run on the game thread.");
        return;
    }

#if BML_ENABLE_ANGELSCRIPT
    if (m_ScriptHotReload)
        m_ScriptHotReload->Stop();
#endif

    if (runShutdown && AreModsInited())
        ShutdownMods();

    std::vector<std::pair<std::string, ModRecord *>> entries(m_Mods.size());
    {
        std::shared_lock<std::shared_mutex> lock(m_ModRegistryMutex);
        for (const auto &entry : m_ModIndex) {
            if (entry.second < entries.size())
                entries[entry.second] = {entry.first, m_Mods[entry.second]};
        }
    }

    for (auto rit = entries.rbegin(); rit != entries.rend(); ++rit) {
        if (rit->first.empty() || !rit->second)
            continue;
        if (std::find(m_ActiveMods.begin(), m_ActiveMods.end(), rit->second) != m_ActiveMods.end())
            continue;
        UnloadMod(rit->first);
    }

    if (!m_Mods.empty()) {
        if (m_Context.GetLogger())
            m_Context.GetLogger()->Error(
                "ModLoader stopped with %zu registered Mod(s); their code remains loaded for a safe retry.",
                m_Mods.size());
        return;
    }

#if BML_ENABLE_ANGELSCRIPT
    m_ScriptMods.clear();
#endif

    {
        std::lock_guard<std::mutex> lock(m_StateMutex);
        m_ModDependencies.clear();
    }

    m_ModsLoaded = false;
    m_PendingConfigFlushed = false;
}

bool ModLoader::InitMods() {
    if (!m_Context.IsInited() || !AreModsLoaded() || AreModsInited())
        return false;

    m_ShuttingDown = false;
    m_PendingConfigFlushed = false;
    m_ActiveMods.clear();
    try {
        m_ActiveMods.reserve(m_Mods.size());
    } catch (...) {
        if (m_Context.GetLogger())
            m_Context.GetLogger()->Error("Cannot initialize Mods: failed to prepare activation state.");
        return false;
    }

    const char *activatingModId = nullptr;
    try {
        if (!ResolveDependencies())
            return false;

        for (ModRecord *mod : m_Mods) {
            activatingModId = mod->GetID();
            m_Context.GetLogger()->Info("Loading Mod %s[%s] v%s by %s",
                           activatingModId, mod->GetName(), mod->GetVersion(), mod->GetAuthor());

            std::string dependencyDiagnostic;
            if (EvaluateActivationDependencies(mod, &dependencyDiagnostic) == 0) {
                m_Context.GetLogger()->Error("Cannot initialize Mod %s: %s",
                                activatingModId,
                                dependencyDiagnostic.empty()
                                    ? "dependencies are not satisfied."
                                    : dependencyDiagnostic.c_str());
                activatingModId = nullptr;
                continue; // Skip this mod but continue loading others
            }

            // Preserve the behavior that lets a mod receive events
            // which it triggers from its own OnLoad implementation.
            FillCallbackMap(mod);
            AddDispatchableOwner(mod);
            {
                ModInvocation invocation(this, mod);
                if (auto *native = FindNativeMod(mod)) {
                    const int created = native->Create(IssueModContext(mod));
                    if (created != BML_OK || native->Load() != BML_OK) {
                        RemoveDispatchableOwner(mod);
                        if (const BML_ModContextHandle handle = native->Context())
                            m_Resources.FreezeOwner(handle);
                        (void)m_Context.GetEventApi().CleanupOwner(mod);
                        m_Context.GetLogger()->Error("Cannot activate Mod %s: %s", activatingModId,
                                                     native->Diagnostic().c_str());
                        continue;
                    }
                } else {
                    mod->Notify<ModEvent::OnLoad>();
#if BML_ENABLE_ANGELSCRIPT
                    if (mod->Script && (mod->Script->IsFailed() || !mod->Script->IsLoaded())) {
                        RemoveDispatchableOwner(mod);
                        (void)m_Context.GetEventApi().CleanupOwner(mod);
                    }
#endif
                }
            }
            // Capacity was reserved before activation, so recording success
            // cannot fail after a mod has completed OnLoad.
            m_ActiveMods.push_back(mod);
            activatingModId = nullptr;
        }

#if BML_ENABLE_ANGELSCRIPT
        int scriptLoadedCount = 0;
        int scriptFailedCount = 0;
        BML::ScriptMod *firstFailedScript = nullptr;
        for (ModRecord *mod : m_Mods) {
            auto *scriptMod = mod->Script;
            if (!scriptMod)
                continue;
            if (scriptMod->IsFailed()) {
                ++scriptFailedCount;
                if (!firstFailedScript)
                    firstFailedScript = scriptMod;
            } else if (scriptMod->IsLoaded()) {
                ++scriptLoadedCount;
            }
        }
        if (scriptLoadedCount > 0 || scriptFailedCount > 0) {
            m_Context.GetLogger()->Info("BML script mod summary: loaded=%d failed=%d",
                           scriptLoadedCount,
                           scriptFailedCount);
            if (firstFailedScript) {
                m_Context.GetLogger()->Warn("First failed script mod %s: %s",
                               firstFailedScript->GetID(),
                               firstFailedScript->GetLastDiagnostic().c_str());
                std::string message = "[script] load failed: ";
                message += firstFailedScript->GetID();
                message += "; script diag ";
                message += firstFailedScript->GetID();
                m_Context.SendIngameMessage(message.c_str());
            }
        }
#endif

        if (!Overlay::IsImGuiFrameActive())
            ProcessFailedNativeMods();
        m_Context.FlushConfigChanges(true);

        m_Context.OnLoadGame();

#if BML_ENABLE_ANGELSCRIPT
        if (m_ScriptHotReload)
            m_ScriptHotReload->Start();
#endif

        m_ModsInited = true;
        return true;
    } catch (const std::exception &e) {
        if (m_Context.GetLogger()) {
            if (activatingModId)
                m_Context.GetLogger()->Error("Cannot initialize Mod %s: activation raised an exception: %s",
                                activatingModId, e.what());
            else
                m_Context.GetLogger()->Error("Cannot complete Mod initialization: %s", e.what());
        }
    } catch (...) {
        if (m_Context.GetLogger()) {
            if (activatingModId)
                m_Context.GetLogger()->Error("Cannot initialize Mod %s: activation raised an unknown exception.",
                                activatingModId);
            else
                m_Context.GetLogger()->Error("Cannot complete Mod initialization: unknown exception.");
        }
    }

    RollbackModActivation();
    return false;
}

void ModLoader::ShutdownMods() {
    if ((!m_Context.IsInited() && m_ActiveMods.empty()) ||
        (!AreModsInited() && m_ActiveMods.empty()))
        return;
    if (!m_Context.IsMainThread()) {
        if (m_Context.GetLogger())
            m_Context.GetLogger()->Error("ShutdownMods must run on the game thread.");
        return;
    }

    m_ShuttingDown = true;

#if BML_ENABLE_ANGELSCRIPT
    if (m_ScriptHotReload)
        m_ScriptHotReload->Stop();
#endif

    DeactivateActiveMods(true);

    if (m_ActiveMods.empty())
        m_ModsInited = false;
}

void ModLoader::DeactivateActiveMods(bool dispatchPendingNotifications) {
    // A normal shutdown still owes Mods notifications queued by the last frame.
    // Deliver them at most once before the first OnUnload so teardown remains the final
    // callback and retries never re-dispatch notifications after teardown starts.
    // Activation rollback suppresses callbacks from incomplete OnLoad implementations
    // and only persists their final values below.
    m_Context.SnapshotConfigMetadata();
    if (dispatchPendingNotifications && !m_PendingConfigFlushed) {
        m_PendingConfigFlushed = true;
        m_Context.FlushConfigChanges();
    }

    const auto active = m_ActiveMods;
    std::vector<ModRecord *> completedNonNative;
    m_UnloadedMods.reserve(m_Mods.size());
    for (auto rit = active.rbegin(); rit != active.rend(); ++rit) {
        ModRecord *mod = *rit;
        if (!GetModGeneration(mod))
            continue;
        if (FindNativeMod(mod)) {
            // Freeze normal work and wait for active leases to drain before OnUnload,
            // then finish cleanup and Destroy while providers remain active.
            (void)UnregisterMod(mod);
            continue;
        }
        bool readyForCleanup = true;
        try {
            if (HasLiveDependents(mod))
                continue;
            const char *ownerId = mod ? mod->GetID() : nullptr;
            m_Context.StopModWork(mod);
            (void)m_Resources.PumpFinalReleases();
            if (ownerId && ownerId[0] != '\0' && m_Resources.HasActiveLeasesById(ownerId))
                continue;
            if (std::find(m_UnloadedMods.begin(), m_UnloadedMods.end(), mod) ==
                m_UnloadedMods.end()) {
                ModInvocation invocation(this, mod);
                mod->Notify<ModEvent::OnUnload>();
                m_UnloadedMods.push_back(mod);
            }
#if BML_ENABLE_ANGELSCRIPT
            if (auto *script = mod->Script) {
                if (script->IsPartiallyReleased())
                    (void)script->TryRetryPartialReleaseCleanup();
                if (script->IsPartiallyReleased() || script->GetActiveScriptCallCount() > 0)
                    readyForCleanup = false;
            }
#endif
        } catch (const std::exception &e) {
            if (m_Context.GetLogger())
                m_Context.GetLogger()->Error("Exception in a Mod unload callback: %s", e.what());
        } catch (...) {
            if (m_Context.GetLogger())
                m_Context.GetLogger()->Error("Unknown exception in a Mod unload callback.");
        }
        if (!readyForCleanup)
            continue;
        // Flush any config changes made during OnUnload before UnregisterMod detaches config,
        // then unregister this consumer immediately so its providers see zero live dependents
        // on the next iteration of this reverse-order pass.
        m_Context.FlushConfigChanges(true, false);
        if (UnregisterMod(mod))
            completedNonNative.push_back(mod);
    }

    // OnUnload may change configuration, but it is the Mod's final callback. Drain
    // those notifications without dispatching them, and persist the final values
    // without calling back into Mod metadata.
    m_Context.FlushConfigChanges(true, false);

    m_Context.GetTimerApi().FinishProcess();
    m_ActiveMods.erase(
        std::remove_if(m_ActiveMods.begin(), m_ActiveMods.end(),
                       [&](ModRecord *mod) {
                           return !GetModGeneration(mod) ||
                                  std::find(completedNonNative.begin(), completedNonNative.end(),
                                            mod) != completedNonNative.end();
                       }),
        m_ActiveMods.end());

    if (m_ActiveMods.empty()) {
        try {
            TimerScheduler::CancelAll();
            if (CKTimeManager *timeManager = m_Context.GetTimeManager()) {
                TimerScheduler::ProcessAll(timeManager->GetMainTickCount(),
                                           timeManager->GetAbsoluteTime() / 1000.0f);
            } else {
                TimerScheduler::ProcessAll(0, 0.0f);
            }
        } catch (...) {
            if (m_Context.GetLogger())
                m_Context.GetLogger()->Error("Failed to clean Mod timers during shutdown.");
        }
        m_Context.GetTimerApi().FinishProcess();
        {
            std::lock_guard<std::mutex> lock(m_StateMutex);
            m_CallbackMap.clear();
            m_DispatchableOwners.reset();
        }
    }
}

void ModLoader::RollbackModActivation() {
    m_ShuttingDown = true;
    m_PendingConfigFlushed = true;
#if BML_ENABLE_ANGELSCRIPT
    if (m_ScriptHotReload)
        m_ScriptHotReload->Stop();
#endif

    // Retire partially activated mods (not yet in m_ActiveMods) in reverse topological
    // order FIRST so a consumer whose Create/OnLoad failed or threw unwinds before any
    // already-active provider it depended on.
    std::vector<ModRecord *> snapshot;
    {
        std::shared_lock<std::shared_mutex> lock(m_ModRegistryMutex);
        snapshot = m_Mods;
    }
    for (auto rit = snapshot.rbegin(); rit != snapshot.rend(); ++rit) {
        ModRecord *mod = *rit;
        if (!mod || !GetModGeneration(mod))
            continue;
        if (std::find(m_ActiveMods.begin(), m_ActiveMods.end(), mod) != m_ActiveMods.end())
            continue;
        try {
            m_Context.StopModWork(mod);
            if (auto *native = FindNativeMod(mod)) {
                if (const BML_ModContextHandle handle = native->Context())
                    m_Resources.FreezeOwner(handle);
                if (native->HasInstance() && UnregisterMod(mod))
                    continue;
            }
            const char *ownerId = mod->GetID();
            if (ownerId && ownerId[0] != '\0')
                m_Context.CleanupModState(ownerId);
        } catch (...) {
            if (m_Context.GetLogger())
                m_Context.GetLogger()->Error("Failed to roll back partially activated Mod state.");
        }
    }

    // Now deactivate every already-active mod in reverse dependency order.
    DeactivateActiveMods(false);

    // Final reverse-order sweep for any remaining owners whose cleanup was skipped.
    {
        std::shared_lock<std::shared_mutex> lock(m_ModRegistryMutex);
        snapshot = m_Mods;
    }
    for (auto rit = snapshot.rbegin(); rit != snapshot.rend(); ++rit) {
        ModRecord *mod = *rit;
        if (!mod || !GetModGeneration(mod))
            continue;
        if (std::find(m_ActiveMods.begin(), m_ActiveMods.end(), mod) != m_ActiveMods.end())
            continue;
        try {
            const char *ownerId = mod->GetID();
            if (ownerId && ownerId[0] != '\0')
                m_Context.CleanupModState(ownerId);
        } catch (...) {
            if (m_Context.GetLogger())
                m_Context.GetLogger()->Error("Failed to resolve a Mod id during activation rollback.");
        }
    }
    if (m_ActiveMods.empty())
        m_ModsInited = false;
}

int ModLoader::GetModCount() {
    std::shared_lock<std::shared_mutex> lock(m_ModRegistryMutex);
    return (int) m_Mods.size();
}

ModRecord *ModLoader::GetMod(int index) {
    std::shared_lock<std::shared_mutex> lock(m_ModRegistryMutex);
    if (index < 0 || index >= (int) m_Mods.size())
        return nullptr;
    return m_Mods[index];
}

std::uint64_t ModLoader::GetModGeneration(const ModRecord *mod) const {
    if (!mod)
        return 0;

    std::shared_lock<std::shared_mutex> lock(m_ModRegistryMutex);
    const auto generation = m_ModGenerations.find(mod);
    return generation == m_ModGenerations.end() ? 0 : generation->second;
}

std::uint64_t ModLoader::GetModRegistryRevision() const {
    std::shared_lock<std::shared_mutex> lock(m_ModRegistryMutex);
    return m_ModRegistryRevision;
}

ModRecord *ModLoader::FindMod(const char *id) const {
    if (!id)
        return nullptr;

    std::shared_lock<std::shared_mutex> lock(m_ModRegistryMutex);
    return FindModLocked(id);
}

ModRecord *ModLoader::FindModLocked(const std::string &id) const {
    const auto entry = m_ModIndex.find(id);
    return entry != m_ModIndex.end() && entry->second < m_Mods.size()
        ? m_Mods[entry->second]
        : nullptr;
}

int ModLoader::RegisterDependency(ModRecord *mod, const ModDependency &dependency) {
    if (!mod || dependency.Id.empty())
        return BML_ERROR_FAIL;
    try {
        std::lock_guard<std::mutex> lock(m_StateMutex);
        m_ModDependencies[mod].push_back(dependency);
        return BML_OK;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

int ModLoader::CheckDependencies(ModRecord *mod) const {
    return EvaluateDependencies(mod, nullptr);
}

int ModLoader::EvaluateDependencies(ModRecord *mod, std::string *diagnostic) const {
    if (diagnostic)
        diagnostic->clear();
    if (!mod) {
        if (diagnostic)
            *diagnostic = "the Mod pointer is null.";
        return 0;
    }

    auto invocationLock = EnterModCall();

    try {
        struct DependencySnapshot {
            std::string Id;
            std::string MinVersion;
            bool Optional = false;
            ModRecord *Mod = nullptr;
        };

        std::vector<DependencySnapshot> dependencies;
        {
            std::lock_guard<std::mutex> dependencyLock(m_StateMutex);
            const auto it = m_ModDependencies.find(mod);
            if (it == m_ModDependencies.end())
                return 1;
            dependencies.reserve(it->second.size());
            for (const auto &dep : it->second) {
                if (!dep.Id.empty())
                    dependencies.push_back({dep.Id, dep.MinVersion, dep.Optional, nullptr});
            }
        }

        // The invocation gate keeps registrations alive after releasing the registry lock.
        // Mod callbacks must never run while either registry mutex is held.
        {
            std::shared_lock<std::shared_mutex> registryLock(m_ModRegistryMutex);
            for (auto &dependency : dependencies) {
                dependency.Mod = FindModLocked(dependency.Id);
            }
        }

        for (const auto &dependency : dependencies) {
            ModRecord *depMod = dependency.Mod;
            if (!depMod) {
                if (!dependency.Optional) {
                    if (diagnostic)
                        *diagnostic = "required dependency '" + dependency.Id + "' is not installed.";
                    return 0;
                }
                continue;
            }
#if BML_ENABLE_ANGELSCRIPT
            if (BML::IsFailedScriptMod(depMod)) {
                if (!dependency.Optional) {
                    if (diagnostic)
                        *diagnostic = "required dependency '" + dependency.Id + "' failed to load.";
                    return 0;
                }
                continue;
            }
#endif
            const char *verStr = depMod->GetVersion();
            const auto have = verStr ? BML::ModVersion::Parse(verStr) : std::nullopt;
            if (!have) {
                if (dependency.Optional)
                    continue;
                if (diagnostic)
                    *diagnostic =
                        "required dependency '" + dependency.Id + "' has an invalid version.";
                return 0;
            }

            // If version is older than required and it's not optional -> not satisfied
            if (!BML::MeetsModVersion(*have, dependency.MinVersion)) {
                if (!dependency.Optional) {
                    if (diagnostic) {
                        *diagnostic = "required dependency '" + dependency.Id + "' is version '" +
                                      (verStr ? verStr : "") + "'; version " +
                                      dependency.MinVersion + " or newer is required.";
                    }
                    return 0;
                }
            }
        }
        return 1;
    } catch (const std::exception &e) {
        if (diagnostic)
            *diagnostic = std::string("dependency check raised an exception: ") + e.what();
        return 0;
    } catch (...) {
        if (diagnostic)
            *diagnostic = "dependency check raised an unknown exception.";
        return 0;
    }
}

int ModLoader::EvaluateActivationDependencies(ModRecord *mod, std::string *diagnostic) const {
    if (EvaluateDependencies(mod, diagnostic) == 0)
        return 0;

    std::lock_guard<std::mutex> dependencyLock(m_StateMutex);
    const auto dependencies = m_ModDependencies.find(mod);
    if (dependencies == m_ModDependencies.end())
        return 1;

    // InitMods runs on the game thread after dependency ordering is fixed, so
    // the Mod registry and activation vector cannot change during this pass.
    for (const ModDependency &dependency : dependencies->second) {
        if (dependency.Optional || dependency.Id.empty())
            continue;
        ModRecord *registered = FindModLocked(dependency.Id);
        if (!registered ||
            std::find(m_ActiveMods.begin(), m_ActiveMods.end(), registered) == m_ActiveMods.end()) {
            if (diagnostic)
                *diagnostic = "required dependency '" + dependency.Id + "' did not initialize.";
            return 0;
        }
    }
    return 1;
}

int ModLoader::GetDependencyCount(ModRecord *mod) const {
    if (!mod) {
        return -1;
    }

    try {
        std::lock_guard<std::mutex> lock(m_StateMutex);
        auto it = m_ModDependencies.find(mod);
        if (it == m_ModDependencies.end()) {
            return 0;
        }

        return static_cast<int>(it->second.size());
    } catch (...) {
        return -1;
    }
}

size_t ModLoader::ExploreMods(const std::wstring &path, std::vector<std::wstring> &mods,
                             ModPackageDirectories &packages, std::size_t &nextPackage) {
    if (path.empty() || !utils::DirectoryExistsW(path))
        return 0;

    for (const auto &name : utils::ListFilesW(path)) {
        const auto fullPath = utils::CombinePathW(path, name);
        const auto ext = utils::Utf16ToUtf8(utils::GetExtensionW(fullPath));
#if BML_RUNTIME_SDL
        if (SDL_strcasecmp(ext.c_str(), ".zip") == 0) {
#else
        if (_stricmp(ext.c_str(), ".zip") == 0) {
#endif
            const char *tempDir = m_Context.GetDirectoryUtf8(BML_DIR_TEMP);
            const auto dest = BuildZipExtractionDirectory(
                tempDir ? utils::Utf8ToUtf16(tempDir) : std::wstring(), fullPath, nextPackage);
            if (!dest.empty() && utils::CreateFileTreeW(dest) && utils::ExtractZipW(fullPath, dest)) {
                packages.emplace(fullPath, dest);
                ExploreMods(dest, mods, packages, nextPackage);
            } else {
                m_Context.GetLogger()->Error("Failed to extract Mod package: %s", utils::Utf16ToUtf8(fullPath).c_str());
            }
#if BML_RUNTIME_SDL
        } else if (SDL_strcasecmp(ext.c_str(), ".bmodp") == 0) {
#else
        } else if (_stricmp(ext.c_str(), ".bmodp") == 0) {
#endif
            mods.push_back(fullPath);
        }
    }

    return mods.size();
}

#if BML_ENABLE_ANGELSCRIPT
size_t ModLoader::ExploreScriptMods(const std::wstring &path,
                                   std::vector<BML::ScriptModLoadCandidate> &candidates,
                                   const ModPackageDirectories &packages) {
    const size_t before = candidates.size();
    BML::FindScriptModCandidates(path, candidates);

    if (path.empty() || !utils::DirectoryExistsW(path))
        return candidates.size() - before;

    for (const auto &name : utils::ListFilesW(path)) {
        const auto zipPath = utils::CombinePathW(path, name);
#if BML_RUNTIME_SDL
        if (SDL_strcasecmp(utils::Utf16ToUtf8(utils::GetExtensionW(zipPath)).c_str(), ".zip") != 0)
#else
        if (_stricmp(utils::Utf16ToUtf8(utils::GetExtensionW(zipPath)).c_str(), ".zip") != 0)
#endif
            continue;
        const auto extracted = packages.find(zipPath);
        if (extracted == packages.end())
            continue;
        // Native DLLs may already be loaded from this directory. Reuse the
        // successful discovery extraction: cleaning it again can delete all
        // resources even though Windows refuses to remove the loaded DLL.
        const std::wstring &dest = extracted->second;

        std::vector<BML::ScriptModLoadCandidate> packageCandidates;
        std::vector<std::wstring> rootEntries = BML::FindScriptModEntryPaths(dest);
        if (!rootEntries.empty()) {
            BML::ScriptModLoadCandidate candidate = BML::MakeDirectoryScriptModCandidate(
                dest,
                BML::ScriptModEntrySourceKind::ZipPackage,
                zipPath);
            candidate.EntryPaths = std::move(rootEntries);
            packageCandidates.push_back(std::move(candidate));
        }

        std::vector<BML::ScriptModLoadCandidate> nestedCandidates;
        BML::FindScriptModCandidates(dest, nestedCandidates);
        for (auto &candidate : nestedCandidates) {
            if (candidate.SourceKind == BML::ScriptModEntrySourceKind::Directory)
                packageCandidates.push_back(std::move(candidate));
        }

        // Native-only and resource ZIPs are not failed Script Mods.
        if (packageCandidates.empty())
            continue;

        if (packageCandidates.size() != 1 || packageCandidates.front().EntryPaths.size() != 1) {
            BML::ScriptModLoadCandidate candidate = BML::MakeDirectoryScriptModCandidate(
                dest,
                BML::ScriptModEntrySourceKind::ZipPackage,
                zipPath);
            candidate.EntryPaths.clear();
            for (const auto &packageCandidate : packageCandidates) {
                candidate.EntryPaths.insert(candidate.EntryPaths.end(),
                                            packageCandidate.EntryPaths.begin(),
                                            packageCandidate.EntryPaths.end());
            }
            candidates.push_back(std::move(candidate));
        } else {
            packageCandidates.front().SourceKind = BML::ScriptModEntrySourceKind::ZipPackage;
            packageCandidates.front().SourcePath = zipPath;
            candidates.push_back(std::move(packageCandidates.front()));
        }
    }
    return candidates.size() - before;
}
#endif

std::shared_ptr<void> ModLoader::LoadLib(const wchar_t *path) {
    if (!path || path[0] == '\0')
        return nullptr;

    std::string error;
    auto module = BML::Platform::OpenNativeMod(path, error);
    if (!module)
        m_Context.GetLogger()->Error("Cannot load native Mod %s: %s", utils::Utf16ToUtf8(path).c_str(), error.c_str());
    return module;
}

bool ModLoader::UnloadLib(void *dllHandle) {
    std::vector<std::string> modIds;
    {
        std::shared_lock<std::shared_mutex> registryLock(m_ModRegistryMutex);
        modIds = m_NativeModRegistry.SnapshotMods(dllHandle);
        if (modIds.empty())
            return false;
    }

    bool success = true;
    for (const std::string &modId : modIds)
        success = UnloadMod(modId) && success;
    return success;
}

void ModLoader::DestroyNativeMod(ModRecord *mod) noexcept {
    auto *native = FindNativeMod(mod);
    if (!native || !native->CanDestroy())
        return;
    native->Destroy();
    m_CNativeMods.erase(mod);
}

ModRecord *ModLoader::LoadMod(const std::wstring &path) {
    const std::string modPath = utils::Utf16ToUtf8(path);
    auto dllHandle = LoadLib(path.c_str());
    if (!dllHandle)
        return nullptr;
    using Query = int(BML_CDECL *)(uint16_t, const BML_ModInterface **);
    auto query =
        reinterpret_cast<Query>(BML::Platform::ModuleSymbol(dllHandle, "BML_GetModInterface"));
    if (!query || ModuleFromAddress(reinterpret_cast<const void *>(query)) != dllHandle.get()) {
        m_Context.GetLogger()->Error(
            "Native Mod %s requires migration: missing BML_GetModInterface C entry.",
            modPath.c_str());
        return nullptr;
    }
    const BML_ModInterface *api = nullptr;
    const int code = query(BML_MOD_INTERFACE_MAJOR, &api);
    std::string diagnostic;
    std::unique_ptr<NativeMod> native;
    if (code == BML_OK)
        native = NativeMod::Query(&m_Context, api, diagnostic);
    if (!native) {
        m_Context.GetLogger()->Error("Cannot query Native Mod %s: requested bml.mod major %u, status=%d %s",
                                     modPath.c_str(), unsigned(BML_MOD_INTERFACE_MAJOR), code, diagnostic.c_str());
        return nullptr;
    }
    auto *mod = &native->Registration();
    // Own metadata before publishing it. No Mod instance exists until dependencies
    // have been resolved by InitMods.
    m_CNativeMods.emplace(mod, std::move(native));
    if (!RegisterMod(mod, dllHandle)) {
        m_CNativeMods.erase(mod);
        return nullptr;
    }
    try {
        for (const auto &dep : FindNativeMod(mod)->Dependencies()) {
            const int result = RegisterDependency(mod, dep);
            if (result != BML_OK)
                throw std::runtime_error("cannot register declared dependency");
        }
    } catch (...) {
        UnregisterMod(mod);
        throw;
    }
    return mod;
}

#if BML_ENABLE_ANGELSCRIPT
ModRecord *ModLoader::LoadScriptMod(const BML::ScriptModLoadCandidate &candidate) {
    BML::ScriptModLoadResult loadResult = BML::LoadScriptMod(&m_Context, m_Context.GetCKContext(), candidate);
    auto &scriptMod = loadResult.Mod;
    if (!scriptMod) {
        m_Context.GetLogger()->Error("Script Mod could not be loaded due to allocation failure.");
        return nullptr;
    }

    m_ScriptMods.push_back(std::move(scriptMod));
    ModRecord *mod = &m_ScriptMods.back()->Registration();
    if (!RegisterMod(mod)) {
        if (::Config *config = m_Context.GetConfig(mod))
            m_Context.RemoveConfig(config);
        m_ScriptMods.pop_back();
        return nullptr;
    }

    ReplaceScriptModDependencies(mod, loadResult.Definition);
    if (m_ScriptHotReload)
        m_ScriptHotReload->RegisterMod(mod->Script);
    return mod;
}
#endif

#if BML_ENABLE_ANGELSCRIPT
bool ModLoader::ReplaceScriptModDependencies(
    ModRecord *mod,
    const BML::ScriptModDefinition &definition) noexcept {
    if (!mod)
        return false;

    try {
        std::vector<ModDependency> replacement;
        replacement.reserve(definition.Dependencies.size());
        for (const auto &dependency : definition.Dependencies) {
            if (!dependency.Id.empty())
                replacement.push_back(dependency);
        }

        std::lock_guard<std::mutex> lock(m_StateMutex);
        if (replacement.empty())
            m_ModDependencies.erase(mod);
        else
            m_ModDependencies[mod] = std::move(replacement);
        return true;
    } catch (...) {
        if (m_Context.GetLogger())
            m_Context.GetLogger()->Error("Failed to update dependency table for script mod.");
        return false;
    }
}
#endif

#if BML_ENABLE_ANGELSCRIPT
void ModLoader::ProcessScriptModFailureCleanup() {
    for (const auto &scriptMod : m_ScriptMods) {
        if (scriptMod)
            scriptMod->ProcessFailureCleanup();
    }
}
#endif

#if BML_ENABLE_ANGELSCRIPT
void ModLoader::ProcessScriptModQueuedCallbacks() {
    for (const auto &scriptMod : m_ScriptMods) {
        if (scriptMod)
            scriptMod->ProcessQueuedScriptServiceCallbacks();
    }
}
#endif

#if BML_ENABLE_ANGELSCRIPT
std::vector<ModLoader::RegisteredModSnapshot> ModLoader::SnapshotModRegistry() const {
    struct PendingModSnapshot {
        ModRecord *Mod = nullptr;
        std::vector<ModDependency> Dependencies;
    };

    auto invocationLock = EnterModCall();
    std::vector<PendingModSnapshot> pending;
    {
        std::lock_guard<std::mutex> dependencyLock(m_StateMutex);
        std::shared_lock<std::shared_mutex> registryLock(m_ModRegistryMutex);
        pending.reserve(m_Mods.size());
        for (ModRecord *registered : m_Mods) {
            PendingModSnapshot item;
            item.Mod = registered;

            const auto dependencies = m_ModDependencies.find(registered);
            if (dependencies != m_ModDependencies.end()) {
                item.Dependencies.reserve(dependencies->second.size());
                for (const ModDependency &dependency : dependencies->second) {
                    if (!dependency.Id.empty()) {
                        item.Dependencies.push_back(dependency);
                    }
                }
            }
            pending.push_back(std::move(item));
        }
    }

    std::vector<RegisteredModSnapshot> snapshot;
    snapshot.reserve(pending.size());
    for (auto &item : pending) {
        if (!item.Mod)
            continue;

        const char *id = item.Mod->GetID();
        const char *version = item.Mod->GetVersion();
        snapshot.push_back({
            item.Mod,
            id ? id : "",
            version ? version : "",
            BML::IsFailedScriptMod(item.Mod),
            std::move(item.Dependencies),
        });
    }
    return snapshot;
}
#endif

#if BML_ENABLE_ANGELSCRIPT
bool ModLoader::ValidateScriptModReloadDependencies(const BML::ScriptMod *mod,
                                                     const BML::ScriptModDefinition &candidate,
                                                     std::string &diagnostic,
                                                     std::vector<BML::ScriptModReloadDiagnosticField> *fields) const {
    auto addField = [&](const std::string &key, const std::string &value) {
        if (fields)
            fields->push_back({key, value});
    };
    auto addDependencyBoundary = [&](const ModDependency &dependency, const char *action) {
        addField("boundary", "dependency_graph");
        addField("cascade", "false");
        addField("dependency", dependency.Id);
        addField("action", action ? action : "restart_or_reload_dependency");
    };

    if (!mod) {
        diagnostic = "Script mod reload target is missing.";
        addField("boundary", "reload_target");
        addField("action", "restart_required");
        return false;
    }

    const std::vector<RegisteredModSnapshot> registry = SnapshotModRegistry();
    const auto findById = [&registry](const std::string &id) {
        return std::find_if(registry.begin(), registry.end(), [&id](const RegisteredModSnapshot &entry) {
            return entry.Id == id;
        });
    };
    const auto current =
        std::find_if(registry.begin(), registry.end(), [mod](const RegisteredModSnapshot &entry) {
            return entry.Identity == &mod->Registration();
        });
    if (current == registry.end()) {
        diagnostic = "Script mod reload target is not registered.";
        addField("boundary", "reload_target");
        addField("action", "restart_required");
        return false;
    }

    if (candidate.Id.empty()) {
        diagnostic = "Script mod reload candidate has an empty id.";
        addField("boundary", "mod_identity");
        addField("action", "fix_metadata");
        return false;
    }
    if (candidate.Id != current->Id) {
        const auto existing = findById(candidate.Id);
        if (existing != registry.end() && existing->Identity != &mod->Registration()) {
            diagnostic = "Script mod failed-load recovery id '" + candidate.Id + "' conflicts with an already registered mod.";
            addField("boundary", "mod_identity");
            addField("conflict", candidate.Id);
            addField("action", "restart_required");
            return false;
        }
    }

    for (const auto &dependency : candidate.Dependencies) {
        if (dependency.Id.empty())
            continue;
        const auto dependencyIt = findById(dependency.Id);
        if (dependencyIt == registry.end()) {
            if (!dependency.Optional) {
                diagnostic = "Script mod reload dependency '" + dependency.Id + "' is missing. "
                             "Hot reload only refreshes already registered script mods; it does not discover or load new dependency graph nodes. "
                             "Restart after adding dependencies.";
                addDependencyBoundary(dependency, "restart_after_adding_dependency");
                return false;
            }
            continue;
        }

        if (dependencyIt->Failed) {
            if (!dependency.Optional) {
                diagnostic = "Script mod reload dependency '" + dependency.Id + "' is failed. "
                             "Hot reload does not repair or cascade reload required dependencies; fix and reload the dependency first, or restart.";
                addDependencyBoundary(dependency, "fix_and_reload_dependency_or_restart");
                return false;
            }
            continue;
        }
        const auto have = BML::ModVersion::Parse(dependencyIt->Version);
        if (!have) {
            if (dependency.Optional)
                continue;
            diagnostic =
                "Script mod reload dependency '" + dependency.Id + "' has an invalid version.";
            addDependencyBoundary(dependency, "fix_dependency_metadata");
            return false;
        }
        if (!dependency.Optional && !BML::MeetsModVersion(*have, dependency.MinVersion)) {
            diagnostic = "Script mod reload dependency '" + dependency.Id + "' is older than required. "
                         "Hot reload does not cascade reload dependencies; update/reload that dependency first, or restart.";
            addDependencyBoundary(dependency, "update_or_reload_dependency_or_restart");
            return false;
        }
    }

    const auto candidateVersion = BML::ModVersion::Parse(candidate.Version);
    if (!candidateVersion) {
        diagnostic = "Script mod reload candidate has an invalid version.";
        addField("boundary", "mod_version");
        addField("action", "fix_metadata");
        return false;
    }
    for (const RegisteredModSnapshot &dependent : registry) {
        if (dependent.Identity == &mod->Registration())
            continue;

        for (const ModDependency &dependency : dependent.Dependencies) {
            if (dependency.Id != candidate.Id)
                continue;
            if (!dependency.Optional && !BML::MeetsModVersion(*candidateVersion, dependency.MinVersion)) {
                diagnostic = "Script mod reload version would no longer satisfy dependent mod '";
                diagnostic += dependent.Id;
                diagnostic += "'. Hot reload does not cascade reload dependent mods; restart or reload dependent mods explicitly.";
                addField("boundary", "dependent_compatibility");
                addField("cascade", "false");
                addField("dependent", dependent.Id);
                addField("action", "restart_or_reload_dependents_explicitly");
                return false;
            }
        }
    }

    return true;
}
#endif

#if BML_ENABLE_ANGELSCRIPT
bool ModLoader::PromoteFailedScriptModPlaceholder(BML::ScriptMod *mod,
                                                   const std::string &oldId,
                                                   const BML::ScriptModDefinition &candidate,
                                                   std::string &diagnostic) {
    if (m_CallFrame.IsCallActiveOnCurrentThread()) {
        diagnostic = "Script mod failed-load recovery cannot change owners during a Mod callback.";
        return false;
    }
    if (!mod) {
        diagnostic = "Script mod failed-load recovery target is missing.";
        return false;
    }
    if (!mod->IsFailedPlaceholder()) {
        diagnostic = "Script mod id changes require restart after the mod has loaded once.";
        return false;
    }
    if (oldId.empty() || candidate.Id.empty()) {
        diagnostic = "Script mod failed-load recovery requires non-empty old and new ids.";
        return false;
    }
    if (!candidate.Enabled) {
        diagnostic = "Script mod failed-load recovery candidate is disabled.";
        return false;
    }
    BMLVersion currentBml;
    if (currentBml < candidate.MinBmlVersion) {
        diagnostic = "Script mod failed-load recovery candidate requires newer BML.";
        return false;
    }
    if (!ValidateScriptModReloadDependencies(mod, candidate, diagnostic, nullptr))
        return false;

    const bool changedId = candidate.Id != oldId;
    {
        std::shared_lock<std::shared_mutex> registryLock(m_ModRegistryMutex);
        const auto oldIt = m_ModIndex.find(oldId);
        if (oldIt == m_ModIndex.end() || oldIt->second >= m_Mods.size() ||
            m_Mods[oldIt->second] != &mod->Registration()) {
            diagnostic = "Script mod failed-load recovery lost its placeholder registration.";
            return false;
        }
        if (changedId && m_ModIndex.find(candidate.Id) != m_ModIndex.end()) {
            diagnostic = "Script mod failed-load recovery id '" + candidate.Id + "' conflicts with an already registered mod.";
            return false;
        }
    }
    if (changedId && !m_Context.RegisterModOwner(candidate.Id)) {
        diagnostic = "Script mod failed-load recovery could not register its new owner.";
        return false;
    }

    bool promoted = false;
    try {
        std::unique_lock<std::shared_mutex> registryLock(m_ModRegistryMutex);
        const auto oldIt = m_ModIndex.find(oldId);
        const auto newIt = m_ModIndex.find(candidate.Id);
        if (oldIt == m_ModIndex.end() || oldIt->second >= m_Mods.size() ||
            m_Mods[oldIt->second] != &mod->Registration()) {
            diagnostic = "Script mod failed-load recovery lost its placeholder registration.";
        } else if (changedId && newIt != m_ModIndex.end()) {
            diagnostic = "Script mod failed-load recovery id '" + candidate.Id + "' conflicts with an already registered mod.";
        } else {
            if (changedId) {
                const std::size_t index = oldIt->second;
                m_ModIndex.emplace(candidate.Id, index);
                m_ModIndex.erase(oldId);
                ++m_ModRegistryRevision;
            }
            promoted = true;
        }
    } catch (const std::exception &e) {
        diagnostic = std::string("Script mod failed-load recovery could not update its registration: ") + e.what();
    } catch (...) {
        diagnostic = "Script mod failed-load recovery could not update its registration.";
    }
    if (!promoted) {
        if (changedId)
            m_Context.RetireFailedModOwner(candidate.Id);
        return false;
    }

    if (changedId)
        m_Context.RetireFailedModOwner(oldId);

    return true;
}
#endif

#if BML_ENABLE_ANGELSCRIPT
bool ModLoader::RestoreFailedScriptModPlaceholder(BML::ScriptMod *mod,
                                                  const std::string &currentId,
                                                  const BML::ScriptModDefinition &oldDefinition) {
    if (m_CallFrame.IsCallActiveOnCurrentThread()) {
        if (m_Context.GetLogger())
            m_Context.GetLogger()->Error("Script mod failed-load recovery cannot restore owners during a Mod callback.");
        return false;
    }
    if (!mod)
        return false;

    const bool changedId = currentId != oldDefinition.Id;
    {
        std::shared_lock<std::shared_mutex> registryLock(m_ModRegistryMutex);
        const auto current = m_ModIndex.find(currentId);
        if (current == m_ModIndex.end() || current->second >= m_Mods.size() ||
            m_Mods[current->second] != &mod->Registration())
            return false;
        const auto old = m_ModIndex.find(oldDefinition.Id);
        if (changedId && old != m_ModIndex.end())
            return false;
    }
    if (changedId && !m_Context.RegisterModOwner(oldDefinition.Id)) {
        if (m_Context.GetLogger())
            m_Context.GetLogger()->Error("Script mod failed-load recovery could not restore owner %s.",
                                      oldDefinition.Id.c_str());
        return false;
    }

    bool restored = false;
    try {
        std::unique_lock<std::shared_mutex> registryLock(m_ModRegistryMutex);
        const auto current = m_ModIndex.find(currentId);
        if (current != m_ModIndex.end() && current->second < m_Mods.size() &&
            m_Mods[current->second] == &mod->Registration()) {
            if (changedId) {
                const std::size_t index = current->second;
                const auto inserted = m_ModIndex.emplace(oldDefinition.Id, index);
                if (inserted.second) {
                    m_ModIndex.erase(currentId);
                    ++m_ModRegistryRevision;
                    restored = true;
                }
            } else {
                restored = true;
            }
        }
    } catch (...) {
    }
    if (!restored) {
        if (changedId)
            m_Context.RetireFailedModOwner(oldDefinition.Id);
        if (m_Context.GetLogger())
            m_Context.GetLogger()->Error("Script mod failed-load recovery could not restore its registration.");
        return false;
    }

    if (changedId)
        m_Context.RetireFailedModOwner(currentId);

    {
        std::unique_lock<std::shared_mutex> registryLock(m_ModRegistryMutex);
        m_ActiveMods.erase(
            std::remove(m_ActiveMods.begin(), m_ActiveMods.end(), &mod->Registration()),
            m_ActiveMods.end());
    }
    RemoveDispatchableOwner(&mod->Registration());
    ReplaceScriptModDependencies(&mod->Registration(), oldDefinition);
    return true;
}

void ModLoader::EnsureScriptModDispatchable(ModRecord *mod) {
    if (!mod)
        return;
    {
        std::unique_lock<std::shared_mutex> registryLock(m_ModRegistryMutex);
        if (std::find(m_ActiveMods.begin(), m_ActiveMods.end(), mod) == m_ActiveMods.end())
            m_ActiveMods.push_back(mod);
    }
    AddDispatchableOwner(mod);
}
#endif

bool ModLoader::UnloadMod(const std::string &id) {
    if (!m_Context.IsMainThread()) {
        if (m_Context.GetLogger())
            m_Context.GetLogger()->Error("UnloadMod must run on the game thread.");
        return false;
    }
    ModRecord *mod = nullptr;
    {
        std::shared_lock<std::shared_mutex> registryLock(m_ModRegistryMutex);
        mod = FindModLocked(id);
        if (!mod)
            return false;
    }

    if (!UnregisterMod(mod)) {
        m_Context.GetLogger()->Error("Failed to unload mod %s.", id.c_str());
        return false;
    }

    return true;
}

bool ModLoader::RegisterMod(ModRecord *mod, const std::shared_ptr<void> &dllHandle) {
    // Script Mods do not own a native DLL handle, so dllHandle may be null.
    if (!mod) {
        m_Context.GetLogger()->Error("Mod registration failed: the Mod pointer is null.");
        return false;
    }

    std::string modId;
    try {
        const char *reportedId = mod->GetID();
        if (!reportedId || !*reportedId) {
            m_Context.GetLogger()->Error("Mod registration failed: GetID() returned an empty id.");
            return false;
        }
        modId = reportedId;
        if (modId == "BML") {
            m_Context.GetLogger()->Error(
                "Mod registration failed: id 'BML' is reserved for the Loader.");
            return false;
        }
        const char *reportedVersion = mod->GetVersion();
        if (!reportedVersion || !BML::ModVersion::Parse(reportedVersion)) {
            m_Context.GetLogger()->Error(
                "Mod registration failed for %s: version must be a semantic version.",
                modId.c_str());
            return false;
        }

        BMLVersion curVer;
        BMLVersion reqVer = mod->GetBMLVersion();
        if (curVer < reqVer) {
            m_Context.GetLogger()->Warn("Mod %s[%s] requires BML %d.%d.%d", modId.c_str(), mod->GetName(),
                           reqVer.major, reqVer.minor, reqVer.patch);
            return false;
        }
    } catch (const std::exception &e) {
        m_Context.GetLogger()->Error("Mod registration failed for %s: %s",
                        modId.empty() ? "<unknown>" : modId.c_str(), e.what());
        return false;
    } catch (...) {
        m_Context.GetLogger()->Error("Mod registration failed for %s: unknown exception.",
                        modId.empty() ? "<unknown>" : modId.c_str());
        return false;
    }

    if (m_CallFrame.IsCallActiveOnCurrentThread()) {
        m_Context.GetLogger()->Error("Mod %s cannot be registered from an active Mod callback.", modId.c_str());
        return false;
    }
    {
        std::shared_lock<std::shared_mutex> registryLock(m_ModRegistryMutex);
        if (m_ModIndex.find(modId) != m_ModIndex.end()) {
            m_Context.GetLogger()->Error("Mod registration failed: duplicate id %s.", modId.c_str());
            return false;
        }
        if (std::find(m_Mods.begin(), m_Mods.end(), mod) != m_Mods.end()) {
            m_Context.GetLogger()->Error("Mod registration failed: the Mod pointer is already registered.");
            return false;
        }
    }

    if (!m_NextModGeneration) {
        m_Context.GetLogger()->Error("Mod handles exhausted; cannot register %s.", modId.c_str());
        return false;
    }
    if (!m_Context.RegisterModOwner(modId))
        return false;

    const char *registryError = nullptr;
    std::exception_ptr registryException;
    bool registered = false;
    {
        std::unique_lock<std::shared_mutex> registryLock(m_ModRegistryMutex);
        bool appended = false;
        bool indexed = false;
        bool generated = false;
        bool nativeRegistered = false;
        try {
            if (m_ModIndex.find(modId) != m_ModIndex.end()) {
                registryError = "duplicate id";
            } else if (std::find(m_Mods.begin(), m_Mods.end(), mod) != m_Mods.end()) {
                registryError = "duplicate Mod pointer";
            } else {
                m_Mods.push_back(mod);
                appended = true;

                indexed = m_ModIndex.emplace(modId, m_Mods.size() - 1).second;
                if (!indexed) {
                    registryError = "inconsistent id index";
                } else {
                    generated = m_ModGenerations.emplace(mod, m_NextModGeneration).second;
                    if (!generated) {
                        registryError = "inconsistent generation index";
                    } else if (dllHandle) {
                        nativeRegistered = m_NativeModRegistry.Add(dllHandle, modId);
                        if (!nativeRegistered)
                            registryError = "inconsistent native DLL ownership";
                    }
                }

                if (!registryError) {
                    ++m_NextModGeneration;
                    ++m_ModRegistryRevision;
                    registered = true;
                }
            }
        } catch (...) {
            registryException = std::current_exception();
        }

        if (!registered) {
            if (nativeRegistered)
                (void) m_NativeModRegistry.Remove(modId);
            if (generated)
                m_ModGenerations.erase(mod);
            if (indexed)
                m_ModIndex.erase(modId);
            if (appended)
                m_Mods.pop_back();
        }
    }

    if (registered)
        return true;

    m_Context.RetireFailedModOwner(modId);

    if (registryException) {
        try {
            std::rethrow_exception(registryException);
        } catch (const std::exception &e) {
            m_Context.GetLogger()->Error("Mod registration failed for %s: %s", modId.c_str(), e.what());
        } catch (...) {
            m_Context.GetLogger()->Error("Mod registration failed for %s: unknown registry exception.",
                            modId.c_str());
        }
    } else {
        m_Context.GetLogger()->Error("Mod registration failed for %s: %s.", modId.c_str(),
                        registryError ? registryError : "registry update failed");
    }
    return false;
}

bool ModLoader::NativeModOwnsAddress(
    const std::string &ownerId, const void *address) const {
    if (ownerId.empty() || !address)
        return false;

    auto *module = ModuleFromAddress(address);
    if (!module)
        return false;

    std::shared_lock<std::shared_mutex> registryLock(m_ModRegistryMutex);
    return m_NativeModRegistry.Owns(module, ownerId);
}

bool ModLoader::OwnerOwnsAddress(const BML::ModResourceRegistry::OwnerLease &lease,
                                 const void *address) const noexcept {
    if (!lease || !address)
        return false;
    try {
        if (lease.Kind() == BML::OwnerKind::Native)
            return NativeModOwnsAddress(lease.OwnerId(), address);
        if (lease.Kind() == BML::OwnerKind::Script) {
            const void *loaderModule =
                ModuleFromAddress(reinterpret_cast<const void *>(&BML_GetModContext));
            return loaderModule != nullptr && ModuleFromAddress(address) == loaderModule;
        }
        return false;
    } catch (...) {
        return false;
    }
}

bool ModLoader::UnregisterMod(ModRecord *mod) {
    if (!mod) {
        return false;
    }
    if (!m_Context.IsMainThread())
        return false;

    if (m_CallFrame.IsCallActiveOnCurrentThread() ||
        m_Context.IsCommandInvocationActiveOnCurrentThread() ||
        Overlay::IsImGuiRenderingInFlight())
        return false;

    try {
        std::string modIdCopy;
        {
            std::shared_lock<std::shared_mutex> registryLock(m_ModRegistryMutex);
            const auto registered = std::find(m_Mods.begin(), m_Mods.end(), mod);
            if (registered == m_Mods.end())
                return false;
            const size_t position = static_cast<size_t>(std::distance(m_Mods.begin(), registered));
            const auto id = std::find_if(m_ModIndex.begin(), m_ModIndex.end(), [position](const auto &entry) {
                return entry.second == position;
            });
            if (id == m_ModIndex.end())
                return false;
            modIdCopy = id->first;
        }
        if (HasLiveDependents(mod))
            return false;
        if (!Overlay::ImGuiDiscardDrawDataForOwner(modIdCopy))
            return false;
#if BML_ENABLE_ANGELSCRIPT
        if (auto *scriptMod = mod->Script) {
            if (scriptMod->IsPartiallyReleased())
                (void)scriptMod->TryRetryPartialReleaseCleanup();
            if (scriptMod->IsPartiallyReleased() || scriptMod->GetActiveScriptCallCount() > 0)
                return false;
        }
#endif
        m_Context.StopModWork(mod);
        m_Resources.FreezeOwnerById(modIdCopy);
        if (!Overlay::ImGuiDiscardDrawDataForOwner(modIdCopy))
            return false;
        (void)m_Resources.PumpFinalReleases();
        if (m_Resources.HasActiveLeasesById(modIdCopy))
            return false;
        if (auto *native = FindNativeMod(mod); native && native->HasInstance()) {
            int unloadStatus = BML_OK;
            {
                ModInvocation invocation(this, mod);
                unloadStatus = native->Unload();
            }
            if (unloadStatus == BML_ERROR_BUSY && m_Resources.PumpFinalReleases() > 0) {
                ModInvocation invocation(this, mod);
                unloadStatus = native->Unload();
            }
            if (unloadStatus != BML_OK) {
                if (m_Context.GetLogger())
                    m_Context.GetLogger()->Error("Retaining Mod %s: %s", modIdCopy.c_str(),
                                                 native->Diagnostic().c_str());
                return false;
            }
        }
        if (!m_Context.PrepareModUnload(modIdCopy))
            return false;
        (void)m_Resources.PumpFinalReleases();
        if (m_Resources.TryRetireMod(mod) != BML_OK)
            return false;
#if BML_ENABLE_ANGELSCRIPT
        if (m_ScriptHotReload) {
            if (auto *scriptMod = mod->Script)
                m_ScriptHotReload->UnregisterMod(scriptMod);
        }
#endif
        std::shared_ptr<void> ownedDllHandle;
        {
            std::shared_lock<std::shared_mutex> registryLock(m_ModRegistryMutex);
            ownedDllHandle = m_NativeModRegistry.FindDllForMod(modIdCopy);
        }

        // Config persistence needs the live Mod id, so detach and destroy the
        // loader-owned config before the Mod instance or its DLL goes away.
        if (::Config *config = m_Context.GetConfig(mod); config && !m_Context.RemoveConfig(config)) {
            if (m_Context.GetLogger())
                m_Context.GetLogger()->Error("Failed to detach config before unloading mod %s.", modIdCopy.c_str());
            return false;
        }

        void *rawDllHandle = ownedDllHandle.get();
        if (!m_Context.UnregisterNativeCommands(rawDllHandle))
            return false;
        {
            std::lock_guard<std::mutex> lock(m_StateMutex);
            std::unique_lock<std::shared_mutex> registryLock(m_ModRegistryMutex);

            if (ownedDllHandle && !m_NativeModRegistry.Remove(modIdCopy))
                throw std::logic_error("native Mod registry lost its DLL association");

            // Remove from callback map and dispatchable owners to prevent dangling pointers
            for (auto &kv : m_CallbackMap) {
                if (!kv.second)
                    continue;
                auto next = std::make_shared<std::vector<ModRecord *>>(*kv.second);
                next->erase(std::remove(next->begin(), next->end(), mod), next->end());
                kv.second = std::move(next);
            }
            if (m_DispatchableOwners) {
                auto nextOwners = std::make_shared<std::vector<ModRecord *>>(*m_DispatchableOwners);
                nextOwners->erase(std::remove(nextOwners->begin(), nextOwners->end(), mod),
                                  nextOwners->end());
                m_DispatchableOwners = std::move(nextOwners);
            }

            const auto registeredId = m_ModIndex.find(modIdCopy);
            if (registeredId == m_ModIndex.end() || registeredId->second >= m_Mods.size() ||
                m_Mods[registeredId->second] != mod)
                throw std::logic_error("Mod index lost its registry entry");

            const size_t removedIndex = registeredId->second;
            m_Mods.erase(m_Mods.begin() + static_cast<std::ptrdiff_t>(removedIndex));
            m_ModIndex.erase(registeredId);
            m_ModGenerations.erase(mod);
            ++m_ModRegistryRevision;
            for (auto &entry : m_ModIndex) {
                if (entry.second > removedIndex)
                    --entry.second;
            }

            m_ActiveMods.erase(std::remove(m_ActiveMods.begin(), m_ActiveMods.end(), mod),
                               m_ActiveMods.end());

            m_UnloadedMods.erase(std::remove(m_UnloadedMods.begin(), m_UnloadedMods.end(), mod),
                                 m_UnloadedMods.end());
            m_ModDependencies.erase(mod);
        }

        m_Context.GetConfigApi().CleanupOwner(*mod);
        DestroyNativeMod(mod);
        m_Context.RemoveModDataPath(mod);

        return true;
    } catch (...) {
        return false;
    }
}

bool ModLoader::ResolveDependencies() {
    auto invocationLock = EnterModCall();
    std::vector<ModRecord *> mods;
    std::unordered_map<ModRecord *, std::vector<ModDependency>> dependencies;
    {
        std::lock_guard<std::mutex> stateLock(m_StateMutex);
        std::shared_lock<std::shared_mutex> registryLock(m_ModRegistryMutex);
        mods = m_Mods;
        dependencies.reserve(m_ModDependencies.size());
        for (const auto &entry : m_ModDependencies) {
            auto &snapshot = dependencies[entry.first];
            snapshot.reserve(entry.second.size());
            for (const ModDependency &dependency : entry.second) {
                if (!dependency.Id.empty())
                    snapshot.push_back(dependency);
            }
        }
    }

    // Build a stable position map to keep deterministic ordering for nodes with the same in-degree
    std::unordered_map<std::string, size_t> pos;
    std::unordered_map<std::string, ModRecord *> modMap;
    std::unordered_map<ModRecord *, std::string> idsByMod;
    pos.reserve(mods.size());
    modMap.reserve(mods.size());
    idsByMod.reserve(mods.size());

    for (size_t i = 0; i < mods.size(); ++i) {
        ModRecord *m = mods[i];
        const char *reportedId = m ? m->GetID() : nullptr;
        if (!reportedId || !*reportedId) {
            if (m_Context.GetLogger())
                m_Context.GetLogger()->Error("Cannot resolve Mod dependencies: registry entry %zu has no valid Mod id.", i);
            return false;
        }
        std::string id = reportedId;
        pos[id] = i;
        modMap[id] = m;
        idsByMod[m] = id;
    }

    // adj: dependency -> [dependents]
    std::unordered_map<std::string, std::vector<std::string>> adj;
    std::unordered_map<std::string, int> inDegree;

    // Initialize in-degrees to 0 for all known mods
    for (auto &kv : modMap) inDegree[kv.first] = 0;

    // Collect edges and compute in-degree as "number of (present) dependencies" for each mod
    for (ModRecord *m : mods) {
        const std::string &mid = idsByMod.at(m);
        auto it = dependencies.find(m);
        if (it == dependencies.end()) continue;

        std::unordered_set<std::string> seen; // deduplicate per mod
        for (const auto &dep : it->second) {
            const std::string &depId = dep.Id;
            if (!seen.insert(depId).second) continue; // skip duplicate dependency

            auto depInSet = modMap.find(depId);
            if (depInSet == modMap.end()) {
                if (!dep.Optional) {
                    if (m_Context.GetLogger()) {
                        if (dep.MinVersion.empty()) {
                            m_Context.GetLogger()->Error(
                                "Cannot initialize Mod %s: required dependency '%s' is not installed.",
                                mid.c_str(), depId.c_str());
                        } else {
                            m_Context.GetLogger()->Error(
                                "Cannot initialize Mod %s: required dependency '%s' version %s or newer is not installed.",
                                mid.c_str(), depId.c_str(), dep.MinVersion.c_str());
                        }
                    }
                    return false;
                }
                continue;
            }

            adj[depId].push_back(mid);               // dep -> dependent
            ++inDegree[mid];
        }
    }

    // Make adjacency stable (respect original m_Mods order for deterministic results)
    for (auto &kv : adj) {
        auto &v = kv.second;
        std::stable_sort(v.begin(), v.end(), [&](const std::string &a, const std::string &b) {
            return pos[a] < pos[b];
        });
    }

    // Kahn's algorithm with stable seeding by original order
    std::queue<std::string> q;
    // Seed queue with all nodes with inDegree == 0 in original order
    for (ModRecord *m : mods) {
        const std::string &id = idsByMod.at(m);
        if (inDegree[id] == 0) q.push(id);
    }

    std::vector<ModRecord *> sorted;
    sorted.reserve(mods.size());

    while (!q.empty()) {
        std::string cur = q.front();
        q.pop();
        sorted.push_back(modMap[cur]);

        auto ait = adj.find(cur);
        if (ait == adj.end()) continue;

        for (const std::string &nxt : ait->second) {
            if (--inDegree[nxt] == 0) q.push(nxt);
        }
    }

    // If not all nodes were processed, a cycle exists. Nodes remaining with a
    // non-zero in-degree either belong to the cycle or depend on one.
    if (sorted.size() != mods.size()) {
        std::string affected;
        for (ModRecord *mod : mods) {
            const std::string &id = idsByMod.at(mod);
            const auto entry = inDegree.find(id);
            if (entry == inDegree.end() || entry->second == 0)
                continue;
            if (!affected.empty())
                affected += ", ";
            affected += "'";
            affected += id;
            affected += "'";
        }
        if (m_Context.GetLogger()) {
            m_Context.GetLogger()->Error(
                "Cannot resolve Mod dependencies: a dependency cycle involves or blocks %s.",
                affected.empty() ? "one or more Mods" : affected.c_str());
        }
        return false;
    }

    // Build the replacement index before changing either published container.
    // A failed allocation or inconsistent id leaves the current registry intact.
    std::unordered_map<std::string, size_t> sortedIndex;
    sortedIndex.reserve(sorted.size());
    for (size_t i = 0; i < sorted.size(); ++i) {
        const auto inserted = sortedIndex.emplace(idsByMod.at(sorted[i]), i);
        if (!inserted.second)
            throw std::logic_error("duplicate Mod id in dependency order");
    }

    {
        std::unique_lock<std::shared_mutex> registryLock(m_ModRegistryMutex);
        m_Mods.swap(sorted);
        m_ModIndex.swap(sortedIndex);
    }
    return true;
}

bool ModLoader::Subscribed(const NativeMod &mod, ModEvent event) {
    const auto &callbacks = mod.Callbacks();
    switch (event) {
    case ModEvent::OnLoad:
        return callbacks.OnLoad != nullptr;
    case ModEvent::OnUnload:
        return callbacks.OnUnload != nullptr;
    case ModEvent::OnProcess:
        return callbacks.OnProcess != nullptr;
    case ModEvent::OnRender:
        return callbacks.OnRender != nullptr;
    default:
        return false;
    }
}

void ModLoader::FillCallbackMap(ModRecord *mod) {
    std::lock_guard<std::mutex> lock(m_StateMutex);
    const auto *native = FindNativeMod(mod);
    const auto subscribe = [&]<std::size_t Index>() {
        constexpr auto event = static_cast<ModEvent>(Index);
        if (native ? !Subscribed(*native, event) : !mod->Subscribed<event>())
            return;
        auto &list = m_CallbackMap[event];
        auto next = list ? std::make_shared<std::vector<ModRecord *>>(*list)
                         : std::make_shared<std::vector<ModRecord *>>();
        next->push_back(mod);
        list = std::move(next);
    };
    [&]<std::size_t... Index>(std::index_sequence<Index...>) {
        (subscribe.template operator()<Index>(), ...);
    }(std::make_index_sequence<static_cast<std::size_t>(ModEvent::Count)>{});
}
