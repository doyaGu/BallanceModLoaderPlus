#pragma once
#include <BML/Behavior.h>

BML_BEGIN_CDECLS

static inline BML_BehaviorGuid BML_CDECL BML_BBPerSecondGuid(void) {
    const BML_BehaviorGuid guid = {0x448e54ce, 0x75a655c5};
    return guid;
}

static inline int BML_CDECL BML_BBReadRate(void *user, BML_ModContextHandle ctx,
                                           BML_BehaviorHandle outputs, BML_BehaviorEmit emit,
                                           void *sink) {
    const BML_BehaviorInterface *api = (const BML_BehaviorInterface *)user;
    float value;
    size_t size = sizeof(value);
    BML_BehaviorValue result = {BML_BehaviorFloatType(), &value, sizeof(value)};
    int rc = api->GetOutput(ctx, outputs, BML_BehaviorIndex(0), result.Type, &value, &size);
    return rc == BML_OK ? emit(sink, &result) : rc;
}

static inline int BML_CDECL BML_BBPerSecond(const BML_BehaviorInterface *api, float rate,
                                            BML_BehaviorRequest *out) {
    BML_BehaviorRequest req = {0};
    BML_BehaviorValue value = {BML_BehaviorFloatType(), &rate, sizeof(rate)};
    int rc;
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = req;
    rc = BML_BehaviorCheck(api);
    if (rc != BML_OK)
        return rc;
    rc = api->CreateBlock(BML_BBPerSecondGuid(), &req.Description);
    if (rc)
        return rc;
    rc = api->SetPin(req.Description, BML_BehaviorIndex(0), &value);
    if (rc) {
        api->Release(0, req.Description);
        return rc;
    }
    req.StructSize = sizeof(req);
    req.Extract = BML_BBReadRate;
    req.UserData = (void *)api;
    *out = req;
    return BML_OK;
}

BML_END_CDECLS
