#include <gtest/gtest.h>

#include <angelscript.h>
#include <CKAll.h>
#define ONIG_ESCAPE_REGEX_T_COLLISION
#include <oniguruma.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "AngelScript/AngelScriptBindings.h"
#include "AngelScript/CKAngelScriptAdapter.h"
#include "AngelScript/ScriptDataShareService.h"
#include "AngelScript/ScriptDevToolsService.h"
#include "AngelScript/ScriptMod.h"
#include "AngelScript/ScriptModEntryScanner.h"
#include "AngelScript/ScriptModHotReloadService.h"
#include "AngelScript/ScriptModReloadCandidateInternal.h"
#include "AngelScript/ScriptModReloadTransaction.h"
#include "AngelScript/ScriptRuntimeScope.h"
#include "Api/EventApi.h"
#include "BML/DataShare.hpp"
#include "Hooks/InputHook.h"
#include "Loader/ModContext.h"
#include "UI/Overlay.h"
#include "Utils/StringUtils.h"

namespace BML {

struct ScriptModTestAccess {
    static std::shared_ptr<ScriptRuntimeScope> &AuthorRuntime(ScriptMod &mod) {
        return mod.m_AuthorRuntime;
    }

    static ScriptCallbackDispatcher &Callbacks(ScriptMod &mod) {
        return mod.m_Callbacks;
    }

    static ScriptModRuntime &Runtime(ScriptMod &mod) {
        return mod.m_Runtime;
    }

    static void BindCallbacksUnboundRuntime(ScriptMod &mod) {
        mod.m_Callbacks.Bind(nullptr, mod.m_Runtime, mod.m_ContextView);
    }

    static void BindCallbacksToRuntime(ScriptMod &mod, ScriptModRuntime &runtime) {
        mod.m_Callbacks.Bind(nullptr, runtime, mod.m_ContextView);
    }

    static void SetMethodSlot(ScriptMod &mod, ScriptCallbackId id, CKAngelScriptMethod *method) {
        mod.m_Callbacks.m_Methods[id] = method;
    }

    static void MarkLoaded(ScriptMod &mod, bool loaded) {
        mod.m_State.MarkLoaded(loaded);
    }

    static void EnterPartiallyReleased(ScriptMod &mod, const std::string &reason, bool retryable) {
        mod.EnterPartiallyReleased(reason, retryable);
    }

    static bool ReleaseRuntime(ScriptMod &mod) {
        return mod.ReleaseRuntime();
    }

    static bool RebindServices(ScriptMod &mod) {
        return mod.RebindServices();
    }

    static bool CanDispatchScriptCallback(ScriptMod &mod) {
        return mod.CanDispatchScriptCallback();
    }

    static size_t PendingReleaseRuntimeCount(const ScriptMod &mod) {
        return mod.m_PendingReleaseRuntimes.size();
    }

    static const std::vector<ScriptModRuntime> &PendingReleaseRuntimes(const ScriptMod &mod) {
        return mod.m_PendingReleaseRuntimes;
    }

    static std::unique_ptr<ScriptModReloadCandidate>
    MakeCandidateForCommitTest(ScriptMod &mod, ScriptModRuntime &&candidateRuntime,
                               const ScriptModDefinition &candidateDef) {
        auto candidate = std::make_unique<ScriptModReloadCandidate>();
        candidate->m_State->Owner = &mod;
        candidate->m_State->CandidateDefinition = candidateDef;
        candidate->m_State->CandidateRuntime = std::move(candidateRuntime);
        candidate->m_State->Prepared = true;
        candidate->m_State->OldVersion = mod.GetVersion();
        candidate->m_State->Snapshot.CommitEntry = mod.m_Entry;
        return candidate;
    }

    static std::unique_ptr<ScriptModReloadCandidate>
    MakeCommittedCandidateWithRetainedOldRuntime(ScriptMod &mod, ScriptModRuntime &&oldRuntime) {
        auto candidate = std::make_unique<ScriptModReloadCandidate>();
        candidate->m_State->Owner = &mod;
        candidate->m_State->Committed = true;
        candidate->m_State->OldRuntimeRetained = true;
        candidate->m_State->OldRuntime = std::move(oldRuntime);
        return candidate;
    }
};

namespace Test {

namespace {

ScriptModDefinition MakeTestDefinition() {
    ScriptModDefinition def;
    def.Id = "test.reload.tx";
    def.Name = "Reload Transaction Test";
    def.Version = "1.0.0";
    def.ClassName = "TestMod";
    return def;
}

} // namespace

TEST(ScriptReloadTransactionTest, UnreleasedInputBlockEntersPartiallyReleasedRestartRequiredGate) {
    ScriptMod mod(nullptr, MakeTestDefinition(), ScriptModEntry{}, ScriptModRuntime("test.reload.tx"));
    ScriptModTestAccess::MarkLoaded(mod, true);

    auto scope = std::make_shared<ScriptRuntimeScope>();
    scope->Active = true;
    scope->Accepting = true;
    auto ticket = std::make_shared<ScriptControlTicket>(scope);
    scope->Blocks.emplace_back(static_cast<BML_InputBlockHandle>(1), ticket);
    ScriptModTestAccess::AuthorRuntime(mod) = scope;

    EXPECT_FALSE(ScriptModTestAccess::ReleaseRuntime(mod));
    EXPECT_TRUE(mod.IsPartiallyReleased());
    EXPECT_TRUE(mod.IsDispatchDisabled());
    EXPECT_EQ(ScriptRecoveryAction::RestartRequired, mod.GetRecoveryAction());
    EXPECT_FALSE(mod.GetPartialReleaseReason().empty());
    EXPECT_FALSE(mod.CanHotReloadNow());
    EXPECT_FALSE(ScriptModTestAccess::CanDispatchScriptCallback(mod));
    EXPECT_FALSE(mod.CanDispatchScriptServiceCallback());
    EXPECT_FALSE(mod.TryRetryPartialReleaseCleanup());

    ScriptModReloadOptions options;
    ScriptModReloadResult reload = mod.TryHotReload(options);
    EXPECT_FALSE(reload.Success);
    EXPECT_FALSE(reload.RetryLater);
    bool hasPartialState = false;
    bool hasRestartAction = false;
    for (const auto &field : reload.Fields) {
        if (field.Key == "state" && field.Value == "partially_released")
            hasPartialState = true;
        if (field.Key == "action" && field.Value == "restart_required")
            hasRestartAction = true;
    }
    EXPECT_TRUE(hasPartialState);
    EXPECT_TRUE(hasRestartAction);

    // Clear leaked test block before mod destruction.
    scope->Blocks.clear();
}

TEST(ScriptReloadTransactionTest, StuckMethodHandleReleaseEntersPartiallyReleasedGate) {
    ScriptMod mod(nullptr, MakeTestDefinition(), ScriptModEntry{}, ScriptModRuntime("test.method.release"));
    ScriptModTestAccess::MarkLoaded(mod, true);
    ScriptModTestAccess::BindCallbacksUnboundRuntime(mod);
    ScriptModTestAccess::SetMethodSlot(
        mod, ScriptCallbackOnLoad, reinterpret_cast<CKAngelScriptMethod *>(1));

    EXPECT_FALSE(ScriptModTestAccess::ReleaseRuntime(mod));
    EXPECT_TRUE(mod.IsPartiallyReleased());
    EXPECT_TRUE(mod.IsDispatchDisabled());
    EXPECT_EQ(ScriptRecoveryAction::RestartRequired, mod.GetRecoveryAction());
    EXPECT_FALSE(mod.CanHotReloadNow());

    ScriptModTestAccess::SetMethodSlot(mod, ScriptCallbackOnLoad, nullptr);
}

TEST(ScriptReloadTransactionTest, RetryCleanupHardGateBlocksDispatchAndReloadUntilCleared) {
    ScriptMod mod(nullptr, MakeTestDefinition(), ScriptModEntry{}, ScriptModRuntime("test.retry.cleanup"));
    ScriptModTestAccess::MarkLoaded(mod, true);
    ScriptModTestAccess::BindCallbacksUnboundRuntime(mod);
    ScriptModTestAccess::SetMethodSlot(
        mod, ScriptCallbackOnLoad, reinterpret_cast<CKAngelScriptMethod *>(1));

    ScriptModTestAccess::EnterPartiallyReleased(mod, "Method handle temporarily busy", true);
    EXPECT_TRUE(mod.IsPartiallyReleased());
    EXPECT_TRUE(mod.IsDispatchDisabled());
    EXPECT_EQ(ScriptRecoveryAction::RetryCleanup, mod.GetRecoveryAction());
    EXPECT_FALSE(mod.CanHotReloadNow());
    EXPECT_FALSE(ScriptModTestAccess::CanDispatchScriptCallback(mod));
    EXPECT_FALSE(mod.CanDispatchScriptServiceCallback());

    ScriptModReloadOptions options;
    ScriptModReloadResult reload = mod.TryHotReload(options);
    EXPECT_FALSE(reload.Success);
    EXPECT_FALSE(reload.RetryLater);
    bool hasRetryAction = false;
    for (const auto &field : reload.Fields) {
        if (field.Key == "action" && field.Value == "retry_cleanup")
            hasRetryAction = true;
    }
    EXPECT_TRUE(hasRetryAction);

    // Clearing the stuck method slot lets retry succeed cleanly and drops all gates.
    ScriptModTestAccess::SetMethodSlot(mod, ScriptCallbackOnLoad, nullptr);
    EXPECT_TRUE(mod.TryRetryPartialReleaseCleanup());
    EXPECT_FALSE(mod.IsPartiallyReleased());
    EXPECT_FALSE(mod.IsDispatchDisabled());
    EXPECT_EQ(ScriptRecoveryAction::None, mod.GetRecoveryAction());
    EXPECT_FALSE(mod.CanDispatchScriptServiceCallback()); // Not loaded yet, no stale dispatch
    EXPECT_FALSE(mod.IsLoaded());
}

TEST(ScriptReloadTransactionTest, RetryCleanupNonRetryableFailureEscalatesToRestartRequired) {
    ScriptMod mod(nullptr, MakeTestDefinition(), ScriptModEntry{}, ScriptModRuntime("test.retry.escalate"));
    ScriptModTestAccess::MarkLoaded(mod, true);
    ScriptModTestAccess::BindCallbacksUnboundRuntime(mod);
    ScriptModTestAccess::SetMethodSlot(
        mod, ScriptCallbackOnLoad, reinterpret_cast<CKAngelScriptMethod *>(1));

    ScriptModTestAccess::EnterPartiallyReleased(mod, "Method handle temporarily busy", true);
    ASSERT_EQ(ScriptRecoveryAction::RetryCleanup, mod.GetRecoveryAction());

    // Retrying while method handle release fails with non-CKAS_INUSE escalates to RestartRequired.
    EXPECT_FALSE(mod.TryRetryPartialReleaseCleanup());
    EXPECT_TRUE(mod.IsPartiallyReleased());
    EXPECT_TRUE(mod.IsDispatchDisabled());
    EXPECT_EQ(ScriptRecoveryAction::RestartRequired, mod.GetRecoveryAction());

    // Subsequent retry returns false immediately even if cleared afterward.
    ScriptModTestAccess::SetMethodSlot(mod, ScriptCallbackOnLoad, nullptr);
    EXPECT_FALSE(mod.TryRetryPartialReleaseCleanup());
}

class ScriptReloadTransactionRuntimeTest : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        ASSERT_EQ(CK_OK, CKStartUp());
        CKPluginManager *plugins = CKGetPluginManager();
        ASSERT_NE(nullptr, plugins);
        const std::string pluginPath = BML_TEST_ANGELSCRIPT_PLUGIN_PATH;
        ASSERT_TRUE(std::filesystem::exists(pluginPath)) << "Missing AngelScript plugin: " << pluginPath;
        ASSERT_EQ(CK_OK, plugins->RegisterPlugin(const_cast<char *>(pluginPath.c_str())));
    }

