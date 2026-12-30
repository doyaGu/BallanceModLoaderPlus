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
dependencies, callback registration, native DLLs, built-in and script Mod
instances, and script reload. `Start()` activates Mods after Context and
rendering initialization; `Stop()` deactivates them before rendering teardown.
If owner cleanup cannot complete, the Loader retains the instance and DLL for a
later stop attempt instead of releasing callable code.

**Runtime Context** — The stable `ModContext : IBML` object passed to native
and script Mods. It owns CK managers and services such as Config, Command,
Behavior, IMC, DataShare, UI, directories, and logging. Its Mod queries and
dependency methods delegate to the Mod Loader; it does not keep a second Mod
registry.
Public C API calls borrow the Context for their duration. Shutdown first stops
Mods, then refuses new borrows before releasing services; an in-flight borrow
prevents final destruction.
The Loader requests owner and registration cleanup through Context operations;
it does not access Context-owned registries or locks directly.

**In-tree Native Mods** — Optional Mod Projects under `mods/`. They build against
the BML target in the same Win32 workspace but remain separate runtime DLLs;
building the loader alone does not build or install them.

**Developer Workflow** — The SDK Python interface for creating or adopting a
Mod Project, building it, starting Player, collecting diagnostics, and packaging
it. Native and Script adapters share the entry point but retain their different
build and reload rules.

**Bui** — The public C++ Interface for Ballance-styled ImGui controls and small
Window, Page, Pagination, and Menu primitives. It owns shared visual resources
and keyboard blocking, not the state of a loader feature.

**Built-in Loader Mod** — The loader-owned Mod named BML. It receives lifecycle
callbacks and forwards them to built-in features; it does not own their internal
state.

**Built-in Mod Menu** — The in-game Mod and configuration browser. Model combines
Mod metadata, Config categories, and registered Pages; Session owns navigation,
drafts, and reconciliation; Presentation owns the native-looking menu layout.
Bui::Menu owns route and Page lifecycle. An unregistered Mod still gets its
standard details and Config presentation.

**Config Property Editor** — Optional, non-persisted schema metadata attached
through `BML_GetConfigPropertyEditor` / `BML_SetConfigPropertyEditor`, keeping
the frozen IProperty vtable unchanged. It selects a Built-in Mod Menu editor
without changing the stored value type. The default follows PropertyType; the
colour editor keeps STRING storage while presenting `#RRGGBB` or `#RRGGBBAA`
through Bui. The choice editor copies an ordered set of STRING values through
the additive C interface and presents it through Bui::RadioButton; a stored
value outside that set remains available until the player chooses another.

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
Legacy files in the active Windows ANSI code page are imported once and rewritten
as UTF-8.
Automatic save requests are consumed before metadata or I/O work. A failed save
keeps unsaved values but waits for a new change or explicit flush instead of
retrying every frame.

**Mod Menu Page** — A Native or Script Mod page registered with a stable
owner-local id. Visible pages appear in the Mod details list; hidden pages are
reachable only through another page of that Mod. Bui::Menu owns the Push,
Replace, Back, and Close route history. Registration generations prevent an
old route from invoking a replacement page. The Native C ABI lives in
ModMenu.h, its C++ authoring layer in ModMenu.hpp, and Script Mod delegates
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

**Command Authoring** — The public versioned `bml.command` C Interface and its
header-only C++ facade. A registration copies descriptive metadata, retains
owner callbacks behind a checked handle, and supplies execution with explicit
arguments, pipeline input, output, and shell status. Legacy `ICommand` remains
a compatibility adapter rather than the growth path for Native Mods.

**Command Registry** — The private Built-in Console Module shared by Native C,
legacy C++, and AngelScript command adapters. It owns lookup, canonical
metadata, and enabled and hidden policy. An acquired command retains the
lifetime token supplied by its adapter through pre-callbacks, execution,
post-callbacks, or completion; removal only stops new lookup. Each adapter owns
the final release of its foreign callback state. The Shell Executor owns
parsing, expansion, pipelines, and conditional execution. Console owns shell
and command-bar commands; feature commands live in their feature Modules and
the Built-in Loader Mod composes their registration.

**Shell Editing Analysis** — The private Built-in Console Module that interprets
incomplete shell source at a caret. It owns quote context, replacement ranges,
alias-expanded command/argument roles, and typed command-head ranges shared by
completion and syntax highlighting; execution remains owned by the strict
Parser.

**DataShare Registry** — The process-wide, named byte store behind the public C
API. Handles retain store instances; queued one-shot requests carry an owning
Mod identity and are cancelled before that Mod DLL is released. The registry
owns byte values and request bookkeeping, not a typed schema or a callable Mod
service. Callback and cleanup dispatch enters the shared Mod invocation gate
before the DataShare callback lock, so owner retirement cannot race DLL unload
or invert those locks.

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
commands, and configuration.

**Built-in Custom Maps** — Map discovery, selection, preparation, and load
orchestration. Menu selection stays separate from loading, file staging, and
Behavior edits.

**Custom Map Staging** — The private Custom Maps Module that owns prepared map
files and their directories. It first stages under the game `Bin` directory and
passes CK an ASCII relative path, falling back to an exactly representable ACP
or 8.3 path only when necessary. It tracks pending, loaded, and retained files;
the load orchestrator reports the outcome without receiving cleanup ownership.
A successful map remains staged until that level ends, while failed deletion is
kept for a later cleanup attempt.

