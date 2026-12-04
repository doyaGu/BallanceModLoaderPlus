# Behavior authoring

`BML/Behavior.hpp` is the stable C++ interface for Native Mods that use Virtools Behaviors. It can create and execute registered Building Blocks whose parameters use supported value domains, create a top-level Script graph, inspect or edit Behavior graphs, and read, write, or activate existing live nodes and parameter slots. `BML/Behavior.h` exposes the versioned `bml.behavior.v2` C seam (current `2.1`, tail-compatible with `2.0`); C++ authors normally do not need its wire DTOs. Native Mods must use the SDL SDK matching the host platform and ABI.

The domain types in `BML::Behavior` and the versioned C function table in `BML/Behavior.h` are public APIs. `BML::Behavior::Detail` contains the header-only implementation; Mods must not name it directly, and it carries no source-compatibility guarantee.

### Where the C seam fits

`BML/Behavior.h` is the complete low-level interface, not a partial transport format for the C++ facade. Prototype discovery, Block execution, Frame reads, Graph inspection, Watches, Scripts, Patches, and Plans all use the same 1.0 function table. The C++ facade calls that table and does not rely on private module entry points. A C translation unit can therefore use the module without including Virtools or C++ Behavior headers:

```c
#include <BML/Behavior.h>

static void UseBehavior(BML_ModContextHandle ctx) {
    const void *found = NULL;
    const BML_BehaviorInterfaceV2 *behavior;
    BML_BehaviorStatus status = {0};
    BML_BehaviorSession session = NULL;

    if (BML_GetInterface(BML_BEHAVIOR_INTERFACE_ID,
                         BML_BEHAVIOR_INTERFACE_MAJOR, &found) != BML_OK)
        return;
    behavior = (const BML_BehaviorInterfaceV2 *) found;
    if (!BML_IFACE_HAS(behavior, BML_BehaviorInterfaceV2, CloseSession))
        return;

    status.StructSize = sizeof(status);
    if (behavior->OpenSession(ctx, &session, &status) != BML_OK)
        return;

    /* Discover a Prototype and use the rest of the Behavior table here. */
    behavior->CloseSession(session);
}
```

Initialize `StructSize` in every record that contains it. The layouts of all 1.0 data records are fixed. Later minor versions may append function pointers to `BML_BehaviorInterfaceV2`; new data uses a newly named record instead of extending an existing one.

Input strings and arrays are borrowed only for the call. Variable-size Frame, Graph, and Layout reads either write the complete result or report the required buffer size. Use `BML_BEHAVIOR_HAS_1_0` for the full 1.0 API and `BML_IFACE_HAS` for members added later.

All text in this SDL branch is UTF-8, including CK names, string values and status messages. Behavior text is not converted through ACP; malformed UTF-8 is rejected rather than decoded using an old code-page hint. Owner, Patch and Plan identifiers remain UTF-8.

A pure C Mod boots through `BML_GetModInterface` in `BML/Mod.h`; C++ uses `BML_DEFINE_MOD` over that same C protocol. Both call the Behavior table while following Mod ownership, game-thread, world-reset and `BML_ObjectRef` lifetime rules. The Behavior interface runs inside BML; it is not a standalone engine library. See the [Native API](native-mod-api.md) and installed `examples/native-c-mod`.

## 1. Object model

```text
Prototype -> Block -> Call / Task / Instance -> Frames
                         |
                         +--------------------> live CKBehavior

existing CKBehavior graph -> Graph snapshot -> Edit -> Patch / Plan

CKBeObject -> Script -> Graph snapshot -> Edit -> Patch
```

| Object | Meaning |
| --- | --- |
| `Prototype` | One registered BB provider, identified by GUID and provider generation |
| `Block` | A copyable BB configuration; it does not own a `CKBehavior` yet |
| `Call` / `Task` / `Instance` | Each owns one real `CKBehavior`; only execution ownership differs |
| `Frames` | Copied control-flow results and optional Pout values from native Execute |
| `Script` | One owner-scoped, top-level graph-backed `CKBehavior` |
| `Graph` | An immutable snapshot of a Behavior graph |
| `NodePattern` | Structural conditions resolved within one graph scope |
| `Edit` | A symbolic graph transformation that has not been installed |
| `Patch` | An Edit installed on one exact graph snapshot |
| `Plan` | An Edit reconciled against selected scripts across worlds |

Choose the entry point by the lifetime of the work:

| Need | Start with | Result |
| --- | --- | --- |
| Execute one BB outside a graph | `Session::Use` | `Block`, then `Call`, `Task`, or `Instance` |
| Inspect or change a graph that exists now | `Session::Inspect` | `Graph`, then an exact `Patch` |
| Keep a game Script changed across world loads | `Session::Plan` | `Plan` |
| Create a new top-level Script | `Session::CreateScript` | `Script` |
| Use a known retail BB with typed options | `Behavior/Blocks/*.hpp` | An ordinary `Block` |

The rest of this guide follows that order: BB execution first, graph reading and creation next, then graph edits and their lifetime.

## Apply graph edits

New Mods use `Session::Apply(name, ownership, On(target, edit))` with a logical `Graph` snapshot or a `Scripts::One/Each` selector. An exact batch applies to the indicated graphs together. During an `OnLoadScript` callback, exact edits targeting the newly loaded script or its subgraphs publish synchronously so subsequent `SetInput` updates and sibling Mods observe the applied graph immediately; edits targeting unrelated or executing graphs defer to the next safe point. After publication, each graph-owned installation lives with its own target graph. A Script selector reconciles each matching instance independently, including after a world reload. A submission exposes apply and recovery failures separately. The loader restores the affected graph when publication fails.

Ownership determines what happens when the submission closes.

- `EditOwnership::Submission` retires its installations and stops admitting callbacks immediately. Graph teardown runs at a safe point. Use this for Edits that contain Hooks or other Mod callbacks.
- `EditOwnership::Graph` lets published edits live until their graph disappears. Closing a Script submission stops selecting new instances. Closing a queued exact edit lets it reach its safe point before releasing the submission.

Use `Find(graph)` to pick a current installation or `Find()` when exactly one can match. Receipts become stale after closure or when the underlying graph installation changes. Use `Installation::Read/Set` for one installation and `SetInput` for an authored Local whose value should persist into future installations. `SetInput` requires an owned literal that matches the Local's declared type.

