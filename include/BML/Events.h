/* Host-owned event subscription C ABI. All borrowed strings, arrays and object
 * references inside event payloads are valid only for the duration of the
 * callback invocation. Successful Subscribe* calls transfer exactly one Release
 * obligation to the host (invoked once on the game thread outside all locks
 * after the final in-flight callback exits); failed registrations never invoke
 * Callback or Release. */
#ifndef BML_EVENTS_H
#define BML_EVENTS_H

#include "BML/Interface.h"
#include "BML/Types.h"

BML_BEGIN_CDECLS

#define BML_EVENT_INTERFACE_ID "bml.event"
#define BML_EVENT_INTERFACE_MAJOR 1u
#define BML_EVENT_INTERFACE_MINOR 1u

#define BML_EVENT_INVALID_HANDLE ((BML_EventHandle)0u)

#define BML_COMMAND_EVENT_PRE 0u
#define BML_COMMAND_EVENT_POST 1u
#define BML_COMMAND_EVENT_EXECUTE 2u
#define BML_COMMAND_EVENT_COMPLETE 3u
#define BML_COMMAND_EVENT_PHASE_ANY ((BML_CommandEventPhase)0xFFFFFFFFu)

#define BML_GAME_EVENT_PRE_START_MENU 0u
#define BML_GAME_EVENT_POST_START_MENU 1u
#define BML_GAME_EVENT_EXIT_GAME 2u
#define BML_GAME_EVENT_PRE_LOAD_LEVEL 3u
#define BML_GAME_EVENT_POST_LOAD_LEVEL 4u
#define BML_GAME_EVENT_START_LEVEL 5u
#define BML_GAME_EVENT_PRE_RESET_LEVEL 6u
#define BML_GAME_EVENT_POST_RESET_LEVEL 7u
#define BML_GAME_EVENT_PAUSE_LEVEL 8u
#define BML_GAME_EVENT_UNPAUSE_LEVEL 9u
#define BML_GAME_EVENT_PRE_EXIT_LEVEL 10u
#define BML_GAME_EVENT_POST_EXIT_LEVEL 11u
#define BML_GAME_EVENT_PRE_NEXT_LEVEL 12u
#define BML_GAME_EVENT_POST_NEXT_LEVEL 13u
#define BML_GAME_EVENT_DEAD 14u
#define BML_GAME_EVENT_PRE_END_LEVEL 15u
#define BML_GAME_EVENT_POST_END_LEVEL 16u
#define BML_GAME_EVENT_COUNTER_ACTIVE 17u
#define BML_GAME_EVENT_COUNTER_INACTIVE 18u
#define BML_GAME_EVENT_BALL_NAV_ACTIVE 19u
#define BML_GAME_EVENT_BALL_NAV_INACTIVE 20u
#define BML_GAME_EVENT_CAM_NAV_ACTIVE 21u
#define BML_GAME_EVENT_CAM_NAV_INACTIVE 22u
#define BML_GAME_EVENT_BALL_OFF 23u
#define BML_GAME_EVENT_PRE_CHECKPOINT_REACHED 24u
#define BML_GAME_EVENT_POST_CHECKPOINT_REACHED 25u
#define BML_GAME_EVENT_LEVEL_FINISH 26u
#define BML_GAME_EVENT_GAME_OVER 27u
#define BML_GAME_EVENT_EXTRA_POINT 28u
#define BML_GAME_EVENT_PRE_SUB_LIFE 29u
#define BML_GAME_EVENT_POST_SUB_LIFE 30u
#define BML_GAME_EVENT_PRE_LIFE_UP 31u
#define BML_GAME_EVENT_POST_LIFE_UP 32u
#define BML_GAME_EVENT_COUNT 33u
#define BML_GAME_EVENT_ANY ((BML_GameEvent)0xFFFFFFFFu)

#define BML_GAME_EVENT_PAYLOAD_1_0_SIZE                                                            \
    (offsetof(BML_GameEventPayload, Event) + sizeof(((BML_GameEventPayload *)0)->Event))
