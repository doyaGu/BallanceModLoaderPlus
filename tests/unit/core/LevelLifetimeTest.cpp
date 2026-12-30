#include <gtest/gtest.h>
#include "../../../mods/Common/LevelLifetime.h"

namespace {
struct Object {
    unsigned id;
    unsigned GetID() const { return id; }
};
struct Scene {
    Object objects[2]{{0}, {1}};
    unsigned generation[2]{1, 1};
    struct Ref {
        BML_ObjectRef value;
        explicit operator bool() const { return true; }
        const auto &Value() const { return value; }
    };
    Ref Reference(unsigned id) const { return {{1, id, generation[id]}}; }
    Object *GetObject(unsigned id) { return objects + id; }
};
struct Owner {
    Scene *scene;
    auto Reference(unsigned id) const { return scene->Reference(id); }
};

TEST(LevelLifetime, StopsAllStagesOnResetOrRecycledCheckpoint) {
    Scene scene;
    Owner owner{&scene};
    LevelLifetime level;
    auto valid = level.Watch(owner, &scene, &scene.objects[0], &scene.objects[1]);
    ASSERT_TRUE(valid());
    ++scene.generation[1];
    EXPECT_FALSE(valid());
    auto next = level.Watch(owner, &scene, &scene.objects[1]);
    ASSERT_TRUE(next());
    level.Reset();
    auto newer = level.Watch(owner, &scene, &scene.objects[1]);
    EXPECT_FALSE(next());
    EXPECT_TRUE(newer());
}

TEST(LevelLifetime, NeverCallsBackAfterOwnerDestruction) {
    Scene scene;
    auto valid = [&] {
        LevelLifetime level;
        return level.Watch(Owner{&scene}, &scene, &scene.objects[0]);
    }();
    EXPECT_FALSE(valid());
}
} // namespace
