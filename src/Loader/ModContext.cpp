#include "BML/Abi.h"
#include "Api/ModApi.h"
#include "Loader/ModContext.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <stdexcept>
#include <thread>

#include "Platform/Module.h"

#if BML_RUNTIME_SDL
#include <SDL3/SDL.h>
#else
#include <Windows.h>
#endif
#include "Platform/FileSystemNative.h"

#include <oniguruma.h>

#include "BML/BML.h"
#include "Api/BuiltinCapabilities.h"
#include "Engine/Text.h"
#include "Timer/TimerScheduler.h"
#include "Api/InterfaceRegistry.h"
#include "Api/CommandApi.h"
#include "Api/EventApi.h"
#include "Console/Shell/ShellExecutor.h"
#include "Console/Shell/ShellIo.h"
#include "Hooks/RenderHook.h"
#include "Hooks/HookLifecycle.h"
#include "UI/FontRuntime.h"
#include "UI/Overlay.h"
#include "Logging/Logger.h"
#if BML_ENABLE_ANGELSCRIPT
#include "AngelScript/AngelScriptBindings.h"
#include "AngelScript/Bindings/ScriptBindingContext.h"
#include "AngelScript/ScriptDevToolsService.h"
#endif
#include "StringUtils.h"
#include "PathUtils.h"

#include "Gameplay/GameplayTypeRegistry.h"
#include "Loader/LoaderServices.h"

using namespace BML;

namespace {
    constexpr wchar_t kLoaderDirectoryName[] = L"ModLoader";
    constexpr wchar_t kTempDirectoryName[] = L"Temp";
    constexpr wchar_t kInstanceDirectoryName[] = L"Instance";
    constexpr wchar_t kShellStateFileName[] = L"CommandBar.shell.json";

    using BML::Platform::ModuleFromAddress;
    // The game folder holds ModLoader: the executable's folder in the flat
    // layout, the parent of Bin, or the Resources of a macOS app that embeds
    // the game data. An app without game data keeps it in a per-user folder,
    // which also takes the Loader, in its Managers, outside the signed app.
    std::wstring ResolveGameDirectory(const std::wstring &executablePath, const std::wstring &loaderPath) {
        if (executablePath.empty())
            return {};

        const auto executableDirectory = utils::GetParentDirectoryW(executablePath);
        if (utils::FileExistsW(utils::CombinePathW(executableDirectory, L"base.cmo")))
            return executableDirectory;
        const auto parentDirectory = utils::GetParentDirectoryW(executableDirectory);
        const auto bundleResources = utils::CombinePathW(parentDirectory, L"Resources");
        if (utils::GetFileNameW(executableDirectory) == L"MacOS" &&
            utils::FileExistsW(utils::CombinePathW(parentDirectory, L"Info.plist")) &&
            utils::DirectoryExistsW(bundleResources)) {
            if (loaderPath.empty() || utils::FileExistsW(utils::CombinePathW(bundleResources, L"base.cmo")))
                return bundleResources;
            return utils::GetParentDirectoryW(utils::GetParentDirectoryW(loaderPath));
        }
        return parentDirectory;
    }

    std::wstring ResolveLoaderDirectory(const std::wstring &gameDirectory) {
        if (gameDirectory.empty())
            return {};

        return utils::CombinePathW(gameDirectory, kLoaderDirectoryName);
    }

    std::wstring BuildFallbackTempDirectory(const std::wstring &baseTempDirectory, unsigned long processId) {
        wchar_t suffix[64] = {};
        std::swprintf(suffix, sizeof(suffix) / sizeof(suffix[0]), L"BML-%lu", processId);
        suffix[(sizeof(suffix) / sizeof(suffix[0])) - 1] = L'\0';
        return utils::CombinePathW(baseTempDirectory, suffix);
    }

    bool PrepareFreshDirectory(const std::wstring &directory) {
        if (directory.empty())
            return false;

        if (utils::FileExistsW(directory) && !utils::DeleteFileW(directory))
            return false;

        if (utils::DirectoryExistsW(directory) && !utils::DeleteDirectoryW(directory))
            return false;

        return utils::CreateFileTreeW(directory);
    }

    std::wstring CreateInstanceTempDirectory(const std::wstring &loaderDirectory, unsigned long processId) {
        std::wstring tempInstanceDirectory = utils::CreateTempFileW(L"BML");
        if (!tempInstanceDirectory.empty()) {
            utils::DeleteFileW(tempInstanceDirectory);
            if (utils::CreateDirectoryW(tempInstanceDirectory))
                return tempInstanceDirectory;

            tempInstanceDirectory.clear();
        }

        const std::wstring fallbackTempDirectory = BuildFallbackTempDirectory(utils::GetTempPathW(), processId);
        if (PrepareFreshDirectory(fallbackTempDirectory))
            return fallbackTempDirectory;

        const std::wstring loaderFallbackDirectory = utils::CombinePathW(
            utils::CombinePathW(loaderDirectory, kTempDirectoryName),
            kInstanceDirectoryName);
        if (utils::CreateFileTreeW(loaderFallbackDirectory))
            return loaderFallbackDirectory;

        return {};
    }

    BML::Behavior::Internal::GraphSource &RequireBehaviorGraph(
        BML::Behavior::Internal::Sessions &sessions) {
        BML::Behavior::Internal::GraphSource *graph = sessions.Graph();
        if (!graph)
            throw std::runtime_error("Behavior graph adapter is unavailable.");
        return *graph;
    }

}

std::atomic<ModContext *> g_ModContext{nullptr};

namespace {
    std::shared_mutex g_ContextLifetimeMutex;
    std::atomic<bool> g_ContextClosing{false};
    thread_local std::size_t g_ContextLeaseDepth = 0;

    bool ValidateDataShareAddress(BML_ModContextHandle ctx,
                                  const void *callbackAddress,
                                  const void *releaseAddress) noexcept {
        if (!ctx || !callbackAddress)
            return false;

        try {
            ModContextLease context;
            if (!context)
                return false;

            auto &loader = context->GetModLoader();
            ModResourceRegistry::OwnerLease lease;
            if (loader.Resources().TryAcquireOwnerLease(ctx, false, lease) != BML_OK)
                return false;

            if (lease.Kind() == OwnerKind::SystemBml || !lease.Mod())
                return false;

            return loader.OwnerOwnsAddress(lease, callbackAddress) &&
                   (!releaseAddress || loader.OwnerOwnsAddress(lease, releaseAddress));
        } catch (...) {
            return false;
        }
    }
}

ModContext *BML_GetModContext() {
    return g_ModContext.load(std::memory_order_acquire);
}

CKContext *BML_GetCKContext() {
    ModContext *context = BML_GetModContext();
    return context ? context->GetCKContext() : nullptr;
}

CKRenderContext *BML_GetRenderContext() {
    ModContext *context = BML_GetModContext();
    return context ? context->GetRenderContext() : nullptr;
}

ModContextLease::ModContextLease() {
    if (g_ContextLeaseDepth == 0)
        m_Lock = std::shared_lock<std::shared_mutex>(g_ContextLifetimeMutex);
    ++g_ContextLeaseDepth;
    if (!g_ContextClosing.load(std::memory_order_acquire))
        m_Context = BML_GetModContext();
}

ModContextLease::~ModContextLease() {
    --g_ContextLeaseDepth;
}

ModContext::ModContext(CKContext *context)
    : m_ObjectRefs(context),
      m_BehaviorPrototypes(BML::Behavior::Internal::MakeCKPrototypeSource(context)),
      m_Behaviors(context, [this](const void *object) {
          if (!object)
              return BML::Behavior::Internal::ObjectRef{};
          const BML_ObjectRef reference = m_ObjectRefs.Issue(
              const_cast<CKObject *>(static_cast<const CKObject *>(object)));
          return BML::Behavior::Internal::ObjectRef{
              reference.Domain, reference.Slot, reference.Generation};
      }, &m_BehaviorPrototypes),
      m_BehaviorSessions(
          m_Behaviors, &m_BehaviorPrototypes,
          BML::Behavior::Internal::MakeCKGraphSource(
              context, m_Behaviors, [this](const void *object) {
                  if (!object)
                      return BML::Behavior::Internal::ObjectRef{};
                  const BML_ObjectRef reference = m_ObjectRefs.Issue(
                      const_cast<CKObject *>(
                          static_cast<const CKObject *>(object)));
                  return BML::Behavior::Internal::ObjectRef{
                      reference.Domain, reference.Slot,
                      reference.Generation};
              })),
      m_BehaviorInstallations(
          context, m_Behaviors, &m_BehaviorPrototypes,
          RequireBehaviorGraph(m_BehaviorSessions),
          [this](const BML::Behavior::Internal::ObjectRef &reference) {
              return m_ObjectRefs.Resolve({
                  reference.Domain, reference.Slot, reference.Generation});
          },
          [this](CKObject *object) {
              const BML_ObjectRef issued = m_ObjectRefs.Issue(object);
              return BML::Behavior::Internal::ObjectRef{
                  issued.Domain, issued.Slot, issued.Generation};
          }),
      m_BehaviorScripts(
          BML::Behavior::Internal::MakeCKScriptWorld(
              context, m_BehaviorInstallations, [this](const void *object) {
                  if (!object)
                      return BML::Behavior::Internal::ObjectRef{};
                  const BML_ObjectRef reference = m_ObjectRefs.Issue(
                      const_cast<CKObject *>(
                          static_cast<const CKObject *>(object)));
                  return BML::Behavior::Internal::ObjectRef{
                      reference.Domain, reference.Slot,
                      reference.Generation};
              }),
          [this](std::string_view name,
                 const BML::Behavior::Internal::ObjectRef &script) {
              const BML::Behavior::Internal::Status status =
                  m_BehaviorInstallations.LoadScript(std::string(name),
                                                     script);
              if (!status && m_Logger)
                  m_Logger->Error(
                      "Failed to publish an authored Behavior Script: %s",
                      status.Message.c_str());
          }),
      m_PhysicsForce(context, m_Behaviors),
#if BML_ENABLE_ANGELSCRIPT
      m_ScriptEngineCalls(m_BehaviorSessions),
#endif
      m_Loader(*this) {
    assert(context != nullptr);
    m_CommandApi = std::make_unique<BML::Api::CommandApi>(*this);
    m_EventApi = std::make_unique<BML::Api::EventApi>(*this);
    m_ImcRuntime.SetResourceRegistry(&m_Loader.Resources());
    m_ImcRuntime.SetCallFrame(&m_Loader.CallFrame());
    m_ImcRuntime.SetCallbackValidator(
        [](void *data, const ModResourceRegistry::OwnerLease &owner,
           const void *address) noexcept {
            return static_cast<ModContext *>(data)->GetModLoader().OwnerOwnsAddress(owner, address);
        },
        this);
    m_Loader.CallFrame().SetOrdinaryCallbackHooks(
        &Overlay::EnterOrdinaryCallbackSuspension,
        &Overlay::LeaveOrdinaryCallbackSuspension);
    m_ImcRuntime.SetOwnerAdmission(
        [](void *data, const ModResourceRegistry::OwnerEntry *entry, bool callback) noexcept {
            if (!entry || !entry->Mod)
                return false;
            auto &ctx = *static_cast<ModContext *>(data);
            if (entry->Kind == OwnerKind::Script && !ctx.IsMainThread())
                return false;
            if (callback)
                return ctx.GetModLoader().CanDispatchOwner(entry->Mod);
            return BML::Api::AcceptsModWork(ctx, *entry->Mod);
        },
        this);
    m_CKContext = context;
    m_Hooks = std::make_unique<HookLifecycle>(*this);
    m_DataShare = DataShareStore::GetInstance("BML");
    if (m_DataShare) m_DataShare->AddRef();
    m_ShellDispatcher = std::make_unique<ShellDispatcher>(*this);
    m_Shell = std::make_unique<BML::Shell::Executor>(*m_ShellDispatcher, &m_ShellEnvironment, &m_ShellEnvironment);
    {
        std::unique_lock<std::shared_mutex> lock(g_ContextLifetimeMutex);
        g_ContextClosing.store(false, std::memory_order_release);
        g_ModContext.store(this, std::memory_order_release);
    }
    DataShareStore::SetResourceRegistry(&m_Loader.Resources());
    DataShareStore::SetCallFrame(&m_Loader.CallFrame());
    DataShareStore::SetAddressValidator(&ValidateDataShareAddress);
}