#define BML_GAME_EVENT_PAYLOAD_INIT {.StructSize = sizeof(BML_GameEventPayload)}
#define BML_CHEAT_EVENT_1_0_SIZE                                                                   \
    (offsetof(BML_CheatEvent, Enabled) + sizeof(((BML_CheatEvent *)0)->Enabled))
#define BML_CHEAT_EVENT_INIT {.StructSize = sizeof(BML_CheatEvent)}
#define BML_LOAD_OBJECT_EVENT_1_0_SIZE                                                             \
    (offsetof(BML_LoadObjectEvent, MasterObject) + sizeof(((BML_LoadObjectEvent *)0)->MasterObject))
#define BML_LOAD_OBJECT_EVENT_INIT {.StructSize = sizeof(BML_LoadObjectEvent)}
#define BML_LOAD_SCRIPT_EVENT_1_0_SIZE                                                             \
    (offsetof(BML_LoadScriptEvent, Script) + sizeof(((BML_LoadScriptEvent *)0)->Script))
#define BML_LOAD_SCRIPT_EVENT_INIT {.StructSize = sizeof(BML_LoadScriptEvent)}
#define BML_COMMAND_EVENT_1_0_SIZE                                                                 \
    (offsetof(BML_CommandEvent, Cheat) + sizeof(((BML_CommandEvent *)0)->Cheat))
#define BML_COMMAND_EVENT_INIT {.StructSize = sizeof(BML_CommandEvent)}
#define BML_CONFIG_EVENT_1_0_SIZE                                                                  \
    (offsetof(BML_ConfigEvent, Property) + sizeof(((BML_ConfigEvent *)0)->Property))
#define BML_CONFIG_EVENT_INIT {.StructSize = sizeof(BML_ConfigEvent)}
#define BML_PHYSICALIZE_EVENT_1_0_SIZE                                                             \
    (offsetof(BML_PhysicalizeEvent, ConcaveCount) +                                                \
     sizeof(((BML_PhysicalizeEvent *)0)->ConcaveCount))
#define BML_PHYSICALIZE_EVENT_INIT {.StructSize = sizeof(BML_PhysicalizeEvent)}
#define BML_OBJECT_EVENT_1_0_SIZE                                                                  \
    (offsetof(BML_ObjectEvent, Object) + sizeof(((BML_ObjectEvent *)0)->Object))
#define BML_OBJECT_EVENT_INIT {.StructSize = sizeof(BML_ObjectEvent)}
#define BML_UI_DRAW_EVENT_1_0_SIZE                                                                 \
    (offsetof(BML_UiDrawEvent, WantCaptureKeyboard) +                                              \
     sizeof(((BML_UiDrawEvent *)0)->WantCaptureKeyboard))
#define BML_UI_DRAW_EVENT_INIT {.StructSize = sizeof(BML_UiDrawEvent)}

#define BML_GAME_EVENT_SUBSCRIPTION_1_0_SIZE                                                       \
    (offsetof(BML_GameEventSubscription, Release) +                                                \
     sizeof(((BML_GameEventSubscription *)0)->Release))
#define BML_GAME_EVENT_SUBSCRIPTION_INIT {.StructSize = sizeof(BML_GameEventSubscription)}
#define BML_CHEAT_EVENT_SUBSCRIPTION_1_0_SIZE                                                      \
    (offsetof(BML_CheatEventSubscription, Release) +                                               \
     sizeof(((BML_CheatEventSubscription *)0)->Release))
#define BML_CHEAT_EVENT_SUBSCRIPTION_INIT {.StructSize = sizeof(BML_CheatEventSubscription)}
#define BML_LOAD_OBJECT_EVENT_SUBSCRIPTION_1_0_SIZE                                                \
    (offsetof(BML_LoadObjectEventSubscription, Release) +                                          \
     sizeof(((BML_LoadObjectEventSubscription *)0)->Release))
