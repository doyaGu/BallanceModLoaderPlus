#include "BML/BML.h"
#include "BML/Command.h"
#include "BML/Config.h"
#include "BML/Events.h"
#include "BML/Mod.hpp"
#include "BML/Timer.h"

#include "CKAll.h"

#include "Api/EventApi.h"
#include "Behavior/Callback.h"
#include "Behavior/Sessions.h"
#include "Behavior/Watch.h"
#include "Config/Config.h"
#include "Loader/LoaderServices.h"
#include "Loader/ModContext.h"
#include "Loader/ModLoader.h"
#include "Loader/ModManager.h"
#include "Loader/ModRecord.h"
#include "Loader/NativeMod.h"
#include "Platform/Module.h"
#include "UI/Overlay.h"
#include "imgui.h"

#include "AngelScript/AngelScriptBindings.h"
#if BML_ENABLE_ANGELSCRIPT
#include "AngelScript/ScriptMod.h"
#include "AngelScript/ScriptModEntryScanner.h"
#include "Utils/StringUtils.h"
#endif

#include <gtest/gtest.h>
#define ONIG_ESCAPE_REGEX_T_COLLISION
#include <oniguruma.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

std::atomic<std::uint64_t> g_TempCounter{1};

class CKEngineEnvironment final : public ::testing::Environment {
public:
    void SetUp() override {
        ASSERT_EQ(CK_OK, CKStartUp());
#if BML_ENABLE_ANGELSCRIPT && defined(BML_TEST_ANGELSCRIPT_PLUGIN_PATH)
        CKPluginManager *plugins = CKGetPluginManager();
        ASSERT_NE(nullptr, plugins);
        const std::string pluginPath = BML_TEST_ANGELSCRIPT_PLUGIN_PATH;
        if (std::filesystem::exists(pluginPath)) {
            ASSERT_EQ(CK_OK, plugins->RegisterPlugin(const_cast<char *>(pluginPath.c_str())));
        }
#endif
    }

    void TearDown() override {
        CKShutdown();
    }
};

const ::testing::Environment *const g_CkEnv =
    ::testing::AddGlobalTestEnvironment(new CKEngineEnvironment);

class TestModManager final : public ModManager {
public:
    explicit TestModManager(CKContext *ctx) : ModManager(ctx) {}

    ModContext *Context() const noexcept { return m_ModContext; }
    bool StartRuntimeForTest() { return StartRuntime(); }
    bool StartAttachedRuntimeForTest() {
        return StartAttachedRuntime(reinterpret_cast<CKRenderContext *>(0x1));
    }
    bool StopRuntimeForTest() { return StopRuntime(); }
    CKRenderContext *RenderContextForTest() const noexcept { return m_RenderContext; }
    void SetRenderContextForTest(CKRenderContext *rc) noexcept { m_RenderContext = rc; }
};

class LifecycleHostFixture {
public:
    void SetUpRaw() {
        m_PreviousCwd = std::filesystem::current_path();
        const auto id = g_TempCounter.fetch_add(1, std::memory_order_relaxed);
        m_WorkDir = std::filesystem::temp_directory_path() /
                    ("bml_host_lifecycle_" + std::to_string(id));
        std::filesystem::remove_all(m_WorkDir);
        std::filesystem::create_directories(m_WorkDir);
        std::filesystem::current_path(m_WorkDir);

        ASSERT_EQ(CK_OK, CKCreateContext(&m_CK, nullptr, 0, 0));
        ASSERT_NE(m_CK, nullptr);

        m_Manager = new TestModManager(m_CK);
        ASSERT_NE(m_Manager, nullptr);
        ASSERT_NE(m_Manager->Context(), nullptr);
    }

    void SetUpHeadless(bool startRuntime = true, bool isolatedLoader = false) {
        SetUpRaw();
        OnigEncoding encodings[3] = {
            ONIG_ENCODING_ASCII, ONIG_ENCODING_UTF8, ONIG_ENCODING_UTF16_LE};
        ASSERT_GE(onig_initialize(encodings, 3), 0);
        m_OnigOwned = true;

        ASSERT_TRUE(m_Manager->Context()->PrepareHeadlessHostForTest(
            isolatedLoader ? m_WorkDir.wstring() : std::wstring()));
        m_Manager->Context()->SetTimeManagerForTest(m_CK->GetTimeManager());
        ASSERT_NE(Overlay::ImGuiCreateContext(), nullptr);
        if (startRuntime) {
            Overlay::ImGuiContextScope imguiScope;
            ASSERT_TRUE(m_Manager->Context()->StartRuntime());
        }
    }

    ~LifecycleHostFixture() { TearDown(); }

    void TearDown() {
        if (m_TornDown)
            return;
        m_TornDown = true;
        Overlay::SetFrameProductionBlocked(false);
        if (m_Manager) {
            if (auto *ctx = m_Manager->Context()) {
                ctx->ClearLifecycleFaultForTest();
                (void) ctx->Shutdown();
            }
        }
        if (m_OnigOwned) {
            onig_end();
            m_OnigOwned = false;
        }
        if (m_CK) {
            CKCloseContext(m_CK);
            m_CK = nullptr;
            m_Manager = nullptr;
        }
        if (!m_PreviousCwd.empty()) {
            std::error_code ec;
            std::filesystem::current_path(m_PreviousCwd, ec);
        }
        if (!m_WorkDir.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(m_WorkDir, ec);
        }
    }

    ModContext &Host() { return *m_Manager->Context(); }
    ModLoader &Loader() { return m_Manager->Context()->GetModLoader(); }
    TestModManager &Manager() { return *m_Manager; }
    CKContext *CK() { return m_CK; }
    const std::filesystem::path &WorkDir() const { return m_WorkDir; }

    static std::shared_ptr<void> SelfModuleHandle() {
        const void *mod = BML::Platform::ModuleFromAddress(
            reinterpret_cast<const void *>(&SelfModuleHandle));
        return std::shared_ptr<void>(const_cast<void *>(mod), [](void *) {});
    }

    struct RegisteredNative {
        ModRecord *Record = nullptr;
        NativeMod *Native = nullptr;
    };

    RegisteredNative RegisterNativeOnly(const BML_ModInterfaceV2 *api) {
        std::string diag;
        auto native = NativeMod::Query(&Host(), api, diag);
        EXPECT_NE(native, nullptr) << diag;
        if (!native)
            return {};
        NativeMod *rawNative = native.get();
        ModRecord *record = &native->Registration();
        for (const auto &dep : native->Dependencies())
            EXPECT_EQ(BML_OK, Loader().RegisterDependencyForTest(record, dep));
        EXPECT_TRUE(Loader().RegisterModForTest(record, SelfModuleHandle()));
        Loader().AttachNativeModForTest(record, std::move(native));
        return {record, rawNative};
    }

    struct InstalledNative {
        ModRecord *Record = nullptr;
        NativeMod *Native = nullptr;
        BML_ModContextHandle Context = 0;
    };

    InstalledNative InstallAndActivateNative(const BML_ModInterfaceV2 *api) {
        auto reg = RegisterNativeOnly(api);
        if (!reg.Record || !reg.Native)
            return {};
        BML_ModContextHandle ctx = Loader().IssueModContext(reg.Record);
        EXPECT_NE(ctx, 0u);
        {
            auto invocation = Loader().EnterModCall();
            EXPECT_EQ(BML_OK, reg.Native->Create(ctx));
            EXPECT_EQ(BML_OK, reg.Native->Load());
        }
        Loader().AddActiveModForTest(reg.Record);
        return {reg.Record, reg.Native, ctx};
    }

private:
    CKContext *m_CK = nullptr;
    TestModManager *m_Manager = nullptr;
    std::filesystem::path m_PreviousCwd;
    std::filesystem::path m_WorkDir;
    bool m_OnigOwned = false;
    bool m_TornDown = false;
};

int BML_CDECL NoOpCommandExecute(void *, const BML_CommandInvocation *) {
    return 0;
}

int BML_CDECL NoOpGameEvent(void *, BML_ModContextHandle, const BML_GameEventPayload *) {
    return BML_OK;
}