    static void TearDownTestSuite() {
        CKShutdown();
    }

    void SetUp() override {
        ASSERT_EQ(CK_OK, CKCreateContext(&m_CKContext, nullptr, 0, 0));
        ASSERT_NE(nullptr, m_CKContext);
    }

    void TearDown() override {
        if (m_CKContext) {
            EXPECT_EQ(CK_OK, CKCloseContext(m_CKContext));
            m_CKContext = nullptr;
        }
    }

    CKContext *m_CKContext = nullptr;
};

static bool HasPartialStateAndRestartAction(const std::vector<ScriptModReloadDiagnosticField> &fields) {
    bool hasPartial = false;
    bool hasRestart = false;
    for (const auto &field : fields) {
        if (field.Key == "state" && field.Value == "partially_released")
            hasPartial = true;
        if (field.Key == "action" && field.Value == "restart_required")
            hasRestart = true;
    }
    return hasPartial && hasRestart;
}

TEST_F(ScriptReloadTransactionRuntimeTest, PreflightRequiresPairedExportsAndBalancesSuccessfulEntry) {
    CKAngelScriptAdapter adapter;
    ASSERT_TRUE(adapter.Refresh(m_CKContext)) << adapter.GetDiagnostic();
    const auto &api = adapter.GetApi();
    auto *runtime = adapter.GetAngelScript();
    CKAngelScriptResult result = {};
    api.InitResult(&result);
    asIScriptEngine *engine = nullptr;
    ASSERT_EQ(CKAS_OK, api.BorrowEngine(runtime, &engine, &result));
    ASSERT_NE(nullptr, engine);
    ASSERT_GE(engine->SetEngineProperty(asEP_AUTO_GARBAGE_COLLECT, true), 0);

    {
        ScriptPreflightScope scope;
        auto legacy = api;
        legacy.EndGarbageCollectionSuppression = nullptr;
        EXPECT_EQ(CKAS_UNSUPPORTED, scope.Begin(legacy, runtime, result));
        EXPECT_EQ(CKAS_UNSUPPORTED, result.Status);
        EXPECT_NE(nullptr, result.ErrorMessage);
        EXPECT_EQ(1u, engine->GetEngineProperty(asEP_AUTO_GARBAGE_COLLECT));
        legacy = api;
        legacy.BeginGarbageCollectionSuppression = nullptr;
        EXPECT_EQ(CKAS_UNSUPPORTED, scope.Begin(legacy, runtime, result));

        ASSERT_EQ(CKAS_OK, scope.Begin(api, runtime, result));
        EXPECT_EQ(0u, engine->GetEngineProperty(asEP_AUTO_GARBAGE_COLLECT));
        EXPECT_EQ(CKAS_INVALIDSTATE, scope.Begin(api, runtime, result));
        EXPECT_EQ(CKAS_INVALIDSTATE, result.Status);
    }
    EXPECT_EQ(1u, engine->GetEngineProperty(asEP_AUTO_GARBAGE_COLLECT));
}

TEST_F(ScriptReloadTransactionRuntimeTest,
       InstallPreparedRuntimeForCommitFailsOnUnreleasedInputBlockPreservesRuntime) {
    ModContext modContext(m_CKContext);
    ScriptModRuntime oldRuntime("test.tx.inputblock.old");
    ScriptDiagnostic diag;
    ASSERT_TRUE(oldRuntime.LoadModuleFromCode(m_CKContext, "class OldMod {}\n", "old.as", diag))
        << diag.Message;

    ScriptMod mod(&modContext, MakeTestDefinition(), ScriptModEntry{}, std::move(oldRuntime));
    ScriptModTestAccess::MarkLoaded(mod, true);

    auto scope = std::make_shared<ScriptRuntimeScope>();
    scope->Active = true;
    scope->Accepting = true;
    auto ticket = std::make_shared<ScriptControlTicket>(scope);
    scope->Blocks.emplace_back(static_cast<BML_InputBlockHandle>(1), ticket);
    ScriptModTestAccess::AuthorRuntime(mod) = scope;

    ScriptModRuntime newRuntime("test.tx.inputblock.new");
    ASSERT_TRUE(newRuntime.LoadModuleFromCode(m_CKContext, "class NewMod {}\n", "new.as", diag))
        << diag.Message;
    auto candidate = ScriptModTestAccess::MakeCandidateForCommitTest(
        mod, std::move(newRuntime), MakeTestDefinition());

    ScriptModReloadTransaction tx(mod, *candidate);
    ScriptModReloadTransaction::Failure failure;
    EXPECT_FALSE(tx.InstallPreparedRuntimeForCommit(failure));
    EXPECT_TRUE(mod.IsPartiallyReleased());
    EXPECT_TRUE(mod.IsDispatchDisabled());
    EXPECT_EQ(ScriptRecoveryAction::RestartRequired, mod.GetRecoveryAction());
    EXPECT_TRUE(HasPartialStateAndRestartAction(failure.Fields));
    EXPECT_TRUE(ScriptModTestAccess::Runtime(mod).IsModuleLoaded());
    EXPECT_TRUE(ScriptModTestAccess::Runtime(mod).IsDestructorReleaseSuppressed());

    // CommitReloadCandidate entry guard must reject any subsequent commit attempt.
    ScriptModReloadOptions options;
    ScriptModReloadResult commitResult = mod.CommitReloadCandidate(*candidate, options);
    EXPECT_FALSE(commitResult.Success);
    EXPECT_TRUE(HasPartialStateAndRestartAction(commitResult.Fields));

    scope->Blocks.clear();
    candidate.reset();
    EXPECT_TRUE(ScriptModTestAccess::Runtime(mod).Release(m_CKContext, &diag));
}

TEST_F(ScriptReloadTransactionRuntimeTest,
       InstallPreparedRuntimeForCommitFailsOnStuckMethodHandlePreservesRuntime) {
    ModContext modContext(m_CKContext);
    ScriptModRuntime oldRuntime("test.tx.method.old");
    ScriptDiagnostic diag;
    ASSERT_TRUE(oldRuntime.LoadModuleFromCode(m_CKContext, "class OldMod {}\n", "old.as", diag))
        << diag.Message;

    ScriptMod mod(&modContext, MakeTestDefinition(), ScriptModEntry{}, std::move(oldRuntime));
    ScriptModTestAccess::MarkLoaded(mod, true);
    ScriptModRuntime unboundRuntime("test.tx.method.unbound");
    ScriptModTestAccess::BindCallbacksToRuntime(mod, unboundRuntime);
    ScriptModTestAccess::SetMethodSlot(
        mod, ScriptCallbackOnLoad, reinterpret_cast<CKAngelScriptMethod *>(1));

    ScriptModRuntime newRuntime("test.tx.method.new");
    ASSERT_TRUE(newRuntime.LoadModuleFromCode(m_CKContext, "class NewMod {}\n", "new.as", diag))
        << diag.Message;
    auto candidate = ScriptModTestAccess::MakeCandidateForCommitTest(
        mod, std::move(newRuntime), MakeTestDefinition());

    ScriptModReloadTransaction tx(mod, *candidate);
    ScriptModReloadTransaction::Failure failure;
    EXPECT_FALSE(tx.InstallPreparedRuntimeForCommit(failure));
    EXPECT_TRUE(mod.IsPartiallyReleased());
    EXPECT_TRUE(mod.IsDispatchDisabled());
    EXPECT_EQ(ScriptRecoveryAction::RestartRequired, mod.GetRecoveryAction());
    EXPECT_TRUE(HasPartialStateAndRestartAction(failure.Fields));
    EXPECT_TRUE(ScriptModTestAccess::Runtime(mod).IsModuleLoaded());
    EXPECT_TRUE(ScriptModTestAccess::Runtime(mod).IsDestructorReleaseSuppressed());

    ScriptModTestAccess::SetMethodSlot(mod, ScriptCallbackOnLoad, nullptr);
    ScriptModTestAccess::BindCallbacksUnboundRuntime(mod);
    candidate.reset();
    EXPECT_TRUE(ScriptModTestAccess::Runtime(mod).Release(m_CKContext, &diag));
}