// The seam between the shell executor and the loader. Every simple command of a
// line comes back through Invoke; captured output is routed by the sink stack.
class ModContext::ShellDispatcher final : public BML::Shell::IDispatcher {
public:
    explicit ShellDispatcher(ModContext &context) : m_Context(context) {}

    int Invoke(const std::vector<std::string> &args, const std::string *input) override {
        return m_Context.InvokeCommandArgs(args, input);
    }

    void WriteError(std::string_view message) override {
        m_Context.WriteShellError(message);
    }

    void PushSink(BML::Shell::OutputSink *sink) override {
        m_Context.m_OutputSinks.push_back(sink);
    }

    void PopSink() override {
        if (!m_Context.m_OutputSinks.empty())
            m_Context.m_OutputSinks.pop_back();
    }

    void LogExecute(std::string_view line) override {
        if (m_Context.m_Logger)
            m_Context.m_Logger->Info("Execute Command: %s", std::string(line).c_str());
    }

private:
    ModContext &m_Context;
};

ModContext::~ModContext() {
    if (!Shutdown())
        std::terminate();
    m_ImcRuntime.SetCallFrame(nullptr);
    m_ImcRuntime.SetResourceRegistry(nullptr);
    DataShareStore::SetResourceRegistry(nullptr);
    m_Loader.CallFrame().SetOrdinaryCallbackHooks(nullptr, nullptr);
    DataShareStore::ClearHostRuntime(&m_Loader.Resources());
    if (m_DataShare) m_DataShare->Release();
    DataShareStore::SetAddressValidator(nullptr);
    DataShareStore::SetCallFrame(nullptr);
    ModContext *expected = this;
    (void) g_ModContext.compare_exchange_strong(expected, nullptr, std::memory_order_release);
}

void ModContext::Destroy(ModContext *context) noexcept {
    if (!context)
        return;

    bool stopped = false;
    try {
        stopped = context->Shutdown();
    } catch (...) {
    }

    if (stopped)
        delete context;
    else
        context->Abandon();
}

void ModContext::SetLifecycleFaultForTest(LifecycleFaultPoint point, int failCount) noexcept {
    m_FaultPoint = point;
    m_FaultRemaining = failCount;
}

void ModContext::ClearLifecycleFaultForTest() noexcept {
    m_FaultPoint = LifecycleFaultPoint::None;
    m_FaultRemaining = 0;
}

bool ModContext::ConsumeFaultForTest(LifecycleFaultPoint point) noexcept {
    if (m_FaultPoint == point && m_FaultRemaining > 0) {
        --m_FaultRemaining;
        if (m_FaultRemaining == 0)
            m_FaultPoint = LifecycleFaultPoint::None;
        return true;
    }
    return false;
}

void ModContext::ClearManagers() noexcept {
    m_AttributeManager = nullptr;
    m_BehaviorManager = nullptr;
    m_CollisionManager = nullptr;
    m_InputManager = nullptr;
    m_MessageManager = nullptr;
    m_PathManager = nullptr;
    m_ParameterManager = nullptr;
    m_RenderManager = nullptr;
    m_SoundManager = nullptr;
    m_TimeManager = nullptr;
    m_ModDataPathRegistry.Clear();
}

bool ModContext::RollbackInit() noexcept {
    m_Inited = false;
    m_InitRollbackPending = true;
    const auto defer = [this](const char *stage) {
        if (m_Logger)
            m_Logger->Error("Initialization rollback deferred at %s", stage);
        return false;
    };
#if BML_ENABLE_ANGELSCRIPT
    if (!BML_UnregisterAngelScriptBindings(this))
        return defer("AngelScript bindings");
    m_ScriptExtensionState.reset();
#endif
    if (m_InitStages.ImGuiPlatform) {
        if (!Overlay::ImGuiShutdownPlatform(m_CKContext))
            return defer("ImGui platform");
        m_InitStages.ImGuiPlatform = false;
    }
    if (m_InitStages.ImGuiContext) {
        if (!Overlay::ImGuiDestroyContext())
            return defer("ImGui context");
        m_InitStages.ImGuiContext = false;
    }
    if (m_InitStages.Hooks) {
        if (!ShutdownHooks())
            return defer("engine hooks");
        m_InitStages.Hooks = false;
    }
    if (m_InitStages.Managers) {
        ClearManagers();
        m_InitStages.Managers = false;
    }
    if (m_InitStages.Onig) {
        onig_end();
        m_InitStages.Onig = false;
    }
    if (m_InitStages.Logger) {
        ShutdownLogger();
        m_InitStages.Logger = false;
    }
    if (m_InitStages.UiFonts) {
        m_UiFonts.reset();
        m_InitStages.UiFonts = false;
    }
    if (m_InitStages.Directories) {
        if (!m_TempDir.empty()) {
            utils::DeleteDirectoryUtf8(m_TempDir);
            m_TempDir.clear();
        }
        m_InitStages.Directories = false;
    }
    m_InitRollbackPending = false;
    return true;
}

bool ModContext::Init() {
    if (IsInited())
        return true;
    if (m_InitRollbackPending && !RollbackInit())
        return false;

    try {
        InitDirectories();
        m_InitStages.Directories = true;

        m_UiFonts = std::make_unique<BML::UI::FontRuntime>(
            utils::CombinePathUtf8(m_LoaderDir, "Fonts"));
        m_InitStages.UiFonts = true;

        InitLogger();
        m_InitStages.Logger = true;

        m_Logger->Info("Initializing Mod Loader Plus version " BML_VERSION);
        m_Logger->Info("Website: https://github.com/doyaGu/BallanceModLoaderPlus");

        LoadShellEnvironment();

#ifdef _DEBUG
        m_Logger->Info("Runtime: %s; loader image: %p", BML_RUNTIME_NAME, ModuleFromAddress(reinterpret_cast<const void *>(&BML_GetModContext)));
#endif

        OnigEncoding encodings[3] = {ONIG_ENCODING_ASCII, ONIG_ENCODING_UTF8, ONIG_ENCODING_UTF16_LE};
        if (ConsumeFaultForTest(LifecycleFaultPoint::InitOnig) ||
            onig_initialize(encodings, sizeof(encodings) / sizeof(encodings[0])) < 0) {
            m_Logger->Error("Failed to initialize regular expression functionality");
            RollbackInit();
            return false;
        }
        m_InitStages.Onig = true;

        if (ConsumeFaultForTest(LifecycleFaultPoint::InitManagers) || !GetManagers()) {
            m_Logger->Error("Failed to get managers");
            ClearManagers();
            RollbackInit();
            return false;
        }
        m_InitStages.Managers = true;

        const bool skipHookInit = ConsumeFaultForTest(LifecycleFaultPoint::InitHooks);
        m_InitStages.Hooks = !skipHookInit;
        if (skipHookInit || !InitHooks()) {
            m_Logger->Error("Failed to initialize hooks");
            RollbackInit();
            return false;
        }

        if (ConsumeFaultForTest(LifecycleFaultPoint::InitImGuiContext) ||
            !Overlay::ImGuiCreateContext()) {
            m_Logger->Error("Failed to create ImGui context");
            RollbackInit();
            return false;
        }
        m_InitStages.ImGuiContext = true;

        const bool skipPlatformInit = ConsumeFaultForTest(LifecycleFaultPoint::InitImGuiPlatform);
        m_InitStages.ImGuiPlatform = !skipPlatformInit;
        if (skipPlatformInit || !Overlay::ImGuiInitPlatform(m_CKContext)) {
            m_Logger->Error("Failed to initialize the ImGui platform backend");
            RollbackInit();
            return false;
        }

        m_Inited = true;
#if BML_ENABLE_ANGELSCRIPT
        BML_TryRegisterAngelScriptBindings(this);
#endif
        return true;
    } catch (const std::exception &e) {
        if (m_Logger)
            m_Logger->Error("Exception during ModContext::Init: %s", e.what());
        RollbackInit();
        return false;
    } catch (...) {
        if (m_Logger)
            m_Logger->Error("Unknown exception during ModContext::Init");
        RollbackInit();
        return false;
    }
}

bool ModContext::Shutdown() {
    const bool hasRuntimeState = IsInited() || m_Services != nullptr ||
                                 m_GameplayTypes != nullptr || m_LoaderContextHandle != 0 ||
                                 m_Loader.AreModsLoaded() || m_Loader.GetModCount() > 0;
    if (hasRuntimeState && !StopRuntime()) {
        if (m_Logger)
            m_Logger->Error("Cannot shut down the runtime Context while Mod teardown is incomplete.");
        return false;
    }

    Overlay::SetFrameProductionBlocked(true);
    if (!Overlay::ImGuiDiscardDrawData()) {
        if (m_Logger)
            m_Logger->Error("Cannot shut down the runtime Context while overlay draw data is still in use.");
        return false;
    }

    if (!CloseApiAccess()) {
        if (m_Logger)
            m_Logger->Error("Cannot shut down the runtime Context while an API call is in progress.");
        return false;
    }

#if BML_ENABLE_ANGELSCRIPT
    if (m_Loader.GetScriptDevTools())
        m_Loader.GetScriptDevTools()->Hide();
    if (!BML_UnregisterAngelScriptBindings(this)) {
        if (m_Logger)
            m_Logger->Error("Cannot shut down the runtime Context while AngelScript bindings remain retained.");
        return false;
    }
    m_ScriptExtensionState.reset();
#endif

    if (!m_ImcRuntime.Shutdown()) {
        if (m_Logger)
            m_Logger->Error("Cannot shut down the runtime Context while IMC callbacks remain active.");
        return false;
    }

    if (ConsumeFaultForTest(LifecycleFaultPoint::ShutdownHooks) || (m_Hooks && !ShutdownHooks())) {
        if (m_Logger)
            m_Logger->Error("Cannot release the runtime Context while a hook is still installed.");
        return false;
    }
    m_InitStages.Hooks = false;

    if (ConsumeFaultForTest(LifecycleFaultPoint::ShutdownImGuiRenderer) ||
        !Overlay::ImGuiShutdownRenderer(m_CKContext)) {
        if (m_Logger)
            m_Logger->Error("Cannot release the runtime Context while the Overlay renderer is still active.");
        return false;
    }

    if (ConsumeFaultForTest(LifecycleFaultPoint::ShutdownImGuiPlatform) ||
        !Overlay::ImGuiShutdownPlatform(m_CKContext)) {
        if (m_Logger)
            m_Logger->Error("Cannot release the runtime Context while an Overlay input callback is still installed.");
        return false;
    }
    m_InitStages.ImGuiPlatform = false;

    if (Overlay::GetImGuiContext() != nullptr && !Overlay::ImGuiDestroyContext()) {
        if (m_Logger)
            m_Logger->Error("Cannot release the runtime Context while the Overlay ImGui context is still active.");
        return false;
    }
    m_InitStages.ImGuiContext = false;

    if (IsInited()) {
        ResetVirtoolsWorld();
        m_GameFonts.Reset();
        if (m_Logger)
            m_Logger->Info("Releasing Mod Loader");
    }

    m_UiFonts.reset();
    m_InitStages.UiFonts = false;

    if (IsInited() || m_InitStages.Managers) {
        m_CKContext = nullptr;
        ClearManagers();
        m_InitStages.Managers = false;
    }

    if (m_InitStages.Directories) {
        if (!m_TempDir.empty()) {
            utils::DeleteDirectoryUtf8(m_TempDir);
            m_TempDir.clear();
        }
        m_InitStages.Directories = false;
    }

    if (m_InitStages.Onig) {
        onig_end();
        m_InitStages.Onig = false;
    }

    if (m_InitStages.Logger) {
        if (m_Logger)
            m_Logger->Info("Goodbye!");
        ShutdownLogger();
        m_InitStages.Logger = false;
    }

    m_Inited = false;
    ModContext *expected = this;
    (void) g_ModContext.compare_exchange_strong(expected, nullptr, std::memory_order_release);
    return true;
}

