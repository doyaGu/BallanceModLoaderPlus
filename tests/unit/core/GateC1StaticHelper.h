#ifndef BML_TEST_GATE_C1_STATIC_HELPER_H
#define BML_TEST_GATE_C1_STATIC_HELPER_H

#include "BML/DataShare.h"
#include "BML/Imc.h"
#include "BML/Interface.h"

namespace GateC1Test {

int ForwardGetModInterfaceFromStatic(BML_ModContextHandle ctx,
                                     const char *interfaceId,
                                     uint16_t majorVersion,
                                     const void **outInterface);

int ForwardDataShareWatchFromStatic(BML_DataShare *share,
                                    BML_ModContextHandle ctx,
                                    const BML_DataShareWatchDesc *desc,
                                    BML_DataShareWatch *outWatch,
                                    uint32_t *outOutcome);

int ForwardImcOpenClientFromStatic(BML_ModContextHandle ctx,
                                   BML_ImcClient *outClient);

} // namespace GateC1Test

#endif // BML_TEST_GATE_C1_STATIC_HELPER_H