TEST_F(ScriptReloadTransactionRuntimeTest,
       CandidateDestructorRetainsFailedOldRuntimeAndRetryCleanupReleasesIt) {
    ModContext modContext(m_CKContext);
    ScriptModRuntime oldRuntime("test.destructor.retain");
    ScriptDiagnostic diag;
    ASSERT_TRUE(oldRuntime.LoadModuleFromCode(m_CKContext, "class HoldMod {}\n", "hold.as", diag))
        << diag.Message;

    ::CKAngelScriptAdapter adapter;
    ASSERT_TRUE(adapter.Refresh(m_CKContext)) << adapter.GetDiagnostic();
    const auto &api = adapter.GetApi();
    CKAngelScriptObjectOptions objectOptions = {};
    api.InitObjectOptions(&objectOptions);
    objectOptions.ModuleName = "test.destructor.retain";
    objectOptions.ClassName = "HoldMod";
    CKAngelScriptObject *heldObject = nullptr;
    CKAngelScriptResult res = {};
    api.InitResult(&res);
    ASSERT_EQ(CKAS_OK,
              api.CreateObject(adapter.GetAngelScript(), &objectOptions, &heldObject, &res));
    ASSERT_NE(nullptr, heldObject);

    ScriptMod mod(&modContext, MakeTestDefinition(), ScriptModEntry{}, ScriptModRuntime("test.destructor.host"));
    auto candidate = ScriptModTestAccess::MakeCommittedCandidateWithRetainedOldRuntime(
        mod, std::move(oldRuntime));

    candidate.reset();
    ASSERT_EQ(1u, ScriptModTestAccess::PendingReleaseRuntimeCount(mod));
    EXPECT_TRUE(ScriptModTestAccess::PendingReleaseRuntimes(mod)[0].IsDestructorReleaseSuppressed());
    EXPECT_TRUE(mod.IsPartiallyReleased());
    EXPECT_TRUE(mod.IsDispatchDisabled());
    EXPECT_EQ(ScriptRecoveryAction::RetryCleanup, mod.GetRecoveryAction());
    EXPECT_TRUE(api.HasModule(adapter.GetAngelScript(), "test.destructor.retain"));

    // Release the live runtime object handle so RetryCleanup succeeds and unloads the module.
    api.InitResult(&res);
    ASSERT_EQ(CKAS_OK, api.ReleaseObject(adapter.GetAngelScript(), heldObject, &res));

    EXPECT_TRUE(mod.TryRetryPartialReleaseCleanup());
    EXPECT_EQ(0u, ScriptModTestAccess::PendingReleaseRuntimeCount(mod));
    EXPECT_FALSE(mod.IsPartiallyReleased());
    EXPECT_FALSE(mod.IsDispatchDisabled());
    EXPECT_EQ(ScriptRecoveryAction::None, mod.GetRecoveryAction());
    EXPECT_FALSE(api.HasModule(adapter.GetAngelScript(), "test.destructor.retain"));
}

namespace {

struct ScopedModRegistration {
    ModLoader &Loader;
    ModRecord *Mod = nullptr;

    ~ScopedModRegistration() {
        if (Mod)
            Loader.UnregisterModForTest(Mod);
    }
};

struct ScopedAngelScriptBindings {
    ModContext &Context;
    bool Registered = false;

    ~ScopedAngelScriptBindings() {
        if (Registered)
            EXPECT_TRUE(BML_UnregisterAngelScriptBindings(&Context));
    }
};

asIScriptFunction *FindDataShareCallback(ScriptModRuntime &runtime,
                                         CKContext *ckContext,
                                         const char *moduleName,
                                         const char *functionName) {
    ScriptDiagnostic diag;
    asIScriptEngine *engine = runtime.BorrowEngine(ckContext, &diag);
    EXPECT_NE(nullptr, engine) << diag.Message;
    if (!engine)
        return nullptr;
    asIScriptModule *module = engine->GetModule(moduleName);
    EXPECT_NE(nullptr, module);
    return module ? module->GetFunctionByName(functionName) : nullptr;
}

void RegisterLiveDataShareWatches(ScriptMod &mod,
                                 CKContext *ckContext,
                                 const char *moduleName,
                                 const char *keyPrefix,
                                 BML_ModContextHandle &outOwnerHandle) {
    ScriptModTestAccess::MarkLoaded(mod, true);
    ASSERT_TRUE(ScriptModTestAccess::RebindServices(mod));
    ASSERT_NE(nullptr, ScriptModTestAccess::AuthorRuntime(mod));
    outOwnerHandle = ScriptModTestAccess::AuthorRuntime(mod)->Context;
    ASSERT_NE(0u, outOwnerHandle);
    ASSERT_NE(nullptr, mod.GetModContext());
    ASSERT_EQ(&mod.Registration(),
              mod.GetModContext()->GetModLoader().ResolveModContext(outOwnerHandle));

    asIScriptFunction *callback = FindDataShareCallback(
        ScriptModTestAccess::Runtime(mod), ckContext, moduleName, "OnWatch");
    ASSERT_NE(nullptr, callback);

    const std::string onceKey = std::string(keyPrefix) + ".once";
    ScriptDataShareHandle *onceHandle = nullptr;
    ScriptDataShareOutcome onceOutcome = ScriptDataShareOutcome::AlreadyCompleted;
    ASSERT_EQ(BML_OK,
              mod.DataShareForAuthoring().RequestOnce(
                  "", onceKey, callback, onceHandle, &onceOutcome));
    ASSERT_NE(nullptr, onceHandle);
    EXPECT_EQ(ScriptDataShareOutcome::Queued, onceOutcome);
    onceHandle->Release();

    const std::string watchKey = std::string(keyPrefix) + ".watch";
    ScriptDataShareHandle *watchHandle = nullptr;
    ASSERT_EQ(BML_OK,
              mod.DataShareForAuthoring().Watch(
                  "", watchKey, callback, false, watchHandle));
    ASSERT_NE(nullptr, watchHandle);
    watchHandle->Release();
    ASSERT_EQ(2u, mod.GetActiveDataShareRequestCount());
}

void ExpectWatchesAndAuthorContextRetired(ScriptMod &mod,
                                          ModContext &modContext,
                                          BML_ModContextHandle ownerHandle) {
    EXPECT_FALSE(mod.IsPartiallyReleased());
    EXPECT_FALSE(mod.IsDispatchDisabled());
    EXPECT_EQ(ScriptRecoveryAction::None, mod.GetRecoveryAction());
    EXPECT_EQ(nullptr, ScriptModTestAccess::AuthorRuntime(mod));
    EXPECT_EQ(0u, mod.GetActiveDataShareRequestCount());
    EXPECT_EQ(nullptr, modContext.GetModLoader().ResolveModContext(ownerHandle));
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE,
              modContext.GetModLoader().Resources().TryRetireOwner(ownerHandle));
}

} // namespace

TEST_F(ScriptReloadTransactionRuntimeTest,
       InstallPreparedRuntimeForCommitReleasesDataShareWatchesBeforeRetiringAuthorContext) {
    ModContext modContext(m_CKContext);
    ScopedAngelScriptBindings bindingsGuard{
        modContext, BML_RegisterAngelScriptBindingsForContext(&modContext)};
    ASSERT_TRUE(bindingsGuard.Registered);

    {
        ScriptModRuntime oldRuntime("test.tx.datashare.old");
        ScriptDiagnostic diag;
        ASSERT_TRUE(oldRuntime.LoadModuleFromCode(
            m_CKContext,
            "void OnWatch(const BML::Context &in, const BML::DataShareEvent &in) {}\n"
            "class OldMod {}\n",
            "old.as",
            diag))
            << diag.Message;

        ScriptMod mod(&modContext, MakeTestDefinition(), ScriptModEntry{}, std::move(oldRuntime));
        ASSERT_TRUE(modContext.GetModLoader().RegisterModForTest(&mod.Registration()));
        ScopedModRegistration regGuard{modContext.GetModLoader(), &mod.Registration()};

        BML_ModContextHandle ownerHandle = 0;
        ASSERT_NO_FATAL_FAILURE(RegisterLiveDataShareWatches(
            mod, m_CKContext, "test.tx.datashare.old", "test.reload", ownerHandle));

        ScriptModRuntime newRuntime("test.tx.datashare.new");
        ASSERT_TRUE(newRuntime.LoadModuleFromCode(m_CKContext, "class NewMod {}\n", "new.as", diag))
            << diag.Message;
        auto candidate = ScriptModTestAccess::MakeCandidateForCommitTest(
            mod, std::move(newRuntime), MakeTestDefinition());

        ScriptModReloadTransaction tx(mod, *candidate);
        ScriptModReloadTransaction::Failure failure;
        EXPECT_TRUE(tx.InstallPreparedRuntimeForCommit(failure)) << failure.Diagnostic.Message;
        ExpectWatchesAndAuthorContextRetired(mod, modContext, ownerHandle);

        ScriptModTestAccess::MarkLoaded(mod, true);
        ASSERT_TRUE(ScriptModTestAccess::RebindServices(mod));
        ASSERT_NE(nullptr, ScriptModTestAccess::AuthorRuntime(mod));
        const BML_ModContextHandle newOwnerHandle = ScriptModTestAccess::AuthorRuntime(mod)->Context;
        EXPECT_NE(0u, newOwnerHandle);
        EXPECT_NE(ownerHandle, newOwnerHandle);

        candidate.reset();
        EXPECT_TRUE(ScriptModTestAccess::ReleaseRuntime(mod));
        EXPECT_EQ(nullptr, modContext.GetModLoader().ResolveModContext(newOwnerHandle));
    }

    bindingsGuard.Registered = false;
    EXPECT_TRUE(BML_UnregisterAngelScriptBindings(&modContext));
}

