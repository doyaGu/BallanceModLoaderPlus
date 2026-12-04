#include "BML/BML.h"
#include "BML/Behavior.h"
#include "BML/Command.h"
#include "BML/DataShare.h"
#include "BML/Events.h"
#include "BML/Gameplay.h"
#include "BML/Mod.h"
#include "BML/ModMenu.h"
#include "BML/Time.h"
#include "BML/Scene.h"
#include "BML/Speedrun.h"
#include "BML/UI.h"

#include <stddef.h>
#include <string.h>

#define BML_C_ABI_ASSERT(name, expression) typedef char name[(expression) ? 1 : -1]

#if BML_VERSION_GIT_DIRTY
#error Installed SDK headers must not inherit the loader working tree state.
#endif

const char *BML_TestCAbiSdkVersion(void) {
    return BML_VERSION_FULL " " BML_VERSION_GIT_HASH;
}

#if defined(_MSC_VER)
typedef struct BML_CallerPackingProbe {
    char Prefix;
    uint64_t Value;
} BML_CallerPackingProbe;
BML_C_ABI_ASSERT(BmlHeadersRestoreCallerPacking,
                 offsetof(BML_CallerPackingProbe, Value) == 1u);
#endif

BML_C_ABI_ASSERT(BmlBehaviorGuidSize, sizeof(BML_BehaviorGuid) == 8u);
BML_C_ABI_ASSERT(BmlBehaviorStatusSize, sizeof(BML_BehaviorStatus) == 296u);
BML_C_ABI_ASSERT(BmlBehaviorFailuresSize,
                 sizeof(BML_BehaviorFailures) == 596u);
BML_C_ABI_ASSERT(BmlBehaviorFrameSize, sizeof(BML_BehaviorRunFrame) == 64u);
BML_C_ABI_ASSERT(BmlBehaviorOutSize, sizeof(BML_BehaviorOutRecord) == 20u);
BML_C_ABI_ASSERT(BmlBehaviorPoutSize, sizeof(BML_BehaviorPoutRecord) == 40u);
BML_C_ABI_ASSERT(BmlBehaviorDiagnosticSize,
                 sizeof(BML_BehaviorDiagnosticRecord) == 44u);
BML_C_ABI_ASSERT(BmlBehaviorPrototypeRefSize,
                 sizeof(BML_BehaviorPrototypeRef) == 24u);
BML_C_ABI_ASSERT(BmlBehaviorManagerInfoSize,
                 sizeof(BML_BehaviorManagerInfo) == 16u);
BML_C_ABI_ASSERT(BmlBehaviorPrototypeInfoSize,
                 sizeof(BML_BehaviorPrototypeInfo) == 96u);
BML_C_ABI_ASSERT(BmlBehaviorSlotRecordSize,
                 sizeof(BML_BehaviorSlotRecord) == 48u);
BML_C_ABI_ASSERT(BmlBehaviorLayoutSize,
                 sizeof(BML_BehaviorLayout) == 128u);
BML_C_ABI_ASSERT(BmlBehaviorGraphPortSize,
                 sizeof(BML_BehaviorGraphPort) == 64u);
BML_C_ABI_ASSERT(BmlBehaviorGraphNodeSize,
                 sizeof(BML_BehaviorGraphNode) == 104u);
BML_C_ABI_ASSERT(BmlBehaviorGraphLinkSize,
                 sizeof(BML_BehaviorGraphLink) == 80u);
BML_C_ABI_ASSERT(BmlBehaviorGraphLinkSourceOrderOffset,
                 offsetof(BML_BehaviorGraphLink, SourceOrder) == 64u);
BML_C_ABI_ASSERT(BmlBehaviorGraphOperationSize,
                 sizeof(BML_BehaviorGraphOperation) == 80u);
BML_C_ABI_ASSERT(BmlBehaviorGraphSize,
                 sizeof(BML_BehaviorGraph) == 64u);
BML_C_ABI_ASSERT(BmlBehaviorGraphValueSize,
                 sizeof(BML_BehaviorGraphValue) == 32u);
BML_C_ABI_ASSERT(BmlBehaviorPlanInfoSize,
                 sizeof(BML_BehaviorPlanInfo) == 320u);
BML_C_ABI_ASSERT(BmlBehaviorPlanInstanceSize,
                 sizeof(BML_BehaviorPlanInstance) == 64u);
