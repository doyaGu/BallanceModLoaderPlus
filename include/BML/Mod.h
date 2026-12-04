/* Native Mod protocol. All borrowed records are valid only for the current
 * call. Tables and metadata returned by the Mod remain immutable while loaded.
 * See docs/design/native-mod-api.md for ownership and evolution rules. */
#ifndef BML_MOD_H
#define BML_MOD_H

#include "BML/Events.h"
#include "BML/Interface.h"
#include "BML/Types.h"

BML_BEGIN_CDECLS
#define BML_MOD_DEPENDENCY_1_0_SIZE                                                                \
    (offsetof(BML_ModDependency, Optional) + sizeof(((BML_ModDependency *)0)->Optional))
#define BML_MOD_DEPENDENCY_INIT {.StructSize = sizeof(BML_ModDependency)}
#define BML_MOD_DEFINITION_1_0_SIZE                                                                \
    (offsetof(BML_ModDefinition, DependencyStride) +                                               \
     sizeof(((BML_ModDefinition *)0)->DependencyStride))
#define BML_MOD_DEFINITION_INIT {.StructSize = sizeof(BML_ModDefinition)}
#define BML_MOD_INTERFACE_2_0_SIZE                                                                 \
    (offsetof(BML_ModInterfaceV2, Destroy) + sizeof(((BML_ModInterfaceV2 *)0)->Destroy))
#define BML_RENDER_EVENT_1_0_SIZE                                                                  \
    (offsetof(BML_RenderEvent, Flags) + sizeof(((BML_RenderEvent *)0)->Flags))
#define BML_RENDER_EVENT_INIT {.StructSize = sizeof(BML_RenderEvent)}
#define BML_MOD_CALLBACKS_2_0_SIZE                                                                 \
    (offsetof(BML_ModCallbacksV2, OnRender) + sizeof(((BML_ModCallbacksV2 *)0)->OnRender))
#define BML_MOD_CALLBACKS_INIT {.StructSize = sizeof(BML_ModCallbacksV2)}
#define BML_MOD_INFO_1_0_SIZE                                                                      \
    (offsetof(BML_ModInfo, Diagnostic) + sizeof(((BML_ModInfo *)0)->Diagnostic))
#define BML_MOD_INFO_INIT {.StructSize = sizeof(BML_ModInfo)}
#define BML_MOD_CONTEXT_INTERFACE_1_0_SIZE                                                         \
    (offsetof(BML_ModContextInterface, ResourceExists) +                                           \
     sizeof(((BML_ModContextInterface *)0)->ResourceExists))
#pragma pack(push, 8)
#define BML_MOD_INTERFACE_ID "bml.mod.v2"
#define BML_MOD_CONTEXT_INTERFACE_ID "bml.mod.context"
#define BML_MOD_INTERFACE_MAJOR 2u
#define BML_MOD_CONTEXT_INTERFACE_MAJOR 1u
#define BML_MOD_DIRECTORY_ROOT 5u

// Directory ids for BML_ModContextInterface::GetDirectory. ROOT selects the
// calling Mod's installation; the loader directories keep their existing ids.
typedef enum BML_LoaderDirectory {
    BML_DIR_WORKING = 0,
    BML_DIR_TEMP = 1,
    BML_DIR_GAME = 2,
    BML_DIR_LOADER = 3,
    BML_DIR_CONFIG = 4,
} BML_LoaderDirectory;

#define BML_MOD_KIND_UNKNOWN 0u
#define BML_MOD_KIND_NATIVE 1u
#define BML_MOD_KIND_SCRIPT 2u
#define BML_MOD_STATE_NOT_FOUND 0u
#define BML_MOD_STATE_REGISTERED 1u
#define BML_MOD_STATE_LOADED 2u
#define BML_MOD_STATE_FAILED 3u
#define BML_LOG_INFO 0u
#define BML_LOG_WARN 1u
#define BML_LOG_ERROR 2u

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

typedef struct BML_ModCallbacksV2 BML_ModCallbacksV2;

typedef struct BML_ModInterfaceV2 {
    BML_InterfaceHeader Header;
    const BML_ModDefinition *Definition;
    const BML_ModCallbacksV2 *Callbacks;
    int(BML_CDECL *Create)(BML_ModContextHandle context, void **outInstance);
    void(BML_CDECL *Destroy)(void *instance);
} BML_ModInterfaceV2;

#if !defined(BML_EXPORTS)
BML_MOD_ENTRY(int)
BML_GetModInterface(uint16_t majorVersion, const BML_ModInterfaceV2 **outInterface);
#endif

typedef struct BML_RenderEvent {
    size_t StructSize;
    uint32_t Flags;
} BML_RenderEvent;

struct BML_ModCallbacksV2 {
    size_t StructSize;
    int(BML_CDECL *OnLoad)(void *instance, BML_ModContextHandle context);
    int(BML_CDECL *OnUnload)(void *instance, BML_ModContextHandle context);
    int(BML_CDECL *OnProcess)(void *instance, BML_ModContextHandle context);
    int(BML_CDECL *OnRender)(void *instance, BML_ModContextHandle context,
                             const BML_RenderEvent *event);
};

typedef struct BML_ModInfo {
    size_t StructSize;
    BML_ModHandle Handle;
    uint32_t Kind;
    uint32_t State;
    const BML_ModDefinition *Definition;
    const char *Diagnostic;
} BML_ModInfo;

typedef int(BML_CDECL *BML_ModVisitor)(void *userData, const BML_ModInfo *info);

typedef struct BML_ModContextInterface {
    BML_InterfaceHeader Header;
    int(BML_CDECL *GetOwner)(BML_ModContextHandle context, BML_ModHandle *outMod);
    int(BML_CDECL *ReadMod)(BML_ModContextHandle context, BML_ModHandle mod, BML_ModVisitor visitor,
                            void *userData);
    int(BML_CDECL *FindMod)(BML_ModContextHandle context, const char *id, BML_ModHandle *outMod);
    int(BML_CDECL *VisitMods)(BML_ModContextHandle context, BML_ModVisitor visitor, void *userData);
    int(BML_CDECL *Log)(BML_ModContextHandle context, uint32_t level, const char *message,
                        size_t length);
    int(BML_CDECL *GetDirectory)(BML_ModContextHandle context, uint32_t directory, char *buffer,
                                 size_t capacity, size_t *required);
    int(BML_CDECL *GetResourcePath)(BML_ModContextHandle context, const char *relativePath,
                                    char *buffer, size_t capacity, size_t *required);
    int(BML_CDECL *ReadResource)(BML_ModContextHandle context, const char *relativePath,
                                 void *buffer, size_t capacity, size_t *required);
    int(BML_CDECL *ResourceExists)(BML_ModContextHandle context, const char *relativePath,
                                   uint32_t *outExists);
} BML_ModContextInterface;

#pragma pack(pop)
BML_END_CDECLS

#endif