TEST_F(ScriptReloadTransactionRuntimeTest,
       ReleaseRuntimeReleasesDataShareWatchesBeforeRetiringAuthorContext) {
    ModContext modContext(m_CKContext);
    ScopedAngelScriptBindings bindingsGuard{
        modContext, BML_RegisterAngelScriptBindingsForContext(&modContext)};
    ASSERT_TRUE(bindingsGuard.Registered);

    {
        ScriptModRuntime oldRuntime("test.release.datashare.old");
        ScriptDiagnostic diag;
        ASSERT_TRUE(oldRuntime.LoadModuleFromCode(
            m_CKContext,
            "void OnWatch(const BML::Context &in, const BML::DataShareEvent &in) {}\n"
            "class OldMod {}\n",
            "old.as",
            diag))
            << diag.Message;

        ScriptMod mod(&modContext, MakeTestDefinition(), ScriptModEntry{}, std::move(oldRuntime));
        ASSERT_TRUE(modContext.GetModLoader().RegisterModForTest(&mod.Registration()));
        ScopedModRegistration regGuard{modContext.GetModLoader(), &mod.Registration()};

        BML_ModContextHandle ownerHandle = 0;
        ASSERT_NO_FATAL_FAILURE(RegisterLiveDataShareWatches(
            mod, m_CKContext, "test.release.datashare.old", "test.unload", ownerHandle));

        EXPECT_TRUE(ScriptModTestAccess::ReleaseRuntime(mod));
        ExpectWatchesAndAuthorContextRetired(mod, modContext, ownerHandle);
        EXPECT_FALSE(mod.IsLoaded());
        EXPECT_FALSE(ScriptModTestAccess::Runtime(mod).IsModuleLoaded());
    }

    bindingsGuard.Registered = false;
    EXPECT_TRUE(BML_UnregisterAngelScriptBindings(&modContext));
}

namespace {

namespace fs = std::filesystem;

std::atomic<uint64_t> g_ReloadTxWorkDirCounter{1};

class HeadlessReloadHost {
public:
    explicit HeadlessReloadHost(CKContext *ckContext) : m_CKContext(ckContext) {}

    ~HeadlessReloadHost() { TearDown(); }

    void SetUp() {
        m_PreviousCwd = fs::current_path();
        const uint64_t id = g_ReloadTxWorkDirCounter.fetch_add(1, std::memory_order_relaxed);
        m_WorkDir = fs::temp_directory_path() / ("bml_as_reload_tx_" + std::to_string(id));
        std::error_code ec;
        fs::remove_all(m_WorkDir, ec);
        ASSERT_TRUE(fs::create_directories(m_WorkDir / "ModLoader" / "Mods", ec)) << ec.message();
        ASSERT_TRUE(fs::create_directories(m_WorkDir / "ModLoader" / "ScriptLibs", ec)) << ec.message();
        fs::current_path(m_WorkDir);

        OnigEncoding encodings[3] = {
            ONIG_ENCODING_ASCII, ONIG_ENCODING_UTF8, ONIG_ENCODING_UTF16_LE};
        ASSERT_GE(onig_initialize(encodings, 3), 0);
        m_OnigOwned = true;

        m_ModContext = std::make_unique<ModContext>(m_CKContext);
        ASSERT_TRUE(m_ModContext->PrepareHeadlessHostForTest());
        m_ModContext->SetTimeManagerForTest(m_CKContext->GetTimeManager());
        ASSERT_NE(Overlay::ImGuiCreateContext(), nullptr);
        m_ImGuiOwned = true;
        {
            Overlay::ImGuiContextScope imguiScope;
            ASSERT_TRUE(m_ModContext->StartRuntime());
        }
        m_RuntimeStarted = true;
        ASSERT_TRUE(BML_RegisterAngelScriptBindingsForContext(m_ModContext.get()));
        m_BindingsRegistered = true;
    }

    void TearDown() {
        if (m_TornDown)
            return;
        m_TornDown = true;

        if (m_ModContext) {
            if (m_RuntimeStarted) {
                Overlay::ImGuiContextScope imguiScope;
                EXPECT_TRUE(m_ModContext->StopRuntime());
                m_RuntimeStarted = false;
            }
            if (m_BindingsRegistered) {
                EXPECT_TRUE(BML_UnregisterAngelScriptBindings(m_ModContext.get()));
                m_BindingsRegistered = false;
            }
            m_ModContext->SetTimeManagerForTest(nullptr);
            m_ModContext.reset();
        }
        if (m_ImGuiOwned) {
            Overlay::ImGuiDestroyContext();
            m_ImGuiOwned = false;
        }
        if (m_OnigOwned) {
            onig_end();
            m_OnigOwned = false;
        }
        if (!m_PreviousCwd.empty()) {
            std::error_code ec;
            fs::current_path(m_PreviousCwd, ec);
        }
        if (!m_WorkDir.empty()) {
            std::error_code ec;
            fs::remove_all(m_WorkDir, ec);
        }
    }

    ModContext &Context() { return *m_ModContext; }
    ModLoader &Loader() { return m_ModContext->GetModLoader(); }
    const fs::path &WorkDir() const { return m_WorkDir; }

    void WriteText(const fs::path &path, const std::string &content) const {
        std::error_code ec;
        fs::create_directories(path.parent_path(), ec);
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.good()) << "Failed to write " << path.string();
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        ASSERT_TRUE(out.good());
    }

    ModRecord *LoadAndActivateScript(const fs::path &scriptPath, bool expectLoaded = true) {
        const fs::path modDir = scriptPath.parent_path();
        ScriptModLoadCandidate candidate = MakeDirectoryScriptModCandidate(
            utils::Utf8ToUtf16(modDir.string()),
            ScriptModEntrySourceKind::Directory,
            utils::Utf8ToUtf16(modDir.string()));
        candidate.EntryPaths = {utils::Utf8ToUtf16(scriptPath.string())};
        ModRecord *record = Loader().LoadScriptModForTest(candidate);
        EXPECT_NE(nullptr, record);
        if (!record || !record->Script)
            return record;
        if (expectLoaded) {
            EXPECT_FALSE(record->Script->IsFailed()) << record->Script->GetLastDiagnostic();
            record->Script->OnLoad();
            EXPECT_TRUE(record->Script->IsLoaded()) << record->Script->GetLastDiagnostic();
            Loader().AddActiveModForTest(record);
        } else {
            EXPECT_TRUE(record->Script->IsFailedPlaceholder());
        }
        return record;
    }

private:
    CKContext *m_CKContext = nullptr;
    fs::path m_PreviousCwd;
    fs::path m_WorkDir;
    std::unique_ptr<ModContext> m_ModContext;
    bool m_OnigOwned = false;
    bool m_ImGuiOwned = false;
    bool m_RuntimeStarted = false;
    bool m_BindingsRegistered = false;
    bool m_TornDown = false;
};

int32_t ReadDataShareInt(const BML::DataShare::Store &store, const char *key, int32_t fallback = -1) {
    int32_t value = fallback;
    return store.Copy(key, &value, sizeof(value)) ? value : fallback;
}

std::string ReadDataShareString(const BML::DataShare::Store &store, const char *key) {
    char buf[256] = {};
    if (!store.Copy(key, buf, sizeof(buf) - 1))
        return {};
    return std::string(buf);
}

void WriteDataShareInt(const BML::DataShare::Store &store, const char *key, int32_t value) {
    EXPECT_TRUE(store.Set(key, &value, sizeof(value)));
}

std::string FindEventField(const ScriptDevEvent &event, const std::string &key) {
    for (const auto &field : event.Fields) {
        if (field.Key == key)
            return field.Value;
    }
    return {};
}

} // namespace

