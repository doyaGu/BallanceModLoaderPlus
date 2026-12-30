#include <BML/BB/Physics.h>
#include <BML/BB/Messages.h>
#include <BML/BB/Objects.h>
#include <BML/BB/Force.h>
#include <BML/Behavior.h>
#include <BML/BB/Logics.h>
#include <BML/BB/Text.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr))                                                                               \
            return __LINE__;                                                                       \
    } while (0)

int BML_CDECL

CheckBehaviorC(const BML_BehaviorInterface *api, BML_ModContextHandle ctx, BML_BehaviorGuid probe) {
    BML_BehaviorRequest req = {0};
    BML_BehaviorHandle result = 0;
    int32_t input = 9, answer = 0;
    BML_BehaviorValue value = {BML_BehaviorIntType(), &input, sizeof(input)};
    size_t n = 0;
    uint32_t active = 0;
    float rate = 0;
    BML_BehaviorInterface bad = *api;
    --bad.Header.StructSize;
    CHECK(BML_BehaviorCheck(&bad) == BML_ERROR_VERSION_MISMATCH);
    bad = *api;
    bad.Header.InterfaceId = "bml.unrelated";
    CHECK(BML_BehaviorCheck(&bad) == BML_ERROR_VERSION_MISMATCH);
    bad = *api;
    bad.Header.MajorVersion = 1;
    CHECK(BML_BehaviorCheck(&bad) == BML_ERROR_VERSION_MISMATCH);
    bad = *api;
    bad.SetLocal = NULL;
    CHECK(BML_BBPerSecond(&bad, 10.0f, &req) == BML_ERROR_VERSION_MISMATCH && !req.Description);
    CHECK(api->Header.MajorVersion == 2 && api->Header.MinorVersion == 0);
    CHECK(strcmp(api->Header.InterfaceId, BML_BEHAVIOR_INTERFACE_ID) == 0);
    CHECK(BML_IFACE_HAS(api, BML_BehaviorInterface, GetOutput));
    req.StructSize = sizeof(req);
    CHECK(api->CreateBlock(probe, &req.Description) == 0);
    CHECK(api->SetPin(req.Description, BML_BehaviorName("Number"), &value) == 0);
    input = 101; /* caller memory must never be referenced again */
    CHECK(api->Validate(ctx, &req) == 0);
    CHECK(api->Call(ctx, &req, &result) == 0);
    CHECK(api->Release(0, req.Description) == 0);
    CHECK(api->OutputActive(ctx, result, BML_BehaviorName("Out"), &active) == 0 && active == 1);
    CHECK(api->GetOutput(ctx, result, BML_BehaviorIndex(0), value.Type, NULL, &n) == 0 && n == 4);
    --n;
    CHECK(api->GetOutput(ctx, result, BML_BehaviorIndex(0), value.Type, &answer, &n) ==
          BML_ERROR_BUFFER_TOO_SMALL);
    CHECK(n == 4 && answer == 0);
    CHECK(api->GetOutput(ctx, result, BML_BehaviorName("Twice"), value.Type, &answer, &n) == 0 &&
          answer == 18);
    CHECK(api->Retain(ctx, result) == 0);
    CHECK(api->Release(ctx, result) == 0);
    CHECK(api->GetOutput(ctx, result, BML_BehaviorIndex(0), value.Type, &answer, &n) == 0 &&
          answer == 18);
    CHECK(api->Release(ctx, result) == 0);
    CHECK(api->Release(ctx, result) == BML_ERROR_INVALID_HANDLE);
    CHECK(BML_BBPerSecond(api, 1000.0f, &req) == 0);
    CHECK(api->Call(ctx, &req, &result) == 0);
    CHECK(api->Release(0, req.Description) == 0);
    n = sizeof(rate);
    CHECK(api->ReadValue(ctx, result, BML_BehaviorFloatType(), &rate, &n) == 0);
    CHECK(rate > 15.9999f && rate < 16.0001f);
    CHECK(api->Release(ctx, result) == 0);
    return 0;
}

