#include "BML/Behavior.h"

#include <stddef.h>
#include <stdint.h>

#define BML_BEHAVIOR_ABI_ASSERT(name, expression) \
    typedef char name[(expression) ? 1 : -1]

BML_BEHAVIOR_ABI_ASSERT(BehaviorGuidSize,
                        sizeof(BML_BehaviorGuid) == 8u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorInterfaceMajor,
                        BML_BEHAVIOR_INTERFACE_MAJOR == 2u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorInterfaceMinor,
                        BML_BEHAVIOR_INTERFACE_MINOR == 1u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorSubmissionAppendOnly,
                        offsetof(BML_BehaviorInterfaceV2, SubmitEdit) ==
                            BML_BEHAVIOR_INTERFACE_1_0_SIZE);
BML_BEHAVIOR_ABI_ASSERT(BehaviorLiveAccessAppendOnly,
                        offsetof(BML_BehaviorInterfaceV2, ReadNodeState) ==
                            BML_BEHAVIOR_INTERFACE_2_0_SIZE);
BML_BEHAVIOR_ABI_ASSERT(BehaviorNodeStateSize,
                        sizeof(BML_BehaviorNodeState) == 48u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorActivateRequestSize,
                        sizeof(BML_BehaviorActivateRequest) == 32u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorSubmissionInfoSize,
                        sizeof(BML_BehaviorSubmissionInfo) == 604u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorInstallationSize,
                        sizeof(BML_BehaviorInstallation) == 56u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorValueAlignment,
                        BML_BEHAVIOR_VALUE_ALIGNMENT == 4u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorLastError,
                        BML_BEHAVIOR_ERROR_WRONG_THREAD == 50u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorStatusSize,
                        sizeof(BML_BehaviorStatus) == 296u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorFailuresSize,
                        sizeof(BML_BehaviorFailures) == 596u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorFramePolicySize,
                        sizeof(BML_BehaviorFramePolicy) == 16u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorFrameSize,
                        sizeof(BML_BehaviorRunFrame) == 64u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorOutRecordSize,
                        sizeof(BML_BehaviorOutRecord) == 20u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorPoutRecordSize,
                        sizeof(BML_BehaviorPoutRecord) == 40u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorDiagnosticRecordSize,
                        sizeof(BML_BehaviorDiagnosticRecord) == 44u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorPrototypeRefSize,
                        sizeof(BML_BehaviorPrototypeRef) == 24u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorRunPrototypeOffset,
                        offsetof(BML_BehaviorRunInfo, Prototype) == 16u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorRunStatusOffset,
                        offsetof(BML_BehaviorRunInfo, Status) == 40u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorRunInfoSize,
                        sizeof(BML_BehaviorRunInfo) == 336u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorManagerInfoSize,
                        sizeof(BML_BehaviorManagerInfo) == 16u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorPrototypeInfoSize,
                        sizeof(BML_BehaviorPrototypeInfo) == 96u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorSlotRecordSize,
                        sizeof(BML_BehaviorSlotRecord) == 48u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorLayoutSize,
                        sizeof(BML_BehaviorLayout) == 128u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorGraphPortSize,
                        sizeof(BML_BehaviorGraphPort) == 64u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorGraphNodeSize,
                        sizeof(BML_BehaviorGraphNode) == 104u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorGraphLinkSize,
                        sizeof(BML_BehaviorGraphLink) == 80u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorGraphLinkSourceOrderOffset,
                        offsetof(BML_BehaviorGraphLink, SourceOrder) == 64u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorGraphOperationSize,
                        sizeof(BML_BehaviorGraphOperation) == 80u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorGraphSize,
                        sizeof(BML_BehaviorGraph) == 64u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorGraphValueSize,
                        sizeof(BML_BehaviorGraphValue) == 32u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorPlanInfoSize,
                        sizeof(BML_BehaviorPlanInfo) == 320u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorPlanInstanceSize,
                        sizeof(BML_BehaviorPlanInstance) == 64u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorNodeRefSize,
                        sizeof(BML_BehaviorNodeRef) == 24u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorPatchInfoSize,
                        sizeof(BML_BehaviorPatchInfo) == 312u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorHookContextSize,
                        sizeof(BML_BehaviorHookContext) == 52u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorWatchInfoSize,
                        sizeof(BML_BehaviorWatchInfo) == 304u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorScriptInfoSize,
                        sizeof(BML_BehaviorScriptInfo) == 352u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorEditOperandOffset,
                        offsetof(BML_BehaviorEditStep, Operand) == 36u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorEditNumberOffset,
                        offsetof(BML_BehaviorEditStep, Number) == 44u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorEditTypeOffset,
                        offsetof(BML_BehaviorEditStep, Type) == 48u);

