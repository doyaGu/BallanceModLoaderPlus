#pragma once
#include <BML/BB/Physics.h>
#include <BML/BB/Recipe.hpp>
#include <BML/BB/Force.hpp>

namespace BML::BB {
using Shape = BML_BBShape;

struct PhysicsOptions {
    float Friction = .7f, Elasticity = .4f, Mass = 1.f;
    float LinearDamping = .1f, RotationalDamping = .1f;
    bool Fixed = false, StartFrozen = false, EnableCollision = true, CalculateMassCenter = false;
    std::string CollisionGroup, CollisionSurface;
    BML_Vec3 MassCenter{}, Center{};
};

struct ImpulseOptions : ForceOptions {
    BML_ObjectRef Target{};
    bool DirectionAsPoint = false, ConstantForce = false;
};

inline Shape Sphere(float radius) {
    return {BML_BB_SPHERE, radius, {}};
}

inline Shape Convex(BML_ObjectRef mesh) {
    return {BML_BB_CONVEX, 0, mesh};
}

inline Shape Concave(BML_ObjectRef mesh) {
    return {BML_BB_CONCAVE, 0, mesh};
}

inline TypedBehavior<void> Physicalize(BML_ObjectRef target, Shape shape,
                                       const PhysicsOptions &o = {}) {
    return BehaviorDetail::Action([&](auto *api, auto *out) -> int {
        if (!Detail::IsText(o.CollisionGroup) || !Detail::IsText(o.CollisionSurface))
            return BML_ERROR_INVALID_PARAMETER;
        const BML_BBPhysicsOptions options = {sizeof options,
                                              o.Friction,
                                              o.Elasticity,
                                              o.Mass,
                                              o.LinearDamping,
                                              o.RotationalDamping,
                                              o.Fixed,
                                              o.StartFrozen,
                                              o.EnableCollision,
                                              o.CalculateMassCenter,
                                              o.CollisionGroup.c_str(),
                                              o.CollisionSurface.c_str(),
                                              o.MassCenter,
                                              o.Center};
        return BML_BBPhysicalize(api, target, shape, &options, out);
    });
}

inline TypedBehavior<void> Unphysicalize(BML_ObjectRef target) {
    return BehaviorDetail::Action(
        [&](auto *api, auto *out) { return BML_BBUnphysicalize(api, target, out); });
}

inline TypedBehavior<void> PhysicsImpulse(const ImpulseOptions &o) {
    return BehaviorDetail::Action([&](auto *api, auto *out) {
        const BML_BBImpulseOptions options = {sizeof options, o.Target, o.Borrow(),
                                              o.DirectionAsPoint, o.ConstantForce};
        return BML_BBPhysicsImpulse(api, &options, out);
    });
}

inline TypedBehavior<void> WakeUp(BML_ObjectRef target) {
    return BehaviorDetail::Action(
        [&](auto *api, auto *out) { return BML_BBWakeUp(api, target, out); });
}
} // namespace BML::BB