namespace {

// Keep the observer in its own module so unloading a reload candidate cannot
// release the observer's last reference. Only the VM collector can break the cycle.
void QueueUnrelatedDestructor(asIScriptEngine &engine, int *&destructorCount) {
    auto *observer = engine.GetModule("test.reload.gc.observer", asGM_ALWAYS_CREATE);
    ASSERT_NE(nullptr, observer);
    ASSERT_GE(observer->AddScriptSection("observer.as", R"AS(
int finalized = 0;
class Deferred {
    Deferred@ next;
    ~Deferred() { ++finalized; }
}
void MakeCycle() {
    Deferred@ item = Deferred();
    @item.next = item;
}
)AS"), 0);
    ASSERT_GE(observer->Build(), 0);
    const int index = observer->GetGlobalVarIndexByName("finalized");
    ASSERT_GE(index, 0);
    destructorCount = static_cast<int *>(observer->GetAddressOfGlobalVar(index));
    ASSERT_NE(nullptr, destructorCount);
    auto *context = engine.CreateContext();
    ASSERT_NE(nullptr, context);
    const auto previous = engine.GetEngineProperty(asEP_AUTO_GARBAGE_COLLECT);
    engine.SetEngineProperty(asEP_AUTO_GARBAGE_COLLECT, false);
    const int prepared = context->Prepare(observer->GetFunctionByDecl("void MakeCycle()"));
    const int executed = prepared >= 0 ? context->Execute() : prepared;
    context->Release();
    engine.SetEngineProperty(asEP_AUTO_GARBAGE_COLLECT, previous);
    ASSERT_EQ(asEXECUTION_FINISHED, executed);
    ASSERT_EQ(0, *destructorCount);
}

} // namespace

TEST_F(ScriptReloadTransactionRuntimeTest,
       PrepareAndDryRunDoNotExecuteCandidateAndDryRunCannotMutateLiveState) {
    HeadlessReloadHost host(m_CKContext);
    ASSERT_NO_FATAL_FAILURE(host.SetUp());

    const BML::DataShare::Store store(nullptr);
    ASSERT_TRUE(static_cast<bool>(store));
    store.Remove("dryrun.onload_ran");
    store.Remove("dryrun.live_tag");
    store.Remove("dryrun.restored");

    const fs::path scriptPath = host.WorkDir() / "ModLoader" / "Mods" / "DryRunMod" / "DryRunMod.mod.as";
    host.WriteText(scriptPath, R"AS(
[bml.mod id="test.tx.dryrun" name="Dry Run Mod" version="1.0.0" author="Test"]
class DryRunMod {
    BML::CommandHandle@ m_Cmd;
    int m_SaveCalls = 0;

    void OnLoad(const BML::Context &in ctx) {
        ctx.DataShare().SetString("dryrun.live_tag", "v1");
        BML::CommandDefinition def;
        def.Name = "tx_dryrun_live";
        def.Enabled = true;
        ctx.Commands().Register(def, BML::CommandAction(this.OnCmd), m_Cmd);
    }

    void SaveState(BML::StateBag@ state) {
        if (state !is null)
            state.SetInt("val", ++m_SaveCalls);
    }

    void RestoreState(BML::StateBag@ state) {}

    void OnCmd(const BML::CommandCall &in call) {}
}
)AS");

    ModRecord *record = host.LoadAndActivateScript(scriptPath);
    ASSERT_NE(nullptr, record);
    ASSERT_TRUE(host.Context().GetCommandContext().HasCommand("tx_dryrun_live"));
    EXPECT_EQ("v1", ReadDataShareString(store, "dryrun.live_tag"));

    const std::string trappingInitializer = "throw(\"unexpected global initialization\");";
    std::string candidateSource = R"AS(
int Init() {
    throw("unexpected global initialization");
    return 777;
}
int globalValue = Init();

[bml.mod id="test.tx.dryrun" name="Dry Run Mod" version="2.0.0" author="Test"]
class DryRunMod {
    int m_Val = 0;

    DryRunMod() {
        if (globalValue != 777)
            throw("missing global initialization");
    }

    void OnLoad(const BML::Context &in ctx) {
        ctx.DataShare().SetInt("dryrun.onload_ran", 1);
        ctx.DataShare().SetString("dryrun.live_tag", "v2");
        ctx.DataShare().SetInt("dryrun.restored", m_Val);
    }

    void MigrateState(const string &in version, BML::StateBag@ state) {
        if (state !is null)
            state.SetInt("val", state.GetInt("val", 0) + 5);
    }

    void RestoreState(BML::StateBag@ state) {
        if (state !is null)
            m_Val = state.GetInt("val", -1);
    }
}
)AS";
    host.WriteText(scriptPath, candidateSource);

    auto *engine = ScriptModTestAccess::Runtime(*record->Script).BorrowEngine(m_CKContext);
    ASSERT_NE(nullptr, engine);
    const auto autoGc = engine->GetEngineProperty(asEP_AUTO_GARBAGE_COLLECT);
    int *unrelatedDestructors = nullptr;
    ASSERT_NO_FATAL_FAILURE(QueueUnrelatedDestructor(*engine, unrelatedDestructors));

    // Plain dry-run: validates entry class type metadata without instantiating or running OnLoad.
    ScriptModReloadOptions plainDryRun;
    plainDryRun.DryRun = true;
    plainDryRun.CheckStateHooks = false;
    ScriptModReloadResult plainResult = record->Script->TryHotReloadDryRun(plainDryRun);
    EXPECT_TRUE(plainResult.Success) << plainResult.Diagnostic;
    EXPECT_EQ(0, *unrelatedDestructors);
    EXPECT_EQ(autoGc, engine->GetEngineProperty(asEP_AUTO_GARBAGE_COLLECT));
    EXPECT_EQ(-1, ReadDataShareInt(store, "dryrun.onload_ran", -1));
    EXPECT_EQ("v1", ReadDataShareString(store, "dryrun.live_tag"));
    EXPECT_TRUE(host.Context().GetCommandContext().HasCommand("tx_dryrun_live"));

    // The state-check option validates declarations without calling either version's hooks.
    ScriptModReloadOptions stateDryRun;
    stateDryRun.DryRun = true;
    stateDryRun.CheckStateHooks = true;
    ScriptModReloadResult stateResult = record->Script->TryHotReloadDryRun(stateDryRun);
    EXPECT_TRUE(stateResult.Success) << stateResult.Diagnostic;
    EXPECT_EQ(-1, ReadDataShareInt(store, "dryrun.onload_ran", -1));
    EXPECT_EQ("v1", ReadDataShareString(store, "dryrun.live_tag"));
    EXPECT_TRUE(host.Context().GetCommandContext().HasCommand("tx_dryrun_live"));
    EXPECT_TRUE(record->Script->IsLoaded());

    std::string malformedHooks = candidateSource;
    const auto classStart = malformedHooks.find("class DryRunMod {");
    ASSERT_NE(std::string::npos, classStart);
    malformedHooks.insert(classStart + std::string_view("class DryRunMod {").size(),
                          "\n    void SaveState(int value) {}\n");
    host.WriteText(scriptPath, malformedHooks);
    EXPECT_TRUE(record->Script->TryHotReloadDryRun(plainDryRun).Success);
    const auto strictFailure = record->Script->TryHotReloadDryRun(stateDryRun);
    EXPECT_FALSE(strictFailure.Success);
    EXPECT_NE(std::string::npos, strictFailure.Diagnostic.find("must have signature"))
        << strictFailure.Diagnostic;

    EXPECT_EQ(0, *unrelatedDestructors);
    EXPECT_EQ(autoGc, engine->GetEngineProperty(asEP_AUTO_GARBAGE_COLLECT));
    ASSERT_GE(engine->GarbageCollect(asGC_FULL_CYCLE), 0);
    EXPECT_EQ(1, *unrelatedDestructors);

    ASSERT_NE(std::string::npos, candidateSource.find(trappingInitializer));
    candidateSource.erase(candidateSource.find(trappingInitializer), trappingInitializer.size());
    host.WriteText(scriptPath, candidateSource);
    const auto committed = record->Script->TryHotReload(ScriptModReloadOptions{});
    ASSERT_TRUE(committed.Success) << committed.Diagnostic;
    EXPECT_EQ(6, ReadDataShareInt(store, "dryrun.restored"));
    EXPECT_EQ("v2", ReadDataShareString(store, "dryrun.live_tag"));

    host.TearDown();
}