/* A pure C observer is callable before Start returns. Test both snapshots and
 * the independently controlled, non-owning source of an instance callback. */
typedef struct RunEvents {
    const BML_BehaviorInterface *api;
    int calls;
    int released;
    int error;
    BML_Subscription id;
} RunEvents;

static int BML_CDECL ObserveRun(void *data, BML_ModContextHandle ctx, BML_BehaviorHandle source,
                                BML_BehaviorHandle outputs, BML_Subscription id) {
    RunEvents *events = (RunEvents *)data;
    uint32_t signal = 0;
    int32_t value = 0;
    size_t bytes = sizeof(value);
    ++events->calls;
    events->id = id;
    if (!source || !id || events->released ||
        events->api->OutputActive(ctx, outputs, BML_BehaviorName("Out"), &signal) || !signal ||
        events->api->GetOutput(ctx, outputs, BML_BehaviorName("Twice"), BML_BehaviorIntType(),
                               &value, &bytes) ||
        value != 36)
        events->error = __LINE__;
    return events->error ? BML_ERROR_FAIL : BML_OK;
}

static void BML_CDECL ReleaseRun(void *data) {
    ++((RunEvents *)data)->released;
}

int BML_CDECL

CheckBehaviorRunsC(const BML_BehaviorInterface *api, BML_ModContextHandle ctx,
                   BML_BehaviorGuid probe, void(BML_CDECL *advance)(void)) {
    BML_BehaviorHandle task = 0, result = 0, instance = 0, weak = 0, input = 0;
    BML_Subscription id = 0;
    BML_BehaviorRequest req = {0};
    int32_t inputValue = 18;
    BML_BehaviorValue literal = {BML_BehaviorIntType(), &inputValue, sizeof(inputValue)};
    static RunEvents first, second; /* remain valid on an early CHECK failure */
    BML_BehaviorSubscription sub = {sizeof(sub), ObserveRun, &first, ReleaseRun};
    BML_BehaviorInterface truncated = *api;
    uint32_t state = 0;
    memset(&first, 0, sizeof(first));
    first.api = api;
    second = first;
    truncated.WriteValue = NULL;
    CHECK(BML_BehaviorCheck(&truncated) == BML_ERROR_VERSION_MISMATCH);
    req.StructSize = sizeof(req);
    CHECK(api->CreateBlock(probe, &req.Description) == BML_OK);
    CHECK(api->SetPin(req.Description, BML_BehaviorIndex(0), &literal) == BML_OK);
    CHECK(api->Start(ctx, &req, &sub, &task, &id) == BML_OK);
    CHECK(first.calls == 1 && !first.error && first.id == id);
    CHECK(api->TaskState(ctx, task, &state) == BML_OK && state == BML_BEHAVIOR_SUCCEEDED);
    CHECK(api->TaskResult(ctx, task, &result) == BML_OK && result);
    CHECK(api->Release(ctx, result) == BML_OK);
    CHECK(api->Release(ctx, task) == BML_OK);
    CHECK(api->Spawn(ctx, &req, &instance) == BML_OK);
    CHECK(api->Release(0, req.Description) == BML_OK);
    CHECK(api->InstanceRef(ctx, instance, &weak) == BML_OK);
    CHECK(api->Port(ctx, weak, BML_BEHAVIOR_PIN, BML_BehaviorIndex(0), &input) == BML_OK);
    CHECK(api->WriteValue(ctx, input, &literal) == BML_OK);
    sub.UserData = &second;
    CHECK(api->OnOutput(ctx, weak, &sub, &id) == BML_OK);
    CHECK(api->Activate(ctx, weak, BML_BehaviorName("In"), 0) == BML_OK);
    CHECK(!second.calls);
    advance();
    CHECK(second.calls == 1 && !second.error && id == second.id);
    CHECK(api->Unsubscribe(ctx, id) == BML_OK);
    CHECK(api->Activate(ctx, instance, BML_BehaviorIndex(0), 0) == BML_OK);
    advance();
    CHECK(second.calls == 1 && second.released == 1 && first.released == 1);
    CHECK(api->CloseInstance(ctx, weak) == BML_OK);
    CHECK(api->Release(ctx, input) == BML_OK);
    CHECK(api->Release(ctx, weak) == BML_OK);
    CHECK(api->Release(ctx, instance) == BML_OK);
    return 0;
}

