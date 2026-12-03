#include "GateC1ForeignHelper.h"

#include "BML/BML.h"
#include "BML/Command.h"
#include "BML/Config.h"
#include "BML/DataShare.h"
#include "BML/Events.h"
#include "BML/Mod.hpp"

#include "CKAll.h"

#include "Api/EventApi.h"
#include "Config/Config.h"
#include "Console/CommandRecord.h"
#include "Loader/ModContext.h"
#include "Loader/ModLoader.h"
#include "Loader/ModManager.h"
#include "Loader/ModRecord.h"
#include "Loader/NativeMod.h"
#include "Platform/Module.h"
#include "UI/Overlay.h"

#if BML_ENABLE_ANGELSCRIPT
#include "AngelScript/AngelScriptBindings.h"
#include "AngelScript/ScriptMod.h"
#include "AngelScript/ScriptModEntryScanner.h"
#include "Utils/StringUtils.h"
#endif

#include <gtest/gtest.h>
#define ONIG_ESCAPE_REGEX_T_COLLISION
#include <oniguruma.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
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
};

class HeadlessEventHost {
public:
    void SetUp() {
        m_PreviousCwd = std::filesystem::current_path();
        const auto id = g_TempCounter.fetch_add(1, std::memory_order_relaxed);
        m_WorkDir = std::filesystem::temp_directory_path() /
                    ("bml_event_api_contract_" + std::to_string(id));
        std::filesystem::remove_all(m_WorkDir);
        std::filesystem::create_directories(m_WorkDir);
        std::filesystem::current_path(m_WorkDir);

        ASSERT_EQ(CK_OK, CKCreateContext(&m_CK, nullptr, 0, 0));
        ASSERT_NE(m_CK, nullptr);

        OnigEncoding encodings[3] = {
            ONIG_ENCODING_ASCII, ONIG_ENCODING_UTF8, ONIG_ENCODING_UTF16_LE};
        ASSERT_GE(onig_initialize(encodings, 3), 0);

        m_Manager = new TestModManager(m_CK);
        ASSERT_NE(m_Manager, nullptr);
        ASSERT_NE(m_Manager->Context(), nullptr);
        ASSERT_TRUE(m_Manager->Context()->PrepareHeadlessHostForTest());
        ASSERT_NE(Overlay::ImGuiCreateContext(), nullptr);
        {
            Overlay::ImGuiContextScope imguiScope;
            ASSERT_TRUE(m_Manager->Context()->StartRuntime());
        }
    }

    ~HeadlessEventHost() { TearDown(); }

