#include <gtest/gtest.h>

#include <angelscript.h>
#include <CKAll.h>
#define ONIG_ESCAPE_REGEX_T_COLLISION
#include <oniguruma.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "AngelScript/AngelScriptBindings.h"
#include "AngelScript/Bindings/ScriptBindingContext.h"
#include "AngelScript/CKAngelScriptAdapter.h"
#include "AngelScript/ScriptCallbackDispatcher.h"
#include "AngelScript/ScriptEventService.h"
#include "AngelScript/ScriptMod.h"
#include "AngelScript/ScriptModContextView.h"
#include "AngelScript/ScriptModEntryScanner.h"
#include "AngelScript/ScriptModRuntime.h"
#include "AngelScript/ScriptSourceSnapshotBuilder.h"
#include "AngelScript/ScriptStringInterop.h"
#include "Api/EventApi.h"
#include "BML/DataShare.h"
#include "BML/DataShare.hpp"
#include "BML/Detail/Format.hpp"
#include "Loader/ModContext.h"
#include "Timer/TimerScheduler.h"
#include "UI/Overlay.h"
#define BML_SCRIPT_API_DUMP_ENGINE_ONLY
#include "ScriptApiDump.h"
#include "Utils/PathUtils.h"
#include "Utils/StringUtils.h"

namespace BML {
namespace Test {

namespace {

namespace fs = std::filesystem;

std::string ReadTextFileUtf8(const fs::path &path) {
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return {};
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

void CompilePositiveRepoScript(CKContext *ckContext, const fs::path &relPath, int index) {
    const fs::path repoRoot(BML_TEST_REPO_ROOT);
    const fs::path absPath = repoRoot / relPath;
    ASSERT_TRUE(fs::exists(absPath)) << "Missing script file: " << absPath.string();

    ScriptModEntry entry;
    entry.SourceKind = ScriptModEntrySourceKind::SingleFile;
    const auto sourceUtf8 = absPath.u8string();
    entry.SourcePath.assign(sourceUtf8.begin(), sourceUtf8.end());
    entry.RootDirectory = utils::GetDirectoryUtf8(entry.SourcePath);
    entry.EntryPath = entry.SourcePath;
    entry.EntryFilename = utils::GetFileNameUtf8(entry.SourcePath);

    ScriptSourceSnapshot snapshot;
    ScriptDiagnostic diag;
    ASSERT_TRUE(ScriptSourceSnapshotBuilder().Build(entry, snapshot, diag))
        << relPath.string() << ": " << diag.Message;

    ScriptModRuntime runtime("bml.test.lifecycle." + std::to_string(index));
    const bool loaded = runtime.LoadModuleFromSections(ckContext, snapshot.Sections, relPath.string(), diag);
    EXPECT_TRUE(loaded) << relPath.string() << ": " << diag.Message << "\n" << diag.RawMessage;
    EXPECT_TRUE(runtime.Release(ckContext, &diag)) << relPath.string() << ": " << diag.Message;
}

void CompileTutorialStagedScripts(CKContext *ckContext) {
    const fs::path tutorialDir = fs::path(BML_TEST_REPO_ROOT) / "docs/zh-CN/script-mod-tutorial";
    ASSERT_TRUE(fs::exists(tutorialDir)) << "Missing tutorial directory: " << tutorialDir.string();

    std::vector<fs::path> markdownFiles;
    for (const auto &entry : fs::directory_iterator(tutorialDir)) {
        if (!entry.is_regular_file())
            continue;
        const std::string name = entry.path().filename().string();
        if (name.rfind("tutorial-", 0) == 0 && entry.path().extension() == ".md")
            markdownFiles.push_back(entry.path());
    }
    std::sort(markdownFiles.begin(), markdownFiles.end());

    size_t stagedCount = 0;
    for (const fs::path &mdPath : markdownFiles) {
        const std::string content = ReadTextFileUtf8(mdPath);
        size_t pos = 0;
        size_t blockIndex = 0;
        const std::string fenceStart = "```angelscript\n";
        while ((pos = content.find(fenceStart, pos)) != std::string::npos) {
            const size_t bodyStart = pos + fenceStart.size();
            const size_t bodyEnd = content.find("```", bodyStart);
            if (bodyEnd == std::string::npos)
                break;
            std::string block = content.substr(bodyStart, bodyEnd - bodyStart);
            pos = bodyEnd + 3;

            const size_t currentIndex = blockIndex++;
            size_t lineCount = 0;
            for (char ch : block) {
                if (ch == '\n')
                    ++lineCount;
            }
            if (!block.empty() && block.back() != '\n')
                ++lineCount;

            if (block.find("[bml.mod") == std::string::npos ||
                block.find("class ") == std::string::npos || lineCount < 5) {
                continue;
            }

            const std::string identity =
                "docs.api." + mdPath.stem().string() + "." + std::to_string(currentIndex);
            ScriptModRuntime runtime("bml.test." + identity);
            ScriptDiagnostic diag;
            const bool loaded = runtime.LoadModuleFromCode(ckContext, block, identity + ".mod.as", diag);
            EXPECT_TRUE(loaded) << identity << ": " << diag.Message << "\n" << diag.RawMessage;
            EXPECT_TRUE(runtime.Release(ckContext, &diag)) << identity << ": " << diag.Message;
            ++stagedCount;
        }
    }
    EXPECT_GE(stagedCount, 13u);
}

void ExpectNegativeScriptFails(CKContext *ckContext, const char *name, const char *code) {
    ScriptModRuntime runtime(std::string("bml.test.negative.") + name);
    ScriptDiagnostic diag;
    const bool loaded = runtime.LoadModuleFromCode(ckContext, code, std::string(name) + ".as", diag);
    EXPECT_FALSE(loaded) << "Expected compile failure for legacy/removed API test: " << name;
    (void)runtime.Release(ckContext, nullptr);
}

asIScriptEngine *BorrowEngineFromContext(CKContext *ckContext) {
    ::CKAngelScriptAdapter adapter;
    EXPECT_TRUE(adapter.Refresh(ckContext)) << adapter.GetDiagnostic();
    if (!adapter.IsAvailable())
        return nullptr;
    asIScriptEngine *engine = nullptr;
    CKAngelScriptResult borrowResult = {};
    adapter.GetApi().InitResult(&borrowResult);
    EXPECT_EQ(CKAS_OK, adapter.GetApi().BorrowEngine(adapter.GetAngelScript(), &engine, &borrowResult));
    return engine;
}

bool RunBoolFunction(asIScriptEngine *engine, const char *moduleName, const char *funcDecl,
                     bool &outResult) {
    outResult = false;
    if (!engine)
        return false;
    asIScriptModule *module = engine->GetModule(moduleName);
    if (!module)
        return false;
    asIScriptFunction *func = module->GetFunctionByDecl(funcDecl);
    if (!func)
        return false;
    asIScriptContext *ctx = engine->RequestContext();
    if (!ctx)
        return false;
    bool ok = false;
    if (ctx->Prepare(func) >= 0 && ctx->Execute() == asEXECUTION_FINISHED) {
        outResult = ctx->GetReturnByte() != 0;
        ok = true;
    }
    engine->ReturnContext(ctx);
    return ok;
}

} // namespace

class ScriptExtensionLifecycleTest : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        ASSERT_EQ(CK_OK, CKStartUp());

