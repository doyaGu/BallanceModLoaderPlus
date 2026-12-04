# Which native API to use

Use the C++ wrappers over the versioned C tables for native authoring. They are
local to your Mod, so normal C++ values and virtual overrides do not cross the
module boundary. C11 callers use the same `.h` tables directly. There is one
loader state and one set of host services shared with scripts.

| Need | Use |
| --- | --- |
| Identity, lifecycle, frame hooks | `Mod.h/.hpp`, `Instance` (`OnLoad`/`OnUnload`/`OnProcess`/`OnRender`), immutable `Definition` |
| Game, engine, config, command, and GUI draw events | `Events.hpp` (`ctx.Events().On*` / `OnGUI`, or optional `Instance::OnGUI`) |
| Log, directory, Mod query, packaged resource | BML::Context |
| Typed configuration and menu editor metadata | Config::View / Property |
| One-shot/loop/finite timer | `Timer::Handle` / `BML::Scoped<Timer::Handle>`; explicit ms/ticks |
| Keyboard, mouse, controller, counted blocking | `Input::View` / `Input::Block` (or `ScopedBlock`), RAW for original queries |
| Console command and completion | `Command::Handle` / `BML::Scoped<Command::Handle>` |
| Checked object identity and scene state | Scene.h/.hpp (`ctx.Scene()`) and existing ObjectRef |
| Game, cheat, highscore, energy, level data | Gameplay.h/.hpp (`ctx.Gameplay()`) |
| CK clock/tick and speedrun timer | Time.h/.hpp (`ctx.Time()`) and Speedrun.h/.hpp (`ctx.Speedrun()`) |
| Load-time ball/floor/module registration | Gameplay definitions via `ctx.Gameplay()` |
| One pending Render skip / widescreen correction | `ctx.Scene().SkipNextRender()` / `ctx.Scene().SetWidescreenAdjustment(...)` |
| Initial conditions / object visibility | `ctx.Scene().SetIC` / `RestoreIC` / `Show` |
| Messages, built-in HUD, overrides, and capture state | `HUD.hpp` (`ctx.HUD()`) or pure C `UI.h` |
| Built-in menus and Mod details pages | `Menu.hpp` (`ctx.Menu()`) or pure C `ModMenu.h` |
| Ballance-style immediate UI (inside `OnGUI` / menu draw) | `Bui.hpp` (`BML::Bui`); `BML::Bui::Frame&` + local Window/Page/Menu |
| Prototypes, Blocks, execution, graph editing, and checked live node/slot access | `Behavior.hpp` (`bml.behavior.v2 2.1`) and `Behavior/Blocks` |
| Direct CK objects/managers and entity attributes | `Engine.hpp` (`BML::Engine::SetAttributeInt`) + `BML::Engine`, then existing CK2 APIs |
| Direct host ImGui | ImGui.hpp + BML::ImGui |
| Advanced widget flags/callbacks | Bui/ImGui.hpp (Engine + ImGui) |
| Small named bytes shared by Mods | DataShare |
| Typed services between native and scripts | Generated IMC RPC/Topics/futures |
| Native provider's process-local C table | Interface.hpp and a declared provider dependency |
| UTF-8 filesystem/ZIP, explicit UTF-8/UTF-16, and allocation utilities | `BML.h` (`BML_*Utf8` / `BML_Utf8ToUtf16` / `BML_Utf16ToUtf8`); release with the matching `BML_Free*` family |

`BMLAll.h` is a core aggregate. Engine-dependent Blocks, Guids,
TypeConvert and raw CK/ImGui access require explicit optional targets. IMod,
IBML, ScriptHelper and their old service vtables have been removed, including private
implementations. Internal registration uses composed ModRecord values; author
Instance virtual calls stay inside the Mod.

Use IMC for ordinary inter-Mod services. A provider C table is appropriate for
native base infrastructure whose consumers can declare and retain that provider
dependency. The loader retires consumers first; caching an undeclared provider's
pointer does not establish ownership.

New calls normally return BML_OK or a negative status. C++ Result values own only
explicitly requested snapshots; event views remain borrowed. Main notification
failure stops the owner; an ordinary service error or shell exit status remains
the caller's responsibility. The old BML.h utilities retain their documented
0/1 conventions. Default engine/service operations remain game-thread-only.

See [Native API](native-mod-api.md), [migration](native-mod-migration.md),
[Behavior authoring](behavior-authoring.md), and [IMC](imc.md).