TEST_F(ScriptReloadTransactionRuntimeTest,
       PrivateCandidateRegistrationsInvisibleUntilCommitAndRetiredHandlesReturnInvalidHandle) {
    HeadlessReloadHost host(m_CKContext);
    ASSERT_NO_FATAL_FAILURE(host.SetUp());

    const BML::DataShare::Store store(nullptr);
    ASSERT_TRUE(static_cast<bool>(store));
    store.Remove("retired.all_invalid_handle");

    const fs::path scriptPath = host.WorkDir() / "ModLoader" / "Mods" / "StagingVisibility" / "StagingVisibility.mod.as";
    host.WriteText(scriptPath, R"AS(
[bml.mod id="test.tx.staging" name="Staging Visibility" version="1.0.0" author="Test"]
class StagingVisibilityMod {
    BML::CommandHandle@ m_Cmd;
    BML::EventHandle@ m_Ev;
    BML::TimerHandle@ m_Timer;
    BML::MenuPageHandle@ m_Page;
    BML::DataShareHandle@ m_Watch;
    BML::InputBlockHandle@ m_Block;

    void OnLoad(const BML::Context &in ctx) {
        BML::CommandDefinition def;
        def.Name = "tx_vis_cmd_v1";
        def.Enabled = true;
        ctx.Commands().Register(def, BML::CommandAction(this.OnCmd), m_Cmd);
        ctx.Events().OnStartLevel(BML::EventCallback(this.OnStart), m_Ev);
        ctx.Timers().EveryTicks(10, BML::TimerLoopAction(this.OnTick), m_Timer);
        BML::MenuPageDefinition page;
        page.Id = "vis-page-v1";
        page.Label = "Vis V1";
        ctx.Menu().RegisterPage(page, BML::MenuPageDraw(this.OnPage), m_Page);
        ctx.DataShare().Watch("vis.watch.key", BML::DataShareCallback(this.OnWatch), m_Watch, false);
        const int blockRc = ctx.Input().AcquireBlock(1, m_Block);

        // Cancel each handle once, then verify a second teardown returns ERROR_INVALID_HANDLE.
        const bool blockOk = (blockRc == BML::ERROR_OK)
                                 ? (m_Block !is null && m_Block.Release() == BML::ERROR_OK &&
                                    m_Block.Release() == BML::ERROR_INVALID_HANDLE)
                                 : (blockRc == BML::ERROR_UNAVAILABLE && m_Block is null);
        const bool firstOk =
            (m_Cmd !is null && m_Cmd.Cancel() == BML::ERROR_OK) &&
            (m_Ev !is null && m_Ev.Cancel() == BML::ERROR_OK) &&
            (m_Timer !is null && m_Timer.Cancel() == BML::ERROR_OK) &&
            (m_Page !is null && m_Page.Cancel() == BML::ERROR_OK) &&
            (m_Watch !is null && m_Watch.Cancel() == BML::ERROR_OK);
        const bool secondInvalid =
            (m_Cmd.Cancel() == BML::ERROR_INVALID_HANDLE) &&
            (m_Ev.Cancel() == BML::ERROR_INVALID_HANDLE) &&
            (m_Timer.Cancel() == BML::ERROR_INVALID_HANDLE) &&
            (m_Page.Cancel() == BML::ERROR_INVALID_HANDLE) &&
            (m_Watch.Cancel() == BML::ERROR_INVALID_HANDLE);
        ctx.DataShare().SetInt("retired.all_invalid_handle", (blockOk && firstOk && secondInvalid) ? 1 : 0);

        // Re-register v1 command so we can verify replacement during staged reload.
        ctx.Commands().Register(def, BML::CommandAction(this.OnCmd), m_Cmd);
    }

    void OnCmd(const BML::CommandCall &in call) {}
    void OnStart(const BML::Context &in ctx) {}
    bool OnTick(const BML::Context &in ctx) { return true; }
    void OnPage(BML::MenuPageFrame &inout frame) {}
    void OnWatch(const BML::Context &in ctx, const BML::DataShareEvent &in ev) {}
}
)AS");

    ModRecord *record = host.LoadAndActivateScript(scriptPath);
    ASSERT_NE(nullptr, record);
    EXPECT_EQ(1, ReadDataShareInt(store, "retired.all_invalid_handle"));
    EXPECT_TRUE(host.Context().GetCommandContext().HasCommand("tx_vis_cmd_v1"));

    auto *input = host.Context().GetInputManager();
    const int initialBlockCount = input ? input->IsBlocked(CK_INPUT_DEVICE_KEYBOARD) : 0;

    // Commit a candidate that registers a command and an input block.
    host.WriteText(scriptPath, R"AS(
[bml.mod id="test.tx.staging" name="Staging Visibility" version="2.0.0" author="Test"]
class StagingVisibilityMod {
    BML::CommandHandle@ m_Cmd;
    BML::InputBlockHandle@ m_Block;

    void OnLoad(const BML::Context &in ctx) {
        BML::CommandDefinition def;
        def.Name = "tx_vis_cmd_v2";
        def.Enabled = true;
        ctx.Commands().Register(def, BML::CommandAction(this.OnCmd), m_Cmd);
        const int result = ctx.Input().AcquireBlock(1, m_Block);
        if (result != BML::ERROR_OK && result != BML::ERROR_UNAVAILABLE)
            throw("cannot acquire staged input block");
    }

    void OnCmd(const BML::CommandCall &in call) {}
}
)AS");

    ScriptModReloadOptions prepareOpts;
    ScriptModReloadResult prepareResult;
    std::unique_ptr<ScriptModReloadCandidate> candidate =
        record->Script->PrepareReloadCandidate(prepareOpts, prepareResult);
    ASSERT_NE(nullptr, candidate) << prepareResult.Diagnostic;

    ScriptModReloadOptions commitOpts;
    commitOpts.DeferPublication = true;
    ScriptModReloadResult commitResult =
        record->Script->CommitReloadCandidate(*candidate, commitOpts);
    ASSERT_TRUE(commitResult.Success) << commitResult.Diagnostic;

    // While staged (before publication), candidate registrations must NOT be visible to external lookup/dispatch.
    EXPECT_EQ(nullptr, host.Context().GetCommandContext().GetCommandByName("tx_vis_cmd_v1"));
    EXPECT_EQ(nullptr, host.Context().GetCommandContext().GetCommandByName("tx_vis_cmd_v2"));
    BML::CommandContext::CommandCall cmdCall;
    EXPECT_FALSE(host.Context().GetCommandContext().AcquireCommand("tx_vis_cmd_v2", cmdCall));
    BML::CommandContext::CommandInfo cmdInfo;
    EXPECT_FALSE(host.Context().GetCommandContext().GetCommandInfoByName("tx_vis_cmd_v2", cmdInfo));
    EXPECT_FALSE(host.Loader().CanDispatchOwner(record));
    if (input)
        EXPECT_EQ(initialBlockCount, input->IsBlocked(CK_INPUT_DEVICE_KEYBOARD));

    // Publishing flips the owner live and makes candidate commands visible atomically.
    ASSERT_TRUE(record->Script->PublishCommittedCandidate(*candidate));
    EXPECT_NE(nullptr, host.Context().GetCommandContext().GetCommandByName("tx_vis_cmd_v2"));
    EXPECT_TRUE(host.Context().GetCommandContext().GetCommandInfoByName("tx_vis_cmd_v2", cmdInfo));
    EXPECT_TRUE(host.Loader().CanDispatchOwner(record));
    if (input)
        EXPECT_EQ(initialBlockCount + 1, input->IsBlocked(CK_INPUT_DEVICE_KEYBOARD));

    candidate.reset();
    host.TearDown();
}

TEST_F(ScriptReloadTransactionRuntimeTest,
       StateHookFailureIsolationRollbackUnpollutedAndStashedStateBagThrows) {
    HeadlessReloadHost host(m_CKContext);
    ASSERT_NO_FATAL_FAILURE(host.SetUp());

    const BML::DataShare::Store store(nullptr);
    ASSERT_TRUE(static_cast<bool>(store));
    store.Remove("state.v1_restored_counter");
    store.Remove("state.v1_restored_polluted");
    store.Remove("state.stashed_threw");
    store.Remove("state.fail_save");
    store.Remove("state.fail_v1_restore");

    const fs::path scriptPath = host.WorkDir() / "ModLoader" / "Mods" / "StateIsolation" / "StateIsolation.mod.as";
    const std::string v1Source = R"AS(
[bml.mod id="test.tx.stateiso" name="State Isolation" version="1.0.0" author="Test"]
class StateIsolationMod {
    BML::StateBag@ m_StashedBag;
    int m_RestoredCounter = -1;
    int m_RestoredPolluted = -1;
    bool m_ShouldFailSave = false;
    bool m_ShouldFailRestore = false;

    void OnLoad(const BML::Context &in ctx) {
        int flag = 0;
        if (ctx.DataShare().ReadInt("state.fail_save", flag) == BML::ERROR_OK)
            m_ShouldFailSave = (flag != 0);
        if (ctx.DataShare().ReadInt("state.fail_v1_restore", flag) == BML::ERROR_OK)
            m_ShouldFailRestore = (flag != 0);
        if (m_RestoredCounter >= 0) {
            ctx.DataShare().SetInt("state.v1_restored_counter", m_RestoredCounter);
            ctx.DataShare().SetInt("state.v1_restored_polluted", m_RestoredPolluted);
        }
    }

    void OnProcess(const BML::Context &in ctx) {
        int flag = 0;
        if (ctx.DataShare().ReadInt("state.fail_save", flag) == BML::ERROR_OK)
            m_ShouldFailSave = (flag != 0);
        if (ctx.DataShare().ReadInt("state.fail_v1_restore", flag) == BML::ERROR_OK)
            m_ShouldFailRestore = (flag != 0);

        if (m_StashedBag !is null) {
            bool threw = false;
            try {
                bool reload = m_StashedBag.IsReloadState;
            } catch {
                threw = true;
            }
            ctx.DataShare().SetInt("state.stashed_threw", threw ? 1 : 0);
        }
    }

    void SaveState(BML::StateBag@ state) {
        @m_StashedBag = state;
        if (m_ShouldFailSave)
            throw("intentional SaveState failure");
        if (state !is null) {
            state.SetInt("counter", 42);
        }
    }

    void RestoreState(BML::StateBag@ state) {
        if (m_ShouldFailRestore)
            throw("intentional v1 rollback RestoreState failure");
        if (state !is null) {
            m_RestoredCounter = state.GetInt("counter", -1);
            m_RestoredPolluted = state.Has("polluted") ? 1 : 0;
        }
    }
}
)AS";

    host.WriteText(scriptPath, v1Source);
    ModRecord *record = host.LoadAndActivateScript(scriptPath);
    ASSERT_NE(nullptr, record);

    // Case A: SaveState failure preserves live v1 runtime cleanly.
    WriteDataShareInt(store, "state.fail_save", 1);
    record->Script->OnProcess();

    host.WriteText(scriptPath, R"AS(
[bml.mod id="test.tx.stateiso" name="State Isolation" version="2.0.0" author="Test"]
class StateIsolationMod {
    void RestoreState(BML::StateBag@ state) {}
}
)AS");
    ScriptModReloadResult saveFail = record->Script->TryHotReload(ScriptModReloadOptions{});
    EXPECT_FALSE(saveFail.Success);
    EXPECT_TRUE(record->Script->IsLoaded());

    // Calling OnProcess now accesses the stashed StateBag outside SaveState -> must throw AS exception!
    WriteDataShareInt(store, "state.fail_save", 0);
    record->Script->OnProcess();
    EXPECT_EQ(1, ReadDataShareInt(store, "state.stashed_threw"));

    // Case B: v2 MigrateState pollutes its bag then throws -> rollback delivers unpolluted state to v1!
    host.WriteText(scriptPath, R"AS(
[bml.mod id="test.tx.stateiso" name="State Isolation" version="2.0.0" author="Test"]
class StateIsolationMod {
    void MigrateState(const string &in version, BML::StateBag@ state) {
        if (state !is null) {
            state.SetInt("counter", 9999);
            state.SetString("polluted", "yes");
        }
        throw("intentional MigrateState failure");
    }
    void RestoreState(BML::StateBag@ state) {}
}
)AS");
    store.Remove("state.v1_restored_counter");
    store.Remove("state.v1_restored_polluted");
    ScriptModReloadResult migrateFail = record->Script->TryHotReload(ScriptModReloadOptions{});
    EXPECT_FALSE(migrateFail.Success);
    EXPECT_TRUE(record->Script->IsLoaded());
    EXPECT_EQ(42, ReadDataShareInt(store, "state.v1_restored_counter"));
    EXPECT_EQ(0, ReadDataShareInt(store, "state.v1_restored_polluted"));

    // Case C: v2 MigrateState succeeds, v2 RestoreState throws -> rollback delivers unpolluted state to v1!
    host.WriteText(scriptPath, R"AS(
[bml.mod id="test.tx.stateiso" name="State Isolation" version="2.0.0" author="Test"]
class StateIsolationMod {
    void MigrateState(const string &in version, BML::StateBag@ state) {
        if (state !is null) {
            state.SetInt("counter", 8888);
            state.SetString("polluted", "yes");
        }
    }
    void RestoreState(BML::StateBag@ state) {
        throw("intentional RestoreState failure");
    }
}
)AS");
    store.Remove("state.v1_restored_counter");
    store.Remove("state.v1_restored_polluted");
    ScriptModReloadResult restoreFail = record->Script->TryHotReload(ScriptModReloadOptions{});
    EXPECT_FALSE(restoreFail.Success);
    EXPECT_TRUE(record->Script->IsLoaded());
    EXPECT_EQ(42, ReadDataShareInt(store, "state.v1_restored_counter"));
    EXPECT_EQ(0, ReadDataShareInt(store, "state.v1_restored_polluted"));

    // Case D: Rollback RestoreState itself throws -> mod must be quarantined (not loaded/dispatchable).
    // Reloading v1 with a version whose RestoreState fails on rollback:
    host.WriteText(scriptPath, R"AS(
[bml.mod id="test.tx.stateiso" name="State Isolation" version="1.1.0" author="Test"]
class StateIsolationMod {
    void SaveState(BML::StateBag@ state) {
        if (state !is null)
            state.SetInt("counter", 7);
    }
    void RestoreState(BML::StateBag@ state) {
        if (state !is null && state.GetInt("counter", 0) == 7)
            throw("intentional rollback RestoreState failure");
    }
}
)AS");
    ScriptModReloadResult upgradeResult = record->Script->TryHotReload(ScriptModReloadOptions{});
    ASSERT_TRUE(upgradeResult.Success) << upgradeResult.Diagnostic;

    host.WriteText(scriptPath, R"AS(
[bml.mod id="test.tx.stateiso" name="State Isolation" version="2.0.0" author="Test"]
class StateIsolationMod {
    void RestoreState(BML::StateBag@ state) {
        throw("trigger rollback to broken 1.1.0");
    }
}
)AS");
    ScriptModReloadResult doubleFail = record->Script->TryHotReload(ScriptModReloadOptions{});
    EXPECT_FALSE(doubleFail.Success);
    EXPECT_FALSE(record->Script->IsLoaded());
    EXPECT_FALSE(record->Script->CanDispatchScriptServiceCallback());

    host.TearDown();
}