        CKPluginManager *plugins = CKGetPluginManager();
        ASSERT_NE(nullptr, plugins);
        std::string pluginPath = BML_TEST_ANGELSCRIPT_PLUGIN_PATH;
        ASSERT_TRUE(fs::exists(pluginPath)) << "Missing AngelScript plugin: " << pluginPath;
        ASSERT_EQ(CK_OK, plugins->RegisterPlugin(const_cast<char *>(pluginPath.c_str())));
    }

    static void TearDownTestSuite() {
        CKShutdown();
    }
};

TEST_F(ScriptExtensionLifecycleTest, RegistersCompilesDumpsUnregistersAndReRegistersCleanly) {
    CKContext *ckContext1 = nullptr;
    ASSERT_EQ(CK_OK, CKCreateContext(&ckContext1, nullptr, 0, 0));
    ASSERT_NE(nullptr, ckContext1);

    {
        ModContext modContext1(ckContext1);
        ASSERT_TRUE(BML_RegisterAngelScriptBindingsForContext(&modContext1));
        EXPECT_TRUE(modContext1.IsAngelScriptExtensionRegistered());
        EXPECT_TRUE(modContext1.AreAngelScriptBindingsRegistered());

        ::CKAngelScriptAdapter adapter;
        ASSERT_TRUE(adapter.Refresh(ckContext1)) << adapter.GetDiagnostic();
        ASSERT_STREQ("2.39.0", adapter.GetApi().GetVersion(adapter.GetAngelScript()));
        asIScriptEngine *engine = nullptr;
        CKAngelScriptResult borrowResult = {};
        adapter.GetApi().InitResult(&borrowResult);
        ASSERT_EQ(CKAS_OK, adapter.GetApi().BorrowEngine(adapter.GetAngelScript(), &engine, &borrowResult));
        ASSERT_NE(nullptr, engine);

        if (const char *dumpPath = std::getenv("BML_TEST_DUMP_API_OUT"); dumpPath && dumpPath[0] != '\0') {
            const std::string dumped = DumpBmlScriptApiFromEngine(engine);
            EXPECT_FALSE(dumped.empty());
            std::ofstream out(dumpPath, std::ios::binary | std::ios::trunc);
            ASSERT_TRUE(out.good()) << "Failed to open dump path: " << dumpPath;
            out.write(dumped.data(), static_cast<std::streamsize>(dumped.size()));
            ASSERT_TRUE(out.good());
        }

        const std::vector<const char *> positiveScripts = {
            "examples/script-mod/command-config/CommandConfig.mod.as",
            "examples/script-mod/game-state/GameState.mod.as",
            "examples/script-mod/input-ui/InputUi.mod.as",
            "templates/script-mod-template/HelloScript.mod.as",
            "docs/zh-CN/script-mod-tutorial/assets/CompleteMod.mod.as",
            "tests/player/sdl/DependencyProbe.mod.as",
            "tests/player/sdl/ScriptCommandContractProbe.mod.as",
            "tests/player/sdl/ScriptEventProbe.mod.as",
            "tests/player/sdl/ScriptRuntimeProbe.mod.as",
            "tests/player/sdl/ScriptAccessProbe.mod.as",
            "tests/player/sdl/BehaviorInstallationsProbe.mod.as",
            "tests/ui/fixtures/mod-menu-reload/runtime.mod.as",
            "tests/ui/fixtures/mod-menu-reload/runtime.v2.txt",
            "tests/smoke/AngelScript/BMLAngelScriptCompileErrorSmoke/runtime.recovery.txt",
            "tests/smoke/AngelScript/BMLAngelScriptRuntimeErrorSmoke/runtime.as",
            "tests/smoke/AngelScript/BMLAngelScriptShutdownSmoke/runtime.as",
            "tests/smoke/AngelScript/BMLAngelScriptSingleFileSmoke/BMLAngelScriptSingleFileSmoke.mod.as",
            "tests/smoke/AngelScript/BMLAngelScriptZipSmoke/ZipSmoke.mod.as",
            "tests/smoke/AngelScript/BMLAngelScriptSmoke/runtime.as",
            "tests/smoke/AngelScript/BMLAngelScriptStateReloadSmoke/runtime.as",
            "tests/smoke/AngelScript/BMLAngelScriptStateReloadSmoke/runtime.v2.txt",
            "tests/smoke/AngelScript/BMLAngelScriptStateReloadSmoke/runtime.migrate-fail.txt",
            "tests/smoke/AngelScript/BMLAngelScriptStateReloadSmoke/runtime.restore-fail.txt",
        };
        for (size_t i = 0; i < positiveScripts.size(); ++i) {
            CompilePositiveRepoScript(ckContext1, positiveScripts[i], static_cast<int>(i));
        }
        CompileTutorialStagedScripts(ckContext1);

        // Inline vNext coverage script exercising Context, all 15 views, non-template lists,
        // typed config views, command/timer overloads, 3 DataShare.RequestOnce overloads, and IMC bridge.
        const char *vNextCoverageScript = R"AS(
class VNextCoverageMod {
    BML::InputBlockHandle@ blockHandle;
    BML::EventHandle@ eventHandle;
    BML::TimerHandle@ timerHandle;
    BML::CommandHandle@ cmdHandle;
    BML::DataShareHandle@ dsHandle;

    void OnLoad(const BML::Context &in ctx) {
        ctx.Log().Info("info");
        ctx.Log().Warn("warn");
        ctx.Log().Error("error");

        auto cfg = ctx.Config();
        auto b = cfg.Bool("c", "b", false);
        auto i = cfg.Int("c", "i", 1);
        auto f = cfg.Float("c", "f", 1.5f);
        auto k = cfg.Key("c", "k", BML::Key::F9);
        auto s = cfg.String("c", "s", "v");
        auto ch = cfg.Choice("c", "ch", "a", {"a", "b"});
        b.Get(); i.Get(); f.Get(); k.Get(); s.Get(); ch.Get();

        auto inp = ctx.Input();
        inp.IsKeyPressed(BML::Key::F9);
        inp.AcquireBlock(0, blockHandle);
        if (blockHandle !is null) blockHandle.IsValid();

        ctx.Events().OnStartLevel(BML::EventCallback(this.OnEvent), eventHandle);
        if (eventHandle !is null) eventHandle.IsValid();
        BML::TimerDefinition timerOnceDef;
        timerOnceDef.Name = "cov_once_action";
        timerOnceDef.Type = BML::TIMER_ONCE;
        timerOnceDef.TimeBase = BML::TIMER_TIMEBASE_TICK;
        timerOnceDef.DelayTicks = 1;
        ctx.Timers().Register(timerOnceDef, BML::TimerAction(this.OnTimerAction));
        ctx.Timers().Register(timerOnceDef, BML::TimerCallback(this.OnTimerCallback), timerHandle);
        BML::TimerDefinition timerLoopDef;
        timerLoopDef.Name = "cov_loop_action";
        timerLoopDef.Type = BML::TIMER_LOOP;
        timerLoopDef.TimeBase = BML::TIMER_TIMEBASE_TICK;
        timerLoopDef.DelayTicks = 1;
        ctx.Timers().Register(timerLoopDef, BML::TimerLoopAction(this.OnTimerLoopAction));
        ctx.Timers().Register(timerLoopDef, BML::TimerLoopCallback(this.OnTimerLoopCallback), timerHandle);
        ctx.Timers().After(100.0, BML::TimerAction(this.OnTimerAction));
        ctx.Timers().After(100.0, BML::TimerCallback(this.OnTimerCallback), timerHandle);
        ctx.Timers().Every(100.0, BML::TimerLoopAction(this.OnTimerLoopAction));
        ctx.Timers().EveryTicks(1, BML::TimerLoopCallback(this.OnTimerLoopCallback), timerHandle);
        if (timerHandle !is null) timerHandle.IsValid();

        BML::CommandDefinition def;
        def.Name = "vnext_cov_cmd";
        ctx.Commands().Register(def, BML::CommandAction(this.OnCmdAction));
        def.Name = "vnext_cov_cmd2";
        ctx.Commands().Register(def, BML::CommandHandler(this.OnCmdHandler), cmdHandle,
                                BML::CommandComplete(this.OnCmdComplete));
        if (cmdHandle !is null) cmdHandle.IsValid();
        BML::CommandList@ cmdList;
        ctx.Commands().List(cmdList);
        if (cmdList !is null) {
            uint clen = cmdList.Length;
            bool cempty = cmdList.IsEmpty;
        }
        BML::ModList@ modList;
        ctx.Mods().List(modList);
        if (modList !is null) {
            uint mlen = modList.Length;
            bool mempty = modList.IsEmpty;
        }
        string selfId = ctx.Mods().Id();
        BML::ModRef@ modOwner;
        ctx.Mods().Owner(modOwner);
        BML::ModInfo selfInfo;
        ctx.Mods().Self(selfInfo);
        bool depsOk = false;
        ctx.Mods().CheckDependencies(depsOk);

        ctx.HUD().ShowMessage("ok");
        BML::HUDState hudState;
        ctx.HUD().ReadState(hudState);
        int hudConfigured = hudState.ConfiguredMode;
        int hudEffective = hudState.EffectiveMode;
        int hudMode = 0;
        ctx.HUD().Mode(hudMode);
        ctx.HUD().ConfiguredMode(hudConfigured);
        ctx.HUD().EffectiveMode(hudEffective);
        ctx.HUD().ShowTitle(true);
        ctx.HUD().ShowFPS(true);
        ctx.HUD().ShowSRTimer(true);
        ctx.HUD().ClearTitleOverride();
        ctx.HUD().ClearFPSOverride();
        ctx.HUD().ClearSRTimerOverride();
        ctx.HUD().ClearOverrides();
        BML::UIInputCapture capture;
        ctx.HUD().ReadInputCapture(capture);
        bool capM = capture.WantCaptureMouse;
        bool capK = capture.WantCaptureKeyboard;
        int hudFlags = BML::HUD_NONE | BML::HUD_TITLE | BML::HUD_FPS | BML::HUD_SPEEDRUN | BML::HUD_ALL;
        BML::Bui::ButtonType bt = BML::Bui::BUTTON_MAIN;
        string chordText = BML::Bui::KeyChordToString(0);
        string keyName = ImGui::GetKeyName(ImGuiKey_Space);
        if (bt == BML::Bui::BUTTON_MAIN && chordText.length() >= 0 && keyName.length() >= 0) {}
        BML::Engine::View@ engineView = ctx.Engine();
        BML::Physics::View@ physicsView = ctx.Physics();
        BML::Text::View@ textView = ctx.Text();
        BML::Behavior::Session@ behaviorSession = ctx.Behavior();
        if (engineView !is null && physicsView !is null && textView !is null && behaviorSession !is null) {
            engineView.IsValid();
            physicsView.IsValid();
            textView.IsValid();
            behaviorSession.IsValid();
        }
        ctx.Menu().IsValid();
        ctx.Menu().OpenModsMenu();
        ctx.Menu().CloseModsMenu();
        ctx.Menu().OpenMapMenu();
        ctx.Menu().CloseMapMenu();
        BML::EventHandle@ guiHandle;
        ctx.Events().OnGUI(BML::GUICallback(this.OnGUI));
        ctx.Events().OnGUI(BML::GUICallback(this.OnGUI), guiHandle);
        ctx.Events().OnGUI(BML::EventCallback(this.OnEvent));
        ctx.Events().OnGUI(BML::EventCallback(this.OnEvent), guiHandle);
        if (guiHandle !is null) guiHandle.IsValid();
        BML::Gameplay::View@ gameplay = ctx.Gameplay();
        gameplay.IsValid();
        bool inLevel = gameplay.IsInLevel();
        BML::Gameplay::CatalogList@ catalog;
        gameplay.Catalog(catalog);
        if (catalog !is null) {
            uint clen = catalog.Length;
            bool cempty = catalog.IsEmpty;
        }
        BML::Gameplay::CheckpointList@ checkpoints;
        gameplay.Checkpoints(checkpoints);
        if (checkpoints !is null) {
            uint klen = checkpoints.Length;
            bool kempty = checkpoints.IsEmpty;
        }
        BML::Gameplay::ResetpointList@ resetpoints;
        gameplay.Resetpoints(resetpoints);
        if (resetpoints !is null) {
            uint rlen = resetpoints.Length;
            bool rempty = resetpoints.IsEmpty;
        }
        BML::Gameplay::BallTypeDefinition ballDef;
        ballDef.BallFile = "Ball_Test.nmo";
        ballDef.BallId = "test_ball";
        ballDef.BallName = "Test Ball";
        ballDef.ObjectName = "Ball_Test";
        ballDef.Friction = 0.5f;
        ballDef.Radius = 2.0f;
        string ballFileCopy = ballDef.BallFile;
        gameplay.RegisterBallType(ballDef);

        BML::Gameplay::FloorTypeDefinition floorDef;
        floorDef.Name = "Floor_Test";
        floorDef.Friction = 0.3f;
        floorDef.EnableCollision = true;
        gameplay.RegisterFloorType(floorDef);

        BML::Gameplay::ModulBallDefinition mbDef;
        mbDef.Name = "P_Test_Ball";
        mbDef.CollisionGroup = "Ball";
        mbDef.Radius = 2.0f;
        gameplay.RegisterModulBall(mbDef);

        BML::Gameplay::ModulConvexDefinition mcDef;
        mcDef.Name = "P_Test_Convex";
        mcDef.Fixed = true;
        gameplay.RegisterModulConvex(mcDef);

        BML::Gameplay::TrafoDefinition trafoDef;
        trafoDef.Name = "P_Trafo_Test";
        gameplay.RegisterTrafo(trafoDef);

        BML::Gameplay::ModulDefinition mDef;
        mDef.Name = "P_Test_Modul";
        gameplay.RegisterModul(mDef);
        BML::Scene::View@ scene = ctx.Scene();
        scene.IsValid();
        scene.SkipNextRender();
        scene.SetWidescreenAdjustment(false);
        BML::Speedrun::View@ speedrun = ctx.Speedrun();
        speedrun.IsValid();
        speedrun.SetVisible(true);
        speedrun.ClearVisibleOverride();
        BML::Time::View@ timeView = ctx.Time();
        timeView.IsValid();
        ctx.Resources().IsValid();

        BML::DataShareOutcome outcome;
        ctx.DataShare("BML").RequestOnce("k1", BML::DataShareCallback(this.OnDs));
        ctx.DataShare().RequestOnce("k2", BML::DataShareCallback(this.OnDs), dsHandle);
        ctx.DataShare().RequestOnce("k3", BML::DataShareCallback(this.OnDs), dsHandle, outcome);
        ctx.DataShare("BML").Watch("k4", BML::DataShareCallback(this.OnDs));
        ctx.DataShare().Watch("k5", BML::DataShareCallback(this.OnDs), dsHandle, true);
        if (dsHandle !is null) dsHandle.IsValid();

        bool avail = false;
        BML::Detail::IsImcRpcAvailable(ctx, "route", avail);
        BML::Detail::ImcRecord@ rec = BML::Detail::ImcRecord();
        BML::Detail::CallImc(ctx, "route", "req", "resp", rec, BML::Detail::ImcCompletion(this.OnImc));
    }

    void OnEvent(const BML::Context &in ctx) {}
    void OnGUI(const BML::Context &in ctx, BML::UiFrame &inout frame) {
        if (frame.IsValid() && frame.FrameSequence > 0) {
            BML::Vec2 vp = frame.ViewportPos;
            BML::Vec2 vs = frame.ViewportSize;
            bool m = frame.WantCaptureMouse;
            bool k = frame.WantCaptureKeyboard;
            BML::Bui::View@ bui = frame.Bui();
            if (bui !is null && bui.IsValid() && bui.MainButton("ok")) {}
            if (vp.x >= 0.0f && vs.x >= 0.0f && !m && !k) {}
        }
    }
    void OnTimerAction(const BML::Context &in ctx) {}
    void OnTimerCallback(const BML::Context &in ctx, const BML::TimerEvent &in ev) {}
    bool OnTimerLoopAction(const BML::Context &in ctx) { return true; }
    bool OnTimerLoopCallback(const BML::Context &in ctx, const BML::TimerEvent &in ev) { return true; }
    void OnCmdAction(const BML::CommandCall &in call) {}
    int OnCmdHandler(const BML::CommandCall &in call) { return 0; }
    int OnCmdComplete(const BML::Context &in ctx, const BML::CommandCompletionRequest &in req,
                      const BML::CommandCompletion &in comp) { return 0; }
    void OnDs(const BML::Context &in ctx, const BML::DataShareEvent &in ev) {
        const BML::DataShareEventKind k = ev.Kind;
        const uint64 v = ev.Version;
        const bool hv = ev.HasValue;
        const bool rm = ev.IsRemoved;
        const bool ini = ev.IsInitial;
        const bool fin = ev.IsFinal;
        if (k == BML::DataShareEventKind::Set && hv && !rm && v > 0 && ini && fin) {}
    }
    void OnImc(int status, const BML::Detail::ImcRecord &in record) {}
}
)AS";
        {
            ScriptModRuntime covRuntime("bml.test.vnext_coverage");
            ScriptDiagnostic diag;
            EXPECT_TRUE(covRuntime.LoadModuleFromCode(ckContext1, vNextCoverageScript, "vnext_cov.as", diag))
                << diag.Message << "\n" << diag.RawMessage;
            EXPECT_TRUE(covRuntime.Release(ckContext1, &diag)) << diag.Message;
        }

        ExpectNegativeScriptFails(ckContext1, "mod_context", "void f(const BML::ModContext &in ctx) {}");
        ExpectNegativeScriptFails(ckContext1, "timer_ref", "BML::TimerRef@ t;");
        ExpectNegativeScriptFails(ckContext1, "legacy_bml_ui_button", "void f() { BML::UI::MainButton(\"x\"); }");
        ExpectNegativeScriptFails(ckContext1, "legacy_bml_ui_hudstate", "void f() { BML::UI::HUDState s; }");
        ExpectNegativeScriptFails(ckContext1, "command_ref", "BML::CommandRef@ c;");
        ExpectNegativeScriptFails(ckContext1, "menupage_ref", "BML::MenuPageRef@ p;");
        ExpectNegativeScriptFails(ckContext1, "datashare_ref", "BML::DataShareRequestRef@ d;");
        ExpectNegativeScriptFails(ckContext1, "command_invocation", "void f(const BML::CommandInvocation &in c) {}");
        ExpectNegativeScriptFails(ckContext1, "input_block", "BML::InputBlock@ b;");
        ExpectNegativeScriptFails(ckContext1, "log_debug", "void f(const BML::Context &in ctx) { ctx.Log().Debug(\"x\"); }");
        ExpectNegativeScriptFails(ckContext1, "global_datashare", "void f() { BML::DataShareSetString(\"k\", \"v\"); }");
        ExpectNegativeScriptFails(ckContext1, "legacy_gameplay_service", "void f(BML::GameplayService@ g) {}");
        ExpectNegativeScriptFails(ckContext1, "legacy_hud_flag", "void f() { int x = BML::HudFlag::HUD_SR; }");
        ExpectNegativeScriptFails(ckContext1, "legacy_read_catalog_count", "void f(const BML::Context &in ctx) { int n = 0; ctx.Gameplay().ReadCatalogCount(n); }");
        ExpectNegativeScriptFails(ckContext1, "legacy_module_definition", "void f(const BML::ModuleDefinition &in d) {}");
        ExpectNegativeScriptFails(ckContext1, "unscoped_ball_type_def", "void f(const BML::BallTypeDefinition &in d) {}");
        ExpectNegativeScriptFails(ckContext1, "unscoped_modul_def", "void f(const BML::ModulDefinition &in d) {}");
        ExpectNegativeScriptFails(ckContext1, "hud_open_mods_menu_removed", "void f(const BML::Context &in ctx) { ctx.HUD().OpenModsMenu(); }");
        ExpectNegativeScriptFails(ckContext1, "hud_skip_next_render_removed", "void f(const BML::Context &in ctx) { ctx.HUD().SkipNextRender(); }");
        ExpectNegativeScriptFails(ckContext1, "uiframe_has_no_page_push", "void f(BML::UiFrame &inout frame) { frame.Push(\"x\"); }");
        ExpectNegativeScriptFails(ckContext1, "ambient_ck_removed", "void f(CKObject@ o) { BML::CK::GetName(o); }");
        ExpectNegativeScriptFails(ckContext1, "ambient_physics_removed", "void f(CK3dEntity@ e) { BML::Physics::WakeUp(e); }");
        ExpectNegativeScriptFails(ckContext1, "ambient_text_removed", "void f(CKBehavior@ b, CK2dEntity@ e, const BML::Text2DDefinition &in d) { BML::Text::Create2DText(b, e, d); }");
        ExpectNegativeScriptFails(ckContext1, "ambient_hook_removed", "void f(CKBehavior@ b, BML::HookBlockCallback@ cb) { BML::Hook::Create(b, cb); }");
        ExpectNegativeScriptFails(ckContext1, "borrow_current_context_removed", "void f() { BML::Context c; BML::BorrowCurrentContext(c); }");
        ExpectNegativeScriptFails(ckContext1, "public_statebag_factory_removed", "void f() { BML::StateBag@ b = BML::StateBag(); }");
        ExpectNegativeScriptFails(ckContext1, "ambient_bui_mainbutton_removed", "void f() { BML::Bui::MainButton(\"x\"); }");
        ExpectNegativeScriptFails(ckContext1, "ambient_behavior_edit_removed", "void f() { BML::Behavior::Edit@ e = BML::Behavior::Edit(); }");
        ExpectNegativeScriptFails(ckContext1, "ambient_behavior_find_removed", "void f() { BML::Behavior::Find(\"a\", \"b\"); }");

        // Verify DiagnoseLegacyEventMethods distinguishes exact legacy signature from overloaded methods.
        {
            const char *legacyScript = R"AS(
class LegacyEventClass {
    void OnStartLevel(const BML::Context &in ctx) {}
    void OnStartLevel(int nonLegacyOverload) {}
    void OnExitGame(int notLegacy) {}
}
)AS";
            ScriptModRuntime legacyRuntime("bml.test.legacy_diag");
            ScriptDiagnostic diag;
            ASSERT_TRUE(legacyRuntime.LoadModuleFromCode(ckContext1, legacyScript, "legacy_diag.as", diag))
                << diag.Message;

            ScriptModContextView view;
            ScriptCallbackDispatcher dispatcher;
            dispatcher.Bind(ckContext1, legacyRuntime, view);
            ScriptEventService events;
            std::vector<ScriptDiagnostic> warnings;
            dispatcher.DiagnoseLegacyEventMethods(&events, "LegacyEventClass",
                                                   [&](const ScriptDiagnostic &d) { warnings.push_back(d); });
            ASSERT_EQ(1u, warnings.size());
            EXPECT_NE(std::string::npos, warnings[0].Message.find("OnStartLevel"));

            EXPECT_TRUE(dispatcher.Release(&diag));
            EXPECT_TRUE(legacyRuntime.Release(ckContext1, &diag));
        }

