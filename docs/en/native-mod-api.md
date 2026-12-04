# Native Mod API

SDL Native Mods use the versioned `bml.mod` C protocol. The C++ SDK is a
header-only authoring layer: its classes, STL values, virtual calls and callback
captures stay inside the Mod module. The loader receives C records, handles and
function pointers. The original Windows backend is maintained on its own branch.

## Entry and events

```cpp
#include <BML/Events.hpp>
#include <BML/Mod.hpp>

class MyMod final : public BML::Mod::Instance {
public:
    void OnLoad(const BML::Context &ctx) override {
        ctx.Log().Info("My Mod loaded");
        m_StartLevel = ctx.Events().OnStartLevel([ctx](const auto &) {
            ctx.Log().Info("Level started");
        }).Value();
    }

private:
    BML::Scoped<BML::Events::Handle> m_StartLevel;
};

BML_DEFINE_MOD(MyMod, {
    .Id = "example.my-mod",
    .Name = "My Mod",
    .Version = "1.0.0",
})
```

`BML_DEFINE_MOD` exports `BML_GetModInterface`. Querying it repeatedly returns
immutable metadata and never constructs a Mod. The loader copies that metadata,
validates the protocol and dependencies, then calls Create and OnLoad. Keep
registration in OnLoad; an Instance must be default constructible. Its destructor
must not throw or start new host work. The module that allocates the Instance
also destroys it. `examples/native-c-mod` shows the same protocol in C11.

Use named fields directly in `BML_DEFINE_MOD`; optional fields may be omitted.
Dependencies fit in the same declaration:

```cpp
.Dependencies = {{"example.provider", "1.2.0"}, {"example.optional", "", true}},
```

No separate Define function, identity getters, entry function, constructor or
empty lifecycle callbacks are needed. The macro supplies the existing C entry,
local Create/Destroy and only the callbacks you override. Owned registrations
stay in Instance members and are cleaned by the host before Instance destruction;
OnUnload remains available for work such as joining your own threads.
`BML_DEFINE_MOD(MyMod, DefineMyMod)` remains supported for computed metadata.
Both forms evaluate metadata once at the first successful query, inside the
exception-safe entry. They do not add initialization at module load or a new C ABI.

Id, Name and Version are required. Author and Description may be empty.
Mod versions and dependency floors accept semantic versions such as
`2.0.0-beta.1+build.5`. Prereleases rank below their final release, and build
metadata does not affect precedence. `MinimumLoaderVersion` uses
`MAJOR.MINOR.PATCH`. Declare dependencies in `Definition::Dependencies`. An
empty minimum version imposes no version floor. Do not register dependencies from
OnProcess. The SDK does not silently raise the minimum loader version.

Override only the lifecycle hooks needed on `Mod::Instance` (`OnLoad`, `OnUnload`,
`OnProcess`, and `OnRender`); the C `BML_ModCallbacksV2` table carries only those
four hooks. Game, engine, config, cheat, and command notifications are subscribed
dynamically through the versioned `bml.event` C table (`Events.h`) or `ctx.Events()`
(`Events.hpp`):

- `OnLoadObject`, `OnLoadScript`, `OnPhysicalize`, and `OnUnphysicalize`;
- `OnModifyConfig`, `OnCheatEnabled`, `OnPreCommandExecute`, and `OnPostCommandExecute`;
- `OnGUI` for immediate-mode `BML::Bui` and optional `BML::ImGui` overlay drawing (also available as an optional `Mod::Instance::OnGUI(ctx, frame)` override that auto-subscribes on `bml.event`);
- the existing menu, level, checkpoint, ball, navigation, counter, and life
  events, including `OnStartLevel`, `OnDead`, `OnPauseLevel`, and `OnUnpauseLevel`.

Each handler receives `const BML::Context &` and its typed event record (for
example `LoadObjectEvent`, `ConfigEvent`, `CommandEvent`, `Bui::Frame &` for
`OnGUI`, or an empty game-event view). Engine notifications use checked
ObjectRefs and borrowed spans/string_views, and pure-C11 Mods can subscribe to
multiple listeners and independently unsubscribe them via `BML_EVENT_INTERFACE_ID`
without any C++ module-local event bus (see `examples/native-c-mod/Mod.c`). In
C++, all subscriptions are tracked as `ModSlot`-managed `Events::Handle` values
(pair with `BML::Scoped<Events::Handle>` for RAII cancellation).