```cpp
namespace Behavior = BML::Behavior;

Behavior::Edit edit;
auto root = edit.Root();
auto input = root.AppendLocal("Enabled", CKPGUID_BOOL);
root.Set(input, true);
auto result = session.Apply(
    "My edit", Behavior::EditOwnership::Submission,
    Behavior::On(Behavior::Scripts::One("Levelinit_build"), edit));
if (result) {
    auto submission = std::move(result).Value();
    auto updated = submission.SetInput(input, false);
    if (updated) {
        auto installation = submission.Find();
        if (installation) {
            auto observed = installation->Read(input);
            // Use the observed value while this installation is current.
        }
    }
    // Retain the submission for as long as the selection should reconcile.
}
```

Submission-owned edits can start disabled with `ApplyOptions{.Enabled = false}`.
`Submission::SetEnabled(false)` restores current installations at a safe point
and retains the definition and its inputs. Re-enabling uses the same handle.
Requesting enable again for a Script submission retries failed instances and
preserves healthy installations. The last enable request before a safe point wins.
`Replace` changes the definition on the same submission, preserving its unchanged
installation prefix. If the candidate fails, the loader restores the previous
definition and its symbols and inputs. `Info()` reports the requested enable
state, installation state, and separate apply and recovery failures.
`Installations()` lists live installations, and `Installation::Resolve` maps
an authored node to an object reference.

AngelScript uses `edit.Apply(name, graph, ownership)` or
`edit.Apply(name, script, ownership, each)`, with overloads that accept an
explicit `enabled` argument. C clients use `BML_BEHAVIOR_HAS_1_1` and
`SubmitEdit`. Version 1.2 supplies atomic input updates across target bindings,
and 1.3 adds enable control, replacement, and installation queries. Check
`BML_IFACE_HAS` before calling appended members. Existing Patch and Plan
entry points use the same submission and recovery implementation.

## 2. Open a Session

Open a `Session` inside `OnLoad(const BML::Context &ctx)`;
`m_Behavior` below is a `Session` member of the Mod:

```cpp
#include <BML/Behavior.hpp>
using namespace BML::Behavior;

auto opened = Session::Open(ctx);
if (!opened) {
    ctx.Log().Error("Behavior unavailable: " + opened.GetStatus().Message);
    return;
}
m_Behavior = std::move(opened).Value();
```

The Loader validates the explicit `ctx` capability handle and binds the Session to the current Mod generation. A Session survives world reset. Runs, Scripts, Watches, and Patches tied to that world expire. Replacing the host retires its Sessions. Session, Run, and Watch handles are never reused in the process. On Mod unload, the Loader stops new admission and retires callbacks and native Behaviors before unloading the module.

`Behavior::Result<T>` is an alias of the shared `BML::Result<T, Behavior::Status>`; only the diagnostic remains Behavior-specific. Call `Result<T>::Value()` on a temporary Result or `std::move(result).Value()` to move ownership of a move-only domain object out of a named Result; moving via rvalue `Value()` clears the stored value, while keeping `Code()` and `GetStatus()` available for diagnostics.

Objects created through a Session retain their own Session lease. Moving or `Reset()`-ing the original `Session` value releases that value's lease but does not invalidate a live Block, run, Script, Watch, Patch, or Plan. The native Session closes when its last lease is released.

`Session::Adopt(api, handle)` takes ownership of a Session handle that was opened through the C table by other means, such as a host that opens Sessions for the Mods it runs. The adopted handle follows the same lease rule; if Adopt fails, it closes the handle at once.

### Find a Prototype

Use a known `CKGUID` directly, or query the catalog when the GUID is unknown or the current provider identity must be pinned:

```cpp
PrototypeQuery query;
query.Name = "Physicalize";

auto found = m_Behavior.Prototypes(query);
if (!found || found->size() != 1)
    return;

Prototype prototype = found->front().Ref;
auto declared = m_Behavior.Layout(prototype);
```

An empty `PrototypeQuery` returns every discoverable registration. `Session::Layout(prototype)` reads the declared Layout without creating a native Instance or sending lifecycle callbacks.

## 3. Configure any Building Block

`Session::Use` creates a `Block` from a Prototype:

```cpp
auto block = m_Behavior.Use(prototype)
    .TargetOwner()
    .Settings({{"Mode", 2}, {"Detail", 4}})
    .Settings({{"Created Later", 9}})
    .Pins({{"Strength", 12.0f}})
    .Locals({{"Accumulator", 0.0f}});

auto task = block.Start("Run", Signals(64).Pouts());
```

Each `Settings({...})` call is one Setting stage. Runtime sends `SETTINGSEDITED` after a stage; the BB may rebuild its interface in that callback, so the next stage is resolved against the new live Layout. Pins and Locals are applied after all Setting stages. Frame retention belongs to each Call, Task, or Instance rather than to the reusable Block.

Targets are explicit: `TargetOwner()`, `Target(type, object)`, or `NullTarget(type)`. Slot selectors are explicit too: `At(index)`, `Named(name, occurrence)`, or `Unique(name)`. A string overload means `Unique(name)` and never silently selects the first duplicate.

Variable-parameter Blocks such as `Identity` select their native parameter
types on the Block itself:

```cpp
auto identity = session.Use(VT_LOGICS_IDENTITY)
    .PinType(At(0), CKPGUID_BOOL)
    .PoutType("pOut 0", CKPGUID_BOOL)
    .Pins({{At(0), true}});
```

`PinType` and `PoutType` accept the same index and name selectors as other
Block configuration. Runtime applies them after Setting callbacks establish
the live Layout, but before Pin binding and the final `EDITED` callback. They
therefore work identically for `Call`, `Start`, `Spawn`, `SpawnIn`, and
`Edit::Graph::Add`; they are not graph transformations and cannot change a
borrowed game Node.

`PinType` also retypes the Runtime-owned default source. If another managed Pin
uses that source, Runtime gives the changed Pin an independent copy. Foreign
sources keep their types; the final binding must be compatible with the selected
Pin type.

`Block::Validate()` is an optional declared-Layout check and does not create a `CKBehavior`. It can check only the Target, selectors, and types present in the Prototype's initial declaration. Slots created by Setting callbacks are checked during real run admission. Admission performs the complete native checks even when `Validate()` was not called.