bool ModContext::StartRuntime() {
    if (!IsInited() || !IsMainThread())
        return false;
    if (AreModsInited() || m_Services || m_GameplayTypes || m_LoaderContextHandle != 0)
        return AreModsInited();

    const auto rollbackServices = [&]() noexcept {
        if (m_Services && m_Services->Stop())
            m_Services.reset();
        if (!m_Services && m_GameplayTypes && m_GameplayTypes->Stop())
            m_GameplayTypes.reset();
        if (!m_GameplayTypes)
            (void) RetireLoaderOwner();
    };

    if (ConsumeFaultForTest(LifecycleFaultPoint::StartRegisterLoaderOwner) ||
        !RegisterLoaderOwner())
        return false;

    try {
        if (ConsumeFaultForTest(LifecycleFaultPoint::StartGameplayTypes))
            throw std::runtime_error("injected GameplayTypeRegistry start failure");
        m_GameplayTypes = std::make_unique<BML::GameplayTypeRegistry>(*this);
        if (!m_GameplayTypes->Start()) {
            rollbackServices();
            return false;
        }
    } catch (const std::exception &e) {
        if (m_Logger)
            m_Logger->Error("Failed to start GameplayTypeRegistry: %s", e.what());
        rollbackServices();
        return false;
    } catch (...) {
        if (m_Logger)
            m_Logger->Error("Failed to start GameplayTypeRegistry due to an unknown exception.");
        rollbackServices();
        return false;
    }

    try {
        if (ConsumeFaultForTest(LifecycleFaultPoint::StartLoaderServices))
            throw std::runtime_error("injected LoaderServices start failure");
        m_Services = std::make_unique<BML::LoaderServices>(*this);
        if (!m_Services->Start()) {
            rollbackServices();
            return false;
        }
    } catch (const std::exception &e) {
        if (m_Logger)
            m_Logger->Error("Failed to start LoaderServices: %s", e.what());
        rollbackServices();
        return false;
    } catch (...) {
        if (m_Logger)
            m_Logger->Error("Failed to start LoaderServices due to an unknown exception.");
        rollbackServices();
        return false;
    }

    if (ConsumeFaultForTest(LifecycleFaultPoint::StartModLoader) || !m_Loader.Start()) {
        if (m_Loader.Stop())
            rollbackServices();
        return false;
    }
    return true;
}

bool ModContext::StopRuntime() {
    if (!IsMainThread()) {
        if (m_Logger)
            m_Logger->Error("ModContext::StopRuntime must run on the game thread.");
        return false;
    }
    if (m_Loader.IsModInvocationActiveOnCurrentThread() ||
        IsCommandInvocationActiveOnCurrentThread() ||
        Overlay::IsImGuiRenderingInFlight()) {
        Overlay::SetFrameProductionBlocked(true);
        if (m_Logger)
            m_Logger->Error("Deferring runtime stop while a callback or overlay render is in flight.");
        return false;
    }

    Overlay::SetFrameProductionBlocked(true);
    if (!Overlay::ImGuiDiscardDrawData()) {
        if (m_Logger)
            m_Logger->Error("Deferring runtime stop because overlay draw data is still in use.");
        return false;
    }

    if (m_Services) {
        auto invocationLock = m_Loader.EnterModCall();
        if (!m_Services->CloseModsMenuForShutdown() && m_Logger) {
            m_Logger->Error(
                "Could not finish Mod Menu shutdown; pending settings may not have been saved.");
        }
    }

    if (!m_Loader.Stop())
        return false;

    if (m_Services) {
        if (ConsumeFaultForTest(LifecycleFaultPoint::StopLoaderServices) || !m_Services->Stop()) {
            if (m_Logger)
                m_Logger->Error("Retaining LoaderServices and dependencies because stop did not complete.");
            return false;
        }
        m_Services.reset();
    }
    if (m_GameplayTypes) {
        if (ConsumeFaultForTest(LifecycleFaultPoint::StopGameplayTypes) || !m_GameplayTypes->Stop()) {
            if (m_Logger)
                m_Logger->Error("Retaining GameplayTypeRegistry and BML owner because stop did not complete.");
            return false;
        }
        m_GameplayTypes.reset();
    }
    if (m_LoaderContextHandle != 0 || m_LoaderOwnerActive.load(std::memory_order_acquire)) {
        if (ConsumeFaultForTest(LifecycleFaultPoint::StopRetireLoaderOwner) || !RetireLoaderOwner()) {
            if (m_Logger)
                m_Logger->Error("Retaining BML owner because loader owner retirement did not complete.");
            return false;
        }
    }
    (void)m_Loader.Resources().PumpFinalReleases();
    return true;
}

bool ModContext::CloseApiAccess() noexcept {
    if (m_ApiAccessClosed)
        return true;
    g_ContextClosing.store(true, std::memory_order_release);
    if (g_ContextLeaseDepth != 0)
        return false;
    try {
        std::unique_lock<std::shared_mutex> lock(g_ContextLifetimeMutex, std::try_to_lock);
        if (!lock.owns_lock())
            return false;
        // Logger still needs the raw Context until the final shutdown message.
        // New API leases see Closing and cannot enter the services being released.
        m_ApiAccessClosed = true;
        return true;
    } catch (...) {
        return false;
    }
}

void ModContext::Abandon() noexcept {
    try {
        if (m_Logger)
            m_Logger->Error("Retaining the runtime Context and Mod DLLs because teardown did not complete.");
    } catch (...) {
    }
    m_Loader.Abandon();
    g_ContextClosing.store(true, std::memory_order_release);
    ModContext *expected = this;
    (void) g_ModContext.compare_exchange_strong(expected, nullptr, std::memory_order_release);
}

namespace {

bool SameCamera(BML_ObjectRef left, BML_ObjectRef right) noexcept {
    return left.Domain == right.Domain && left.Slot == right.Slot &&
           left.Generation == right.Generation;
}

CKCamera *ResolveFovCamera(const BML::ObjectRefs &refs, BML_ObjectRef reference) noexcept {
    auto *object = refs.Resolve(reference);
    if (!object || !CKIsChildClassOf(object->GetClassID(), CKCID_CAMERA))
        return nullptr;
    return static_cast<CKCamera *>(object);
}

} // namespace

int ModContext::SetCameraFovOverride(BML_ModContextHandle owner, std::string_view ownerId,
                                      BML_ObjectRef reference, float fov, float restoreFov) {
    if (!std::isfinite(fov) || !std::isfinite(restoreFov) || fov <= 0.0f || restoreFov <= 0.0f)
        return BML_ERROR_INVALID_PARAMETER;
    auto *camera = ResolveFovCamera(m_ObjectRefs, reference);
    if (!camera)
        return BML_ERROR_OBJECT_INVALID;
    auto matches = [&](const CameraFovOverride &entry) { return SameCamera(entry.Camera, reference); };
    auto entry = std::find_if(m_CameraFovOverrides.begin(), m_CameraFovOverrides.end(), matches);
    if (entry == m_CameraFovOverrides.end()) {
        entry = m_CameraFovOverrides.insert(entry, {reference, owner, std::string(ownerId)});
    } else if (entry->Owner != owner) {
        entry->OwnerId = ownerId;
        entry->Owner = owner;
    }
    camera->SetFov(fov);
    entry->LastFov = camera->GetFov();
    entry->RestoreFov = restoreFov;
    return BML_OK;
}

void ModContext::RestoreCameraFov(const CameraFovOverride &entry) noexcept {
    auto *camera = ResolveFovCamera(m_ObjectRefs, entry.Camera);
    if (camera && camera->GetFov() == entry.LastFov)
        camera->SetFov(entry.RestoreFov);
}

void ModContext::ClearCameraFovOverride(BML_ModContextHandle owner, BML_ObjectRef reference) noexcept {
    auto matches = [&](const CameraFovOverride &entry) {
        return entry.Owner == owner && SameCamera(entry.Camera, reference);
    };
    const auto found = std::find_if(m_CameraFovOverrides.begin(), m_CameraFovOverrides.end(), matches);
    if (found != m_CameraFovOverrides.end()) {
        auto entry = std::move(*found);
        m_CameraFovOverrides.erase(found);
        RestoreCameraFov(entry);
    }
}

void ModContext::RetireCameraFovOverrides(std::string_view ownerId) noexcept {
    std::erase_if(m_CameraFovOverrides, [&](const CameraFovOverride &entry) {
        if (entry.OwnerId != ownerId)
            return false;
        // An ID can also name a fresh activation or a staging capability.
        // The actual writer must have stopped admitting work before retirement.
        BML::ModResourceRegistry::OwnerLease lease;
        const int status = m_Loader.Resources().TryAcquireOwnerLease(entry.Owner, false, lease);
        if (status != BML_ERROR_FROZEN && status != BML_ERROR_INVALID_HANDLE)
            return false;
        RestoreCameraFov(entry);
        return true;
    });
}

void ModContext::ResetVirtoolsWorld() {
    RenderHook::ResetPendingSkip(m_CKContext);
    Overlay::ResetPublishedCaptureSnapshot();
    // Author Releases dropped by the teardown below run once it is done.
    BML::Behavior::Internal::ReleaseScope releases;
    m_GamePhase = GamePhase::FrontEnd;
    // Runtime owners close native state first. Public object references belong
    // to the API seam and are reset only after internal teardown is complete.
#if BML_ENABLE_ANGELSCRIPT
    m_ScriptEngineCalls.Reset();
#endif
    m_PhysicsForce.Reset();
    const BML::Behavior::Internal::Status plans =
        m_BehaviorInstallations.LeaveWorld();
    if (!plans && m_Logger)
        m_Logger->Error("Failed to leave the current Behavior Plan world: %s",
                        plans.Message.c_str());
    m_BehaviorScripts.ResetWorld();
    m_BehaviorInstallations.ResetWorld();
    m_BehaviorSessions.ResetWorld();
    m_BuiApi.Reset();
    // Release callbacks from native teardown have already run or been queued.
    // Resolve only the old world's checked references, immediately before reset.
    for (const auto &entry : m_CameraFovOverrides)
        RestoreCameraFov(entry);
    m_CameraFovOverrides.clear();
    m_ObjectRefs.Reset();
}