#define BML_LOAD_OBJECT_EVENT_SUBSCRIPTION_INIT                                                    \
    {.StructSize = sizeof(BML_LoadObjectEventSubscription)}
#define BML_LOAD_SCRIPT_EVENT_SUBSCRIPTION_1_0_SIZE                                                \
    (offsetof(BML_LoadScriptEventSubscription, Release) +                                          \
     sizeof(((BML_LoadScriptEventSubscription *)0)->Release))
#define BML_LOAD_SCRIPT_EVENT_SUBSCRIPTION_INIT                                                    \
    {.StructSize = sizeof(BML_LoadScriptEventSubscription)}
#define BML_COMMAND_EVENT_SUBSCRIPTION_1_0_SIZE                                                    \
    (offsetof(BML_CommandEventSubscription, Release) +                                             \
     sizeof(((BML_CommandEventSubscription *)0)->Release))
#define BML_COMMAND_EVENT_SUBSCRIPTION_INIT {.StructSize = sizeof(BML_CommandEventSubscription)}
#define BML_CONFIG_EVENT_SUBSCRIPTION_1_0_SIZE                                                     \
    (offsetof(BML_ConfigEventSubscription, Release) +                                              \
     sizeof(((BML_ConfigEventSubscription *)0)->Release))
#define BML_CONFIG_EVENT_SUBSCRIPTION_INIT {.StructSize = sizeof(BML_ConfigEventSubscription)}
#define BML_PHYSICALIZE_EVENT_SUBSCRIPTION_1_0_SIZE                                                \
    (offsetof(BML_PhysicalizeEventSubscription, Release) +                                         \
     sizeof(((BML_PhysicalizeEventSubscription *)0)->Release))
#define BML_PHYSICALIZE_EVENT_SUBSCRIPTION_INIT                                                    \
    {.StructSize = sizeof(BML_PhysicalizeEventSubscription)}
#define BML_OBJECT_EVENT_SUBSCRIPTION_1_0_SIZE                                                     \
    (offsetof(BML_ObjectEventSubscription, Release) +                                              \
     sizeof(((BML_ObjectEventSubscription *)0)->Release))
#define BML_OBJECT_EVENT_SUBSCRIPTION_INIT {.StructSize = sizeof(BML_ObjectEventSubscription)}
#define BML_UI_DRAW_EVENT_SUBSCRIPTION_1_0_SIZE                                                    \
    (offsetof(BML_UiDrawEventSubscription, Release) +                                              \
     sizeof(((BML_UiDrawEventSubscription *)0)->Release))
#define BML_UI_DRAW_EVENT_SUBSCRIPTION_INIT {.StructSize = sizeof(BML_UiDrawEventSubscription)}
#define BML_EVENT_INTERFACE_1_0_SIZE                                                               \
    (offsetof(BML_EventInterface, Unsubscribe) + sizeof(((BML_EventInterface *)0)->Unsubscribe))
#define BML_EVENT_INTERFACE_1_1_SIZE                                                               \
    (offsetof(BML_EventInterface, SubscribeUiDraw) +                                               \
     sizeof(((BML_EventInterface *)0)->SubscribeUiDraw))

#pragma pack(push, 8)

typedef uint64_t BML_ConfigPropertyHandle;
typedef uint64_t BML_EventHandle;
typedef uint32_t BML_GameEvent;
typedef uint32_t BML_CommandEventPhase;

typedef void(BML_CDECL *BML_EventReleaseCallback)(void *userData);

typedef struct BML_GameEventPayload {
    size_t StructSize;
    BML_GameEvent Event;
} BML_GameEventPayload;

typedef struct BML_CheatEvent {
    size_t StructSize;
    uint32_t Enabled;
} BML_CheatEvent;

typedef struct BML_LoadObjectEvent {
    size_t StructSize;
    const char *Filename;
    uint32_t IsMap;
    const char *MasterName;
    uint32_t FilterClass;
    uint32_t AddToScene;
    uint32_t ReuseMeshes;
    uint32_t ReuseMaterials;
    uint32_t Dynamic;
    const BML_ObjectRef *Objects;
    size_t ObjectCount;
    BML_ObjectRef MasterObject;
} BML_LoadObjectEvent;

