#ifndef BML_BEHAVIOR_H
#define BML_BEHAVIOR_H
#include <BML/Interface.h>
#include <BML/Types.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
// Winspool defines AddPort as an ANSI/Unicode macro.
#ifdef AddPort
#undef AddPort
#endif

#define BML_BEHAVIOR_INTERFACE_ID "bml.behavior"
#define BML_BEHAVIOR_INTERFACE_MAJOR 2u
#define BML_BEHAVIOR_INTERFACE_MINOR 0u
BML_BEGIN_CDECLS
#pragma pack(push, 8)
typedef uint64_t BML_ModContextHandle;
typedef uint64_t BML_Subscription;
typedef void(BML_CDECL *BML_ReleaseFn)(void *);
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

typedef uint64_t BML_BehaviorHandle;

typedef struct BML_BehaviorGuid {
    uint32_t Data1, Data2;
} BML_BehaviorGuid;

typedef struct BML_BehaviorKey {
    uint32_t Index;
    const char *Name;
} BML_BehaviorKey;

typedef struct BML_BehaviorValue {
    BML_BehaviorGuid Type;
    const void *Data;
    size_t Size; // Bytes. Data is borrowed for the call only.
} BML_BehaviorValue;

typedef int(BML_CDECL *BML_BehaviorObserver)(void *user, BML_ModContextHandle ctx,
                                             BML_BehaviorHandle source, BML_BehaviorHandle outputs,
                                             BML_Subscription subscription);

typedef int(BML_CDECL *BML_BehaviorHookFn)(void *user, BML_ModContextHandle ctx,
                                           BML_BehaviorHandle frame);

typedef struct BML_BehaviorHook {
    size_t StructSize;
    BML_BehaviorHookFn Invoke;
    void *UserData;
    BML_ReleaseFn Release;
} BML_BehaviorHook;

typedef struct BML_BehaviorSubscription {
    size_t StructSize;
    BML_BehaviorObserver Notify;
    void *UserData;
    BML_ReleaseFn Release;
} BML_BehaviorSubscription;

typedef int(BML_CDECL *BML_BehaviorEmit)(void *sink, const BML_BehaviorValue *value);
typedef int(BML_CDECL *BML_BehaviorExtract)(void *user, BML_ModContextHandle ctx,
                                            BML_BehaviorHandle outputs, BML_BehaviorEmit emit,
                                            void *sink);

typedef struct BML_BehaviorRequest {
    size_t StructSize;
    BML_BehaviorHandle Description;
    uint32_t HasOwner; // Zero selects the descriptor policy.
    BML_ObjectRef Owner;
    BML_BehaviorExtract Extract;
    void *UserData;
    BML_ReleaseFn Release;
} BML_BehaviorRequest;

#define BML_BEHAVIOR_OWNER_OPTIONAL 0u
#define BML_BEHAVIOR_OWNER_TARGET 1u
#define BML_BEHAVIOR_OWNER_REQUIRED 2u

#define BML_BEHAVIOR_RUNNING 0u
#define BML_BEHAVIOR_SUCCEEDED 1u
#define BML_BEHAVIOR_FAILED 2u
#define BML_BEHAVIOR_CANCELLED 3u
#define BML_BEHAVIOR_IN 0u
#define BML_BEHAVIOR_OUT 1u
#define BML_BEHAVIOR_PIN 2u
#define BML_BEHAVIOR_POUT 3u
#define BML_BEHAVIOR_LOCAL 4u
#define BML_BEHAVIOR_TARGET 5u
#define BML_BEHAVIOR_PRIVATE 0u
#define BML_BEHAVIOR_READ_ONLY 1u
#define BML_BEHAVIOR_READ_WRITE 2u
#define BML_BEHAVIOR_DEFAULT 0u
#define BML_BEHAVIOR_NORMAL 0u
#define BML_BEHAVIOR_ALLOW_CYCLE 1u
#define BML_BEHAVIOR_NODES 0u
#define BML_BEHAVIOR_LINKS 1u
#define BML_BEHAVIOR_MATCHES 2u
#define BML_BEHAVIOR_LOGICAL 0u
#define BML_BEHAVIOR_PHYSICAL 1u
#define BML_BEHAVIOR_INPUT_ONLY 1u
#define BML_BEHAVIOR_WITH_PARENT 2u