int BML_CDECL NoOpTimerCallback(void *, BML_ModContextHandle, const BML_TimerEvent *,
                                uint32_t *keepRunning) {
    if (keepRunning)
        *keepRunning = 1;
    return BML_OK;
}

// ============================================================================
// 1. Init() fault injection rolls back only completed stages in reverse order.
// ============================================================================
TEST(HostLifecycleTest, InitFaultInjectionRollsBackOnlyCompletedStagesAndAllowsCleanRetry) {
    LifecycleHostFixture fixture;
    fixture.SetUpRaw();
    ModContext &host = fixture.Host();

    const ModContext::LifecycleFaultPoint initFaults[] = {
        ModContext::LifecycleFaultPoint::InitOnig,
        ModContext::LifecycleFaultPoint::InitManagers,
        ModContext::LifecycleFaultPoint::InitHooks,
        ModContext::LifecycleFaultPoint::InitImGuiContext,
        ModContext::LifecycleFaultPoint::InitImGuiPlatform,
    };

    for (const auto point : initFaults) {
        host.SetLifecycleFaultForTest(point);
        EXPECT_FALSE(host.Init());
        EXPECT_FALSE(host.IsInited());
        EXPECT_FALSE(host.HasUiFontsForTest());
        EXPECT_EQ(host.GetLogger(), nullptr);
        EXPECT_FALSE(host.HasManagersForTest());
        EXPECT_EQ(Overlay::GetImGuiContext(), nullptr);
        EXPECT_FALSE(Overlay::IsPlatformInitializedForTest());
        const HookSnapshot hooks = host.InspectHooks();
        EXPECT_FALSE(hooks.Input);
        EXPECT_FALSE(hooks.ObjectLoad);
        EXPECT_FALSE(hooks.Physicalize);
    }

    // Without an injected fault, Shutdown() on the uninitialized/rolled-back host succeeds.
    EXPECT_TRUE(host.Shutdown());
}

// ============================================================================
// 2. StartRuntime() fault injection unwinds strictly in reverse order and retries cleanly.
// ============================================================================
TEST(HostLifecycleTest, StartRuntimeFaultInjectionUnwindsInReverseOrderAndRetriesCleanly) {
    LifecycleHostFixture fixture;
    fixture.SetUpHeadless(/*startRuntime=*/false);
    ModContext &host = fixture.Host();

    const ModContext::LifecycleFaultPoint startFaults[] = {
        ModContext::LifecycleFaultPoint::StartRegisterLoaderOwner,
        ModContext::LifecycleFaultPoint::StartGameplayTypes,
        ModContext::LifecycleFaultPoint::StartLoaderServices,
        ModContext::LifecycleFaultPoint::StartModLoader,
    };

    for (const auto point : startFaults) {
        host.SetLifecycleFaultForTest(point);
        {
            Overlay::ImGuiContextScope imguiScope;
            EXPECT_FALSE(host.StartRuntime());
        }
        EXPECT_EQ(host.LoaderContextHandle(), 0u);
        EXPECT_FALSE(host.IsLoaderOwnerActive());
        EXPECT_EQ(host.GetGameplayTypeRegistry(), nullptr);
        EXPECT_EQ(host.GetLoaderServices(), nullptr);
        EXPECT_FALSE(host.AreModsLoaded());
        EXPECT_FALSE(host.AreModsInited());
        EXPECT_EQ(host.GetCommandCount(), 0);
        {
            Overlay::ImGuiContextScope imguiScope;
            ASSERT_TRUE(imguiScope.IsActive());
            const char *logFilename = ImGui::GetIO().LogFilename;
            if (point == ModContext::LifecycleFaultPoint::StartModLoader) {
                EXPECT_EQ(logFilename, nullptr);
            } else {
                EXPECT_TRUE(logFilename == nullptr ||
                            std::string_view(logFilename) == "imgui_log.txt");
            }
        }
    }

    // Retry with no injected fault succeeds cleanly.
    {
        Overlay::ImGuiContextScope imguiScope;
        EXPECT_TRUE(host.StartRuntime());
    }
    EXPECT_NE(host.LoaderContextHandle(), 0u);
    EXPECT_TRUE(host.IsLoaderOwnerActive());
    EXPECT_NE(host.GetGameplayTypeRegistry(), nullptr);
    EXPECT_NE(host.GetLoaderServices(), nullptr);
    EXPECT_NE(host.FindCommand("bml"), nullptr);
    EXPECT_NE(host.FindCommand("map"), nullptr);
    {
        Overlay::ImGuiContextScope imguiScope;
        ASSERT_TRUE(imguiScope.IsActive());
        EXPECT_NE(ImGui::GetIO().LogFilename, nullptr);
    }

    // StopRuntime retires LoaderServices (including CustomMaps "map" and ImGui LogFilename),
    // GameplayTypeRegistry, and the private "BML" owner.
    EXPECT_TRUE(host.StopRuntime());
    EXPECT_EQ(host.GetLoaderServices(), nullptr);
    EXPECT_EQ(host.GetGameplayTypeRegistry(), nullptr);
    EXPECT_EQ(host.LoaderContextHandle(), 0u);
    EXPECT_FALSE(host.IsLoaderOwnerActive());
    EXPECT_EQ(host.GetCommandCount(), 0);
    {
        Overlay::ImGuiContextScope imguiScope;
        ASSERT_TRUE(imguiScope.IsActive());
        EXPECT_EQ(ImGui::GetIO().LogFilename, nullptr);
    }
}

// ============================================================================
// 3. Partial activation failure unwinds consumer before provider with zero leaks.
// ============================================================================
struct ActivationRollbackState {
    std::vector<std::string> Trace;
    const BML_EventInterface *Events = nullptr;
    const BML_CommandInterfaceV2 *Commands = nullptr;
    const BML_TimerInterface *Timers = nullptr;
};

static ActivationRollbackState *g_RollbackState = nullptr;

static void BML_CDECL RollbackProviderRelease(void *) {
    if (g_RollbackState)
        g_RollbackState->Trace.push_back("provider:event_release");
}

static void BML_CDECL RollbackConsumerRelease(void *) {
    if (g_RollbackState)
        g_RollbackState->Trace.push_back("consumer:event_release");
}

static void BML_CDECL RollbackConsumerTimerRelease(void *) {
    if (g_RollbackState)
        g_RollbackState->Trace.push_back("consumer:timer_release");
}

static int BML_CDECL RollbackProviderCreate(BML_ModContextHandle, void **out) {
    *out = new int(1);
    return BML_OK;
}

static void BML_CDECL RollbackProviderDestroy(void *instance) {
    if (g_RollbackState)
        g_RollbackState->Trace.push_back("provider:destroy");
    delete static_cast<int *>(instance);
}

static int BML_CDECL RollbackProviderOnLoad(void *, BML_ModContextHandle ctx) {
    if (g_RollbackState)
        g_RollbackState->Trace.push_back("provider:load");
    BML_GameEventSubscription sub{};
    sub.StructSize = sizeof(sub);
    sub.Event = BML_GAME_EVENT_START_LEVEL;
    sub.Callback = &NoOpGameEvent;
    sub.Release = &RollbackProviderRelease;
    BML_EventHandle handle = 0;
    EXPECT_EQ(BML_OK, g_RollbackState->Events->SubscribeGame(ctx, &sub, &handle));

    BML_CommandDefinition cmd{};
    cmd.StructSize = sizeof(cmd);
    cmd.Name = "rollback_provider_cmd";
    cmd.Execute = &NoOpCommandExecute;
    BML_CommandHandle cmdHandle = 0;
    EXPECT_EQ(BML_OK, g_RollbackState->Commands->Register(ctx, &cmd, &cmdHandle));
    return BML_OK;
}

static int BML_CDECL RollbackProviderOnUnload(void *, BML_ModContextHandle) {
    if (g_RollbackState)
        g_RollbackState->Trace.push_back("provider:unload");
    return BML_OK;
}

static int BML_CDECL RollbackConsumerCreate(BML_ModContextHandle, void **out) {
    *out = new int(2);
    return BML_OK;
}

static void BML_CDECL RollbackConsumerDestroy(void *instance) {
    if (g_RollbackState)
        g_RollbackState->Trace.push_back("consumer:destroy");
    delete static_cast<int *>(instance);
}