`OnProcess` runs outside any ImGui frame, after the engine managers'
PostProcess and the Behavior safe point, alongside timers, IMC, DataShare
watches, and script pumps. During ordinary tick logic, inspect the last
published UI capture flags with `ctx.HUD().ReadInputCapture()`. After normal
tick work completes, BML opens one ImGui frame, processes queued platform input,
draws built-in UI (HUD, Mod Menu, Console, script tools, and debug panels),
dispatches `OnGUI` listeners in topological owner order, and publishes the
frame's draw data and capture snapshot. This occurs inside `CKContext::Process`,
before it returns. `OnRender` does not create an ImGui frame or advance timers.
Render and Process may run separately; `ctx.Scene().SkipNextRender()` consumes
its request at the next Render, not at the next Process.

Context binds the common services as `ctx.Config()`, `ctx.Input()`,
`ctx.Timers()` and `ctx.Commands()`. These are cheap non-owning views over the
existing wrappers. `<BML/Mod.hpp>` supplies this common surface without engine
or ImGui headers. See the complete `examples/native-mod/Mod.cpp`: declarations
include defaults/comments together, commands return a `ModSlot`-managed `Command::Handle`, and
timers accept either a no-argument lambda or the full Context/Event callback.
Void interval callbacks continue until cancellation; bool callbacks may return
false to finish. Result access failures throw `BML::ResultError` (derived from
`std::runtime_error`) and report the status and any supplied diagnostic.

Commands also provides `Find(name) -> Result<Command::Info>`,
`List() -> Result<vector<Command::Info>>` and
`Execute(line) -> Result<int>`. Metadata snapshots own their strings.
The Execute Result reports API failure separately from its command exit
status. Use the explicit Context for registration and queries; the old public
namespace-level command and timer entry points are removed. The C ABI tables
and native registration RAII contracts remain unchanged. See the
[aligned API migration](script-mod/migration.md).

## Pick a service

| Headers | Authoring surface |
| --- | --- |
| `Mod.h/.hpp`, `Events.h/.hpp` | Protocol, Context, metadata, Mod queries, versioned `bml.event` subscriptions, logging and resources |
| `Config.h/.hpp` | Typed declarations and non-owning Property views |
| `Timer.h/.hpp` | ModSlot-managed timer handles, timeouts, intervals and finite repeats |
| `Input.h/.hpp` | Raw/filtered snapshots, device blocks, cursor and repetition |
| `Command.h/.hpp` | Console registration, arguments, completion, shell status and pipelines |
| `Behavior.h/.hpp`, `Behavior/Blocks/` | Prototypes, execution, Frames, scripts and reversible graph editing |
| `Scene.h/.hpp`, `Gameplay.h/.hpp`, `Time.h/.hpp`, `Speedrun.h/.hpp` | Scene/game state, clocks, game registration and speedrun views |
| `UI.h`, `HUD.hpp`, `ModMenu.h`, `Menu.hpp` | Loader HUD/messages, render options, and owner-scoped menu pages |
| `Bui.h/.hpp` | Ballance-styled immediate controls and local Window/Page/Menu helpers |
| `DataShare.h/.hpp` | Named bytes, `ONCE` readiness & `CONTINUOUS` watches (`ctx`-owned) |
| `Imc.h/.hpp`, `ImcWire.hpp` | Generated inter-Mod RPC, futures and Topics |
| `Interface.h/.hpp` | Required-provider process-local C tables (`BML_GetModInterfaceFor`) |
| `File.hpp` | `BML::File` and `BML::Path` UTF-8 file, directory and path utilities (included by `Mod.hpp`) |
| `BML.h` | Standalone C allocation, UTF-8 filesystem/path/ZIP, terminal ANSI, and explicit UTF-8/UTF-16 utilities |
| `Engine.h/.hpp`, `ImGui.h/.hpp` | Explicit optional CK2/VxMath and host ImGui interoperability |

