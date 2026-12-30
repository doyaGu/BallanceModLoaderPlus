#pragma once
#include <BML/BB/Force.h>
#include <BML/BB/Recipe.h>
#include <float.h>
#include <string.h>

BML_BEGIN_CDECLS
#pragma pack(push, 8)

#define BML_BB_CONVEX 0u
#define BML_BB_SPHERE 1u
#define BML_BB_CONCAVE 2u

typedef struct BML_BBShape {
    uint32_t Kind;
    float Radius;
    BML_ObjectRef Mesh;
} BML_BBShape;

typedef struct BML_BBPhysicsOptions {
    size_t StructSize;
    float Friction, Elasticity, Mass, LinearDamping, RotationalDamping;
    uint32_t Fixed, StartFrozen, EnableCollision, CalculateMassCenter;
    const char *CollisionGroup, *CollisionSurface;
    BML_Vec3 MassCenter, Center;
} BML_BBPhysicsOptions;

typedef struct BML_BBImpulseOptions {
    size_t StructSize;
    BML_ObjectRef Target;
    BML_BBForceOptions Force;
    uint32_t DirectionAsPoint, ConstantForce;
} BML_BBImpulseOptions;

#pragma pack(pop)

static inline int BML_CDECL BML_BBWakeUp(const BML_BehaviorInterface *api, BML_ObjectRef target,
                                         BML_BehaviorRequest *out) {
    const BML_BehaviorGuid guid = {0x38b851b5, 0x72ca74ac};
    return BML_BBTargeted(api, guid, target, 0, NULL, 0, NULL, 0, out);
}

static inline int BML_CDECL BML_BBPhysicsImpulse(const BML_BehaviorInterface *api,
                                                 const BML_BBImpulseOptions *o,
                                                 BML_BehaviorRequest *out) {
    const BML_BehaviorGuid guid = {0x0c7e39bb, 0x16db20d5};
    if (!o || o->StructSize < sizeof *o || o->Force.StructSize < sizeof o->Force) {
        BML_BehaviorRequest empty = {0};
        if (out)
            *out = empty;
        return BML_ERROR_INVALID_PARAMETER;
    }
    const BML_BehaviorValue settings[] = {
        {BML_BehaviorBoolType(), &o->DirectionAsPoint, sizeof o->DirectionAsPoint},
        {BML_BehaviorBoolType(), &o->ConstantForce, sizeof o->ConstantForce}};
    BML_BehaviorValue pins[5];
    BML_BBForcePins(&o->Force, pins);
    return BML_BBTargeted(api, guid, o->Target, 0, settings, 2, pins, 5, out);
}

static inline BML_BehaviorGuid BML_CDECL BML_BBPhysicalizeGuid(void) {
    const BML_BehaviorGuid guid = {0x7522370e, 0x37ec15ec};
    return guid;
}

static inline int BML_CDECL BML_BBPhysicalize(const BML_BehaviorInterface *api,
                                              BML_ObjectRef target, BML_BBShape shape,
                                              const BML_BBPhysicsOptions *o,
                                              BML_BehaviorRequest *out) {
    const BML_BBPhysicsOptions defaults = {
        sizeof(BML_BBPhysicsOptions), .7f, .4f, 1.f, .1f, .1f, 0, 0, 1, 0, "", "", {0}, {0}};
    if (!o)
        o = &defaults;
    if (o->StructSize < sizeof *o || !o->CollisionGroup || !o->CollisionSurface ||
        shape.Kind > BML_BB_CONCAVE ||
        (shape.Kind == BML_BB_SPHERE ? !(shape.Radius > 0 && shape.Radius <= FLT_MAX)
                                     : !shape.Mesh.Domain)) {
        BML_BehaviorRequest empty = {0};
        if (out)
            *out = empty;
        return BML_ERROR_INVALID_PARAMETER;
    }
    // These settings count shapes. The CK callback rebuilds the geometry
    // inputs after the counts have been installed.
    const int32_t convex = shape.Kind == BML_BB_CONVEX, ball = shape.Kind == BML_BB_SPHERE,
                  concave = shape.Kind == BML_BB_CONCAVE;
    const BML_BehaviorValue settings[] = {
        {BML_BehaviorIntType(), &convex, sizeof convex},
        {BML_BehaviorIntType(), &ball, sizeof ball},
        {BML_BehaviorIntType(), &concave, sizeof concave},
        {BML_BehaviorVec3Type(), &o->MassCenter, sizeof o->MassCenter}};
    BML_BehaviorValue pins[] = {
        {BML_BehaviorBoolType(), &o->Fixed, sizeof o->Fixed},
        {BML_BehaviorFloatType(), &o->Friction, sizeof o->Friction},
        {BML_BehaviorFloatType(), &o->Elasticity, sizeof o->Elasticity},
        {BML_BehaviorFloatType(), &o->Mass, sizeof o->Mass},
        {BML_BehaviorStringType(), o->CollisionGroup, strlen(o->CollisionGroup)},
        {BML_BehaviorBoolType(), &o->StartFrozen, sizeof o->StartFrozen},
        {BML_BehaviorBoolType(), &o->EnableCollision, sizeof o->EnableCollision},
        {BML_BehaviorBoolType(), &o->CalculateMassCenter, sizeof o->CalculateMassCenter},
        {BML_BehaviorFloatType(), &o->LinearDamping, sizeof o->LinearDamping},
        {BML_BehaviorFloatType(), &o->RotationalDamping, sizeof o->RotationalDamping},
        {BML_BehaviorStringType(), o->CollisionSurface, strlen(o->CollisionSurface)},
        {BML_BehaviorVec3Type(), &o->Center, sizeof o->Center},
        {BML_BehaviorFloatType(), &shape.Radius, sizeof shape.Radius}};
    if (!ball) {
        const BML_BehaviorValue mesh = {BML_BehaviorObjectType(), &shape.Mesh, sizeof shape.Mesh};
        pins[11] = mesh;
    }
    return BML_BBTargeted(api, BML_BBPhysicalizeGuid(), target, 0, settings, 4, pins,
                          ball ? 13 : 12, out);
}

static inline int BML_CDECL BML_BBUnphysicalize(const BML_BehaviorInterface *api,
                                                BML_ObjectRef target, BML_BehaviorRequest *out) {
    return BML_BBTargeted(api, BML_BBPhysicalizeGuid(), target, 1, NULL, 0, NULL, 0, out);
}

BML_END_CDECLS
