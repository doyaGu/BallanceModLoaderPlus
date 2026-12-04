# Ballance Mod Loader Runtime Context

This file names the loader-owned features and their owners. It is a map, not an
implementation history. Use the source and focused guides for detailed behavior:
[Behavior authoring](docs/en/behavior-authoring.md) and
[UI automation](tests/ui/README.md).

## Authoring and public UI

**Mod Project** — An author-owned source tree for one Native or Script Mod.
Developer Workflow may add build metadata, but does not replace the Mod's runtime
identity.

**Mod Loader** — The private runtime owner of Mod discovery, identity,
dependencies, callback registration, native DLLs, script Mod instances, and
script reload. `ModContext::StartRuntime()` starts host services in strict
stage order (`"BML"` owner → `GameplayTypeRegistry` → `LoaderServices` →
`ModLoader`) and rolls back only completed stages in reverse on failure,
unwinding partially activated consumers before their providers.
`ModContext::StopRuntime()` blocks new frame production, discards draw data,
deactivates Mods in reverse dependency order (retaining providers until
consumers and their final releases complete, flushing pending config
notifications at most once before the first `OnUnload`, and retiring each
owner's Behavior state before draining Command/Event/Timer/Input/IMC/UI
registrations), then stops `LoaderServices`, `GameplayTypeRegistry`, and the
`"BML"` owner. Each activation receives an opaque non-reused
`BML_ModContextHandle` capability in `ModResourceRegistry`, guarded by
non-blocking dispatch/owner leases and `ModCallFrame` TLS reentrancy tracking
(zero return-address inference). If overlay rendering is in flight, or owner
cleanup / AngelScript / IMC teardown cannot complete (returning `BML_ERROR_BUSY`
or failure), the Loader retains the instance, DLL, renderer, and runtime for
retry on a later safepoint, and `Abandon()` isolates un-drainable work rather
than blocking on locks or freeing live code.

**Runtime Context** — The host-owned services reached through per-Mod native
Context handles and private host/script adapters. It borrows CK managers and
owns `LoaderServices`, `GameplayTypeRegistry`, Event, Config, Command, Behavior,
IMC, DataShare, UI, directories, and logging. `Init()` records completed stages
and rolls back only completed stages in reverse on failure. `StartRuntime()`
initializes host services before activating Mods and `StopRuntime()` stops Mods
before tearing down host services. Mod identity, dependency declarations, and
module ownership belong to the Mod Loader; Runtime Context composes that owner
without duplicating its query surface. Public C API calls borrow the Context for
their duration. `Shutdown()` stops frame production, discards draw data, closes
new API borrows and confirms active borrows have returned, then unregisters
AngelScript bindings, IMC, engine hooks, Overlay renderer, and Overlay platform
in dependency-safe order (keeping CK and logger alive until final teardown);
any `BUSY` or detach failure retains that stage and its dependencies for retry.
The Loader requests owner and registration cleanup through Context operations;
it does not access Context-owned registries or locks directly.

**Event Registry** — The unified host event service behind the versioned
`bml.event` C interface (`include/BML/Events.h`), `BML::Events` C++ SDK
(`include/BML/Events.hpp`), and AngelScript `ScriptEventService`. `BML_ModCallbacksV2`
retains only lifecycle and frame entry points (`OnLoad`, `OnUnload`, `OnProcess`,
`OnRender`); all game, cheat, object/script load, command, config, physics, and
UI draw (`OnGUI`) notifications dispatch once from the host through
`ModResourceRegistry`-backed tokens in topological owner order with per-owner
sequence upper bounds, immediate logical cancellation, and out-of-lock safepoint
`Release`.

**UI Frame Protocol** — Explicit per-listener drawing capability shared across
`OnGUI` and the active Mod Menu page (`Menu::Definition::OnDraw`). Ordinary
`OnProcess` ticks run outside any ImGui frame and read the last published UI
input-capture snapshot via `ctx.HUD().ReadInputCapture()`. After normal tick
processing finishes, Overlay opens a single ImGui frame, draws built-in UI
(HUD, Mod Menu, Console, script tools, debug overlays), and dispatches
`OnGUI` with a listener-scoped frame token (`BML_UiFrame` / `BML::Bui::Frame&`
/ `BML::UiFrame`). Both C++ `Mod::Instance::OnGUI` and public AngelScript entry
`OnGUI` auto-subscribe onto the host `bml.event` `OnGUI` channel without adding
a C `BML_ModCallbacksV2` slot. Nested ordinary callbacks suspend any enclosing draw
capability until they return. Optional `BML::ImGui::BorrowContext` validates
thread, active frame, owner, and listener token; deferred draw callbacks register
through the host trampoline and pin owner leases until the published frame is
replaced or discarded after in-flight rendering completes. Unbalanced ImGui
stacks are recovered per listener, and unrecoverable corruption discards the
entire frame and resets published input-capture flags.

