#ifndef BML_MODLOADER_H
#define BML_MODLOADER_H

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <type_traits>
#include <utility>
#include <vector>

#include "Loader/ModRecord.h"
#include "Loader/ModCallFrame.h"
#include "Loader/ModResourceRegistry.h"
#include "Loader/NativeModRegistry.h"
#include "Loader/NativeMod.h"
#include "Loader/NativeNotification.h"
#include "UI/ImGuiStateRecovery.h"
#include "UI/Overlay.h"

class ModContext;

namespace BML {
class ScriptMod;
class ScriptDevToolsService;
class ScriptModHotReloadService;
struct ScriptModDefinition;
struct ScriptModLoadCandidate;
struct ScriptModReloadDiagnosticField;
}

class ModLoader final {
public:
    explicit ModLoader(ModContext &context);
    ~ModLoader();

    ModLoader(const ModLoader &) = delete;
    ModLoader &operator=(const ModLoader &) = delete;

    bool Start();
    bool Stop();
    void Abandon() noexcept;
    bool AreModsLoaded() const { return m_ModsLoaded; }
    bool AreModsInited() const { return m_ModsInited; }
    bool IsShuttingDown() const { return m_ShuttingDown; }

    int GetModCount();
    ModRecord *GetMod(int index);
    ModRecord *FindMod(const char *id) const;
    std::uint64_t GetModGeneration(const ModRecord *mod) const;
    std::uint64_t GetModRegistryRevision() const;
    ModRecord *ResolveModContext(BML_ModContextHandle context) const;
    ModRecord *ResolveModHandle(BML_ModHandle handle) const;
    BML_ModContextHandle IssueModContext(
        ModRecord *mod,
        BML::OwnerAdmission initialAdmission = BML::OwnerAdmission::Active);
    bool PublishModContext(BML_ModContextHandle context) noexcept;
    bool RetireModContext(BML_ModContextHandle context) noexcept;
    NativeMod *FindNativeMod(const ModRecord *mod) const;

    std::vector<ModDependency> ReadDependencies(const ModRecord *) const;
    std::optional<ModDependency> ReadDependency(const ModRecord *, int index) const;
    bool CanDispatchOwner(const ModRecord *) const;
    bool AcceptsOwnerWork(const ModRecord *) const;
    void FailOwner(ModRecord *, int code, const char *operation);
    bool CanUseProvider(const ModRecord *consumer, const ModRecord *provider) const;
    bool HasLiveDependents(const ModRecord *provider) const;
    void ProcessFailedNativeMods();

    template <class Body> auto InvokeAs(ModRecord *mod, Body &&body) -> decltype(body()) {
        ModInvocation invocation(this, mod);
        return body();
    }

    int CheckDependencies(ModRecord *mod) const;
    int GetDependencyCount(ModRecord *mod) const;

    bool NativeModOwnsAddress(const std::string &ownerId, const void *address) const;
    bool OwnerOwnsAddress(const BML::ModResourceRegistry::OwnerLease &lease,
                          const void *address) const noexcept;
    std::wstring GetModRootDirectory(const char *modId) const;
    BML::ModCallFrame::CallScope EnterModCall() const { return m_CallFrame.EnterCall(); }
    bool IsModInvocationActiveOnCurrentThread() const {
        return m_CallFrame.IsCallActiveOnCurrentThread();
    }
    BML::ModCallFrame &CallFrame() { return m_CallFrame; }
    const BML::ModCallFrame &CallFrame() const { return m_CallFrame; }
    BML::ModResourceRegistry &Resources() { return m_Resources; }
    const BML::ModResourceRegistry &Resources() const { return m_Resources; }

#ifdef BML_TEST
    void MarkRuntimeLoadedForTest(bool loaded, bool inited) noexcept {
        m_ModsLoaded = loaded;
        m_ModsInited = inited;
        m_ShuttingDown = false;
    }

    bool RegisterModForTest(ModRecord *mod, const std::shared_ptr<void> &dllHandle = nullptr) {
        return RegisterMod(mod, dllHandle);
    }

    bool UnregisterModForTest(ModRecord *mod) {
        return UnregisterMod(mod);
    }

    int RegisterDependencyForTest(ModRecord *mod, const ModDependency &dep) {
        return RegisterDependency(mod, dep);
    }

    void AddActiveModForTest(ModRecord *mod) {
        m_ActiveMods.push_back(mod);
        AddDispatchableOwner(mod);
    }