static int BML_CDECL RollbackConsumerOnLoad(void *, BML_ModContextHandle ctx) {
    if (g_RollbackState)
        g_RollbackState->Trace.push_back("consumer:load");
    BML_GameEventSubscription sub{};
    sub.StructSize = sizeof(sub);
    sub.Event = BML_GAME_EVENT_START_LEVEL;
    sub.Callback = &NoOpGameEvent;
    sub.Release = &RollbackConsumerRelease;
    BML_EventHandle handle = 0;
    EXPECT_EQ(BML_OK, g_RollbackState->Events->SubscribeGame(ctx, &sub, &handle));

    BML_CommandDefinition cmd{};
    cmd.StructSize = sizeof(cmd);
    cmd.Name = "rollback_consumer_cmd";
    cmd.Execute = &NoOpCommandExecute;
    BML_CommandHandle cmdHandle = 0;
    EXPECT_EQ(BML_OK, g_RollbackState->Commands->Register(ctx, &cmd, &cmdHandle));

    BML_TimerDefinition timer{sizeof(BML_TimerDefinition)};
    timer.Name = "activation_rollback_timer";
    timer.DelayTicks = 100;
    BML_TimerHandle timerHandle = 0;
    EXPECT_EQ(BML_OK, g_RollbackState->Timers->Register(
        ctx, &timer,
        [](void *, BML_ModContextHandle, const BML_TimerEvent *, uint32_t *) { return BML_OK; },
        nullptr, &RollbackConsumerTimerRelease, &timerHandle));

    // Throwing during OnLoad triggers RollbackModActivation() while provider is already active.
    throw std::runtime_error("consumer activation failure");
}

static int BML_CDECL RollbackConsumerOnUnload(void *, BML_ModContextHandle) {
    if (g_RollbackState)
        g_RollbackState->Trace.push_back("consumer:unload");
    return BML_OK;
}

TEST(HostLifecycleTest, PartialActivationFailureUnwindsConsumerBeforeProviderWithZeroLeaks) {
    LifecycleHostFixture fixture;
    fixture.SetUpHeadless(/*startRuntime=*/true);
    ModContext &host = fixture.Host();
    ModLoader &loader = fixture.Loader();

    // Stop initial empty ModLoader so we can register synthetic mods and run InitMods().
    ASSERT_TRUE(loader.Stop());

    ActivationRollbackState state;
    const void *rawEvents = nullptr;
    const void *rawCommands = nullptr;
    ASSERT_EQ(BML_OK, BML_GetInterface(BML_EVENT_INTERFACE_ID, BML_EVENT_INTERFACE_MAJOR, &rawEvents));
    ASSERT_EQ(BML_OK, BML_GetInterface(BML_COMMAND_INTERFACE_ID, BML_COMMAND_INTERFACE_MAJOR, &rawCommands));
    state.Events = static_cast<const BML_EventInterface *>(rawEvents);
    state.Commands = static_cast<const BML_CommandInterfaceV2 *>(rawCommands);
    const void *rawTimers = nullptr;
    ASSERT_EQ(BML_OK, BML_GetInterface(BML_TIMER_INTERFACE_ID, BML_TIMER_INTERFACE_MAJOR, &rawTimers));
    state.Timers = static_cast<const BML_TimerInterface *>(rawTimers);
    g_RollbackState = &state;

    static const BML_ModDefinition providerDef{
        sizeof(BML_ModDefinition), "host.rollback_provider", "Provider", "1.0.0",
        "Test", "", "", nullptr, 0, sizeof(BML_ModDependency),
    };
    static const BML_ModCallbacksV2 providerCallbacks{
        sizeof(BML_ModCallbacksV2), &RollbackProviderOnLoad, &RollbackProviderOnUnload, nullptr, nullptr,
    };
    static const BML_ModInterfaceV2 providerApi{
        BML_IFACE_HEADER(BML_ModInterfaceV2, BML_MOD_INTERFACE_ID, BML_MOD_INTERFACE_MAJOR, 0),
        &providerDef, &providerCallbacks, &RollbackProviderCreate, &RollbackProviderDestroy,
    };

    static const BML_ModDependency consumerDeps[] = {
        {sizeof(BML_ModDependency), "host.rollback_provider", "1.0.0", 0},
    };
    static const BML_ModDefinition consumerDef{
        sizeof(BML_ModDefinition), "host.rollback_consumer", "Consumer", "1.0.0",
        "Test", "", "", consumerDeps, 1, sizeof(BML_ModDependency),
    };
    static const BML_ModCallbacksV2 consumerCallbacks{
        sizeof(BML_ModCallbacksV2), &RollbackConsumerOnLoad, &RollbackConsumerOnUnload, nullptr, nullptr,
    };
    static const BML_ModInterfaceV2 consumerApi{
        BML_IFACE_HEADER(BML_ModInterfaceV2, BML_MOD_INTERFACE_ID, BML_MOD_INTERFACE_MAJOR, 0),
        &consumerDef, &consumerCallbacks, &RollbackConsumerCreate, &RollbackConsumerDestroy,
    };

    // Register consumer before provider to also prove topological sort activates provider first.
    ASSERT_NE(fixture.RegisterNativeOnly(&consumerApi).Record, nullptr);
    ASSERT_NE(fixture.RegisterNativeOnly(&providerApi).Record, nullptr);

    loader.MarkRuntimeLoadedForTest(true, false);
    EXPECT_FALSE(loader.InitModsForTest());
    EXPECT_FALSE(loader.AreModsInited());

    // Partially activated consumer must completely unwind before provider unloads or destroys.
    const auto pos = [&](const std::string &tag) -> std::ptrdiff_t {
        const auto it = std::find(state.Trace.begin(), state.Trace.end(), tag);
        return it == state.Trace.end() ? -1 : std::distance(state.Trace.begin(), it);
    };
    EXPECT_GE(pos("provider:load"), 0);
    EXPECT_GT(pos("consumer:load"), pos("provider:load"));
    EXPECT_GE(pos("consumer:event_release"), 0);
    EXPECT_EQ(1, std::count(state.Trace.begin(), state.Trace.end(), "consumer:timer_release"));
    EXPECT_LT(pos("consumer:timer_release"), pos("consumer:destroy"));
    EXPECT_GE(pos("consumer:destroy"), 0);
    EXPECT_GE(pos("provider:unload"), 0);
    EXPECT_GE(pos("provider:event_release"), 0);
    EXPECT_GE(pos("provider:destroy"), 0);
    EXPECT_LT(pos("consumer:destroy"), pos("provider:unload"));
    EXPECT_LT(pos("consumer:event_release"), pos("provider:unload"));

    // Mod-owned commands are gone, while LoaderServices built-in commands stay alive.
    EXPECT_EQ(host.FindCommand("rollback_consumer_cmd"), nullptr);
    EXPECT_EQ(host.FindCommand("rollback_provider_cmd"), nullptr);
    EXPECT_NE(host.FindCommand("bml"), nullptr);
    EXPECT_NE(host.FindCommand("map"), nullptr);

    EXPECT_TRUE(host.StopRuntime());
    EXPECT_EQ(host.GetCommandCount(), 0);
    g_RollbackState = nullptr;
}

// ============================================================================
// 4. StopRuntime, OnCKReset, and OnCKEnd defer safely during Overlay render-in-flight.
// ============================================================================
struct RenderGuardState {
    std::atomic<int> UnloadCount{0};
    std::atomic<int> DestroyCount{0};
};

static RenderGuardState *g_RenderGuardState = nullptr;

static int BML_CDECL RenderGuardCreate(BML_ModContextHandle, void **out) {
    *out = new int(7);
    return BML_OK;
}

static void BML_CDECL RenderGuardDestroy(void *instance) {
    if (g_RenderGuardState)
        g_RenderGuardState->DestroyCount.fetch_add(1, std::memory_order_relaxed);
    delete static_cast<int *>(instance);
}

static int BML_CDECL RenderGuardOnUnload(void *, BML_ModContextHandle) {
    if (g_RenderGuardState)
        g_RenderGuardState->UnloadCount.fetch_add(1, std::memory_order_relaxed);
    return BML_OK;
}