BML_C_ABI_ASSERT(BmlBehaviorNodeRefSize,
                 sizeof(BML_BehaviorNodeRef) == 24u);
BML_C_ABI_ASSERT(BmlBehaviorPatchInfoSize,
                 sizeof(BML_BehaviorPatchInfo) == 312u);
BML_C_ABI_ASSERT(BmlBehaviorHookContextSize,
                 sizeof(BML_BehaviorHookContext) == 52u);
BML_C_ABI_ASSERT(BmlBehaviorScriptInfoSize,
                 sizeof(BML_BehaviorScriptInfo) == 352u);
BML_C_ABI_ASSERT(BmlBehaviorNodeStateSize,
                 sizeof(BML_BehaviorNodeState) == 48u);
BML_C_ABI_ASSERT(BmlBehaviorActivateRequestSize,
                 sizeof(BML_BehaviorActivateRequest) == 32u);

#if UINTPTR_MAX == UINT32_MAX
BML_C_ABI_ASSERT(BmlCommandInvocationSize,
                 sizeof(BML_CommandInvocation) == 36u);
BML_C_ABI_ASSERT(BmlCommandCompletionRequestSize,
                 sizeof(BML_CommandCompletionRequest) == 28u);
BML_C_ABI_ASSERT(BmlCommandCompletionSize,
                 sizeof(BML_CommandCompletion) == 12u);
BML_C_ABI_ASSERT(BmlCommandDefinitionSize,
                 sizeof(BML_CommandDefinition) == 44u);
BML_C_ABI_ASSERT(BmlCommandInfoSize, sizeof(BML_CommandInfo) == 40u);
BML_C_ABI_ASSERT(BmlCommandInterfaceSize,
                 sizeof(BML_CommandInterfaceV2) == 36u);
BML_C_ABI_ASSERT(BmlModMenuPageFrameSize,
                 sizeof(BML_ModMenuPageFrame) == 272u);
BML_C_ABI_ASSERT(BmlModMenuPageSize, sizeof(BML_ModMenuPage) == 40u);
BML_C_ABI_ASSERT(BmlModMenuInterfaceSize, sizeof(BML_ModMenuInterfaceV2) == 36u);
BML_C_ABI_ASSERT(BmlBehaviorSelectorSize, sizeof(BML_BehaviorSelector) == 24u);
BML_C_ABI_ASSERT(BmlBehaviorBindingSize, sizeof(BML_BehaviorBinding) == 108u);
BML_C_ABI_ASSERT(BmlBehaviorParameterTypeSize,
                 sizeof(BML_BehaviorParameterType) == 36u);
BML_C_ABI_ASSERT(BmlBehaviorGenerationOffset,
                 offsetof(BML_BehaviorBlock, PrototypeGeneration) == 80u);
BML_C_ABI_ASSERT(BmlBehaviorBlockSize, sizeof(BML_BehaviorBlock) == 88u);
BML_C_ABI_ASSERT(BmlBehaviorPrototypeQuerySize,
                 sizeof(BML_BehaviorPrototypeQuery) == 64u);
BML_C_ABI_ASSERT(BmlBehaviorInterfaceSize, BML_BEHAVIOR_INTERFACE_1_0_SIZE == 212u);
BML_C_ABI_ASSERT(BmlBehaviorInterface20Size, BML_BEHAVIOR_INTERFACE_2_0_SIZE == 264u);
BML_C_ABI_ASSERT(BmlBehaviorInterface21Size, sizeof(BML_BehaviorInterfaceV2) == 280u);
BML_C_ABI_ASSERT(BmlBehaviorSlotTargetSize, sizeof(BML_BehaviorSlotTarget) == 64u);
BML_C_ABI_ASSERT(BmlBehaviorScriptSpecSize,
                 sizeof(BML_BehaviorScriptSpec) == 104u);
BML_C_ABI_ASSERT(BmlBehaviorSlotRefSize, sizeof(BML_BehaviorSlotRef) == 48u);
BML_C_ABI_ASSERT(BmlBehaviorValueRefSize, sizeof(BML_BehaviorValueRef) == 56u);
BML_C_ABI_ASSERT(BmlBehaviorWatchValueSize,
                 sizeof(BML_BehaviorWatchValue) == 92u);