        // Verify AngelScript string interop preserves UTF-8 and rejects embedded NUL bytes.
        {
            ScriptStringInterop::ScriptStringObject validStr(engine, "hello_utf8");
            ASSERT_TRUE(static_cast<bool>(validStr));
            std::string decoded;
            EXPECT_TRUE(ScriptStringInterop::ReadStringObject(engine, validStr.Get(), decoded));
            EXPECT_EQ("hello_utf8", decoded);
            EXPECT_TRUE(BML::Detail::IsText(decoded));

            const std::string withNul("ab\0cd", 5);
            EXPECT_FALSE(BML::Detail::IsText(withNul));
            ScriptStringInterop::ScriptStringObject nulStr(engine, withNul);
            ASSERT_TRUE(static_cast<bool>(nulStr));
            std::string rawNul;
            EXPECT_TRUE(ScriptStringInterop::ReadStringObject(engine, nulStr.Get(), rawNul));
            EXPECT_FALSE(BML::Detail::IsText(rawNul));
        }

        // Verify live ScriptMod::OnLoad() executes Timers::Register (ONCE / REPEAT / LOOP)
        // and C <-> C++ <-> AngelScript DataShare UTF-8 string interop.
        {
            CKTimeManager *timeManager = ckContext1->GetTimeManager();
            ASSERT_NE(nullptr, timeManager);
            modContext1.SetTimeManagerForTest(timeManager);

            BML_DataShare *rawStore = BML_GetDataShare(nullptr);
            ASSERT_NE(nullptr, rawStore);
            const BML::DataShare::Store cppStore(nullptr);
            ASSERT_TRUE(static_cast<bool>(cppStore));

            ASSERT_EQ(1, BML_DataShare_Set(rawStore, "interop.c", "hello_from_c", 13));
            ASSERT_EQ(1, BML_DataShare_Set(rawStore, "interop.c_raw", "raw_from_c", 10));
            ASSERT_TRUE(cppStore.Set("interop.cpp", "hello_from_cpp", 15));

            const fs::path tempDir = fs::temp_directory_path() / "bml-as-live-interop-test";
            std::error_code ec;
            fs::remove_all(tempDir, ec);
            ASSERT_TRUE(fs::create_directories(tempDir / "Resources", ec)) << ec.message();
            {
                std::ofstream resFile(tempDir / "Resources/probe.bin", std::ios::binary | std::ios::trunc);
                ASSERT_TRUE(resFile.good());
                const uint8_t payload[4] = {0x42, 0x4D, 0x4C, 0x2B};
                resFile.write(reinterpret_cast<const char *>(payload), sizeof(payload));
                ASSERT_TRUE(resFile.good());
            }
            const fs::path scriptPath = tempDir / "LiveInterop.mod.as";
            {
                std::ofstream scriptFile(scriptPath, std::ios::binary | std::ios::trunc);
                ASSERT_TRUE(scriptFile.good());
                scriptFile << R"AS(
[bml.mod id="bml.test.live_interop" name="Live Interop" version="1.0.0" author="Test"]
class LiveInteropMod {
    int m_OnceCount = 0;
    int m_RepeatCount = 0;
    int m_LoopCount = 0;

    void OnLoad(const BML::Context &in ctx) {
        string cStr;
        string cRaw;
        string cppStr;
        const int cRc = ctx.DataShare().ReadString("interop.c", cStr);
        const int rawRc = ctx.DataShare().ReadString("interop.c_raw", cRaw);
        const int cppRc = ctx.DataShare().ReadString("interop.cpp", cppStr);
        array<uint8> resBytes;
        array<uint8> dsBytes;
        const int resRc = ctx.Resources().ReadBytes("Resources/probe.bin", resBytes);
        const int setBytesRc = ctx.DataShare().SetBytes("interop.bytes", resBytes);
        const int getBytesRc = ctx.DataShare().ReadBytes("interop.bytes", dsBytes);
        const bool bytesOk = (resRc == BML::ERROR_OK && resBytes.length() == 4 &&
                              resBytes[0] == 0x42 && resBytes[3] == 0x2B &&
                              setBytesRc == BML::ERROR_OK && getBytesRc == BML::ERROR_OK &&
                              dsBytes.length() == 4 && dsBytes[0] == 0x42 && dsBytes[3] == 0x2B);
        const bool ok = (cRc == BML::ERROR_OK && cStr == "hello_from_c" &&
                         rawRc == BML::ERROR_OK && cRaw == "raw_from_c" &&
                         cppRc == BML::ERROR_OK && cppStr == "hello_from_cpp" &&
                         bytesOk);
        ctx.DataShare().SetInt("interop.as_read_ok", ok ? 1 : 0);
        ctx.DataShare().SetString("interop.as", "hello_from_as");

        BML::TimerDefinition onceDef;
        onceDef.Name = "live_once";
        onceDef.Type = BML::TIMER_ONCE;
        onceDef.TimeBase = BML::TIMER_TIMEBASE_TICK;
        onceDef.DelayTicks = 1;
        ctx.Timers().Register(onceDef, BML::TimerAction(this.OnOnce));

        BML::TimerDefinition repeatDef;
        repeatDef.Name = "live_repeat";
        repeatDef.Type = BML::TIMER_REPEAT;
        repeatDef.TimeBase = BML::TIMER_TIMEBASE_TICK;
        repeatDef.DelayTicks = 1;
        repeatDef.RepeatCount = 2;
        ctx.Timers().Register(repeatDef, BML::TimerAction(this.OnRepeat));

        BML::TimerDefinition loopDef;
        loopDef.Name = "live_loop";
        loopDef.Type = BML::TIMER_LOOP;
        loopDef.TimeBase = BML::TIMER_TIMEBASE_TICK;
        loopDef.DelayTicks = 1;
        ctx.Timers().Register(loopDef, BML::TimerLoopCallback(this.OnLoop));
    }

    void OnOnce(const BML::Context &in ctx) {
        ++m_OnceCount;
        ctx.DataShare().SetInt("timer.once", m_OnceCount);
    }

    void OnRepeat(const BML::Context &in ctx) {
        ++m_RepeatCount;
        ctx.DataShare().SetInt("timer.repeat", m_RepeatCount);
    }

    bool OnLoop(const BML::Context &in ctx, const BML::TimerEvent &in ev) {
        ++m_LoopCount;
        ctx.DataShare().SetInt("timer.loop", m_LoopCount);
        return m_LoopCount < 2;
    }
}
)AS";
                ASSERT_TRUE(scriptFile.good());
            }