TEST(HostLifecycleTest, StopRuntimeResetAndEndDeferSafelyWhileOverlayRenderIsInFlight) {
    LifecycleHostFixture fixture;
    fixture.SetUpHeadless(/*startRuntime=*/true);
    ModContext &host = fixture.Host();
    TestModManager &manager = fixture.Manager();

    RenderGuardState state;
    g_RenderGuardState = &state;

    static const BML_ModDefinition modDef{
        sizeof(BML_ModDefinition), "host.render_guard", "Render Guard", "1.0.0",
        "Test", "", "", nullptr, 0, sizeof(BML_ModDependency),
    };
    static const BML_ModCallbacksV2 modCallbacks{
        sizeof(BML_ModCallbacksV2), nullptr, &RenderGuardOnUnload, nullptr, nullptr,
    };
    static const BML_ModInterfaceV2 modApi{
        BML_IFACE_HEADER(BML_ModInterfaceV2, BML_MOD_INTERFACE_ID, BML_MOD_INTERFACE_MAJOR, 0),
        &modDef, &modCallbacks, &RenderGuardCreate, &RenderGuardDestroy,
    };

    auto installed = fixture.InstallAndActivateNative(&modApi);
    ASSERT_NE(installed.Context, 0u);

    // Issue a live Virtools ObjectRef to verify OnCKReset does NOT reset the world on BUSY.
    CKBehavior *probeScript = static_cast<CKBehavior *>(
        fixture.CK()->CreateObject(CKCID_BEHAVIOR, const_cast<CKSTRING>("RenderGuardProbe")));
    ASSERT_NE(probeScript, nullptr);
    const BML_ObjectRef liveRef = host.ObjectRefs().Issue(probeScript);
    ASSERT_EQ(host.ObjectRefs().Resolve(liveRef), probeScript);

    manager.SetRenderContextForTest(reinterpret_cast<CKRenderContext *>(0x1));
    Overlay::SetFrameProductionBlocked(false);
    Overlay::SetDrawDataReadyForTest(true);

    {
        Overlay::ScopedRenderInFlightForTest renderInFlight;
        ASSERT_TRUE(Overlay::IsImGuiRenderingInFlight());

        EXPECT_FALSE(manager.StopRuntimeForTest());
        EXPECT_TRUE(Overlay::IsFrameProductionBlocked());
        EXPECT_NE(manager.RenderContextForTest(), nullptr);
        EXPECT_TRUE(Overlay::HasDrawDataReadyForTest());
        EXPECT_EQ(state.UnloadCount.load(), 0);
        EXPECT_EQ(state.DestroyCount.load(), 0);

        // OnCKReset must NOT reset the Virtools world while StopRuntime failed.
        EXPECT_EQ(CKERR_NOTINITIALIZED, manager.OnCKReset());
        EXPECT_EQ(host.ObjectRefs().Resolve(liveRef), probeScript);

        // OnCKEnd must NOT shut down or close API access while StopRuntime failed.
        EXPECT_EQ(CKERR_NOTINITIALIZED, manager.OnCKEnd());
        EXPECT_FALSE(host.IsApiAccessClosedForTest());
        EXPECT_TRUE(host.IsInited());
        EXPECT_NE(host.GetLoaderServices(), nullptr);
    }

    ASSERT_FALSE(Overlay::IsImGuiRenderingInFlight());

    // Once rendering exits, the next tick completes the pending shutdown.
    EXPECT_EQ(CK_OK, manager.PostProcess());
    EXPECT_FALSE(host.IsInited());
    EXPECT_TRUE(host.IsApiAccessClosedForTest());
    EXPECT_EQ(manager.RenderContextForTest(), nullptr);
    EXPECT_FALSE(Overlay::HasDrawDataReadyForTest());
    EXPECT_EQ(state.UnloadCount.load(), 1);
    EXPECT_EQ(state.DestroyCount.load(), 1);
    EXPECT_EQ(host.GetLoaderServices(), nullptr);
    EXPECT_EQ(host.GetGameplayTypeRegistry(), nullptr);
    EXPECT_EQ(host.LoaderContextHandle(), 0u);
    EXPECT_EQ(host.GetCommandCount(), 0);

    g_RenderGuardState = nullptr;
}

TEST(HostLifecycleTest, IncompleteStartupRollbackKeepsFrameEntriesClosedUntilCleanup) {
    LifecycleHostFixture fixture;
    fixture.SetUpHeadless(/*startRuntime=*/false);
    auto &host = fixture.Host();
    auto &manager = fixture.Manager();
    host.SetLifecycleFaultForTest(ModContext::LifecycleFaultPoint::StartModLoader);
    const auto tick = host.GetHostTickSequence();

    {
        Overlay::ScopedRenderInFlightForTest inFlight;
        EXPECT_FALSE(manager.StartAttachedRuntimeForTest());
        EXPECT_NE(manager.RenderContextForTest(), nullptr);
        EXPECT_TRUE(Overlay::IsFrameProductionBlocked());
        (void)manager.PreProcess();
        (void)manager.PostProcess();
        EXPECT_EQ(tick, host.GetHostTickSequence());
    }

    EXPECT_EQ(CK_OK, manager.PostProcess());
    EXPECT_EQ(tick, host.GetHostTickSequence());
    EXPECT_EQ(nullptr, manager.RenderContextForTest());
    EXPECT_EQ(nullptr, host.GetLoaderServices());

    EXPECT_TRUE(manager.StartAttachedRuntimeForTest());
    EXPECT_EQ(CK_OK, manager.PostProcess());
    EXPECT_NE(tick, host.GetHostTickSequence());
}

TEST(HostLifecycleTest, FailureAfterAnyBuiltinStartStepRemovesCommandsAndAllowsRestart) {
    using FaultPoint = ModContext::LifecycleFaultPoint;
    for (const auto point : {FaultPoint::StartAfterMaps, FaultPoint::StartAfterGameEvents,
                             FaultPoint::StartAfterGameplayTweaks, FaultPoint::StartAfterConsole,
                             FaultPoint::StartAfterHud, FaultPoint::StartAfterBuiltinCommands,
                             FaultPoint::StartAfterBuiltinCapabilities}) {
        SCOPED_TRACE(static_cast<int>(point));
        LifecycleHostFixture fixture;
        fixture.SetUpHeadless(/*startRuntime=*/false);
        auto &host = fixture.Host();
        host.SetLifecycleFaultForTest(point);

        EXPECT_FALSE(host.StartRuntime());
        EXPECT_EQ(nullptr, host.GetLoaderServices());
        EXPECT_EQ(0u, host.LoaderContextHandle());
        EXPECT_EQ(0, host.GetCommandCount());

        ASSERT_TRUE(host.StartRuntime());
        const auto commands = host.GetCommandSnapshot();
        for (const char *name : {"map", "help", "bml", "hud"}) {
            SCOPED_TRACE(name);
            EXPECT_EQ(1, std::count_if(commands.begin(), commands.end(),
                                      [name](const auto &command) { return command.Name == name; }));
        }
        ASSERT_TRUE(host.StopRuntime());
        EXPECT_EQ(0, host.GetCommandCount());
    }
}

TEST(HostLifecycleTest, UnsavedLoaderConfigSurvivesRuntimeStopAndRestart) {
    LifecycleHostFixture fixture;
    fixture.SetUpHeadless(/*startRuntime=*/true, /*isolatedLoader=*/true);
    auto &host = fixture.Host();
    auto configPath = std::filesystem::u8path(host.GetDirectoryUtf8(BML_DIR_LOADER))
                    / "Configs" / "BML.cfg";
    std::filesystem::remove(configPath);
    ASSERT_TRUE(std::filesystem::create_directory(configPath));
    auto &config = host.GetLoaderServices()->GetConfig();
    config.GetProperty("GUI", "FontSize")->SetFloat(29.0f);

    ASSERT_TRUE(host.StopRuntime());
    ASSERT_TRUE(std::filesystem::remove(configPath));
    ASSERT_TRUE(host.StartRuntime());
    EXPECT_FLOAT_EQ(29.0f, host.GetLoaderServices()->GetConfig().GetProperty("GUI", "FontSize")->GetFloat());
    ASSERT_TRUE(host.StopRuntime());
    ASSERT_TRUE(std::filesystem::is_regular_file(configPath));
}

