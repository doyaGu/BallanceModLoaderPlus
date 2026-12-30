#include "BehaviorCProbe.h"

int BML_TestBehaviorFromC(uintptr_t mod, uint32_t ownerId, BML_BehaviorGuid prototype,
                          BML_BehaviorCProbeResult *result) {
    const void *table = NULL;
    const BML_BehaviorInterface *api;
    const BML_BehaviorContextInterface *context;
    BML_ModContextHandle ctx = 0;
    BML_BehaviorRequest request = {0};
    BML_BehaviorHandle output = 0;
    BML_BehaviorKey number = {1, NULL}, done = {0, "Done"};
    uint32_t id = 0, active = 0;
    int32_t value = 0;
    size_t size = sizeof value;
    if (!result || result->StructSize != sizeof *result)
        return BML_ERROR_INVALID_PARAMETER;
    result->Checks = 0;
    result->Code = BML_ERROR_VERSION_MISMATCH;
    if (BML_GetInterface(BML_BEHAVIOR_INTERFACE_ID, 1, &table) != BML_ERROR_VERSION_MISMATCH || table)
        return result->Code;
    if (BML_GetInterface("bml.behavior.v2", 2, &table) != BML_ERROR_NOT_FOUND || table)
        return result->Code;
    result->Checks |= BML_BEHAVIOR_C_PROBE_MAJOR;
    if (BML_GetInterface(BML_BEHAVIOR_INTERFACE_ID, 2, &table) != BML_OK)
        return result->Code;
    api = (const BML_BehaviorInterface *)table;
    if (BML_BehaviorCheck(api) || api->Header.MinorVersion != 0)
        return result->Code;
    result->Checks |= BML_BEHAVIOR_C_PROBE_INTERFACE;
    if (BML_GetInterface(BML_BEHAVIOR_CONTEXT_ID, BML_BEHAVIOR_CONTEXT_MAJOR, &table) != BML_OK)
        return result->Code;
    context = (const BML_BehaviorContextInterface *)table;
    if (!context || context->Header.StructSize < sizeof *context ||
        context->Acquire(mod, &ctx) || !ctx)
        return result->Code;
    {
        BML_ModContextHandle duplicate = 0, invalid = ctx;
        BML_ObjectRef denied = {1, 2, 3};
        if (context->Acquire(mod, &duplicate) != BML_OK || duplicate != ctx ||
            context->Acquire(UINTPTR_MAX, &invalid) != BML_ERROR_ACCESS_DENIED || invalid ||
            context->Reference(0, ownerId, &denied) != BML_ERROR_INVALID_HANDLE ||
            denied.Domain || denied.Slot || denied.Generation)
            return result->Code = BML_ERROR_ACCESS_DENIED;
    }
    result->Checks |= BML_BEHAVIOR_C_PROBE_CONTEXT;
    request.StructSize = sizeof request;
    request.HasOwner = 1;
    if (context->Reference(ctx, ownerId, &request.Owner) ||
        context->Resolve(ctx, request.Owner, &id) || id != ownerId)
        return result->Code = BML_ERROR_OBJECT_INVALID;
    result->Checks |= BML_BEHAVIOR_C_PROBE_REFERENCE;
    if ((result->Code = api->CreateBlock(prototype, &request.Description)) != BML_OK)
        return result->Code;
    if ((result->Code = api->Validate(ctx, &request)) != BML_OK)
        goto release;
    result->Checks |= BML_BEHAVIOR_C_PROBE_PROTOTYPE;
    if ((result->Code = api->Call(ctx, &request, &output)) != BML_OK)
        goto release;
    result->Checks |= BML_BEHAVIOR_C_PROBE_CALL;
    if ((result->Code = api->OutputActive(ctx, output, done, &active)) || !active)
        goto release;
    result->Checks |= BML_BEHAVIOR_C_PROBE_OUT;
    if ((result->Code = api->GetOutput(ctx, output, number, BML_BehaviorIntType(), &value, &size)) ||
        size != sizeof value || value != 42)
        goto release;
    result->Checks |= BML_BEHAVIOR_C_PROBE_VALUE;
release:
    if (output && api->Release(ctx, output) != BML_OK)
        result->Code = BML_ERROR_FAIL;
    if (!api->Release(0, request.Description) && output &&
        api->OutputActive(ctx, output, done, &active) != BML_OK)
        result->Checks |= BML_BEHAVIOR_C_PROBE_CLOSED;
    if (result->Checks != BML_BEHAVIOR_C_PROBE_ALL && result->Code == BML_OK)
        result->Code = BML_ERROR_FAIL;
    return result->Code;
}