#if UINTPTR_MAX == UINT32_MAX
BML_BEHAVIOR_ABI_ASSERT(BehaviorSelectorSize,
                        sizeof(BML_BehaviorSelector) == 24u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorBindingSize,
                        sizeof(BML_BehaviorBinding) == 108u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorGenerationOffset,
                        offsetof(BML_BehaviorBlock,
                                 PrototypeGeneration) == 80u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorBlockSize,
                        sizeof(BML_BehaviorBlock) == 88u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorPrototypeQuerySize,
                        sizeof(BML_BehaviorPrototypeQuery) == 64u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorInterfaceSize,
                        sizeof(BML_BehaviorInterfaceV2) == 280u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorInterface20Size,
                        BML_BEHAVIOR_INTERFACE_2_0_SIZE == 264u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorInterface10Size,
                        BML_BEHAVIOR_INTERFACE_1_0_SIZE == 212u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorSlotTargetSize,
                        sizeof(BML_BehaviorSlotTarget) == 64u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorScriptSpecSize,
                        sizeof(BML_BehaviorScriptSpec) == 104u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorSlotRefSize,
                        sizeof(BML_BehaviorSlotRef) == 48u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorValueRefSize,
                        sizeof(BML_BehaviorValueRef) == 56u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorWatchValueSize,
                        sizeof(BML_BehaviorWatchValue) == 92u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorWatchEventSize,
                        sizeof(BML_BehaviorWatchEvent) == 224u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorWatchFunctionSize,
                        sizeof(BML_BehaviorWatchFunction) == 20u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorWatchSpecSize,
                        sizeof(BML_BehaviorWatchSpec) == 80u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorHookFunctionSize,
                        sizeof(BML_BehaviorHookFunction) == 20u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorHookBlockSize,
                        sizeof(BML_BehaviorHookBlock) == 16u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorEditOrderSize,
                        sizeof(BML_BehaviorEditOrder) == 24u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorOperationSpecSize,
                        sizeof(BML_BehaviorOperationSpec) == 36u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorPortRefSize,
                        sizeof(BML_BehaviorPortRef) == 56u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorEditStepSize,
                        sizeof(BML_BehaviorEditStep) == 64u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorNodePatternSize,
                        sizeof(BML_BehaviorNodePattern) == 56u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorEditProgramSize,
                        sizeof(BML_BehaviorEditProgram) == 76u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorPlanSpecSize,
                        sizeof(BML_BehaviorPlanSpec) == 28u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorPatchSpecSize,
                        sizeof(BML_BehaviorPatchSpec) == 28u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorGraphEditSize,
                        sizeof(BML_BehaviorGraphEdit) == 120u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorScriptEditSize,
                        sizeof(BML_BehaviorScriptEdit) == 104u);