TEST(HostLifecycleTest, PendingResetCompletesAtNextTickAndKeepsHostInitialized) {
    LifecycleHostFixture fixture;
    fixture.SetUpHeadless();
    auto &host = fixture.Host();
    auto &manager = fixture.Manager();

    auto *object = fixture.CK()->CreateObject(CKCID_BEHAVIOR, const_cast<CKSTRING>("ResetProbe"));
    ASSERT_NE(object, nullptr);
    const BML_ObjectRef ref = host.ObjectRefs().Issue(object);
    ASSERT_EQ(host.ObjectRefs().Resolve(ref), object);

    {
        Overlay::ScopedRenderInFlightForTest renderInFlight;
        EXPECT_EQ(manager.OnCKReset(), CKERR_NOTINITIALIZED);
        EXPECT_EQ(host.ObjectRefs().Resolve(ref), object);
    }

    EXPECT_EQ(manager.PostProcess(), CK_OK);
    EXPECT_TRUE(host.IsInited());
    EXPECT_FALSE(host.IsApiAccessClosedForTest());
    EXPECT_EQ(host.ObjectRefs().Resolve(ref), nullptr);
    EXPECT_EQ(host.GetLoaderServices(), nullptr);
}

// ============================================================================
// 5. Consumer BUSY and non-BUSY unload failures preserve provider & suppress duplicate flush.
// ============================================================================
struct BusyDependencyState {
    std::vector<std::string> Trace;
    int ConsumerBusyRemaining = 1;
    int ConsumerUnloadCalls = 0;
    int ProviderUnloadCalls = 0;
    int ConsumerConfigNotifications = 0;
    int ProviderConfigNotifications = 0;
    const BML_EventInterface *Events = nullptr;
    const BML_ConfigInterface *Config = nullptr;
    BML_ConfigPropertyHandle ConsumerProp = 0;
    BML_ConfigPropertyHandle ProviderProp = 0;
};

static BusyDependencyState *g_BusyState = nullptr;

static int BML_CDECL BusyProviderConfigEvent(void *, BML_ModContextHandle,
                                             const BML_ConfigEvent *) {
    if (g_BusyState) {
        ++g_BusyState->ProviderConfigNotifications;
        g_BusyState->Trace.push_back("provider:config");
    }
    return BML_OK;
}

static int BML_CDECL BusyConsumerConfigEvent(void *, BML_ModContextHandle,
                                             const BML_ConfigEvent *) {
    if (g_BusyState) {
        ++g_BusyState->ConsumerConfigNotifications;
        g_BusyState->Trace.push_back("consumer:config");
    }
    return BML_OK;
}

static int BML_CDECL BusyProviderCreate(BML_ModContextHandle, void **out) {
    *out = new int(10);
    return BML_OK;
}

static void BML_CDECL BusyProviderDestroy(void *instance) {
    if (g_BusyState)
        g_BusyState->Trace.push_back("provider:destroy");
    delete static_cast<int *>(instance);
}

static int BML_CDECL BusyProviderOnLoad(void *, BML_ModContextHandle ctx) {
    BML_ConfigEventSubscription sub{};
    sub.StructSize = sizeof(sub);
    sub.Callback = &BusyProviderConfigEvent;
    BML_EventHandle handle = 0;
    EXPECT_EQ(BML_OK, g_BusyState->Events->SubscribeConfig(ctx, &sub, &handle));

    BML_ConfigValue defaultVal{};
    defaultVal.StructSize = sizeof(defaultVal);
    defaultVal.Type = BML_CONFIG_TYPE_INTEGER;
    defaultVal.Data.Integer = 1;
    BML_ConfigPropertyDefinition desc{};
    desc.StructSize = sizeof(desc);
    desc.Category = "General";
    desc.Key = "Value";
    desc.DefaultValue = &defaultVal;
    EXPECT_EQ(BML_OK, g_BusyState->Config->DeclareProperty(ctx, &desc, &g_BusyState->ProviderProp));
    return BML_OK;
}

static int BML_CDECL BusyProviderOnUnload(void *, BML_ModContextHandle) {
    ++g_BusyState->ProviderUnloadCalls;
    g_BusyState->Trace.push_back("provider:unload");
    return BML_OK;
}

static int BML_CDECL BusyConsumerCreate(BML_ModContextHandle, void **out) {
    *out = new int(20);
    return BML_OK;
}

static void BML_CDECL BusyConsumerDestroy(void *instance) {
    if (g_BusyState)
        g_BusyState->Trace.push_back("consumer:destroy");
    delete static_cast<int *>(instance);
}

static int BML_CDECL BusyConsumerOnLoad(void *, BML_ModContextHandle ctx) {
    BML_ConfigEventSubscription sub{};
    sub.StructSize = sizeof(sub);
    sub.Callback = &BusyConsumerConfigEvent;
    BML_EventHandle handle = 0;
    EXPECT_EQ(BML_OK, g_BusyState->Events->SubscribeConfig(ctx, &sub, &handle));

    BML_ConfigValue defaultVal{};
    defaultVal.StructSize = sizeof(defaultVal);
    defaultVal.Type = BML_CONFIG_TYPE_INTEGER;
    defaultVal.Data.Integer = 1;
    BML_ConfigPropertyDefinition desc{};
    desc.StructSize = sizeof(desc);
    desc.Category = "General";
    desc.Key = "Value";
    desc.DefaultValue = &defaultVal;
    EXPECT_EQ(BML_OK, g_BusyState->Config->DeclareProperty(ctx, &desc, &g_BusyState->ConsumerProp));
    return BML_OK;
}

static int BML_CDECL BusyConsumerOnUnload(void *, BML_ModContextHandle) {
    ++g_BusyState->ConsumerUnloadCalls;
    g_BusyState->Trace.push_back("consumer:unload");
    if (g_BusyState->ConsumerBusyRemaining > 0) {
        --g_BusyState->ConsumerBusyRemaining;
        return BML_ERROR_BUSY;
    }
    return BML_OK;
}

