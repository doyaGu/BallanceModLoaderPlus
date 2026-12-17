#include <gtest/gtest.h>
#include "Loader/RuntimeLifecycle.h"
#include "Mods/BuiltinStartup.h"

TEST(RuntimeLifecycle, ReentrantFrameAndStartAreBlockedUntilStartupReturns) {
    BML::RuntimeLifecycle runtime;
    auto stop = [&] {
        EXPECT_FALSE(runtime.Running());
        return true;
    };
    EXPECT_TRUE(runtime.Start([&] {
        EXPECT_FALSE(runtime.Running());
        EXPECT_FALSE(runtime.Start([] { return true; }, stop));
        EXPECT_FALSE(runtime.Stop(stop));
        return true;
    }, stop));
    EXPECT_TRUE(runtime.Running());
    EXPECT_TRUE(runtime.Stop(stop));
    EXPECT_FALSE(runtime.Running());
}

TEST(RuntimeLifecycle, CleanupFailureBlocksRestartAndFramesUntilRetrySucceeds) {
    BML::RuntimeLifecycle runtime;
    int attempts = 0;
    auto cleanup = [&] { return ++attempts == 3; };
    EXPECT_FALSE(runtime.Start([] { return false; }, cleanup));
    EXPECT_TRUE(runtime.CleanupPending());
    EXPECT_FALSE(runtime.Start([] { ADD_FAILURE(); return true; }, cleanup));
    EXPECT_FALSE(runtime.Running());
    EXPECT_TRUE(runtime.Start([] { return true; }, cleanup));
    EXPECT_EQ(3, attempts);
    EXPECT_TRUE(runtime.Running());
}

TEST(RuntimeLifecycle, StartupExceptionUnwindsOnce) {
    BML::RuntimeLifecycle runtime;
    int releases = 0;
    auto cleanup = [&] { ++releases; return true; };
    EXPECT_FALSE(runtime.Start([]() -> bool { throw 1; }, cleanup));
    EXPECT_TRUE(runtime.Stop(cleanup));
    EXPECT_EQ(1, releases);
    EXPECT_FALSE(runtime.Running());
}

TEST(BuiltinStartup, EveryPartialStartupUnwindsInReverseIncludingFailingStage) {
    using Stage = BML::BuiltinStartup::Stage;
    for (int failed = 1; failed <= static_cast<int>(Stage::Capabilities); ++failed) {
        BML::BuiltinStartup startup;
        for (int i = 1; i <= failed; ++i)
            startup.Enter(static_cast<Stage>(i));
        int expected = failed;
        EXPECT_FALSE(startup.Unwind([&](Stage stage) {
            EXPECT_EQ(expected, static_cast<int>(stage));
            if (expected-- == failed)
                throw 1;
        }));
        EXPECT_EQ(0, expected);
        EXPECT_TRUE(startup.Unwind([](Stage) { ADD_FAILURE(); }));
    }
}

TEST(RuntimeLifecycle, DeferredResetFinishesBeforeRestartAndOnlyOnce) {
    for (bool retryOnFrame : {false, true}) {
        BML::RuntimeLifecycle runtime;
        int attempts = 0, resets = 0;
        auto stop = [&] {
            if (++attempts == 1)
                return false;
            runtime.FinishWorldReset([&] { ++resets; });
            return true;
        };
        ASSERT_TRUE(runtime.Start([] { return true; }, stop));
        runtime.RequestWorldReset();
        EXPECT_FALSE(runtime.Stop(stop));
        EXPECT_EQ(0, resets);
        if (retryOnFrame)
            ASSERT_TRUE(runtime.Stop(stop));
        EXPECT_TRUE(runtime.Start([&] { return resets == 1; }, stop));
        EXPECT_TRUE(runtime.Stop(stop));
        EXPECT_EQ(1, resets);
    }
}

TEST(RuntimeLifecycle, ResetWhileStoppedAndPreClearDuringCleanup) {
    BML::RuntimeLifecycle runtime;
    int resets = 0;
    auto stop = [&] {
        runtime.FinishWorldReset([&] { ++resets; });
        return true;
    };
    runtime.RequestWorldReset();
    EXPECT_TRUE(runtime.Stop(stop));
    EXPECT_EQ(1, resets);
    ASSERT_TRUE(runtime.Start([] { return true; }, stop));
    runtime.RequestWorldReset();
    EXPECT_FALSE(runtime.Stop([] { return false; }));
    runtime.WorldResetDone();
    EXPECT_TRUE(runtime.Stop(stop));
    EXPECT_EQ(1, resets);
}
