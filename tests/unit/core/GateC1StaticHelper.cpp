#include "GateC1StaticHelper.h"

namespace GateC1Test {

int ForwardGetModInterfaceFromStatic(BML_ModContextHandle ctx,
                                     const char *interfaceId,
                                     uint16_t majorVersion,
                                     const void **outInterface) {
    return BML_GetModInterfaceFor(ctx, interfaceId, majorVersion, outInterface);
}

int ForwardDataShareWatchFromStatic(BML_DataShare *share,
                                    BML_ModContextHandle ctx,
                                    const BML_DataShareWatchDesc *desc,
                                    BML_DataShareWatch *outWatch,
                                    uint32_t *outOutcome) {
    return BML_DataShare_Watch(share, ctx, desc, outWatch, outOutcome);
}

int ForwardImcOpenClientFromStatic(BML_ModContextHandle ctx,
                                   BML_ImcClient *outClient) {
    return BML_Imc_OpenClient(ctx, outClient);
}

} // namespace GateC1Test
