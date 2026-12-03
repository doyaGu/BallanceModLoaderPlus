// Pure C ABI for reading the game's objects. The type-safe C++ facade lives
// in Scene.hpp; this header provides the binary contract only.
//
// Interface.h explains the header, the version rules, BML_IFACE_HAS, and how a
// name is written into a fixed-capacity buffer. Every function here runs on the
// calling thread and touches Virtools objects, so every one of them answers
// BML_ERROR_WRONG_THREAD when called from any other thread than the game thread.
//
// Each read fills its out parameter only when it answers BML_OK, and answers
// BML_ERROR_INVALID_PARAMETER for a null argument or BML_ERROR_FAIL before the
// loader has loaded its mods.
//
// An ObjectRef is not a CKObject pointer. It is a slot plus a generation counter
// the loader hands out, described in Types.h, and it is deliberately unforgeable,
// so a reference to a deleted object fails cleanly with BML_ERROR_OBJECT_INVALID
// instead of resolving to freed memory. A ref with Domain == 0 is null.
//
// Watch the two distinct failure modes on the Find functions: a name that matches
// nothing still returns BML_OK and writes a null ref, because "absent" is an
// answer rather than an error. Check out.Domain, not just the status.
#ifndef BML_SCENE_H
#define BML_SCENE_H

#include "BML/Interface.h"
#include "BML/Types.h"
#include "BML/Mod.h"

BML_BEGIN_CDECLS

#pragma pack(push, 8)

#define BML_OBJECT_HIDE 0u
#define BML_OBJECT_SHOW 1u
#define BML_OBJECT_HIERARCHICAL_HIDE 2u
#define BML_SCENE_INTERFACE_ID "bml.scene"
#define BML_SCENE_INTERFACE_MAJOR 1
#define BML_SCENE_INTERFACE_MINOR 2

// Capacity of the Name buffer below, terminator included.
#define BML_SCENE_NAME_CAPACITY 128u

// Id is the CK_ID and ClassId is the CK_CLASSID. Name is always terminated and
// holds at most BML_SCENE_NAME_CAPACITY - 1 characters; NameLength is how long the
// object's name actually is, so a name longer than that is detectable rather than
// silently short. Visible and Dynamic are 0 or 1.
//
// These are C structs and have no default member initializers: zero them with
// BML_SceneObjectInfo info = {0} in C, or with ObjectInfo info{} in C++.
typedef struct BML_SceneObjectInfo {
    int Id;
    int ClassId;
    char Name[BML_SCENE_NAME_CAPACITY];
    int NameLength;
    int Visible;
    int Dynamic;
} BML_SceneObjectInfo;

// Position and Scale are local to the parent, matching CK3dEntity::GetPosition and
// GetScale with no reference frame argument. Parent is null at the root.
typedef struct BML_SceneEntityTransform {
    BML_Vec3 Position;
    BML_Vec3 Scale;
    BML_ObjectRef Parent;
    int ChildCount;
} BML_SceneEntityTransform;

typedef struct BML_SceneInterface {
    BML_InterfaceHeader Header;

    // Answers BML_ERROR_OBJECT_INVALID when the reference is stale.
    int (BML_CDECL *ReadObject)(BML_ObjectRef object, BML_SceneObjectInfo *out);

    // Answers BML_ERROR_OBJECT_INVALID when the reference is stale and also when it
    // resolves to an object that is not a CK3dEntity.
    int (BML_CDECL *ReadEntityTransform)(BML_ObjectRef object, BML_SceneEntityTransform *out);

    // Looks up by name across every class, like CKContext::GetObjectByName. Writes
    // a null ref and still answers BML_OK when nothing matches.
    int (BML_CDECL *FindObject)(const char *name, BML_ObjectRef *out);

    // classId is a CK_CLASSID, for example CKCID_3DOBJECT to find a 3D object.
    // Writes a null ref and still answers BML_OK when nothing matches.
    int (BML_CDECL *FindObjectOfClass)(const char *name, int classId,
                                       BML_ObjectRef *out);
    int (BML_CDECL *SetIC)(BML_ModContextHandle, BML_ObjectRef, uint32_t hierarchy);
    int (BML_CDECL *RestoreIC)(BML_ModContextHandle, BML_ObjectRef, uint32_t hierarchy);
    int (BML_CDECL *Show)(BML_ModContextHandle, BML_ObjectRef,
        uint32_t option, uint32_t hierarchy);
    /* Added in 1.2: scene render operations. */
    int (BML_CDECL *SkipNextRender)(BML_ModContextHandle);
    int (BML_CDECL *SetWidescreenAdjustment)(BML_ModContextHandle, uint32_t enabled);
} BML_SceneInterface;

#pragma pack(pop)

BML_END_CDECLS

#endif // BML_SCENE_H
