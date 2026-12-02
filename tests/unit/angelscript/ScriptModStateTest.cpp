#include <gtest/gtest.h>

#include "AngelScript/ScriptModState.h"

namespace BML {
namespace Test {

TEST(ScriptModStateTest, ClearFailureClearsStaleDiagnostics) {
    ScriptModState state;
    ScriptDiagnostic diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Compile, "Compile failed");
    diagnostic.RawMessage = "old compiler output";

    state.Fail(diagnostic);
    ASSERT_TRUE(state.IsFailed());
    ASSERT_FALSE(state.GetLastDiagnosticText().empty());

    state.ClearFailure();

    EXPECT_FALSE(state.IsFailed());
    EXPECT_TRUE(state.GetLastDiagnosticText().empty());
    EXPECT_TRUE(state.GetLastDiagnostic().Message.empty());
    EXPECT_TRUE(state.GetLastDiagnostic().RawMessage.empty());
}

TEST(ScriptModStateTest, PartiallyReleasedTracksRecoveryActionAndClearsCleanly) {
    ScriptModState state;
    state.MarkLoaded(true);

    ScriptDiagnostic retryDiag =
        MakeScriptDiagnostic(ScriptDiagnosticPhase::Unload, "Method still in use");
    state.MarkPartiallyReleased(ScriptRecoveryAction::RetryCleanup, retryDiag);
    EXPECT_FALSE(state.IsLoaded());
    EXPECT_TRUE(state.IsFailed());
    EXPECT_TRUE(state.IsPartiallyReleased());
    EXPECT_TRUE(state.IsDispatchDisabled());
    EXPECT_EQ(ScriptRecoveryAction::RetryCleanup, state.GetRecoveryAction());
    EXPECT_STREQ("retry_cleanup", ScriptRecoveryActionName(state.GetRecoveryAction()));
    EXPECT_NE(std::string::npos, state.GetPartialReleaseReason().find("Method still in use"));
    state.ClearFailure();
    EXPECT_TRUE(state.IsPartiallyReleased());

    ScriptDiagnostic restartDiag =
        MakeScriptDiagnostic(ScriptDiagnosticPhase::Unload, "Leaked input block");
    state.MarkPartiallyReleased(ScriptRecoveryAction::RestartRequired, restartDiag);
    EXPECT_TRUE(state.IsPartiallyReleased());
    EXPECT_TRUE(state.IsDispatchDisabled());
    EXPECT_EQ(ScriptRecoveryAction::RestartRequired, state.GetRecoveryAction());
    EXPECT_STREQ("restart_required", ScriptRecoveryActionName(state.GetRecoveryAction()));
    EXPECT_NE(std::string::npos, state.GetPartialReleaseReason().find("Leaked input block"));

    state.ClearPartiallyReleased();
    EXPECT_FALSE(state.IsPartiallyReleased());
    EXPECT_FALSE(state.IsDispatchDisabled());
    EXPECT_EQ(ScriptRecoveryAction::None, state.GetRecoveryAction());
    EXPECT_STREQ("none", ScriptRecoveryActionName(state.GetRecoveryAction()));
    EXPECT_TRUE(state.GetPartialReleaseReason().empty());
}

} // namespace Test
} // namespace BML
