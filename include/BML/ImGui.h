#ifndef BML_IMGUI_H
#define BML_IMGUI_H

#include "BML/Mod.h"
#define BML_IMGUI_INTERFACE_ID "bml.imgui"
#define BML_IMGUI_INTERFACE_MAJOR 1u
#define BML_IMGUI_INTERFACE_MINOR 1u
BML_BEGIN_CDECLS
#define BML_IMGUI_DEFERRED_DRAW_COMMAND_1_0_SIZE                                                   \
    (offsetof(BML_ImGuiDeferredDrawCommand, Release) +                                             \
     sizeof(((BML_ImGuiDeferredDrawCommand *)0)->Release))
#define BML_IMGUI_DEFERRED_DRAW_COMMAND_INIT {.StructSize = sizeof(BML_ImGuiDeferredDrawCommand)}
#define BML_IMGUI_INTERFACE_1_0_SIZE                                                               \
    (offsetof(BML_ImGuiInterface, AddButtonImage) +                                                \
     sizeof(((BML_ImGuiInterface *)0)->AddButtonImage))
#define BML_IMGUI_INTERFACE_1_1_SIZE                                                               \
    (offsetof(BML_ImGuiInterface, AddDeferredDrawCommand) +                                        \
     sizeof(((BML_ImGuiInterface *)0)->AddDeferredDrawCommand))
#pragma pack(push, 8)

typedef void(BML_CDECL *BML_ImGuiDeferredDrawCallback)(void *userData, const void *drawList,
                                                       const void *drawCmd);
typedef void(BML_CDECL *BML_ImGuiDeferredDrawRelease)(void *userData);

typedef struct BML_ImGuiDeferredDrawCommand {
    size_t StructSize;
    BML_ImGuiDeferredDrawCallback Callback;
    void *UserData;
    BML_ImGuiDeferredDrawRelease Release;
} BML_ImGuiDeferredDrawCommand;

typedef struct BML_ImGuiInterface {
    BML_InterfaceHeader Header;
    int(BML_CDECL *BorrowContext)(BML_ModContextHandle context, void **outContext);
    int(BML_CDECL *AddButtonImage)(BML_ModContextHandle context, void *drawList, BML_Vec2 position,
                                   uint32_t kind, int32_t state, const char *text,
                                   BML_Vec2 textAlignment);
    /* Added in 1.1 */
    int(BML_CDECL *BorrowContextForFrame)(BML_ModContextHandle context, BML_UiFrame frame,
                                          void **outContext);
    int(BML_CDECL *AddButtonImageForFrame)(BML_ModContextHandle context, BML_UiFrame frame,
                                           void *drawList, BML_Vec2 position, uint32_t kind,
                                           int32_t state, const char *text,
                                           BML_Vec2 textAlignment);
    int(BML_CDECL *AddDeferredDrawCommand)(BML_ModContextHandle context, BML_UiFrame frame,
                                           void *drawList,
                                           const BML_ImGuiDeferredDrawCommand *command);
} BML_ImGuiInterface;

#pragma pack(pop)
BML_END_CDECLS

#endif