            const ScriptModLoadCandidate candidate = MakeDirectoryScriptModCandidate(
                utils::Utf8ToUtf16(tempDir.string()),
                ScriptModEntrySourceKind::SingleFile,
                utils::Utf8ToUtf16(scriptPath.string()));
            ModRecord *liveMod = modContext1.GetModLoader().LoadScriptModForTest(candidate);
            ASSERT_NE(nullptr, liveMod);
            ASSERT_NE(nullptr, liveMod->Script);
            ASSERT_FALSE(liveMod->Script->IsFailed()) << liveMod->Script->GetLastDiagnostic();

            liveMod->Script->OnLoad();
            ASSERT_TRUE(liveMod->Script->IsLoaded()) << liveMod->Script->GetLastDiagnostic();

            const size_t baseTick = timeManager->GetMainTickCount();
            for (size_t step = 0; step <= 6; ++step) {
                BML::TimerScheduler::ProcessAll(baseTick + step, 0.0f);
                modContext1.GetTimerApi().FinishProcess();
            }

            char asBuf[64] = {};
            size_t fullSize = 0;
            EXPECT_EQ(1, BML_DataShare_CopyEx(rawStore, "interop.as", asBuf, sizeof(asBuf), &fullSize));
            ASSERT_EQ(std::strlen("hello_from_as") + 1, fullSize);
            EXPECT_EQ('\0', asBuf[fullSize - 1]);
            EXPECT_STREQ("hello_from_as", asBuf);