TEST_F(ScriptReloadTransactionRuntimeTest,
       PlaceholderPromotionConflictRollbackAndDispatchableEventDelivery) {
    HeadlessReloadHost host(m_CKContext);
    ASSERT_NO_FATAL_FAILURE(host.SetUp());

    const BML::DataShare::Store store(nullptr);
    ASSERT_TRUE(static_cast<bool>(store));
    store.Remove("promo.start_level_count");

    // Load an existing live mod whose ID we will intentionally collide with during placeholder promotion.
    const fs::path existingPath = host.WorkDir() / "ModLoader" / "Mods" / "ExistingOwner" / "ExistingOwner.mod.as";
    host.WriteText(existingPath, R"AS(
[bml.mod id="test.promo.conflict" name="Existing Owner" version="1.0.0" author="Test"]
class ExistingOwnerMod {
    void OnLoad(const BML::Context &in ctx) {}
}
)AS");
    ModRecord *existingRecord = host.LoadAndActivateScript(existingPath);
    ASSERT_NE(nullptr, existingRecord);

    // Load a broken script so it becomes a failed placeholder.
    const fs::path brokenPath = host.WorkDir() / "ModLoader" / "Mods" / "BrokenMod" / "BrokenMod.mod.as";
    host.WriteText(brokenPath, "this is not valid AngelScript syntax ;;;\n");
    ModRecord *placeholder = host.LoadAndActivateScript(brokenPath, /*expectLoaded=*/false);
    ASSERT_NE(nullptr, placeholder);
    ASSERT_TRUE(placeholder->Script->IsFailedPlaceholder());
    const std::string originalPlaceholderId = placeholder->Script->GetID();
    const std::string originalDiagnostic = placeholder->Script->GetLastDiagnostic();
    EXPECT_EQ(placeholder, host.Loader().FindMod(originalPlaceholderId.c_str()));
    EXPECT_FALSE(host.Loader().CanDispatchOwner(placeholder));

    // Case A: ID conflict must be rejected and placeholder identity/state preserved.
    host.WriteText(brokenPath, R"AS(
[bml.mod id="test.promo.conflict" name="Conflicting Promotion" version="1.0.0" author="Test"]
class ConflictingPromotionMod {
    void OnLoad(const BML::Context &in ctx) {}
}
)AS");
    ScriptModReloadResult conflictResult =
        placeholder->Script->TryHotReload(ScriptModReloadOptions{});
    EXPECT_FALSE(conflictResult.Success);
    EXPECT_TRUE(placeholder->Script->IsFailedPlaceholder());
    EXPECT_EQ(originalPlaceholderId, placeholder->Script->GetID());
    EXPECT_TRUE(existingRecord->Script->IsLoaded());

    // Case B: Unsatisfied dependency must be rejected and placeholder restored cleanly.
    host.WriteText(brokenPath, R"AS(
[bml.mod id="test.promo.missing_dep" name="Missing Dep" version="1.0.0" author="Test"]
[bml.require id="nonexistent.dependency.mod" min="1.0.0"]
class MissingDepMod {
    void OnLoad(const BML::Context &in ctx) {}
}
)AS");
    ScriptModReloadResult depFailResult =
        placeholder->Script->TryHotReload(ScriptModReloadOptions{});
    EXPECT_FALSE(depFailResult.Success);
    EXPECT_TRUE(placeholder->Script->IsFailedPlaceholder());
    EXPECT_EQ(originalPlaceholderId, placeholder->Script->GetID());

    // Case C: Valid promotion succeeds and immediately receives host-dispatched events.
    host.WriteText(brokenPath, R"AS(
[bml.mod id="test.promo.live" name="Promoted Live Mod" version="1.0.0" author="Test"]
class PromotedLiveMod {
    int m_StartCount = 0;

    void OnLoad(const BML::Context &in ctx) {
        ctx.Events().OnStartLevel(BML::EventCallback(this.OnStartLevel));
    }

    void OnStartLevel(const BML::Context &in ctx) {
        ++m_StartCount;
        ctx.DataShare().SetInt("promo.start_level_count", m_StartCount);
    }
}
)AS");
    ScriptModReloadResult prepareResult;
    auto candidate = placeholder->Script->PrepareReloadCandidate({}, prepareResult);
    ASSERT_NE(nullptr, candidate) << prepareResult.Diagnostic;
    ScriptModReloadOptions options;
    options.DeferPublication = true;
    const auto promoResult = placeholder->Script->CommitReloadCandidate(*candidate, options);
    ASSERT_TRUE(promoResult.Success) << promoResult.Diagnostic;
    EXPECT_EQ(placeholder, host.Loader().FindMod(originalPlaceholderId.c_str()));
    EXPECT_STREQ(originalPlaceholderId.c_str(), placeholder->GetID());
    EXPECT_EQ(nullptr, host.Loader().FindMod("test.promo.live"));
    EXPECT_FALSE(host.Loader().CanDispatchOwner(placeholder));

    // A retained CKAS object makes candidate module release retryable.
    ::CKAngelScriptAdapter adapter;
    ASSERT_TRUE(adapter.Refresh(m_CKContext)) << adapter.GetDiagnostic();
    const auto &api = adapter.GetApi();
    CKAngelScriptObjectOptions objectOptions = {};
    api.InitObjectOptions(&objectOptions);
    const auto &module = ScriptModTestAccess::Runtime(*placeholder->Script).GetModuleName();
    objectOptions.ModuleName = module.c_str();
    objectOptions.ClassName = "PromotedLiveMod";
    CKAngelScriptObject *retainedObject = nullptr;
    CKAngelScriptResult ckResult = {};
    api.InitResult(&ckResult);
    ASSERT_EQ(CKAS_OK, api.CreateObject(adapter.GetAngelScript(), &objectOptions,
                                        &retainedObject, &ckResult));
    const auto rollback = placeholder->Script->RollbackCommittedCandidate(*candidate);
    EXPECT_FALSE(rollback.Success);
    EXPECT_TRUE(placeholder->Script->IsPartiallyReleased());
    EXPECT_EQ(ScriptRecoveryAction::RetryCleanup, placeholder->Script->GetRecoveryAction());
    EXPECT_EQ(placeholder, host.Loader().FindMod(originalPlaceholderId.c_str()));
    EXPECT_EQ(nullptr, host.Loader().FindMod("test.promo.live"));
    EXPECT_FALSE(host.Loader().CanDispatchOwner(placeholder));
    api.InitResult(&ckResult);
    ASSERT_EQ(CKAS_OK, api.ReleaseObject(adapter.GetAngelScript(), retainedObject, &ckResult));
    ASSERT_TRUE(placeholder->Script->TryRetryPartialReleaseCleanup());
    EXPECT_TRUE(placeholder->Script->IsFailedPlaceholder());
    EXPECT_EQ(originalDiagnostic, placeholder->Script->GetLastDiagnostic());
    EXPECT_FALSE(host.Loader().CanDispatchOwner(placeholder));
    candidate.reset();

    candidate = placeholder->Script->PrepareReloadCandidate({}, prepareResult);
    ASSERT_NE(nullptr, candidate) << prepareResult.Diagnostic;
    const auto retryResult = placeholder->Script->CommitReloadCandidate(*candidate, options);
    ASSERT_TRUE(retryResult.Success) << retryResult.Diagnostic;
    ASSERT_TRUE(placeholder->Script->PublishCommittedCandidate(*candidate));
    EXPECT_EQ(nullptr, host.Loader().FindMod(originalPlaceholderId.c_str()));
    EXPECT_EQ(placeholder, host.Loader().FindMod("test.promo.live"));
    candidate.reset();
    EXPECT_FALSE(placeholder->Script->IsFailedPlaceholder());
    EXPECT_TRUE(placeholder->Script->IsLoaded());
    EXPECT_STREQ("test.promo.live", placeholder->Script->GetID());

    // Same-frame reload fence holds event callbacks until the next tick, after which
    // the newly promoted mod receives host-dispatched events normally.
    host.Context().GetEventApi().DispatchGame(BML_GAME_EVENT_START_LEVEL);
    EXPECT_EQ(-1, ReadDataShareInt(store, "promo.start_level_count"));

    CKTimeManager *timeManager = host.Context().GetTimeManager();
    ASSERT_NE(nullptr, timeManager);
    const CKDWORD prevTick = timeManager->GetMainTickCount();
    timeManager->OnCKPlay();
    timeManager->PreProcess();
    EXPECT_GT(timeManager->GetMainTickCount(), prevTick);
    host.Context().GetEventApi().DispatchGame(BML_GAME_EVENT_START_LEVEL);
    EXPECT_EQ(1, ReadDataShareInt(store, "promo.start_level_count"));

    host.TearDown();
}

