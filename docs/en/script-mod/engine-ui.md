# Engine access and UI

BML+ script mods run in CKAngelScript. Use the owner of each operation instead
of building overlapping wrappers:

- BML+ owns mod identity, load order, callbacks, config, commands, resources,
  loader UI, built-in services, DataShare, and `BML::Behavior` authoring.
- CKAngelScript owns scene APIs, raw `Behavior`/`BB`/`Param` handles, runtime
  scripts, components, messages, async work, and registered CK/Vx bindings.
- A native plugin owns unsafe hooks, native memory, performance-critical loops,
  and plugin-specific CKAngelScript extensions.

## Choose the CKAngelScript surface

| Goal | Surface |
| --- | --- |
| Find or change scene objects, data arrays, materials, meshes, textures, cameras, or scene membership | CKAS `Scene` and CK/Vx APIs, coordinated by a BML+ script mod when mod services are also needed |
| Add logic to one behavior instance | `AngelScript Component` |
| Discover, execute, or reversibly edit Behavior graphs | BML `BML::Behavior` (`Inspect`, `Edit`, `Patch`, `Plan`) |
| Low-level CK2 Behavior/Param handles | CKAS `Behavior`, `BB`, and `Param` |
| Communicate among CKAS runtime scripts or components | CKAS `Message`; use `Async` only from an execution context that permits suspension |
| Add BML+ config, commands, resources, lifecycle, or loader UI | BML+ script mod APIs |
| Patch engine internals or expose a native service | Native plugin with a guarded CKAS extension if scripts need it |

BML+ callbacks receive `BML::Context`, not `ScriptContext` or
`CKBehaviorContext`. Use `ctx.Engine().BorrowContext(ck)` (or `BML::Engine::BorrowContext(ctx, ck)`) only with APIs that accept a
`CKContext@`. Do not fake one context as another.

Raw `NativePointer`, `NativeBuffer`, DynCall/DynLoad/DynCallback, and writable
native memory are escape hatches for proven native integration work. They are
not a normal replacement for a missing plugin API. FFI availability depends on
the matching CKAngelScript build; the default BML build does not enable DynCall.

## CK objects and durable identity

Start with CKAngelScript `Scene`, `Behavior`, `BB`, and `Param`. BML+
Scene lookup and `ctx.Engine()` provide checked object references and manager access,
but those handles are non-owning.

Prefer CKAS references for identity that crosses callbacks:

```angelscript
Entity3DRef@ ball;

void OnLoad(const BML::Context &in ctx) {
  CKContext@ ck;
  if (ctx.Engine().BorrowContext(ck) != BML::ERROR_OK) return;
  @ball = Scene::FindEntity3D(ck, "Ball");
}

void OnProcess(const BML::Context &in ctx) {
  CKContext@ ck;
  if (ctx.Engine().BorrowContext(ck) != BML::ERROR_OK) return;
  if (ck is null || ball is null || !ball.valid)
    return;

  CK3dEntity@ entity = cast<CK3dEntity>(ck.GetObject(ball.id));
  if (entity !is null)
    entity.Translate(VxVector(0.0f, 0.0f, 0.1f));
}
```

This excerpt assumes a scene object named `Ball`; substitute a known object
name or capture the reference when that scene is loaded. `Entity3DRef` exposes
checked identity, not an `Entity3D()` raw-pointer method. After checking `valid`,
resolve its `id` through the current CKContext and cast the borrowed result.

Resolve raw CK handles close to the operation. Revalidate after deletion, level
changes, and CK reset. `ctx.Engine().IsValid(object)` checks the handle address against
the current CK object table without first dereferencing the candidate; call it
before passing a stored raw handle to the other `ctx.Engine()` helpers.

`ctx.Engine()` (`BML::Engine::View@`) contains small context-bound helpers, not a second complete Virtools API:

```angelscript
void OnLoad(const BML::Context &in ctx) {
  BML::ObjectRef reference;
  CKObject@ object;
  if (ctx.Scene().FindObject("Some_Array", CKCID_DATAARRAY, reference) != BML::ERROR_OK ||
      ctx.Engine().BorrowObject(reference, CKCID_DATAARRAY, object) != BML::ERROR_OK) return;
  CKDataArray@ data = cast<CKDataArray>(object);
  int column = ctx.Engine().FindColumn(data, "Name");
  string value = ctx.Engine().GetString(data, 0, column, "");

  BML::ObjectLoadOptions options;
  options.File = "3D Entities/Example.nmo";
  BML::ObjectLoadResult@ loaded = ctx.Engine().LoadObject(options);
  CKObject@ main = loaded is null ? null : loaded.BorrowMainObject();
}
```

