#ifndef BML_ENGINE_H
#define BML_ENGINE_H

#include "BML/Mod.h"
#define BML_ENGINE_INTERFACE_ID "bml.engine"
#define BML_ENGINE_INTERFACE_MAJOR 1u
#define BML_ENGINE_INTERFACE_MINOR 1u
BML_BEGIN_CDECLS
#define BML_ENGINE_INTERFACE_1_0_SIZE                                                              \
    (offsetof(BML_EngineInterface, BorrowObject) + sizeof(((BML_EngineInterface *)0)->BorrowObject))
#define BML_ENGINE_INTERFACE_1_1_SIZE                                                              \
    (offsetof(BML_EngineInterface, ClearCameraFovOverride) +                                        \
     sizeof(((BML_EngineInterface *)0)->ClearCameraFovOverride))
#pragma pack(push, 8)

typedef struct BML_EngineInterface {
    BML_InterfaceHeader Header;
    int(BML_CDECL *BorrowContext)(BML_ModContextHandle context, void **outContext);
    int(BML_CDECL *ReferenceObject)(BML_ModContextHandle context, const void *object,
                                    BML_ObjectRef *out);
    int(BML_CDECL *BorrowObject)(BML_ModContextHandle context, BML_ObjectRef object,
                                 uint32_t expectedClass, void **outObject);

    // Each camera has one current override. Updates by another owner replace
    // it. Clearing or retiring an override restores the given FOV (radians)
    // only if the camera is live and still has this override's last value.
    int(BML_CDECL *SetCameraFovOverride)(BML_ModContextHandle context, BML_ObjectRef camera,
                                         float fov, float restoreFov);
    int(BML_CDECL *ClearCameraFovOverride)(BML_ModContextHandle context, BML_ObjectRef camera);
} BML_EngineInterface;

#pragma pack(pop)
BML_END_CDECLS

#endif