/* Pure C, including all construction and readback. The graph owns a value
 * copy of the block, while node and link tokens never keep the graph alive. */
int BML_CDECL

CheckBehaviorGraphC(const BML_BehaviorInterface *api, BML_ModContextHandle ctx,
                    BML_BehaviorGuid probe) {
    BML_BehaviorInterface bad = *api;
    BML_BehaviorHandle graph, block, node, entry, done, in, out, pin, pout, local, sink, a, b,
        result;
    BML_BehaviorGuid signal = {0};
    BML_BehaviorRequest req = {0};
    int32_t n = 21;
    BML_BehaviorValue value = {BML_BehaviorIntType(), &n, sizeof(n)};
    uint32_t active = 0;
    size_t bytes = sizeof(n), i;
    bad.RefreshNode = NULL;
    CHECK(BML_BehaviorCheck(&bad) == BML_ERROR_VERSION_MISMATCH);
    CHECK(api->CreateGraph("Double", &graph) == BML_OK);
    CHECK(api->CreateBlock(probe, &block) == BML_OK);
    CHECK(api->Add(0, graph, block, &node) == BML_OK);
    CHECK(api->Release(0, block) == BML_OK);
    CHECK(api->AddGraphPort(0, graph, 0, BML_BEHAVIOR_IN, "Start", signal, NULL, &entry) == BML_OK);
    CHECK(api->AddGraphPort(0, graph, 0, BML_BEHAVIOR_OUT, "Done", signal, NULL, &done) == BML_OK);
    CHECK(api->AddGraphPort(0, graph, 0, BML_BEHAVIOR_POUT, "Result", value.Type, NULL, &sink) ==
          BML_OK);
    CHECK(api->AddLocal(0, graph, "Value", &value, BML_BEHAVIOR_PRIVATE, &local) == BML_OK);
    {
        float radians = .7f;
        BML_BehaviorValue angle = {BML_BehaviorAngleType(), &radians, sizeof(radians)};
        BML_BehaviorHandle angleSlot;
        CHECK(api->AddLocal(0, graph, "Angle", &angle, BML_BEHAVIOR_READ_ONLY, &angleSlot) == BML_OK);
        CHECK(api->Release(0, angleSlot) == BML_OK);
    }
    n = 0;
    CHECK(api->Port(0, node, BML_BEHAVIOR_IN, BML_BehaviorIndex(0), &in) == BML_OK);
    CHECK(api->Port(0, node, BML_BEHAVIOR_OUT, BML_BehaviorIndex(0), &out) == BML_OK);
    CHECK(api->Port(0, node, BML_BEHAVIOR_PIN, BML_BehaviorName("Number"), &pin) == BML_OK);
    CHECK(api->Port(0, node, BML_BEHAVIOR_POUT, BML_BehaviorName("Twice"), &pout) == BML_OK);
    CHECK(api->Flow(0, graph, entry, in, 0, BML_BEHAVIOR_NORMAL, &a) == BML_OK);
    CHECK(api->Flow(0, graph, out, done, 0, BML_BEHAVIOR_NORMAL, &b) == BML_OK);
    CHECK(api->BindTo(0, graph, local, pin) == BML_OK);
    CHECK(api->Push(0, graph, pout, sink) == BML_OK);
    req.StructSize = sizeof(req);
    req.Description = graph;
    CHECK(api->Validate(ctx, &req) == BML_OK);
    CHECK(api->Call(ctx, &req, &result) == BML_OK);
    CHECK(api->Retain(0, node) == BML_OK);
    CHECK(api->Release(0, graph) == BML_OK);
    CHECK(api->IsValid(0, node, &active) == BML_OK && !active);
    {
        BML_BehaviorHandle symbols[] = {entry, done, in, out, pin,  pout,
                                        local, sink, a,  b,   node, node};
        for (i = 0; i < sizeof(symbols) / sizeof(symbols[0]); ++i)
            CHECK(api->Release(0, symbols[i]) == BML_OK);
    }
    CHECK(api->OutputActive(ctx, result, BML_BehaviorName("Done"), &active) == BML_OK && active);
    CHECK(api->GetOutput(ctx, result, BML_BehaviorName("Result"), value.Type, &n, &bytes) ==
          BML_OK);
    CHECK(n == 42);
    CHECK(api->Release(ctx, result) == BML_OK);
    return 0;
}