BML_C_ABI_ASSERT(BmlBehaviorWatchEventSize,
                 sizeof(BML_BehaviorWatchEvent) == 224u);
BML_C_ABI_ASSERT(BmlBehaviorWatchFunctionSize,
                 sizeof(BML_BehaviorWatchFunction) == 20u);
BML_C_ABI_ASSERT(BmlBehaviorWatchSpecSize,
                 sizeof(BML_BehaviorWatchSpec) == 80u);
BML_C_ABI_ASSERT(BmlBehaviorHookFunctionSize,
                 sizeof(BML_BehaviorHookFunction) == 20u);
BML_C_ABI_ASSERT(BmlBehaviorEditOrderSize,
                 sizeof(BML_BehaviorEditOrder) == 24u);
BML_C_ABI_ASSERT(BmlBehaviorOperationSpecSize,
                 sizeof(BML_BehaviorOperationSpec) == 36u);
BML_C_ABI_ASSERT(BmlBehaviorPortRefSize,
                 sizeof(BML_BehaviorPortRef) == 56u);
BML_C_ABI_ASSERT(BmlBehaviorEditStepSize,
                 sizeof(BML_BehaviorEditStep) == 64u);
BML_C_ABI_ASSERT(BmlBehaviorEditProgramSize,
                 sizeof(BML_BehaviorEditProgram) == 76u);
BML_C_ABI_ASSERT(BmlBehaviorPlanSpecSize,
                 sizeof(BML_BehaviorPlanSpec) == 28u);
BML_C_ABI_ASSERT(BmlBehaviorPatchSpecSize,
                 sizeof(BML_BehaviorPatchSpec) == 28u);
BML_C_ABI_ASSERT(BmlBehaviorGraphEditSize,
                 sizeof(BML_BehaviorGraphEdit) == 120u);
BML_C_ABI_ASSERT(BmlBehaviorScriptEditSize,
                 sizeof(BML_BehaviorScriptEdit) == 104u);
#else
BML_C_ABI_ASSERT(BmlModMenuPageFrameSize,
                 sizeof(BML_ModMenuPageFrame) == 280u);
BML_C_ABI_ASSERT(BmlModMenuPageSize, sizeof(BML_ModMenuPage) == 80u);
BML_C_ABI_ASSERT(BmlModMenuInterfaceSize, sizeof(BML_ModMenuInterfaceV2) == 72u);
BML_C_ABI_ASSERT(BmlBehaviorSelectorSize, sizeof(BML_BehaviorSelector) == 32u);
BML_C_ABI_ASSERT(BmlBehaviorBindingSize, sizeof(BML_BehaviorBinding) == 120u);
BML_C_ABI_ASSERT(BmlBehaviorParameterTypeSize,
                 sizeof(BML_BehaviorParameterType) == 48u);
BML_C_ABI_ASSERT(BmlBehaviorGenerationOffset,
                 offsetof(BML_BehaviorBlock, PrototypeGeneration) == 120u);
BML_C_ABI_ASSERT(BmlBehaviorBlockSize, sizeof(BML_BehaviorBlock) == 128u);
BML_C_ABI_ASSERT(BmlBehaviorPrototypeQuerySize,
                 sizeof(BML_BehaviorPrototypeQuery) == 96u);
BML_C_ABI_ASSERT(BmlBehaviorInterfaceSize, BML_BEHAVIOR_INTERFACE_1_0_SIZE == 424u);
BML_C_ABI_ASSERT(BmlBehaviorInterface20Size, BML_BEHAVIOR_INTERFACE_2_0_SIZE == 528u);
BML_C_ABI_ASSERT(BmlBehaviorInterface21Size, sizeof(BML_BehaviorInterfaceV2) == 560u);
BML_C_ABI_ASSERT(BmlBehaviorSlotTargetSize, sizeof(BML_BehaviorSlotTarget) == 72u);
BML_C_ABI_ASSERT(BmlBehaviorScriptSpecSize,
                 sizeof(BML_BehaviorScriptSpec) == 192u);
BML_C_ABI_ASSERT(BmlBehaviorSlotRefSize, sizeof(BML_BehaviorSlotRef) == 56u);
BML_C_ABI_ASSERT(BmlBehaviorValueRefSize, sizeof(BML_BehaviorValueRef) == 64u);
BML_C_ABI_ASSERT(BmlBehaviorWatchValueSize,
                 sizeof(BML_BehaviorWatchValue) == 96u);