void ModContext::VirtoolsObjectsToBeDeleted(const CK_ID *ids, int count) {
    BML::Behavior::Internal::ReleaseScope releases;
    // Runtime owners observe the deletion first; public references are the
    // final observer because they do not participate in native teardown.
    m_PhysicsForce.ObjectsToBeDeleted(ids, count);
    if (ids && count > 0) {
        for (int index = 0; index < count; ++index)
            m_BehaviorScripts.ObjectToBeDeleted(
                static_cast<std::uint32_t>(ids[index]));
    }
    m_BehaviorInstallations.ObjectsToBeDeleted(ids, count);
    // Dropping the target only marks the world dirty. Reconciliation waits for
    // the next Loader frame: Virtools is still inside DeleteObjects here, so a
    // Plan that installed onto the doomed script must not try to reach it, and
    // Installations::Close already succeeds for an installation this pass
    // erased.
    if (ids && count > 0) {
        for (int index = 0; index < count; ++index) {
            m_BehaviorInstallations.RemoveObject(
                BML_OBJECT_DOMAIN_VIRTOOLS,
                static_cast<std::uint32_t>(ids[index]));
        }
    }
    m_BehaviorSessions.ObjectsToBeDeleted(ids, count);
    m_Behaviors.ObjectsToBeDeleted(ids, count);
    if (ids && count > 0) {
        std::erase_if(m_CameraFovOverrides, [&](const CameraFovOverride &entry) {
            return std::find(ids, ids + count, static_cast<CK_ID>(entry.Camera.Slot)) != ids + count;
        });
    }
    m_ObjectRefs.Invalidate(ids, count);
}

void ModContext::BehaviorScriptLoaded(CKBehavior *script) {
    if (!script)
        return;
    BML::Behavior::Internal::ReleaseScope releases;
    const BML_ObjectRef reference = m_ObjectRefs.Issue(script);
    const char *name = script->GetName();
    const BML::Behavior::Internal::Status status =
        m_BehaviorInstallations.LoadScript(
            name ? name : "",
            {reference.Domain, reference.Slot, reference.Generation});
    if (!status && m_Logger)
        m_Logger->Error("Failed to retain a live Behavior script: %s",
                        status.Message.c_str());
}

void ModContext::ProcessVirtoolsFrame() {
    BML::Behavior::Internal::ReleaseScope releases;
    m_BehaviorPrototypes.ProcessFrame();
    m_PhysicsForce.ProcessFrame();
    m_Behaviors.ProcessFrame();
    m_BehaviorSessions.ProcessFrame();
    const BML::Behavior::Internal::Status plans =
        m_BehaviorInstallations.ProcessFrame();
    if (!plans && m_Logger)
        m_Logger->Error("Failed to reconcile Behavior Plans: %s",
                        plans.Message.c_str());
    m_BehaviorScripts.ProcessFrame();
#if BML_ENABLE_ANGELSCRIPT
    m_ScriptEngineCalls.ProcessFrame();
#endif
}

BML::Behavior::Internal::Status ModContext::RetireBehaviorState(
    const std::string &ownerId, BehaviorRetirement mode) noexcept {
    using BML::Behavior::Internal::Error;
    using BML::Behavior::Internal::Status;
    // Every Behavior owner retires through this one sequence. Graph
    // installations go first because Script bodies are installations too,
    // then the Scripts, then the owner's Sessions with their Runs and Watches.
    // Unless a Behavior call encloses this one, the owner's author Releases
    // run before it returns, and the Mod can be unloaded right after. Mod
    // unloading is refused inside a Mod call.
    BML::Behavior::Internal::ReleaseScope releases;
    Status first;
    const auto retire = [&](const char *step, auto &&action) noexcept {
        if (!first && mode == BehaviorRetirement::Unload)
            return;
        Status status;
        bool thrown = false;
        try {
            status = action();
        } catch (...) {
            thrown = true;
            status = Status(Error::InvalidState, CKERR_INVALIDPARAMETER,
                            CKBR_OK, {});
        }
        if (status)
            return;
        if (mode != BehaviorRetirement::Report && m_Logger) {
            if (thrown)
                m_Logger->Error("Failed to retire Behavior %s for Mod %s.",
                                step, ownerId.c_str());
            else
                m_Logger->Error("Failed to retire Behavior %s for Mod %s: %s",
                                step, ownerId.c_str(), status.Message.c_str());
        }
        if (first)
            first = std::move(status);
    };
    retire("edits", [&] {
        return m_BehaviorInstallations.RetireOwner(ownerId);
    });
    retire("Scripts", [&] { return m_BehaviorScripts.RetireOwner(ownerId); });
    retire("sessions", [&] { return m_BehaviorSessions.RetireOwner(ownerId); });
    return first;
}

BML::Behavior::Internal::Status ModContext::RetireBehaviorOwner(
    const std::string &ownerId) {
    using BML::Behavior::Internal::Error;
    using BML::Behavior::Internal::Status;
    if (!IsMainThread()) {
        return Status(Error::WrongThread, CKERR_INVALIDPARAMETER, CKBR_OK,
                      "Behavior owners can only retire on the game thread.");
    }

    return RetireBehaviorState(ownerId, BehaviorRetirement::Report);
}

int ModContext::RegisterCallbackCommand(const void *registrar,
                                        std::shared_ptr<BML::CommandRecord> command) {
    if (!IsMainThread())
        return BML_ERROR_WRONG_THREAD;
    if (!registrar || !command)
        return BML_ERROR_INVALID_PARAMETER;

    auto &info = command->Info;
    std::lock_guard<std::mutex> lock(m_CommandMutex);
    if (m_CommandContext.GetCommandByName(info.Name.c_str()) ||
        (!info.Alias.empty() &&
         (m_CommandContext.GetCommandByName(info.Alias.c_str()) ||
          BML::CommandContext::NormalizeCommandName(info.Name.c_str()) ==
              BML::CommandContext::NormalizeCommandName(info.Alias.c_str()))))
        return BML_ERROR_ALREADY_EXISTS;

    const std::string name = info.Name;
    try {
        return m_CommandContext.RegisterCommand(registrar, std::move(command)) ? BML_OK
                                                                               : BML_ERROR_FAIL;
    } catch (...) {
        (void) m_CommandContext.UnregisterCommand(registrar, name.c_str());
        throw;
    }
}

BML::CommandContext::UnregisterResult ModContext::UnregisterCallbackCommand(
    const void *registrar, const char *name) {
    if (!IsMainThread())
        return BML::CommandContext::UnregisterResult::NotFound;
    std::lock_guard<std::mutex> lock(m_CommandMutex);
    return m_CommandContext.UnregisterCommand(registrar, name);
}

bool ModContext::RetireCallbackCommands(const void *registrar) noexcept {
    if (!registrar || !IsMainThread())
        return false;
    try {
        std::lock_guard<std::mutex> lock(m_CommandMutex);
        m_CommandContext.UnregisterCommands(registrar);
        return true;
    } catch (...) {
        return false;
    }
}

int ModContext::GetCommandCount() const {
    if (!IsMainThread())
        return 0;
    std::lock_guard<std::mutex> lock(m_CommandMutex);
    return static_cast<int>(m_CommandContext.GetCommandCount());
}

BML::CommandRecord *ModContext::FindCommand(const char *name) const {
    if (!IsMainThread())
        return nullptr;
    std::lock_guard<std::mutex> lock(m_CommandMutex);
    return m_CommandContext.GetCommandByName(name);
}

std::vector<BML::CommandContext::CommandInfo> ModContext::GetCommandSnapshot() const {
    if (!IsMainThread())
        return {};
    std::lock_guard<std::mutex> lock(m_CommandMutex);
    return m_CommandContext.GetCommandSnapshot();
}

bool ModContext::GetCommandInfo(int index, BML::CommandContext::CommandInfo &info) const {
    if (!IsMainThread() || index < 0)
        return false;
    std::lock_guard<std::mutex> lock(m_CommandMutex);
    return m_CommandContext.GetCommandInfoByIndex(
        static_cast<std::size_t>(index), info);
}

bool ModContext::FindCommandInfo(
    const char *name, BML::CommandContext::CommandInfo &info) const {
    if (!IsMainThread())
        return false;
    std::lock_guard<std::mutex> lock(m_CommandMutex);
    return m_CommandContext.GetCommandInfoByName(name, info);
}

bool ModContext::SetCommandEnabled(const void *implementation, bool enabled) {
    if (!IsMainThread())
        return false;
    std::lock_guard<std::mutex> lock(m_CommandMutex);
    return m_CommandContext.SetCommandEnabled(implementation, enabled);
}

std::vector<std::string> ModContext::CompleteCommand(
    const char *name, const std::vector<std::string> &args) {
    if (!IsMainThread() || !name || name[0] == '\0')
        return {};

    Overlay::ScopedSuspendUiDraw suspendUiDraw;
    auto invocationLock = m_CommandCallFrame.EnterCall();
    BML::CommandContext::CommandCall call;
    {
        std::lock_guard<std::mutex> lock(m_CommandMutex);
        m_CommandContext.AcquireCommand(name, call);
    }
    std::vector<std::string> completions;
    if (call.Command && call.Info.Enabled)
        completions = call.Command->Complete(this, args);
    m_CommandApi->FlushPending();
    return completions;
}

void ModContext::ExecuteCommand(const char *cmd) {
    if (!cmd || cmd[0] == '\0')
        return;
    ExecuteCommandLine(cmd);
}

int ModContext::ExecuteCommandLine(const char *line) {
    if (!IsMainThread() || !line || !m_Shell)
        return BML::Shell::Status::Failure;

    auto invocationLock = m_CommandCallFrame.EnterCall();
    const int status = m_Shell->Execute(line);
    if (m_ShellEnvironment.IsDirty())
        SaveShellEnvironment();
    return status;
}

int ModContext::InvokeCommandArgs(const std::vector<std::string> &args, const std::string *input) {
    if (!IsMainThread())
        return BML::Shell::Status::Failure;
    if (args.empty() || args[0].empty()) {
        WriteShellError(BML::Shell::FormatError("Error: Empty command"));
        return BML::Shell::Status::Unknown;
    }

    BML::Shell::CommandDispatchScope dispatchScope;
    if (!dispatchScope) {
        WriteShellError(BML::Shell::FormatError("Error: Command dispatch nested too deeply"));
        return BML::Shell::Status::Failure;
    }

    Overlay::ScopedSuspendUiDraw suspendUiDraw;
    auto invocationLock = m_CommandCallFrame.EnterCall();
    BML::CommandContext::CommandCall call;
    {
        std::lock_guard<std::mutex> lock(m_CommandMutex);
        m_CommandContext.AcquireCommand(args[0].c_str(), call);
    }
    if (!call.Command) {
        WriteShellError(BML::Shell::FormatError("Error: Unknown Command " + args[0]));
        return BML::Shell::Status::Unknown;
    }

    if (!call.Info.Enabled) {
        WriteShellError(BML::Shell::FormatError(
            "Error: Command is disabled " + call.Info.Name));
        return BML::Shell::Status::Disabled;
    }

    if (call.Info.Cheat && !IsCheatEnabled()) {
        WriteShellError(BML::Shell::FormatError("Error: Can not execute cheat command " + args[0]));
        return BML::Shell::Status::CheatRefused;
    }

    int status = BML::Shell::Status::Failure;
    try {
        m_EventApi->DispatchCommand(BML_COMMAND_EVENT_PRE, call.Command, args);
        {
            BML::Shell::InvocationScope scope(input);
            call.Command->Execute(this, args);
            status = scope.Status();
        }
        m_EventApi->DispatchCommand(BML_COMMAND_EVENT_POST, call.Command, args);
    } catch (const std::exception &e) {
        m_Logger->Error("Exception executing command '%s': %s", args[0].c_str(), e.what());
        WriteShellError(BML::Shell::FormatError("Error: Command failed - " + std::string(e.what())));
    } catch (...) {
        m_Logger->Error("Unknown exception executing command '%s'", args[0].c_str());
        WriteShellError(BML::Shell::FormatError("Error: Command failed with unknown exception"));
    }
    m_CommandApi->FlushPending();
    return status;
}