int BML_CDECL

CheckBehaviorEditC(const BML_BehaviorInterface *api, BML_ModContextHandle ctx, BML_ObjectRef script,
                   BML_BehaviorGuid probe) {
    BML_BehaviorHandle graph, edit, block, node, source, pin, patch, live, fresh;
    int32_t number = 6;
    BML_BehaviorValue literal = {BML_BehaviorIntType(), &number, sizeof(number)};
    char name[32];
    size_t bytes = 0, count = 0;
    uint32_t valid = 1;
    BML_BehaviorInterface missing = *api;
    missing.CreateScript = NULL;
    CHECK(BML_BehaviorCheck(&missing) == BML_ERROR_VERSION_MISMATCH);
    missing = *api;
    missing.ActivateAllOutputs = NULL;
    CHECK(BML_BehaviorCheck(&missing) == BML_ERROR_VERSION_MISMATCH);
    missing = *api;
    missing.Commit = NULL;
    CHECK(BML_BehaviorCheck(&missing) == BML_ERROR_VERSION_MISMATCH);
    CHECK(api->Inspect(ctx, script, BML_BEHAVIOR_LOGICAL, &graph) == BML_OK);
    CHECK(api->ReadName(ctx, graph, NULL, &bytes) == BML_OK && bytes == sizeof("TestScript"));
    name[0] = 'x';
    --bytes;
    CHECK(api->ReadName(ctx, graph, name, &bytes) == BML_ERROR_BUFFER_TOO_SMALL);
    CHECK(bytes == sizeof("TestScript") && name[0] == 'x');
    CHECK(api->ReadName(ctx, graph, name, &bytes) == BML_OK && strcmp(name, "TestScript") == 0);
    CHECK(api->BeginEdit(ctx, graph, &edit) == BML_OK);
    CHECK(api->CreateBlock(probe, &block) == BML_OK);
    CHECK(api->Add(ctx, edit, block, &node) == BML_OK);
    CHECK(api->Release(0, block) == BML_OK);
    CHECK(api->AddLocal(ctx, edit, "Source", &literal, BML_BEHAVIOR_READ_WRITE, &source) == BML_OK);
    CHECK(api->Port(ctx, node, BML_BEHAVIOR_PIN, BML_BehaviorIndex(0), &pin) == BML_OK);
    CHECK(api->BindTo(ctx, edit, source, pin) == BML_OK);
    CHECK(api->Commit(ctx, &edit, 1, "C edit", &patch) == BML_OK);
    CHECK(api->Release(ctx, edit) == BML_OK);
    CHECK(api->Resolve(ctx, patch, source, &live) == BML_OK);
    number = 17;
    CHECK(api->WriteValue(ctx, live, &literal) == BML_OK);
    number = 0;
    bytes = sizeof(number);
    CHECK(api->ReadValue(ctx, live, literal.Type, &number, &bytes) == BML_OK && number == 17);
    CHECK(api->Count(ctx, graph, BML_BEHAVIOR_NODES, &count) == BML_OK && count == 0);
    CHECK(api->Inspect(ctx, script, BML_BEHAVIOR_LOGICAL, &fresh) == BML_OK);
    CHECK(api->Count(ctx, fresh, BML_BEHAVIOR_NODES, &count) == BML_OK && count == 1);
    BML_BehaviorHandle bound = 0, real = 0;
    CHECK(api->Resolve(ctx, patch, pin, &bound) == BML_OK);
    CHECK(api->WriteValue(ctx, bound, &literal) == BML_ERROR_ACCESS_DENIED);
    CHECK(api->DataSource(ctx, bound, BML_BEHAVIOR_REAL_SOURCE, 0, &real) == BML_OK);
    number = 31;
    CHECK(api->WriteValue(ctx, real, &literal) == BML_OK);
    number = 0;
    bytes = sizeof(number);
    CHECK(api->ReadValue(ctx, live, literal.Type, &number, &bytes) == BML_OK && number == 31);
    CHECK(api->ClosePatch(ctx, patch) == BML_OK);
    CHECK(api->IsValid(ctx, real, &valid) == BML_OK && !valid);
    CHECK(api->Release(ctx, real) == BML_OK);
    CHECK(api->Release(ctx, bound) == BML_OK);
    CHECK(api->IsValid(ctx, live, &valid) == BML_OK && !valid);
    CHECK(api->Release(ctx, live) == BML_OK);
    CHECK(api->Release(ctx, patch) == BML_OK);
    CHECK(api->Release(ctx, source) == BML_OK);
    CHECK(api->Release(ctx, pin) == BML_OK);
    CHECK(api->Release(ctx, node) == BML_OK);
    CHECK(api->Release(ctx, fresh) == BML_OK);
    CHECK(api->Release(ctx, graph) == BML_OK);
    return 0;
}