## Content registration

`ctx.Gameplay().RegisterBallType`, `RegisterFloorType`, `RegisterModulBall`,
`RegisterModulConvex`, `RegisterTrafo` and `RegisterModul` expose common
Ballance content registration. Call them from `OnLoad`; late registration
returns `ERROR_ACCESS_DENIED`.

```angelscript
void OnLoad(const BML::Context &in ctx) {
  BML::Gameplay::BallTypeDefinition ball;
  ball.BallId = "example.ball";
  ball.BallName = "Example Ball";
  ball.BallFile = "Resources/example_ball.nmo";
  ball.ObjectName = "Example_Ball";
  ball.Friction = 0.4f;
  ball.Elasticity = 0.2f;
  ball.Mass = 1.0f;
  ball.Radius = 2.0f;
  if (ctx.Gameplay().RegisterBallType(ball) != BML::ERROR_OK)
    ctx.Log().Warn("failed to register ball type");
}
```

Definitions are value objects. Keep asset paths mod-relative.

## Behavior authoring

`ctx.Behavior()` (`BML::Behavior::Session@`) is the Script Mod projection of the
same Behavior authoring model used by Native Mods. Obtain it explicitly from
`ctx`: `Use`, `Find`, `Describe`, `Inspect`, `Edit`, `CreateScript`, and hook
block creation bind to that Script Mod and retire before unload or hot reload.
A Script Patch currently targets one Graph and a Script Plan contains one
Script rule. Use the Native C++ facade when one handle must compose multiple
Graphs or multiple Script rules atomically.

CKAngelScript `Behavior`/`BB`/`Param` remains available for low-level CK2 work.
It does not provide BML owner retirement, Patch journals, or cross-world Plan
semantics. See [Behavior authoring](../behavior-authoring.md) section 10.

## Hook Block

Hook Block inserts a callback at a known point in an existing Virtools behavior
graph. `ctx.Behavior().InsertHookAfter` / `InsertHookBefore` / `InsertHookBetween`
place the block through the Script Mod's Behavior Session and splice it into one
Link with a Patch, so removing the hook or unloading the Mod restores the
original Link. Prefer `BML::Behavior` Hook / Before / After when the change
belongs to a larger Patch or must follow a Script into later worlds through a
Plan. CKAngelScript should find the owner script and Building Blocks.

```angelscript
BML::HookBlockRef@ hook;

int OnBallHook(const BML::Context &in ctx,
               const BML::HookBlockEvent &in event) {
  ctx.Log().Info("Hooked " + event.BlockName);
  return CKBR_OK;
}

void OnLoad(const BML::Context &in ctx) {
  BML::ObjectRef ownerRef;
  CKObject@ ownerObject;
  if (ctx.Scene().FindObject("Gameplay_Ingame", CKCID_BEHAVIOR, ownerRef) != BML::ERROR_OK ||
      ctx.Engine().BorrowObject(ownerRef, CKCID_BEHAVIOR, ownerObject) != BML::ERROR_OK)
    return;
  CKBehavior@ owner = cast<CKBehavior>(ownerObject);
  if (owner is null)
    return;

  CKBehavior@ source = null;
  for (int i = 0; i < owner.GetSubBehaviorCount(); ++i) {
    CKBehavior@ candidate = owner.GetSubBehavior(i);
    if (candidate !is null && ctx.Engine().GetName(candidate) == "Some_Behavior") {
      @source = candidate;
      break;
    }
  }
  if (source is null)
    return;

  @hook = ctx.Behavior().InsertHookAfter(owner, source, BML::HookBlockCallback(OnBallHook), "example hook");
}
```

The example searches direct children with existing CKBehavior methods; replace
`Some_Behavior` with a verified node name. It does not rely on an implicit
`FindSubBehaviorByName` helper. For nested or ambiguous graphs, use the existing
Behavior inspection/selectors to choose the exact node.