`.h` service tables compile as pure C11 (without C++ wrapper namespaces). `.hpp`
files provide module-local C++20 wrappers (`Context::Scene()`, `Gameplay()`,
`Time()`, `Speedrun()`, `HUD()`, `Menu()`). `BMLAll.h` collects the core
surface and does not include engine or ImGui headers. `IMod`, `IBML`,
`IMessageReceiver`, `IConfig`, `IProperty`, `ICommand`, `ILogger`, `Gui.h`, `Gui.hpp`, `ModMenu.hpp`, and
`Gui/*` (`BGui`) have been removed, including their private
implementations where applicable. Internal identities compose a `ModRecord`.
`InputHook` is a private input adapter; the old ExecuteBB adapter is gone.
Script-only CK calls use private `ScriptEngineCalls`. See the
[migration guide](native-mod-migration.md).

Status-only operations in the new Context/Config/Input/Timer/Command authoring
layer return `Result<void>`, including Set, Pause, Cancel, Release and Unregister.
Inspect the result or call `.Value()` to check and propagate errors (throwing
`BML::ResultError` inside the Mod callback barrier). Value-producing
reads/creation use `Result<T>`; move-only values are extracted from temporaries
with `.Value()` or from named results with `std::move(result).Value()`. Local
predicates remain bool. `Get<T>` is the existing checked value convenience.
Completion callbacks return `Result<void>`; command execution callbacks still
return the shell's business status. C tables keep integer error codes.

UI authoring uses `BML::Bui` (`Bui.hpp`) for immediate-mode overlays and
`ctx.Menu()` (`Menu.hpp`) for Mod details pages; legacy `Gui.h` (`bml.gui`),
`Gui.hpp` / `BGui::` wrappers, `ModMenu.hpp`, and the global `Bui` namespace
alias are removed.

## Configuration

```cpp
#include <BML/Config.hpp>

auto config = ctx.Config();
auto enabled = config.DeclareProperty({"General", "Enabled", true}).Value();
const bool value = enabled.Get<bool>();
enabled.Set(false).Value();
```

A declaration copies its metadata. Repeating the same category/key/type returns
the existing property without overwriting it; another type reports TYPE_MISMATCH.
`SetDefault` declares a default rather than resetting a user value. The stepwise
style is supported: declare a property without a default, then call SetDefault.
Read returns owning Info; Get reads a typed value and supports an explicit
fallback. Property views do not own the configuration and become invalid with
the owner or declaration generation.

Only declared keys are persisted. The existing store supplies loaded values,
notifications, migration, choice/colour editors and atomic UTF-8 saves. A failed
save retains dirty values for explicit retry or reattachment on the next load;
it does not require keeping a Mod module loaded solely for file I/O.

## Timers and callbacks

```cpp
#include <BML/Timer.hpp>

// Store Handle directly (lifetime tied to ModSlot) or wrap in BML::Scoped<Handle> for RAII cancel.
auto result = ctx.Timers().AfterTicks(1, [ctx] {
    ctx.Log().Info("Next timer pump");
});
BML::Scoped<BML::Timer::Handle> timer(result.Value());
```

Timeout/interval methods use milliseconds or explicitly named ticks. TIME and
REALTIME definitions also use milliseconds. Finite REPEAT accepts 1..INT32_MAX;
infinite RemainingIterations is -1. Counts saturate at INT32_MAX. A zero delay
runs in a later pump. DEBOUNCE/THROTTLE enum values remain reserved and creation
reports NOT_IMPLEMENTED. Priority is clamped to -128..127.

`Timer::Handle` is a copyable weak handle tied to `ModSlot` lifetime (dropping
it does not cancel; wrap it in `BML::Scoped<BML::Timer::Handle>` when RAII
cancellation on destruction is desired). Cancel inside its callback prevents later calls;
returning true cannot resurrect it. Cancellation, natural completion and owner
cleanup share one release path with the script adapter. Script `TimerHandle` shares
that same VM handle semantics: dropping the reference does not cancel the registration.

