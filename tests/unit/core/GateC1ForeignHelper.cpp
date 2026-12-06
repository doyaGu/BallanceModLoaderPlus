#include "GateC1ForeignHelper.h"

namespace GateC1Test {
namespace {

void BML_CDECL ForeignWatchCallbackImpl(const BML_DataShareEvent *, void *) {}

int BML_CDECL ForeignCommandExecuteImpl(void *, const BML_CommandInvocation *) {
    return BML_COMMAND_STATUS_SUCCESS;
}

int BML_CDECL ForeignMenuDrawImpl(void *, BML_ModMenuPageFrame *) {
    return BML_OK;
}

int BML_CDECL ForeignGameEventImpl(void *, BML_ModContextHandle, const BML_GameEventPayload *) {
    return BML_OK;
}

void BML_CDECL ForeignEventReleaseImpl(void *) {}

void BML_CDECL ForeignDeferredDrawImpl(void *, const void *, const void *) {}

const char kForeignInterfaceId[] = "test.gate_c1.foreign";
const BML_InterfaceHeader kForeignInterfaceHeader =
    BML_IFACE_HEADER(BML_InterfaceHeader, kForeignInterfaceId, 1, 0);

} // namespace

int ForwardGetModInterfaceFromShared(GetModInterfaceForFn fn,
                                     BML_ModContextHandle ctx,
                                     const char *interfaceId,
                                     uint16_t majorVersion,
                                     const void **outInterface) {
    return fn ? fn(ctx, interfaceId, majorVersion, outInterface)
              : BML_ERROR_INVALID_PARAMETER;
}

int ForwardDataShareWatchFromShared(DataShareWatchFn fn,
                                    BML_DataShare *share,
                                    BML_ModContextHandle ctx,
                                    const BML_DataShareWatchDesc *desc,
                                    BML_DataShareWatch *outWatch,
                                    uint32_t *outOutcome) {
    return fn ? fn(share, ctx, desc, outWatch, outOutcome)
              : BML_ERROR_INVALID_PARAMETER;
}

int ForwardImcOpenClientFromShared(ImcOpenClientFn fn,
                                   BML_ModContextHandle ctx,
                                   BML_ImcClient *outClient) {
    return fn ? fn(ctx, outClient) : BML_ERROR_INVALID_PARAMETER;
}

BML_DataShareWatchCallback ForeignDataShareWatchCallback() {
    return &ForeignWatchCallbackImpl;
}

BML_CommandExecute ForeignCommandExecute() {
    return &ForeignCommandExecuteImpl;
}

BML_ModMenuPageDraw ForeignModMenuDraw() {
    return &ForeignMenuDrawImpl;
}

BML_GameEventCallback ForeignGameEventCallback() {
    return &ForeignGameEventImpl;
}

BML_EventReleaseCallback ForeignEventReleaseCallback() {
    return &ForeignEventReleaseImpl;
}

BML_ImGuiDeferredDrawCallback ForeignDeferredDrawCallback() {
    return &ForeignDeferredDrawImpl;
}

const void *ForeignInterfaceHeader() {
    return &kForeignInterfaceHeader;
}

} // namespace GateC1Test
