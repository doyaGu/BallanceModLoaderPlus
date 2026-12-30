#pragma once
#include <BML/Behavior.hpp>
#include "CKAll.h"

namespace BML {
enum class Flow { Normal, AllowCycle };

namespace GraphDetail {
struct Value {
    CKGUID type;
    const void *data;
    int bytes;
    bool object = false;
};

struct Execution {
    CKBehavior *node;
    float delta;
    const uint8_t *inputs;
    uint8_t *outputs;
    bool *skip;
    const CKBehaviorContext *context;
    int legacyResult = CKBR_OK;
};

struct Callback {
    void *state;
    int(BML_CDECL *call)(void *, Execution *);
    void(BML_CDECL *release)(void *);
    bool legacy = false;
};

struct Edge {
    CKBehaviorIO *from, *to;
};
} // namespace GraphDetail
} // namespace BML

namespace BML {
struct GraphOperations {
    using Owner = BML_ModContextHandle;
    using Key = uint64_t;
    using Value = BML::GraphDetail::Value;
    using Callback = BML::GraphDetail::Callback;
    uint64_t (*Revision)(CKBehavior *);
    bool (*Visible)(CKBehavior *);
    bool (*Endpoints)(CKBehaviorLink *, BML::GraphDetail::Edge *);
    int (*Activate)(Owner, CKBehavior *, CKBehaviorIO *, BML::Activation, bool);
    int (*Open)(Owner, CKBehavior *, Key *);
    int (*Finish)(Owner, Key, int);
    int (*Close)(Owner, Key);
    bool (*Valid)(Owner, Key);
    CKBehavior *(*Create)(Key, CKBehavior *, CKGUID);
    CKBehaviorIO *(*AppendIO)(Key, CKBehavior *, const char *, bool);
    CKObject *(*AppendParameter)(Key, CKBehavior *, const char *, CKGUID, int);
    int (*Assign)(Key, CKObject *, Value);
    int (*Bind)(Key, CKParameterIn *, CKObject *);
    int (*Push)(Key, CKParameterOut *, CKParameter *);
    int (*Refresh)(Key, CKBehavior *);
    CKBehaviorLink *(*Link)(Key, CKBehaviorIO *, CKBehaviorIO *, int, BML::Flow);
    int (*Redirect)(Key, CKBehaviorLink *, CKBehaviorIO *, CKBehaviorIO *, BML::Flow);
    CKBehavior *(*Hook)(Key, CKBehavior *, CKBehaviorLink *, CKBehaviorIO *, const char *, unsigned,
                        unsigned, Callback);
};

struct GraphRuntime {
    struct Window {
        CKBehavior *previous;
        explicit Window(CKBehavior *script);
        ~Window();
    };
    static BehaviorService System(CKContext *ck);
    static CKBehavior *Native(const NodeRef &);
    static CKBehavior *Native(const NodeView &);
    static int Extend(Edit &, std::function<int(uint64_t)>);
    static bool Editing() noexcept;
    // Keep a replacement queued until the old patch has been restored.
    // A failed Commit is a different operation and must not be replayed.
    static bool RestorePending(int status) noexcept {
        return status == BML_ERROR_BUSY || status == BML_ERROR_ROLLBACK_CONFLICT;
    }
    static void Register(XObjectDeclarationArray *);
    static const GraphOperations *Api() noexcept;
    static bool FinishUnmanaged(BML_ModContextHandle owner, uint64_t key, CKBehavior *node);
    static int Retire(BML_ModContextHandle);
    static void Reset();
    static void Deleted(const CK_ID *, int);
    static void Drain();
};
} // namespace BML
