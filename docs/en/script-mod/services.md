# Services for script Mods

Use the explicit `BML::Context` supplied to callbacks. `ctx.Config()`,
`ctx.Input()`, `ctx.Timers()`, `ctx.Commands()`, `ctx.Events()`, `ctx.HUD()`,
`ctx.Menu()`, `ctx.Scene()`, `ctx.Gameplay()`, `ctx.Time()`, `ctx.Speedrun()`,
`ctx.Mods()`, `ctx.Resources()`, and `ctx.DataShare()` return views of the same
Loader capabilities used by native Mods. A view remains valid throughout its
physical script runtime, including after `OnLoad` updates diagnostic generation
counters. Unload or replacement retires it permanently. A rollback binds a new
runtime; it does not reactivate views stored by the old runtime.

Script operations that can fail return `int`: compare with `BML::ERROR_OK`.
Outputs are usable only on success. Ref outputs are null on failure. Predicates,
fallback getters, UI interaction booleans and the existing Behavior, IMC and
DataShare contracts retain their documented meanings. An ordinary service error
does not disable the Mod. An uncaught callback exception still follows the
Loader's existing failure policy.

This interface intentionally breaks the old authoring API. There are no old
aliases, overloads or registration adapters. See [migration](migration.md).

## Configuration

```angelscript
BML::ConfigBool@ enabled;

void Setup(const BML::Context &in ctx) {
    @enabled = ctx.Config().Bool("General", "Enabled", true, "Enable this feature");
    if (enabled is null || !enabled.IsValid()) {
        ctx.Log().Error("Config property unavailable");
        return;
    }
    bool active = enabled.Get();
}
```

`ConfigValue` owns its payload and has a `Type` property. `ReadString`,
`ReadBoolean`, `ReadInteger`, `ReadFloat` and `ReadKey` require an exact type;
NONE or a different type returns `ERROR_TYPE_MISMATCH`. An ordinary integer
constructs INTEGER. Use `CKKEYBOARD` to construct a key value. `Get*(fallback)`
on a property provides an explicit fallback instead of strict reading.

`FindProperty` never creates a property. `Read(ConfigPropertyInfo &out)` returns
an owned snapshot. `Set`, `SetDefault`, `SetComment`, `SetEditor` and `SetChoices`
return status codes. Definition strings and choices are copied when accepted;
editing a read snapshot does not edit the host. `Choices` defaults to an empty
array; assigning null also means no choices.

A repeated declaration of an already-declared incompatible type fails. The
first typed declaration may replace a differently typed loaded value. Likewise,
`SetDefault` preserves a same-type current value, but an untyped declaration can
replace a differently typed current value, including with NONE. To inspect and
preserve an old value before deciding how to migrate, first declare with the
NONE default, then inspect `Read` and its strict value readers. Do not assume a
typed declaration or `SetDefault` is unconditionally non-destructive.

## Input

```angelscript
void Poll(const BML::Context &in ctx) {
    if (ctx.Input().IsKeyPressed(BML::Key::F9)) {
        ctx.Log().Info("F9 pressed");
    }
}
```

Use `ctx.Input().IsKeyDown/Up/Pressed/Toggled(BML::Key::...)` for direct key
checks, or `ReadKeyboard`, `ReadMouse` and `ReadJoystick` for full snapshots. Pass
`uint(BML::INPUT_RAW)` to read beneath blocking. Neither form processes the
engine or consumes its event queue. An absent device is a successful snapshot
with `Attached == false`; an absent input manager is `ERROR_UNAVAILABLE`.

`KeyboardState@` owns an immutable shared snapshot of all keys and events.
Holding it across frames or runtime retirement keeps reading that capture. New
reads share the Input module's cache; subsequent changes use copy-on-write.
`ReadKey` rejects an index outside 256 keys with `ERROR_INVALID_PARAMETER`;
`ReadEvent` rejects a missing event with `ERROR_NOT_FOUND`. The convenience
predicates use `IsKeyUp == true` and the other four predicates false out of range.
Native C/C++ keyboard spans still expire at the outer host invocation boundary.

```angelscript
BML::InputBlockHandle@ keyboardBlock;
int code = ctx.Input().AcquireBlock(uint(BML::INPUT_BLOCK_KEYBOARD), keyboardBlock);
if (code == BML::ERROR_OK) {
    // Release when the UI no longer needs the block.
    code = keyboardBlock.Release();
}
```

Dropping a script handle does not release its block. Explicit `Release` or runtime
retirement does. Each runtime releases only its own requests; nested blocks and
other owners remain intact. Pause, cursor visibility/shape and keyboard
repetition retain their shared-state semantics: callers must restore them.

## Timers

