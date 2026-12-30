#pragma once
#include <BML/BB/Force.h>
#include <BML/BB/Recipe.hpp>

namespace BML::BB {
struct ForceOptions {
    BML_Vec3 Position{}, Direction{};
    BML_ObjectRef PositionReference{}, DirectionReference{};
    float Magnitude = 0;

    BML_BBForceOptions Borrow() const noexcept {
        return {sizeof(BML_BBForceOptions), Position,           Direction,
                PositionReference,          DirectionReference, Magnitude};
    }
};

inline TypedBehavior<void> SetForce(BML_ObjectRef target, const ForceOptions &o) {
    auto options = o.Borrow();
    return BehaviorDetail::Action(
        [&](auto *api, auto *out) { return BML_BBSetForce(api, target, &options, out); });
}

inline TypedBehavior<void> ClearForce(BML_ObjectRef target) {
    return BehaviorDetail::Action(
        [&](auto *api, auto *out) { return BML_BBClearForce(api, target, out); });
}
} // namespace BML::BB
