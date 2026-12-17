#include "../../../mods/Common/CheckedObject.h"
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


namespace {
struct Camera {
    unsigned GetID() { return 17; }
};
struct Scene {
    BML_ObjectRef ref{1, 91, 3};
    Camera *camera = nullptr;
    int lookups = 0;
    explicit operator bool() const { return ref.Domain != 0; }
    const BML_ObjectRef &Value() const { return ref; }
    const Scene &Reference(unsigned id) const {
        EXPECT_EQ(17u, id);
        return *this;
    }
    Camera *GetObject(unsigned id) {
        EXPECT_EQ(17u, id);
        ++lookups;
        return camera;
    }
};
}

TEST(DynamicFov, NeverTouchesDeletedOrRecycledCamera) {
    Scene scene;
    Camera original, replacement;
    scene.camera = &original;
    CheckedObject<Camera> handle(scene, scene.camera);
    EXPECT_EQ(&original, handle.Get(scene, &scene));
    scene.camera = nullptr;
    scene.ref = {};
    EXPECT_EQ(nullptr, handle.Get(scene, &scene));
    scene.camera = &replacement;
    for (auto other : {BML_ObjectRef{1, 91, 4}, BML_ObjectRef{1, 92, 3}, BML_ObjectRef{2, 91, 3}}) {
        scene.ref = other;
        EXPECT_EQ(nullptr, handle.Get(scene, &scene));
    }
    EXPECT_EQ(1, scene.lookups);
    EXPECT_EQ(&replacement, CheckedObject<Camera>(scene, scene.camera).Get(scene, &scene));
}