TEST_F(ScriptReloadTransactionRuntimeTest,
       TwoConsumerSharedScriptLibBatchReloadOrderingPrepareAndCommitRollback) {
    HeadlessReloadHost host(m_CKContext);
    ASSERT_NO_FATAL_FAILURE(host.SetUp());

    const BML::DataShare::Store store(nullptr);
    ASSERT_TRUE(static_cast<bool>(store));
    store.Remove("batch.a.ver");
    store.Remove("batch.b.ver");

    const char *loaderDir = host.Context().GetDirectoryUtf8(BML_DIR_LOADER);
    ASSERT_NE(nullptr, loaderDir);
    const fs::path libPkgDir =
        fs::path(loaderDir) / "ScriptLibs" / "com.test.shared";
    struct ScopedLibCleanup {
        fs::path Dir;
        ~ScopedLibCleanup() {
            std::error_code ec;
            fs::remove_all(Dir, ec);
        }
    } libCleanup{libPkgDir};
    const fs::path libPath = libPkgDir / "1.0.0" / "shared.as";
    host.WriteText(libPath, "int SharedVersion() { return 1; }\n");

    const fs::path consumerAPath = host.WorkDir() / "ModLoader" / "Mods" / "ConsumerA" / "ConsumerA.mod.as";
    const fs::path consumerBPath = host.WorkDir() / "ModLoader" / "Mods" / "ConsumerB" / "ConsumerB.mod.as";

    host.WriteText(consumerAPath, R"AS(
#include "/bml/libs/com.test.shared@1.0.0/shared.as"
[bml.mod id="batch.consumer.a" name="Consumer A" version="1.0.0" author="Test"]
class ConsumerAMod {
    void OnLoad(const BML::Context &in ctx) {
        ctx.DataShare().SetInt("batch.a.ver", SharedVersion());
    }
}
)AS");
    host.WriteText(consumerBPath, R"AS(
#include "/bml/libs/com.test.shared@1.0.0/shared.as"
[bml.mod id="batch.consumer.b" name="Consumer B" version="1.0.0" author="Test"]
[bml.require id="batch.consumer.a" min="1.0.0"]
class ConsumerBMod {
    void OnLoad(const BML::Context &in ctx) {
        if (SharedVersion() == 2)
            throw("intentional consumer B v2 OnLoad failure");
        ctx.DataShare().SetInt("batch.b.ver", SharedVersion());
    }
}
)AS");

    ModRecord *modA = host.LoadAndActivateScript(consumerAPath);
    ModRecord *modB = host.LoadAndActivateScript(consumerBPath);
    ASSERT_NE(nullptr, modA);
    ASSERT_NE(nullptr, modB);
    EXPECT_EQ(1, ReadDataShareInt(store, "batch.a.ver"));
    EXPECT_EQ(1, ReadDataShareInt(store, "batch.b.ver"));

    ScriptDevToolsService devTools(&host.Context());
    ScriptModHotReloadService hotReload(&host.Context(), devTools);
    devTools.SetHotReload(hotReload);
    hotReload.SetAutomaticEnabled(false);
    hotReload.Start();
    hotReload.RegisterMod(modB->Script);
    hotReload.RegisterMod(modA->Script);

    auto *engine = ScriptModTestAccess::Runtime(*modA->Script).BorrowEngine(m_CKContext);
    ASSERT_NE(nullptr, engine);
    int *unrelatedDestructors = nullptr;
    ASSERT_NO_FATAL_FAILURE(QueueUnrelatedDestructor(*engine, unrelatedDestructors));

    // Case A: Prepare failure in consumer B blocks commit of consumer A completely.
    host.WriteText(libPath, "int SharedVersion() { return 3; }\n");
    host.WriteText(consumerBPath, R"AS(
#include "/bml/libs/com.test.shared@1.0.0/shared.as"
[bml.mod id="batch.consumer.b" name="Consumer B" version="1.0.0" author="Test"]
class ConsumerBMod { syntax error here ;;; }
)AS");
    {
        std::string queueMsg;
        ASSERT_TRUE(hotReload.QueueReloadLibrary("com.test.shared", "1.0.0",
                                                 ScriptModReloadOptions{}, queueMsg))
            << queueMsg;
        hotReload.Process();

        EXPECT_EQ(1, ReadDataShareInt(store, "batch.a.ver"));
        EXPECT_EQ(1, ReadDataShareInt(store, "batch.b.ver"));
        const std::vector<ScriptDevEvent> events = devTools.GetEventSnapshot();
        bool sawRejected = false;
        for (const auto &ev : events) {
            if (ev.Code == "ScriptLibraryReloadRejected")
                sawRejected = true;
            EXPECT_NE("ScriptReloadCommitted", ev.Code);
        }
        EXPECT_TRUE(sawRejected);
    }

    EXPECT_EQ(0, *unrelatedDestructors);
    ASSERT_GE(engine->GarbageCollect(asGC_FULL_CYCLE), 0);
    EXPECT_EQ(1, *unrelatedDestructors);

    // Case B: Mid-batch commit failure in consumer B rolls back consumer A before publication.
    host.WriteText(libPath, "int SharedVersion() { return 2; }\n");
    host.WriteText(consumerBPath, R"AS(
#include "/bml/libs/com.test.shared@1.0.0/shared.as"
[bml.mod id="batch.consumer.b" name="Consumer B" version="1.0.0" author="Test"]
[bml.require id="batch.consumer.a" min="1.0.0"]
class ConsumerBMod {
    void OnLoad(const BML::Context &in ctx) {
        if (SharedVersion() == 2)
            throw("intentional consumer B v2 OnLoad failure");
        ctx.DataShare().SetInt("batch.b.ver", SharedVersion());
    }
}
)AS");
    {
        const size_t eventStart = devTools.GetEventSnapshot().size();
        std::string queueMsg;
        ASSERT_TRUE(hotReload.QueueReloadLibrary("com.test.shared", "1.0.0",
                                                 ScriptModReloadOptions{}, queueMsg))
            << queueMsg;
        hotReload.Process();

        // Consumer A was rolled back to v1 (re-ran v1 OnLoad), consumer B stayed on v1.
        EXPECT_EQ(1, ReadDataShareInt(store, "batch.a.ver"));
        EXPECT_EQ(1, ReadDataShareInt(store, "batch.b.ver"));
        EXPECT_TRUE(modA->Script->IsLoaded());
        EXPECT_TRUE(modB->Script->IsLoaded());
        EXPECT_TRUE(host.Loader().CanDispatchOwner(modA));
        EXPECT_TRUE(host.Loader().CanDispatchOwner(modB));

        const std::vector<ScriptDevEvent> events = devTools.GetEventSnapshot();
        bool sawCommittedForA = false;
        bool sawBatchFailure = false;
        std::string statusA;
        std::string statusB;
        std::string ckSideEffects;
        for (size_t i = eventStart; i < events.size(); ++i) {
            const ScriptDevEvent &ev = events[i];
            if (ev.Code == "ScriptReloadCommitted" && ev.ModId == "batch.consumer.a")
                sawCommittedForA = true;
            if (ev.Code == "ScriptLibraryReloadRolledBack") {
                sawBatchFailure = true;
                statusA = FindEventField(ev, "owner.batch.consumer.a.status");
                statusB = FindEventField(ev, "owner.batch.consumer.b.status");
                ckSideEffects = FindEventField(ev, "ckWorldSideEffects");
            }
        }
        EXPECT_FALSE(sawCommittedForA);
        EXPECT_TRUE(sawBatchFailure);
        EXPECT_EQ("rolled_back", statusA);
        EXPECT_EQ("failed", statusB);
        EXPECT_FALSE(ckSideEffects.empty());
    }

    // Case C: PartiallyReleased consumer rejects the batch immediately without retry spin.
    ScriptModTestAccess::EnterPartiallyReleased(*modB->Script, "test busy resource", false);
    ASSERT_TRUE(modB->Script->IsPartiallyReleased());
    {
        const size_t eventStart = devTools.GetEventSnapshot().size();
        std::string queueMsg;
        ASSERT_TRUE(hotReload.QueueReloadLibrary("com.test.shared", "1.0.0",
                                                 ScriptModReloadOptions{}, queueMsg))
            << queueMsg;
        const auto t0 = std::chrono::steady_clock::now();
        hotReload.Process();
        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count();

        EXPECT_LT(elapsedMs, 100);
        EXPECT_EQ(std::string::npos, hotReload.GetStatus().find("pendingLibs=1"));

        const std::vector<ScriptDevEvent> events = devTools.GetEventSnapshot();
        bool sawRejected = false;
        for (size_t i = eventStart; i < events.size(); ++i) {
            if (events[i].Code == "ScriptLibraryReloadRejected")
                sawRejected = true;
        }
        EXPECT_TRUE(sawRejected);
    }

    hotReload.Stop();
    hotReload.UnregisterMod(modA->Script);
    hotReload.UnregisterMod(modB->Script);
    host.TearDown();
}

} // namespace Test
} // namespace BML