BML_C_ABI_ASSERT(BmlBehaviorWatchEventSize,
                 sizeof(BML_BehaviorWatchEvent) == 232u);
BML_C_ABI_ASSERT(BmlBehaviorWatchFunctionSize,
                 sizeof(BML_BehaviorWatchFunction) == 40u);
BML_C_ABI_ASSERT(BmlBehaviorWatchSpecSize,
                 sizeof(BML_BehaviorWatchSpec) == 88u);
BML_C_ABI_ASSERT(BmlBehaviorHookFunctionSize,
                 sizeof(BML_BehaviorHookFunction) == 40u);
BML_C_ABI_ASSERT(BmlBehaviorEditOrderSize,
                 sizeof(BML_BehaviorEditOrder) == 40u);
BML_C_ABI_ASSERT(BmlBehaviorOperationSpecSize,
                 sizeof(BML_BehaviorOperationSpec) == 36u);
BML_C_ABI_ASSERT(BmlBehaviorPortRefSize,
                 sizeof(BML_BehaviorPortRef) == 64u);
BML_C_ABI_ASSERT(BmlBehaviorEditStepSize,
                 sizeof(BML_BehaviorEditStep) == 72u);
BML_C_ABI_ASSERT(BmlBehaviorEditProgramSize,
                 sizeof(BML_BehaviorEditProgram) == 152u);
BML_C_ABI_ASSERT(BmlBehaviorPlanSpecSize,
                 sizeof(BML_BehaviorPlanSpec) == 40u);
BML_C_ABI_ASSERT(BmlBehaviorPatchSpecSize,
                 sizeof(BML_BehaviorPatchSpec) == 40u);
BML_C_ABI_ASSERT(BmlBehaviorGraphEditSize,
                 sizeof(BML_BehaviorGraphEdit) == 192u);
BML_C_ABI_ASSERT(BmlBehaviorScriptEditSize,
                 sizeof(BML_BehaviorScriptEdit) == 184u);
#endif

void BML_TestCAbiMemoryOwnership(char **strings, wchar_t **wideStrings, size_t count) {
    BML_FreeStringArray(strings, count);
    BML_FreeWStringArray(wideStrings, count);
}

int BML_TestCAbiDirectoryListing(const char *dir, char ***outItems, size_t *outCount) {
    int (BML_CDECL *listFiles)(const char *, const char *, char ***, size_t *) =
        &BML_ListFilesUtf8Ex;
    int (BML_CDECL *listDirs)(const char *, const char *, char ***, size_t *) =
        &BML_ListDirectoriesUtf8Ex;
    if (!dir || !outItems || !outCount)
        return BML_ERROR_INVALID_PARAMETER;
    return listFiles != NULL && listDirs != NULL
        ? listFiles(dir, "*", outItems, outCount)
        : BML_ERROR_FAIL;
}

// Runtime directories use the explicit Context and caller-owned UTF-8 buffer.
int BML_TestCAbiContextDirectory(BML_ModContextHandle context, char *buffer,
                                size_t capacity, size_t *required) {
    const void *found = NULL;
    const BML_ModContextInterface *api;
    const int status = BML_GetInterface(BML_MOD_CONTEXT_INTERFACE_ID,
                                       BML_MOD_CONTEXT_INTERFACE_MAJOR, &found);
    if (status != BML_OK)
        return status;
    api = (const BML_ModContextInterface *)found;
    if (!BML_IFACE_HAS(api, BML_ModContextInterface, GetDirectory))
        return BML_ERROR_VERSION_MISMATCH;
    return api->GetDirectory(context, BML_DIR_LOADER, buffer, capacity, required);
}