typedef struct SceneCallback {
    const BML_BehaviorInterface *api;
    int calls, releases;
    BML_BehaviorHandle stale;
} SceneCallback;

static int BML_CDECL OnSceneHook(void *user, BML_ModContextHandle ctx, BML_BehaviorHandle frame) {
    SceneCallback *s = (SceneCallback *)user;
    uint32_t active = 0;
    s->calls++;
    s->stale = frame;
    CHECK(s->api->HookInputActive(ctx, frame, 1, &active) == BML_OK && active);
    CHECK(s->api->Skip(ctx, frame) == BML_ERROR_ACCESS_DENIED);
    return s->api->ActivateOutput(ctx, frame, 2);
}

static void BML_CDECL DropSceneHook(void *user) {
    ((SceneCallback *)user)->releases++;
}

int BML_CDECL

CheckBehaviorSceneC(const BML_BehaviorInterface *api, BML_ModContextHandle ctx, BML_ObjectRef owner,
                    int(BML_CDECL *fire)(void *), void *data) {
    BML_BehaviorRequest r = {0};
    BML_BehaviorHandle script, graph, draft, node, patch;
    SceneCallback state = {api};
    BML_BehaviorHook hook = {sizeof hook, OnSceneHook, &state, DropSceneHook};
    CHECK(api->CreateGraph("C graph", &r.Description) == BML_OK);
    r.StructSize = sizeof r;
    r.HasOwner = 1;
    r.Owner = owner;
    CHECK(api->CreateScript(ctx, &r, 9, &script) == BML_OK);
    CHECK(api->Release(0, r.Description) == BML_OK);
    CHECK(api->ActivateScript(ctx, script) == BML_OK);
    CHECK(api->DeactivateScript(ctx, script) == BML_OK);
    CHECK(api->RestartScript(ctx, script) == BML_OK);
    CHECK(api->InspectScript(ctx, script, BML_BEHAVIOR_LOGICAL, &graph) == BML_OK);
    CHECK(api->BeginEdit(ctx, graph, &draft) == BML_OK);
    CHECK(api->CreateHook(ctx, draft, "User", 2, 3, &hook, &node) == BML_OK);
    CHECK(api->Commit(ctx, &draft, 1, NULL, &patch) == BML_OK);
    CHECK(api->Release(ctx, draft) == BML_OK);
    CHECK(fire(data) == 4 && state.calls == 1 && state.releases == 0);
    CHECK(api->ActivateOutput(ctx, state.stale, 1) == BML_ERROR_INVALID_HANDLE);
    CHECK(api->Release(ctx, patch) == BML_OK && state.releases == 1);
    CHECK(api->Release(ctx, node) == BML_OK);
    CHECK(api->Release(ctx, graph) == BML_OK);
    CHECK(api->Release(ctx, script) == BML_OK);
    return 0;
}