    void AttachNativeModForTest(ModRecord *mod, std::unique_ptr<NativeMod> native) {
        m_CNativeMods.emplace(mod, std::move(native));
    }

    bool InitModsForTest() {
        return InitMods();
    }
#endif

#if BML_ENABLE_ANGELSCRIPT
    bool ValidateScriptModReloadDependencies(const BML::ScriptMod *mod,
                                             const BML::ScriptModDefinition &candidate,
                                             std::string &diagnostic,
                                             std::vector<BML::ScriptModReloadDiagnosticField> *fields) const;
    bool PromoteFailedScriptModPlaceholder(BML::ScriptMod *mod, const std::string &oldId,
                                           const BML::ScriptModDefinition &candidate,
                                           std::string &diagnostic);
    bool PublishFailedScriptModPlaceholder(BML::ScriptMod *mod,
                                           const BML::ScriptModDefinition &candidate);
    bool RestoreFailedScriptModPlaceholder(BML::ScriptMod *mod, const std::string &currentId,
                                           const BML::ScriptModDefinition &oldDefinition);
    void EnsureScriptModDispatchable(ModRecord *mod);
    bool ReplaceScriptModDependencies(ModRecord *mod,
                                      const BML::ScriptModDefinition &definition) noexcept;
    BML::ScriptDevToolsService *GetScriptDevTools() const { return m_ScriptDevTools.get(); }
    void ProcessScriptState();
#endif

    template <ModEvent Event, typename... Args> void BroadcastCallback(Args &&...args) {
        Overlay::ScopedSuspendUiDraw suspendUiDraw;
        auto invocationLock = EnterModCall();
        std::shared_ptr<const std::vector<ModRecord *>> mods;
        {
            std::lock_guard<std::mutex> lock(m_StateMutex);
            auto it = m_CallbackMap.find(Event);
            if (it != m_CallbackMap.end())
                mods = it->second;
        }
        if (!mods) return;
        NativeNotification nativeEvent(m_Context);
        nativeEvent.Prepare(Event, args...);
        for (ModRecord *mod : *mods) {
            if (!CanDispatchOwner(mod)) continue;
            const Overlay::ImGuiStateSnapshot imguiState = Overlay::CaptureImGuiState();
            try {
                ModInvocation invocation(this, mod);
                if (auto *native = FindNativeMod(mod)) {
                    if (!native->IsFailed()) {
                        const int code = nativeEvent.Dispatch(*native);
                        if (code != BML_OK) {
                            FailOwner(mod, code, nativeEvent.Name());
                            LogCallbackFailure(mod, native->Diagnostic().c_str());
                        }
                    }
                } else {
                    mod->Notify<Event>(std::forward<Args>(args)...);
                }
            } catch (const std::exception &e) {
                LogCallbackFailure(mod, e.what());
            } catch (...) {
                LogCallbackFailure(mod, nullptr);
            }
            if (Overlay::RecoverImGuiState(imguiState))
                LogImGuiRecovery(mod);
        }
    }

    std::shared_ptr<const std::vector<ModRecord *>> SnapshotDispatchableOwners() const;

private:
    class ModInvocation final {
    public:
        ModInvocation(const ModLoader *loader, ModRecord *mod)
            : m_Call(loader->EnterModCall()), m_Previous(s_Current), m_Loader(loader),
              m_Mod(mod) {
            s_Current = this;
        }
        ~ModInvocation() { s_Current = m_Previous; }
        ModInvocation(const ModInvocation &) = delete;
        ModInvocation &operator=(const ModInvocation &) = delete;

        static ModRecord *Current(const ModLoader *loader) noexcept {
            for (const ModInvocation *scope = s_Current; scope; scope = scope->m_Previous) {
                if (scope->m_Loader == loader)
                    return scope->m_Mod;
            }
            return nullptr;
        }

    private:
        inline static thread_local const ModInvocation *s_Current = nullptr;
        BML::ModCallFrame::CallScope m_Call;
        const ModInvocation *m_Previous = nullptr;
        const ModLoader *m_Loader = nullptr;
        ModRecord *m_Mod = nullptr;
    };

    int RegisterDependency(ModRecord *mod, const ModDependency &dependency);
    bool LoadMods();
    void UnloadMods(bool runShutdown = true);
    bool InitMods();
    void ShutdownMods();
    void DeactivateActiveMods(bool dispatchPendingNotifications);
    bool DrainModWork(ModRecord &mod, const std::string &ownerId);
    int UnloadNativeInstance(NativeMod &native);
    bool RetireModRegistrations(ModRecord &mod, const std::string &ownerId);
    void RollbackModActivation();
    void LogCallbackFailure(ModRecord *mod, const char *reason) const;
    void LogImGuiRecovery(ModRecord *mod) const;
    void LogMessage(const char *message) const;