            int32_t readOk = 0;
            int32_t onceCount = 0;
            int32_t repeatCount = 0;
            int32_t loopCount = 0;
            EXPECT_TRUE(cppStore.Copy("interop.as_read_ok", &readOk, sizeof(readOk)));
            EXPECT_EQ(1, readOk);
            EXPECT_TRUE(cppStore.Copy("timer.once", &onceCount, sizeof(onceCount)));
            EXPECT_EQ(1, onceCount);
            EXPECT_TRUE(cppStore.Copy("timer.repeat", &repeatCount, sizeof(repeatCount)));
            EXPECT_EQ(2, repeatCount);
            EXPECT_TRUE(cppStore.Copy("timer.loop", &loopCount, sizeof(loopCount)));
            EXPECT_EQ(2, loopCount);

            liveMod->Script->OnUnload();
            modContext1.SetTimeManagerForTest(nullptr);
            BML_DataShare_Release(rawStore);
            fs::remove_all(tempDir, ec);
        }

        (void)BML_UnregisterAngelScriptBindings(&modContext1);
        EXPECT_FALSE(modContext1.IsAngelScriptExtensionRegistered());
        EXPECT_FALSE(modContext1.AreAngelScriptBindingsRegistered());
    }

    EXPECT_EQ(CK_OK, CKCloseContext(ckContext1));

    // Re-register in a fresh CKContext + ModContext and verify vNext scripts still compile cleanly.
    CKContext *ckContext2 = nullptr;
    ASSERT_EQ(CK_OK, CKCreateContext(&ckContext2, nullptr, 0, 0));
    ASSERT_NE(nullptr, ckContext2);

    {
        ModContext modContext2(ckContext2);
        ASSERT_TRUE(BML_RegisterAngelScriptBindingsForContext(&modContext2));
        EXPECT_TRUE(modContext2.IsAngelScriptExtensionRegistered());
        EXPECT_TRUE(modContext2.AreAngelScriptBindingsRegistered());

        ScriptModRuntime runtime2("bml.test.lifecycle.reregister");
        ScriptDiagnostic diag2;
        EXPECT_TRUE(runtime2.LoadModuleFromCode(
            ckContext2,
            "class ReRegMod { void OnLoad(const BML::Context &in ctx) { ctx.Log().Info(\"re-registered\"); } }\n",
            "reregister.as", diag2))
            << diag2.Message << "\n" << diag2.RawMessage;
        EXPECT_TRUE(runtime2.Release(ckContext2, &diag2)) << diag2.Message;

        ScriptModRuntime extRuntime("external.consumer");
        EXPECT_TRUE(extRuntime.LoadModuleFromCode(
            ckContext2,
            "class ExternalHolder { void Touch(const BML::Context &in ctx) { ctx.Log().Info(\"hold\"); } }\n",
            "external_holder.as", diag2))
            << diag2.Message << "\n" << diag2.RawMessage;

        // Non-BML module retaining BML extension bindings causes BML_UnregisterAngelScriptBindings
        // to fail and propagate failure to ModContext::Shutdown() until the consumer releases.
        EXPECT_FALSE(modContext2.Shutdown());
        EXPECT_TRUE(modContext2.IsAngelScriptExtensionRegistered());

        EXPECT_TRUE(extRuntime.Release(ckContext2, &diag2)) << diag2.Message;
        EXPECT_TRUE(modContext2.Shutdown());
        EXPECT_FALSE(modContext2.IsAngelScriptExtensionRegistered());
        EXPECT_FALSE(modContext2.AreAngelScriptBindingsRegistered());
    }

    EXPECT_EQ(CK_OK, CKCloseContext(ckContext2));
}