int BML_CDECL

MakeSceneTextC(const BML_BehaviorInterface *api, BML_ModContextHandle ctx, BML_BehaviorHandle edit,
               BML_ObjectRef target, BML_ObjectRef mat, BML_BehaviorHandle *node) {
    BML_BBText2DOptions o = {0};
    if (!mat.Domain)
        return BML_CreateText2D(api, ctx, edit, target, "Default", node);
    o.Text = "Custom";
    o.FontIndex = 5;
    o.Alignment = 2;
    o.Flags = 7;
    o.Margin.left = 4;
    o.Margin.top = 5;
    o.Margin.right = 6;
    o.Margin.bottom = 7;
    o.Offset.y = 9;
    o.ParagraphIndentation.x = 10;
    o.BackgroundMaterial = mat;
    o.CaretMaterial = mat;
    o.CaretSize = .35f;
    CHECK(BML_CreateText2DEx(api, ctx, edit, target, &o, node) == BML_ERROR_INVALID_PARAMETER);
    o.StructSize = sizeof o;
    return BML_CreateText2DEx(api, ctx, edit, target, &o, node);
}

int BML_CDECL
CheckPrivateBehaviorSourcesC(const BML_BehaviorInterface *api, BML_ModContextHandle ctx,
                             BML_BehaviorHandle input, BML_BehaviorHandle output) {
    const uint32_t relations[] = {BML_BEHAVIOR_DIRECT_SOURCE, BML_BEHAVIOR_REAL_SOURCE,
                                  BML_BEHAVIOR_DESTINATION};
    for (size_t i = 0; i < 3; ++i) {
        BML_BehaviorHandle source = 1;
        BML_BehaviorHandle port = relations[i] == BML_BEHAVIOR_DESTINATION ? output : input;
        int rc = api->DataSource(ctx, port, relations[i], 0, &source);
        if (rc == BML_OK) {
            int32_t n = 63;
            BML_BehaviorValue value = {BML_BehaviorIntType(), &n, sizeof(n)};
            int write = api->WriteValue(ctx, source, &value);
            CHECK(api->Release(ctx, source) == BML_OK);
            CHECK(write == BML_ERROR_ACCESS_DENIED);
        }
        CHECK(rc == BML_ERROR_ACCESS_DENIED && source == 0);
    }
    return 0;
}

int BML_CDECL
CheckEntityReadsC(const BML_BehaviorInterface *api, BML_ModContextHandle ctx,
                  BML_BehaviorHandle pin, BML_BehaviorHandle outputs, BML_ObjectRef expected) {
    const BML_BehaviorGuid types[] = {BML_BehaviorEntityType(), BML_BehaviorObjectType()};
    for (size_t i = 0; i < 2; ++i) {
        BML_ObjectRef got = {0};
        size_t bytes = 0;
        CHECK(api->ReadValue(ctx, pin, types[i], NULL, &bytes) == BML_OK && bytes == sizeof(got));
        CHECK(api->ReadValue(ctx, pin, types[i], &got, &bytes) == BML_OK);
        CHECK(got.Domain == expected.Domain && got.Slot == expected.Slot &&
              got.Generation == expected.Generation);
        got.Domain = 0;
        CHECK(api->GetOutput(ctx, outputs, BML_BehaviorIndex(0), types[i], &got, &bytes) == BML_OK);
        CHECK(got.Domain == expected.Domain && got.Slot == expected.Slot &&
              got.Generation == expected.Generation);
        CHECK(api->GetOutput(ctx, outputs, BML_BehaviorName("Empty"), types[i], &got, &bytes) ==
              BML_OK);
        CHECK(got.Domain == 0);
    }
    return 0;
}