// The caller owns each successful result. Use context 0 to release descriptions.
// Validate never runs the behavior. Call will never schedule a second step.
typedef struct BML_BehaviorInterface {
    BML_InterfaceHeader Header;
    int(BML_CDECL *CreateBlock)(BML_BehaviorGuid prototype, BML_BehaviorHandle *description);
    int(BML_CDECL *CreateGraph)(const char *name, BML_BehaviorHandle *description);
    int(BML_CDECL *CopyDescription)(BML_BehaviorHandle description, BML_BehaviorHandle *copy);
    int(BML_CDECL *SetPolicy)(BML_BehaviorHandle description, uint32_t policy);
    int(BML_CDECL *SetEntry)(BML_BehaviorHandle description, BML_BehaviorKey input);
    int(BML_CDECL *SetSetting)(BML_BehaviorHandle block, BML_BehaviorKey key,
                               const BML_BehaviorValue *value);
    int(BML_CDECL *SetPin)(BML_BehaviorHandle block, BML_BehaviorKey key,
                           const BML_BehaviorValue *value);
    int(BML_CDECL *SetLocal)(BML_BehaviorHandle block, BML_BehaviorKey key,
                             const BML_BehaviorValue *value);
    int(BML_CDECL *SetTarget)(BML_BehaviorHandle block, BML_ObjectRef target);
    int(BML_CDECL *RefreshBlock)(BML_BehaviorHandle block);
    int(BML_CDECL *Validate)(BML_ModContextHandle ctx, const BML_BehaviorRequest *request);
    int(BML_CDECL *IsValid)(BML_ModContextHandle ctx, BML_BehaviorHandle item, uint32_t *valid);
    int(BML_CDECL *Retain)(BML_ModContextHandle ctx, BML_BehaviorHandle item);
    int(BML_CDECL *Release)(BML_ModContextHandle ctx, BML_BehaviorHandle item);
    int(BML_CDECL *Call)(BML_ModContextHandle ctx, const BML_BehaviorRequest *request,
                         BML_BehaviorHandle *result);
    // Start accepts both releases only on success, before running the first step.
    // Observer arguments are borrowed. Retain a token to keep it past the callback.
    int(BML_CDECL *Start)(BML_ModContextHandle ctx, const BML_BehaviorRequest *request,
                          const BML_BehaviorSubscription *initial, BML_BehaviorHandle *task,
                          BML_Subscription *initialId);
    int(BML_CDECL *Spawn)(BML_ModContextHandle ctx, const BML_BehaviorRequest *request,
                          BML_BehaviorHandle *instance);
    int(BML_CDECL *ReadValue)(BML_ModContextHandle ctx, BML_BehaviorHandle item,
                              BML_BehaviorGuid type, void *buffer, size_t *bytes);
    int(BML_CDECL *OutputActive)(BML_ModContextHandle ctx, BML_BehaviorHandle outputs,
                                 BML_BehaviorKey key, uint32_t *active);
    int(BML_CDECL *GetOutput)(BML_ModContextHandle ctx, BML_BehaviorHandle outputs,
                              BML_BehaviorKey key, BML_BehaviorGuid type, void *buffer,
                              size_t *bytes);
    // TaskResult returns an owned token. Typed results also retain raw outputs.
    int(BML_CDECL *TaskState)(BML_ModContextHandle ctx, BML_BehaviorHandle task, uint32_t *state);
    int(BML_CDECL *TaskResult)(BML_ModContextHandle ctx, BML_BehaviorHandle task,
                               BML_BehaviorHandle *result);
    int(BML_CDECL *CancelTask)(BML_ModContextHandle ctx, BML_BehaviorHandle task);
    int(BML_CDECL *OnOutput)(BML_ModContextHandle ctx, BML_BehaviorHandle source,
                             const BML_BehaviorSubscription *observer, BML_Subscription *id);
    int(BML_CDECL *Unsubscribe)(BML_ModContextHandle ctx, BML_Subscription id);
    int(BML_CDECL *InstanceRef)(BML_ModContextHandle ctx, BML_BehaviorHandle instance,
                                BML_BehaviorHandle *weak);
    int(BML_CDECL *LockInstance)(BML_ModContextHandle ctx, BML_BehaviorHandle weak,
                                 BML_BehaviorHandle *strong);
    int(BML_CDECL *Activate)(BML_ModContextHandle ctx, BML_BehaviorHandle item,
                             BML_BehaviorKey input, uint32_t mode);
    // Snapshots, edit symbols, live references and patches belong to the caller.
    // ReadName reports UTF-8 capacity including the trailing NUL.
    int(BML_CDECL *ActivateSceneReset)(BML_ModContextHandle ctx, BML_BehaviorHandle nodeRef);
    int(BML_CDECL *IsActive)(BML_ModContextHandle ctx, BML_BehaviorHandle item, uint32_t *active);
    int(BML_CDECL *CloseInstance)(BML_ModContextHandle ctx, BML_BehaviorHandle item);
    int(BML_CDECL *Port)(BML_ModContextHandle ctx, BML_BehaviorHandle parent, uint32_t kind,
                         BML_BehaviorKey key, BML_BehaviorHandle *port);
    int(BML_CDECL *WriteValue)(BML_ModContextHandle ctx, BML_BehaviorHandle port,
                               const BML_BehaviorValue *value);
    // A scene script is an exclusive, initially inactive graph on its Owner.
    int(BML_CDECL *CreateScript)(BML_ModContextHandle ctx, const BML_BehaviorRequest *request,
                                 int32_t priority, BML_BehaviorHandle *script);
    int(BML_CDECL *ActivateScript)(BML_ModContextHandle ctx, BML_BehaviorHandle script);
    int(BML_CDECL *DeactivateScript)(BML_ModContextHandle ctx, BML_BehaviorHandle script);
    int(BML_CDECL *RestartScript)(BML_ModContextHandle ctx, BML_BehaviorHandle script);
    int(BML_CDECL *InspectScript)(BML_ModContextHandle ctx, BML_BehaviorHandle script,
                                  uint32_t view, BML_BehaviorHandle *snapshot);
    int(BML_CDECL *CloseScript)(BML_ModContextHandle ctx, BML_BehaviorHandle script);
    int(BML_CDECL *Inspect)(BML_ModContextHandle ctx, BML_ObjectRef script, uint32_t view,
                            BML_BehaviorHandle *snapshot);
    int(BML_CDECL *InspectChild)(BML_ModContextHandle ctx, BML_BehaviorHandle nodeView,
                                 BML_BehaviorHandle *snapshot);
    int(BML_CDECL *ReadName)(BML_ModContextHandle ctx, BML_BehaviorHandle item, char *buffer,
                             size_t *bytes);
    // Use ctx = 0 for Graph descriptions and the calling Mod context for Edit.
    // AddPort takes node = 0 for the graph boundary. Signal types are {0,0}.
    int(BML_CDECL *Count)(BML_ModContextHandle ctx, BML_BehaviorHandle item, uint32_t collection,
                          size_t *count);
    int(BML_CDECL *At)(BML_ModContextHandle ctx, BML_BehaviorHandle item, uint32_t collection,
                       size_t index, BML_BehaviorHandle *element);
    int(BML_CDECL *FindFirst)(BML_ModContextHandle ctx, BML_BehaviorHandle graph, const char *name,
                              const BML_BehaviorGuid *prototype, BML_BehaviorHandle *node);
    int(BML_CDECL *FindUnique)(BML_ModContextHandle ctx, BML_BehaviorHandle graph, const char *name,
                               const BML_BehaviorGuid *prototype, BML_BehaviorHandle *node);
    int(BML_CDECL *FindAll)(BML_ModContextHandle ctx, BML_BehaviorHandle graph, const char *name,
                            const BML_BehaviorGuid *prototype, BML_BehaviorHandle *list);
    int(BML_CDECL *Next)(BML_ModContextHandle ctx, BML_BehaviorHandle from, const char *filter,
                         BML_BehaviorHandle *node);
    int(BML_CDECL *Previous)(BML_ModContextHandle ctx, BML_BehaviorHandle from, const char *filter,
                             BML_BehaviorHandle *node);
    int(BML_CDECL *NextLink)(BML_ModContextHandle ctx, BML_BehaviorHandle from, const char *filter,
                             BML_BehaviorHandle *link);
    int(BML_CDECL *PreviousLink)(BML_ModContextHandle ctx, BML_BehaviorHandle from,
                                 const char *filter, BML_BehaviorHandle *link);
    int(BML_CDECL *FindEndOfChain)(BML_ModContextHandle ctx, BML_BehaviorHandle from,
                                   BML_BehaviorHandle *node);
    int(BML_CDECL *LinkInfo)(BML_ModContextHandle ctx, BML_BehaviorHandle link,
                             BML_BehaviorHandle *from, BML_BehaviorHandle *to, int32_t *delay);
    int(BML_CDECL *Ref)(BML_ModContextHandle ctx, BML_BehaviorHandle view,
                        BML_BehaviorHandle *reference);
    int(BML_CDECL *BeginEdit)(BML_ModContextHandle ctx, BML_BehaviorHandle snapshot,
                              BML_BehaviorHandle *edit);
    int(BML_CDECL *Add)(BML_ModContextHandle ctx, BML_BehaviorHandle draft,
                        BML_BehaviorHandle description, BML_BehaviorHandle *node);
    int(BML_CDECL *AddLocal)(BML_ModContextHandle ctx, BML_BehaviorHandle draft, const char *name,
                             const BML_BehaviorValue *value, uint32_t access,
                             BML_BehaviorHandle *port);
    int(BML_CDECL *AddPort)(BML_ModContextHandle ctx, BML_BehaviorHandle draft,
                            BML_BehaviorHandle node, uint32_t kind, const char *name,
                            BML_BehaviorGuid type, const BML_BehaviorValue *initial,
                            BML_BehaviorHandle *port);
    int(BML_CDECL *Set)(BML_ModContextHandle ctx, BML_BehaviorHandle draft,
                        BML_BehaviorHandle destination, const BML_BehaviorValue *literal);
    int(BML_CDECL *Flow)(BML_ModContextHandle ctx, BML_BehaviorHandle draft,
                         BML_BehaviorHandle source, BML_BehaviorHandle destination, int32_t delay,
                         uint32_t mode, BML_BehaviorHandle *link);
    int(BML_CDECL *BindTo)(BML_ModContextHandle ctx, BML_BehaviorHandle draft,
                           BML_BehaviorHandle source, BML_BehaviorHandle destination);
    int(BML_CDECL *ShareTo)(BML_ModContextHandle ctx, BML_BehaviorHandle draft,
                            BML_BehaviorHandle source, BML_BehaviorHandle destination);
    int(BML_CDECL *Push)(BML_ModContextHandle ctx, BML_BehaviorHandle draft,
                         BML_BehaviorHandle source, BML_BehaviorHandle destination);
    int(BML_CDECL *Disconnect)(BML_ModContextHandle ctx, BML_BehaviorHandle draft,
                               BML_BehaviorHandle destination);
    int(BML_CDECL *Reconnect)(BML_ModContextHandle ctx, BML_BehaviorHandle draft,
                              BML_BehaviorHandle link, BML_BehaviorHandle source,
                              BML_BehaviorHandle destination, uint32_t mode);
    int(BML_CDECL *Insert)(BML_ModContextHandle ctx, BML_BehaviorHandle draft,
                           BML_BehaviorHandle link, BML_BehaviorHandle through);
    int(BML_CDECL *RefreshNode)(BML_ModContextHandle ctx, BML_BehaviorHandle draft,
                                BML_BehaviorHandle node, BML_BehaviorHandle *updated);
    // Registration transfers Release only on success. A frame is borrowed for Invoke only.
    int(BML_CDECL *Hook)(BML_ModContextHandle ctx, BML_BehaviorHandle edit, BML_BehaviorHandle edge,
                         const BML_BehaviorHook *hook);
    int(BML_CDECL *HookBefore)(BML_ModContextHandle ctx, BML_BehaviorHandle edit,
                               BML_BehaviorHandle node, const BML_BehaviorHook *hook);
    int(BML_CDECL *HookAfter)(BML_ModContextHandle ctx, BML_BehaviorHandle edit,
                              BML_BehaviorHandle node, const BML_BehaviorHook *hook);
    int(BML_CDECL *Tap)(BML_ModContextHandle ctx, BML_BehaviorHandle edit,
                        BML_BehaviorHandle output, const BML_BehaviorHook *hook);
    int(BML_CDECL *CreateHook)(BML_ModContextHandle ctx, BML_BehaviorHandle edit, const char *name,
                               uint32_t inputs, uint32_t outputs, const BML_BehaviorHook *hook,
                               BML_BehaviorHandle *node);
    int(BML_CDECL *HookNode)(BML_ModContextHandle ctx, BML_BehaviorHandle frame,
                             BML_BehaviorHandle *reference);
    int(BML_CDECL *HookDeltaTime)(BML_ModContextHandle ctx, BML_BehaviorHandle frame,
                                  float *deltaTime);
    int(BML_CDECL *HookInputActive)(BML_ModContextHandle ctx, BML_BehaviorHandle frame,
                                    uint32_t index, uint32_t *active);
    int(BML_CDECL *HookIsSkipped)(BML_ModContextHandle ctx, BML_BehaviorHandle frame,
                                  uint32_t *skipped);
    int(BML_CDECL *Skip)(BML_ModContextHandle ctx, BML_BehaviorHandle frame);
    int(BML_CDECL *ActivateOutput)(BML_ModContextHandle ctx, BML_BehaviorHandle frame,
                                   uint32_t index);
    int(BML_CDECL *ActivateAllOutputs)(BML_ModContextHandle ctx, BML_BehaviorHandle frame);
    int(BML_CDECL *Commit)(BML_ModContextHandle ctx, const BML_BehaviorHandle *edits, size_t count,
                           const char *name, BML_BehaviorHandle *patch);
    int(BML_CDECL *Resolve)(BML_ModContextHandle ctx, BML_BehaviorHandle patch,
                            BML_BehaviorHandle symbol, BML_BehaviorHandle *reference);
    int(BML_CDECL *SetEnabled)(BML_ModContextHandle ctx, BML_BehaviorHandle patch,
                               uint32_t enabled);
    int(BML_CDECL *Replace)(BML_ModContextHandle ctx, BML_BehaviorHandle patch,
                            const BML_BehaviorHandle *edits, size_t count);
    int(BML_CDECL *ClosePatch)(BML_ModContextHandle ctx, BML_BehaviorHandle patch);
    // Explicit storage access never changes the binding of an input.
    // Resolve a snapshot or live graph port to an owned, checked storage
    // reference. Only Destination accepts a nonzero index. Release with ctx.
    int(BML_CDECL *DataSource)(BML_ModContextHandle ctx, BML_BehaviorHandle port, uint32_t relation,
                               uint32_t index, BML_BehaviorHandle *source);
} BML_BehaviorInterface;

