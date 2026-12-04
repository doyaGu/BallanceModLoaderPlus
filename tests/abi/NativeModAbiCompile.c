// Frozen 1.0 layouts, compiled for every supported target by NativeApiLayoutTest.
#pragma pack(push, 1)
#include "BML/Mod.h"
#include "BML/Events.h"
#include "BML/Config.h"
#include "BML/Timer.h"
#include "BML/Input.h"
#include "BML/Bui.h"
#include "BML/Engine.h"
#include "BML/ImGui.h"
#include "BML/Gameplay.h"
#include "BML/Scene.h"
#include "BML/Speedrun.h"
#include "BML/ModMenu.h"
#include "BML/UI.h"
struct CallerPacking {
    char Byte;
    uint64_t Integer;
};
_Static_assert(offsetof(struct CallerPacking, Integer) == 1, "headers restore caller packing");
#pragma pack(pop)
#if UINTPTR_MAX == UINT32_MAX
#define BML_ABI_SIZE(x32, x64) (x32)
#else
#define BML_ABI_SIZE(x32, x64) (x64)
#endif
#define BML_RECORD(type, x32, x64)                                                                 \
    _Static_assert(sizeof(type) == BML_ABI_SIZE(x32, x64), #type " layout")
BML_RECORD(BML_InterfaceHeader, 12, 24);
BML_RECORD(BML_ModDependency, 16, 32);
BML_RECORD(BML_ModDefinition, 40, 80);
BML_RECORD(BML_ModInfo, 32, 40);
BML_RECORD(BML_ModCallbacksV2, 20, 40);
BML_RECORD(BML_ModInterfaceV2, 28, 56);
BML_RECORD(BML_ModContextInterface, 48, 96);
BML_RECORD(BML_GameEventPayload, 8, 16);
BML_RECORD(BML_GameEventSubscription, 20, 40);
BML_RECORD(BML_CheatEventSubscription, 16, 32);
BML_RECORD(BML_LoadObjectEventSubscription, 16, 32);
BML_RECORD(BML_LoadScriptEventSubscription, 16, 32);
BML_RECORD(BML_CommandEventSubscription, 20, 40);
BML_RECORD(BML_ConfigEventSubscription, 24, 48);
BML_RECORD(BML_PhysicalizeEventSubscription, 16, 32);
BML_RECORD(BML_UiFrame, 8, 8);
BML_RECORD(BML_GUIEvent, 48, 48);
BML_RECORD(BML_GUIEventSubscription, 16, 32);
BML_RECORD(BML_ObjectEventSubscription, 16, 32);
BML_RECORD(BML_EventInterface, 52, 104);
BML_RECORD(BML_ConfigValue, 12, 24);
BML_RECORD(BML_ConfigInterface, 56, 112);
BML_RECORD(BML_TimerDefinition, 48, 56);
BML_RECORD(BML_TimerEvent, 56, 64);
BML_RECORD(BML_TimerInterface, 32, 64);
BML_RECORD(BML_InputKeyboardState, 28, 48);
BML_RECORD(BML_InputMouseState, 56, 64);
BML_RECORD(BML_InputJoystickState, 48, 56);
BML_RECORD(BML_InputInterface, 64, 128);
BML_RECORD(BML_BuiInterface, 104, 208);
BML_RECORD(BML_ImGuiDeferredDrawCommand, 16, 32);
BML_RECORD(BML_ImGuiInterface, 32, 64);
BML_RECORD(BML_UIHUDState, 12, 16);
BML_RECORD(BML_UIInputCapture, 12, 16);
BML_RECORD(BML_UIInterfaceV2, 44, 88);
BML_RECORD(BML_SpeedrunInterfaceV2, 36, 72);
BML_RECORD(BML_SceneInterface, 48, 96);
BML_RECORD(BML_ModMenuPageFrame, 272, 280);
BML_RECORD(BML_ModMenuInterfaceV2, 36, 72);
_Static_assert(BML_TIMER_EVENT_1_0_SIZE == BML_ABI_SIZE(52, 60), "timer prefix excludes padding");
static int BML_CDECL Notify(void *data, BML_ModContextHandle context) {
    (void)data;
    (void)context;
    return BML_OK;
}
static const BML_ModCallbacksV2 Callbacks = {.StructSize = sizeof(BML_ModCallbacksV2),
                                           .OnLoad = Notify};
const BML_ModCallbacksV2 *BML_TestNativeCallingConvention(void) { return &Callbacks; }
