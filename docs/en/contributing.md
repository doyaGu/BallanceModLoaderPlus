# Contributing to BML+

This guide is for contributors who build and change the BML+ loader itself. If
you want to create a mod against a released BML+ SDK, use the [native mod
guide](native-mod-api.md) or the [script mod guide](script-mod/index.md)
instead. Mod authors do not need to build this repository.

## Runtime flow

```text
BallancePlayer / Virtools CK2
            |
       BMLPlus.dll
            |
       ModManager              CK lifecycle and engine callbacks
            |
       ModContext              IBML runtime services and CK state
            |
       ModLoader               discovery, ownership, callbacks, lifecycle
        /         \
 native mods     script host   IMod callbacks / CKAngelScript callbacks
        \         /
       built-in loader features
```

`ModManager` connects the Virtools manager lifecycle to BML+. `ModContext`
is the stable `IBML` object and owns runtime services. Its private `ModLoader`
owns Mod discovery, dependency order, callback dispatch, and Mod shutdown.
Native mods enter through the installed C++ ABI; script mods enter
through the CKAngelScript host. Mods may use IMC to publish their own interfaces;
the loader does not publish a generated IMC interface.

## Development environment

BML+ is a 32-bit Windows plugin for Virtools CK2. A core development build
requires:

- Visual Studio 2019 or newer with the C++ toolchain;
- CMake 3.14 or newer;
- Python 3.10 or newer;
- Virtools SDK 2.1;
- [CKAngelScript v0.7.0](https://github.com/doyaGu/CKAngelScript/releases/tag/v0.7.0) (Win32, API 9, AngelScript 2.39.0) for script support, and
- all Git submodules from this repository.

Extract `CKAngelScript-0.7.0-virtools-windows-x86.zip` and point `CKANGELSCRIPT_ROOT` at the extracted directory. Use a fresh
build directory when upgrading to avoid cached header paths. Deploy both
`AngelScript.dll` and `BMLPlus.dll` to `BuildingBlocks`. If the engine version
differs, BML+ disables script mods and logs the reason.

Clone the repository with its submodules:

```powershell
git clone --recursive https://github.com/doyaGu/BallanceModLoaderPlus.git
cd BallanceModLoaderPlus
```

If the repository was cloned without `--recursive`, initialize the submodules
before configuring:

```powershell
git submodule update --init --recursive
```

## Configure, build, and test

Use an x86/Win32 build. A 64-bit binary cannot be loaded by Ballance Player and
cannot link against the Virtools SDK libraries.

The command below targets a multi-configuration Visual Studio generator. If
Visual Studio is not the default, pass `-G` with the installed generator name.
For Ninja, enter an x86 Native Tools environment, omit `-A Win32`, add
`-DCMAKE_BUILD_TYPE=Debug`, and use a separate build directory configured with
`-DCMAKE_BUILD_TYPE=Release` for the release build.

```powershell
cmake -S . -B build-dev `
  -A Win32 `
  -DVIRTOOLS_SDK_PATH="<path-to-Virtools-SDK-2.1>" `
  -DCKANGELSCRIPT_ROOT="<path-to-CKAngelScript>" `
  -DBML_ENABLE_ANGELSCRIPT=ON `
  -DBML_BUILD_TESTS=ON `
  -DCMAKE_INSTALL_PREFIX="<absolute-path-to-install-dev>"

cmake --build build-dev --config Debug --target BML BehaviorExecutionTest
ctest --test-dir build-dev -C Debug -R '^BehaviorExecutionTest$' --output-on-failure
```

The Debug DLL is written to `build-dev/bin/Debug/BMLPlus.dll` with Visual
Studio. A single-configuration generator writes it to
`build-dev/bin/BMLPlus.dll`. Build Release before packaging:

```powershell
cmake --build build-dev --config Release --target BML
```

To verify the installed SDK layout and its consumer helpers:

```powershell
cmake --build build-dev --config Release --target install
```

The CMake install contains `BMLConfig.cmake`, public headers, mod CMake helpers,
the IMC generator, and public Mod-author documentation. The release packager
adds the native/script templates and editor API files to that installed tree.

## Runtime validation

Choose the smallest test that observes the changed behavior:

| Change | Validation |
| --- | --- |
| Pure logic, parsing, or public headers | Build and run the affected unit or ABI test |
| Loader startup, installation, or native/script loading | Run the focused smoke script under `tests/smoke/` |
| CK lifecycle, Behavior execution, physics, or gameplay | Run the affected real-Player runner under `tests/player/` |
| Visible ImGui, input, or menu navigation | Run the affected scenario described in `tests/ui/README.md` |

Real-Player tests modify a game installation during the run and restore it
afterward. Close Player before starting one. Do not run every visible UI case
for an unrelated change; the runner commands and probe ownership are in
`tests/player/README.md` and `tests/ui/README.md`.

## Find the owner of a change

| Change | Owner | Minimum focused validation |
| --- | --- | --- |
| Plugin entry, Hook Block registration, or engine interception | `src/BML.cpp`, `src/Behavior/Blocks/HookBlock.*`, `src/Hooks/` | Win32 build plus the affected real Player scenario |
| Building Block configuration, execution, or graph insertion | `src/Behavior/Block.*`, `src/Behavior/Runtime.*`, `include/BML/Behavior/Blocks/`, `src/Api/ExecuteBB.cpp` | Focused Behavior and ABI tests, Win32 build, and affected Player test |
| CK lifecycle and callback timing | `src/Loader/ModManager.*` | Focused lifecycle tests and Player smoke test |
| Mod discovery, dependency order, callback dispatch, or Mod shutdown | `src/Loader/ModLoader.*` | Relevant loader/dependency tests and native/script smoke coverage |
| IBML services or CK runtime state | `src/Loader/ModContext.*` | Relevant service tests and native/script smoke coverage |
| HUD, menus, command bar, or built-in behavior | `src/Mods/BMLMod.*`, `src/HUD/`, `src/Console/`, `src/CustomMaps/`, `src/ModMenu/`, `src/Gameplay/`, `src/UI/` | Focused UI/service tests and Player visual/input smoke test |
| Legacy native SDK or CMake consumer behavior | `include/BML/`, `cmake/` | ABI/compile tests, template configure/build, and installed SDK check |
| IMC runtime | `src/Imc/ImcApi.cpp`, `src/Imc/ImcRuntime.*` | IMC runtime/compatibility tests and native IMC smoke test |
| Built-in interface struct or the reads behind it | `include/BML/Interface.h`, `src/Api/Interfaces.cpp`, `src/Api/BuiltinCapabilities.*` | Focused interface tests, the C ABI compile test, and native smoke test |
| Opaque CK object references at the C/script seam | `include/BML/Types.h`, `src/Api/ObjectRefs.*` | `ObjectRefsTest`, C ABI/IMC compile tests, and a Player lifecycle test when deletion timing changes |
| IMC code generator or its sample interface | `tools/imc_codegen.py`, `tests/codegen/imc/` | Generator check, compatibility test, and review of interface, lock, and header together |
| Script discovery, binding, execution, or reload | `src/AngelScript/`, `docs/api/` | Focused script tests, API stub check, and script-capable Player smoke test |
| Public docs or release layout | `docs/`, `src/CMakeLists.txt`, `scripts/Package-BMLRelease.ps1` | Both strict MkDocs builds, CMake install, and SDK stage validation |

Start with `ModManager.cpp`, then read the declarations in `IMod.h`,
`IMessageReceiver.h`, `IBML.h`, `ModLoader.h`, and `ModContext.h`. Follow
`ModLoader.cpp` for Mod lifecycle and `ModContext.cpp` for runtime services.

## Public interface rules

The legacy native C++ interfaces, including `IBML`, `IMod`, and
`IMessageReceiver`, cross the DLL boundary and are ABI-frozen for the current
release line. Do not change virtual function signatures or order, object
layout, ownership rules, or types passed across that boundary.

The `BML_*` C APIs and IMC use explicit handles, status codes, and allocation
functions. Preserve their documented ownership and compatibility rules. A new
loader capability belongs in a versioned interface struct reached through
`BML_GetInterface`; a service one Mod publishes for other Mods normally belongs
in a generated IMC interface. A provider interface registered through BML is
reserved for native base Mods that need process-local pointers and can enforce
a required Mod dependency; never introduce an ad hoc C++ ABI.

Script APIs are public source interfaces. A binding change must update the
script API reference, author documentation, and runtime smoke coverage in the
same change.

## Generated interfaces

The loader publishes no `.imc` interface of its own; the generator is for Mods.
`tests/codegen/imc/test.sample.imc` checks the generator, lock, and committed
header. The `.imc` files under `tests/smoke/` and `tests/player/` exercise runtime
interop; the provider template has its own starter interface. Runtime test
headers are generated in the build tree.

Do not edit a generated header by hand. Change the matching `.imc` file and run
the generator. For the sample interface that is:

```powershell
python tools/imc_codegen.py `
  --update-lock `
  --out-dir tests/codegen/imc/generated `
  --input tests/codegen/imc/test.sample.imc
```

Review and commit the `.imc`, `.imc.lock`, and generated header together. The
lock owns stable field and endpoint identities; do not edit its numbers by
hand. A normal BML+ build runs the generator in check mode over the sample and
fails when its committed binding is stale. The smoke interface is regenerated by
the build itself, and a lock that no longer matches its `.imc` fails that build
with the `bml_update_imc_locks` target to run.

Public Mod-author documentation is installed from CMake into
`share/BML/docs/<language>`. The release packager copies that installed tree;
do not add a second source-document copy step to the packaging script. Editor
API stubs remain under `docs/api` because they are tool inputs rather than
reader documentation.

## Change discipline

- Keep game-thread callbacks short. Do not block in `OnProcess`, `OnRender`,
  engine hooks, or game-thread IMC handlers.
- Treat borrowed CK objects as non-owning. Revalidate stored object references
  after object deletion, level changes, and CK reset.
- Do not unload a mod DLL while one of its callbacks is running.
- Use generated IMC bindings instead of hand-written payload codecs.
- Add behavior tests for observable rules. Avoid tests that only search source
  files for implementation text.
- Update English and Simplified Chinese public documentation together when the
  same public behavior is documented in both languages.

Commit titles use short imperative English, for example:

```text
Fix native mod instance cleanup
Document native mod build requirements
Reject malformed event payloads
```

Keep unrelated behavior, documentation, generated output, and cleanup changes
in separate commits when they can be reviewed independently.

## Before submitting a change

- Build Debug and Release as Win32.
- Run the relevant focused tests and the full test suite.
- Run the appropriate real Player validation for runtime-facing changes. A
  smoke run is sufficient only when process integration is the behavior under
  test; game semantics require a focused Player scenario.
- Verify generated IMC headers and locks when an interface changed.
- Build both documentation sites with strict warnings.
- Confirm that legacy native headers and exports were not changed accidentally.
- Review the final diff for unrelated local files before staging it.