void ModContext::WriteShellError(std::string_view message) {
    if (m_Services)
        m_Services->AddIngameMessage(std::string(message).c_str());
}

std::wstring ModContext::GetShellEnvironmentPath() const {
    if (m_LoaderDir.empty())
        return {};
    return utils::CombinePathW(utils::Utf8ToUtf16(m_LoaderDir), kShellStateFileName);
}

void ModContext::LoadShellEnvironment() {
    std::string error;
    if (!m_ShellEnvironment.Load(GetShellEnvironmentPath(), error) && m_Logger)
        m_Logger->Warn("Failed to load the shell state file: %s", error.c_str());
}

void ModContext::SaveShellEnvironment() {
    std::string error;
    if (m_ShellEnvironment.Save(GetShellEnvironmentPath(), error)) {
        m_ShellEnvironment.ClearDirty();
    } else if (m_Logger) {
        m_Logger->Warn("Failed to save the shell state file: %s", error.c_str());
    }
}

::Config *ModContext::AddConfig(std::unique_ptr<::Config> config) {
    if (!config)
        return nullptr;

    ModRecord *mod = config->GetMod();
    if (!mod)
        return nullptr;

    const std::string modId = mod->GetID();
    bool recovered = false;
    for (auto it = m_DetachedConfigs.begin(); it != m_DetachedConfigs.end(); ++it) {
        if ((*it)->GetModID() != modId)
            continue;
        (*it)->AttachMod(mod);
        config = std::move(*it);
        m_DetachedConfigs.erase(it);
        recovered = true;
        break;
    }
    ::Config *rawConfig = config.get();
    if (!recovered)
        LoadConfig(rawConfig);

    std::lock_guard<std::mutex> lock(m_ConfigMutex);
    if (m_ConfigStore.Contains(modId)) {
        if (m_Logger)
            m_Logger->Error("Can not add duplicate config for %s.", modId.c_str());
        return nullptr;
    }
    return m_ConfigStore.Add(modId, mod, std::move(config));
}

bool ModContext::RemoveConfig(::Config *config) {
    if (!config)
        return false;

    ModRecord *mod = config->GetMod();
    if (!mod)
        return false;

    const std::string modId = mod->GetID();
    m_DetachedConfigs.reserve(m_DetachedConfigs.size() + 1);
    std::unique_ptr<::Config> removed;
    {
        std::lock_guard<std::mutex> lock(m_ConfigMutex);
        removed = m_ConfigStore.Remove(modId, mod, config);
        if (!removed)
            return false;
    }

    if (mod->m_Config == config)
        mod->m_Config = nullptr;

    try {
        if (removed->CanSave() && !SaveConfig(removed.get(), !m_Loader.IsShuttingDown()) && m_Logger)
            m_Logger->Error("Failed to save config for mod %s during removal (error %lu)",
                            modId.c_str(), static_cast<unsigned long>(removed->GetSaveError()));
    } catch (const std::exception &e) {
        if (m_Logger)
            m_Logger->Error("Exception while saving config for mod %s during removal: %s",
                            modId.c_str(), e.what());
    } catch (...) {
        if (m_Logger)
            m_Logger->Error("Unknown exception while saving config for mod %s during removal",
                            modId.c_str());
    }

    if (removed->IsDirty()) {
        // All data is host-owned. Keep unsaved values without keeping a Mod's
        // code or callbacks alive, and retry only at an explicit save point.
        removed->DetachMod();
        m_DetachedConfigs.push_back(std::move(removed));
    }
    return true;
}

::Config *ModContext::GetConfig(ModRecord *mod) {
    if (!mod)
        return nullptr;

    std::lock_guard<std::mutex> lock(m_ConfigMutex);
    return m_ConfigStore.Find(mod);
}

bool ModContext::LoadConfig(::Config *config) {
    if (!config)
        return false;

    const std::string &modId = config->GetModID();
    if (modId.empty())
        return false;

    const std::wstring configPath = utils::Utf8ToUtf16(
        utils::CombinePathUtf8(utils::CombinePathUtf8(m_LoaderDir, "Configs"), modId + ".cfg"));
    const bool loaded = config->Load(configPath.c_str());
    if (config->GetLoadStatus() == ::Config::LoadStatus::Failed && m_Logger) {
        m_Logger->Error("Could not load config for mod %s (error %lu). Existing values are preserved; "
                        "missing settings use defaults. Saving is disabled until the file is repaired and reloaded.",
                        config->GetModID().c_str(), static_cast<unsigned long>(config->GetLoadError()));
    }
    return loaded;
}

bool ModContext::SaveConfig(::Config *config, bool snapshotModMetadata) {
    if (!config)
        return false;

    if (snapshotModMetadata)
        config->SnapshotModMetadata();

    const std::string &modId = config->GetModID();
    if (modId.empty())
        return false;

    const std::wstring configPath = utils::Utf8ToUtf16(
        utils::CombinePathUtf8(utils::CombinePathUtf8(m_LoaderDir, "Configs"), modId + ".cfg"));
    return config->Save(configPath.c_str());
}

void ModContext::SnapshotConfigMetadata() {
    std::vector<::Config *> configs;
    {
        std::lock_guard<std::mutex> lock(m_ConfigMutex);
        configs = m_ConfigStore.Snapshot();
    }

    for (::Config *config : configs) {
        if (!config)
            continue;
        try {
            config->SnapshotModMetadata();
        } catch (const std::exception &e) {
            if (m_Logger) {
                m_Logger->Error("Exception while snapshotting config metadata for mod %s: %s",
                                config->GetModID().empty() ? "<unknown>" : config->GetModID().c_str(),
                                e.what());
            }
        } catch (...) {
            if (m_Logger) {
                m_Logger->Error("Unknown exception while snapshotting config metadata for mod %s",
                                config->GetModID().empty() ? "<unknown>" : config->GetModID().c_str());
            }
        }
    }
}

void ModContext::FlushConfigChanges(bool saveAll, bool dispatchNotifications) {
    auto invocationLock = m_Loader.EnterModCall();
    if (saveAll) {
        for (auto it = m_DetachedConfigs.begin(); it != m_DetachedConfigs.end();) {
            bool saved = false;
            try {
                saved = (*it)->CanSave() && SaveConfig(it->get(), false);
            } catch (...) {
            }
            if (saved)
                it = m_DetachedConfigs.erase(it);
            else
                ++it;
        }
    }
    std::vector<::Config *> configs;
    {
        std::lock_guard<std::mutex> lock(m_ConfigMutex);
        configs = m_ConfigStore.Snapshot();
    }

    for (::Config *config : configs) {
        if (!config)
            continue;

        ModRecord *mod = config->GetMod();
        std::vector<::Config::PendingNotification> notifications = config->TakePendingNotifications();
        if (dispatchNotifications && mod) {
            for (const auto &notification : notifications) {
                m_EventApi->DispatchConfig(mod, notification.Category.c_str(),
                                           notification.Key.c_str(), notification.ChangedProperty);
            }
        }

        if (config->TakeSaveRequest(saveAll)) {
            const char *modId = config->GetModID().empty() ? "<unknown>" : config->GetModID().c_str();
            try {
                if (!SaveConfig(config, dispatchNotifications) && m_Logger) {
                    m_Logger->Error("Failed to save config for mod %s (error %lu)",
                                    modId, static_cast<unsigned long>(config->GetSaveError()));
                }
            } catch (const std::exception &e) {
                if (m_Logger) {
                    m_Logger->Error("Exception while saving config for mod %s: %s",
                                    modId, e.what());
                }
            } catch (...) {
                if (m_Logger) {
                    m_Logger->Error("Unknown exception while saving config for mod %s",
                                    modId);
                }
            }
        }
    }

    if (m_Services)
        m_Services->FlushConfig(saveAll, dispatchNotifications);
}

const char *ModContext::GetDirectoryUtf8(DirectoryType type) {
    switch (type) {
    case BML_DIR_WORKING:
        return m_WorkingDir.c_str();
    case BML_DIR_TEMP:
        return m_TempDir.c_str();
    case BML_DIR_GAME:
        return m_GameDir.c_str();
    case BML_DIR_LOADER:
        return m_LoaderDir.c_str();
    case BML_DIR_CONFIG:
        return m_ConfigDir.c_str();
    default:
        break;
    }

    return nullptr;
}


BML_DataShare *ModContext::GetDataShare(const char *name) {
    if (!name || !*name)
        return reinterpret_cast<BML_DataShare *>(m_DataShare);
    return reinterpret_cast<BML_DataShare *>(BML::DataShareStore::GetInstance(name));
}

void ModContext::SetIC(CKBeObject *obj, bool hierarchy) {
    if (!obj)
        return;

    m_CKContext->GetCurrentScene()->SetObjectInitialValue(obj, CKSaveObjectState(obj));

    if (hierarchy) {
        if (CKIsChildClassOf(obj, CKCID_2DENTITY)) {
            auto *entity = (CK2dEntity *) obj;
            for (int i = 0; i < entity->GetChildrenCount(); i++)
                SetIC(entity->GetChild(i), true);
        }
        if (CKIsChildClassOf(obj, CKCID_3DENTITY)) {
            auto *entity = (CK3dEntity *) obj;
            for (int i = 0; i < entity->GetChildrenCount(); i++)
                SetIC(entity->GetChild(i), true);
        }
    }
}

void ModContext::RestoreIC(CKBeObject *obj, bool hierarchy) {
    if (!obj)
        return;

    CKStateChunk *chunk = m_CKContext->GetCurrentScene()->GetObjectInitialValue(obj);
    if (chunk)
        CKReadObjectState(obj, chunk);

    if (hierarchy) {
        if (CKIsChildClassOf(obj, CKCID_2DENTITY)) {
            auto *entity = (CK2dEntity *) obj;
            for (int i = 0; i < entity->GetChildrenCount(); i++)
                RestoreIC(entity->GetChild(i), true);
        }
        if (CKIsChildClassOf(obj, CKCID_3DENTITY)) {
            auto *entity = (CK3dEntity *) obj;
            for (int i = 0; i < entity->GetChildrenCount(); i++)
                RestoreIC(entity->GetChild(i), true);
        }
    }
}

void ModContext::Show(CKBeObject *obj, CK_OBJECT_SHOWOPTION show, bool hierarchy) {
    if (!obj)
        return;

    obj->Show(show);

    if (hierarchy) {
        if (CKIsChildClassOf(obj, CKCID_2DENTITY)) {
            auto *entity = (CK2dEntity *) obj;
            for (int i = 0; i < entity->GetChildrenCount(); i++)
                Show(entity->GetChild(i), show, true);
        }
        if (CKIsChildClassOf(obj, CKCID_3DENTITY)) {
            auto *entity = (CK3dEntity *) obj;
            for (int i = 0; i < entity->GetChildrenCount(); i++)
                Show(entity->GetChild(i), show, true);
        }
    }
}

