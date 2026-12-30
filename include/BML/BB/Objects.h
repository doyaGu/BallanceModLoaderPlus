#pragma once
#include <BML/Behavior.h>
#include <string.h>

BML_BEGIN_CDECLS
#pragma pack(push, 8)

typedef struct BML_BBLoadOptions {
    size_t StructSize;
    const char *File, *MasterName;
    int32_t FilterClass;
    uint32_t AddToScene, ReuseMeshes, ReuseMaterials, Dynamic, Rename;
} BML_BBLoadOptions;

#pragma pack(pop)

// Object-array output carries ordered BML_ObjectRef values, never a CK container.
// This factory keeps raw Outputs so both C callers and erasing SDK clients can read them.
static inline int BML_CDECL BML_BBLoadObjectEx(const BML_BehaviorInterface *api,
                                               const BML_BBLoadOptions *o,
                                               BML_BehaviorRequest *out) {
    BML_BehaviorRequest req = {0};
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = req;
    if (!o || o->StructSize < sizeof(*o) || !o->File || !*o->File || !o->MasterName)
        return BML_ERROR_INVALID_PARAMETER;
    int rc = BML_BehaviorCheck(api);
    if (rc)
        return rc;
    const BML_BehaviorGuid prototype = {0x7bd977d7, 0x26396c0c};
    const BML_BehaviorValue dynamic = {BML_BehaviorBoolType(), &o->Dynamic, sizeof o->Dynamic};
    const BML_BehaviorValue rename = {BML_BehaviorBoolType(), &o->Rename, sizeof o->Rename};
    const BML_BehaviorValue pins[] = {
        {BML_BehaviorStringType(), o->File, strlen(o->File)},
        {BML_BehaviorStringType(), o->MasterName, strlen(o->MasterName)},
        {BML_BehaviorClassIdType(), &o->FilterClass, sizeof o->FilterClass},
        {BML_BehaviorBoolType(), &o->AddToScene, sizeof o->AddToScene},
        {BML_BehaviorBoolType(), &o->ReuseMeshes, sizeof o->ReuseMeshes},
        {BML_BehaviorBoolType(), &o->ReuseMaterials, sizeof o->ReuseMaterials}};
    req.StructSize = sizeof(req);
    rc = api->CreateBlock(prototype, &req.Description);
    if (rc)
        return rc;
    rc = api->SetSetting(req.Description, BML_BehaviorIndex(0), &dynamic);
    if (!rc)
        rc = api->SetSetting(req.Description, BML_BehaviorName("Rename"), &rename);
    for (unsigned i = 0; !rc && i < 6; ++i)
        rc = api->SetPin(req.Description, BML_BehaviorIndex(i), &pins[i]);
    if (rc)
        api->Release(0, req.Description);
    else
        *out = req;
    return rc;
}

static inline int BML_CDECL BML_BBLoadObjectNamed(const BML_BehaviorInterface *api,
                                                  const char *file, const char *masterName,
                                                  BML_BehaviorRequest *out) {
    const BML_BBLoadOptions o = {sizeof(o), file, masterName, 41, 1, 1, 1, 1, 0};
    return BML_BBLoadObjectEx(api, &o, out);
}

static inline int BML_CDECL BML_BBLoadObject(const BML_BehaviorInterface *api, const char *file,
                                             BML_BehaviorRequest *out) {
    return BML_BBLoadObjectNamed(api, file, "", out);
}

static inline int BML_CDECL BML_BBReadLoadResult(const BML_BehaviorInterface *api,
                                                 BML_ModContextHandle ctx,
                                                 BML_BehaviorHandle result,
                                                 BML_ObjectRef *mainObject, BML_ObjectRef *objects,
                                                 size_t *count) {
    if (!mainObject || !count || (objects && *count > SIZE_MAX / sizeof(*objects)))
        return BML_ERROR_INVALID_PARAMETER;
    int rc = BML_BehaviorCheck(api);
    if (rc)
        return rc;
    BML_ObjectRef main = {0};
    size_t size = sizeof main;
    rc = api->GetOutput(ctx, result, BML_BehaviorIndex(1), BML_BehaviorObjectType(), &main, &size);
    if (rc || size != sizeof main)
        return rc ? rc : BML_ERROR_TYPE_MISMATCH;
    size = objects ? *count * sizeof(*objects) : 0;
    rc = api->GetOutput(ctx, result, BML_BehaviorIndex(0), BML_BehaviorObjectArrayType(), objects,
                        &size);
    if (rc && rc != BML_ERROR_BUFFER_TOO_SMALL)
        return rc;
    if (size % sizeof(*objects))
        return BML_ERROR_TYPE_MISMATCH;
    *count = size / sizeof(*objects);
    if (!rc)
        *mainObject = main;
    return rc;
}

BML_END_CDECLS