int BML_TestCAbiDataShareWatchAndCancel(BML_DataShare *share,
                                        BML_ModContextHandle context,
                                        BML_DataShareWatch watch) {
    int (BML_CDECL *watchFn)(BML_DataShare *, BML_ModContextHandle,
                             const BML_DataShareWatchDesc *,
                             BML_DataShareWatch *, uint32_t *) =
        &BML_DataShare_Watch;
    int (BML_CDECL *cancel)(BML_DataShare *, BML_ModContextHandle,
                            BML_DataShareWatch) =
        &BML_DataShare_CancelWatch;
    BML_DataShareWatchDesc desc = {0};
    BML_DataShareEvent ev = {0};
    desc.StructSize = sizeof(desc);
    ev.StructSize = sizeof(ev);
    ev.Kind = BML_DATASHARE_EVENT_SET;
    ev.Flags = BML_DATASHARE_EVENT_INITIAL | BML_DATASHARE_EVENT_FINAL;
    return watchFn != NULL && cancel != NULL && desc.StructSize != 0 &&
        ev.StructSize != 0 &&
        (watch == BML_DATASHARE_INVALID_WATCH || (share != NULL && context != 0));
}

int BML_TestCAbiProviderInterface(BML_ModContextHandle context,
                                  const BML_InterfaceHeader *interfacePtr) {
    const void *found = NULL;
    int result = BML_RegisterInterface(context, interfacePtr);
    if (result != BML_OK)
        return result;
    result = BML_GetModInterfaceFor(context, interfacePtr->InterfaceId,
                                    interfacePtr->MajorVersion, &found);
    if (result != BML_OK || found == NULL)
        return result != BML_OK ? result : BML_ERROR_FAIL;
    return BML_UnregisterInterface(
        context, interfacePtr->InterfaceId, interfacePtr->MajorVersion);
}

// Interface.h and every interface struct built on it have to compile as C, since
// a Mod that is not written in C++ reaches this capability only through them.
// This walks the whole sequence a C caller goes through: the lookup, the member
// check, and the call.
int BML_TestCAbiSpeedrunInterface(BML_ModContextHandle context) {
    const void *found = NULL;
    const BML_SpeedrunInterfaceV2 *speedrun = NULL;
    BML_SpeedrunTimerState state = {0};

    if (BML_GetInterface(BML_SPEEDRUN_INTERFACE_ID, BML_SPEEDRUN_INTERFACE_MAJOR, &found) != BML_OK)
        return 0;
    speedrun = (const BML_SpeedrunInterfaceV2 *) found;
    if (!BML_IFACE_HAS(speedrun, BML_SpeedrunInterfaceV2, ClearTimerVisibleOverride))
        return 0;
    if (speedrun->ReadTimerState(&state) != BML_OK)
        return 0;
    if (speedrun->SetTimerVisible(context, 1u) != BML_OK ||
        speedrun->ClearTimerVisibleOverride(context) != BML_OK)
        return 0;
    return state.ElapsedTime >= 0.0f;
}

static int BML_CDECL BML_TestCAbiExecuteCommand(
    void *userData, const BML_CommandInvocation *invocation) {
    if (userData == NULL || invocation == NULL ||
        invocation->StructSize < BML_COMMAND_INVOCATION_1_0_SIZE)
        return 1;
    return invocation->Write(
        invocation->OutputContext, "executed", sizeof("executed") - 1u) == BML_OK
        ? 0
        : 1;
}

static int BML_CDECL BML_TestCAbiCompleteCommand(
    void *userData, const BML_CommandCompletionRequest *request,
    const BML_CommandCompletion *completion) {
    if (userData == NULL || request == NULL || completion == NULL ||
        request->StructSize < BML_COMMAND_COMPLETION_REQUEST_1_0_SIZE ||
        completion->StructSize < BML_COMMAND_COMPLETION_1_0_SIZE)
        return BML_ERROR_INVALID_PARAMETER;
    return completion->Add(
        completion->Context, request->Prefix,
        request->Prefix != NULL ? strlen(request->Prefix) : 0u);
}

static int BML_CDECL BML_TestCAbiVisitCommand(
    void *userData, const BML_CommandInfo *info) {
    int *count = (int *) userData;
    if (count == NULL || info == NULL ||
        info->StructSize < BML_COMMAND_INFO_1_0_SIZE)
        return BML_ERROR_MALFORMED_MESSAGE;
    ++*count;
    return BML_OK;
}