#define BML_BEHAVIOR_DIRECT_SOURCE 0u
#define BML_BEHAVIOR_REAL_SOURCE 1u
#define BML_BEHAVIOR_DESTINATION 2u

#define BML_BEHAVIOR_INTERFACE_SIZE sizeof(BML_BehaviorInterface)

static inline int BML_CDECL BML_BehaviorCheck(const BML_BehaviorInterface *t) {
    if (!t || t->Header.StructSize < BML_BEHAVIOR_INTERFACE_SIZE ||
        t->Header.MajorVersion != BML_BEHAVIOR_INTERFACE_MAJOR || !t->Header.InterfaceId ||
        strcmp(t->Header.InterfaceId, BML_BEHAVIOR_INTERFACE_ID) != 0)
        return BML_ERROR_VERSION_MISMATCH;
    return t->CreateBlock && t->CreateGraph && t->CopyDescription && t->SetPolicy && t->SetEntry &&
                   t->SetSetting && t->SetPin && t->SetLocal && t->SetTarget && t->RefreshBlock &&
                   t->Validate && t->IsValid && t->Retain && t->Release && t->Call && t->Start &&
                   t->Spawn && t->ReadValue && t->OutputActive && t->GetOutput && t->TaskState &&
                   t->TaskResult && t->CancelTask && t->OnOutput && t->Unsubscribe &&
                   t->InstanceRef && t->LockInstance && t->Activate && t->ActivateSceneReset &&
                   t->IsActive && t->CloseInstance && t->Port && t->WriteValue && t->CreateScript &&
                   t->ActivateScript && t->DeactivateScript && t->RestartScript &&
                   t->InspectScript && t->CloseScript && t->Inspect && t->InspectChild &&
                   t->ReadName && t->Count && t->At && t->FindFirst && t->FindUnique &&
                   t->FindAll && t->Next && t->Previous && t->NextLink && t->PreviousLink &&
                   t->FindEndOfChain && t->LinkInfo && t->Ref && t->BeginEdit && t->Add &&
                   t->AddLocal && t->AddPort && t->Set && t->Flow && t->BindTo && t->ShareTo &&
                   t->Push && t->Disconnect && t->Reconnect && t->Insert && t->RefreshNode &&
                   t->Hook && t->HookBefore && t->HookAfter && t->Tap && t->CreateHook &&
                   t->HookNode && t->HookDeltaTime && t->HookInputActive && t->HookIsSkipped &&
                   t->Skip && t->ActivateOutput && t->ActivateAllOutputs && t->Commit &&
                   t->Resolve && t->SetEnabled && t->Replace && t->ClosePatch && t->DataSource
               ? BML_OK
               : BML_ERROR_VERSION_MISMATCH;
}

