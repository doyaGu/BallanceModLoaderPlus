# Behavior authoring

BML+ 0.3.15 exposes `bml.behavior` major 2, minor 0. Query it by ID **and** major version. A request for major 1 fails. Check the return code before using the table. `ScriptHelper` and `ExecuteBB` remain available.

## Run a Building Block

Construct `BML::Context ctx(this)` in `OnLoad` or a later callback (never in the `IMod` constructor before registration). The context identifies this Mod generation and expires at retirement. Use Behavior on the main thread. `PerSecond` converts a rate into the change for the current frame.

```cpp
#include <BML/Behavior.hpp>
#include <BML/BB/Logics.hpp>

BML::Result<float> Step(IMod *mod, float rate) {
    return BML::Context(mod).Behavior().Call(BML::BB::PerSecond(rate));
}
```

`Block(Guid)` describes a prototype. Configure `Setting`, `Pin`, `Local`, `Target` and `Entry` by index or exact case-sensitive name where applicable. `Refresh()` marks a layout boundary after settings change. Descriptions are values, so changing a copy does not change an earlier graph. `Validate()` preflights the description without running it.

| Operation | Lifetime and result |
| --- | --- |
| `Call` | Synchronous. A pending step returns `BML_ERROR_REQUIRES_CONTINUATION`. It never retries automatically. |
| `Start` | Begins immediately. A launch error means no task was created. Once launched, check `State()` or `IsFinished()` and read `GetResult()` repeatedly. `Cancel()` requests cancellation. Dropping a task handle does not cancel the work. |
| `Spawn` | Creates a reusable instance. Set writable parameters and call `Activate()` to schedule inputs. `Close()` invalidates all copies. The last owning handle closes the instance. `Ref()` gives a weak reference and `Lock()` attempts to acquire ownership. |

`Call` on an untyped description returns `Result<Outputs>`. `IsActive(key)` tests whether that output port activated (accumulated across steps in `Task::GetResult()`), and `Get<T>` reads final parameter values. Use `Out` for explicit lookup errors. No activated output is required for execution to succeed. `Returns<T>` selects a typed result and `Returns()` discards it. For intermediate outputs, subscribe through `OnOutput` or pass the observer to `Start` to see the first step.

## Build a graph

```cpp
BML::Graph pulse("Pulse");
auto enter = pulse.AddInput("Start");
auto leave = pulse.AddOutput("Done");
auto scale = pulse.Add(BML::BB::PerSecond(10.0f));
pulse.Flow(enter, scale.In(0));
pulse.Flow(scale.Out(0), leave);
pulse.Push(scale.Pout(0), pulse.AddPout("Step", BML_BehaviorFloatType()));

auto result = ctx.Behavior().Call(pulse.Returns<float>("Step"));
```

`Flow` connects execution ports. `BindTo`, `ShareTo` and `Push` connect data. A bound input reads the effective value and rejects direct writes. Use `DirectSource()`, `RealSource()` or `Destination(index)` to access the intended data source. A `Node`, `Port` or `Link` refers to its own graph. Reacquire ports after refreshing the owning node.

`WithOwner(ref)` selects a CK execution owner without changing which Mod owns the resources. `Target` remains a per-node setting. Use `ctx.Reference(object->GetID())` and `ctx.Resolve(ref)` for checked conversions. To attach a new script, use `service.WithOwner(ref).CreateScript(graph)` and retain the returned `Script`.

## Edit a loaded graph

Store the patch on your Mod. Replace the example node name with the actual name in the target script.

```cpp
BML::Patch patch;

int Observe(IMod *mod, uint32_t scriptId) {
    BML::Context ctx(mod);
    auto script = ctx.Reference(scriptId);
    if (!script) return script.Code();
    auto service = ctx.Behavior();
    auto snapshot = service.Inspect(*script);
    if (!snapshot) return snapshot.Code();
    auto node = snapshot->FindUnique("Start");
    if (!node) return node.Code();

    auto edit = snapshot->Edit();
    edit.HookAfter(*node, [](BML::HookContext &frame) {
        // Record frame.DeltaTime() here.
    });
    auto installed = service.Commit(edit, "Observe Start");
    if (!installed) return installed.Code();
    patch = installed.Take();
    return BML_OK;
}
```