TEST_F(ScriptExtensionLifecycleTest, SameVmRegisterUseUnregisterAndReRegisterCleanly) {
    CKContext *ckContext = nullptr;
    ASSERT_EQ(CK_OK, CKCreateContext(&ckContext, nullptr, 0, 0));
    ASSERT_NE(nullptr, ckContext);

    {
        ModContext modContext(ckContext);
        ASSERT_TRUE(BML_RegisterAngelScriptBindingsForContext(&modContext));
        asIScriptEngine *engine = BorrowEngineFromContext(ckContext);
        ASSERT_NE(nullptr, engine);
        ASSERT_NE(nullptr, engine->GetTypeInfoByDecl("BML::Context"));
        ASSERT_NE(nullptr, engine->GetTypeInfoByDecl("BML::Behavior::Session"));
        ASSERT_NE(nullptr, engine->GetTypeInfoByDecl("BML::Bui::View"));

        const char *script = R"AS(
bool VerifyViewsAndHelpers() {
    string chord = BML::Bui::KeyChordToString(0);
    string key = ImGui::GetKeyName(ImGuiKey_Space);
    return key == "Space" && chord.length() >= 0;
}
class SameVmMod {
    void OnLoad(const BML::Context &in ctx) {
        if (ctx.Engine() !is null && ctx.Physics() !is null &&
            ctx.Text() !is null && ctx.Behavior() !is null) {}
    }
}
)AS";
        {
            ScriptModRuntime runtime("bml.test.same_vm.pass1");
            ScriptDiagnostic diag;
            ASSERT_TRUE(runtime.LoadModuleFromCode(ckContext, script, "same_vm_1.as", diag))
                << diag.Message << "\n" << diag.RawMessage;
            bool ok = false;
            ASSERT_TRUE(RunBoolFunction(engine, "bml.test.same_vm.pass1", "bool VerifyViewsAndHelpers()", ok));
            EXPECT_TRUE(ok);
            ASSERT_TRUE(runtime.Release(ckContext, &diag)) << diag.Message;
        }

        ASSERT_TRUE(BML_UnregisterAngelScriptBindings(&modContext));
        EXPECT_FALSE(modContext.IsAngelScriptExtensionRegistered());
        EXPECT_FALSE(modContext.AreAngelScriptBindingsRegistered());
        EXPECT_EQ(nullptr, engine->GetTypeInfoByDecl("BML::Context"));
        EXPECT_EQ(nullptr, engine->GetTypeInfoByDecl("BML::Behavior::Session"));
        EXPECT_EQ(nullptr, engine->GetTypeInfoByDecl("BML::Bui::View"));
        EXPECT_EQ(nullptr, ScriptExtensionState::FromEngine(engine));

        // Re-register on the exact same engine without recreating CKContext.
        ASSERT_TRUE(BML_RegisterAngelScriptBindingsForContext(&modContext));
        EXPECT_TRUE(modContext.IsAngelScriptExtensionRegistered());
        EXPECT_TRUE(modContext.AreAngelScriptBindingsRegistered());
        EXPECT_NE(nullptr, engine->GetTypeInfoByDecl("BML::Context"));
        EXPECT_NE(nullptr, engine->GetTypeInfoByDecl("BML::Behavior::Session"));

        {
            ScriptModRuntime runtime("bml.test.same_vm.pass2");
            ScriptDiagnostic diag;
            ASSERT_TRUE(runtime.LoadModuleFromCode(ckContext, script, "same_vm_2.as", diag))
                << diag.Message << "\n" << diag.RawMessage;
            bool ok = false;
            ASSERT_TRUE(RunBoolFunction(engine, "bml.test.same_vm.pass2", "bool VerifyViewsAndHelpers()", ok));
            EXPECT_TRUE(ok);
            ASSERT_TRUE(runtime.Release(ckContext, &diag)) << diag.Message;
        }

        ASSERT_TRUE(BML_UnregisterAngelScriptBindings(&modContext));
        EXPECT_EQ(nullptr, engine->GetTypeInfoByDecl("BML::Context"));
    }

    EXPECT_EQ(CK_OK, CKCloseContext(ckContext));
}

