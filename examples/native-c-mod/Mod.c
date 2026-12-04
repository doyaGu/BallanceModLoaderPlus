#include <BML/Events.h>
#include <BML/Mod.h>

/* The instance belongs to this C module; even a stateless Mod returns a real,
 * non-null instance. No C++ runtime, CK2 or ImGui headers are required. */
static struct {
    BML_ModContextHandle Context;
    const BML_EventInterface *Events;
    BML_EventHandle StartLevelHandle;
    BML_EventHandle CheatHandle;
    unsigned int StartCount;
    unsigned int CheatCount;
} instance;

static int BML_CDECL OnStartLevel(void *userData, BML_ModContextHandle context,
                                  const BML_GameEventPayload *event) {
    (void)userData;
    (void)context;
    if (!event || event->StructSize < BML_GAME_EVENT_PAYLOAD_1_0_SIZE)
        return BML_ERROR_INVALID_PARAMETER;
    ++instance.StartCount;
    return BML_OK;
}

static int BML_CDECL OnCheatChanged(void *userData, BML_ModContextHandle context,
                                    const BML_CheatEvent *event) {
    (void)userData;
    (void)context;
    if (!event || event->StructSize < BML_CHEAT_EVENT_1_0_SIZE)
        return BML_ERROR_INVALID_PARAMETER;
    ++instance.CheatCount;
    return BML_OK;
}

static int BML_CDECL Create(BML_ModContextHandle context, void **out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    instance.Context = context;
    instance.Events = NULL;
    instance.StartLevelHandle = BML_EVENT_INVALID_HANDLE;
    instance.CheatHandle = BML_EVENT_INVALID_HANDLE;
    instance.StartCount = 0;
    instance.CheatCount = 0;
    *out = &instance;
    return BML_OK;
}

static void BML_CDECL Destroy(void *value) {
    (void)value;
    instance.Context = 0;
    instance.Events = NULL;
    instance.StartLevelHandle = BML_EVENT_INVALID_HANDLE;
    instance.CheatHandle = BML_EVENT_INVALID_HANDLE;
}

static int BML_CDECL OnLoad(void *value, BML_ModContextHandle context) {
    const void *found = NULL;
    const BML_ModContextInterface *host;
    const BML_EventInterface *events;
    BML_GameEventSubscription gameSub;
    BML_CheatEventSubscription cheatSub;
    int status;
    (void)value;

    status = BML_GetInterface(BML_MOD_CONTEXT_INTERFACE_ID, BML_MOD_CONTEXT_INTERFACE_MAJOR, &found);
    if (status != BML_OK)
        return status;
    host = (const BML_ModContextInterface *)found;

    found = NULL;
    status = BML_GetInterface(BML_EVENT_INTERFACE_ID, BML_EVENT_INTERFACE_MAJOR, &found);
    if (status != BML_OK)
        return status;
    events = (const BML_EventInterface *)found;
    if (!BML_IFACE_HAS(events, BML_EventInterface, Unsubscribe))
        return BML_ERROR_VERSION_MISMATCH;
    instance.Events = events;

    gameSub.StructSize = sizeof(gameSub);
    gameSub.Event = BML_GAME_EVENT_START_LEVEL;
    gameSub.Callback = OnStartLevel;
    gameSub.UserData = &instance;
    gameSub.Release = NULL;
    status = events->SubscribeGame(context, &gameSub, &instance.StartLevelHandle);
    if (status != BML_OK)
        return status;

    cheatSub.StructSize = sizeof(cheatSub);
    cheatSub.Callback = OnCheatChanged;
    cheatSub.UserData = &instance;
    cheatSub.Release = NULL;
    status = events->SubscribeCheat(context, &cheatSub, &instance.CheatHandle);
    if (status != BML_OK) {
        (void)events->Unsubscribe(context, instance.StartLevelHandle);
        instance.StartLevelHandle = BML_EVENT_INVALID_HANDLE;
        return status;
    }

    return host->Log(context, BML_LOG_INFO, "C Mod loaded", sizeof("C Mod loaded") - 1);
}

static int BML_CDECL OnUnload(void *value, BML_ModContextHandle context) {
    int status = BML_OK;
    (void)value;
    if (instance.Events) {
        if (instance.CheatHandle != BML_EVENT_INVALID_HANDLE) {
            const int rc = instance.Events->Unsubscribe(context, instance.CheatHandle);
            instance.CheatHandle = BML_EVENT_INVALID_HANDLE;
            if (rc != BML_OK && status == BML_OK)
                status = rc;
        }
        if (instance.StartLevelHandle != BML_EVENT_INVALID_HANDLE) {
            const int rc = instance.Events->Unsubscribe(context, instance.StartLevelHandle);
            instance.StartLevelHandle = BML_EVENT_INVALID_HANDLE;
            if (rc != BML_OK && status == BML_OK)
                status = rc;
        }
    }
    return status;
}

static const BML_ModDefinition definition = {sizeof(BML_ModDefinition),
                                             "BMLCExample",
                                             "C Mod Example",
                                             "1.0.0",
                                             "BML",
                                             "Minimal native Mod using the C protocol",
                                             BML_VERSION,
                                             NULL,
                                             0,
                                             0};
static const BML_ModCallbacksV2 callbacks = {.StructSize = sizeof(BML_ModCallbacksV2),
                                           .OnLoad = OnLoad,
                                           .OnUnload = OnUnload};
static const BML_ModInterfaceV2 mod = {BML_IFACE_HEADER(BML_ModInterfaceV2, BML_MOD_INTERFACE_ID, BML_MOD_INTERFACE_MAJOR, 0),
                                     &definition, &callbacks, Create, Destroy};

BML_MOD_ENTRY(int) BML_GetModInterface(uint16_t major, const BML_ModInterfaceV2 **out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = NULL;
    if (major != BML_MOD_INTERFACE_MAJOR)
        return BML_ERROR_VERSION_MISMATCH;
    *out = &mod;
    return BML_OK;
}
