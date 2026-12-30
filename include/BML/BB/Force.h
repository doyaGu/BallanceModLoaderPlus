#pragma once
#include <BML/BB/Recipe.h>

BML_BEGIN_CDECLS
#pragma pack(push, 8)

typedef struct BML_BBForceOptions {
    size_t StructSize;
    BML_Vec3 Position, Direction;
    BML_ObjectRef PositionReference, DirectionReference;
    float Magnitude;
} BML_BBForceOptions;

#pragma pack(pop)

static inline BML_BehaviorGuid BML_CDECL BML_BBForceGuid(void) {
    const BML_BehaviorGuid guid = {0x56e20c57, 0x0b926068};
    return guid;
}

static inline void BML_CDECL BML_BBForcePins(const BML_BBForceOptions *o,
                                             BML_BehaviorValue pins[5]) {
    const BML_BehaviorValue values[] = {
        {BML_BehaviorVec3Type(), &o->Position, sizeof o->Position},
        {BML_BehaviorObjectType(), &o->PositionReference, sizeof o->PositionReference},
        {BML_BehaviorVec3Type(), &o->Direction, sizeof o->Direction},
        {BML_BehaviorObjectType(), &o->DirectionReference, sizeof o->DirectionReference},
        {BML_BehaviorFloatType(), &o->Magnitude, sizeof o->Magnitude}};
    for (unsigned i = 0; i < 5; ++i)
        pins[i] = values[i];
}

static inline int BML_CDECL BML_BBSetForce(const BML_BehaviorInterface *api, BML_ObjectRef target,
                                           const BML_BBForceOptions *o, BML_BehaviorRequest *out) {
    if (!o || o->StructSize < sizeof(*o)) {
        BML_BehaviorRequest empty = {0};
        if (out)
            *out = empty;
        return BML_ERROR_INVALID_PARAMETER;
    }
    BML_BehaviorValue pins[5];
    BML_BBForcePins(o, pins);
    return BML_BBTargeted(api, BML_BBForceGuid(), target, 0, NULL, 0, pins, 5, out);
}

static inline int BML_CDECL BML_BBClearForce(const BML_BehaviorInterface *api, BML_ObjectRef target,
                                             BML_BehaviorRequest *out) {
    return BML_BBTargeted(api, BML_BBForceGuid(), target, 1, NULL, 0, NULL, 0, out);
}

BML_END_CDECLS