TEST_F(ScriptExtensionLifecycleTest,
       HeldReferenceFailureRejectsDuplicateRegisterPreservesConfigPropertyDefinitionAndRetries) {
    CKContext *ckContext = nullptr;
    ASSERT_EQ(CK_OK, CKCreateContext(&ckContext, nullptr, 0, 0));
    ASSERT_NE(nullptr, ckContext);

    {
        ModContext modContext(ckContext);
        ASSERT_TRUE(BML_RegisterAngelScriptBindingsForContext(&modContext));
        asIScriptEngine *engine = BorrowEngineFromContext(ckContext);
        ASSERT_NE(nullptr, engine);

        const char *holderScript = R"AS(
BML::ConfigPropertyDefinition g_Def;

bool InitAndExerciseChoices() {
    g_Def.Category = "General";
    g_Def.Key = "Mode";
    array<string> initial = {"alpha", "beta"};
    g_Def.Choices = initial;

    BML::ConfigPropertyDefinition copy = g_Def;
    array<string>@ readBack = copy.Choices;
    if (readBack is null || readBack.length() != 2 || readBack[0] != "alpha" || readBack[1] != "beta")
        return false;

    array<string> updated = {"gamma", "delta", "epsilon"};
    copy.Choices = updated;
    array<string>@ updatedBack = copy.Choices;
    return updatedBack !is null && updatedBack.length() == 3 && updatedBack[2] == "epsilon";
}

void HoldContext(const BML::Context &in ctx) {}
)AS";

        ScriptModRuntime holder("external.config_holder");
        ScriptDiagnostic diag;
        ASSERT_TRUE(holder.LoadModuleFromCode(ckContext, holderScript, "config_holder.as", diag))
            << diag.Message << "\n" << diag.RawMessage;

        bool ok = false;
        ASSERT_TRUE(RunBoolFunction(engine, "external.config_holder", "bool InitAndExerciseChoices()", ok));
        EXPECT_TRUE(ok);

        // Unregister must fail while the external module pins BML config-group types.
        EXPECT_FALSE(BML_UnregisterAngelScriptBindings(&modContext));
        EXPECT_TRUE(modContext.IsAngelScriptExtensionRegistered());
        EXPECT_TRUE(modContext.AreAngelScriptBindingsRegistered());
        EXPECT_NE(nullptr, engine->GetTypeInfoByDecl("BML::Context"));

        // Duplicate registration must be rejected cleanly while still registered.
        EXPECT_FALSE(BML_RegisterAngelScriptBindingsForContext(&modContext));
        EXPECT_TRUE(modContext.IsAngelScriptExtensionRegistered());

        // Existing ConfigPropertyDefinition instances with populated Choices must survive failed unregister.
        ok = false;
        ASSERT_TRUE(RunBoolFunction(engine, "external.config_holder", "bool InitAndExerciseChoices()", ok));
        EXPECT_TRUE(ok);

        // Release holder and retry unregister; config group must now be cleanly removed.
        ASSERT_TRUE(holder.Release(ckContext, &diag)) << diag.Message;
        ASSERT_TRUE(BML_UnregisterAngelScriptBindings(&modContext));
        EXPECT_FALSE(modContext.IsAngelScriptExtensionRegistered());
        EXPECT_FALSE(modContext.AreAngelScriptBindingsRegistered());
        EXPECT_EQ(nullptr, engine->GetTypeInfoByDecl("BML::Context"));

        // Re-registering on the same VM succeeds cleanly after retry teardown.
        ASSERT_TRUE(BML_RegisterAngelScriptBindingsForContext(&modContext));
        EXPECT_NE(nullptr, engine->GetTypeInfoByDecl("BML::Context"));
        ASSERT_TRUE(BML_UnregisterAngelScriptBindings(&modContext));
        EXPECT_EQ(nullptr, engine->GetTypeInfoByDecl("BML::Context"));
    }

    EXPECT_EQ(CK_OK, CKCloseContext(ckContext));
}

TEST_F(ScriptExtensionLifecycleTest,
       MidRegistrationConflictPreservesDiagnosticRestoresNamespaceRollsBackAndRetries) {
    CKContext *ckContext = nullptr;
    ASSERT_EQ(CK_OK, CKCreateContext(&ckContext, nullptr, 0, 0));
    ASSERT_NE(nullptr, ckContext);

    {
        ModContext modContext(ckContext);
        asIScriptEngine *engine = BorrowEngineFromContext(ckContext);
        ASSERT_NE(nullptr, engine);

        // Pre-register a conflicting declaration in BML::Behavior in a separate config group.
        ASSERT_GE(engine->BeginConfigGroup("TestConflictGroup"), 0);
        ASSERT_GE(engine->SetDefaultNamespace("BML::Behavior"), 0);
        ASSERT_GE(engine->RegisterObjectType("Session", 0, asOBJ_REF | asOBJ_NOCOUNT), 0);
        ASSERT_GE(engine->SetDefaultNamespace(""), 0);
        ASSERT_GE(engine->EndConfigGroup(), 0);

        EXPECT_FALSE(BML_RegisterAngelScriptBindingsForContext(&modContext));
        EXPECT_FALSE(modContext.IsAngelScriptExtensionRegistered());
        EXPECT_FALSE(modContext.AreAngelScriptBindingsRegistered());
        EXPECT_STREQ("", engine->GetDefaultNamespace());
        EXPECT_EQ(nullptr, engine->GetTypeInfoByDecl("BML::Context"));
        EXPECT_EQ(nullptr, ScriptExtensionState::FromEngine(engine));

        const ScriptExtensionState *extState = modContext.GetScriptExtensionState();
        ASSERT_NE(nullptr, extState);
        EXPECT_FALSE(extState->LastError.empty());

        // Remove the conflicting config group and verify retry succeeds completely.
        ASSERT_EQ(asSUCCESS, engine->RemoveConfigGroup("TestConflictGroup"));
        ASSERT_TRUE(BML_RegisterAngelScriptBindingsForContext(&modContext));
        EXPECT_TRUE(modContext.IsAngelScriptExtensionRegistered());
        EXPECT_TRUE(modContext.AreAngelScriptBindingsRegistered());
        EXPECT_NE(nullptr, engine->GetTypeInfoByDecl("BML::Context"));
        EXPECT_NE(nullptr, engine->GetTypeInfoByDecl("BML::Behavior::Session"));

        ASSERT_TRUE(BML_UnregisterAngelScriptBindings(&modContext));
        EXPECT_EQ(nullptr, engine->GetTypeInfoByDecl("BML::Context"));
    }

    EXPECT_EQ(CK_OK, CKCloseContext(ckContext));
}