**In-tree Native Mods** — Optional Mod Projects under `mods/`. They build against
the BML target in the SDL workspace but remain separate runtime modules;
building the loader alone does not build or install them.

**Developer Workflow** — The SDK Python interface for creating or adopting a
Mod Project, building it, starting Player, collecting diagnostics, and packaging
it. Native and Script adapters share the entry point but retain their different
build and reload rules.

**Bui** — The public C++ Interface for Ballance-styled ImGui controls and small
Window, Page, Pagination, and Menu primitives. It owns shared visual resources
and keyboard blocking, not the state of a loader feature.

**Loader Services** — `BML::LoaderServices`, owned by `ModContext`, manages
`BML.cfg`, built-in commands/capabilities, HUD, Console, Custom Maps, Game Event
Hooks, Gameplay Tweaks, and Mod Menu host settings under the reserved `"BML"`
owner identity via a private `SystemBml` context capability without registering
a `ModRecord`.

**Gameplay Type Registry** — `BML::GameplayTypeRegistry`, owned by `ModContext`,
backs `RegisterBallType`, `RegisterFloorType`, `RegisterModulBall`,
`RegisterModulConvex`, `RegisterTrafo`, and `RegisterModul`, cleaning up owner
registrations when a Mod unloads.

**Built-in Mod Menu** — The in-game Mod and configuration browser. Model combines
Mod metadata, Config categories, and registered Pages; Session owns navigation,
drafts, and reconciliation; Presentation owns the native-looking menu layout.
Bui::Menu owns route and Page lifecycle. An unregistered Mod still gets its
standard details and Config presentation.

**Config Property Editor** — Optional, non-persisted schema metadata shared by
native and script configuration through the Config Module. It selects the
Built-in Mod Menu editor without changing the stored value type. Colour and
ordered choice editors retain STRING storage; a saved value outside the choice
set remains available until the player chooses another.

**Config Values** — File values are a source for settings declared by the current
Mod, not a second runtime schema. Only declared categories and properties appear
in the Mod Menu and are saved; removed settings disappear and new settings use
their defaults. Loaded values contain only typed data, without a Mod owner,
callbacks, or UI metadata. Compatibility migrations run on those values before setup,
without registering obsolete keys. Descriptions and editor metadata come from
the current Mod.
Code declarations are the only default-value source. Release and update packages
contain no user Config files; a successful startup generates the complete current
settings. A missing file permits creation, while a failed read or invalid document
blocks persistence until a valid reload. Saves flush a unique sibling file before
atomic publication, keeping failed writes away from the live file.
Configuration files use UTF-8 across supported platforms.
Automatic save requests are consumed before metadata or I/O work. A failed save
keeps unsaved values but waits for a new change or explicit flush instead of
retrying every frame.

**Mod Menu Page** — A Native or Script Mod page registered with a stable
owner-local id. Visible pages appear in the Mod details list; hidden pages are
reachable only through another page of that Mod. Bui::Menu owns the Push,
Replace, Back, and Close route history. Registration generations prevent an
old route from invoking a replacement page. The Native C ABI lives in
ModMenu.h, its C++ authoring layer in Menu.hpp, and Script Mod delegates
use the same private page registry.

## Built-in gameplay features

**Built-in Console** — Command bar, message board, history, commands, and
configuration. One viewport layout places the message board above the command
bar and a single transient completion, reverse-search, or IME row below it.
Continuation rows grow upward and move the message-board boundary with them;
they remain one logical command for completion and history. Clicking outside
an open command session or entering a new scene closes it and releases keyboard
capture. While the command session is open, the message board is a read-only
selectable scrollback surface; Console owns mouse interaction across both
surfaces.

**Command Authoring** — The public versioned `bml.command.v2` C Interface and its
header-only C++ facade. A registration copies descriptive metadata, retains
owner callbacks behind a checked handle, and supplies execution with explicit
arguments, pipeline input, output, and shell status. Console and script
registrations use concrete command records containing copied metadata,
execution/completion callbacks, and retained implementation lifetimes.