static inline BML_BehaviorKey BML_CDECL BML_BehaviorIndex(uint32_t i) {
    BML_BehaviorKey key = {i, NULL};
    return key;
}

static inline BML_BehaviorKey BML_CDECL BML_BehaviorName(const char *name) {
    BML_BehaviorKey key = {0, name};
    return key;
}

static inline BML_BehaviorGuid BML_CDECL BML_BehaviorFloatType(void) {
    const BML_BehaviorGuid guid = {0x47884c3f, 0x432c2c20};
    return guid;
}

static inline BML_BehaviorGuid BML_CDECL BML_BehaviorIntType(void) {
    const BML_BehaviorGuid guid = {0x5a5716fd, 0x44e276d7};
    return guid;
}

static inline BML_BehaviorGuid BML_CDECL BML_BehaviorBoolType(void) {
    const BML_BehaviorGuid guid = {0x1ad52a8e, 0x5e741920};
    return guid;
}

static inline BML_BehaviorGuid BML_CDECL BML_BehaviorObjectType(void) {
    const BML_BehaviorGuid guid = {0x30ec20ab, 0x6df6517d};
    return guid;
}

static inline BML_BehaviorGuid BML_CDECL BML_BehaviorObjectArrayType(void) {
    const BML_BehaviorGuid guid = {0x71df7142, 0xc437133a};
    return guid;
}

