#ifndef BML_TEST_LEGACY_MOD_ABI_H
#define BML_TEST_LEGACY_MOD_ABI_H

#include "BML/Interface.h"

// Bootstrap-only snapshot of the major-1 SDK, private to the ABI gate matrix.
// The fixture never emits or reads the callback payloads.
#pragma pack(push, 8)

#define BML_MOD_INTERFACE_ID "bml.mod"
#define BML_MOD_INTERFACE_MAJOR 1u

typedef uint32_t BML_GameEvent;
struct BML_RenderEvent;
struct BML_CheatEvent;
struct BML_LoadObjectEvent;
struct BML_LoadScriptEvent;
struct BML_CommandEvent;
struct BML_ConfigEvent;
struct BML_PhysicalizeEvent;
struct BML_ObjectEvent;

typedef struct BML_ModDependency {
    size_t StructSize;
    const char *Id;
    const char *MinimumVersion;
    uint32_t Optional;
} BML_ModDependency;

typedef struct BML_ModDefinition {
    size_t StructSize;
    const char *Id;
    const char *Name;
    const char *Version;
    const char *Author;
    const char *Description;
    const char *MinimumLoaderVersion;
    const BML_ModDependency *Dependencies;
    size_t DependencyCount;
    size_t DependencyStride;
} BML_ModDefinition;

typedef struct BML_ModCallbacks BML_ModCallbacks;

typedef struct BML_ModInterface {
    BML_InterfaceHeader Header;
    const BML_ModDefinition *Definition;
    const BML_ModCallbacks *Callbacks;
    int(BML_CDECL *Create)(BML_ModContextHandle context, void **outInstance);
    void(BML_CDECL *Destroy)(void *instance);
} BML_ModInterface;

#if !defined(BML_EXPORTS)
BML_MOD_ENTRY(int)
BML_GetModInterface(uint16_t majorVersion, const BML_ModInterface **outInterface);
#endif

struct BML_ModCallbacks {
    size_t StructSize;
    int(BML_CDECL *OnLoad)(void *instance, BML_ModContextHandle context);
    int(BML_CDECL *OnUnload)(void *instance, BML_ModContextHandle context);
    int(BML_CDECL *OnProcess)(void *instance, BML_ModContextHandle context);
    int(BML_CDECL *OnRender)(void *instance, BML_ModContextHandle context,
                             const BML_RenderEvent *event);
    int(BML_CDECL *OnGameEvent)(void *instance, BML_ModContextHandle context, BML_GameEvent event);
    int(BML_CDECL *OnCheatEnabled)(void *instance, BML_ModContextHandle context,
                                   const BML_CheatEvent *event);
    int(BML_CDECL *OnLoadObject)(void *instance, BML_ModContextHandle context,
                                 const BML_LoadObjectEvent *event);
    int(BML_CDECL *OnLoadScript)(void *instance, BML_ModContextHandle context,
                                 const BML_LoadScriptEvent *event);
    int(BML_CDECL *OnCommandEvent)(void *instance, BML_ModContextHandle context,
                                   const BML_CommandEvent *event);
    int(BML_CDECL *OnModifyConfig)(void *instance, BML_ModContextHandle context,
                                   const BML_ConfigEvent *event);
    int(BML_CDECL *OnPhysicalize)(void *instance, BML_ModContextHandle context,
                                  const BML_PhysicalizeEvent *event);
    int(BML_CDECL *OnUnphysicalize)(void *instance, BML_ModContextHandle context,
                                    const BML_ObjectEvent *event);
};

#pragma pack(pop)

#endif
