#include <gtest/gtest.h>

#include <angelscript.h>
#include <CKAll.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "AngelScript/AngelScriptBindings.h"
#include "AngelScript/CKAngelScriptAdapter.h"
#include "AngelScript/ScriptCallbackDispatcher.h"
#include "AngelScript/ScriptEventService.h"
#include "AngelScript/ScriptModContextView.h"
#include "AngelScript/ScriptModEntryScanner.h"
#include "AngelScript/ScriptModRuntime.h"
#include "AngelScript/ScriptSourceSnapshotBuilder.h"
#include "AngelScript/ScriptStringInterop.h"
#include "BML/Detail/Format.hpp"
#include "Loader/ModContext.h"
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
    entry.SourcePath = utils::Utf8ToUtf16(absPath.string());
    entry.RootDirectory = utils::Utf8ToUtf16(absPath.parent_path().string());
    entry.EntryPath = entry.SourcePath;
    entry.EntryFilename = absPath.filename().string();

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

} // namespace

TEST(ScriptExtensionLifecycleTest, RegistersCompilesDumpsUnregistersAndReRegistersCleanly) {
    ASSERT_EQ(CK_OK, CKStartUp());

    CKPluginManager *plugins = CKGetPluginManager();
    ASSERT_NE(nullptr, plugins);
    std::string pluginPath = BML_TEST_ANGELSCRIPT_PLUGIN_PATH;
    ASSERT_TRUE(fs::exists(pluginPath)) << "Missing AngelScript plugin: " << pluginPath;
    ASSERT_EQ(CK_OK, plugins->RegisterPlugin(const_cast<char *>(pluginPath.c_str())));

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

        ctx.HUD().ShowMessage("ok");
        ctx.Menu().IsValid();
        ctx.Gameplay().IsValid();
        bool inLevel = ctx.Gameplay().IsInLevel();
        ctx.Scene().IsValid();
        ctx.Speedrun().IsValid();
        ctx.Time().IsValid();
        ctx.Resources().IsValid();

        BML::DataShareOutcome outcome;
        ctx.DataShare("BML").RequestOnce("k1", BML::DataShareCallback(this.OnDs));
        ctx.DataShare().RequestOnce("k2", BML::DataShareCallback(this.OnDs), dsHandle);
        ctx.DataShare().RequestOnce("k3", BML::DataShareCallback(this.OnDs), dsHandle, outcome);
        if (dsHandle !is null) dsHandle.IsValid();

        bool avail = false;
        BML::Detail::IsImcRpcAvailable(ctx, "route", avail);
        BML::Detail::ImcRecord@ rec = BML::Detail::ImcRecord();
        BML::Detail::CallImc(ctx, "route", "req", "resp", rec, BML::Detail::ImcCompletion(this.OnImc));
    }

    void OnEvent(const BML::Context &in ctx) {}
    void OnTimerAction(const BML::Context &in ctx) {}
    void OnTimerCallback(const BML::Context &in ctx, const BML::TimerEvent &in ev) {}
    bool OnTimerLoopAction(const BML::Context &in ctx) { return true; }
    bool OnTimerLoopCallback(const BML::Context &in ctx, const BML::TimerEvent &in ev) { return true; }
    void OnCmdAction(const BML::CommandCall &in call) {}
    int OnCmdHandler(const BML::CommandCall &in call) { return 0; }
    int OnCmdComplete(const BML::Context &in ctx, const BML::CommandCompletionRequest &in req,
                      const BML::CommandCompletion &in comp) { return 0; }
    void OnDs(const BML::Context &in ctx, const BML::DataShareEvent &in ev) {}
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
        ExpectNegativeScriptFails(ckContext1, "command_ref", "BML::CommandRef@ c;");
        ExpectNegativeScriptFails(ckContext1, "menupage_ref", "BML::MenuPageRef@ p;");
        ExpectNegativeScriptFails(ckContext1, "datashare_ref", "BML::DataShareRequestRef@ d;");
        ExpectNegativeScriptFails(ckContext1, "command_invocation", "void f(const BML::CommandInvocation &in c) {}");
        ExpectNegativeScriptFails(ckContext1, "input_block", "BML::InputBlock@ b;");
        ExpectNegativeScriptFails(ckContext1, "log_debug", "void f(const BML::Context &in ctx) { ctx.Log().Debug(\"x\"); }");
        ExpectNegativeScriptFails(ckContext1, "global_datashare", "void f() { BML::DataShareSetString(\"k\", \"v\"); }");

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

        BML_UnregisterAngelScriptBindings(&modContext1);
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

        BML_UnregisterAngelScriptBindings(&modContext2);
        EXPECT_FALSE(modContext2.IsAngelScriptExtensionRegistered());
        EXPECT_FALSE(modContext2.AreAngelScriptBindingsRegistered());
    }

    EXPECT_EQ(CK_OK, CKCloseContext(ckContext2));
    CKShutdown();
}

} // namespace Test
} // namespace BML