static inline BML_BehaviorGuid BML_CDECL BML_BehaviorStringType(void) {
    const BML_BehaviorGuid guid = {0x6bd010e2, 0x115617ea};
    return guid;
}

static inline BML_BehaviorGuid BML_CDECL BML_BehaviorClassIdType(void) {
    const BML_BehaviorGuid guid = {0x19644e43, 0x4d6f6123};
    return guid;
}

static inline BML_BehaviorGuid BML_CDECL BML_BehaviorMessageType(void) {
    const BML_BehaviorGuid guid = {0x03881e12, 0x5ba34e2b};
    return guid;
}

static inline BML_BehaviorGuid BML_CDECL BML_BehaviorKeyType(void) {
    const BML_BehaviorGuid guid = {0xfa6e1bdd, 0x62d2abd7};
    return guid;
}

static inline BML_BehaviorGuid BML_CDECL BML_BehaviorEntityType(void) {
    const BML_BehaviorGuid guid = {0x5b8a05d5, 0x31ea28d4};
    return guid;
}

static inline BML_BehaviorGuid BML_CDECL BML_BehaviorAttributeType(void) {
    const BML_BehaviorGuid guid = {0x3ea34ee9, 0x09fa5366};
    return guid;
}

static inline BML_BehaviorGuid BML_CDECL BML_BehaviorTimeType(void) {
    const BML_BehaviorGuid guid = {0x54b4422b, 0x730f0f4f};
    return guid;
}

