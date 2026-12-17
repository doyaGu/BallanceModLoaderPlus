#include <gtest/gtest.h>
#include "../../../mods/DynamicFov/FovAdjustment.h"

TEST(DynamicFov, InvalidViewportAndFrameDeltaNeverDivideByZero) {
    FovAdjustment adjustment;
    float result = 2;
    EXPECT_FALSE(adjustment.Update(800, 0, 10, 16, 1, true, result));
    EXPECT_EQ(2, result);
    EXPECT_FALSE(adjustment.Restore(2, result));
    for (float dt : {0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN()}) {
        ASSERT_TRUE(adjustment.Update(800, 600, 10, dt, 1.3f, true, result));
        EXPECT_FLOAT_EQ(1, result);
    }
}

TEST(DynamicFov, RestoresBaselineOnceAndPreservesOtherControllers) {
    FovAdjustment adjustment;
    float result;
    ASSERT_TRUE(adjustment.Update(800, 600, 100, 16, 1, true, result));
    EXPECT_GT(result, 1);
    EXPECT_TRUE(adjustment.Restore(result, result));
    EXPECT_FLOAT_EQ(1, result);
    EXPECT_FALSE(adjustment.Restore(result, result));
    ASSERT_TRUE(adjustment.Update(800, 600, 100, 16, 1, true, result));
    EXPECT_FALSE(adjustment.Restore(0.8f, result));
}