TEST(HostLifecycleTest, ConsumerBusyRetryPreservesProviderAndSuppressesDuplicateConfigFlush) {
    LifecycleHostFixture fixture;
    fixture.SetUpHeadless(/*startRuntime=*/true);
    ModContext &host = fixture.Host();

    BusyDependencyState state;
    const void *rawEvents = nullptr;
    const void *rawConfig = nullptr;
    ASSERT_EQ(BML_OK, BML_GetInterface(BML_EVENT_INTERFACE_ID, BML_EVENT_INTERFACE_MAJOR, &rawEvents));
    ASSERT_EQ(BML_OK, BML_GetInterface(BML_CONFIG_INTERFACE_ID, BML_CONFIG_INTERFACE_MAJOR, &rawConfig));
    state.Events = static_cast<const BML_EventInterface *>(rawEvents);
    state.Config = static_cast<const BML_ConfigInterface *>(rawConfig);
    g_BusyState = &state;

    static const BML_ModDefinition providerDef{
        sizeof(BML_ModDefinition), "host.busy_provider", "Busy Provider", "1.0.0",
        "Test", "", "", nullptr, 0, sizeof(BML_ModDependency),
    };
    static const BML_ModCallbacksV2 providerCallbacks{
        sizeof(BML_ModCallbacksV2), &BusyProviderOnLoad, &BusyProviderOnUnload, nullptr, nullptr,
    };
    static const BML_ModInterfaceV2 providerApi{
        BML_IFACE_HEADER(BML_ModInterfaceV2, BML_MOD_INTERFACE_ID, BML_MOD_INTERFACE_MAJOR, 0),
        &providerDef, &providerCallbacks, &BusyProviderCreate, &BusyProviderDestroy,
    };

    static const BML_ModDependency consumerDeps[] = {
        {sizeof(BML_ModDependency), "host.busy_provider", "1.0.0", 0},
    };
    static const BML_ModDefinition consumerDef{
        sizeof(BML_ModDefinition), "host.busy_consumer", "Busy Consumer", "1.0.0",
        "Test", "", "", consumerDeps, 1, sizeof(BML_ModDependency),
    };
    static const BML_ModCallbacksV2 consumerCallbacks{
        sizeof(BML_ModCallbacksV2), &BusyConsumerOnLoad, &BusyConsumerOnUnload, nullptr, nullptr,
    };
    static const BML_ModInterfaceV2 consumerApi{
        BML_IFACE_HEADER(BML_ModInterfaceV2, BML_MOD_INTERFACE_ID, BML_MOD_INTERFACE_MAJOR, 0),
        &consumerDef, &consumerCallbacks, &BusyConsumerCreate, &BusyConsumerDestroy,
    };

    auto provider = fixture.InstallAndActivateNative(&providerApi);
    auto consumer = fixture.InstallAndActivateNative(&consumerApi);
    ASSERT_NE(provider.Context, 0u);
    ASSERT_NE(consumer.Context, 0u);

    // Queue pending config changes before StopRuntime() with values guaranteed to differ from
    // any previously persisted config file on disk.
    auto nextValue = [&](ModRecord *record, int fallback) {
        if (::Config *cfg = host.GetConfig(record)) {
            if (Property *prop = cfg->GetProperty("General", "Value"))
                return prop->GetInteger() + 1;
        }
        return fallback;
    };
    BML_ConfigValue nextProviderVal{};
    nextProviderVal.StructSize = sizeof(nextProviderVal);
    nextProviderVal.Type = BML_CONFIG_TYPE_INTEGER;
    nextProviderVal.Data.Integer = nextValue(provider.Record, 42);
    BML_ConfigValue nextConsumerVal{};
    nextConsumerVal.StructSize = sizeof(nextConsumerVal);
    nextConsumerVal.Type = BML_CONFIG_TYPE_INTEGER;
    nextConsumerVal.Data.Integer = nextValue(consumer.Record, 99);
    ASSERT_EQ(BML_OK, state.Config->SetValue(provider.Context, state.ProviderProp, &nextProviderVal));
    ASSERT_EQ(BML_OK, state.Config->SetValue(consumer.Context, state.ConsumerProp, &nextConsumerVal));

    // Attempt 1: consumer returns BUSY.
    EXPECT_FALSE(host.StopRuntime());
    EXPECT_EQ(state.ConsumerUnloadCalls, 1); // Must NOT be double-invoked inside one StopRuntime().
    EXPECT_EQ(state.ProviderUnloadCalls, 0); // Provider must wait for consumer.
    EXPECT_EQ(state.ConsumerConfigNotifications, 1);
    EXPECT_EQ(state.ProviderConfigNotifications, 1);
    EXPECT_NE(host.GetLoaderServices(), nullptr);
    EXPECT_NE(host.GetGameplayTypeRegistry(), nullptr);
    EXPECT_NE(host.LoaderContextHandle(), 0u);

    // Mutate config directly on provider's store before retry to confirm pending notifications
    // are NOT dispatched again after teardown started.
    if (::Config *provCfg = host.GetConfig(provider.Record)) {
        if (Property *prop = provCfg->GetProperty("General", "Value"))
            prop->SetInteger(nextProviderVal.Data.Integer + 1);
    }

    // Attempt 2: consumer succeeds, destroys first, then provider unloads & destroys.
    EXPECT_TRUE(host.StopRuntime());
    EXPECT_EQ(state.ConsumerUnloadCalls, 2);
    EXPECT_EQ(state.ProviderUnloadCalls, 1);
    EXPECT_EQ(state.ConsumerConfigNotifications, 1);
    EXPECT_EQ(state.ProviderConfigNotifications, 1);
    EXPECT_EQ(host.GetLoaderServices(), nullptr);
    EXPECT_EQ(host.GetGameplayTypeRegistry(), nullptr);
    EXPECT_EQ(host.LoaderContextHandle(), 0u);

    const auto pos = [&](const std::string &tag) -> std::ptrdiff_t {
        const auto it = std::find(state.Trace.begin(), state.Trace.end(), tag);
        return it == state.Trace.end() ? -1 : std::distance(state.Trace.begin(), it);
    };
    EXPECT_GE(pos("consumer:config"), 0);
    EXPECT_GE(pos("provider:config"), 0);
    EXPECT_LT(pos("consumer:config"), pos("consumer:unload"));
    EXPECT_LT(pos("provider:config"), pos("consumer:unload"));
    EXPECT_LT(pos("consumer:destroy"), pos("provider:unload"));
    EXPECT_LT(pos("provider:unload"), pos("provider:destroy"));

    g_BusyState = nullptr;
}

static std::atomic<int> g_NonBusyUnloadCalls{0};
static int BML_CDECL NonBusyFailCreate(BML_ModContextHandle, void **out) {
    *out = new int(33);
    return BML_OK;
}
static void BML_CDECL NonBusyFailDestroy(void *instance) {
    delete static_cast<int *>(instance);
}
static int BML_CDECL NonBusyFailOnUnload(void *, BML_ModContextHandle) {
    g_NonBusyUnloadCalls.fetch_add(1, std::memory_order_relaxed);
    return BML_ERROR_FAIL;
}

TEST(HostLifecycleTest, NonBusyRawCUnloadFailureIsNeverReinvokedOnRetry) {
    g_NonBusyUnloadCalls.store(0, std::memory_order_relaxed);

    // Note: intentionally allocate a standalone fixture because a permanently failed OnUnload
    // retains the ModContext via Abandon() on destruction (per lifecycle contract).
    LifecycleHostFixture fixture;
    fixture.SetUpHeadless(/*startRuntime=*/true);
    ModContext &host = fixture.Host();

    static const BML_ModDefinition modDef{
        sizeof(BML_ModDefinition), "host.non_busy_fail", "Non-Busy Fail", "1.0.0",
        "Test", "", "", nullptr, 0, sizeof(BML_ModDependency),
    };
    static const BML_ModCallbacksV2 modCallbacks{
        sizeof(BML_ModCallbacksV2), nullptr, &NonBusyFailOnUnload, nullptr, nullptr,
    };
    static const BML_ModInterfaceV2 modApi{
        BML_IFACE_HEADER(BML_ModInterfaceV2, BML_MOD_INTERFACE_ID, BML_MOD_INTERFACE_MAJOR, 0),
        &modDef, &modCallbacks, &NonBusyFailCreate, &NonBusyFailDestroy,
    };

    auto installed = fixture.InstallAndActivateNative(&modApi);
    ASSERT_NE(installed.Context, 0u);

    EXPECT_FALSE(host.StopRuntime());
    EXPECT_EQ(g_NonBusyUnloadCalls.load(), 1);

    // Retrying StopRuntime must NOT re-invoke the failed raw C OnUnload callback.
    EXPECT_FALSE(host.StopRuntime());
    EXPECT_EQ(g_NonBusyUnloadCalls.load(), 1);

    // Cleanly tear down the synthetic test mod instance via NativeMod::Destroy so fixture
    // cleanup does not leave dangling test state in subsequent tests.
    // Wait: ModContext::Destroy() abandons when Shutdown() returns false, which is expected here.
}

// ============================================================================
// 6. PrepareModUnload orders Behavior retirement before domain drain, and Stop/Shutdown
//    fault injection retains dependencies for safe retry.
// ============================================================================
struct TeardownOrderState {
    std::vector<std::string> Trace;
    const BML_EventInterface *Events = nullptr;
    const BML_CommandInterfaceV2 *Commands = nullptr;
    const BML_TimerInterface *Timers = nullptr;
    ModContext *Host = nullptr;
    CKBehavior *Script = nullptr;
    std::uintptr_t SessionId = 0;
    std::uintptr_t WatchId = 0;
};

static TeardownOrderState *g_OrderState = nullptr;

static void BehaviorWatchRetain(void *) {}

static void BehaviorWatchRelease(void *) {
    if (g_OrderState)
        g_OrderState->Trace.push_back("release:behavior_watch");
}

static void BML_CDECL OrderCommandRelease(void *) {
    if (g_OrderState)
        g_OrderState->Trace.push_back("release:command");
}

static void BML_CDECL OrderEventRelease(void *) {
    if (g_OrderState)
        g_OrderState->Trace.push_back("release:event");
}

static void BML_CDECL OrderTimerRelease(void *) {
    if (g_OrderState)
        g_OrderState->Trace.push_back("release:timer");
}