**Command Registry** — The private Built-in Console Module shared by Native C,
built-in C++, and AngelScript command adapters. It owns lookup, canonical
metadata, and enabled and hidden policy. An acquired command retains the
entire callback record and its lifetime token through pre-callbacks, execution,
post-callbacks, or completion; removal only stops new lookup. Each adapter owns
the final release of its foreign callback state. The Shell Executor owns
parsing, expansion, pipelines, and conditional execution. Console owns shell
and command-bar commands; feature commands live in their feature Modules and
Loader Services composes their registration.

**Shell Editing Analysis** — The private Built-in Console Module that interprets
incomplete shell source at a caret. It owns quote context, replacement ranges,
alias-expanded command/argument roles, and typed command-head ranges shared by
completion and syntax highlighting; execution remains owned by the strict
Parser.

**DataShare Registry** — The process-wide, named byte store behind the public C
API. Handles retain store instances with per-key monotonic `Version` counters
and explicit presence tracking (`SET`, including 0-byte values, vs `REMOVE`).
Asynchronous `BML_DataShare_Watch` (`ONCE` or `CONTINUOUS`) and
`BML_DataShare_CancelWatch` require an explicit `BML_ModContextHandle` owner
capability and register on `ModResourceRegistry` for unified retirement and
safepoint `Release`. Events default to `GAME_THREAD` safepoint delivery
(coalescing rapid `CONTINUOUS` updates to the latest `Version` per key), with
explicit native `CALLER_THREAD` opt-in under non-blocking leases.

**Command Bar Feature Policy** — The private Built-in Console policy that
enables or disables syntax highlighting, Tab completion, history suggestions,
reverse search, and history navigation as independent capabilities. CommandBar
owns the state transitions required when a capability is disabled.

**Command Bar Syntax Theme** — The private Built-in Console palette that maps
shell highlight roles to configurable RGBA colours. Atom One Dark is the
default; its Settings adapter owns role metadata and adapts persisted hex
strings into the palette, Console wires it to Config, and CommandBar only
consumes typed colours.

**Message Board Display Policy** — The private Built-in Console policy that
independently controls timed notifications with the command bar closed and
stored scrollback with it open. Messages remain recorded and logged even when
one or both presentations are disabled.

**Built-in HUD** — HUD tree, title, FPS, speedrun timer, cheat indicator,
commands, and configuration. `ctx.HUD().SetMode(...)` updates the persisted
configuration mode, while per-(owner, bit) temporary display overrides
(`ShowTitle`, `ShowFPS`, `ShowSRTimer`, `Speedrun::SetVisible`, and their clear
methods) layer over the configured mode with last-active-override precedence
without writing configuration and automatically clear when the owning Mod
unloads. Menu opening/closing lives on `ctx.Menu()`, and render skip /
widescreen controls live on `ctx.Scene()`.

**Built-in Custom Maps** — Map discovery, selection, preparation, and load
orchestration. Menu selection stays separate from loading, file staging, and
Behavior edits.

**Custom Map Staging** — The private Custom Maps Module that owns prepared map
files and their directories in UTF-8. It prioritizes an ASCII relative staging
path under `BMLPlus.Staging/<session>/` resolved through `CKPathManager`, then
falls back to `<temp>/Maps/`. On SDL (including Windows SDL), validated UTF-8
paths pass directly to CK2; on retail Win32 Virtools, paths go through exact
active-code-page round-trip verification and verified 8.3 short-path fallback,
returning a UTF-8 diagnostic with the original path and failure boundary if
neither representation works. Cleanup removes only files owned by that staging
instance and retains failed deletions for a later attempt.

**Host Path & Encoding Boundaries** — Host directories, logs, diagnostics,
console history, and map catalog/menu state are stored once as UTF-8 (no
long-lived wide/narrow duplicates). Windows OS file, watcher, and module
adapters convert UTF-8 to UTF-16 at the Win32 boundary. Every `CKSTRING`
entry/exit converts explicitly according to runtime (validated UTF-8 on SDL,
explicit active-code-page transcoding on retail Win32) without guessing UTF-8
from byte validity. `BML::ModDataPathRegistry` tracks `CKPathManager` search
paths by the exact encoded byte spelling registered with CK, refcounts shared
owners, preserves engine preset paths, renames exclusively owned entries in
place to preserve search priority, and retains previous registrations on
encoding or `RenamePath` failure. Public `BML.h` exports only UTF-8 filesystem,
path, ZIP, heap, string, terminal ANSI, and explicit UTF-8/UTF-16 conversion
utilities (no `*A`/`*W` or implicit ACP exports).

