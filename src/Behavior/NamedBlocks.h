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

    template <class Node> bool BindInputs(Node &node) const {
        return node.Text(0, File) && node.Text(1, MasterName) && node.Pin(2, FilterClass) &&
               node.Pin(3, AddToScene) && node.Pin(4, ReuseMeshes) && node.Pin(5, ReuseMaterials);
    }
};

struct Block;
// Inputs use CK-native text. The block owns the returned array.
int ExecuteLoad(Block &block, const LoadOptions &options, XObjectArray *&objects, CKObject *&master);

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