static int BML_CDECL OrderModCreate(BML_ModContextHandle, void **out) {
    *out = new int(55);
    return BML_OK;
}

static void BML_CDECL OrderModDestroy(void *instance) {
    if (g_OrderState)
        g_OrderState->Trace.push_back("destroy");
    delete static_cast<int *>(instance);
}

static int BML_CDECL OrderModOnLoad(void *, BML_ModContextHandle ctx) {
    auto &s = *g_OrderState;
    // Register Behavior watch
    auto sessionStatus = s.Host->BehaviorSessions().OpenSession("host.teardown_order", s.SessionId);
    EXPECT_TRUE(sessionStatus) << sessionStatus.Message;
    BML::Behavior::Internal::WatchSpec spec;
    spec.Kind = BML::Behavior::Internal::WatchKind::GraphChanged;
    spec.View = BML::Behavior::Internal::GraphView::Logical;
    auto watchStatus = s.Host->BehaviorSessions().OpenWatch(
        s.SessionId, s.Script, nullptr, spec,
        BML::Behavior::Internal::PlanCallbackState::Retained(
            &s, &BehaviorWatchRetain, &BehaviorWatchRelease),
        [](const BML::Behavior::Internal::WatchEvent &) {
            return BML::Behavior::Internal::Status{};
        },
        s.WatchId);
    EXPECT_TRUE(watchStatus) << watchStatus.Message;

    // Register Command, Event, Timer with distinct Release callbacks
    BML_CommandDefinition cmd{};
    cmd.StructSize = sizeof(cmd);
    cmd.Name = "order_probe_cmd";
    cmd.UserData = &s;
    cmd.Execute = &NoOpCommandExecute;
    cmd.Release = &OrderCommandRelease;
    BML_CommandHandle cmdHandle = 0;
    EXPECT_EQ(BML_OK, s.Commands->Register(ctx, &cmd, &cmdHandle));

    BML_GameEventSubscription ev{};
    ev.StructSize = sizeof(ev);
    ev.Event = BML_GAME_EVENT_START_LEVEL;
    ev.UserData = &s;
    ev.Callback = &NoOpGameEvent;
    ev.Release = &OrderEventRelease;
    BML_EventHandle evHandle = 0;
    EXPECT_EQ(BML_OK, s.Events->SubscribeGame(ctx, &ev, &evHandle));

    BML_TimerDefinition timer{};
    timer.StructSize = sizeof(timer);
    timer.Name = "order_probe_timer";
    timer.Type = BML_TIMER_LOOP;
    timer.TimeBase = BML_TIMER_TIMEBASE_TICK;
    timer.DelayTicks = 10;
    BML_TimerHandle timerHandle = 0;
    EXPECT_EQ(BML_OK, s.Timers->Register(ctx, &timer, &NoOpTimerCallback, &s,
                                         &OrderTimerRelease, &timerHandle));
    return BML_OK;
}

static int BML_CDECL OrderModOnUnload(void *, BML_ModContextHandle) {
    if (g_OrderState)
        g_OrderState->Trace.push_back("unload");
    return BML_OK;
}

TEST(HostLifecycleTest, PrepareModUnloadRetiresBehaviorFirstAndStopShutdownFaultsRetainDependencies) {
    LifecycleHostFixture fixture;
    fixture.SetUpHeadless(/*startRuntime=*/true);
    ModContext &host = fixture.Host();

    TeardownOrderState state;
    state.Host = &host;
    state.Script = static_cast<CKBehavior *>(
        fixture.CK()->CreateObject(CKCID_BEHAVIOR, const_cast<CKSTRING>("OrderProbeScript")));
    ASSERT_NE(state.Script, nullptr);
    state.Script->SetType(CKBEHAVIORTYPE_SCRIPT);

    const void *rawEvents = nullptr;
    const void *rawCommands = nullptr;
    const void *rawTimers = nullptr;
    ASSERT_EQ(BML_OK, BML_GetInterface(BML_EVENT_INTERFACE_ID, BML_EVENT_INTERFACE_MAJOR, &rawEvents));
    ASSERT_EQ(BML_OK, BML_GetInterface(BML_COMMAND_INTERFACE_ID, BML_COMMAND_INTERFACE_MAJOR, &rawCommands));
    ASSERT_EQ(BML_OK, BML_GetInterface(BML_TIMER_INTERFACE_ID, BML_TIMER_INTERFACE_MAJOR, &rawTimers));
    state.Events = static_cast<const BML_EventInterface *>(rawEvents);
    state.Commands = static_cast<const BML_CommandInterfaceV2 *>(rawCommands);
    state.Timers = static_cast<const BML_TimerInterface *>(rawTimers);
    g_OrderState = &state;

    static const BML_ModDefinition modDef{
        sizeof(BML_ModDefinition), "host.teardown_order", "Teardown Order", "1.0.0",
        "Test", "", "", nullptr, 0, sizeof(BML_ModDependency),
    };
    static const BML_ModCallbacksV2 modCallbacks{
        sizeof(BML_ModCallbacksV2), &OrderModOnLoad, &OrderModOnUnload, nullptr, nullptr,
    };
    static const BML_ModInterfaceV2 modApi{
        BML_IFACE_HEADER(BML_ModInterfaceV2, BML_MOD_INTERFACE_ID, BML_MOD_INTERFACE_MAJOR, 0),
        &modDef, &modCallbacks, &OrderModCreate, &OrderModDestroy,
    };

    auto installed = fixture.InstallAndActivateNative(&modApi);
    ASSERT_NE(installed.Context, 0u);

    // Inject StopLoaderServices fault: ModLoader stops, but LoaderServices + GameplayTypeRegistry + BML owner remain!
    host.SetLifecycleFaultForTest(ModContext::LifecycleFaultPoint::StopLoaderServices);
    EXPECT_FALSE(host.StopRuntime());
    EXPECT_EQ(host.GetModLoader().GetModCount(), 0);
    EXPECT_NE(host.GetLoaderServices(), nullptr);
    EXPECT_NE(host.GetGameplayTypeRegistry(), nullptr);
    EXPECT_NE(host.LoaderContextHandle(), 0u);

    // Verify exact PrepareModUnload + Destroy ordering for the unloaded mod:
    // unload < behavior_watch < {command, event, timer} < destroy.
    const auto pos = [&](const std::string &tag) -> std::ptrdiff_t {
        const auto it = std::find(state.Trace.begin(), state.Trace.end(), tag);
        return it == state.Trace.end() ? -1 : std::distance(state.Trace.begin(), it);
    };
    EXPECT_GE(pos("unload"), 0);
    EXPECT_GT(pos("release:behavior_watch"), pos("unload"));
    EXPECT_GT(pos("release:command"), pos("release:behavior_watch"));
    EXPECT_GT(pos("release:event"), pos("release:behavior_watch"));
    EXPECT_GT(pos("release:timer"), pos("release:behavior_watch"));
    EXPECT_GT(pos("destroy"), pos("release:command"));
    EXPECT_GT(pos("destroy"), pos("release:event"));
    EXPECT_GT(pos("destroy"), pos("release:timer"));

    // Next retry injects StopGameplayTypes: LoaderServices stops, GameplayTypeRegistry + BML owner remain.
    host.SetLifecycleFaultForTest(ModContext::LifecycleFaultPoint::StopGameplayTypes);
    EXPECT_FALSE(host.StopRuntime());
    EXPECT_EQ(host.GetLoaderServices(), nullptr);
    EXPECT_NE(host.GetGameplayTypeRegistry(), nullptr);
    EXPECT_NE(host.LoaderContextHandle(), 0u);

    // Next retry injects StopRetireLoaderOwner: GameplayTypeRegistry stops, BML owner remains.
    host.SetLifecycleFaultForTest(ModContext::LifecycleFaultPoint::StopRetireLoaderOwner);
    EXPECT_FALSE(host.StopRuntime());
    EXPECT_EQ(host.GetGameplayTypeRegistry(), nullptr);
    EXPECT_NE(host.LoaderContextHandle(), 0u);

    // Final StopRuntime retry retires BML owner cleanly.
    EXPECT_TRUE(host.StopRuntime());
    EXPECT_EQ(host.LoaderContextHandle(), 0u);

    // Shutdown while an API lease is active must fail and retain CK/logger/ImGui context.
    {
        ModContextLease activeLease;
        ASSERT_TRUE(static_cast<bool>(activeLease));
        EXPECT_FALSE(host.Shutdown());
        EXPECT_FALSE(host.IsApiAccessClosedForTest());
        EXPECT_NE(host.GetCKContext(), nullptr);
        EXPECT_NE(host.GetLogger(), nullptr);
        EXPECT_NE(Overlay::GetImGuiContext(), nullptr);
    }

    // Shutdown fault at renderer keeps CK/logger/ImGuiContext alive; API access is now closed.
    host.SetLifecycleFaultForTest(ModContext::LifecycleFaultPoint::ShutdownImGuiRenderer);
    EXPECT_FALSE(host.Shutdown());
    EXPECT_TRUE(host.IsApiAccessClosedForTest());
    EXPECT_NE(host.GetCKContext(), nullptr);
    EXPECT_NE(host.GetLogger(), nullptr);
    EXPECT_NE(Overlay::GetImGuiContext(), nullptr);

    // Shutdown fault at platform keeps ImGuiContext/CK/logger alive.
    host.SetLifecycleFaultForTest(ModContext::LifecycleFaultPoint::ShutdownImGuiPlatform);
    EXPECT_FALSE(host.Shutdown());
    EXPECT_NE(host.GetCKContext(), nullptr);
    EXPECT_NE(host.GetLogger(), nullptr);
    EXPECT_NE(Overlay::GetImGuiContext(), nullptr);

    // Final Shutdown retry succeeds completely.
    EXPECT_TRUE(host.Shutdown());
    EXPECT_EQ(Overlay::GetImGuiContext(), nullptr);
    EXPECT_EQ(host.GetCKContext(), nullptr);
    EXPECT_EQ(host.GetLogger(), nullptr);
    EXPECT_FALSE(host.IsInited());

    g_OrderState = nullptr;
}