The first validation or admission that can identify a provider pins its generation. If another provider later registers the same GUID, the old Block becomes stale instead of changing implementation. When provider retirement cannot be tracked, immediate runs may use generation zero, but such a Block cannot be stored in a Plan.

## 4. Choose who owns Execute

The three run types own the same native kind of object:

| Operation | First Execute | Later Execute |
| --- | --- | --- |
| `Call(input)` | Immediately, once | Only after `Continue()` succeeds |
| `Start(input)` | Immediately, once | Loader advances native continuation per game frame |
| `Spawn()` | None | The Mod drives it with `Pulse(input)` |
| `SpawnIn(graph)` | None | Like Spawn, but parked as an unconnected graph node |

```cpp
auto once = block.Call("Run");
auto task = block.Start("Run", Latest());
auto instance = block.Spawn();
auto parked = block.SpawnIn(graph);

if (instance)
    instance->Pulse("Reset");
```

A Frame policy belongs to that run only; the reusable Block has no observation policy. `Call::Continue()` keeps the same native Instance; it does not create or reactivate another one. Success consumes the Call and returns its Task; failure leaves the Call usable.

When a BB has only one In, `Call(policy)` and `Start(policy)` select it without a placeholder Selector. Use a Selector or string overload when choosing a particular In.

An Instance executes at most once per game frame. Same-frame and reentrant Pulses queue; repeated admissions of the same logical In coalesce, while distinct Ins retain first-admission order. A Pulse queued by index keeps the In it named at admission: if the Ins move before it runs, it still activates that In, and the run fails with `LayoutChanged` only when that In has been removed. A Slot from an older layout generation is refused at admission. `Ready` means no native continuation and no queued In. It does not mean the BB released Local or manager state.

All run types provide `Info()`, `TakeFrames()`, `Layout()`, `Inspect()`, `Set()`, `Bind()`, `Settings()`, and `Close()`. Only `Call` provides `Continue()`; `Task` and `Instance` provide `Pulse()`.

## 5. Read Frames

Every native Execute creates one immutable Frame before Runtime clears that execution's active Outs. It records sequence, game frame, native result, continuation, active Outs, and diagnostics.

Frame retention and Pout capture are independent:

| Policy | Retained Frames |
| --- | --- |
| `Signals(n)` | First, signalled, failure, and non-continuing Frames |
| `EachFrame(n)` | Every Execute |
| `Latest()` | Latest continuing, failure, and non-continuing Frames |
| `Ignore()` | No ordinary Frames; failure and non-continuing Frames remain visible |

Runtime reads Pouts only when the policy includes `.Pouts()`:

```cpp
auto task = block.Start("Run", Signals(64).Pouts());

Frames frames;
frames.Reserve(16, 4096);
if (auto taken = task->TakeFrames(frames)) {
    for (Frame frame : frames) {
        if (frame.HasOut("Done")) {
            auto speed = frame.Pout<float>("Speed");
            if (speed)
                Use(speed.Value());
        }
    }
}
```

`TakeFrames()` allocates as needed. `TakeFrames(Frames&)` reuses existing header and payload buffers; with sufficient capacity it makes one C call and allocates no record or string objects. The name makes its consuming behavior distinct from `Result<T>::Take()`. `Frame`, `Out`, and `Pout` are read-only views into their owning `Frames` and become invalid after that `Frames` is modified.

Only an lvalue `Frames` can produce views, so a temporary cannot leave a dangling `Frame`. `Clear()` keeps reusable capacity. After an exceptional large batch, `ShrinkToFit()` releases unused header and payload storage.

An object Pout receives an `ObjectRef` while the object is live. An Object List
Pout (`CKPGUID_OBJECTARRAY`) is exposed as `ObjectList`, a zero-allocation view
of the capture-time references:

```cpp
auto loaded = frame.Pout<ObjectList>("Loaded Objects");
if (loaded) {
    for (ObjectRef object : loaded.Value()) {
        if (auto info = ctx.Scene().ReadObject(object))
            Use(static_cast<CK_ID>(info.Value().Id));
    }
}
```

The view belongs to `Frames`, like `Frame`, `Out`, and `Pout`; iterating it does
not allocate. Later Frame reads never touch the original CK parameter, Object
List, or objects. A deleted object therefore leaves a stale `ObjectRef` rather
than a dangling CK pointer. If any Pout cannot be read or encoded, Runtime
discards that incomplete Pout batch but preserves the same Frame's active Outs
and diagnostic. Object List is an output form, not a Block literal.

A Frame without continuation does not mean its run handle has closed: a `Ready` Instance can still accept another Pulse. Admission stops only on failure, explicit close, or queue overflow.

A `Close()` requested while the Block executes makes that Execute's Frame the run's last. The Frame carries `Cancelled`, reports no continuation, and keeps its Pouts when the policy includes `.Pouts()`.

A bounded store does not discard an old Frame to admit a new one. It stops the run and reports `FrameQueueFull` in a separate failure slot. Taking Frames releases ordinary queue capacity.

## 6. Use the live Layout

A run's `Layout()` describes its configured native interface. A `Slot` carries the Instance identity and layout generation and can be passed directly to `Set()` or `Bind()`:

```cpp
auto layout = instance->Layout();
if (layout) {
    if (auto strength = layout->Find(SlotKind::Pin, "Strength"))
        instance->Set(*strength, 20.0f);
}
```

`Layout::Find(kind, name, occurrence)` looks a Slot up by name. `Layout::Select(kind, selector)` accepts the same selectors as Block configuration; when a selector that requires a unique match finds several Slots, it returns null and reports the ambiguity through its optional flag.

A lifecycle callback boundary invalidates old Slots because the provider may rebuild a same-shaped interface. Ordinary Execute advances the layout generation only when Target, In/Out, Pin/Pout, Setting, or Local identity actually changes. A stale Slot or Port returns `LayoutChanged` instead of retargeting an old ordinal.

Graph edits also invalidate Slots when an `EDITED` callback changes the live
Layout, including during Patch teardown. Read the Run's Layout again after such
an edit. Value-only edits preserve existing graph snapshots.