int BML_TestCAbiCommandInterface(BML_ModContextHandle context, void *userData) {
    const void *found = NULL;
    const BML_CommandInterfaceV2 *command = NULL;
    BML_CommandHandle handle = BML_COMMAND_INVALID_HANDLE;
    int commandStatus = 1;
    int visited = 0;
    const BML_CommandDefinition definition = {
        sizeof(BML_CommandDefinition),
        "c-abi-command",
        "cabi",
        "C ABI command",
        "c-abi-command",
        "test",
        BML_COMMAND_NONE,
        userData,
        &BML_TestCAbiExecuteCommand,
        &BML_TestCAbiCompleteCommand,
        NULL,
    };

    if (BML_GetInterface(BML_COMMAND_INTERFACE_ID,
                         BML_COMMAND_INTERFACE_MAJOR, &found) != BML_OK)
        return 0;
    command = (const BML_CommandInterfaceV2 *) found;
    if (!BML_IFACE_HAS(command, BML_CommandInterfaceV2, ExecuteLine))
        return 0;
    if (command->Register(context, &definition, &handle) != BML_OK)
        return 0;
    if (command->SetEnabled(context, handle, 1) != BML_OK)
        return 0;
    if (command->Find("cabi", &BML_TestCAbiVisitCommand, &visited) != BML_OK ||
        command->Visit(&BML_TestCAbiVisitCommand, &visited) != BML_OK ||
        visited < 2)
        return 0;
    if (command->ExecuteLine("c-abi-command", &commandStatus) != BML_OK)
        return 0;
    return command->Unregister(context, handle) == BML_OK && commandStatus == 0;
}

// The CK time interface uses a C POD and exposes the raw 32-bit tick counter.
int BML_TestCAbiTimeInterface(void) {
    const void *found = NULL;
    const BML_TimeInterface *time = NULL;
    BML_TimeClock clock = {0};

    if (BML_GetInterface(BML_TIME_INTERFACE_ID, BML_TIME_INTERFACE_MAJOR, &found) != BML_OK)
        return 0;
    time = (const BML_TimeInterface *) found;
    if (!BML_IFACE_HAS(time, BML_TimeInterface, ReadClock))
        return 0;
    return time->ReadClock(&clock) == BML_OK;
}

// The UI interface is mostly commands rather than reads, and its HUD bitmask is an
// enum, so this checks that a void-argument member, a string argument, and the
// BML_UI_HUD_* values are all reachable the C way.
// The gameplay collections are read as a count and then one row at a time, which
// is the shape a C caller has to walk without a std::vector to hand back.
int BML_TestCAbiGameplayInterface(void) {
    const void *found = NULL;
    const BML_GameplayInterface *gameplay = NULL;
    BML_GameplayLevelState level;
    BML_GameplayEnergyState energy;
    BML_GameplayCatalogEntry entry;
    int cheatEnabled = 0;
    int highScore = 0;
    int highScoreStatus = BML_ERROR_FAIL;
    size_t count = 0;
    size_t index = 0;

    if (BML_GetInterface(BML_GAMEPLAY_INTERFACE_ID, BML_GAMEPLAY_INTERFACE_MAJOR, &found) != BML_OK)
        return 0;
    gameplay = (const BML_GameplayInterface *) found;
    if (!BML_IFACE_HAS(gameplay, BML_GameplayInterface, ReadCheatEnabled))
        return 0;

    if (gameplay->ReadCheatEnabled(&cheatEnabled) != BML_OK ||
        (cheatEnabled != 0 && cheatEnabled != 1))
        return 0;
    highScoreStatus = gameplay->ReadHighScore(&highScore);
    if (highScoreStatus != BML_OK && highScoreStatus != BML_ERROR_UNAVAILABLE)
        return 0;

    if (gameplay->ReadLevel(&level) != BML_OK || gameplay->ReadEnergy(&energy) != BML_OK)
        return 0;
    if (gameplay->ReadCatalogCount(&count) != BML_OK)
        return 0;
    for (index = 0; index < count; ++index) {
        if (gameplay->ReadCatalogEntry(index, &entry) != BML_OK)
            return 0;
        if (entry.FileLength < (int) strlen(entry.File))
            return 0;
    }
    return gameplay->ReadCatalogEntry(count, &entry) == BML_ERROR_NOT_FOUND;
}

