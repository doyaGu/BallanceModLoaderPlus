# Migrate a Native Mod to the SDL C protocol

The SDL SDK now uses `BML_GetModInterface` with module-local C++ wrappers.
Recompile an existing SDL Mod; its former IMod/IBML binary cannot be loaded by
this protocol. The separate original Windows backend keeps its own ABI.

The implementation of the loader services and old UI families is retained
privately. This migration changes how a Mod reaches them.

| Previous usage | Current usage |
| --- | --- |
| `class Mod : IMod`, constructor taking `IBML*` | `class Mod : BML::Mod::Instance`, default constructor |
| GetID/GetName/GetVersion/GetAuthor/GetDescription/GetBMLVersion | Named fields in `BML_DEFINE_MOD` (or a `Mod::Definition` factory) |
| BMLEntry/BMLExit | `BML_DEFINE_MOD(Type, Factory)` or the C table in `Mod.h` |
| RegisterDependency/RegisterOptionalDependency | `Definition::Dependencies` before Create |
| OnLoad/OnUnload/OnProcess/OnRender | Same names with `const BML::Context &` |
| Game event overrides | `ctx.Events().On*` (`Events.hpp`, backed by the versioned `bml.event` C table in `Events.h`), returning `ModSlot`-managed `Events::Handle` |
| Raw CK arguments to engine events | Named event records with checked ObjectRefs and borrowed spans |
| `GetLogger()->Info/Warn/Error` | `ctx.Log().Info/Warn/Error` with UTF-8 text |
| GetConfig/GetProperty, IProperty | `Config::View(ctx)`, DeclareProperty/FindProperty and typed Property values |
| SetDefaultInteger/Float/Boolean/String/Key | `Property::SetDefault` with int32_t/float/bool/string/uint32_t |
| SetInteger/Float/Boolean/String/Key | `Property::Set` with the same typed value |
| AddTimer/AddTimerLoop | `Timer::Handle` (pair with `BML::Scoped<Handle>` for RAII cancel), explicit milliseconds/ticks |
| InputHook's ordinary/original queries | `Input::View(ctx).ReadKeyboard/ReadMouse/ReadJoystick`, optionally INPUT_RAW |
| Block/Unblock | `Input::Block` (or `Input::ScopedBlock`); each acquisition is one counted share |
| GetCKContext/GetRenderContext | Optional `Engine::BorrowContext/BorrowRenderContext` |
| Get*ByName + immediate engine operations | Scene ObjectRefs, or optional CKContext public lookup |
| IsIngame/IsPaused/IsPlaying, cheat and scores | Gameplay state/cheat/energy/highscore interfaces |
| ExitGame, registration and render options | Gameplay methods taking explicit Context (`ctx.Scene().SkipNextRender()` and `ctx.Scene().SetWidescreenAdjustment(...)` for render controls) |
| SetIC/RestoreIC/Show | Scene methods taking Context and ObjectRef |
| Bui.h, BGui, and ModMenu::Page | `Bui.hpp` (`BML::Bui`) and `Menu.hpp` (`ctx.Menu()`) |
| ExecuteBB | `BML::Behavior` `Session`/`Blocks`/`Call`/`Task`/`Instance` |
| `ScriptHelper.h` (`FindFirstBB`, `CreateBB`, `CreateLink`, `SetParamValue`, `SetAttribute`, ...) | `BML::Behavior` (`Graph::FindFirst`/`FindNth`/`FindNext`, `Edit` + `Session::Apply`, `LiveNode`, `LiveSlot`, `Value::Key`) and `BML::Engine::SetAttributeInt` |
| Public C++ provider type bootstrap | Declared provider dependency plus existing Interface.h/.hpp C tables (`BML_GetModInterfaceFor`) |

Configuration values/files, Command, Behavior, and IMC retain their existing
wire semantics; Mod API major 2 keeps only `OnLoad`, `OnUnload`, `OnProcess`,
and `OnRender` in `BML_ModCallbacksV2` (moving business event subscriptions onto
the versioned `bml.event` C interface in `Events.h`) and requires explicit
`BML_ModContextHandle` on `RegisterInterface`/`UnregisterInterface`,
`GetModInterfaceFor`, `Command`, `Events`, `ModMenu`, `BML_Imc_OpenClient`,
`Behavior::OpenSession`, and `BML_DataShare_Watch`/`CancelWatch` (no
return-address inference).

## Version 2 table identities

Rebuild providers and consumers with the same SDK. Use its interface ID macros
for lookup. The module still exports `BML_GetModInterface`. Its embedded
descriptor identifies the protocol as `mod_api = "bml.mod"`, with
`mod_api_major = 2`. The returned table has the ID `bml.mod.v2` and uses
`BML_ModCallbacksV2`.