`Settings({...})` applies another live Setting stage. Runtime then reads the new Layout and restores Target, Pin, Local, and source relations that remain unique and type-compatible. Once native mutation begins, any write, callback, Layout, or relation failure makes the run `Failed`: `Info()` preserves the first `Status`, later mutation and execution are rejected with that same diagnostic, and the native Instance remains owned until `Close()`.

## 7. Inspect a graph

`Session::Inspect` and a run's `Inspect` return immutable `Graph` snapshots:

```cpp
auto snapshot = m_Behavior.Inspect(script);
if (!snapshot)
    return;

auto counter = snapshot->Find(Named("Counter_Active", 0));
if (counter) {
    auto value = snapshot->Read(counter->Pout("Count"));
    // Use value while snapshot is alive.
}
```

Pass `View::Live` directly to `Session::Inspect` when the physical graph is required; this avoids reading a Logical snapshot first. `Graph::Logical()` and `Live()` remain useful when switching views from an existing snapshot.

`Find` and `FindAll` accept the same selectors as Block slots: `At(index)`,
`Named(name, occurrence)`, and `Unique(name)`. An optional Prototype GUID narrows
the match. They search direct child Nodes; the snapshot root is obtained only
through `Root()`. `Node::Index()` is the direct-child position in that graph and
`Node::IsGraph()` distinguishes a graph-backed Behavior from a function-backed
BB. `Graph::Inspect(node)` enters a graph-backed child and returns a new snapshot
whose root is that Node. Native pointers enter the model only at the root through
`Session::Inspect(CKBehavior *)`; child Nodes and Links are obtained from the
snapshot, so an edit cannot silently mix identities from different graphs.
`At(index)` is deliberately positional: it uses the current Graph view's child
order. Logical indices are dense after Patch infrastructure is hidden; Live
indices are the native child positions. Virtools sorts children by priority
when one is added, and equal-priority order is scheduler-visible but is not a
cross-world structural identity. Exact Graph
snapshots protect that position; `Require(snapshotNode)` instead copies a unique
name, Prototype, kind, and port shape for later structural resolution.
`Port::Index()` likewise preserves the native CK slot index. Local indexes may
be sparse because Settings share CK's local-parameter array but are exposed as
a separate slot kind; prefer a name selector unless the native index is part of
the BB's documented parameter layout.

`Incoming` and `Outgoing` are zero-allocation indexed Link views and do not scan
unrelated Links. `Links()` and `Incoming` follow the graph's Link collection
order, while `Outgoing` follows each source IO's Virtools traversal order.
`Entering`, `Leaving`,
`Previous`, and `Next` require a unique topology result and report ambiguity
instead of choosing an arbitrary branch. Node, Port, Link, and
ParameterOperation are lightweight views into one shared snapshot allocation.
`Graph::Operations()` reports each native `CKParameterOperation`, including its
operation GUID, exact result/input type tuple, graph owner, and object identity.
A Port retains its Node's layout generation, so it cannot be used against a
later incompatible Layout.

`Logical()` rereads the author-visible graph; `Live()` rereads the physical CK graph. Logical view keeps explicit Add and Flow edits, hides the exact infrastructure installed by Tap, Before, After, and Splice, and restores a splice anchor's logical endpoints. A graph fingerprint covers native identities, priorities, layouts, parameter operations, Link topology, child scheduling order, and each source IO's Link traversal order. The order of the graph's own Link collection only feeds CK2's activation flags, so the fingerprint leaves it out. Patch journals restore child scheduling order and source IO traversal order exactly. A native graph whose source IO reaches a Link owned by another graph is rejected rather than published. If foreign code changes a claimed after-image, Apply reports `GraphChanged`; Close reports `RevertConflict` before changing the graph.

`Graph::Read` follows stored, direct, and shared sources without evaluating a Parameter Operation. Operation values are reported as indeterminate. `ObservedValue::As<T>()` extracts typed values (`bool`, `int32_t`, `float`, `std::string`, `BML_Vec*`, `VxVector`, `VxMatrix`, `ObjectRef`, etc.) with explicit type-mismatch errors instead of manual `std::get_if` boilerplate, and `Value::Key(...)` constructs a `CKPGUID_KEY`-typed literal.

When a graph legitimately has multiple child Nodes with the same name or multiple outgoing links, use the ordered static queries on `Graph`:

- `FindFirst(name|selector, prototype)` and `FindNth(name, occurrence, prototype)` return the first or N-th matching direct child in the graph's native child order.
- `VisitNodes(recursive, visitor)` traverses direct children in order (and, when `recursive` is true, inspects each graph-backed child in post-order before invoking `visitor` on the child node itself); returning `false` from a bool-returning visitor stops traversal early. `FindFirstRecursive(name, prototype)` builds on this traversal.
- `FindNextLink(source, targetName, sourceOutIndex, targetInIndex)` and `FindNext(...)` return the first matching outgoing link or target node in outgoing link order, including overloads starting from a `Port` (such as `graph.FindNext(graph.Root().In(0))`).

### Checked live node and slot access

A `Graph` snapshot is immutable and captures values at inspection time. When a Mod needs per-frame activity checks, imperative activation, or live parameter reads and writes on existing game nodes (backed by `bml.behavior.v2 2.1`, checkable in C via `BML_BEHAVIOR_HAS_2_1`), obtain lightweight handles from the snapshot:

```cpp
auto node = graph->FindFirst("TT Set Dynamic Position");
auto liveDynPos = node->Live(); // BML::Behavior::LiveNode
auto sectorSlot = nextNode->Pout(0).Destination(0); // BML::Behavior::LiveSlot

if (auto state = liveDynPos.ReadState(session, SlotKind::Out, 1); state && state->Active) {
    // state->QuerySlotActive holds the exact Out(1) active state (even beyond port 63).
}
auto sector = sectorSlot.ReadAs<std::int32_t>(session);
if (!sector)
    return;
auto written = sectorSlot.Write(session, sector.Value() + 1);
if (!written)
    return;
auto activated = liveDynPos.ActivateInput(session, 0, /*activateNode=*/true);
if (!activated) {
    if (auto restored = sectorSlot.Write(session, sector.Value()); !restored)
        ctx.Log().Warn("Could not restore the previous sector.");
    return;
}
```

