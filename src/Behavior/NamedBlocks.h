#pragma once
#include "BML/Behavior.h"
#include "CKAll.h"

namespace BML::NamedBlocks {
struct Force {
    float Position[3], Direction[3];
    CK3dEntity *PositionReference, *DirectionReference;
    float Magnitude;
};

struct LoadOptions {
    const char *File, *MasterName;
    int32_t FilterClass;
    uint32_t AddToScene, ReuseMeshes, ReuseMaterials, Dynamic, Rename;
};


using Visitor = int(BML_CDECL *)(void *, BML_ObjectRef, const BML_ObjectRef *, size_t);
int SetForce(BML_ModContextHandle owner, CK3dEntity *target, const Force *options);
int ClearForce(BML_ModContextHandle owner, CK3dEntity *target);
void RenameLoadedObjects(CKContext *ck, XObjectArray &objects);
int Load(BML_ModContextHandle owner, const LoadOptions *options, Visitor visitor, void *data);
void Process(CKContext *context) noexcept;
void ObjectsToBeDeleted(CKContext *context, const CK_ID *ids, int count) noexcept;
void Retire(BML_ModContextHandle owner) noexcept;
void Reset(CKContext *context) noexcept;
} // namespace BML::NamedBlocks
