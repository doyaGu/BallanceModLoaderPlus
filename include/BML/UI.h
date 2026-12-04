// Pure C ABI for the loader's HUD state, ingame message list, and published UI
// input capture snapshot. Menu open/close lives in ModMenu.h; render skip and
// widescreen adjustment live in Scene.h. The type-safe C++ facade lives in
// HUD.hpp; this header provides the binary contract only.
//
// Interface.h explains the header, the version rules, and BML_IFACE_HAS. Every
// function here runs on the game thread and answers BML_ERROR_WRONG_THREAD when
// called from any other thread.
#ifndef BML_UI_H
#define BML_UI_H

#include "BML/Interface.h"
#include "BML/Mod.h"

BML_BEGIN_CDECLS

#pragma pack(push, 8)

#define BML_UI_INTERFACE_ID "bml.ui.v2"
#define BML_UI_INTERFACE_MAJOR 2
#define BML_UI_INTERFACE_MINOR 0

// Bits accepted by SetHUDMode, SetHUDElementOverride, ClearHUDElementOverride,
// and reported by ReadHUDState.
typedef enum BML_UIHUDElement {
    BML_UI_HUD_TITLE = 1,
    BML_UI_HUD_FPS = 2,
    BML_UI_HUD_SR = 4,
    BML_UI_HUD_ELEMENT_FORCE_32BIT = 0x7fffffff
} BML_UIHUDElement;

// ConfiguredMode reports the persistent ShowTitle / ShowFPS / ShowSRTimer
// configuration bits. EffectiveMode reports the live visibility after applying
// active per-owner temporary overrides (and level gating for SR timer).
typedef struct BML_UIHUDState {
    size_t StructSize;
    int ConfiguredMode;
    int EffectiveMode;
} BML_UIHUDState;

#define BML_UI_HUD_STATE_2_0_SIZE                                                                  \
    (offsetof(BML_UIHUDState, EffectiveMode) + sizeof(((BML_UIHUDState *)0)->EffectiveMode))
#define BML_UI_HUD_STATE_INIT {.StructSize = sizeof(BML_UIHUDState)}

// Published overlay capture snapshot from the most recently rendered UI frame
// (reset to 0 before the first draw frame and after reset/discard). Safe to
// read from ordinary OnProcess callbacks outside an active ImGui frame.
typedef struct BML_UIInputCapture {
    size_t StructSize;
    uint32_t WantCaptureMouse;
    uint32_t WantCaptureKeyboard;
} BML_UIInputCapture;

#define BML_UI_INPUT_CAPTURE_2_0_SIZE                                                              \
    (offsetof(BML_UIInputCapture, WantCaptureKeyboard) +                                           \
     sizeof(((BML_UIInputCapture *)0)->WantCaptureKeyboard))
#define BML_UI_INPUT_CAPTURE_INIT {.StructSize = sizeof(BML_UIInputCapture)}

typedef struct BML_UIInterfaceV2 {
    BML_InterfaceHeader Header;

    // Reads both configured and effective HUD bitmasks.
    int (BML_CDECL *ReadHUDState)(BML_UIHUDState *out);

    // Appends one line to the loader's ingame message list, the same list
    // the console writes to. Older lines scroll off on their own.
    int (BML_CDECL *AddMessage)(const char *message);
    int (BML_CDECL *ClearMessages)(void);

    // Replaces the persistent ShowTitle / ShowFPS / ShowSRTimer configuration
    // bitmask only. Active per-owner temporary overrides remain in effect until
    // explicitly cleared or their owner unloads.
    int (BML_CDECL *SetHUDMode)(BML_ModContextHandle ctx, int mode);

    // Sets an owner-scoped temporary visibility override for a single
    // BML_UIHUDElement bit without writing configuration. The most recently set
    // active override for a bit wins; clearing or unloading restores the
    // previous active override or the configured value.
    int (BML_CDECL *SetHUDElementOverride)(BML_ModContextHandle ctx, uint32_t element,
                                           uint32_t visible);
    int (BML_CDECL *ClearHUDElementOverride)(BML_ModContextHandle ctx, uint32_t element);
    int (BML_CDECL *ClearAllHUDOverrides)(BML_ModContextHandle ctx);

    // Reads the latest published UI overlay input capture snapshot.
    int (BML_CDECL *ReadInputCapture)(BML_UIInputCapture *out);
} BML_UIInterfaceV2;

#define BML_UI_INTERFACE_2_0_SIZE                                                                  \
    (offsetof(BML_UIInterfaceV2, ReadInputCapture) +                                                 \
     sizeof(((BML_UIInterfaceV2 *)0)->ReadInputCapture))

#pragma pack(pop)

BML_END_CDECLS

#endif // BML_UI_H