#else
BML_BEHAVIOR_ABI_ASSERT(BehaviorSelectorSize,
                        sizeof(BML_BehaviorSelector) == 32u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorBindingSize,
                        sizeof(BML_BehaviorBinding) == 120u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorGenerationOffset,
                        offsetof(BML_BehaviorBlock,
                                 PrototypeGeneration) == 120u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorBlockSize,
                        sizeof(BML_BehaviorBlock) == 128u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorPrototypeQuerySize,
                        sizeof(BML_BehaviorPrototypeQuery) == 96u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorInterfaceSize,
                        sizeof(BML_BehaviorInterfaceV2) == 560u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorInterface20Size,
                        BML_BEHAVIOR_INTERFACE_2_0_SIZE == 528u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorInterface10Size,
                        BML_BEHAVIOR_INTERFACE_1_0_SIZE == 424u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorSlotTargetSize,
                        sizeof(BML_BehaviorSlotTarget) == 72u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorScriptSpecSize,
                        sizeof(BML_BehaviorScriptSpec) == 192u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorSlotRefSize,
                        sizeof(BML_BehaviorSlotRef) == 56u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorValueRefSize,
                        sizeof(BML_BehaviorValueRef) == 64u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorWatchValueSize,
                        sizeof(BML_BehaviorWatchValue) == 96u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorWatchEventSize,
                        sizeof(BML_BehaviorWatchEvent) == 232u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorWatchFunctionSize,
                        sizeof(BML_BehaviorWatchFunction) == 40u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorWatchSpecSize,
                        sizeof(BML_BehaviorWatchSpec) == 88u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorHookFunctionSize,
                        sizeof(BML_BehaviorHookFunction) == 40u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorHookBlockSize,
                        sizeof(BML_BehaviorHookBlock) == 16u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorEditOrderSize,
                        sizeof(BML_BehaviorEditOrder) == 40u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorOperationSpecSize,
                        sizeof(BML_BehaviorOperationSpec) == 36u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorPortRefSize,
                        sizeof(BML_BehaviorPortRef) == 64u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorEditStepSize,
                        sizeof(BML_BehaviorEditStep) == 72u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorNodePatternSize,
                        sizeof(BML_BehaviorNodePattern) == 72u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorEditProgramSize,
                        sizeof(BML_BehaviorEditProgram) == 152u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorPlanSpecSize,
                        sizeof(BML_BehaviorPlanSpec) == 40u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorPatchSpecSize,
                        sizeof(BML_BehaviorPatchSpec) == 40u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorGraphEditSize,
                        sizeof(BML_BehaviorGraphEdit) == 192u);
BML_BEHAVIOR_ABI_ASSERT(BehaviorScriptEditSize,
                        sizeof(BML_BehaviorScriptEdit) == 184u);
#endif

static int BML_BEHAVIOR_CALL BehaviorOpenSessionSignature(
    BML_ModContextHandle ctx,
    BML_BehaviorSession *session,
    BML_BehaviorStatus *status) {
    (void) ctx;
    (void) session;
    (void) status;
    return BML_OK;
}

static int (BML_BEHAVIOR_CALL *BehaviorOpenSessionPointer)(
    BML_ModContextHandle,
    BML_BehaviorSession *,
    BML_BehaviorStatus *) = &BehaviorOpenSessionSignature;

static int BML_BEHAVIOR_CALL BehaviorWatchSignature(
    void *state,
    const BML_BehaviorWatchEvent *event) {
    (void) state;
    (void) event;
    return BML_BEHAVIOR_WATCH_OK;
}

static BML_BehaviorWatchCallback BehaviorWatchPointer =
    &BehaviorWatchSignature;

static int BML_BEHAVIOR_CALL BehaviorCreateScriptSignature(
    BML_BehaviorSession session,
    const BML_BehaviorScriptSpec *spec,
    BML_BehaviorScript *script,
    BML_BehaviorScriptInfo *info,
    BML_BehaviorStatus *status) {
    (void) session;
    (void) spec;
    (void) script;
    (void) info;
    (void) status;
    return BML_OK;
}

static int (BML_BEHAVIOR_CALL *BehaviorCreateScriptPointer)(
    BML_BehaviorSession,
    const BML_BehaviorScriptSpec *,
    BML_BehaviorScript *,
    BML_BehaviorScriptInfo *,
    BML_BehaviorStatus *) = &BehaviorCreateScriptSignature;

int BML_TestBehaviorCAbi(void) {
    return BehaviorOpenSessionPointer != 0 && BehaviorWatchPointer != 0 &&
           BehaviorCreateScriptPointer != 0;
}
