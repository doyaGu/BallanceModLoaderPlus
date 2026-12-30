#pragma once
#include <BML/Behavior.h>

BML_BEGIN_CDECLS

// Build one targetable block. The description owns deep copies of all settings
// and literals. Only a fully constructed request transfers to the caller.
static inline int BML_CDECL BML_BBTargeted(const BML_BehaviorInterface *api,
                                           BML_BehaviorGuid prototype, BML_ObjectRef target,
                                           uint32_t entry, const BML_BehaviorValue *settings,
                                           uint32_t settingCount, const BML_BehaviorValue *pins,
                                           uint32_t pinCount, BML_BehaviorRequest *out) {
    BML_BehaviorRequest request = {0};
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = request;
    if ((pinCount && !pins) || (settingCount && !settings))
        return BML_ERROR_INVALID_PARAMETER;
    int rc = BML_BehaviorCheck(api);
    if (rc)
        return rc;
    request.StructSize = sizeof(request);
    rc = api->CreateBlock(prototype, &request.Description);
    if (rc)
        return rc;
    rc = api->SetTarget(request.Description, target);
    if (!rc)
        rc = api->SetPolicy(request.Description, BML_BEHAVIOR_OWNER_TARGET);
    if (!rc && entry)
        rc = api->SetEntry(request.Description, BML_BehaviorIndex(entry));
    for (uint32_t i = 0; !rc && i < settingCount; ++i)
        rc = api->SetSetting(request.Description, BML_BehaviorIndex(i), &settings[i]);
    for (uint32_t i = 0; !rc && i < pinCount; ++i)
        rc = api->SetPin(request.Description, BML_BehaviorIndex(i), &pins[i]);
    if (rc)
        api->Release(0, request.Description);
    else
        *out = request;
    return rc;
}

BML_END_CDECLS