**Custom Map Level Loader** — The private Custom Maps Module that reads the
values to be changed, installs a Behavior Plan, and restores the previous values
if loading fails or ends. It does not own menu state, files, or user messages.

**Built-in Gameplay Tweaks** — Configurable game corrections and their Virtools
script bindings.

**Built-in Game Event Hooks** — Adapters from retail script and menu transitions
to Mod lifecycle and gameplay callbacks. They do not own tweak state.

**Engine Hook Lifecycle** — Private transactional ownership of SDL/Win32 input,
Object Load, Physicalize, and render interception for one Runtime Context.
Virtual-table patches share low-level Win32 page querying
(`VTablePatchWin32PageQuery.h`) while keeping upper-layer committed, protection,
whole-range, and `AllocationBase` checks plus runtime-specific `Remove()`
recovery/keepalive semantics intact. Input virtual-table changes preserve
original methods and restore only slots still owned by BML+. Object Load and
Physicalize use CK Behavior prototypes; retail Win32 keeps the original
`CKIpionManager` physics post-process hook boundary. Render skipping and
widescreen adjustment use CK2 render options. Failed teardown retains the
Runtime Context while callbacks still refer to it.

**Runtime Diagnostics** — `Updater.exe doctor` reports installation and process
requirements before BML+ loads. The private `bml system` command reports live
CK, renderer, font, IME, Hook, Mod, and AngelScript state without publishing a
new Mod API or exposing full user paths. Immutable runtime hashes and path
compatibility form a cached install fingerprint; live state is captured into a
typed snapshot before a separate formatter creates command output.

**Game Phase** — Private Front End, Transitioning, Active Level, or
Paused Level state, owned by Runtime Context and queried through its existing
state getters.
Post-event callbacks see the new phase; pre-event callbacks see the phase being
left. A Virtools world reset returns to Front End.

**CK Time Interface** — The `bml.time` read-only interface to CKTimeManager
millisecond clocks and its wrapping 32-bit main tick count. It does not own a
second timer or the Speedrun elapsed time.

## UI and input

**UI Automation Session** — A test-only cross-process exchange between Player
and one visible UI runner. Player publishes a numbered checkpoint; the runner
performs the requested input or capture and acknowledges that checkpoint. Logs
are diagnostic, never the synchronization mechanism.

**UI Automation Journey** — One independently runnable Player scenario under
tests/ui/player/journeys/. Its descriptor selects the same source for the build
and runner. The user-facing action must pass through visible UI or native input;
fixtures may prepare data but cannot perform the action being tested.

**Overlay Platform Input** — The SDL event observer for ImGui's platform
backend. It copies deferred text payloads and submits them on the game thread.
Player owns event polling; observing input preserves the game's event stream.

**Script ImGui Ownership** — Tracks ImGui interaction created by each Script
Mod call. Script window ids include the owning Mod identity while preserving
the requested visible title, so equal names from different Mods remain
independent. It releases only that Mod's remaining interaction state on
unload; the shared ImGui context belongs to Overlay.

**ImGui Callback Recovery** — Captures ImGui stack depths before each Mod
callback and restores unbalanced windows, styles, ids, and related stacks
before the next Mod runs. Native and Script callbacks share the same recovery
mechanism; recovery contains a failed Mod without replacing normal balanced
window lifecycle.

**IME Runtime** — Mirrors platform composition state and publishes immutable,
revisioned frames. The Windows implementation retains IMM32 composition and a
UI-less TSF candidate sink; the SDL implementation mirrors text-editing events.
Composition clears on commit, cancellation, focus loss, or detachment. Native
IME state remains separate from presentation and character submission.

**IME Presentation** — Draws the Windows in-game composition and candidate rail
in windowed and exclusive full-screen modes; other SDL platforms can retain
the system-native candidate window. Console may reserve the row
below its command bar; other text fields use their caret and viewport. It owns
measurement, layout, and drawing, not native IME state or character submission.

**ANSI Text** — Parses terminal-style formatting and prepares reusable
font-aware wrapped layouts for Console drawing. Opacity and palette can vary
without repeating line layout.

**Built-in UI Font Runtime** — Resolves the configured ImGui font profile,
fallback order, coverage, and live atlas replacement for loader-owned text.
Independent Native Mod fonts remain untouched. The font command is its user
interface.

