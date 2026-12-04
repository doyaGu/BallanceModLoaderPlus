# Script mod lifecycle and reload

This page defines mod metadata, callbacks, hot reload, diagnostics, and the
lifetime of script-owned resources.

## Metadata and dependencies

`bml.mod` marks the one main class BML+ creates:

```angelscript
[bml.mod id="example.core" name="Example Core" version="1.2.0"
         author="You" description="Example" bml="0.4.0"]
class ExampleCore {
}
```

`id`, `name`, and `version` are required. `author`, `description`, and `bml`
are optional. The `bml` value is the minimum BML+ version, not the script's
version. Unknown `bml.*` metadata is an error.

Use a stable owner-prefixed id such as `author.example.mod`. Changing it makes
a different mod and breaks dependencies and service ownership associated with
the previous id.

Declare load-order dependencies with metadata:

```angelscript
[bml.require id="other.mod" version="1.0.0"]
[bml.optional id="debug.helper" version="0.1.0"]
[bml.mod id="example.dep" name="Example With Deps" version="1.0.0"]
class ExampleWithDeps {
}
```

`bml.require` blocks loading when the dependency is missing or too old.
`bml.optional` records a dependency that can be queried through `ModRef` but
does not block loading. These declarations belong to the BML+ dependency graph;
CKAngelScript runtime scripts use their own `[script.depends]` metadata.

## Callbacks

BML+ recognizes these entry-class lifecycle callbacks:

```angelscript
void OnLoad(const BML::Context &in ctx);
void OnUnload(const BML::Context &in ctx);
void OnProcess(const BML::Context &in ctx);
void OnRender(const BML::Context &in ctx, const BML::RenderEvent &in event);
```

Subscribe to gameplay, engine, config, and command events inside `OnLoad` via `ctx.Events()`:

```angelscript
ctx.Events().OnStartLevel(BML::EventCallback(this.HandleStartLevel));
ctx.Events().OnPhysicalize(BML::PhysicalizeEventCallback(this.HandlePhysicalize));
ctx.Events().OnConfigChanged(BML::ConfigEventCallback(this.HandleConfig));
ctx.Events().OnAnyGameEvent(BML::AnyGameEventCallback(this.HandleAnyGameEvent));
```

| Callback / Subscription | Use |
| --- | --- |
| `OnLoad` | Create config, commands, timers, DataShare requests, event subscriptions, hooks, and registered content. A failure fails the script mod load. |
| `OnUnload` | Undo script-authored world changes and clear local state. BML+ also removes script-owned registrations. |
| `OnProcess` | Per-tick logic, input handling, and state updates (outside any ImGui frame). |
| `OnGUI` / `ctx.Events().OnGUI` | Immediate-mode `BML::Bui` and `ImGui` drawing (entry-class `OnGUI(ctx)` or `OnGUI(ctx, frame)` auto-subscribes). |
| `OnRender` | Observe the engine post-render callback. Do not draw BML/ImGui UI here. |
| `ctx.Events().On*` / `OnAnyGameEvent` | Handle level, reset, pause, finish, ball, and navigation events. |
| `ctx.Events().OnCheatEnabled` | Observe cheat-state changes. |
| `ctx.Events().OnLoadObject` / `OnLoadScript` | Observe object and behavior-script loading. |
| `ctx.Events().OnCommand` / `OnPreCommand` / `OnPostCommand` | Observe pre/post command execution. |
| `ctx.Events().OnConfigChanged` | React to a changed category and key. Same-key re-entry is suppressed. |
| `ctx.Events().OnPhysicalize` / `OnUnphysicalize` | Observe physics operations. |

Event objects copy scalar, string, and list data. Their `Borrow*` methods resolve
non-owning CK handles that may become null or stale after the callback. Store a
CK id or CKAngelScript reference for delayed work, then resolve the raw object
near the operation.

## Process and Render timing

In late `PostProcess`, after the engine’s normal manager/physics work, BML
reaches the Behavior safe point, runs normal Mod/service processing (including
`OnProcess`, timers, IMC, and DataShare watches) outside any ImGui frame, then
opens one ImGui frame, processes queued platform input, draws built-in UI,
dispatches `OnGUI` listeners, finalizes ImGui draw data, and publishes the
input-capture snapshot. All of this is **inside** `CKContext::Process`;
`OnProcess` and `OnGUI` do not run after that function returns. Physics uses
the engine’s default schedule.

Render is scheduled separately. `OnRender` follows the engine’s post-render
notification and is not an ImGui drawing scope. Multiple Process calls without
Render still produce multiple `OnProcess` calls. A pending one-shot skip
(`ctx.Scene().SkipNextRender()`) is consumed by the next Render using
`CK_RENDER_SKIPALL`, irrespective of how many Process calls intervene. Do not
infer that every Process has a corresponding drawn frame.

## Hot reload

Hot reload replaces a mod that BML+ discovered at startup. It does not add a
new mod or rebuild the dependency graph.

```text
script reload all
script reload <id>
script reload <id> --dry-run
script reload <id> --dry-run --check-state
script watch on
script watch off
script diag <id>
script logs error
```

Directory and single-file mods are watched automatically. Zip packages use
manual reload. A compile or metadata failure keeps the previous runtime active
when possible.

`--dry-run` checks compilation, metadata, compatibility, and required state
hook declarations without calling lifecycle or state hooks. Adding
`--check-state` also inspects every declared `SaveState`, `MigrateState`, and
`RestoreState` on the active and candidate entry classes. A signature mismatch
or an overload fails the check. Candidate global initialization, entry-object
construction and state transfer occur only during a real reload. Preparation and
discard of a private candidate run with automatic and CKAngelScript-triggered
garbage collection suspended for that VM. The host restores the previous GC
setting on exit, including a failed compile or a rejected library batch. Pending
destructors run during normal collection. A CKAngelScript 2.39.0 plugin without
this capability can load scripts at startup. Reload and dry-run report
`CKAS_UNSUPPORTED` before compiling a candidate.

