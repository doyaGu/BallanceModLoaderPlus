#include <gtest/gtest.h>

#include "HUD/SRTimer.h"

class SRTimerTest : public ::testing::Test {
protected:
    SRTimer timer;
};

TEST_F(SRTimerTest, InitialState) {
    EXPECT_FLOAT_EQ(0.0f, timer.GetTime());
    EXPECT_FALSE(timer.IsRunning());
}

TEST_F(SRTimerTest, StartAndAccumulate) {
    timer.Start();
    EXPECT_TRUE(timer.IsRunning());

    timer.Update(100.0f); // 100ms
    EXPECT_FLOAT_EQ(100.0f, timer.GetTime());

    timer.Update(50.0f);
    EXPECT_FLOAT_EQ(150.0f, timer.GetTime());
}

TEST_F(SRTimerTest, PauseStopsAccumulation) {
    timer.Start();
    timer.Update(100.0f);
    timer.Pause();
    EXPECT_FALSE(timer.IsRunning());

    timer.Update(200.0f); // Should not accumulate
    EXPECT_FLOAT_EQ(100.0f, timer.GetTime());
}

TEST_F(SRTimerTest, ResetClearsTime) {
    timer.Start();
    timer.Update(500.0f);
    timer.Reset();

    EXPECT_FLOAT_EQ(0.0f, timer.GetTime());
    EXPECT_FALSE(timer.IsRunning());
}

TEST_F(SRTimerTest, LevelStartPreservesRunningCounter) {
    timer.Start();
    timer.Update(500.0f);
    EXPECT_STREQ("  00:00:00.500", timer.GetFormattedTime());

    timer.ClearElapsed();
    EXPECT_TRUE(timer.IsRunning());
    EXPECT_STREQ("  00:00:00.000", timer.GetFormattedTime());
    timer.Update(16.5f);
    EXPECT_EQ(16.5f, timer.GetTime());
}

TEST_F(SRTimerTest, LevelStartPreservesPausedCounter) {
    timer.Start();
    timer.Update(500.0f);
    timer.Pause();

    timer.ClearElapsed();
    EXPECT_FALSE(timer.IsRunning());
    timer.Update(16.5f);
    EXPECT_EQ(0.0f, timer.GetTime());
}

TEST_F(SRTimerTest, FormattedTimeBasic) {
    timer.Start();
    // 1h 23m 45s 678ms = 5025678ms
    timer.Update(5025678.0f);

    const char *fmt = timer.GetFormattedTime();
    ASSERT_NE(nullptr, fmt);
    EXPECT_STREQ("  01:23:45.678", fmt);
}

TEST_F(SRTimerTest, FormattedTimeZero) {
    const char *fmt = timer.GetFormattedTime();
    ASSERT_NE(nullptr, fmt);
    EXPECT_STREQ("  00:00:00.000", fmt);
}

TEST_F(SRTimerTest, DirtyFlag) {
    EXPECT_TRUE(timer.IsDirty()); // Dirty on construction (via Reset-like init)

    timer.GetFormattedTime(); // Clears dirty
    EXPECT_FALSE(timer.IsDirty());

    timer.Start();
    timer.Update(16.0f);
    EXPECT_TRUE(timer.IsDirty());
}

TEST_F(SRTimerTest, NotRunningDoesNotAccumulate) {
    // Timer not started
    timer.Update(1000.0f);
    EXPECT_FLOAT_EQ(0.0f, timer.GetTime());
}

TEST_F(SRTimerTest, LongPlaySession) {
    timer.Start();
    float gameTime = 0.0f;
    for (int frame = 0; frame < 600000; ++frame) {
        timer.Update(16.67f);
        gameTime += 16.67f;
    }
    EXPECT_EQ(gameTime, timer.GetTime());
}

TEST_F(SRTimerTest, MatchesGameFloatAccumulationAt264Hz) {
    constexpr float deltaMs = 1000.0f / 264.0f;
    float gameTime = 0.0f;
    timer.Start();
    for (int frame = 0; frame < 264 * 60; ++frame) {
        gameTime += deltaMs;
        timer.Update(deltaMs);
    }
    EXPECT_EQ(gameTime, timer.GetTime());
}

TEST_F(SRTimerTest, FormatsTheSameFloatReturnedAtMillisecondBoundary) {
    timer.Start();
    timer.Update(1024.0f);
    timer.Update(0.99997f);
    EXPECT_EQ(1025.0f, timer.GetTime());
    EXPECT_STREQ("  00:00:01.025", timer.GetFormattedTime());
}