typedef struct BML_LoadScriptEvent {
    size_t StructSize;
    const char *Filename;
    BML_ObjectRef Script;
} BML_LoadScriptEvent;

typedef struct BML_CommandEvent {
    size_t StructSize;
    BML_CommandEventPhase Phase;
    const char *Name;
    const char *InvokedAs;
    const char *const *Arguments;
    size_t ArgumentCount;
    uint32_t Cheat;
} BML_CommandEvent;

typedef struct BML_ConfigEvent {
    size_t StructSize;
    BML_ModHandle Mod;
    const char *ModId;
    const char *Category;
    const char *Key;
    uint32_t Type;
    BML_ConfigPropertyHandle Property;
} BML_ConfigEvent;

typedef struct BML_PhysicalizeEvent {
    size_t StructSize;
    BML_ObjectRef Target;
    uint32_t Fixed;
    float Friction;
    float Elasticity;
    float Mass;
    const char *CollisionGroup;
    uint32_t StartFrozen;
    uint32_t EnableCollision;
    uint32_t CalcMassCenter;
    float LinearDamp;
    float RotDamp;
    const char *CollisionSurface;
    BML_Vec3 MassCenter;
    const BML_ObjectRef *ConvexMeshes;
    size_t ConvexCount;
    const BML_Vec3 *SphereCenters;
    const float *SphereRadii;
    size_t SphereCount;
    const BML_ObjectRef *ConcaveMeshes;
    size_t ConcaveCount;
} BML_PhysicalizeEvent;

typedef struct BML_ObjectEvent {
    size_t StructSize;
    BML_ObjectRef Object;
} BML_ObjectEvent;

typedef struct BML_UiDrawEvent {
    size_t StructSize;
    BML_UiFrame Frame;
    uint64_t FrameSequence;
    BML_Vec2 ViewportPos;
    BML_Vec2 ViewportSize;
    uint32_t WantCaptureMouse;
    uint32_t WantCaptureKeyboard;
} BML_UiDrawEvent;

typedef int(BML_CDECL *BML_GameEventCallback)(void *userData, BML_ModContextHandle context,
                                              const BML_GameEventPayload *event);
typedef int(BML_CDECL *BML_CheatEventCallback)(void *userData, BML_ModContextHandle context,
                                               const BML_CheatEvent *event);
typedef int(BML_CDECL *BML_LoadObjectEventCallback)(void *userData, BML_ModContextHandle context,
                                                    const BML_LoadObjectEvent *event);
typedef int(BML_CDECL *BML_LoadScriptEventCallback)(void *userData, BML_ModContextHandle context,
                                                    const BML_LoadScriptEvent *event);
typedef int(BML_CDECL *BML_CommandEventCallback)(void *userData, BML_ModContextHandle context,
                                                 const BML_CommandEvent *event);
typedef int(BML_CDECL *BML_ConfigEventCallback)(void *userData, BML_ModContextHandle context,
                                                const BML_ConfigEvent *event);
typedef int(BML_CDECL *BML_PhysicalizeEventCallback)(void *userData, BML_ModContextHandle context,
                                                     const BML_PhysicalizeEvent *event);
typedef int(BML_CDECL *BML_ObjectEventCallback)(void *userData, BML_ModContextHandle context,
                                                const BML_ObjectEvent *event);
typedef int(BML_CDECL *BML_UiDrawEventCallback)(void *userData, BML_ModContextHandle context,
                                                const BML_UiDrawEvent *event);

typedef struct BML_GameEventSubscription {
    size_t StructSize;
    BML_GameEvent Event;
    BML_GameEventCallback Callback;
    void *UserData;
    BML_EventReleaseCallback Release;
} BML_GameEventSubscription;