**CK2 ImGui Renderer Backend** — Owns renderer capability discovery and ImGui
texture transfer. It observes the active CK driver limits, copies through the
actual system-surface pitch and channel masks, and backs off repeated failures;
Overlay does not recreate these backend decisions.

**Game Font Catalog** — Resolves retail menu font names to indices created by
the current world. It is separate from the ImGui font atlas.

**Legacy GUI Text** — The private style registry for BML::Gui::Text sprites
backed by engine-managed platform font faces. It is separate from both ImGui and retail menu
fonts. See [font domain decision](docs/adr/0001-separate-font-domains.md).

## Behavior and engine access

**Behavior Authoring** — The public C function table and its C++ and
AngelScript authoring layers. An owner-scoped Session configures Blocks from
registered Prototypes, runs them as Calls, Tasks, or Instances, and builds
graph Edits for Patches and Plans. Sessions survive world reset; world-bound
objects and callbacks do not. The C, C++, and script layers use one native
implementation: the C++ facade encodes calls into the C table, and the
AngelScript layer projects that facade without including a Loader Behavior or
facade Detail header. Text in the function table is UTF-8. The shared CK text adapter
converts at calls into retail Virtools, where CK uses the active code page.
SDL uses UTF-8 at the CK boundary as well. Native Mods use the versioned C
Mod protocol; their C++ authoring wrappers remain inside each Mod.

**Behavior Plan Instance** — A revisioned view of one Plan installation in a
world. Symbolic Nodes and Ports can be resolved to checked Object References or
read and written through the installed parameter relation. World reset,
replacement, disable, or rebuild invalidates an older view; no CK pointer is
kept alive for the caller.

**Behavior Runtime** — The private CK adapter that instantiates a configured
Block as a real CKBehavior, executes it, captures Frames, and completes its
lifecycle at safe points. It does not own top-level Script roots or graph
mutation. Loader features reach it only through Sessions; the legacy APIs that
hand a raw CKBehavior to their caller use a loader-only unmanaged create that
no Run tracks. The CK2 primitives under it and under graph edits emulate the
lifecycle messages CK2 never sends on its own, return an exact inverse for
each graph change, and read the delayed-link state directly. Those facts come
from the Ballanced CK2 source unless retail CK2.dll is observed to differ.
Private implementation types live in BML::Behavior::Internal.
BML-created Blocks, Script roots, Nodes, and Links are ordinary CK objects;
Sessions, Scripts, and installation journals own their lifetimes. CK's dynamic
flag filters dependencies, not BML ownership: retail dynamic IOs and Links can
exclude unrelated objects from a mixed dependency batch. Edits to existing
dynamic game Blocks retain their native policy. Deleting a Script owner or
Scene retains a surviving root for safe-point retirement; deleting an edited
graph also retains its journal until surviving owned objects have retired.
CK2-owned array storage stays in CK2's allocator: use native operations or
in-place edits, never inline SDK mutators that reallocate it in BML's CRT.

**Behavior Graph Authoring** — Script owns a top-level root; Graph captures an
immutable snapshot; Edit describes symbolic changes; LiveNode and LiveSlot
provide checked game-thread live state, activation, and parameter slot access
(`ReadNodeState`, `ActivateNode`, `ReadSlotValue`, `WriteSlotValue` on
`bml.behavior.v2` 2.1). Patch applies one exact
world, while Plan resolves rules across later worlds; both are one
installation aggregate that differs only in how its rules select graphs.
During `OnLoadScript`, an exact Patch targeting the newly loaded script's
subtree publishes synchronously while edits to unrelated or executing graphs
defer to the next safe point.
Installation and restoration are checked and atomic for each requested change;
rejected or partially restored work remains visible as explicit status.
Inside the loader an Edit is one symbolic Program, checked without a world. It
resolves against a graph Snapshot into Ops, and a Transaction applies them
while journaling their inverses, so a rejected step undoes the applied prefix
in reverse and reports any conflict. A Hook Block is a Block that runs a Mod
callback on each activation it receives: Session::SpawnIn returns the Instance
that owns it, and a Patch splices it into the graph. Closing the Instance
stops the callback at once and removes the Block at a later safe point. Only
the placed Block is bound to the callback; a copied or reloaded one passes its
activations through. A Patch that a later active Patch still builds on cannot
close before it.