#if BML_ENABLE_ANGELSCRIPT
// ============================================================================
// 7. Live script consumer blocks provider teardown until script consumer releases.
// ============================================================================
struct ScriptDepProviderState {
    std::atomic<int> UnloadCount{0};
    std::atomic<int> DestroyCount{0};
};

static ScriptDepProviderState *g_ScriptDepState = nullptr;

static int BML_CDECL ScriptDepProviderCreate(BML_ModContextHandle, void **out) {
    *out = new int(88);
    return BML_OK;
}
static void BML_CDECL ScriptDepProviderDestroy(void *instance) {
    if (g_ScriptDepState)
        g_ScriptDepState->DestroyCount.fetch_add(1, std::memory_order_relaxed);
    delete static_cast<int *>(instance);
}
static int BML_CDECL ScriptDepProviderOnUnload(void *, BML_ModContextHandle) {
    if (g_ScriptDepState)
        g_ScriptDepState->UnloadCount.fetch_add(1, std::memory_order_relaxed);
    return BML_OK;
}

TEST(HostLifecycleTest, ScriptConsumerBlocksProviderUnloadUntilScriptConsumerRetires) {
    LifecycleHostFixture fixture;
    fixture.SetUpHeadless(/*startRuntime=*/true);
    ModContext &host = fixture.Host();
    ModLoader &loader = fixture.Loader();

    BML_TryRegisterAngelScriptBindings(&host);
    if (!host.AreAngelScriptBindingsRegistered())
        GTEST_SKIP() << "CKAngelScript runtime plugin is unavailable in this environment";

    ScriptDepProviderState state;
    g_ScriptDepState = &state;

    static const BML_ModDefinition providerDef{
        sizeof(BML_ModDefinition), "host.script_dep_provider", "Script Dep Provider", "1.0.0",
        "Test", "", "", nullptr, 0, sizeof(BML_ModDependency),
    };
    static const BML_ModCallbacksV2 providerCallbacks{
        sizeof(BML_ModCallbacksV2), nullptr, &ScriptDepProviderOnUnload, nullptr, nullptr,
    };
    static const BML_ModInterfaceV2 providerApi{
        BML_IFACE_HEADER(BML_ModInterfaceV2, BML_MOD_INTERFACE_ID, BML_MOD_INTERFACE_MAJOR, 0),
        &providerDef, &providerCallbacks, &ScriptDepProviderCreate, &ScriptDepProviderDestroy,
    };

    auto provider = fixture.InstallAndActivateNative(&providerApi);
    ASSERT_NE(provider.Context, 0u);

    const std::filesystem::path scriptDir = fixture.WorkDir() / "script_dep_consumer";
    std::filesystem::create_directories(scriptDir);
    const std::filesystem::path entryPath = scriptDir / "Consumer.mod.as";
    {
        std::ofstream out(entryPath);
        out << "[bml.mod id=\"host.script_dep_consumer\" name=\"Script Consumer\" version=\"1.0.0\"]\n"
               "[bml.require id=\"host.script_dep_provider\" min=\"1.0.0\"]\n"
               "class ConsumerMod {\n"
               "    void OnLoad(const BML::Context &in ctx) {\n"
               "    }\n"
               "    void OnUnload(const BML::Context &in ctx) {\n"
               "    }\n"
               "}\n";
    }

    BML::ScriptModLoadCandidate candidate = BML::MakeDirectoryScriptModCandidate(
        utils::Utf8ToUtf16(scriptDir.string()), BML::ScriptModEntrySourceKind::Directory,
        utils::Utf8ToUtf16(scriptDir.string()));
    candidate.EntryPaths = {utils::Utf8ToUtf16(entryPath.string())};
    ModRecord *scriptRecord = loader.LoadScriptModForTest(candidate);
    ASSERT_NE(scriptRecord, nullptr);
    ASSERT_NE(scriptRecord->Script, nullptr);
    scriptRecord->Script->OnLoad();
    ASSERT_TRUE(scriptRecord->Script->IsLoaded()) << scriptRecord->Script->GetLastDiagnostic();
    loader.AddActiveModForTest(scriptRecord);

    // While script consumer is loaded, provider has a live dependent and cannot unload.
    EXPECT_TRUE(loader.HasLiveDependents(provider.Record));
    EXPECT_FALSE(loader.UnregisterModForTest(provider.Record));
    EXPECT_EQ(state.UnloadCount.load(), 0);
    EXPECT_EQ(state.DestroyCount.load(), 0);

    // Hold a resource lease on the script consumer to simulate an in-flight release preventing
    // script retirement during the first StopRuntime() pass.
    {
        BML::ModResourceRegistry::OwnerLease consumerLease;
        ASSERT_EQ(BML_OK, loader.Resources().TryAcquireOwnerLeaseById("host.script_dep_consumer",
                                                                      false, consumerLease));

        EXPECT_FALSE(host.StopRuntime());
        EXPECT_EQ(state.UnloadCount.load(), 0);
        EXPECT_EQ(state.DestroyCount.load(), 0);
        EXPECT_TRUE(loader.HasLiveDependents(provider.Record));
    }

    // Lease dropped: retrying StopRuntime() retires script consumer first, then provider!
    EXPECT_TRUE(host.StopRuntime());
    EXPECT_EQ(state.UnloadCount.load(), 1);
    EXPECT_EQ(state.DestroyCount.load(), 1);
    EXPECT_EQ(loader.GetModCount(), 0);

    g_ScriptDepState = nullptr;
}
#else
TEST(HostLifecycleTest, AngelScriptDisabledStubReturnsSafeContract) {
    LifecycleHostFixture fixture;
    fixture.SetUpHeadless(/*startRuntime=*/true);
    ModContext &host = fixture.Host();

    EXPECT_FALSE(BML_RegisterAngelScriptBindingsForContext(&host));
    EXPECT_FALSE(BML_RegisterAngelScriptBindingsForContext(nullptr));
    EXPECT_FALSE(BML_TryRegisterAngelScriptBindings(&host));
    EXPECT_FALSE(BML_TryRegisterAngelScriptBindings(nullptr));
    EXPECT_TRUE(BML_UnregisterAngelScriptBindings(&host));
    EXPECT_TRUE(BML_UnregisterAngelScriptBindings(nullptr));
}
#endif

} // namespace
