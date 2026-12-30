#pragma once
#include <BML/BB/Recipe.h>
#include <string.h>

BML_BEGIN_CDECLS

static inline int BML_CDECL BML_BBSendMessage(const BML_BehaviorInterface *api, const char *message,
                                              BML_ObjectRef receiver, BML_BehaviorRequest *out) {
    const BML_BehaviorGuid prototype = {0xa20e8d5b, 0xdf002150};
    if (!message || !*message) {
        BML_BehaviorRequest empty = {0};
        if (out)
            *out = empty;
        return BML_ERROR_INVALID_PARAMETER;
    }
    const BML_BehaviorValue pins[] = {{BML_BehaviorMessageType(), message, strlen(message)},
                                      {BML_BehaviorObjectType(), &receiver, sizeof(receiver)}};
    // CK reads the sender from its target. A self-directed message also works
    // when the caller has no scene owner.
    return BML_BBTargeted(api, prototype, receiver, 0, NULL, 0, pins, 2, out);
}

BML_END_CDECLS