    void TearDown() {
        if (m_TornDown)
            return;
        m_TornDown = true;
        if (m_Manager) {
            if (auto *ctx = m_Manager->Context()) {
                (void)ctx->Shutdown();
            }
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
    CKContext *CK() { return m_CK; }
    const std::filesystem::path &WorkDir() const { return m_WorkDir; }

    static std::shared_ptr<void> SelfModuleHandle() {
        const void *mod = BML::Platform::ModuleFromAddress(
            reinterpret_cast<const void *>(&SelfModuleHandle));
        return std::shared_ptr<void>(const_cast<void *>(mod), [](void *) {});
    }

    struct InstalledNative {
        ModRecord *Record = nullptr;
        NativeMod *Native = nullptr;
        BML_ModContextHandle Context = 0;
    };

    InstalledNative InstallNativeMod(const BML_ModInterface *api, bool expectLoadOk = true) {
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
        BML_ModContextHandle ctx = Loader().IssueModContext(record);
        EXPECT_NE(ctx, 0u);
        EXPECT_EQ(BML_OK, rawNative->Create(ctx));
        // Mirror InitMods: owner becomes dispatchable before OnLoad so OnLoad-triggered events work.
        Loader().AddActiveModForTest(record);
        const int loadRc = rawNative->Load();
        if (expectLoadOk)
            EXPECT_EQ(BML_OK, loadRc);
        return {record, rawNative, ctx};
    }

    static const BML_EventInterface *GetEventApi() {
        const void *found = nullptr;
        EXPECT_EQ(BML_OK,
                  BML_GetInterface(BML_EVENT_INTERFACE_ID, BML_EVENT_INTERFACE_MAJOR, &found));
        return static_cast<const BML_EventInterface *>(found);
    }

private:
    std::filesystem::path m_PreviousCwd;
    std::filesystem::path m_WorkDir;
    CKContext *m_CK = nullptr;
    TestModManager *m_Manager = nullptr;
    bool m_TornDown = false;
};

int BML_CDECL EmptyCreate(BML_ModContextHandle, void **out) {
    *out = new int(1);
    return BML_OK;
}

void BML_CDECL EmptyDestroy(void *instance) {
    delete static_cast<int *>(instance);
}

BML_ModInterface MakeNativeApi(const BML_ModDefinition &def, const BML_ModCallbacks &callbacks) {
    return BML_ModInterface{
        BML_IFACE_HEADER(BML_ModInterface, BML_MOD_INTERFACE_ID, BML_MOD_INTERFACE_MAJOR, 0),
        &def,
        &callbacks,
        &EmptyCreate,
        &EmptyDestroy,
    };
}

BML_ModDefinition MakeDef(const char *id) {
    return BML_ModDefinition{
        sizeof(BML_ModDefinition), id, id, "1.0.0", "Test", "Event API contract test mod", "0.4.0", nullptr,
        0, sizeof(BML_ModDependency),
    };
}

TEST(EventApiContractTest, COnlyMultipleSubscriptionsIndependentCancelAndBoundaryChecks) {
    HeadlessEventHost harness;
    harness.SetUp();

    const BML_EventInterface *events = HeadlessEventHost::GetEventApi();
    ASSERT_NE(events, nullptr);
    ASSERT_TRUE(BML_IFACE_HAS(events, BML_EventInterface, Unsubscribe));

    static const BML_ModCallbacks emptyCb = BML_MOD_CALLBACKS_INIT;
    const auto defA = MakeDef("test.event.c_a");
    const auto defB = MakeDef("test.event.c_b");
    const auto apiA = MakeNativeApi(defA, emptyCb);
    const auto apiB = MakeNativeApi(defB, emptyCb);
    auto modA = harness.InstallNativeMod(&apiA);
    auto modB = harness.InstallNativeMod(&apiB);

    struct TraceCtx {
        std::vector<std::string> *Log;
        std::string Tag;
        int *Releases;
    };
    std::vector<std::string> log;
    int releaseCount = 0;

    auto onGame = [](void *ud, BML_ModContextHandle, const BML_GameEventPayload *ev) -> int {
        auto *ctx = static_cast<TraceCtx *>(ud);
        ctx->Log->push_back(ctx->Tag + ":" + std::to_string(ev->Event));
        return BML_OK;
    };
    auto onCheat = [](void *ud, BML_ModContextHandle, const BML_CheatEvent *ev) -> int {
        auto *ctx = static_cast<TraceCtx *>(ud);
        ctx->Log->push_back(ctx->Tag + ":" + (ev->Enabled ? "on" : "off"));
        return BML_OK;
    };
    auto onRelease = [](void *ud) {
        auto *ctx = static_cast<TraceCtx *>(ud);
        ++(*ctx->Releases);
        delete ctx;
    };

    // Foreign callback & foreign release addresses must be rejected with ACCESS_DENIED.
    BML_EventHandle rejected = BML_EVENT_INVALID_HANDLE;
    const BML_GameEventSubscription foreignCbSub{
        sizeof(BML_GameEventSubscription), BML_GAME_EVENT_START_LEVEL,
        GateC1Test::ForeignGameEventCallback(), nullptr, nullptr};
    EXPECT_EQ(BML_ERROR_ACCESS_DENIED, events->SubscribeGame(modA.Context, &foreignCbSub, &rejected));
    EXPECT_EQ(BML_EVENT_INVALID_HANDLE, rejected);

    const BML_GameEventSubscription foreignRelSub{
        sizeof(BML_GameEventSubscription), BML_GAME_EVENT_START_LEVEL, onGame, nullptr,
        GateC1Test::ForeignEventReleaseCallback()};
    EXPECT_EQ(BML_ERROR_ACCESS_DENIED,
              events->SubscribeGame(modA.Context, &foreignRelSub, &rejected));
    EXPECT_EQ(BML_EVENT_INVALID_HANDLE, rejected);

    // Subscribe 3 listeners on modA (targeted, wildcard, cheat).
    BML_EventHandle hSpec = BML_EVENT_INVALID_HANDLE;
    BML_EventHandle hWild = BML_EVENT_INVALID_HANDLE;
    BML_EventHandle hCheat = BML_EVENT_INVALID_HANDLE;

    const BML_GameEventSubscription specSub{sizeof(specSub), BML_GAME_EVENT_START_LEVEL, onGame,
                                            new TraceCtx{&log, "spec", &releaseCount}, onRelease};
    const BML_GameEventSubscription wildSub{sizeof(wildSub), BML_GAME_EVENT_ANY, onGame,
                                            new TraceCtx{&log, "wild", &releaseCount}, onRelease};
    const BML_CheatEventSubscription cheatSub{sizeof(cheatSub), onCheat,
                                              new TraceCtx{&log, "cheat", &releaseCount}, onRelease};

    ASSERT_EQ(BML_OK, events->SubscribeGame(modA.Context, &specSub, &hSpec));
    ASSERT_EQ(BML_OK, events->SubscribeGame(modA.Context, &wildSub, &hWild));
    ASSERT_EQ(BML_OK, events->SubscribeCheat(modA.Context, &cheatSub, &hCheat));

    harness.Host().OnStartLevel();
    harness.Host().EnableCheat(true);
    const std::vector<std::string> expectedFirst{
        "spec:" + std::to_string(BML_GAME_EVENT_START_LEVEL),
        "wild:" + std::to_string(BML_GAME_EVENT_START_LEVEL),
        "cheat:on",
    };
    EXPECT_EQ(log, expectedFirst);

    // Cross-owner Unsubscribe returns ACCESS_DENIED and leaves listener alive.
    EXPECT_EQ(BML_ERROR_ACCESS_DENIED, events->Unsubscribe(modB.Context, hSpec));
    EXPECT_EQ(releaseCount, 0);

    // Independent Unsubscribe removes only hSpec and runs its Release immediately.
    EXPECT_EQ(BML_OK, events->Unsubscribe(modA.Context, hSpec));
    EXPECT_EQ(releaseCount, 1);
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE, events->Unsubscribe(modA.Context, hSpec));

    log.clear();
    harness.Host().OnStartLevel();
    ASSERT_EQ(log.size(), 1u);
    EXPECT_EQ(log[0], "wild:" + std::to_string(BML_GAME_EVENT_START_LEVEL));

    EXPECT_EQ(BML_OK, events->Unsubscribe(modA.Context, hWild));
    EXPECT_EQ(BML_OK, events->Unsubscribe(modA.Context, hCheat));
    EXPECT_EQ(releaseCount, 3);
}

TEST(EventApiContractTest, TopologicalOrderMixedFiltersCommandPhasesAndOwnerScopedConfig) {
    HeadlessEventHost harness;
    harness.SetUp();

    const BML_EventInterface *events = HeadlessEventHost::GetEventApi();
    ASSERT_NE(events, nullptr);

    static const BML_ModCallbacks emptyCb = BML_MOD_CALLBACKS_INIT;
    const auto defA = MakeDef("test.event.topo_a");
    const auto defB = MakeDef("test.event.topo_b");
    const auto apiA = MakeNativeApi(defA, emptyCb);
    const auto apiB = MakeNativeApi(defB, emptyCb);
    auto modA = harness.InstallNativeMod(&apiA);
    auto modB = harness.InstallNativeMod(&apiB);

    struct Tag {
        std::vector<std::string> *Log;
        std::string Name;
    };
    std::vector<std::string> log;
    auto delTag = [](void *ud) { delete static_cast<Tag *>(ud); };
    auto onGame = [](void *ud, BML_ModContextHandle, const BML_GameEventPayload *) -> int {
        auto *t = static_cast<Tag *>(ud);
        t->Log->push_back(t->Name);
        return BML_OK;
    };

    BML_EventHandle h = 0;
    const BML_GameEventSubscription aWild1{sizeof(aWild1), BML_GAME_EVENT_ANY, onGame,
                                           new Tag{&log, "A:wild1"}, delTag};
    const BML_GameEventSubscription aSpec1{sizeof(aSpec1), BML_GAME_EVENT_START_LEVEL, onGame,
                                           new Tag{&log, "A:spec1"}, delTag};
    const BML_GameEventSubscription aWild2{sizeof(aWild2), BML_GAME_EVENT_ANY, onGame,
                                           new Tag{&log, "A:wild2"}, delTag};
    const BML_GameEventSubscription bSpec1{sizeof(bSpec1), BML_GAME_EVENT_START_LEVEL, onGame,
                                           new Tag{&log, "B:spec1"}, delTag};
    const BML_GameEventSubscription bWild1{sizeof(bWild1), BML_GAME_EVENT_ANY, onGame,
                                           new Tag{&log, "B:wild1"}, delTag};
    ASSERT_EQ(BML_OK, events->SubscribeGame(modA.Context, &aWild1, &h));
    ASSERT_EQ(BML_OK, events->SubscribeGame(modA.Context, &aSpec1, &h));
    ASSERT_EQ(BML_OK, events->SubscribeGame(modA.Context, &aWild2, &h));
    ASSERT_EQ(BML_OK, events->SubscribeGame(modB.Context, &bSpec1, &h));
    ASSERT_EQ(BML_OK, events->SubscribeGame(modB.Context, &bWild1, &h));

    harness.Host().OnStartLevel();
    const std::vector<std::string> expectedTopo{"A:wild1", "A:spec1", "A:wild2", "B:spec1",
                                                "B:wild1"};
    EXPECT_EQ(log, expectedTopo);

    // Command Pre/Post phase filters.
    std::vector<std::string> cmdLog;
    auto onCmd = [](void *ud, BML_ModContextHandle, const BML_CommandEvent *ev) -> int {
        auto *t = static_cast<Tag *>(ud);
        t->Log->push_back(t->Name + ":" + std::to_string(ev->Phase) + ":" + ev->Name);
        return BML_OK;
    };
    const BML_CommandEventSubscription preSub{sizeof(preSub), BML_COMMAND_EVENT_PRE, onCmd,
                                              new Tag{&cmdLog, "pre"}, delTag};
    const BML_CommandEventSubscription anySub{sizeof(anySub), BML_COMMAND_EVENT_PHASE_ANY, onCmd,
                                              new Tag{&cmdLog, "any"}, delTag};
    const BML_CommandEventSubscription postSub{sizeof(postSub), BML_COMMAND_EVENT_POST, onCmd,
                                               new Tag{&cmdLog, "post"}, delTag};
    ASSERT_EQ(BML_OK, events->SubscribeCommand(modA.Context, &preSub, &h));
    ASSERT_EQ(BML_OK, events->SubscribeCommand(modA.Context, &anySub, &h));
    ASSERT_EQ(BML_OK, events->SubscribeCommand(modA.Context, &postSub, &h));

    BML::CommandRecord fakeCmd;
    fakeCmd.Info.Name = "ping";
    const std::vector<std::string> cmdArgs{"ping", "42"};
    harness.Host().GetEventApi().DispatchCommand(BML_COMMAND_EVENT_PRE, &fakeCmd, cmdArgs);
    harness.Host().GetEventApi().DispatchCommand(BML_COMMAND_EVENT_POST, &fakeCmd, cmdArgs);
    const std::vector<std::string> expectedCmd{
        "pre:" + std::to_string(BML_COMMAND_EVENT_PRE) + ":ping",
        "any:" + std::to_string(BML_COMMAND_EVENT_PRE) + ":ping",
        "any:" + std::to_string(BML_COMMAND_EVENT_POST) + ":ping",
        "post:" + std::to_string(BML_COMMAND_EVENT_POST) + ":ping",
    };
    EXPECT_EQ(cmdLog, expectedCmd);

    // Owner-scoped Config delivery + Category/Key filter + reentrancy suppression.
    struct CfgCtx {
        ModContext *Host;
        ModRecord *Owner;
        std::vector<std::string> *Log;
        std::string Tag;
        bool Recurse = false;
    };
    std::vector<std::string> cfgLog;
    auto onCfg = [](void *ud, BML_ModContextHandle, const BML_ConfigEvent *ev) -> int {
        auto *c = static_cast<CfgCtx *>(ud);
        c->Log->push_back(c->Tag + ":" + ev->Category + "/" + ev->Key);
        if (c->Recurse) {
            c->Recurse = false;
            // Same (owner, category, key) must be suppressed; different key must deliver.
            c->Host->GetEventApi().DispatchConfig(c->Owner, ev->Category, ev->Key, nullptr);
            c->Host->GetEventApi().DispatchConfig(c->Owner, ev->Category, "OtherKey", nullptr);
        }
        return BML_OK;
    };
    auto delCfg = [](void *ud) { delete static_cast<CfgCtx *>(ud); };

    const BML_ConfigEventSubscription aAll{sizeof(aAll), nullptr, nullptr, onCfg,
                                           new CfgCtx{&harness.Host(), modA.Record, &cfgLog,
                                                      "A:all", true},
                                           delCfg};
    const BML_ConfigEventSubscription aFiltered{sizeof(aFiltered), "Audio", "Volume", onCfg,
                                                new CfgCtx{&harness.Host(), modA.Record, &cfgLog,
                                                           "A:vol", false},
                                                delCfg};
    const BML_ConfigEventSubscription bAll{sizeof(bAll), nullptr, nullptr, onCfg,
                                           new CfgCtx{&harness.Host(), modB.Record, &cfgLog,
                                                      "B:all", false},
                                           delCfg};
    ASSERT_EQ(BML_OK, events->SubscribeConfig(modA.Context, &aAll, &h));
    ASSERT_EQ(BML_OK, events->SubscribeConfig(modA.Context, &aFiltered, &h));
    ASSERT_EQ(BML_OK, events->SubscribeConfig(modB.Context, &bAll, &h));

    harness.Host().GetEventApi().DispatchConfig(modA.Record, "Audio", "Volume", nullptr);
    // B must NOT receive A's config event; reentrant ("Audio", "Volume") suppressed;
    // ("Audio", "OtherKey") delivered to A:all only (not A:vol).
    const std::vector<std::string> expectedCfg{
        "A:all:Audio/Volume",
        "A:all:Audio/OtherKey",
        "A:vol:Audio/Volume",
    };
    EXPECT_EQ(cfgLog, expectedCfg);
}

TEST(EventApiContractTest, SeqLimitSnapshotSelfCancelDeferralAndFailureIsolation) {
    HeadlessEventHost harness;
    harness.SetUp();

    const BML_EventInterface *events = HeadlessEventHost::GetEventApi();
    ASSERT_NE(events, nullptr);

    static const BML_ModCallbacks emptyCb = BML_MOD_CALLBACKS_INIT;
    const auto defA = MakeDef("test.event.snap_a");
    const auto defF = MakeDef("test.event.snap_fail");
    const auto defB = MakeDef("test.event.snap_b");
    const auto apiA = MakeNativeApi(defA, emptyCb);
    const auto apiF = MakeNativeApi(defF, emptyCb);
    const auto apiB = MakeNativeApi(defB, emptyCb);
    auto modA = harness.InstallNativeMod(&apiA);
    auto modF = harness.InstallNativeMod(&apiF);
    auto modB = harness.InstallNativeMod(&apiB);

    struct State {
        HeadlessEventHost *Harness = nullptr;
        const BML_EventInterface *Events = nullptr;
        BML_ModContextHandle CtxA = 0;
        BML_EventHandle H1 = 0;
        BML_EventHandle H2 = 0;
        BML_EventHandle HLate = 0;
        bool ReleasedH1DuringCallback = false;
        int ReleaseH1Count = 0;
        int ReleaseH2Count = 0;
        int FailCalls = 0;
        std::vector<std::string> Log;
    } st;
    st.Harness = &harness;
    st.Events = events;
    st.CtxA = modA.Context;

    auto onLate = [](void *ud, BML_ModContextHandle, const BML_GameEventPayload *) -> int {
        static_cast<State *>(ud)->Log.push_back("A:late");
        return BML_OK;
    };
    auto onA1 = [](void *ud, BML_ModContextHandle, const BML_GameEventPayload *) -> int {
        auto *s = static_cast<State *>(ud);
        s->Log.push_back("A:1");
        // Cancel self and unexecuted sibling H2; add late listener; fire nested dispatch.
        EXPECT_EQ(BML_OK, s->Events->Unsubscribe(s->CtxA, s->H1));
        EXPECT_EQ(s->ReleaseH1Count, 0); // Self-release must be deferred while in-flight!
        s->ReleasedH1DuringCallback = (s->ReleaseH1Count > 0);
        EXPECT_EQ(BML_OK, s->Events->Unsubscribe(s->CtxA, s->H2));
        EXPECT_EQ(s->ReleaseH2Count, 1); // Unexecuted sibling releases immediately.

        const BML_GameEventSubscription lateSub{
            sizeof(lateSub), BML_GAME_EVENT_START_LEVEL,
            [](void *u, BML_ModContextHandle, const BML_GameEventPayload *) -> int {
                static_cast<State *>(u)->Log.push_back("A:late");
                return BML_OK;
            },
            s, nullptr};
        EXPECT_EQ(BML_OK, s->Events->SubscribeGame(s->CtxA, &lateSub, &s->HLate));
        // Nested dispatch sees A:late (seqLimit captured AFTER SubscribeGame),
        // while outer dispatch's seqLimit excludes A:late!
        s->Harness->Host().OnStartLevel();
        return BML_OK;
    };
    auto onA2 = [](void *ud, BML_ModContextHandle, const BML_GameEventPayload *) -> int {
        static_cast<State *>(ud)->Log.push_back("A:2");
        return BML_OK;
    };
    auto onFail = [](void *ud, BML_ModContextHandle, const BML_GameEventPayload *) -> int {
        auto *s = static_cast<State *>(ud);
        ++s->FailCalls;
        s->Log.push_back("F:fail");
        return BML_ERROR_FAIL;
    };
    auto onB = [](void *ud, BML_ModContextHandle, const BML_GameEventPayload *) -> int {
        static_cast<State *>(ud)->Log.push_back("B:ok");
        return BML_OK;
    };
    (void)onLate;

    const BML_GameEventSubscription subA1{
        sizeof(subA1), BML_GAME_EVENT_START_LEVEL, onA1, &st,
        [](void *ud) { ++static_cast<State *>(ud)->ReleaseH1Count; }};
    const BML_GameEventSubscription subA2{
        sizeof(subA2), BML_GAME_EVENT_START_LEVEL, onA2, &st,
        [](void *ud) { ++static_cast<State *>(ud)->ReleaseH2Count; }};
    const BML_GameEventSubscription subF{sizeof(subF), BML_GAME_EVENT_START_LEVEL, onFail, &st,
                                         nullptr};
    const BML_GameEventSubscription subB{sizeof(subB), BML_GAME_EVENT_START_LEVEL, onB, &st,
                                         nullptr};

    ASSERT_EQ(BML_OK, events->SubscribeGame(modA.Context, &subA1, &st.H1));
    ASSERT_EQ(BML_OK, events->SubscribeGame(modA.Context, &subA2, &st.H2));
    BML_EventHandle hF = 0, hB = 0;
    ASSERT_EQ(BML_OK, events->SubscribeGame(modF.Context, &subF, &hF));
    ASSERT_EQ(BML_OK, events->SubscribeGame(modB.Context, &subB, &hB));

    harness.Host().OnStartLevel();

    EXPECT_FALSE(st.ReleasedH1DuringCallback);
    EXPECT_EQ(st.ReleaseH1Count, 1); // Deferred release ran once callback exited!
    EXPECT_EQ(st.ReleaseH2Count, 1);
    EXPECT_EQ(st.FailCalls, 1); // F failed on nested dispatch and was isolated thereafter!
    EXPECT_TRUE(modF.Native->IsFailed());

    // Exact trace:
    // Outer hits A:1 -> nested dispatch runs A:late, F:fail (fails F), B:ok ->
    // outer skips canceled A:2 and excludes A:late, skips failed F, runs B:ok.
    const std::vector<std::string> expected{"A:1", "A:late", "F:fail", "B:ok", "B:ok"};
    EXPECT_EQ(st.Log, expected);
}

TEST(EventApiContractTest, OnLoadReentrantSubscriptionAndFailedActivationCleanup) {
    HeadlessEventHost harness;
    harness.SetUp();

    struct LoadState {
        HeadlessEventHost *Harness = nullptr;
        int Calls = 0;
        int Releases = 0;
        bool ShouldFail = false;
    };
    static LoadState *g_State = nullptr;
    LoadState state{&harness, 0, 0, true};
    g_State = &state;

    auto onLoad = [](void *, BML_ModContextHandle ctx) -> int {
        const BML_EventInterface *events = HeadlessEventHost::GetEventApi();
        BML_EventHandle h = 0;
        const BML_GameEventSubscription sub{
            sizeof(sub),
            BML_GAME_EVENT_START_LEVEL,
            [](void *ud, BML_ModContextHandle, const BML_GameEventPayload *) -> int {
                ++static_cast<LoadState *>(ud)->Calls;
                return BML_OK;
            },
            g_State,
            [](void *ud) { ++static_cast<LoadState *>(ud)->Releases; }};
        const int rc = events->SubscribeGame(ctx, &sub, &h);
        if (rc != BML_OK)
            return rc;
        // Event fired synchronously inside OnLoad must reach this mod immediately!
        g_State->Harness->Host().OnStartLevel();
        return g_State->ShouldFail ? BML_ERROR_FAIL : BML_OK;
    };

    const BML_ModCallbacks cbs{sizeof(BML_ModCallbacks), onLoad, nullptr, nullptr, nullptr};
    const auto def = MakeDef("test.event.onload_fail");
    const auto api = MakeNativeApi(def, cbs);
    auto installed = harness.InstallNativeMod(&api, /*expectLoadOk=*/false);

    EXPECT_EQ(state.Calls, 1); // Received event during OnLoad
    EXPECT_TRUE(installed.Native->IsFailed());

    // Simulate failed activation cleanup: must cancel and release the subscription.
    harness.Host().CleanupModState(installed.Record->GetID());
    EXPECT_EQ(state.Releases, 1);
    EXPECT_FALSE(harness.Host().GetEventApi().Registry().HasLiveEntries(installed.Record));

    harness.Host().OnStartLevel();
    EXPECT_EQ(state.Calls, 1); // Zero further deliveries after cleanup
    g_State = nullptr;
}

TEST(EventApiContractTest, CppSdkEventViewAndUnloadRetirementThroughRealHostEventApi) {
    HeadlessEventHost harness;
    harness.SetUp();

    struct SdkMod final : BML::Mod::Instance {
        std::vector<std::string> Log;
        BML::EventHandle HStart;

        void OnLoad(const BML::Context &ctx) override {
            auto h = ctx.Events().OnStartLevel([this] { Log.push_back("cpp:start"); });
            ASSERT_TRUE(h);
            HStart = std::move(h).Value();
            ASSERT_TRUE(ctx.Events().OnAnyGameEvent([this](BML::GameEvent ev) {
                if (ev == BML::GameEvent::StartLevel)
                    Log.push_back("cpp:any");
            }));
            ASSERT_TRUE(ctx.Events().OnConfigChanged(
                "Gameplay", "Speed",
                [this](const BML::Mod::ConfigEvent &ev) {
                    Log.push_back("cpp:cfg:" + std::string(ev.Category) + "/" +
                                  std::string(ev.Key));
                }));
            ASSERT_TRUE(ctx.Events().OnCheatChanged([this](const BML::Mod::CheatEvent &ev) {
                Log.push_back(ev.Enabled ? "cpp:cheat:1" : "cpp:cheat:0");
            }));
        }
    };

    const auto def = MakeDef("test.event.cpp_sdk");
    static constexpr BML_ModCallbacks cbs = BML::Mod::Detail::Export<SdkMod>::Callbacks();
    const BML_ModInterface api{
        BML_IFACE_HEADER(BML_ModInterface, BML_MOD_INTERFACE_ID, BML_MOD_INTERFACE_MAJOR, 0),
        &def,
        &cbs,
        &BML::Mod::Detail::Export<SdkMod>::Create,
        &BML::Mod::Detail::Export<SdkMod>::Destroy,
    };

    auto installed = harness.InstallNativeMod(&api);
    auto *slot = static_cast<BML::Mod::Detail::ModSlot<SdkMod> *>(installed.Native->Instance());
    ASSERT_NE(slot, nullptr);

    harness.Host().OnStartLevel();
    harness.Host().GetEventApi().DispatchConfig(installed.Record, "Gameplay", "Other", nullptr);
    harness.Host().GetEventApi().DispatchConfig(installed.Record, "Gameplay", "Speed", nullptr);
    harness.Host().EnableCheat(true);

    const std::vector<std::string> expected{"cpp:start", "cpp:any", "cpp:cfg:Gameplay/Speed",
                                            "cpp:cheat:1"};
    EXPECT_EQ(slot->ModInstance.Log, expected);

    // Unload must retire every SDK-owned event registration cleanly on the host!
    EXPECT_EQ(BML_OK, installed.Native->Unload());
    EXPECT_FALSE(harness.Host().GetEventApi().Registry().HasLiveEntries(installed.Record));

    slot->ModInstance.Log.clear();
    harness.Host().OnStartLevel();
    EXPECT_TRUE(slot->ModInstance.Log.empty());
}

#if BML_ENABLE_ANGELSCRIPT && defined(BML_TEST_ANGELSCRIPT_PLUGIN_PATH)
TEST(EventApiContractTest, UnifiedCNativeCppAndAngelScriptTraceWithHotReloadGenerationSwitch) {
    if (!std::filesystem::exists(BML_TEST_ANGELSCRIPT_PLUGIN_PATH))
        GTEST_SKIP() << "AngelScript plugin not built at " << BML_TEST_ANGELSCRIPT_PLUGIN_PATH;

    HeadlessEventHost harness;
    harness.SetUp();
    ASSERT_NE(nullptr, harness.CK()->GetTimeManager());
    harness.Host().SetTimeManagerForTest(harness.CK()->GetTimeManager());
    ASSERT_TRUE(BML_RegisterAngelScriptBindingsForContext(&harness.Host()));

    BML_DataShare *store = BML_GetDataShare(nullptr);
    ASSERT_NE(store, nullptr);
    auto readTrace = [store]() -> std::string {
        char buf[512] = {};
        size_t len = 0;
        if (BML_DataShare_CopyEx(store, "event.unified.trace", buf, sizeof(buf), &len) != 1 ||
            len == 0) {
            return {};
        }
        const size_t copyLen = len < sizeof(buf) ? len : (sizeof(buf) - 1);
        std::string cur(buf, copyLen);
        while (!cur.empty() && cur.back() == '\0')
            cur.pop_back();
        return cur;
    };
    auto appendTrace = [store, readTrace](const std::string &token) {
        std::string cur = readTrace();
        if (!cur.empty())
            cur += ";";
        cur += token;
        BML_DataShare_Set(store, "event.unified.trace", cur.c_str(), cur.size() + 1);
    };
    auto resetTrace = [store]() {
        BML_DataShare_Set(store, "event.unified.trace", "", 1);
    };

    // 1. Native C mod
    static const BML_ModCallbacks emptyCb = BML_MOD_CALLBACKS_INIT;
    const auto cDef = MakeDef("test.event.unified.c");
    const auto cApi = MakeNativeApi(cDef, emptyCb);
    auto cMod = harness.InstallNativeMod(&cApi);
    const BML_EventInterface *events = HeadlessEventHost::GetEventApi();
    BML_EventHandle cHandle = 0;
    const BML_GameEventSubscription cSub{
        sizeof(cSub),
        BML_GAME_EVENT_START_LEVEL,
        [](void *ud, BML_ModContextHandle, const BML_GameEventPayload *) -> int {
            (*static_cast<decltype(appendTrace) *>(ud))("c:start");
            return BML_OK;
        },
        &appendTrace,
        nullptr};
    ASSERT_EQ(BML_OK, events->SubscribeGame(cMod.Context, &cSub, &cHandle));

    // 2. Native C++ SDK mod
    struct CppMod final : BML::Mod::Instance {
        decltype(appendTrace) *Append = nullptr;
        void OnLoad(const BML::Context &ctx) override {
            ASSERT_TRUE(ctx.Events().OnStartLevel([this] {
                if (Append)
                    (*Append)("cpp:start");
            }));
        }
    };
    const auto cppDef = MakeDef("test.event.unified.cpp");
    static constexpr BML_ModCallbacks cppCbs = BML::Mod::Detail::Export<CppMod>::Callbacks();
    const BML_ModInterface cppApi{
        BML_IFACE_HEADER(BML_ModInterface, BML_MOD_INTERFACE_ID, BML_MOD_INTERFACE_MAJOR, 0),
        &cppDef, &cppCbs, &BML::Mod::Detail::Export<CppMod>::Create,
        &BML::Mod::Detail::Export<CppMod>::Destroy};
    auto cppMod = harness.InstallNativeMod(&cppApi);
    static_cast<BML::Mod::Detail::ModSlot<CppMod> *>(cppMod.Native->Instance())
        ->ModInstance.Append = &appendTrace;

    // 3. AngelScript mod on disk (supports hot reload!)
    const auto scriptDir = harness.WorkDir() / "as_unified_mod";
    std::filesystem::create_directories(scriptDir);
    const auto scriptFile = scriptDir / "UnifiedEvent.mod.as";
    auto writeScript = [&](const char *versionTag) {
        std::ofstream out(scriptFile, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.good());
        out << "[bml.mod id=\"test.event.unified.as\" name=\"UnifiedAS\" version=\"1.0.0\" author=\"Test\"]\n"
               "class UnifiedAsMod {\n"
               "    void OnLoad(const BML::Context &in ctx) {\n"
               "        ctx.Events().OnStartLevel(BML::EventCallback(this.OnStart));\n"
               "    }\n"
               "    void OnStart(const BML::Context &in ctx) {\n"
               "        string cur;\n"
               "        ctx.DataShare().ReadString(\"event.unified.trace\", cur);\n"
               "        if (cur.length() > 0) cur += \";\";\n"
               "        cur += \"as:" << versionTag << ":start\";\n"
               "        ctx.DataShare().SetString(\"event.unified.trace\", cur);\n"
               "    }\n"
               "}\n";
    };
    writeScript("v1");

    BML::ScriptModDefinition asDef;
    asDef.Id = "test.event.unified.as";
    asDef.Name = "UnifiedAS";
    asDef.Version = "1.0.0";
    asDef.Author = "Test";
    asDef.ClassName = "UnifiedAsMod";
    BML::ScriptModEntry asEntry;
    asEntry.RootDirectory = utils::Utf8ToUtf16(scriptDir.string());
    asEntry.EntryPath = utils::Utf8ToUtf16(scriptFile.string());

    BML::ScriptModRuntime asRuntime("test.event.unified.as");
    BML::ScriptDiagnostic diag;
    {
        std::ifstream in(scriptFile, std::ios::binary);
        std::string code((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        ASSERT_TRUE(asRuntime.LoadModuleFromCode(harness.CK(), code, scriptFile.string(), diag))
            << diag.Message;
    }

    auto scriptMod = std::make_unique<BML::ScriptMod>(&harness.Host(), asDef, asEntry,
                                                      std::move(asRuntime));
    ASSERT_TRUE(harness.Loader().RegisterModForTest(&scriptMod->Registration()));
    struct ScriptModGuard {
        HeadlessEventHost &Harness;
        std::unique_ptr<BML::ScriptMod> &Mod;
        bool Active = true;
        ~ScriptModGuard() {
            if (Active && Mod) {
                Mod->OnUnload();
                (void)Harness.Loader().UnregisterModForTest(&Mod->Registration());
                Mod.reset();
            }
            (void)BML_UnregisterAngelScriptBindings(&Harness.Host());
        }
    } scriptGuard{harness, scriptMod};
    harness.Loader().AddActiveModForTest(&scriptMod->Registration());
    scriptMod->OnLoad();
    ASSERT_TRUE(scriptMod->IsLoaded()) << scriptMod->GetLastDiagnostic();
    EXPECT_EQ(1u, scriptMod->GetActiveEventListenerCount());

    // Unified single-dispatch trace across C + C++ + AngelScript with zero double delivery!
    resetTrace();
    harness.Host().OnStartLevel();
    EXPECT_EQ("c:start;cpp:start;as:v1:start", readTrace());

    // Hot reload script mod to v2: old generation retired, same-frame fenced, next frame delivers v2 only!
    writeScript("v2");
    BML::ScriptModReloadOptions reloadOpts;
    const BML::ScriptModReloadResult reloadRes = scriptMod->TryHotReload(reloadOpts);
    ASSERT_TRUE(reloadRes.Success) << reloadRes.Diagnostic;
    EXPECT_EQ(1u, scriptMod->GetActiveEventListenerCount());

    // Same frame after hot reload is fenced for the script mod while C and C++ still fire.
    resetTrace();
    harness.Host().OnStartLevel();
    EXPECT_EQ("c:start;cpp:start", readTrace());

    // Advance tick count to lift same-frame fence -> v2 fires cleanly, v1 is completely gone!
    ASSERT_NE(nullptr, harness.Host().GetTimeManager());
    const CKDWORD prevTick = harness.Host().GetTimeManager()->GetMainTickCount();
    harness.Host().GetTimeManager()->OnCKPlay();
    harness.Host().GetTimeManager()->PreProcess();
    EXPECT_GT(harness.Host().GetTimeManager()->GetMainTickCount(), prevTick);
    resetTrace();
    harness.Host().OnStartLevel();
    EXPECT_EQ("c:start;cpp:start;as:v2:start", readTrace());

    scriptMod->OnUnload();
    EXPECT_EQ(0u, scriptMod->GetActiveEventListenerCount());
    EXPECT_FALSE(harness.Host().GetEventApi().Registry().HasLiveEntries(&scriptMod->Registration()));
    EXPECT_TRUE(harness.Loader().UnregisterModForTest(&scriptMod->Registration()));
    scriptMod.reset();
    scriptGuard.Active = false;
    EXPECT_EQ(BML_OK, events->Unsubscribe(cMod.Context, cHandle));
    EXPECT_TRUE(BML_UnregisterAngelScriptBindings(&harness.Host()));
}
#endif

} // namespace