**Graph Pattern** — A serializable structural selector inside an Edit. It
matches observable Nodes, Ports, Links, and bounded paths without retaining a
live Graph or an author callback.

**Named Building Block Adapters** — Header-only definitions under
include/BML/Behavior/Blocks/ for known retail Prototypes and their parameters.
They provide configuration, not a second Runtime.

**Physics Force** — The private target-indexed owner of persistent Physics
Force Instances. It retains the same Instance through Create and Shutdown,
handles pending callbacks, and retires deleted targets safely.

**Object References** — BML::ObjectRefs issues and resolves opaque
BML_ObjectRef values across the C and script seams. It observes CK deletion and
world reset, rejecting stale identities. Destruction without CK notification is
outside what it can observe.

The `bml.engine` 1.1 camera FOV override records the writer's activation and
the last value applied to a checked camera. When that activation retires, the
host restores the supplied baseline if the camera still has the recorded FOV.

**Script Engine Calls** — The private script convenience calls that run Blocks
on the Loader's `"BML"` Behavior Session. They exist only with script support
and share the Behavior Runtime used by the owner-scoped authoring projection.

## Source ownership

- src/BML.cpp composes the loader; src/Loader/LoaderServices.* owns host-side
  runtime services and `BML.cfg`; src/Gameplay/GameplayTypeRegistry.* owns
  registered gameplay ball, floor, and modul types.
- `src/Loader/ModLoader.*` owns Mod discovery, invocation, and lifecycle;
  `src/Loader/ModResourceRegistry.*` and `src/Loader/ModCallFrame.*` own
  non-blocking activation capabilities, registration leases, unified retirement,
  and TLS reentrancy frames; `src/Loader/ModDataPathRegistry.*` owns
  `CKPathManager` search-path registration, refcounting, and priority-preserving
  updates; `ModContext.*` owns runtime services, `StartRuntime()`/`StopRuntime()`,
  and private host/script adapters; `ModManager.*` connects both to CK manager
  lifecycle (retaining the renderer if runtime stop fails).
- src/Api/ adapts public BML interfaces to private implementations, including
  `EventRegistry.*` and `EventApi.*` for the unified `bml.event` host registry.
  src/Api/Behavior/ holds the Behavior C table and the Codec that reads and
  writes its records.
- src/Engine/ holds the shared CK text and DataArray adapters used by the native
  interfaces and script bindings.
- `src/AngelScript/` owns the CKAngelScript extension (`ScriptExtensionState`
  per engine/host, retryable `RemoveConfigGroup` teardown, and modular domain
  binding units under `src/AngelScript/Bindings/`), explicit Context/Frame
  script views (`ctx.Engine()`, `ctx.Physics()`, `ctx.Text()`, `ctx.Behavior()`,
  `frame.Bui()`), `ScriptEngineCalls`, and hot-reload candidate staging,
  state-hook isolation, placeholder promotion, and atomic batch rollback.
  Candidate preparation and disposal use CKAngelScript's per-engine garbage
  collection suppression so pending destructors in live Mods cannot run during
  validation. A runtime without that capability rejects preflight before compilation.
  Per-owner Behavior authoring remains a client of the public facade without
  including internal Loader Behavior or Detail headers. When built with
  `BML_WITH_ANGELSCRIPT=OFF`, `AngelScriptBindingsDisabled.cpp` supplies the
  compiled no-op boundary.
- src/Behavior/ owns Sessions, Prototypes, graph authoring, live node/slot
  access, and Runtime. Core/ holds Status, values, parameters,
  and layouts; Engine/ the CK2 primitives; Edit/ the Program, Ops, and
  Transaction; Install/ the Patch and Plan aggregate and Script selection.
  src/Behavior/Blocks/ holds private implementations tied to individual BBs.
- src/Console/, src/HUD/, src/CustomMaps/, src/Gameplay/, and src/ModMenu/
  own their named built-in features.
- src/UI/ owns shared Overlay, input, text, fonts, and IME infrastructure.
- src/Config/, src/DataShare/, src/Imc/, src/Logging/, src/Hooks/,
  src/AngelScript/, and src/Utils/ keep their respective supporting code local.
- tests/unit/ groups in-process tests by domain. tests/abi/, tests/codegen/,
  and tests/sdk/ check public headers, generators, and installed consumers.
  tests/player/ drives gameplay acceptance; tests/ui/ owns ImGui and visible UI
  acceptance. Test-only Player automation does not live in src/UI/.