- `LiveNode` (from `Node::Live()`, `LiveNode::FromNode(ref, layoutGen)`, or `LiveNode::FromScript(ref)`) exposes `ReadState(session)` (whole-node state, usable with `FromScript`), `ReadState(session, queryKind, queryIndex)` (indexed `In`/`Out` port query, requiring a non-zero `LayoutGeneration`), `IsActive`, `IsInputActive`, `IsOutputActive`, `Activate`, `ActivateInput(session, index, activateNode, activateParent)`, and `ActivateSceneReset` (for top-level scripts). Every call validates game-thread ownership, live world identity, layout generation, and IO bounds.
- `LiveSlot` (from `Port::Live(SlotSource)` or `Port::Destination(index)`) exposes `Read`, `ReadAs<T>`, and `Write(session, value, propagate)`. `SlotSource` selects `Real` (default), `Direct`, `Shared`, or `Destination` (for `Pout` destinations). Writes to `CKParameterOperation` outputs are rejected with `SourceConflict`; `Pout` writes default to `propagate = false` (updating only that `Pout`) and propagate to destinations only when `propagate = true`.

Check each live operation before changing gameplay state. Read and validate values before modifying scene objects or recording a checkpoint. When a write and activation form one operation, keep the previous value so you can restore it if activation fails.

Watches sample a graph, Layout, or value once per game frame. Observation or callback failure retains the first `Status`, moves the Watch to `Failed`, and stops later callbacks. Deleting the watched graph or Node also fails the Watch; it never follows a later object that reuses the CK_ID. Samples compare by their stored bits, so a NaN value is not reported as a change on every frame.

## 8. Create a Script graph

`Session::CreateScript` creates a top-level Script owned by a live `CKBeObject` in the current Scene and installs its initial `Edit` before returning. The Script starts inactive, so Virtools cannot schedule a partially defined graph:

```cpp
Edit body;
auto graph = body.Root();
graph.AppendIn("Start");
graph.AppendOut("Done");
auto left = graph.AppendLocal("Left", CKPGUID_FLOAT);
auto sum = graph.AddOperation(
    addition, CKPGUID_FLOAT, CKPGUID_FLOAT, CKPGUID_FLOAT);
graph.Bind(left, 2.0f)
    .Bind(sum.Input(0), left)
    .Bind(sum.Input(1), 3.0f);

auto created = m_Behavior.CreateScript(owner, "My Script", body);
if (!created)
    return;
Script script = std::move(created).Value();
script.Activate();
```

`CreateScript` performs the one native `AddScript` operation that establishes both owner and Scene membership. It then compiles and applies the complete Edit. A validation, lifecycle, callback, or graph failure returns no Script handle, removes the unpublished root, and publishes nothing to Plans. The installed body belongs to the Script rather than to a second public Patch handle.

`Activate()` schedules an inactive Script without reset semantics. `Restart()` explicitly requests Virtools activation reset, including when the Script is already active. `Deactivate()` stops scheduling it.

`Edit::Root()` returns the symbolic root scope of the graph being authored; the snapshot root must not be imported with `Use()` for this purpose. The root may own In, Out, Pin, Pout, and Local parameters. `AddOperation` adds a real graph-owned `CKParameterOperation`; Virtools selects its function from the operation GUID and the exact result/input type tuple, and evaluates its result lazily when a consumer reads it. Every declared operation input must be bound. `Script::Apply()` remains available for later incremental edits. An accepted activation request is applied at the next Behavior safe point, after pending Patches have reconciled. `Restart()` requests Virtools reset semantics even if the Script is already active.

Script closure is also completed at a safe point: `Close()` can first return `CloseState::Closing`, and a later call returns `Closed` after deactivation, owner removal, and native destruction. Close the Script before destroying its owner; Mod unload and world reset perform the same retirement automatically.

## 9. Edit a graph

`Edit` is one symbolic transformation with explicit graph scopes:

```cpp
Edit edit;
auto root = edit.Root();
auto dispatch = root.Require(
    NodePattern("Switch On Message")
        .Kind(BehaviorKind::Function)
        .Ins(2).Outs(11).Pins(11).Pouts(0));
auto checkpoint = root.Require(
    NodePattern("Wait Message").Pin(
        0, Value::As(CKPGUID_MESSAGE, checkpointMessage)));
auto highscoreNode = root.Require("Highscore");
auto highscore = highscoreNode.Graph();

auto done = highscore.AppendOut("Done");
auto activators = highscore.Each("Activate Script");
highscore.Flow(activators.Out(), done);
root.After(highscoreNode.Out("Done"), hook);
```

`NodePattern` is the structural vocabulary used by `Require`. It can
combine an index/name selector, Prototype, Behavior kind, exact counts for each
port family, and non-forcing observations of Target, Pin, Pout, Setting, or
Local values. All conditions identify one Node together; an absent or ambiguous
match leaves a Plan unsatisfied. Patterns contain no native identity and no
author predicate, so the Plan can resolve the same Edit again when its Script
appears in another world. Value reads are performed only for candidates that
already satisfy the cheaper structural conditions. A Pin value condition
matches against the Pin's declared type as well as its source's type, since
CK2 lets a Pin read a source whose type derives from its own.

`Require(pattern)` selects exactly one Node. `Each(pattern)` selects a non-empty
set and repeats operations on its `Ports` in native child-index order; it is not
an author callback and retains no executable predicate. `Splice`, `Redirect`,
and `Reconnect` rewire exactly one Link, so they refuse a port of an `Each`
Node with `StateInvalid`. `Next` and `Previous`
name the Node at the other end of one control Link. Their optional
`NodePattern` filters the connected Nodes before requiring a unique relation,
which is useful for outputs that legitimately fan out. `Leaving`, `Entering`,
and `To` name Links by topology. These relations are resolved again from the
logical graph whenever a Plan installs, so callers do not cache a snapshot or a
slot index. `Redirect(incoming, leaving)` sends the first Link to the current
destination of the second and is the direct way to bypass a Block. A Redirect
is the author's intended topology and therefore remains visible in the Logical
view; only its physical Link-chain infrastructure is hidden.

The Node overloads of `Next`, `Previous`, `Leaving`, and `Entering` require the relevant In or Out to be unique; they never assume port zero. Pass `At(index)`, `Named(name, occurrence)`, or `Unique(name)` when a Node has several control ports.