    using ModPackageDirectories = std::unordered_map<std::wstring, std::wstring>;
    std::size_t ExploreMods(const std::wstring &path, std::vector<std::wstring> &mods,
                            ModPackageDirectories &packages, std::size_t &nextPackage);
#if BML_ENABLE_ANGELSCRIPT
    struct RegisteredModSnapshot {
        const ModRecord *Identity = nullptr;
        std::string Id;
        std::string Version;
        bool Failed = false;
        std::vector<ModDependency> Dependencies;
    };
    std::vector<RegisteredModSnapshot> SnapshotModRegistry() const;
    std::size_t ExploreScriptMods(const std::wstring &path,
                                  std::vector<BML::ScriptModLoadCandidate> &candidates,
                                  const ModPackageDirectories &packages);
    ModRecord *LoadScriptMod(const BML::ScriptModLoadCandidate &candidate);
#ifdef BML_TEST
public:
    ModRecord *LoadScriptModForTest(const BML::ScriptModLoadCandidate &candidate) {
        return LoadScriptMod(candidate);
    }
private:
#endif
    void ProcessScriptModQueuedCallbacks();
    void ProcessScriptModFailureCleanup();
#endif
    std::shared_ptr<void> LoadLib(const wchar_t *path);
    bool UnloadLib(void *dllHandle);
    void DestroyNativeMod(ModRecord *mod) noexcept;
    ModRecord *LoadMod(const std::wstring &path);
    bool UnloadMod(const std::string &id);
    bool RegisterMod(ModRecord *mod, const std::shared_ptr<void> &dllHandle = nullptr);
    bool UnregisterMod(ModRecord *mod);
    ModRecord *FindModLocked(const std::string &id) const;
    int EvaluateDependencies(ModRecord *mod, std::string *diagnostic) const;
    int EvaluateActivationDependencies(ModRecord *mod, std::string *diagnostic) const;
    bool ResolveDependencies();
    void FillCallbackMap(ModRecord *mod);
    void AddDispatchableOwner(ModRecord *mod);
    void RemoveDispatchableOwner(ModRecord *mod);
    static bool Subscribed(const NativeMod &mod, ModEvent event);

    ModContext &m_Context;
    std::atomic<bool> m_ModsLoaded{false};
    std::atomic<bool> m_ModsInited{false};
    std::atomic<bool> m_ShuttingDown{false};
    bool m_PendingConfigFlushed = false;
#if BML_ENABLE_ANGELSCRIPT
    std::vector<std::unique_ptr<BML::ScriptMod>> m_ScriptMods;
    std::unique_ptr<BML::ScriptDevToolsService> m_ScriptDevTools;
    std::unique_ptr<BML::ScriptModHotReloadService> m_ScriptHotReload;
#endif
    std::unordered_map<ModRecord *, std::unique_ptr<NativeMod>> m_CNativeMods;
    NativeModRegistry m_NativeModRegistry;
    std::vector<ModRecord *> m_Mods;
    std::vector<ModRecord *> m_ActiveMods;
    std::vector<ModRecord *> m_UnloadedMods;
    std::unordered_map<std::string, std::size_t> m_ModIndex;
#if BML_ENABLE_ANGELSCRIPT
    std::unordered_map<std::string, ModRecord *> m_StagedScriptIds;
#endif
    std::unordered_map<const ModRecord *, std::uint64_t> m_ModGenerations;
    std::uint64_t m_NextModGeneration = 2;
    std::uint64_t m_ModRegistryRevision = 0;
    std::unordered_map<ModRecord *, std::vector<ModDependency>> m_ModDependencies;
    std::unordered_map<ModEvent, std::shared_ptr<const std::vector<ModRecord *>>> m_CallbackMap;
    std::shared_ptr<const std::vector<ModRecord *>> m_DispatchableOwners;

    // Non-blocking capability/lifecycle coordinator and call-frame tracker.
    // Acquire m_StateMutex before m_ModRegistryMutex when both are needed.
    mutable std::shared_mutex m_ModRegistryMutex;
    mutable BML::ModCallFrame m_CallFrame;
    BML::ModResourceRegistry m_Resources;
    mutable std::mutex m_StateMutex;
};

#endif // BML_MODLOADER_H
