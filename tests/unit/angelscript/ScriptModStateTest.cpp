#include <gtest/gtest.h>

#include "AngelScript/ScriptModState.h"
#include "AngelScript/ScriptModContextView.h"

namespace BML {
namespace Test {

TEST(ScriptModStateTest, ContextCopyRequiresCurrentBehaviorOwnerAndGeneration) {
    // Opaque identities only. Validation must not dereference a stale view.
    int identities[3]{};
    auto *host = reinterpret_cast<ModContext *>(&identities[0]);
    auto *owner = reinterpret_cast<ScriptMod *>(&identities[1]);
    auto *other = reinterpret_cast<ScriptMod *>(&identities[2]);
    ScriptModContextView live(host, owner, 11);
    const auto copy = live;
    EXPECT_TRUE(copy.MatchesBehaviorOwner(owner, 11));
    EXPECT_FALSE(copy.MatchesBehaviorOwner(other, 11));
    EXPECT_FALSE(copy.MatchesBehaviorOwner(nullptr, 11));
    EXPECT_FALSE(copy.MatchesBehaviorOwner(owner, 0));
    live = ScriptModContextView(host, owner, 12);
    EXPECT_FALSE(copy.MatchesBehaviorOwner(owner, 12));
    EXPECT_TRUE(live.MatchesBehaviorOwner(owner, 12));
    EXPECT_FALSE(ScriptModContextView().MatchesBehaviorOwner(owner, 12));
    EXPECT_FALSE(ScriptModContextView(host, owner).MatchesBehaviorOwner(owner, 0));
    EXPECT_TRUE(ScriptModContextView(host, owner).MatchesCurrentOwner(owner, 0));
    EXPECT_FALSE(ScriptModContextView(host, owner).MatchesCurrentOwner(owner, 12));
    EXPECT_FALSE(ScriptModContextView(host, owner, 11).MatchesCurrentOwner(other, 11));
    EXPECT_FALSE(ScriptModContextView(host, owner, 11).MatchesCurrentOwner(nullptr, 11));
}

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

} // namespace Test
} // namespace BML