| Retired table ID | Current table ID | Current C type |
| --- | --- | --- |
| `bml.mod` | `bml.mod.v2` | `BML_ModInterfaceV2` |
| `bml.command` | `bml.command.v2` | `BML_CommandInterfaceV2` |
| `bml.behavior` | `bml.behavior.v2` | `BML_BehaviorInterfaceV2` |
| `bml.mod-menu` | `bml.mod-menu.v2` | `BML_ModMenuInterfaceV2` |
| `bml.speedrun` | `bml.speedrun.v2` | `BML_SpeedrunInterfaceV2` |
| `bml.ui` | `bml.ui.v2` | `BML_UIInterfaceV2` |

## Removed compatibility interfaces

The source and installed public SDK no longer contain IMod.h, IBML.h,
IMessageReceiver.h, IConfig.h, IProperty.h, ICommand.h, ILogger.h, InputHook.h,
ExecuteBB.h, ScriptHelper.h, Gui.h, ModMenu.hpp, ModInterface.hpp or RefCount.h. The old I* and ScriptHelper implementations are also
deleted. Host services compose concrete state instead of retaining the old
IMod/IBML hierarchy. The old `MOD_EXPORT`
and `DECLARE_BML_VERSION` macros are removed. Use `BML_DEFINE_MOD` for C++ or
`BML_MOD_ENTRY(int)` for the C entry, with the minimum version in the definition.

| Removed export | Replacement |
| --- | --- |
| BML_GetLoaderPathW/Utf8, BML_GetModRootW/Utf8 | `ctx.Resources().Directory(BML::Directory::*)` |
| BML_UnregisterCommand | `Command::Handle::Cancel()` (optionally wrapped in `BML::Scoped<Command::Handle>`) |
| BML_SetCommandStatus | Return the shell exit status from the command callback |
| BML_GetCommandInput | `Command::Call::Input()` |
| BML_Get/SetConfigPropertyEditor, BML_GetConfigPropertyChoiceCount/Choice, BML_SetConfigPropertyChoices | `Config::Property::Read()` / `SetEditor()` / `SetChoices()` |
| ExecuteBB C++ exports | Behavior Session/Blocks/Call/Task/Instance |
| `BML_*A` / `BML_*W` file, lexical path, system path, attribute, I/O, and directory listing exports (37 stems, 74 functions) | Matching `BML_*Utf8` exports (plus `BML_ListFilesUtf8Ex` / `BML_ListDirectoriesUtf8Ex` or `BML::File` / `BML::Path` in `File.hpp`) |
| `BML_AnsiToUtf16`, `BML_Utf16ToAnsi`, `BML_ToWString`, `BML_ToString` | Explicit `BML_Utf8ToUtf16` / `BML_Utf16ToUtf8` (no implicit active code page selection) |

The `BML_DIR_*` ids remain available from `Mod.h`. Standalone UTF-8 allocation,
filesystem, lexical path (`BML_GetDriveUtf8`, `BML_GetDriveAndDirectoryUtf8`),
ZIP, terminal ANSI stripping (`BML_StripAnsiCodes`), and explicit UTF-8/UTF-16
utilities (`BML_Utf8ToUtf16`, `BML_Utf16ToUtf8`, `BML_FreeWString`,
`BML_FreeWStringArray`, `BML_HashWString`) remain available in `BML.h` (68
exports total). Always release BML-allocated buffers with the matching
`BML_Free*` function rather than `free`/`delete[]`. Script interfaces and
configuration data formats are unchanged.

## Recommended ownership pattern

Keep `BML::Scoped<Handle>` (or `Handle` if host teardown on unload suffices) on Instance members. Capture callback
Context by value only when needed across callbacks; preferably use the Context
supplied to the next callback. Do not capture an event string_view/span or raw
CK pointer for delayed work. Copy data, or retain an ObjectRef/CKObjectHandle and
resolve it again. Register business resources in OnLoad. OnUnload must tolerate
partial initialization and stop external threads. The loader clears remaining
owned SDK registrations before Destroy.

Timer Cancel is safe from its callback. Normal completion and repeated wrapper
Cancel are harmless; a real cancellation failure remains visible and retains
release responsibility. A raw C caller still gets INVALID_HANDLE for an unknown
handle. Script TimerHandle dropping semantics are unchanged.

Core headers need only `BML::BML`; add `BML::Engine` and/or `BML::ImGui` explicitly
for direct CK/ImGui calls. Match those extensions' exact dependency/compiler ABI.
The loader process owns the shared engine, SDL and ImGui state.

The SDK templates and all twelve in-tree Mods have been ported as examples.
Release checks and unverified-target requirements are listed in
[the release guide](https://github.com/doyaGu/BallanceModLoaderPlus/blob/sdl/RELEASING.md#native-c-protocol-release-gate).
