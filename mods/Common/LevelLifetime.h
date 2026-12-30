#pragma once

#include "CheckedObject.h"
#include <memory>

// Game-thread timers can outlive a level even when CK reuses the same tables.
class LevelLifetime {
    std::shared_ptr<int> epoch;

public:
    void Reset() { epoch.reset(); }

    template<class Owner, class Scene, class... T>
    auto Watch(Owner owner, Scene *scene, T *...objects) {
        if (!epoch)
            epoch = std::make_shared<int>();
        return [level = std::weak_ptr<int>(epoch), owner, scene,
                ...refs = CheckedObject<T>(owner, objects)] {
            return !level.expired() && (... && (refs.Get(owner, scene) != nullptr));
        };
    }
};