At the C seam, successful registration (including `BML_DataShare_Watch`) transfers
exactly one userdata `Release` responsibility to the host, executed on the game-thread
safepoint after the final in-flight callback exits; failure invokes neither callback nor
`Release`. Explicit cancellation failure preserves the wrapper for retry; a destructor
that cannot cancel abandons further business calls and leaves release to host cleanup.
Behavior retains its documented occurrence Retain/Release contract.

## Input

```cpp
#include <BML/Input.hpp>

auto input = ctx.Input();
auto raw = input.ReadKeyboard(BML_INPUT_RAW).Value();
auto filtered = input.ReadKeyboard().Value();
auto block = input.AcquireBlock(BML_INPUT_BLOCK_KEYBOARD).Value();
const bool down = raw.IsKeyDown(30); // CK keyboard code; no engine header needed.
```

The engine acquires devices. BML's existing InputHook supplies filtered queries
and saved original queries for RAW. RAW bypasses BML blocks, not the input
manager's Pause. Reading never pumps events or advances input. Counted blocks
are owner-scoped, independent and move-only; Release/owner cleanup removes only
that share. Original mouse/controller, cursor, repetition and keyboard edge
behaviour are retained.

Keyboard spans are borrowed for the enclosing Mod/service callback. Repeated or
nested reads and same-frame block changes do not invalidate an earlier view;
new reads reflect the current block state. Copying the span does not extend its
lifetime. Store an owning copy only when work must outlive the callback.

## UI and engine access

Draw Bui and ImGui inside `Mod::Instance::OnGUI`, `ctx.Events().OnGUI(...)`
(accepting `()`, `(ctx)`, `(frame)`, or `(ctx, frame)`), or a Mod Menu page draw
callback (`Menu::Definition::OnDraw`), using the callback-scoped `BML::Bui::Frame&`
passed by the host (never in `OnProcess` or `OnRender`). `BML::Bui::Window`,
Page and Menu remain module-local; construct them with Context or Frame.
`BML::Bui::At` restores its cursor and propagates local C++ exceptions after
returning from the C seam. Begin/End must pair even for a collapsed window.
Another owner or nested drawing scope cannot end your window; nested ordinary
callbacks suspend any enclosing draw capability until they return.

`HUD.hpp` (`ctx.HUD()`) controls the loader's HUD, ingame messages, and
published input-capture queries (`ReadInputCapture()`), backed by the pure C
`UI.h` table; it is separate from `BML::Bui`. `SetMode` updates the persisted
configured HUD mode, while `ShowTitle`/`ShowFPS`/`ShowSRTimer` (and
`ctx.Speedrun().SetVisible(...)`) manage per-owner temporary display overrides
that layer over the configured mode (`HUDState::ConfiguredMode` vs
`HUDState::EffectiveMode`), never write configuration, and clear automatically
on explicit clear or owner unload.

`ctx.Menu()` (`Menu.hpp`, backed by pure C `ModMenu.h`) owns built-in menu
navigation (`OpenModsMenu`, `CloseModsMenu`, `OpenMapMenu`, `CloseMapMenu`) and
owner-scoped Mod details pages (`Register(...)` with visible/hidden routes and
Push/Replace/Back/Close navigation); keep the returned handle alive as long as
the page should stay registered. Render skip (`SkipNextRender`) and widescreen
correction (`SetWidescreenAdjustment`) live on `ctx.Scene()`.

For direct engine access, include `Engine.hpp` and link `BML::Engine`.
`Engine::BorrowContext`, `BorrowRenderContext` and `BorrowObject` return checked,
non-owning CK pointers. `ReferenceObject` produces the existing ObjectRef, and
`Engine::SetAttributeInt` updates integer Virtools attributes on a `CKBeObject`. Retain
ObjectRefs or CKObjectHandles, not raw pointers across world changes. Managers
come from CKContext's existing methods. `Behavior/Blocks`, `Guids`
and `TypeConvert` are engine-dependent conveniences.

For a temporary camera FOV, use `Engine::SetCameraFovOverride` and
`Engine::ClearCameraFovOverride` (`bml.engine` 1.1). Supply the camera ObjectRef,
the new FOV, and the restoration FOV in radians. Repeated writes update the
camera's current override. The Loader restores it when the owner retires or the
world resets if the same camera still holds that override's last value. Another
owner's override takes precedence, and a deleted camera expires the override.