`Edit` owns the transformation program, while `Edit::Graph` is its sole public
authoring interface. `Edit::Root()` returns the root scope and
`Edit::Node::Graph()` enters a graph-backed Node; `Edit` itself does not mirror
the graph-local operations. A graph scope is a cheap value. Mutating operations
return another value, so a chain beginning with the temporary returned by
`Root()` can be retained safely. Every scope and symbol remains valid only while
its Edit exists. A parent graph may connect only the child's public ports;
internal ports from different scopes cannot be connected. `AddGraph(name,
priority)` creates a real graph-backed child, and the nested scope defines its
public interface and body in the same transaction. The root and every nested
scope are validated together and restored in child-before-parent order.

`Edit::Node`, `Edit::Port`, `Edit::Link`, and `Edit::Path` are authoring symbols,
not graph snapshot views. Symbols belong to the Edit and graph scope that
created them. A submitted Patch or Plan retains the symbolic identity of its
Edit, so saved Nodes and Ports remain usable for installation operations after
the local Edit leaves scope. Each definition carries an opaque binding token;
queued replacement and rollback therefore cannot alias equal numeric handles
from different Edits. `Require(snapshotNode)` copies a unique structural requirement:
name when present, Prototype, graph/function kind, and exact port layout. It
does not copy the native child index. If two Nodes remain indistinguishable by
those facts, resolution reports ambiguity instead of choosing one by array
position. `Require(snapshotLink)` applies the same rule to both endpoint Nodes
and also retains the endpoint ports and delay. These requirements can resolve
again in another world and fail explicitly if their structure drifts.
`Use(snapshotNode)` and `Use(snapshotLink)` retain exact ObjectRefs and are valid
only for an exact Patch. A Plan rejects those identities and every non-null
ObjectRef in its Edit or Blocks.

`Add(block)` copies the Block configuration and pinned provider generation. Later changes to the source Block do not affect the Edit. Frame policy is not part of graph authoring.

During installation, every added Block completes `CREATE`, `ATTACH`, and its Setting stages before graph parameter relations are installed. Its one final `EDITED` callback sees those relations; only then does the Patch add control Flow. Existing Blocks whose values or parameter relations change likewise receive one `EDITED` after installation and one after successful restoration. A Patch containing only control Flow does not send block-level `EDITED` callbacks.

Common transformations are:

- `Flow` / `FlowCycle` for Behavior Links;
- `Bind` / `Share` / `Push` for parameter relations;
- `Tap` / `Before` / `After` for callbacks;
- `Splice` for routing an existing Link through a Block;
- `Redirect` for temporarily changing a Link destination;
- `Reconnect` / `ReconnectCycle` for moving both endpoints of one existing
  Link without recreating it;
- `Next` / `Previous` and `Leaving` / `Entering` / `To` for topology resolved in each world;
- `Each` for applying one operation to every Node matching a Pattern;
- `AppendIn/Out/Pin/Pout` for dynamic interfaces;
- `AppendLocal` for the graph root or a Block added by the same Edit. A Local
  belongs to its implementation, so an Edit cannot add one to a borrowed Node;
- `AddGraph` for a graph-backed child whose nested scope is authored in place;
- `AddOperation` for a graph-owned, lazily evaluated Parameter Operation;
- `Replace` for exchanging one idle child Node for a configured Block with the
  same public interface;
- `Remove` for taking one existing child Node and all of its incoming and
  outgoing Behavior Links out of the graph for the lifetime of the Patch.

`Replace` preserves the original Link objects, delays, Pin and Target sources,
Pout destinations, name, priority, and owner. Settings and Locals are private
state, so the replacement uses its own Block configuration rather than copying
them. Closing the Patch restores the exact original Node and all of those
relations before the replacement Block is destroyed. Replacement refuses an
active Node or a public-interface mismatch instead of adapting by position.

`Remove` is reversible graph membership, not object destruction. The Patch
keeps the exact Node and incident Link objects, disconnects the Links while
they are parked, and restores their original endpoints and delays when it
closes. This prevents an active sibling's output port from traversing a Link
that no longer belongs to the graph. Applying a removal requires the selected
Node, its control ports, and every incident Link source to be idle;
an already-active non-target sink no longer depends on that Link. Removal also
reads each incident Link's delayed-list flag and rejects a Link that CK2 still
holds in the graph's delayed list. This covers a graph deactivated without a
reset, since that operation leaves its delayed list intact. Unrelated graph
work may remain active.

`Reconnect` changes the source and destination relations of the selected native
`CKBehaviorLink`. It preserves that Link's identity, initial delay, and current
delay, and Patch close restores the exact original endpoints and source-port
traversal order. `Redirect` remains the destination-only Link overlay; use
`Reconnect` when the Link itself must move. A newly introduced same-frame cycle
requires the explicit `ReconnectCycle` form.

`Replace`, `Remove`, and `Reconnect` are structural edits. They require the
graph to have no Link overlays owned by another Patch and prevent later
Patches until they close. A Patch may still edit unrelated Links atomically,
but it cannot both reconnect and overlay the same Link. `Replace` and `Remove`
also exclude Link overlays from their own Patch, so no overlay can retain a
physical chain through a parked Node.

Bind several current-world graphs to their Edits with `On(graph, edit)`. The
Session returns one Patch for the whole feature:

```cpp
auto patch = session.Apply(
    "overclock",
    On(deactivateGraph, deactivateEdit),
    On(newBallGraph, newBallEdit),
    On(energyGraph, energyEdit));
```

`On(...)` is only the connective syntax for these calls; it does not introduce
another public graph or patch type. It snapshots the Edit at that call, so
symbols authored later on the same Edit are not part of that target or rule.

All targets are resolved and statically checked before the first graph changes.
They then commit in argument order; a later failure restores earlier targets in
reverse order. The same graph cannot appear twice at the top level. Deleting any
exact target retires the whole Patch and restores every surviving graph at the
next Behavior safe point. `Graph::Apply` and `Script::Apply` are single-graph
convenience forms of this operation.

A Plan owns several independent Script rules:

```cpp
auto plan = session.Plan(
    "game-events",
    On(Scripts::One("Event_handler"), eventEdit),
    On(Scripts::One("Gameplay_Ingame"), gameplayEdit),
    On(Scripts::One("Gameplay_Energy"), energyEdit));
```