TEST_F(ScriptExtensionLifecycleTest,
       ProjectionBoundariesPureHelpersAndReadInstallationsDoNotPinConfigGroup) {
    CKContext *ckContext = nullptr;
    ASSERT_EQ(CK_OK, CKCreateContext(&ckContext, nullptr, 0, 0));
    ASSERT_NE(nullptr, ckContext);

    {
        OnigEncoding encodings[3] = {
            ONIG_ENCODING_ASCII, ONIG_ENCODING_UTF8, ONIG_ENCODING_UTF16_LE};
        ASSERT_GE(onig_initialize(encodings, 3), 0);

        ModContext modContext(ckContext);
        ASSERT_TRUE(modContext.PrepareHeadlessHostForTest());
        modContext.SetTimeManagerForTest(ckContext->GetTimeManager());
        ASSERT_NE(Overlay::ImGuiCreateContext(), nullptr);
        {
            Overlay::ImGuiContextScope imguiScope;
            ASSERT_TRUE(modContext.StartRuntime());
        }
        ASSERT_TRUE(BML_RegisterAngelScriptBindingsForContext(&modContext));
        asIScriptEngine *engine = BorrowEngineFromContext(ckContext);
        ASSERT_NE(nullptr, engine);

        const fs::path tempDir = fs::temp_directory_path() / "bml-as-projection-boundary-test";
        std::error_code ec;
        fs::remove_all(tempDir, ec);
        ASSERT_TRUE(fs::create_directories(tempDir, ec)) << ec.message();
        const fs::path scriptPath = tempDir / "ProjectionBoundary.mod.as";
        {
            std::ofstream out(scriptPath, std::ios::binary | std::ios::trunc);
            ASSERT_TRUE(out.good());
            out << R"AS(
[bml.mod id="bml.test.projection_boundary" name="Projection Boundary" version="1.0.0" author="Test"]
class ProjectionBoundaryMod {
    BML::Bui::View@ m_StashedBui;

    void OnLoad(const BML::Context &in ctx) {
        string key = ImGui::GetKeyName(ImGuiKey_Space);
        string chord = BML::Bui::KeyChordToString(0);
        const bool pureOk = (key == "Space" && chord.length() >= 0);
        ctx.DataShare().SetInt("proj.pure_ok", pureOk ? 1 : 0);

        BML::Behavior::Session@ behavior = ctx.Behavior();
        bool installsOk = false;
        if (behavior !is null && behavior.IsValid()) {
            BML::Behavior::Edit@ edit = behavior.Edit();
            edit.Root().AddGraph("__BML_ReadInst_Test");
            BML::Behavior::Submission@ sub = edit.Apply(
                "read_inst_test", "NonExistentScript",
                BML::Behavior::EditOwnership::Submission);
            array<BML::Behavior::Installation@> installs;
            installsOk = (sub !is null && sub.ReadInstallations(installs));
            if (sub !is null)
                sub.Close();
        }
        ctx.DataShare().SetInt("proj.installs_ok", installsOk ? 1 : 0);
    }

    void OnGUI(const BML::Context &in ctx, BML::UiFrame &inout frame) {
        @m_StashedBui = frame.Bui();
        const bool inFrameValid = m_StashedBui !is null && m_StashedBui.IsValid();
        ctx.DataShare().SetInt("proj.in_frame_bui_ok", inFrameValid ? 1 : 0);
    }

    void OnProcess(const BML::Context &in ctx) {
        if (m_StashedBui !is null) {
            const bool validOutside = m_StashedBui.IsValid();
            const bool btnOutside = m_StashedBui.MainButton("outside");
            m_StashedBui.PlayMenuClickSound();
            ctx.DataShare().SetInt("proj.outside_rejected",
                                   (!validOutside && !btnOutside) ? 1 : 0);
        }
    }
}
)AS";
            ASSERT_TRUE(out.good());
        }

        const ScriptModLoadCandidate candidate = MakeDirectoryScriptModCandidate(
            utils::Utf8ToUtf16(tempDir.string()),
            ScriptModEntrySourceKind::SingleFile,
            utils::Utf8ToUtf16(scriptPath.string()));
        ModRecord *liveMod = modContext.GetModLoader().LoadScriptModForTest(candidate);
        ASSERT_NE(nullptr, liveMod);
        ASSERT_NE(nullptr, liveMod->Script);
        ASSERT_FALSE(liveMod->Script->IsFailed()) << liveMod->Script->GetLastDiagnostic();

        liveMod->Script->OnLoad();
        ASSERT_TRUE(liveMod->Script->IsLoaded()) << liveMod->Script->GetLastDiagnostic();
        modContext.GetModLoader().AddActiveModForTest(liveMod);

        // Dispatch one real UI frame so OnGUI captures frame.Bui(), then run OnProcess outside frame.
        {
            Overlay::ImGuiContextScope imguiScope;
            ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
            modContext.GetEventApi().DispatchUiDraw({0.0f, 0.0f}, {800.0f, 600.0f}, false, false);
            EXPECT_TRUE(Overlay::RenderHeadlessFrameForTest());
        }
        liveMod->Script->OnProcess();

        const BML::DataShare::Store cppStore(nullptr);
        ASSERT_TRUE(static_cast<bool>(cppStore));
        int32_t pureOk = 0;
        int32_t installsOk = 0;
        int32_t inFrameBuiOk = 0;
        int32_t outsideRejected = 0;
        EXPECT_TRUE(cppStore.Copy("proj.pure_ok", &pureOk, sizeof(pureOk)));
        EXPECT_EQ(1, pureOk);
        EXPECT_TRUE(cppStore.Copy("proj.installs_ok", &installsOk, sizeof(installsOk)));
        EXPECT_EQ(1, installsOk);
        EXPECT_TRUE(cppStore.Copy("proj.in_frame_bui_ok", &inFrameBuiOk, sizeof(inFrameBuiOk)));
        EXPECT_EQ(1, inFrameBuiOk);
        EXPECT_TRUE(cppStore.Copy("proj.outside_rejected", &outsideRejected, sizeof(outsideRejected)));
        EXPECT_EQ(1, outsideRejected);

        const ScriptExtensionState *extState = modContext.GetScriptExtensionState();
        ASSERT_NE(nullptr, extState);
        EXPECT_TRUE(extState->LoggedBuiOutsideFrame);

        liveMod->Script->OnUnload();
        ASSERT_TRUE(modContext.GetModLoader().UnregisterModForTest(liveMod));
        {
            Overlay::ImGuiContextScope imguiScope;
            ASSERT_TRUE(modContext.StopRuntime());
        }
        modContext.SetTimeManagerForTest(nullptr);
        Overlay::ImGuiDestroyContext();
        onig_end();
        fs::remove_all(tempDir, ec);

        // ReadInstallations() must not leave any array type reference pinning config group "BML".
        ASSERT_TRUE(BML_UnregisterAngelScriptBindings(&modContext));
        EXPECT_EQ(nullptr, engine->GetTypeInfoByDecl("BML::Context"));
        EXPECT_EQ(nullptr, engine->GetTypeInfoByDecl("BML::Behavior::Installation"));
    }

    EXPECT_EQ(CK_OK, CKCloseContext(ckContext));
}

} // namespace Test
} // namespace BML