Direct ImGui additionally requires `BML::ImGui` and `ImGui.hpp`. Use the host
context via `BML::ImGui::WithContext(frame, [&] { ... })`,
`BML::ImGui::ContextScope(frame)`, or `BML::ImGui::BorrowContext(ctx, frame)`,
which succeeds only on the game thread during your active `OnGUI` or Mod Menu
page draw callback (returning `BML_ERROR_FROZEN`
outside a frame or inside nested ordinary callbacks, `BML_ERROR_INVALID_HANDLE`
for expired/foreign tokens, and `BML_ERROR_WRONG_THREAD` off the game thread);
never compile a second ImGui instance or call `ImGui::NewFrame()`/`Render()`.
`Bui/ImGui.hpp` retains advanced ImGui flags/callback overloads.
Textures reuse CKTexture/CKSprite and existing object references. No rasterizer
ABI or second texture-handle family is exposed. Register custom draw-list
callbacks through `BML::ImGui::AddDeferredDrawCommand(ctx, frame, drawList, ...)`
so the host trampoline validates callback addresses and keeps owner leases and
userdata alive until the final backend render or discard runs `Release` once;
unregistered raw `ImDrawList::AddCallback` entries cause frame rejection.

## ABI, errors and teardown

All new C function pointers use explicit cdecl and fixed-width scalar values.
Records use pack(8), restore caller packing and expose frozen 1.0 prefix sizes.
Unknown tails are ignored; short required prefixes are rejected without writing
beyond the caller's capacity. Use BML_IFACE_HAS before optional appended slots.
C strings are UTF-8; capacity/required includes NUL for text, not binary data.
A too-small buffer reports the required size and does not publish partial text.

Context is a copyable, non-owning owner capability. Store its value, never the
reference passed to a callback. A ModHandle is an observation identity, not a
capability or instance pointer. Default service calls require the game thread;
copying Context does not authorize worker-thread calls. DataShare/IMC keep their
thread-safe entry points (`GAME_THREAD` safepoint default with coalescing for
continuous watches, and explicit native `CALLER_THREAD` opt-in).

`Result<T>` stores its value in the caller module; a value containing a span,
view or handle still follows that type’s borrowing rules. Moving the Result with
`std::move(result).Value()` does not turn borrowed input/event data into owning
storage. Failed results have no value; check before calling `.Value()`. Ordinary
service errors remain
caller-handled. A failed main notification or Timer callback stops that owner's
ordinary dispatch and cleans up at a safe point; remaining Mods still receive
the event. C++ trampolines contain exceptions inside the module.

Unload completes consumers before their providers. It stops admission, drains
active callbacks, calls OnUnload, cleans owned resources and calls Destroy.
Successful stages are not replayed on retry. Failed OnUnload/restoration retains
the necessary instance and module. An owner must stop and join its own threads
and unregister direct system/engine callbacks in OnUnload; report failure if it
cannot. Destroy/Release must not throw or request new host work.

## Build and package

```cmake
cmake_minimum_required(VERSION 3.25)
project(MyMod LANGUAGES CXX)
find_package(BML CONFIG REQUIRED)
bml_add_mod(MyMod MyMod.cpp)
# Only when used:
# target_link_libraries(MyMod PRIVATE BML::Engine BML::ImGui)
bml_install_mod(MyMod)
```

Core C ABI modules do not require the host's C++ compiler/standard library.
Optional engine/ImGui modules require matching compiler, runtime, headers and
public compile settings. The SDK resolves those dependencies only for targets
that use them, including intermediate interface libraries.

`bml_add_mod` creates a `.bmodp` with an embedded schema-2 ABI section. Schema 2 checks runtime,
platform, architecture, host linkage, `bml.mod` major and required extension ABI
ids. The SDK content hash is diagnostic. Older SDL C++-entry modules require
recompilation and receive a migration error. Distribute the `.bmodp` or its ZIP;
never distribute user configuration. Static-host integration is still pending.
macOS/ELF modules resolve the Player-supplied dependencies using SDK link rules;
the test runner does not relocate consumer binaries.