Each rule reconciles only when its Script name changes; there is no per-frame
full graph scan. One rule may match `One` or `Each`, and its root plus nested
scopes install as one atomic Patch. `Partial` means at least one rule is
installed while another is unmatched; `Unsatisfied` means none is installed.
Definitions survive world reset and reconcile against the next world. Each rule
must name a different Script: every rule installs under the Plan's name, so a
Plan that pairs `One("A")` with `Each("A")` is refused.

An exact Patch can read or update a parameter Port named by its Edit with
`Patch::Read` and `Patch::Set`. For a Plan, first snapshot its live
instances, then use the instance that belongs to the desired rule and
Script:

```cpp
Edit levelEdit;
auto level = levelEdit.Root().Require("Load LevelXX").Graph();
const auto levelRow = level.Root().Local("AllLevel row", CKPGUID_INT);
const auto customLevel = level.AppendLocal("Custom Level", CKPGUID_BOOL);

auto submitted = session.Plan(
    "custom-level-route",
    On(Scripts::One("Levelinit_build"), levelEdit));
if (submitted) {
    Plan plan = std::move(submitted).Value();
    auto instances = plan.Instances();
    if (instances && instances->size() == 1) {
        Plan::Instance instance = std::move(instances->front());
        auto previous = instance.Read(levelRow);
        if (previous &&
            previous->State == ObservationState::Available) {
            auto changed = instance.Set(customLevel, true);
        }
    }
}
```

Capture every Node or Port needed at runtime before passing the Edit to
`On(...)`; that call snapshots the definition and its binding-handle limit.
These are revisioned Plan instance snapshots, not native parameter handles.
Patch and Plan retain the corresponding Edit's symbolic identity for their
lifetime, so saved Nodes and Ports remain usable after a local source Edit
leaves scope.
Every `Resolve`, `Read`, or `Set` revalidates the owning definition, world, and
Plan instance. A world change, replacement, disable, or rebuild makes an old
snapshot stale. Reads are non-forcing. Writes follow the selected Pin or Target
to its current stored source and preserve direct/shared relations; they do not
become part of the Patch journal, so code that changes runtime values owns its
own transaction and rollback.

Patch and Plan both expose `Enable()`, `Disable()`, `Replace(...)`, `Info()`, and
`Close()`. Disable restores native graphs but keeps the handle and owned
definition. Enable validates again before installation. Replace preserves an
unchanged prefix, restores the changed suffix in reverse order, then installs
the new suffix. If new content fails, the old complete definition is restored;
if that inverse also conflicts, `Info()` reports `Conflicted` and retains the
journal. Several requests before the next safe point collapse to the last
definition and active state.

`Info().LastStatus` is the result of the latest reconciliation pass.
`ApplyFailure` retains the first failure while applying the requested
definition, while `RestoreFailure` describes the obstruction currently
preventing restoration or rollback. These facts are independent: a rejected
replacement may restore the previous definition and remain `Active` with only
`ApplyFailure`; if that recovery is also blocked, both failures remain visible.
Branch on `Error` and `Phase`. The diagnostic message adds the Patch or Plan
name, Mod generation, and, when available, world, rule or target index, and
Script name for logging.

Close compares the Links, sources, and graph after-images still owned by an
installation. A foreign change produces `RevertConflict`; the handle remains
readable and Close can be retried after the conflict is repaired. `Closing`
also retains the handle: keep it and poll or retry at later safe points instead
of discarding it as though restoration had completed.

An Edit that sets a Pout journals every value reached through its destinations,
including chained Pouts. Close checks and restores those values independently,
so a changed destination produces `RevertConflict` without overwriting its value.
Destinations added after Apply keep their values. Two value edits in one Edit
cannot write the same parameter, including through propagation.

Patches may build on each other. While an active Patch still edits a Node,
Link, or port that an earlier Patch introduced, the earlier Patch cannot close:
Close reports a retryable `RevertConflict` until the later Patch has closed.
World reset and Mod unload close Patches newest first for the same reason.

Hook callbacks run on the game thread. Exceptions do not cross the module seam. Self-close stops later admission immediately, while graph restoration, native teardown, and callback-state release finish at a safe point without waiting for the current invocation.

Return `HookResult::Error` to stop the chain: the Hook Block leaves every Out inactive, and the callback runs again on the next activation. A callback that throws returns `HookResult::Fault`; the Loader keeps that first fault as the Hook's diagnostic, stops calling it, and the Block passes the activation through. The state a Hook or Watch callback owns is released at the end of the Behavior call that dropped its last reference, so its destructor may close other Behavior objects.

### Place a Hook Block

`Tap`, `Before`, and `After` install a Hook as part of one Edit. When the Block must exist before the Patch that links it, or outlive several such Patches, place it directly with `Session::SpawnIn(graph, hook, shape)`. It returns the Instance that owns the Hook Block:

```cpp
HookBlock shape;
shape.Outputs = 2;
shape.ActivatesOutputs = false;

auto spawned = m_Behavior.SpawnIn(script, Hook([](const HookEvent &event) {
    ChooseBranch(event.Block);
    return HookResult::Ok;
}), shape);
if (!spawned)
    return;
Instance hook = std::move(spawned).Value();
```

`HookBlock` sets the number of Ins and Outs and whether the Block activates every Out after the callback. With `ActivatesOutputs = false`, the callback activates the Outs it chooses on the Block that `HookEvent::Block` names. A callback that did not complete still passes the activation to every Out, so a faulted hook never stalls the graph. Only the placed Block is bound to the callback: a copy of it, or a Block saved and loaded again, passes every activation through.

The Block starts unlinked. Inspect the graph, find the Node whose `Object()` names the Block (`hook.Inspect(View::Live)` returns it as the snapshot root), and splice it into a Link with a Patch:

```cpp
Edit edit;
auto root = edit.Root();
root.Splice(root.Use(link), root.Use(blockNode));
auto placement = graph->Apply("my hook", edit);
```

Close the placement Patch before the Instance so the graph is restored before the Block leaves it. Closing the Instance stops the callback at once and removes the Block at a later safe point.

## 10. AngelScript