void ModContext::AddTimer(CKDWORD delay, std::function<void()> callback) {
    if (!CanScheduleTimer())
        return;

    Delay(static_cast<size_t>(delay), callback, m_TimeManager->GetMainTickCount());
}

void ModContext::AddTimerLoop(CKDWORD delay, std::function<bool()> callback) {
    if (!CanScheduleTimer())
        return;

    Interval(static_cast<size_t>(delay), callback, m_TimeManager->GetMainTickCount());
}

void ModContext::AddTimer(float delay, std::function<void()> callback) {
    if (!CanScheduleTimer())
        return;

    Delay(delay / 1000.0f, callback, m_TimeManager->GetAbsoluteTime() / 1000.0f);
}

void ModContext::AddTimerLoop(float delay, std::function<bool()> callback) {
    if (!CanScheduleTimer())
        return;

    Interval(delay / 1000.0f, callback, m_TimeManager->GetAbsoluteTime() / 1000.0f);
}

void ModContext::ExitGame() {
    OnExitGame();
    AddTimer(CKDWORD{1}, [this]() {
#if BML_RUNTIME_SDL
        SDL_Event event{};
        event.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&event);
#else
        // BallancePlayer's engine window dispatches this message to its exit handler.
        constexpr UINT closePlayer = 0x5FA;
        ::PostMessageW(static_cast<HWND>(m_CKContext->GetMainWindow()), closePlayer, 0, 0);
#endif
    });
}

void ModContext::OpenModsMenu() {
    m_Logger->Info("Open Mods Menu");
    if (m_Services)
        m_Services->OpenModsMenu();
}

void ModContext::CloseModsMenu() {
    if (m_Services)
        m_Services->CloseModsMenu();
}

void ModContext::OpenMapMenu() {
    if (m_Services)
        m_Services->OpenMapMenu();
}

void ModContext::CloseMapMenu() {
    if (m_Services)
        m_Services->CloseMapMenu();
}

void ModContext::EnableCheat(bool enable) {
    if (m_CommandContext.SetCheatEnabled(enable)) {
        m_EventApi->DispatchCheat(enable);
    }
}

void ModContext::SendIngameMessage(const char *msg) {
    // While a pipeline stage or a $(...) runs, its output belongs to the shell.
    if (IsMainThread() && !m_OutputSinks.empty()) {
        m_OutputSinks.back()->Write(msg ? msg : "");
        return;
    }
    if (m_Services)
        m_Services->AddIngameMessage(msg ? msg : "");
}

void ModContext::ClearIngameMessages() {
    if (m_Services)
        m_Services->ClearIngameMessages();
}

float ModContext::GetSRScore() {
    return m_Services ? m_Services->GetSRTime() : 0.0f;
}

int ModContext::GetHSScore() {
    int score = 0;
    return ReadBuiltinGameplayHighScore(*this, score) == BML_OK ? score : 0;
}

int ModContext::GetHUD() {
    return m_Services ? m_Services->GetHUD() : 0;
}

int ModContext::GetConfiguredHUD() const {
    return m_Services ? m_Services->GetConfiguredHUD() : 0;
}

int ModContext::GetEffectiveHUD() const {
    return m_Services ? m_Services->GetEffectiveHUD() : 0;
}

void ModContext::SetHUD(int mode) {
    if (m_Services)
        m_Services->SetHUD(mode);
}

bool ModContext::SetHUDElementOverride(std::string_view ownerId, int elementBit, bool visible) {
    return m_Services && m_Services->SetHUDElementOverride(ownerId, elementBit, visible);
}

bool ModContext::ClearHUDElementOverride(std::string_view ownerId, int elementBit) {
    return m_Services && m_Services->ClearHUDElementOverride(ownerId, elementBit);
}

void ModContext::ClearOwnerHUDOverrides(std::string_view ownerId) {
    if (m_Services)
        m_Services->ClearOwnerHUDOverrides(ownerId);
}

void ModContext::StartSRTimer() {
    if (m_Services)
        m_Services->StartSRTimer();
}

void ModContext::PauseSRTimer() {
    if (m_Services)
        m_Services->PauseSRTimer();
}

void ModContext::ResetSRTimer() {
    if (m_Services)
        m_Services->ResetSRTimer();
}

float ModContext::GetSRTime() {
    return m_Services ? m_Services->GetSRTime() : 0.0f;
}

void ModContext::RegisterBallType(const ModRecord &owner, const char *ballFile, const char *ballId, const char *ballName, const char *objName,
                                  float friction, float elasticity, float mass, const char *collGroup,
                                  float linearDamp, float rotDamp, float force, float radius) {
    if (m_GameplayTypes) {
        m_GameplayTypes->RegisterBallType(owner.GetID(), ballFile, ballId,
                                          ballName, objName, friction, elasticity, mass,
                                          collGroup, linearDamp, rotDamp, force, radius);
    }
}

void ModContext::RegisterFloorType(const ModRecord &owner, const char *floorName, float friction, float elasticity, float mass,
                                   const char *collGroup, bool enableColl) {
    if (m_GameplayTypes) {
        m_GameplayTypes->RegisterFloorType(owner.GetID(), floorName, friction,
                                           elasticity, mass, collGroup, enableColl);
    }
}

void ModContext::RegisterModulBall(const ModRecord &owner, const char *modulName, bool fixed, float friction, float elasticity, float mass,
                                   const char *collGroup, bool frozen, bool enableColl, bool calcMassCenter,
                                   float linearDamp, float rotDamp, float radius) {
    if (m_GameplayTypes) {
        m_GameplayTypes->RegisterModulBall(
            owner.GetID(), modulName, fixed, friction, elasticity, mass, collGroup, frozen,
            enableColl, calcMassCenter, linearDamp, rotDamp, radius);
    }
}

void ModContext::RegisterModulConvex(const ModRecord &owner, const char *modulName, bool fixed, float friction, float elasticity, float mass,
                                     const char *collGroup, bool frozen, bool enableColl, bool calcMassCenter,
                                     float linearDamp, float rotDamp) {
    if (m_GameplayTypes) {
        m_GameplayTypes->RegisterModulConvex(owner.GetID(), modulName, fixed,
                                             friction, elasticity, mass, collGroup, frozen,
                                             enableColl, calcMassCenter, linearDamp, rotDamp);
    }
}

void ModContext::RegisterTrafo(const ModRecord &owner, const char *modulName) {
    if (m_GameplayTypes)
        m_GameplayTypes->RegisterTrafo(owner.GetID(), modulName);
}

void ModContext::RegisterModul(const ModRecord &owner, const char *modulName) {
    if (m_GameplayTypes)
        m_GameplayTypes->RegisterModul(owner.GetID(), modulName);
}

void ModContext::OnProcess() {
    if (!IsInited() || !m_TimeManager)
        return;

    BML::DataShareStore::PumpAll();
#if BML_ENABLE_ANGELSCRIPT
    BML_TryRegisterAngelScriptBindings(this);
    m_Loader.ProcessScriptState();
#endif
    m_Loader.Resources().PumpFinalReleases();
    if (!Overlay::IsImGuiFrameActive() && !Overlay::IsImGuiRenderingInFlight())
        m_Loader.ProcessFailedNativeMods();
    m_ImcRuntime.Pump();
    TimerScheduler::ProcessAll(m_TimeManager->GetMainTickCount(),
                               m_TimeManager->GetAbsoluteTime() / 1000.0f);
    m_TimerApi.FinishProcess();
    if (m_Services)
        m_Services->OnProcess();
    if (m_GameplayTypes)
        m_GameplayTypes->OnProcess();
    m_Loader.BroadcastCallback<ModEvent::OnProcess>();
    FlushConfigChanges();
}

void ModContext::OnUiDraw() {
    if (!IsInited() || !Overlay::IsImGuiFrameActive() || Overlay::IsCurrentFrameCorrupted())
        return;

    const ImGuiIO &io = ::ImGui::GetIO();
    const ImGuiViewport *viewport = ::ImGui::GetMainViewport();
    const BML_Vec2 viewportPos = viewport ? BML_Vec2{viewport->Pos.x, viewport->Pos.y} : BML_Vec2{};
    const BML_Vec2 viewportSize = viewport ? BML_Vec2{viewport->Size.x, viewport->Size.y}
                                           : BML_Vec2{io.DisplaySize.x, io.DisplaySize.y};
    const bool wantCaptureMouse = io.WantCaptureMouse;
    const bool wantCaptureKeyboard = io.WantCaptureKeyboard;

    if (m_Services)
        m_Services->OnUiDraw();
    if (m_EventApi && !Overlay::IsCurrentFrameCorrupted()) {
        m_EventApi->DispatchUiDraw(viewportPos, viewportSize, wantCaptureMouse,
                                   wantCaptureKeyboard);
    }
}

void ModContext::OnRender(CKRenderContext *dev) {
    if (!IsInited() || !dev)
        return;

    if (dev == GetRenderContext() && m_Services) {
        m_Services->OnPlayerRender();
    }
    m_Loader.BroadcastCallback<ModEvent::OnRender>(
        static_cast<CK_RENDER_FLAGS>(dev->GetCurrentRenderOptions()));
}

void ModContext::OnLoadGame() {
    DispatchLoadObject("base.cmo", false, "", CKCID_3DOBJECT, true, true, true, false, nullptr,
                       nullptr);

    int scriptCnt = m_CKContext->GetObjectsCountByClassID(CKCID_BEHAVIOR);
    CK_ID *scripts = m_CKContext->GetObjectsListByClassID(CKCID_BEHAVIOR);
    for (int i = 0; i < scriptCnt; i++) {
        auto *behavior = (CKBehavior *) m_CKContext->GetObject(scripts[i]);
        if (behavior->GetType() == CKBEHAVIORTYPE_SCRIPT) {
            DispatchLoadScript("base.cmo", behavior);
        }
    }
}

void ModContext::DispatchLoadObject(const char *filename, CKBOOL isMap, const char *mastername,
                                    CK_CLASSID filterClass, CKBOOL addToScene, CKBOOL reuseMeshes,
                                    CKBOOL reuseMaterials, CKBOOL dynamic, XObjectArray *objArray,
                                    CKObject *masterObject) {
    if (m_Services)
        m_Services->OnLoadObject(filename);
    if (m_GameplayTypes)
        m_GameplayTypes->OnLoadObject(filename, objArray);
    m_EventApi->DispatchLoadObject(
        filename, isMap, mastername, filterClass, addToScene, reuseMeshes, reuseMaterials, dynamic,
        objArray, masterObject);
}

void ModContext::DispatchLoadScript(const char *filename, CKBehavior *behavior) {
    BehaviorScriptLoaded(behavior);
    auto loadWindow = m_BehaviorInstallations.EnterLoadWindow(behavior);
    if (m_Services)
        m_Services->OnLoadScript(behavior);
    if (m_GameplayTypes)
        m_GameplayTypes->OnLoadScript(behavior);
    m_EventApi->DispatchLoadScript(filename, behavior);
}

void ModContext::OnPreStartMenu() {
    if (m_Services)
        m_Services->OnPreStartMenu();
    m_EventApi->DispatchGame(BML_GAME_EVENT_PRE_START_MENU, "PreStartMenu");
}

