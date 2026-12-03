#include <gtest/gtest.h>

#include <angelscript.h>
#include <CKAll.h>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "AngelScript/AngelScriptBindings.h"
#include "AngelScript/CKAngelScriptAdapter.h"
#include "AngelScript/ScriptDataShareService.h"
#include "AngelScript/ScriptMod.h"
#include "AngelScript/ScriptModReloadCandidateInternal.h"
#include "AngelScript/ScriptModReloadTransaction.h"
#include "AngelScript/ScriptRuntimeScope.h"
#include "Loader/ModContext.h"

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

} // namespace Test
} // namespace BML