When CKAngelScript is enabled, each Script Mod accesses an owner-scoped
`BML::Behavior::Session@` through `ctx.Behavior()` (`const BML::Context &in ctx`).
`Use`, `Find`, `Describe`, `Inspect`, `Edit`, `CreateScript`, `ReadInstallations`,
and hook block creation (`CreateHook` / `InsertHookAfter` / `InsertHookBefore` /
`InsertHookBetween`) are methods on that explicit Session rather than ambient
globals. Before unload or hot reload, BML retires the Run, Watch, Patch, Plan,
Script, Hook, and callback objects created through it. The projection uses only
this C++ facade and the Session BML opens for the Script Mod, which the script
Hook Block service shares.

```angelscript
auto@ behavior = ctx.Behavior();
auto@ block = behavior.Find("My Building Block", "My Category")
    .Settings({
        BML::Behavior::SlotValue("Mode", BML::Behavior::Value(2))
    })
    .Pins({
        BML::Behavior::SlotValue("Strength", BML::Behavior::Value(12.0f))
    });

auto@ instance = block.Spawn(BML::Behavior::Signals(16).Pouts());
auto@ layout = instance.Layout();
auto@ strength = layout.Find(
    BML::Behavior::SlotKind::Pin, BML::Behavior::Unique("Strength"));
instance.Set(strength, BML::Behavior::Value(18.0f));
instance.Pulse(BML::Behavior::Unique("Run"));

auto@ frames = instance.TakeFrames();
float result = 0.0f;
if (!frames.Empty)
    frames[0].Read(BML::Behavior::Unique("Result"), result);
```

The graph path uses the same `Graph → Edit → Patch / Plan` vocabulary, including
nested graphs, `NodePattern`/`Each`, Add/Replace/Remove, Flow, parameter
relations, Parameter Operations, Hooks, and Watches. AngelScript handles are
reference objects; call `Clone()` when deriving two independent Block
configurations. A Script Patch currently targets one Graph and a Script Plan
contains one Script rule; use the Native C++ facade when one handle must compose
multiple Graphs or multiple Script rules atomically. Captured CK objects are
returned as `ObjectRef`; call `Borrow()` only for immediate use and expect it to
return null after the object or world becomes stale. A failed `Close()` on a
Watch, Patch, Plan, or Script raises a script exception. So does a call on a
stale handle or without a Session, such as Graph `Apply` or `Inspect`, Patch or
Plan `Enable` and `Disable`, or Script activity; none of them returns null or
false silently. CKAngelScript's raw
Behavior/Param API remains available for low-level CK2 work, but it does not
provide BML owner retirement, Patch journals, or cross-world Plan semantics.

## 11. Named retail BBs

`BML/Behavior/Blocks.hpp` collects header-only adapters for known retail BBs, including Object Load, Physicalize, Physics Force, Physics Impulse, Physics Wake Up, Send Message, and 2D Text. Each header contains only that BB's Prototype, Options, and slot knowledge:

```cpp
#include <BML/Behavior/Blocks/Text2D.hpp>

Blocks::Text2D::Options options;
options.Text = "score";
options.FontIndex = 2;

auto made = Blocks::Text2D::Make(m_Behavior, options);
if (made) {
    auto text = std::move(made).Value().SpawnIn(graph);
}
```

These adapters return ordinary Blocks and do not bypass lifecycle, execution, or teardown. New Native Mod code should not use the removed ExecuteBB authoring interface.

## 12. Lifetime, errors, and performance

| Event | Session | Run | Script | Watch / Patch | Plan |
| --- | --- | --- | --- | --- | --- |
| Explicit release | `Reset()` releases this value's lease; the last lease closes the native Session | `Close()` stops admission; teardown finishes at a safe point | `Close()` closes its initial graph, deactivates, leaves its owner, then destroys at a safe point | `Close()` remains readable during closure or conflict | `Close()` remains readable while rules retire |
| World reset | Survives | Closes | Closes with the old world | Closes with the old graph | Survives and reconciles in the next world |
| Mod unload/reload | Owner generation retires | Closes before module unload | Leaves its owner and closes before module unload | Callback and graph state retire first | Retires before callback code unloads |

Every Behavior operation, Close included, requires the game thread. A call from any other thread returns `BML_ERROR_WRONG_THREAD` and changes nothing, so destroy facade values on the game thread too: a destructor that runs elsewhere cannot close what it owns, and the Loader reclaims it only when the Mod retires. Every `Result<T>` carries both a stable error category and `Status`; branch on the error and phase, not on message text.

A graph, Node, or owner `ObjectRef` that is stale, or names the wrong kind of object, returns `BML_ERROR_OBJECT_INVALID`. So does a stale Target or object value inside a Block, a value write, or an edit program, and its `Status` names the field as `TargetInvalid` or `SourceInvalid`. An object Target with no reference at all makes the Block malformed and returns `BML_ERROR_INVALID_PARAMETER`. A null or stale Session, Run, Watch, Patch, Plan, or Script handle returns `BML_ERROR_INVALID_HANDLE`. Repeating `CloseSession`, `CloseRun`, or `CloseWatch` on a non-null retired handle is safe. On failure the C interface clears handle, count, and fixed-record output fields, preserving caller-supplied `StructSize`. A buffer-too-small result still reports the required counts and bytes.

Reuse Blocks, Frames, and graph snapshots on hot paths. Blocks share compiled C descriptors, `TakeFrames(Frames&)` avoids allocation when capacity is sufficient, and Node, Port, Link, ParameterOperation, LinkRange, and Frame values are views rather than copied records. Both LinkRange directions use snapshot-owned indices. Plans reconcile only Script names reported as changed; disabled definitions and unchanged Replace prefixes do not rebuild native graphs.

A healthy Patch or Plan `Info()` reads its state without copying the retained
apply/restore failure pair. Detailed failures are read only after
`LastStatus` reports a failed reconciliation. A settled Plan performs no
Script scan, Edit resolution, native installation, or allocation on unchanged
frames.

The public interface exposes native Parameter Operations but does not add a second expression language over them. `bml.behavior.v2 2.1` does not include third-party parameter-format registration, active Node replacement, or an exact DataChanged observer. Unsupported capabilities and Virtools parameter types fail explicitly; unknown values are never guessed to be arbitrary bytes.