void ModContext::OnPostStartMenu() {
    if (m_Services)
        m_Services->OnPostStartMenu();
    m_EventApi->DispatchGame(BML_GAME_EVENT_POST_START_MENU, "PostStartMenu");
}

void ModContext::OnExitGame() {
    if (m_Services)
        m_Services->OnExitGame();
    if (m_GameplayTypes)
        m_GameplayTypes->OnExitGame();
    m_EventApi->DispatchGame(BML_GAME_EVENT_EXIT_GAME, "ExitGame");
}

void ModContext::OnPreLoadLevel() {
    if (m_Services)
        m_Services->OnPreLoadLevel();
    m_EventApi->DispatchGame(BML_GAME_EVENT_PRE_LOAD_LEVEL, "PreLoadLevel");
}

void ModContext::OnPostLoadLevel() {
    m_EventApi->DispatchGame(BML_GAME_EVENT_POST_LOAD_LEVEL, "PostLoadLevel");
}

void ModContext::OnStartLevel() {
    m_GamePhase = GamePhase::ActiveLevel;
    if (m_Services)
        m_Services->OnStartLevel();
    m_EventApi->DispatchGame(BML_GAME_EVENT_START_LEVEL, "StartLevel");
}

void ModContext::OnPreResetLevel() {
    m_EventApi->DispatchGame(BML_GAME_EVENT_PRE_RESET_LEVEL, "PreResetLevel");
    m_GamePhase = GamePhase::Transitioning;
}

void ModContext::OnPostResetLevel() {
    m_EventApi->DispatchGame(BML_GAME_EVENT_POST_RESET_LEVEL, "PostResetLevel");
}

void ModContext::OnPauseLevel() {
    if (m_GamePhase == GamePhase::ActiveLevel)
        m_GamePhase = GamePhase::PausedLevel;
    if (m_Services)
        m_Services->OnPauseLevel();
    m_EventApi->DispatchGame(BML_GAME_EVENT_PAUSE_LEVEL, "PauseLevel");
}

void ModContext::OnUnpauseLevel() {
    if (m_GamePhase == GamePhase::PausedLevel)
        m_GamePhase = GamePhase::ActiveLevel;
    if (m_Services)
        m_Services->OnUnpauseLevel();
    m_EventApi->DispatchGame(BML_GAME_EVENT_UNPAUSE_LEVEL, "UnpauseLevel");
}

void ModContext::OnPreExitLevel() {
    m_EventApi->DispatchGame(BML_GAME_EVENT_PRE_EXIT_LEVEL, "PreExitLevel");
}

void ModContext::OnPostExitLevel() {
    m_GamePhase = GamePhase::FrontEnd;
    if (m_Services)
        m_Services->OnPostExitLevel();
    m_EventApi->DispatchGame(BML_GAME_EVENT_POST_EXIT_LEVEL, "PostExitLevel");
}

void ModContext::OnPreNextLevel() {
    m_EventApi->DispatchGame(BML_GAME_EVENT_PRE_NEXT_LEVEL, "PreNextLevel");
}

void ModContext::OnPostNextLevel() {
    m_GamePhase = GamePhase::Transitioning;
    m_EventApi->DispatchGame(BML_GAME_EVENT_POST_NEXT_LEVEL, "PostNextLevel");
}

void ModContext::OnDead() {
    m_GamePhase = GamePhase::FrontEnd;
    m_EventApi->DispatchGame(BML_GAME_EVENT_DEAD, "Dead");
}

void ModContext::OnPreEndLevel() {
    m_EventApi->DispatchGame(BML_GAME_EVENT_PRE_END_LEVEL, "PreEndLevel");
}

void ModContext::OnPostEndLevel() {
    m_GamePhase = GamePhase::FrontEnd;
    m_EventApi->DispatchGame(BML_GAME_EVENT_POST_END_LEVEL, "PostEndLevel");
}

void ModContext::OnCounterActive() {
    if (m_Services)
        m_Services->OnCounterActive();
    m_EventApi->DispatchGame(BML_GAME_EVENT_COUNTER_ACTIVE, "CounterActive");
}

void ModContext::OnCounterInactive() {
    if (m_Services)
        m_Services->OnCounterInactive();
    m_EventApi->DispatchGame(BML_GAME_EVENT_COUNTER_INACTIVE, "CounterInactive");
}

void ModContext::OnBallNavActive() {
    if (m_Services)
        m_Services->OnBallNavActive();
    m_EventApi->DispatchGame(BML_GAME_EVENT_BALL_NAV_ACTIVE, "BallNavActive");
}

void ModContext::OnBallNavInactive() {
    m_EventApi->DispatchGame(BML_GAME_EVENT_BALL_NAV_INACTIVE, "BallNavInactive");
}

void ModContext::OnCamNavActive() {
    m_EventApi->DispatchGame(BML_GAME_EVENT_CAM_NAV_ACTIVE, "CamNavActive");
}

void ModContext::OnCamNavInactive() {
    m_EventApi->DispatchGame(BML_GAME_EVENT_CAM_NAV_INACTIVE, "CamNavInactive");
}

void ModContext::OnBallOff() {
    m_EventApi->DispatchGame(BML_GAME_EVENT_BALL_OFF, "BallOff");
}

void ModContext::OnPreCheckpointReached() {
    m_EventApi->DispatchGame(BML_GAME_EVENT_PRE_CHECKPOINT_REACHED, "PreCheckpoint");
}

void ModContext::OnPostCheckpointReached() {
    m_EventApi->DispatchGame(BML_GAME_EVENT_POST_CHECKPOINT_REACHED, "PostCheckpoint");
}

void ModContext::OnLevelFinish() {
    m_EventApi->DispatchGame(BML_GAME_EVENT_LEVEL_FINISH, "LevelFinish");
    m_GamePhase = GamePhase::Transitioning;
}

void ModContext::OnGameOver() {
    m_EventApi->DispatchGame(BML_GAME_EVENT_GAME_OVER, "GameOver");
}

void ModContext::OnExtraPoint() {
    m_EventApi->DispatchGame(BML_GAME_EVENT_EXTRA_POINT, "ExtraPoint");
}

void ModContext::OnPreSubLife() {
    m_EventApi->DispatchGame(BML_GAME_EVENT_PRE_SUB_LIFE, "PreSubLife");
}

void ModContext::OnPostSubLife() {
    m_EventApi->DispatchGame(BML_GAME_EVENT_POST_SUB_LIFE, "PostSubLife");
}

void ModContext::OnPreLifeUp() {
    m_EventApi->DispatchGame(BML_GAME_EVENT_PRE_LIFE_UP, "PreLifeUp");
}

void ModContext::OnPostLifeUp() {
    m_EventApi->DispatchGame(BML_GAME_EVENT_POST_LIFE_UP, "PostLifeUp");
}

void ModContext::InitDirectories() {
    m_WorkingDir = utils::GetCurrentDirectoryUtf8();
    const std::wstring gameDirW = ResolveGameDirectory(
        utils::GetExecutablePathW(),
        utils::Utf8ToUtf16(BML::Platform::ModulePath(reinterpret_cast<const void *>(&BML_GetModContext))));
    m_GameDir = utils::Utf16ToUtf8(gameDirW);

    // Set up loader directory
    const std::wstring loaderDirW = ResolveLoaderDirectory(gameDirW);
    utils::CreateFileTreeW(loaderDirW);
    m_LoaderDir = utils::Utf16ToUtf8(loaderDirW);

    // Set up temp directory
    const std::wstring tempDirW = CreateInstanceTempDirectory(
        loaderDirW,
        static_cast<unsigned long>(BML::Platform::ProcessId()));
    m_TempDir = utils::Utf16ToUtf8(tempDirW);

    // Set up config directory
    m_ConfigDir = utils::CombinePathUtf8(m_LoaderDir, "Configs");
    utils::CreateFileTreeUtf8(m_ConfigDir);
}

void ModContext::InitLogger() {
    const std::string logfilePath = utils::CombinePathUtf8(m_LoaderDir, "ModLoader.log");
#if BML_RUNTIME_SDL
    m_LogStream = SDL_IOFromFile(logfilePath.c_str(), "wb");
#else
    m_LogStream = _wfopen(utils::Utf8ToUtf16(logfilePath).c_str(), L"wb");
#endif
    auto *logger = new Logger("ModLoader");
    Logger::SetDefault(logger);
    m_Logger = logger;

#ifdef _DEBUG
    AllocConsole();
    freopen("CONOUT$", "w", stdout);
#endif
}

void ModContext::ShutdownLogger() {
#ifdef _DEBUG
    FreeConsole();
#endif

    Logger::SetDefault(nullptr);
    delete m_Logger;
    m_Logger = nullptr;
    if (m_LogStream) {
#if BML_RUNTIME_SDL
        SDL_CloseIO(m_LogStream);
#else
        std::fclose(m_LogStream);
#endif
        m_LogStream = nullptr;
    }
}

bool ModContext::InitHooks() {
    if (!m_Hooks)
        m_Hooks = std::make_unique<HookLifecycle>(*this);
    if (m_Hooks->Attach(m_InputManager)) {
        m_Logger->Info("Engine hooks attached");
        return true;
    }

    m_Logger->Error("Failed to attach engine hooks");
    if (!m_Hooks->Detach())
        m_Logger->Error("Failed to roll back partially attached engine hooks");
    return false;
}

bool ModContext::ShutdownHooks() {
    if (!m_Hooks || m_Hooks->Detach())
        return true;
    if (m_Logger)
        m_Logger->Error("Failed to detach one or more owned engine hooks");
    return false;
}

HookSnapshot ModContext::InspectHooks() const {
    return m_Hooks ? m_Hooks->Inspect() : HookSnapshot{};
}


#if !BML_RUNTIME_SDL
void ModContext::RunPhysicsPostProcess() {
    if (m_Hooks)
        m_Hooks->RunPhysicsPostProcess();
}
#endif

static void ReportRetailWidescreen(Logger &logger) {
#if !BML_RUNTIME_SDL
    switch (RenderHook::GetWidescreenStatus()) {
    case RenderHook::WidescreenStatus::Active:
        logger.Info("Widescreen correction enabled for the retail CK2_3D.dll");
        break;
    case RenderHook::WidescreenStatus::UnsupportedRenderer:
        logger.Warn("Widescreen correction unavailable for this CK2_3D.dll");
        break;
    case RenderHook::WidescreenStatus::HookFailed:
        logger.Warn("Widescreen correction could not install the projection hook");
        break;
    default:
        break;
    }
#else
    (void) logger;
#endif
}

bool ModContext::AttachRenderHook(CKRenderContext *renderContext) {
    if (!m_Hooks || !m_Hooks->AttachRender(renderContext))
        return false;
    if (m_Logger)
        ReportRetailWidescreen(*m_Logger);
    return true;
}

void ModContext::SetWidescreenFix(bool enable) {
    const auto previous = RenderHook::GetWidescreenStatus();
    RenderHook::EnableWidescreenFix(enable);
    if (m_Logger && previous != RenderHook::GetWidescreenStatus())
        ReportRetailWidescreen(*m_Logger);
}

bool ModContext::DetachRenderHook() {
    return !m_Hooks || m_Hooks->DetachRender();
}

