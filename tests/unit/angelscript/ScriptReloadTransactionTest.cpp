#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "AngelScript/ScriptMod.h"
#include "AngelScript/ScriptRuntimeScope.h"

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

    static bool CanDispatchScriptCallback(ScriptMod &mod) {
        return mod.CanDispatchScriptCallback();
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

} // namespace Test
} // namespace BML