**Custom Map Level Loader** — The private Custom Maps Module that reads the
values to be changed, commits a Behavior Patch, and restores the previous values
if loading fails or ends. It does not own menu state, files, or user messages.

**Built-in Gameplay Tweaks** — Configurable game corrections and their Virtools
script bindings.

**Built-in Game Event Hooks** — Adapters from retail script and menu transitions
to Mod lifecycle and gameplay callbacks. They do not own tweak state.

**Engine Hook Lifecycle** — Private transactional ownership of Input, Physics,
Object Load, and render interception for one Runtime Context. Process-wide
patches record that Context as their owner, reject a second owner, and route
callbacks through the recorded Context. Virtual-table changes validate the
whole batch before installation and restore only slots still owned by BML+.
Optional render and physics scheduling features degrade independently; failed
teardown retains the Runtime Context rather than releasing code behind a live
callback. Process bootstrap installs the CK behavior-prototype interception
outside `DllMain`'s loader-lock initialization path.
Widescreen correction hooks `UpdateProjection` and updates the native matrix
cache, device projection, viewport, and 2D roots together. Option changes
invalidate the owned Context's projection; no per-frame device override is used.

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

**Overlay Platform Input** — The Win32 window adapter for ImGui's platform
backend. It observes the Player window tree and IME messages, but submits
ordinary input only from the backend window. Its narrow queue hook recovers
IME-consumed Tab navigation without rewriting or consuming the original
message. The ImGui Win32 backend alone submits committed characters.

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

**IME Runtime** — Mirrors composition through IMM32 and obtains modern
candidate state and control through a UI-less TSF sink. It publishes immutable,
revisioned frames and clears stale state on composition, focus, or lifecycle
changes. It never draws ImGui or submits text.

**IME Presentation** — Draws one in-game composition and candidate rail in
windowed and true exclusive full-screen modes. Console may reserve the row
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
backed by Windows font faces. It is separate from both ImGui and retail menu
fonts. See [font domain decision](docs/adr/0001-separate-font-domains.md).

## Behavior and engine access

**Behavior Authoring** — The 0.3.15 SDK uses the 85-entry
`bml.behavior` 2.0 table. Major 1 has a different layout, so the Loader
rejects that request. `bml.behavior.context` supplies the credential for a
registered Mod and converts CK IDs to and from checked object references.
Native callers use `BML::Context(this).Behavior()` and scripts use
`ctx.Behavior()` through the same C++ SDK.

**Behavior Runtime** — Block and Graph descriptions have value semantics.
Call executes synchronously. Start runs the first step immediately and returns
a Task for observation or cancellation. Spawn creates a shared Instance.
Each run belongs to its Mod generation. The Loader retires live executions,
subscriptions and graph changes before releasing that generation.

**Graph Editing** — Inspect captures a graph snapshot. An Edit describes
changes, and a committed Patch controls their lifetime. Replacement checks
all roots and port dependencies before mutation. Hook callbacks are disabled
before restoration, which can be retried at a lifecycle safe point.
The engine entry points receive CK deletion notifications before the public
object-reference store invalidates its handles.

**Named Building Blocks** — C and C++ recipes under `include/BML/BB/`
use the generic Behavior table. New ordinary recipes require no new slot.

**Physics Force** — The private target-indexed owner of persistent Physics
Force Instances. It retains the same Instance through Create and Shutdown,
handles pending callbacks, and retires deleted targets safely.

**Object References** — BML::ObjectRefs issues and resolves opaque
BML_ObjectRef values across the C and script seams. It observes CK deletion and
world reset, rejecting stale identities. Destruction without CK notification is
outside what it can observe.

**ExecuteBB Adapter** — The 0.3.x exports preserve the existing argument
types and ownership conventions. Their implementations use the Loader's
Behavior service. Raw created nodes belong to the CK graph. ScriptHelper
remains available to existing Mods.

## Source ownership

- src/BML.cpp composes the loader; src/Mods/ contains its bundled Mods.
- src/Loader/ModLoader.* owns Mod discovery, invocation, and lifecycle;
  ModContext.* owns the runtime services and IBML entry point; ModManager.*
  connects both to CK manager lifecycle.
- src/Api/ adapts public BML interfaces to private implementations.
- src/Behavior/ owns the function table, graph editing, execution, named
  block support and ScriptHelper. Engine/ contains CK graph primitives.
- src/Console/, src/HUD/, src/CustomMaps/, src/Gameplay/, and src/ModMenu/
  own their named built-in features.
- src/UI/ owns shared Overlay, input, text, fonts, and IME infrastructure.
- src/Config/, src/DataShare/, src/Imc/, src/Logging/, src/Hooks/,
  src/AngelScript/, and src/Utils/ keep their respective supporting code local.
- tests/unit/ groups in-process tests by domain. tests/abi/, tests/codegen/,
  and tests/sdk/ check public headers, generators, and installed consumers.
  tests/player/ drives gameplay acceptance; tests/ui/ owns ImGui and visible UI
  acceptance. Test-only Player automation does not live in src/UI/.