// The scene interface is the one that writes text back, so this also checks the
// fixed-capacity Name buffer next to its NameLength from C: a name longer than the
// buffer is still terminated, and NameLength says how long it really was.
int BML_TestCAbiSceneInterface(BML_ModContextHandle context, const char *name) {
    const void *found = NULL;
    const BML_SceneInterface *scene = NULL;
    BML_ObjectRef reference;
    BML_SceneObjectInfo info;
    BML_SceneEntityTransform transform;

    if (BML_GetInterface(BML_SCENE_INTERFACE_ID, BML_SCENE_INTERFACE_MAJOR, &found) != BML_OK)
        return 0;
    scene = (const BML_SceneInterface *) found;
    if (!BML_IFACE_HAS(scene, BML_SceneInterface, SetWidescreenAdjustment))
        return 0;

    reference.Domain = 0u;
    reference.Slot = 0u;
    reference.Generation = 0u;
    if (scene->FindObject(name, &reference) != BML_OK)
        return 0;
    if (reference.Domain == 0u)
        return scene->SkipNextRender(context) == BML_OK &&
               scene->SetWidescreenAdjustment(context, 0u) == BML_OK;

    if (scene->ReadObject(reference, &info) != BML_OK)
        return 0;
    if (info.NameLength >= (int) BML_SCENE_NAME_CAPACITY)
        return strlen(info.Name) == BML_SCENE_NAME_CAPACITY - 1u;

    return scene->ReadEntityTransform(reference, &transform) != BML_ERROR_INVALID_PARAMETER &&
           scene->FindObjectOfClass(info.Name, info.ClassId, &reference) == BML_OK;
}

int BML_TestCAbiUIInterface(BML_ModContextHandle context, const char *message) {
    const void *found = NULL;
    const BML_UIInterfaceV2 *ui = NULL;
    BML_UIHUDState hud = BML_UI_HUD_STATE_INIT;
    BML_UIInputCapture capture = BML_UI_INPUT_CAPTURE_INIT;

    if (BML_GetInterface(BML_UI_INTERFACE_ID, BML_UI_INTERFACE_MAJOR, &found) != BML_OK)
        return 0;
    ui = (const BML_UIInterfaceV2 *) found;
    if (!BML_IFACE_HAS(ui, BML_UIInterfaceV2, ReadInputCapture))
        return 0;
    if (ui->ReadHUDState(&hud) != BML_OK || ui->ReadInputCapture(&capture) != BML_OK)
        return 0;
    if (ui->AddMessage(message) != BML_OK || ui->ClearMessages() != BML_OK)
        return 0;
    if (ui->SetHUDMode(context, hud.ConfiguredMode | BML_UI_HUD_TITLE | BML_UI_HUD_FPS |
                                    BML_UI_HUD_SR) != BML_OK)
        return 0;
    return ui->SetHUDElementOverride(context, BML_UI_HUD_TITLE, 0u) == BML_OK &&
           ui->SetHUDElementOverride(context, BML_UI_HUD_FPS, 1u) == BML_OK &&
           ui->ClearHUDElementOverride(context, BML_UI_HUD_TITLE) == BML_OK &&
           ui->ClearAllHUDOverrides(context) == BML_OK;
}

static int BML_CDECL BML_TestCAbiDrawModMenuPage(
    void *userData, BML_ModMenuPageFrame *frame) {
    if (userData == NULL || frame == NULL ||
        frame->StructSize < BML_MOD_MENU_PAGE_FRAME_1_0_SIZE) {
        return BML_ERROR_INVALID_PARAMETER;
    }
    frame->Action = BML_MOD_MENU_PAGE_NONE;
    return BML_OK;
}

static int BML_CDECL BML_TestCAbiEnterModMenuPage(
    void *userData, BML_ModMenuPageEnterReason reason) {
    return userData != NULL && reason == BML_MOD_MENU_PAGE_ENTER_PUSH
        ? BML_OK : BML_ERROR_INVALID_PARAMETER;
}

static int BML_CDECL BML_TestCAbiLeaveModMenuPage(
    void *userData, BML_ModMenuPageLeaveReason reason) {
    if (userData == NULL)
        return BML_ERROR_INVALID_PARAMETER;
    return reason == BML_MOD_MENU_PAGE_LEAVE_BACK ||
           reason == BML_MOD_MENU_PAGE_LEAVE_CLOSE
        ? BML_OK
        : BML_ERROR_MALFORMED_MESSAGE;
}

static void BML_CDECL BML_TestCAbiReleaseModMenuPage(void *userData) {
    (void) userData;
}