```angelscript
BML::TimerHandle@ timer;
void SetupTimer(const BML::Context &in ctx) {
    int code = ctx.Timers().EveryTicks(
        1, BML::TimerLoopCallback(OnTick), timer, "heartbeat");
    if (code != BML::ERROR_OK) ctx.Log().Error("Timer registration failed: " + code);
}
bool OnTick(const BML::Context &in ctx, const BML::TimerEvent &in event) {
    BML::TimerInfo info;
    if (event.Read(info) != BML::ERROR_OK) return false;
    return info.CompletedIterations < 10;
}
```

`After`, `Every`, `AfterTicks`, `EveryTicks` and `Register(TimerDefinition, ...)`
supply type, time base, delay, repeat count, priority and start-paused state. Timeout helpers
use void callbacks (`TimerAction` / `TimerCallback`); interval helpers use bool callbacks (`TimerLoopAction` / `TimerLoopCallback`). Zero delay is accepted
and executes in a later timer pump, never during registration. Milliseconds are
finite, nonnegative doubles; ticks and notification counters retain 64 bits.
DEBOUNCE/THROTTLE remain unimplemented by the existing scheduler.

`TimerEvent.Read` reads a captured value, including after its owner retires.
`TimerHandle.Read`, `Pause` and `Resume` require a live owning runtime. `Cancel`
stops new dispatch; an already-entered callback may finish. Returning true from
that callback cannot restart a cancelled timer. Dropping a script `TimerHandle` does
not cancel; native C++ `BML::Timer::Handle` values are copyable `ModSlot`-managed handles (pair with `BML::Scoped<Handle>` for RAII cancellation).

## Commands

```angelscript
BML::CommandHandle@ command;
void SetupCommand(const BML::Context &in ctx) {
    BML::CommandDefinition definition;
    definition.Name = "example";
    int code = ctx.Commands().Register(
        definition, BML::CommandHandler(Execute), command);
    if (code != BML::ERROR_OK) ctx.Log().Error("Command registration failed: " + code);
}
int Execute(const BML::CommandCall &in call) {
    string argument;
    if (call.ArgumentCount != 0) call.ReadArgument(0, argument);
    return call.Write("input: " + call.Input) == BML::ERROR_OK ? 0 : 1;
}
```

The execute callback returns a nonnegative command status (`CommandHandler`) or
`void` (`CommandAction`); a negative return becomes command failure.
`Commands.Execute(line, status &out)` separately returns an API status. `HasInput` distinguishes no pipe from an empty pipe.
`Name` is canonical; `InvokedAs` is the typed name or alias. `ReadArgument`
uses zero-based arguments after the command name. `call.BorrowContext(ctx)` borrows the owning `BML::Context` when needed.

The optional complete delegate is
`int Complete(const BML::Context &in, const BML::CommandCompletionRequest &in, const BML::CommandCompletion &in)`.
It can inspect active argument and prefix and add/read candidates through the
existing collector. Failure discards this completion's candidates. Call,
request and completion copies expire together on callback return. Later sink
operations return `ERROR_INVALID_HANDLE`; copy text to retain it.

`Find` reads one `CommandInfo`. For collections pass a `BML::CommandList@` handle to
`ctx.Commands().List(list)`, `BML::ModList@` to `ctx.Mods().List(mods)`, or
`BML::Gameplay::CatalogList@` / `CheckpointList@` / `ResetpointList@` to
`ctx.Gameplay().Catalog(...)` / `Checkpoints(...)` / `Resetpoints(...)`.

## Resources, objects and cleanup

`ctx.Mods().Id()`, `ctx.Mods().Self`, `Owner`, `CheckDependencies`, `Find`, `ctx.Resources().GetDirectory`,
`GetPath`, `Exists`, `ReadBytes`, and `ReadText` use status plus outputs. `DIR_MOD_ROOT` is the entry/package
root, including for scripts. `GetPath` resolves existing files only;
use the existing Path helpers to construct a path for a future file.

Use `ctx.Scene()`, `ctx.Gameplay()`, `ctx.Time()`, `ctx.Speedrun()`, `ctx.HUD()`,
`ctx.Menu()`, and `BML::Engine` for their capabilities. `BML::ObjectRef` is the existing domain/slot/generation identity,
not an engine pointer. Borrowed CK objects and managers remain engine-owned;
references reject deleted/reused objects and world resets. An owned record
snapshot does not keep its engine objects alive.

New work is frozen during unload. Cleanup remains available until service
retirement. For the same logical owner, successful Cancel/Release/Unregister is
idempotent, even after runtime retirement. Another owner is always denied.
Pause/Resume/Read have no terminal exception. Failed live cleanup keeps the
request for retry; the original host remains responsible for retired cleanup.
Do not use public diagnostic Generation properties as authorization or lifetime
checks. Gameplay type registration still requires the owner's `OnLoad` and uses
the existing capture/validation/rollback transaction.
