// Pure C ABI for driving the loader's speedrun timer. The type-safe C++ facade
// lives in Speedrun.hpp; this header provides the binary contract only.
//
// Interface.h explains the header, the version rules, and BML_IFACE_HAS. Every
// function here runs on the calling thread and answers BML_ERROR_WRONG_THREAD
// outside the game thread.
//
// There is exactly one timer, the one the loader shows on its own HUD, and the
// loader keeps driving it: it resets on level start, pauses on level pause and
// when the counter goes inactive, and starts again on unpause and when the
// counter goes active. A mod that starts, pauses, or resets the timer is
// therefore changing shared state that the loader will overwrite at its next
// gameplay event. Read the elapsed time freely; write only if the mod is
// deliberately taking the timer over.
#ifndef BML_SPEEDRUN_H
#define BML_SPEEDRUN_H

#include "BML/Interface.h"
#include "BML/Mod.h"

BML_BEGIN_CDECLS

#pragma pack(push, 8)

#define BML_SPEEDRUN_INTERFACE_ID "bml.speedrun.v2"
#define BML_SPEEDRUN_INTERFACE_MAJOR 2
#define BML_SPEEDRUN_INTERFACE_MINOR 0

// ElapsedTime is in milliseconds.
// Zero it with BML_SpeedrunTimerState state = {0} in C, or TimerState state{} in C++.
typedef struct BML_SpeedrunTimerState {
    float ElapsedTime;
} BML_SpeedrunTimerState;

typedef struct BML_SpeedrunInterfaceV2 {
    BML_InterfaceHeader Header;

    // Answers BML_ERROR_INVALID_PARAMETER for a null out and BML_ERROR_FAIL
    // before the loader has initialized. Nothing else fails.
    int (BML_CDECL *ReadTimerState)(BML_SpeedrunTimerState *out);

    // Sets an owner-scoped temporary visibility override for the HUD SR timer
    // element without writing configuration. Restored when cleared or when the
    // owner unloads.
    int (BML_CDECL *SetTimerVisible)(BML_ModContextHandle ctx, uint32_t visible);

    // Clears this owner's temporary visibility override for the HUD SR timer.
    int (BML_CDECL *ClearTimerVisibleOverride)(BML_ModContextHandle ctx);

    // Resumes counting from the current elapsed time rather than from zero. Call
    // ResetTimer first for a fresh run. Counting resumes on the next CK tick.
    int (BML_CDECL *StartTimer)(void);

    // Stops counting and keeps the elapsed time.
    int (BML_CDECL *PauseTimer)(void);

    // Zeroes the elapsed time and leaves the timer stopped.
    int (BML_CDECL *ResetTimer)(void);
} BML_SpeedrunInterfaceV2;

#define BML_SPEEDRUN_INTERFACE_2_0_SIZE                                                            \
    (offsetof(BML_SpeedrunInterfaceV2, ResetTimer) + sizeof(((BML_SpeedrunInterfaceV2 *)0)->ResetTimer))

#pragma pack(pop)

BML_END_CDECLS

#endif // BML_SPEEDRUN_H