static inline BML_BehaviorGuid BML_CDECL BML_BehaviorFontType(void) {
    const BML_BehaviorGuid guid = {0x64fb5811, 0x33862d3b};
    return guid;
}

static inline BML_BehaviorGuid BML_CDECL BML_BehaviorAlignmentType(void) {
    const BML_BehaviorGuid guid = {0x2e1e2209, 0x47da44b5};
    return guid;
}

static inline BML_BehaviorGuid BML_CDECL BML_BehaviorTextFlagsType(void) {
    const BML_BehaviorGuid guid = {0x4157001d, 0x4cc82922};
    return guid;
}

static inline BML_BehaviorGuid BML_CDECL BML_BehaviorAngleType(void) {
    const BML_BehaviorGuid guid = {0x11262cf5, 0x30b0233a};
    return guid;
}

static inline BML_BehaviorGuid BML_CDECL BML_BehaviorPercentageType(void) {
    const BML_BehaviorGuid guid = {0xf3c84b4e, 0x0ffacc34};
    return guid;
}

static inline BML_BehaviorGuid BML_CDECL BML_BehaviorRectType(void) {
    const BML_BehaviorGuid guid = {0x7ab20d20, 0x693044a9};
    return guid;
}

static inline BML_BehaviorGuid BML_CDECL BML_BehaviorVec2Type(void) {
    const BML_BehaviorGuid guid = {0x4efcb34a, 0x6079e42f};
    return guid;
}

static inline BML_BehaviorGuid BML_CDECL BML_BehaviorVec3Type(void) {
    const BML_BehaviorGuid guid = {0x48824eae, 0x2fe47960};
    return guid;
}

#pragma pack(pop)
BML_END_CDECLS
#endif /* BML_BEHAVIOR_H */