`ctx.Behavior().CreateHook` creates an unattached block.
`ctx.Behavior().InsertHookAfter`, `InsertHookBefore`, and `InsertHookBetween`
cover common one-input, one-output patches. If several links match, find a more
specific source or target before insertion.

By default the block activates all outputs after the callback. Set
`AutoActivateOutputs` to `false` when the callback selects a branch through
`event.ActivateOutput(index)`. A disabled hook skips the callback and still
follows `AutoActivateOutputs`. A callback that raises a script error faults
the Mod, and its block then passes every activation to all of its outputs, so
the game graph never stalls on it.

BML+ removes installed hooks at unload. Store `HookBlockRef@` only when the mod
needs to disable or uninstall a hook earlier. Do not store borrowed behavior
handles from a Hook Block event.

## Physics and text helpers

`ctx.Physics()` (`BML::Physics::View@`) wraps BML+'s runtime physics actions.
Calls return `false` when no level is loaded or the target is null. It does not
expose private PhysicsRT manager types.

```angelscript
void MakeBallPhysical(const BML::Context &in ctx, CK3dEntity@ target) {
  BML::PhysicalizeDefinition def;
  def.Fixed = false;
  def.Friction = 0.4f;
  def.Elasticity = 0.2f;
  def.Mass = 1.0f;
  def.CollisionGroup = "Ball";
  def.EnableCollision = true;

  if (!ctx.Physics().PhysicalizeBall(
          target, def, VxVector(0.0f, 0.0f, 0.0f), 2.0f))
    ctx.Log().Warn("physicalize failed");
}
```

`ctx.Text()` (`BML::Text::View@`) creates a `2D Text` behavior under an owner
script and returns a borrowed behavior handle. Keep `Text2DDefinition`
value-only and pass required materials explicitly.

## BML Bui

Use `ctx.HUD()` for messages, HUD mode/overrides, and published input-capture
queries (`ReadInputCapture()`), `ctx.Menu()` for built-in menu open/close and
Mod details pages, `ctx.Scene()` for `SkipNextRender()` and
`SetWidescreenAdjustment(...)`, and `frame.Bui()` (`BML::Bui::View@`) for
Ballance-styled immediate drawing controls inside
`OnGUI(const BML::Context &in ctx, BML::UiFrame &inout frame)`,
`ctx.Events().OnGUI(...)`, or a Mod Menu page draw callback
(`Draw(BML::MenuPageFrame &inout frame)`). Pure formatting and layout helpers
such as `BML::Bui::KeyChordToString` and `ImGui::GetKeyName` remain callable
outside draw callbacks.

```angelscript
bool enabled = true;
int count = 3;
string search = "";
ImVec4 accent = ImVec4(0.38f, 0.69f, 0.94f, 1.0f);

void OnGUI(const BML::Context &in ctx, BML::UiFrame &inout frame) {
  BML::Bui::View@ bui = frame.Bui();
  bui.Title("Example Script");
  bui.WrappedText("BML controls", 360.0f);
  if (bui.MainButton("Click"))
    ctx.Log().Info("clicked");
  bui.YesNoButton("Enabled", enabled);
  bui.InputIntButton("Count", count);
  bui.ColorButton("Accent", accent);
  bui.SearchBar(search);
}
```

Calls made on a retained `BML::Bui::View@` outside its active UI draw callback
(`OnGUI` or Mod Menu page `Draw`) return defaults or draw nothing. This guard
prevents host corruption; it does not make the call correct.

## Advanced ImGui

Use `ImGui` for custom windows, tables, trees, images, and frame-local draw-list
work. Call it only from `OnGUI` or a Mod Menu page draw callback (never from
`OnProcess` or `OnRender`). Handles such as `ImDrawList@`, `ImGuiIO@`, and
`ImGuiStyle@` are valid only for the current callback.

```angelscript
string filter = "";

void OnGUI(const BML::Context &in ctx) {
  if (ImGui::Begin("Advanced ImGui")) {
    ImGui::TextUnformatted("Custom script UI");
    ImGui::InputText("Filter", filter, 128);
  }
  ImGui::End();
}
```

Use BML+ timers for delayed work from a BML+ mod. BML+ callbacks are
no-suspend, so they cannot await CKAngelScript async work.

Next: [Communication](communication.md).