bool ModContext::GetManagers() {
    m_AttributeManager = m_CKContext->GetAttributeManager();
    if (m_AttributeManager) {
        m_Logger->Info("Get Attribute Manager pointer %p", static_cast<void *>(m_AttributeManager));
    } else {
        m_Logger->Info("Failed to get Attribute Manager");
        return false;
    }

    m_BehaviorManager = m_CKContext->GetBehaviorManager();
    if (m_BehaviorManager) {
        m_Logger->Info("Get Behavior Manager pointer %p", static_cast<void *>(m_BehaviorManager));
    } else {
        m_Logger->Info("Failed to get Behavior Manager");
        return false;
    }

    m_CollisionManager = (CKCollisionManager *) m_CKContext->GetManagerByGuid(COLLISION_MANAGER_GUID);
    if (m_CollisionManager) {
        m_Logger->Info("Get Collision Manager pointer %p", static_cast<void *>(m_CollisionManager));
    } else {
        m_Logger->Info("Failed to get Collision Manager");
        return false;
    }

    m_InputManager = (CKInputManager *) m_CKContext->GetManagerByGuid(INPUT_MANAGER_GUID);
    if (m_InputManager) {
        m_Logger->Info("Get Input Manager pointer %p", static_cast<void *>(m_InputManager));
    } else {
        m_Logger->Info("Failed to get Input Manager");
        return false;
    }

    m_MessageManager = m_CKContext->GetMessageManager();
    if (m_MessageManager) {
        m_Logger->Info("Get Message Manager pointer %p", static_cast<void *>(m_MessageManager));
    } else {
        m_Logger->Info("Failed to get Message Manager");
        return false;
    }

    m_PathManager = m_CKContext->GetPathManager();
    if (m_PathManager) {
        m_Logger->Info("Get Path Manager pointer %p", static_cast<void *>(m_PathManager));
    } else {
        m_Logger->Info("Failed to get Path Manager");
        return false;
    }

    m_ParameterManager = m_CKContext->GetParameterManager();
    if (m_ParameterManager) {
        m_Logger->Info("Get Parameter Manager pointer %p", static_cast<void *>(m_ParameterManager));
    } else {
        m_Logger->Info("Failed to get Parameter Manager");
        return false;
    }

    m_RenderManager = m_CKContext->GetRenderManager();
    if (m_RenderManager) {
        m_Logger->Info("Get Render Manager pointer %p", static_cast<void *>(m_RenderManager));
    } else {
        m_Logger->Info("Failed to get Render Manager");
        return false;
    }

    m_SoundManager = (CKSoundManager *) m_CKContext->GetManagerByGuid(SOUND_MANAGER_GUID);
    if (m_SoundManager) {
        m_Logger->Info("Get Sound Manager pointer %p", static_cast<void *>(m_SoundManager));
    } else {
        m_Logger->Info("Failed to get Sound Manager");
        return false;
    }

    m_TimeManager = m_CKContext->GetTimeManager();
    if (m_TimeManager) {
        m_Logger->Info("Get Time Manager pointer %p", static_cast<void *>(m_TimeManager));
    } else {
        m_Logger->Info("Failed to get Time Manager");
        return false;
    }

    return true;
}

bool ModContext::RegisterLoaderOwner() noexcept {
    static constexpr const char *kLoaderOwnerId = "BML";
    if (m_Loader.Resources().IssueOwner(kLoaderOwnerId, nullptr, nullptr, 1,
                                        BML::OwnerKind::SystemBml,
                                        m_LoaderContextHandle) != BML_OK) {
        return false;
    }
    if (!RegisterModOwner(kLoaderOwnerId)) {
        (void)m_Loader.Resources().TryRetireOwner(m_LoaderContextHandle);
        m_LoaderContextHandle = 0;
        return false;
    }

#if BML_ENABLE_ANGELSCRIPT
    try {
        const BML::Behavior::Internal::Status opened = m_ScriptEngineCalls.Open(kLoaderOwnerId);
        if (opened) {
            m_LoaderOwnerActive.store(true, std::memory_order_release);
            return true;
        }
        if (m_Logger)
            m_Logger->Error("Loader registration failed: cannot open the Loader Behavior Session: %s",
                            opened.Message.c_str());
    } catch (...) {
        if (m_Logger)
            m_Logger->Error("Loader registration failed: cannot open the Loader Behavior Session.");
    }
    RetireFailedModOwner(kLoaderOwnerId);
    (void)m_Loader.Resources().TryRetireOwner(m_LoaderContextHandle);
    m_LoaderContextHandle = 0;
    return false;
#else
    m_LoaderOwnerActive.store(true, std::memory_order_release);
    return true;
#endif
}

bool ModContext::RetireLoaderOwner() noexcept {
    if (m_LoaderContextHandle == 0 && !m_LoaderOwnerActive.load(std::memory_order_acquire))
        return true;
    m_LoaderOwnerActive.store(false, std::memory_order_release);
    if (m_LoaderContextHandle != 0)
        m_Loader.Resources().FreezeOwner(m_LoaderContextHandle);
#if BML_ENABLE_ANGELSCRIPT
    m_ScriptEngineCalls.Reset();
#endif
    if (!RetireBehaviorState("BML", BehaviorRetirement::Unload))
        return false;
    if (m_EventApi && !m_EventApi->CleanupOwner("BML"))
        return false;
    BML::DataShareStore::RetireOwnerById("BML");
    (void)m_Loader.Resources().PumpFinalReleases();
    if (m_LoaderContextHandle != 0) {
        if (m_Loader.Resources().TryRetireOwner(m_LoaderContextHandle) != BML_OK)
            return false;
        m_LoaderContextHandle = 0;
    }
    return true;
}

bool ModContext::RegisterModOwner(const std::string &ownerId) noexcept {
    try {
        if (m_BehaviorSessions.RegisterOwner(ownerId) == 0) {
            if (m_Logger)
                m_Logger->Error("Mod registration failed: cannot register Behavior owner %s.", ownerId.c_str());
            return false;
        }
    } catch (...) {
        if (m_Logger)
            m_Logger->Error("Mod registration failed: cannot register Behavior owner %s.", ownerId.c_str());
        return false;
    }

    return true;
}

void ModContext::StopModWork(ModRecord *owner) noexcept {
    try {
        if (owner) {
            m_BehaviorSessions.StopOwnerAdmission(owner->GetID());
            m_Loader.Resources().FreezeOwnerById(owner->GetID());
            if (IsMainThread())
                RetireCameraFovOverrides(owner->GetID());
        }
    } catch (...) {
    }
}

void ModContext::RetireFailedModOwner(const std::string &ownerId) noexcept {
    RetireCameraFovOverrides(ownerId);
    if (m_EventApi)
        (void)m_EventApi->CleanupOwner(ownerId);
    BML::DataShareStore::RetireOwnerById(ownerId);
    (void) RetireBehaviorState(ownerId, BehaviorRetirement::Report);
}

bool ModContext::PrepareModUnload(const std::string &ownerId) {
    RetireCameraFovOverrides(ownerId);
    // 1. Retire Behavior state first: Installations -> Scripts -> Sessions/Runs/Watches.
    if (!RetireBehaviorState(ownerId, BehaviorRetirement::Unload))
        return false;

    // 2. Drain Command, Event, IMC, UI/ModMenu, GameplayTypes, DataShare, Interfaces, Timer, Input, Bui.
    bool cleaned = CleanupModRegistrations(ownerId);
    if (auto *owner = m_Loader.FindMod(ownerId.c_str())) {
        if (!m_TimerApi.CleanupOwner(*owner))
            cleaned = false;
        m_InputApi.CleanupOwner(*this, *owner);
        m_BuiApi.CleanupOwner(*owner);
    }
    (void)m_Loader.Resources().PumpFinalReleases();
    return cleaned;
}

bool ModContext::CleanupModRegistrations(const std::string &ownerId) noexcept {
    bool cleaned = true;
    if (m_CommandApi && !m_CommandApi->CleanupOwner(ownerId))
        cleaned = false;
    if (m_EventApi && !m_EventApi->CleanupOwner(ownerId))
        cleaned = false;

    try {
        if (!m_ImcRuntime.CleanupOwner(ownerId))
            cleaned = false;
    } catch (...) {
        if (m_Logger)
            m_Logger->Error("Failed to clean IMC state for Mod %s.", ownerId.c_str());
        cleaned = false;
    }

    try {
        m_ModMenuPages.RemoveOwner(ownerId);
    } catch (...) {
        if (m_Logger) {
            m_Logger->Error("Failed to clean Mod Menu state for Mod %s.",
                            ownerId.c_str());
        }
        cleaned = false;
    }

    try {
        ClearOwnerHUDOverrides(ownerId);
    } catch (...) {
        cleaned = false;
    }

    if (m_GameplayTypes) {
        try {
            m_GameplayTypes->CleanupOwner(ownerId);
        } catch (...) {
            cleaned = false;
        }
    }

    BML::DataShareStore::RetireOwnerById(ownerId);
    BML::Api::UnregisterInterfacesForOwner(ownerId);
    return cleaned;
}

void ModContext::RetireModBehaviorState(const std::string &ownerId) noexcept {
    (void) RetireBehaviorState(ownerId, BehaviorRetirement::Log);
}

void ModContext::CleanupModState(const std::string &ownerId) noexcept {
    RetireModBehaviorState(ownerId);
    (void) CleanupModRegistrations(ownerId);
}

bool ModContext::UnregisterNativeCommands(const void *module) noexcept {
    if (!module)
        return true;
    if (m_CommandCallFrame.IsCallActiveOnCurrentThread())
        return false;
    try {
        std::lock_guard<std::mutex> lock(m_CommandMutex);
        m_CommandContext.UnregisterCommands(module);
        return true;
    } catch (...) {
        return false;
    }
}

void ModContext::ClearCommands() {
    std::lock_guard<std::mutex> lock(m_CommandMutex);
    m_CommandContext.ClearCommands();
}

void ModContext::SetModDataPath(const ModRecord *mod, const std::string &rootUtf8) {
    m_ModDataPathRegistry.Set(
        m_PathManager, mod, rootUtf8, [this](const std::string &message) {
            if (m_Logger)
                m_Logger->Error("%s", message.c_str());
        });
}

void ModContext::RemoveModDataPath(const ModRecord *mod) {
    m_ModDataPathRegistry.Remove(m_PathManager, mod);
}

#if BML_ENABLE_ANGELSCRIPT
BML::ScriptExtensionState &ModContext::EnsureScriptExtensionState() {
    if (!m_ScriptExtensionState)
        m_ScriptExtensionState = std::make_shared<BML::ScriptExtensionState>();
    m_ScriptExtensionState->Host = this;
    return *m_ScriptExtensionState;
}

bool ModContext::IsAngelScriptExtensionRegistered() const {
    return m_ScriptExtensionState && m_ScriptExtensionState->ExtensionRegistered;
}

bool ModContext::AreAngelScriptBindingsRegistered() const {
    return m_ScriptExtensionState && m_ScriptExtensionState->BindingsActive;
}
#endif

bool ModContext::CanScheduleTimer() const {
    return IsInited() && m_TimeManager != nullptr && !m_Loader.IsShuttingDown();
}

void ModContext::WriteLogLine(const std::string &line) {
    if (m_LogStream) {
#if BML_RUNTIME_SDL
        SDL_WriteIO(m_LogStream, line.data(), line.size());
        SDL_WriteIO(m_LogStream, "\n", 1);
        SDL_FlushIO(m_LogStream);
#else
        std::fwrite(line.data(), 1, line.size(), m_LogStream);
        std::fputc('\n', m_LogStream);
        std::fflush(m_LogStream);
#endif
    }
#ifdef _DEBUG
    std::fprintf(stdout, "%s\n", line.c_str());
#endif
}
