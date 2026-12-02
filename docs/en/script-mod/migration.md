# Migrating to the aligned SDL authoring API

The native C ABI and its function table layouts are unchanged. C++ and script
source interfaces intentionally break compatibility. Rebuild native Mods and
build scripts from source with the matching SDK. No old overloads, aliases,
object registration adapters or old bytecode compatibility paths are provided.
The loader's current script path rebuilds source; this change does not add a
persistent bytecode cache.

| Previous entry | Current entry |
| --- | --- |
| C++ `Command::Registration::Register` | `ctx.Commands().Register`, returning `Result<Command::Handle>` |
| C++ global `Command::Find`/`List`/`Execute` | `ctx.Commands().Find`/`List`/`Execute` |
| C++ global Timer helpers / `Registration::Register` | `ctx.Timers()` helpers (`After`, `Every`, `Register`) |
| Script `BorrowLogger` / `ctx.LogInfo` | `ctx.Log().Info`/`Warn`/`Error` |
| Script `BorrowConfig` / `GetProperty` | `ctx.Config().Bool`/`Int`/`Float`/`Key`/`String`/`Choice`, or `DeclareProperty`/`FindProperty` |
| Script `SetBoolean`/`SetDefaultBoolean` and typed siblings | Typed property `.Set(value)` or `Set`/`SetDefault(ConfigValue)` |
| Script `InputHook` / `BorrowInputManager` | `ctx.Input().IsKeyDown`/`IsKeyPressed`, or `ReadKeyboard`/`ReadMouse`/`ReadJoystick` |
| Script `SetBlock`/`Block`/`Unblock`/`InputBlock` | `AcquireBlock(mask, InputBlockHandle &out)`, then `Release` |
| Script `Timer` / `AddTimer` / `SetTimeout`/`SetInterval` | `ctx.Timers().After`/`Every`/`AfterTicks`/`EveryTicks`/`Register` |
| Script `Command` / `CommandExecute` / `CommandInvocation` | `CommandDefinition` + `CommandAction`/`CommandHandler` (`BML::CommandCall`) + `CommandComplete` |
| Script `ctx.Commands().Register` + `CommandRef` | `ctx.Commands().Register` + `CommandHandle.Cancel()` |
| Script `ctx.Owner`/`FindMod`/`ReadMods` | `ctx.Mods().Id`/`Owner`/`Self`/`CheckDependencies`/`Find`/`List(ModList@ &out)` |
| Script `ModRef.CheckDependencies()` | `CheckDependencies(bool &out satisfied)`, status separate from result |
| Script `CommandInvocation` `GetArg` / `ArgCount` / `CommandName` | `BML::CommandCall`: `GetArg`, `ReadArgument`, `ArgumentCount`, `Name`, `InvokedAs` |
| Script `LoadObjectEvent.IsDynamic` | `Dynamic` |
| Script `PhysicalizeEvent.AutoCalcMassCenter` / `Ball*` | `CalcMassCenter` / `SphereCount` / `GetSphereCenter` / `GetSphereRadius` |
| Script physical event `VxVector` center | `BML::Vec3`; copy `x`/`y`/`z` when a CK `VxVector` is required |
| Script flat `Gameplay`/`Time`/`Speedrun`/`UI`/`Scene` calls | `ctx.Gameplay()`, `ctx.Time()`, `ctx.Speedrun()`, `ctx.HUD()`, `ctx.Menu()`, `ctx.Scene()`, `ctx.Events()` |
| Entry-class `OnGameEvent` / `OnStartLevel` / `OnPhysicalize` | Register callbacks in `OnLoad` via `ctx.Events().On*` |

C++ checks `Result` or calls `.Value()` / `std::move(...).Value()`. Script checks `code == BML::ERROR_OK`;
`if (code)` reverses success. Command execute's nonnegative business status is
separate from `Execute`'s API status. Script handle outputs are null on failure.

`ctx.Mods().List(ModList@ &out)`, `ctx.Commands().List(CommandList@ &out)`, and
`ctx.Gameplay().Catalog/Checkpoints/Resetpoints` return non-template list views
(`BML::ModList@`, `BML::CommandList@`, `BML::Gameplay::CatalogList@`,
`CheckpointList@`, `ResetpointList@`).
`ModDefinition.DependencyCount` and `ReadDependency` replace dependency arrays
and per-field version getters. Read records own their strings and values.
ConfigValue's strict readers reject NONE and incompatible types. Use a NONE
property declaration plus `Read` when preserving and inspecting a previously
loaded value before choosing a migration; a first typed declaration may replace
an incompatible loaded value.

Service views and control handles belong to one physical bind. Rollback never
reactivates an old view. Script keyboard snapshots and timer notifications own
captures that remain readable after retirement. Native keyboard spans, native
event views and command sinks retain their shorter documented borrow limits.
Dropping a script `TimerHandle`/`CommandHandle`/`MenuPageHandle`/`InputBlockHandle`
does not end its registration. Keep explicit cleanup or let the owning runtime retire it.

The four entry-class callbacks are `OnLoad`, `OnUnload`, `OnProcess`, and `OnRender`.
Game/engine event subscriptions are registered in `OnLoad` via `ctx.Events().On*`
(for example `OnStartLevel` through `OnPostLifeUp`, `OnAnyGameEvent`,
`OnPhysicalize`, `OnCommand`). Optional collision group/surface presence is
available separately from its possibly empty string.

See [services](services.md), the [registered reference](api.md), and the
[updated examples](https://github.com/doyaGu/BallanceModLoaderPlus/blob/sdl/examples/script-mod/README.md). The Chinese
[per-entry migration list](https://doyagu.github.io/BallanceModLoaderPlus/zh-CN/script-mod-tutorial/migration/)
records all 251 former core declarations against the approved baseline.