typedef struct BML_CheatEventSubscription {
    size_t StructSize;
    BML_CheatEventCallback Callback;
    void *UserData;
    BML_EventReleaseCallback Release;
} BML_CheatEventSubscription;

typedef struct BML_LoadObjectEventSubscription {
    size_t StructSize;
    BML_LoadObjectEventCallback Callback;
    void *UserData;
    BML_EventReleaseCallback Release;
} BML_LoadObjectEventSubscription;

typedef struct BML_LoadScriptEventSubscription {
    size_t StructSize;
    BML_LoadScriptEventCallback Callback;
    void *UserData;
    BML_EventReleaseCallback Release;
} BML_LoadScriptEventSubscription;

typedef struct BML_CommandEventSubscription {
    size_t StructSize;
    BML_CommandEventPhase Phase;
    BML_CommandEventCallback Callback;
    void *UserData;
    BML_EventReleaseCallback Release;
} BML_CommandEventSubscription;

typedef struct BML_ConfigEventSubscription {
    size_t StructSize;
    const char *Category;
    const char *Key;
    BML_ConfigEventCallback Callback;
    void *UserData;
    BML_EventReleaseCallback Release;
} BML_ConfigEventSubscription;

typedef struct BML_PhysicalizeEventSubscription {
    size_t StructSize;
    BML_PhysicalizeEventCallback Callback;
    void *UserData;
    BML_EventReleaseCallback Release;
} BML_PhysicalizeEventSubscription;

typedef struct BML_ObjectEventSubscription {
    size_t StructSize;
    BML_ObjectEventCallback Callback;
    void *UserData;
    BML_EventReleaseCallback Release;
} BML_ObjectEventSubscription;

typedef struct BML_UiDrawEventSubscription {
    size_t StructSize;
    BML_UiDrawEventCallback Callback;
    void *UserData;
    BML_EventReleaseCallback Release;
} BML_UiDrawEventSubscription;

typedef struct BML_EventInterface {
    BML_InterfaceHeader Header;
    int(BML_CDECL *SubscribeGame)(BML_ModContextHandle context,
                                  const BML_GameEventSubscription *subscription,
                                  BML_EventHandle *outHandle);
    int(BML_CDECL *SubscribeCheat)(BML_ModContextHandle context,
                                   const BML_CheatEventSubscription *subscription,
                                   BML_EventHandle *outHandle);
    int(BML_CDECL *SubscribeLoadObject)(BML_ModContextHandle context,
                                        const BML_LoadObjectEventSubscription *subscription,
                                        BML_EventHandle *outHandle);
    int(BML_CDECL *SubscribeLoadScript)(BML_ModContextHandle context,
                                        const BML_LoadScriptEventSubscription *subscription,
                                        BML_EventHandle *outHandle);
    int(BML_CDECL *SubscribeCommand)(BML_ModContextHandle context,
                                     const BML_CommandEventSubscription *subscription,
                                     BML_EventHandle *outHandle);
    int(BML_CDECL *SubscribeConfig)(BML_ModContextHandle context,
                                    const BML_ConfigEventSubscription *subscription,
                                    BML_EventHandle *outHandle);
    int(BML_CDECL *SubscribePhysicalize)(BML_ModContextHandle context,
                                         const BML_PhysicalizeEventSubscription *subscription,
                                         BML_EventHandle *outHandle);
    int(BML_CDECL *SubscribeUnphysicalize)(BML_ModContextHandle context,
                                           const BML_ObjectEventSubscription *subscription,
                                           BML_EventHandle *outHandle);
    int(BML_CDECL *Unsubscribe)(BML_ModContextHandle context, BML_EventHandle handle);
    /* Added in 1.1 */
    int(BML_CDECL *SubscribeUiDraw)(BML_ModContextHandle context,
                                    const BML_UiDrawEventSubscription *subscription,
                                    BML_EventHandle *outHandle);
} BML_EventInterface;

#pragma pack(pop)
BML_END_CDECLS

#endif // BML_EVENTS_H