`Inspect` defaults to the logical graph. Use `View::Physical` to inspect inserted nodes. `Next`, `Previous`, `NextLink` and `PreviousLink` follow CK connection order. `FindUnique` rejects ambiguous names. Reinspect after structural changes. `Commit` accepts one edit or a batch. Use `patch.Resolve` on created nodes and ports to get live references. `Replace` updates a patch atomically, `SetEnabled` controls admission, and `Close` requests restoration. Reinstall on the next load of the relevant game script.

`HookBefore` and `HookAfter` attach immediately adjacent to a node. `Hook` targets a connection, `Tap` observes a port, and `CreateHook` creates a custom block. Ordinary hooks pass through unless `Skip()` is called. Each invocation has a separate frame. A custom hook must activate its own outputs. While a hook is executing, synchronous `Commit`, `Replace`, and `SetEnabled` targeting that same top-level script return `BML_ERROR_BUSY` (edits to other scripts remain available, and `Close` defers restoration to the next safe point). Keep the frame inside the callback. Do not hold raw CK pointers across world changes.

## C interface

Pass the address of the registered `IMod` as `uintptr_t` from its own module. The `bml.behavior.context` 1.0 table supplies `Acquire`, `Reference` and `Resolve`. The C helpers in `BML/BB` construct requests using the same Behavior table. Release descriptions with context zero and owned runtime handles with their issuing context. Callback arguments are borrowed. Retain a handle before saving it beyond the callback.

```c
#include <BML/BB/Logics.h>

int Step(uintptr_t mod, float rate, float *value) {
    const void *table = NULL;
    const BML_BehaviorContextInterface *context;
    const BML_BehaviorInterface *api;
    BML_ModContextHandle ctx = 0;
    BML_BehaviorRequest request = {0};
    BML_BehaviorHandle result = 0;
    size_t size = sizeof(float);
    int rc;
    if (!value) return BML_ERROR_INVALID_PARAMETER;
    rc = BML_GetInterface(BML_BEHAVIOR_CONTEXT_ID, BML_BEHAVIOR_CONTEXT_MAJOR, &table);
    if (rc) return rc;
    context = (const BML_BehaviorContextInterface *)table;
    if (context->Header.StructSize < sizeof *context) return BML_ERROR_VERSION_MISMATCH;
    rc = context->Acquire(mod, &ctx);
    if (rc) return rc;
    rc = BML_GetInterface(BML_BEHAVIOR_INTERFACE_ID, BML_BEHAVIOR_INTERFACE_MAJOR, &table);
    if (rc) return rc;
    api = (const BML_BehaviorInterface *)table;
    rc = BML_BBPerSecond(api, rate, &request);
    if (rc) return rc;
    rc = api->Call(ctx, &request, &result);
    api->Release(0, request.Description);
    if (rc) return rc;
    rc = api->ReadValue(ctx, result, BML_BehaviorFloatType(), value, &size);
    api->Release(ctx, result);
    return rc;
}
```

## AngelScript

Scripts written against the 0.3.14 `BML::Behavior` namespace need to migrate to `ctx.Behavior()`. Replace prototype factories with `BML::Block` or `BML::BB` factories, and edit existing graphs through snapshots and patches.

Place these members in a `[bml.mod]` class. The script binding uses the public C++ SDK and the current `BML::ModContext`. Calls return integer status codes and write results to output arguments. Use `ctx.Reference(obj)` when starting with a borrowed CK object, or `event.Script` inside `OnLoadScript`.

```angelscript
BML::Patch@ patch;

void OnProcess(const BML::ModContext &in ctx) {
    float step;
    if (ctx.Behavior().Call(BML::BB::PerSecond(10.0f), step) != 0)
        return;
    // Use step for this frame.
}

void AfterStart(const BML::ModContext &in ctx, BML::HookContext@ frame) {
    ctx.LogInfo("Start");
}

void OnLoadScript(const BML::ModContext &in ctx, const BML::LoadScriptEvent &in event) {
    if (patch !is null && patch.IsValid()) return;
    auto service = ctx.Behavior();
    BML::GraphSnapshot graph;
    BML::NodeView node;
    if (service.Inspect(event.Script, graph) != 0 || graph.Name() != "Example") return;
    if (graph.FindUnique("Start", node) != 0) return;
    auto edit = graph.Edit();
    edit.HookAfter(node, BML::HookCallback(this.AfterStart));
    if (service.Commit(edit, patch) != 0) ctx.LogError("Cannot install hook");
}
```

Use `array<BML::Edit@>` with `Commit` or `Replace` for a batch. Keep the resulting `Patch@` while the change is needed. `HookBlockRef@` and `InsertHookBlock*` remain available for existing single-link callbacks.
