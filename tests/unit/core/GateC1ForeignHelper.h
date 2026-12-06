#ifndef BML_TEST_GATE_C1_FOREIGN_HELPER_H
#define BML_TEST_GATE_C1_FOREIGN_HELPER_H

#include "BML/Command.h"
#include "BML/DataShare.h"
#include "BML/Events.h"
#include "BML/Imc.h"
#include "BML/ImGui.h"
#include "BML/Interface.h"
#include "BML/ModMenu.h"

#if defined(_WIN32) || defined(__CYGWIN__)
#ifdef GATE_C1_FOREIGN_EXPORTS
#define GATE_C1_FOREIGN_API __declspec(dllexport)
#else
#define GATE_C1_FOREIGN_API __declspec(dllimport)
#endif
#else
#define GATE_C1_FOREIGN_API __attribute__((visibility("default")))
#endif

namespace GateC1Test {

using GetModInterfaceForFn = int(BML_CDECL *)(BML_ModContextHandle,
                                              const char *,
                                              uint16_t,
                                              const void **);
using DataShareWatchFn = int(BML_CDECL *)(BML_DataShare *,
                                          BML_ModContextHandle,
                                          const BML_DataShareWatchDesc *,
                                          BML_DataShareWatch *,
                                          uint32_t *);
using ImcOpenClientFn = int(BML_CDECL *)(BML_ModContextHandle, BML_ImcClient *);

GATE_C1_FOREIGN_API int ForwardGetModInterfaceFromShared(
    GetModInterfaceForFn fn,
    BML_ModContextHandle ctx,
    const char *interfaceId,
    uint16_t majorVersion,
    const void **outInterface);

GATE_C1_FOREIGN_API int ForwardDataShareWatchFromShared(
    DataShareWatchFn fn,
    BML_DataShare *share,
    BML_ModContextHandle ctx,
    const BML_DataShareWatchDesc *desc,
    BML_DataShareWatch *outWatch,
    uint32_t *outOutcome);

GATE_C1_FOREIGN_API int ForwardImcOpenClientFromShared(
    ImcOpenClientFn fn,
    BML_ModContextHandle ctx,
    BML_ImcClient *outClient);

GATE_C1_FOREIGN_API BML_DataShareWatchCallback ForeignDataShareWatchCallback();
GATE_C1_FOREIGN_API BML_CommandExecute ForeignCommandExecute();
GATE_C1_FOREIGN_API BML_ModMenuPageDraw ForeignModMenuDraw();
GATE_C1_FOREIGN_API BML_GameEventCallback ForeignGameEventCallback();
GATE_C1_FOREIGN_API BML_EventReleaseCallback ForeignEventReleaseCallback();
GATE_C1_FOREIGN_API BML_ImGuiDeferredDrawCallback ForeignDeferredDrawCallback();
GATE_C1_FOREIGN_API const void *ForeignInterfaceHeader();

} // namespace GateC1Test

#endif // BML_TEST_GATE_C1_FOREIGN_HELPER_H
