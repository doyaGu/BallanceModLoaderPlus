#ifndef BML_CONTEXT_H
#define BML_CONTEXT_H

#include "BML/Interface.h"
#include "BML/Types.h"

BML_BEGIN_CDECLS
#pragma pack(push, 8)

typedef uint64_t BML_ModContextHandle;

// A 0.3.x Mod obtains its generation-bound credential using its own IMod address.
// Context handles borrow the registration and expire when that generation retires.
#define BML_BEHAVIOR_CONTEXT_ID "bml.behavior.context"
#define BML_BEHAVIOR_CONTEXT_MAJOR 1u
typedef struct BML_BehaviorContextInterface {
    BML_InterfaceHeader Header;
    int (BML_CDECL *Acquire)(uintptr_t mod, BML_ModContextHandle *out);
    int (BML_CDECL *Reference)(BML_ModContextHandle context, uint32_t id, BML_ObjectRef *out);
    int (BML_CDECL *Resolve)(BML_ModContextHandle context, BML_ObjectRef ref, uint32_t *out);
} BML_BehaviorContextInterface;

#pragma pack(pop)
BML_END_CDECLS

#endif