int BML_TestCAbiModMenuInterface(BML_ModContextHandle context, void *userData) {
    const void *found = NULL;
    const BML_ModMenuInterfaceV2 *menu = NULL;
    BML_ModMenuPage page = {
        sizeof(BML_ModMenuPage),
        "diagnostics",
        "Diagnostics",
        "Runtime details",
        userData,
        &BML_TestCAbiDrawModMenuPage,
        &BML_TestCAbiEnterModMenuPage,
        &BML_TestCAbiLeaveModMenuPage,
        &BML_TestCAbiReleaseModMenuPage,
        BML_MOD_MENU_PAGE_VISIBLE,
    };

    if (BML_GetInterface(BML_MOD_MENU_INTERFACE_ID, BML_MOD_MENU_INTERFACE_MAJOR, &found) != BML_OK)
        return 0;
    menu = (const BML_ModMenuInterfaceV2 *) found;
    if (!BML_IFACE_HAS(menu, BML_ModMenuInterfaceV2, CloseMapMenu))
        return 0;
    return menu->RegisterPage(context, &page) == BML_OK &&
           menu->OpenModsMenu(context) == BML_OK &&
           menu->CloseModsMenu(context) == BML_OK &&
           menu->OpenMapMenu(context) == BML_OK &&
           menu->CloseMapMenu(context) == BML_OK;
}

int BML_TestCAbiBehaviorInterface(BML_BehaviorRun run) {
    const void *found = NULL;
    const BML_BehaviorInterfaceV2 *behavior = NULL;
    BML_BehaviorStatus status = {sizeof(status)};
    uint32_t frameCount = 0;
    uint32_t payloadSize = 0;

    if (BML_GetInterface(BML_BEHAVIOR_INTERFACE_ID,
                         BML_BEHAVIOR_INTERFACE_MAJOR, &found) != BML_OK)
        return 0;
    behavior = (const BML_BehaviorInterfaceV2 *) found;
    if (!BML_IFACE_HAS(behavior, BML_BehaviorInterfaceV2, CloseRun))
        return 0;
    if (behavior->Header.MinorVersion >= 1 &&
        !BML_IFACE_HAS(behavior, BML_BehaviorInterfaceV2, ReadLiveLayout))
        return 0;
    if (behavior->Header.MinorVersion >= 5 &&
        !BML_IFACE_HAS(behavior, BML_BehaviorInterfaceV2, Configure))
        return 0;
    if (behavior->Header.MinorVersion >= 1 &&
        !BML_BEHAVIOR_HAS_2_1(behavior))
        return 0;
    return behavior->TakeFrames(run, NULL, 0, sizeof(BML_BehaviorRunFrame),
                                NULL, 0, &frameCount, &payloadSize,
                                &status) == BML_ERROR_BUFFER_TOO_SMALL;
}

static int BML_CDECL BML_TestCAbiGameEvent(void *userData, BML_ModContextHandle context,
                                           const BML_GameEventPayload *event) {
    (void)userData;
    (void)context;
    return event && event->StructSize >= BML_GAME_EVENT_PAYLOAD_1_0_SIZE ? BML_OK
                                                                         : BML_ERROR_INVALID_PARAMETER;
}

int BML_TestCAbiEventInterface(BML_ModContextHandle context, BML_EventHandle *outHandle) {
    const void *found = NULL;
    const BML_EventInterface *events = NULL;
    BML_GameEventSubscription sub = {
        sizeof(BML_GameEventSubscription),
        BML_GAME_EVENT_ANY,
        &BML_TestCAbiGameEvent,
        NULL,
        NULL,
    };
    int status;
    if (!outHandle)
        return BML_ERROR_INVALID_PARAMETER;
    status = BML_GetInterface(BML_EVENT_INTERFACE_ID, BML_EVENT_INTERFACE_MAJOR, &found);
    if (status != BML_OK)
        return status;
    events = (const BML_EventInterface *)found;
    if (!BML_IFACE_HAS(events, BML_EventInterface, Unsubscribe))
        return BML_ERROR_VERSION_MISMATCH;
    status = events->SubscribeGame(context, &sub, outHandle);
    if (status != BML_OK)
        return status;
    return events->Unsubscribe(context, *outHandle);
}
