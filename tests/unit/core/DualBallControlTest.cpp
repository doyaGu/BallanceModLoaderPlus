#include <gtest/gtest.h>
#include <algorithm>
#include <vector>
#include "../../../mods/DualBallControl/BallSwitch.h"

TEST(DualBallControl, CommitRollsBackOnlyCompletedStages) {
    for (int fail = 1; fail <= 5; ++fail) {
        int step = 0;
        int restores = 0;
        auto advance = [&] { return ++step != fail; };
        const bool ok = BallSwitch::Commit(advance, advance, advance, advance,
            [&](bool released, bool swapped) {
                ++restores;
                EXPECT_EQ(fail >= 3, released);
                EXPECT_EQ(fail == 4, swapped);
            });
        EXPECT_EQ(fail == 5, ok);
        EXPECT_EQ(fail == 1 || ok ? 0 : 1, restores);
        EXPECT_EQ((std::min)(4, fail), step);
    }
}

TEST(DualBallControl, TransformFailureRestoresCameraAndAllowsRetry) {
    BallSwitch state;
    int suspends = 0, transforms = 0, resumes = 0;
    auto tick = [&](unsigned now) {
        state.Advance(now, 16, [&] { ++suspends; return true; },
                      [&] { ++transforms; return false; },
                      [](float) { ADD_FAILURE(); return true; }, [&] { ++resumes; });
    };
    state.Begin(10);
    state.Begin(11);
    tick(11);
    EXPECT_EQ(0, suspends);
    tick(12);
    tick(12);
    EXPECT_EQ(1, suspends);
    EXPECT_EQ(0, transforms);
    tick(13);
    EXPECT_EQ(1, transforms);
    EXPECT_EQ(1, resumes);
    EXPECT_TRUE(state.Idle());
    state.Begin(14);
    EXPECT_FALSE(state.Idle());
}

TEST(DualBallControl, LevelChangeInvalidatesDelayedWorkAndCancelsOnce) {
    BallSwitch state;
    const auto old = state.Generation();
    state.Begin(1);
    int resumes = 0;
    auto resume = [&] { ++resumes; };
    auto tick = [&](unsigned now) {
        state.Advance(now, 16, [] { return true; }, [] { ADD_FAILURE(); return false; },
                      [](float) { ADD_FAILURE(); return false; }, resume);
    };
    tick(3);
    state.Cancel(resume);
    state.Reset();
    tick(4);
    state.Cancel(resume);
    EXPECT_TRUE(state.Idle());
    EXPECT_EQ(1, resumes);
    EXPECT_NE(old, state.Generation());
}

TEST(DualBallControl, CameraFinishesAndResumesEvenWithInvalidDelta) {
    for (float delta : {100.0f, 0.0f}) {
        BallSwitch state;
        int resumes = 0;
        std::vector<float> progress;
        state.Begin(0);
        for (unsigned tick = 1; tick <= 7; ++tick)
            state.Advance(tick, delta, [] { return true; }, [] { return true; },
                          [&](float p) { progress.push_back(p); return true; }, [&] { ++resumes; });
        EXPECT_EQ(1, resumes);
        EXPECT_TRUE(state.Idle());
        ASSERT_FALSE(progress.empty());
        EXPECT_FLOAT_EQ(0, progress.back());
        if (delta > 0) {
            ASSERT_EQ(3u, progress.size());
            EXPECT_FLOAT_EQ(1, progress[0]);
            EXPECT_FLOAT_EQ(0.125f, progress[1]);
        }
    }
}

TEST(DualBallControl, MissingCameraDuringInterpolationRestoresTracking) {
    BallSwitch state;
    state.Begin(1);
    int resumes = 0;
    for (unsigned tick = 2; tick <= 6; ++tick)
        state.Advance(tick, 16, [] { return true; }, [] { return true; },
                      [](float) { return false; }, [&] { ++resumes; });
    EXPECT_TRUE(state.Idle());
    EXPECT_EQ(1, resumes);
}
