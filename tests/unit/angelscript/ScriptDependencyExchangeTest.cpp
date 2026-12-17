#include <gtest/gtest.h>
#include <cstdlib>
#include "AngelScript/ScriptDependencyExchange.h"

IMod::~IMod() = default;
ILogger *IMod::GetLogger() { return nullptr; }
IConfig *IMod::GetConfig() { return nullptr; }

static int allocationsBeforeFailure = -1;

void *BML_CDECL BML_Malloc(size_t size) {
    if (allocationsBeforeFailure == 0)
        return nullptr;
    if (allocationsBeforeFailure > 0)
        --allocationsBeforeFailure;
    return std::malloc(size);
}

void BML_CDECL BML_Free(void *ptr) {
    std::free(ptr);
}

TEST(ScriptDependencyExchange, InstallAndRollbackPreserveVersionsAndOptionalFlags) {
    BML::ScriptDependencyExchange snapshot;
    std::vector<ModDependency> live;
    live.emplace_back("original", BMLVersion(1, 2, 3), 1);
    BML::ScriptModDefinition next;
    next.Dependencies = {{"required", {2, 1, 0}, false}, {"extra", {3, 0, 1}, true}};
    ASSERT_TRUE(snapshot.Prepare(next));
    next.Dependencies.clear();
    snapshot.Exchange(live);
    ASSERT_EQ(2u, live.size());
    EXPECT_STREQ("required", live[0].id);
    EXPECT_EQ(2, live[0].minVersion.major);
    EXPECT_FALSE(live[0].optional);
    EXPECT_TRUE(live[1].optional);
    allocationsBeforeFailure = 0;
    snapshot.Exchange(live);
    allocationsBeforeFailure = -1;
    ASSERT_EQ(1u, live.size());
    EXPECT_STREQ("original", live.front().id);
    EXPECT_EQ(3, live.front().minVersion.patch);
    EXPECT_TRUE(live.front().optional);
}

TEST(ScriptDependencyExchange, FailedPreparationKeepsPreviousSnapshotAndEmptyListClearsLive) {
    BML::ScriptDependencyExchange snapshot;
    std::vector<ModDependency> live;
    live.emplace_back("old", BMLVersion(1, 0, 0));
    BML::ScriptModDefinition next;
    ASSERT_TRUE(snapshot.Prepare(next));
    next.Dependencies = {{"first"}, {"second"}};
    allocationsBeforeFailure = 1;
    EXPECT_FALSE(snapshot.Prepare(next));
    allocationsBeforeFailure = -1;
    snapshot.Exchange(live);
    EXPECT_TRUE(live.empty());
    snapshot.Exchange(live);
    ASSERT_EQ(1u, live.size());
    EXPECT_STREQ("old", live[0].id);
}