Reload has these limits:

- A new entry, changed mod id, or changed dependency graph requires restart.
- Reload does not cascade to dependent mods.
- A candidate that no longer satisfies a loaded dependent is rejected.
- Old timers, commands, DataShare requests, hooks, and callback handles become
  invalid when replacement succeeds.
- CKAngelScript `Async::*` tasks are not BML-owned resources. They may retain an
  old physical module after reload; use BML+ timers for mod-owned delayed work.
- BML+ can restore resources it owns, but cannot undo arbitrary CKAS or raw
  CK/Vx changes made to the game world.

Use `ctx.IsReloading` and `ctx.ReloadPhase` only when cleanup or recovery must
distinguish reload from ordinary shutdown. Normal startup and shutdown use
`BML::RELOAD_NONE`.

## Preserve primitive state

Script fields are not copied automatically. Use state hooks for primitive and
string data:

```angelscript
int counter = 0;
string mode = "idle";

void SaveState(BML::StateBag@ state) {
  state.SetInt("counter", counter);
  state.SetString("mode", mode);
}

void MigrateState(const string &in fromVersion, BML::StateBag@ state) {
  if (!BML::MeetsModVersion(fromVersion, "2.0.0") && state.Has("oldMode")) {
    state.SetString("mode", state.GetString("oldMode", "idle"));
    state.Remove("oldMode");
  }
}

void RestoreState(BML::StateBag@ state) {
  counter = state.GetInt("counter", counter);
  mode = state.GetString("mode", mode);
}
```

BML+ passes the raw SemVer string from `[bml.mod version="..."]` (including any
`-prerelease` or `+build` metadata) as `fromVersion`, so avoid raw string
equality or lexical comparisons. Use `BML::IsValidModVersion(version)` to
validate SemVer 2.0.0 syntax, `BML::MeetsModVersion(version, minimum)` to check
whether a floor is satisfied, or `BML::CompareModVersion(left, right, order)`
to compare precedence (returns `false` and resets `order` to `0` if either input
is invalid; otherwise returns `true` and writes `-1`, `0`, or `1` to `order`).

BML+ verifies that the old runtime can restore its saved state and that the
candidate can migrate or restore before calling `SaveState`. Candidate order is
`MigrateState`, `RestoreState`, then `OnLoad`. Rollback restores a clone of the
original bag before calling the old runtime's rollback `OnLoad`.

`StateBag` stores only `bool`, `int`, `float`, and `string`. Do not store script
objects, callbacks, ModRef, CK handles, timers, commands, or DataShare requests.
A reload bag is enabled only during the state hook. Recreate owned resources in
`OnLoad` after state restoration.

Keep state hooks focused on copying values. This is a state-migration rule, not
an API allowlist: BML+ does not block other APIs in these callbacks. Any host or
game-world side effect happens immediately and cannot be rolled back after a
failed reload.

## Diagnostics

Diagnostics identify the failing phase:

```text
phase=compile message=...
phase=callback message=...
```

Inspect them from the BML+ Mod menu, `ModRef.Diagnostic`,
`script diag <id>`, `script logs error`, and `ModLoader/ModLoader.log`.

Debug in this order:

1. Fix `ckas-host`, `compile`, and `metadata` errors first.
2. Check the exact callback named by a callback diagnostic.
3. Log ids, names, and status codes rather than raw handle addresses.
4. When a borrowed handle is null, log its durable id/name or the CKAS
   reference error.
5. Reproduce with a minimal package before restoring unrelated features.

All game/engine event callbacks are registered explicitly with `ctx.Events()`
(such as `OnStartLevel` through `OnPostLifeUp`, `OnPreCommand`,
`OnPostCommand`, `OnPhysicalize`, etc.) using delegates whose first
parameter is `const BML::Context &in ctx`. Entry-class legacy methods such as
`OnGameEvent` or `OnStartLevel` are rejected during load. Existing Process/Render
dispatch order is unchanged.

## Lifetime rules

- BML+ fixed callbacks and registered callbacks use no-suspend execution.
- Command invocation, request and completion values expire at callback return.
  Borrowed CK objects/managers remain engine-owned; keep an ObjectRef for identity.
- CKAngelScript `ObjectRef@`-derived handles are preferred for long-lived CK
  identity; the raw pointer resolved from them is still short-lived.
- Config/Input/Timer/Command views and property/control Refs belong to one
  physical runtime bind. Retirement is permanent, including across rollback.
- KeyboardState and TimerEvent captures remain readable after retirement; they
  do not authorize new host work.
- Timer, Command, DataShare request, callback, and Hook Block resources are
  removed on unload and successful replacement.
- CKAngelScript async tasks are outside BML+ resource ownership; do not rely on
  hot reload to cancel them.
- A hot reload does not undo script-authored game-world side effects.

## Release checklist

- The package contains exactly one `*.mod.as` entry.
- The main class has one `[bml.mod]` with a stable id, name, and version.
- Dependencies that affect load order are declared as metadata.
- Long-lived CK identity uses refs or ids, not borrowed raw handles.
- Draw UI in `OnGUI` or the active Mod Menu page draw callback. Keep per-frame work bounded.
- The exact zip or single-file artifact was tested with the target BML+ and
  CKAngelScript release.

Next: [BML services](services.md).
