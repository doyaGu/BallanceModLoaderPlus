# Releasing BML+

This runbook describes BML+ 0.4.0 and the tools present in this checkout.
The dynamic targets are Ballanced SDL and BallancePlayer Win32. Win32 uses
`BML_RUNTIME=virtools` with VS 2022 `-A Win32`. Build and stage each target in
its own directories. Release packages include the target tuple in their names.
[Player acceptance](tests/player/README.md)

The [build workflow](.github/workflows/build.yml) currently runs standalone SDK,
CLI and UI framework contracts on Windows, Linux and macOS. The manually
dispatched [SDL release acceptance workflow](.github/workflows/sdl-release.yml)
builds Windows x64 and Linux x64 on matching `bml-release` self-hosted runners.
It uploads the setup, the player archive and the SDK after testing them.
The [docs workflow](.github/workflows/docs.yml)
strictly builds both languages and uploads a site artifact. Release publication
and distribution signing are separate steps.

Set `BML_RELEASE_PLAYER` on each native runner to a complete matching Player
fixture. Set `BML_RELEASE_CMAKE_PREFIX_PATH` to the CMake prefixes for its NeMo2
and SDL3 SDKs. The Windows runner needs Git Bash, Visual Studio 2022 with the x64
C++ tools and NSIS, with `makensis` on PATH, for the setup.
The Linux runner needs Ninja and usable X11 and Wayland sessions. Both need
CMake, Python, a renderer and game data. Set BML_RELEASE_CKANGELSCRIPT_ROOT to
the reviewed dual-runtime CKAngelScript checkout. The workflow builds it against
the same engine and runs SDK consumers, the release packager tests and Player
probes. It installs, updates and uninstalls the setup in a copy of the Player.
Only the BML packages are uploaded as workflow artifacts.

## Freeze the source and acceptance record

- Use one reviewed source revision and matching Ballanced/CKAngelScript baselines
  and submodules. Record compiler, configuration, platform, architecture, linkage,
  script option, engine/ImGui identities and owned dependencies.
- Match the project version in `CMakeLists.txt`, package metadata and intended
  release tag. Never move a published tag or replace published versioned assets.
- Build in a clean directory for each target. Run script-on and script-off tests,
  installed/relocated SDK consumers, in-tree Mod builds and the real Player probe.
  Cross-compilation is a build result, not a native gameplay pass.
- Record full level/reset/death/map/input/UI/per-Mod acceptance separately from
  probes. Use the [validation record](docs/en/validation.md) as a dated local
  record, not evidence that every release target is accepted.

## Native C protocol release gate

The native Mod entry is `BML_GetModInterface` (`bml.mod`, major 1). Embedded module ABI
descriptors use schema 2. Old SDL `BMLEntry`/`IMod` binaries must be migrated and rebuilt; they are not an
alternate accepted entry or retained private backend.

Preserve released C table prefixes, calling conventions, record semantics and
ownership. C++ wrappers stay inside the author module. SDK content hashes are
diagnostic; runtime/platform/architecture/linkage, Mod protocol and opted-in
engine/ImGui identities are compatibility gates. A direct extension must also
match its dependency compiler/standard-library/runtime/configuration ABI.

Build installed C11 and C++ convenience examples and Native/Interface/IMC/Script
workflow profiles. Verify that modules reuse Player's SDL and staging preserves
module bytes and signatures. Check unload failure, retained callbacks, invalid
handles, world reset, duplicate IDs and missing/incompatible embedded ABI metadata.

## Stage and package the release

Build with the selected configuration and `BML_BUILD_MODS=ON`.

```sh
cmake --build build/sdl-release --config Release --parallel
cmake --install build/sdl-release --config Release --prefix /path/to/sdk
cmake --install build/sdl-release --config Release \
  --prefix /path/to/disposable-game --component BMLRuntime
python scripts/package_sdl_release.py --stage /path/to/disposable-game \
  --install-manifest build/sdl-release/install_manifest_BMLRuntime.txt \
  --sdk /path/to/sdk --output /path/to/review-archives --require-setup
```

For `<label>` = `<version>-<runtime>-<platform>-<architecture>`, it writes:

| Package | Contents |
| --- | --- |
| `BMLPlus-<label>-setup.exe`, `.run` or `.pkg` | Adds the payload to an installed modular Ballance, or on the virtools runtime to a Ballance that runs BallancePlayer: NSIS on Windows, a self-extracting shell script on Linux, a macOS Installer package for the user's game folder |
| `BMLPlus-<label>.zip` (`.tar.gz` on Linux) | The payload in one folder of the same name, with `README.txt` |
| `BMLPlus-SDK-<label>.zip` | The SDK installation without its Mods |

The payload is the runtime component, the enabled in-tree Mod packages of the
SDK installation's `Mods` directory under `ModLoader/Mods` (each `.bmodp` embeds
its ABI metadata), `ModLoader/Licenses/BMLPlus.txt`, `ModLoader/uninstall.sh` on
Linux and macOS, and `ModLoader/installed-files.txt`. That list names the
payload's files, then its folders deepest first, ending in a separator; setups
and uninstallers remove only those. Players update by running the newer setup,
which keeps the Mods, settings and maps they added.
`--require-setup` fails when the setup cannot be built: the Windows setup needs
`makensis`, the macOS one `pkgbuild`. The same command packages a virtools stage;
its setup asks for administrator rights when the account has them and removes
the Updater of BML+ 0.3.

The runtime prefix is an isolated copy of the **matching complete Player**, with
host SDL available for macOS fixup. Keep CK2/VxMath/SDL supplied by Player. The
component manifest selects BML-owned files from that tree; never package Player,
engine libraries or user files.

Keep the SDK apart from the player packages. Test SDK relocation; preserve
POSIX executable modes, Linux load paths and macOS install names/signatures.
Perform distribution signing after build fixups. Launch a fresh unpacked runtime
on each accepted target. Do not ship user configuration as package defaults.

## Publish only the reviewed artifacts

1. A maintainer reviews the tag, release notes, target descriptors and complete
   asset set. State unverified targets explicitly.
2. Publish the immutable versioned assets and verify their download URLs. Keep
   the `/updates` namespace on Pages: the Updaters of BML+ 0.3.x read their
   signed channel there.
3. On an isolated copy of each accepted target's Player, run the setup over the
   previous release. Verify preserved Mods and configuration, executable modes,
   restart and game acceptance.

Documentation and build checks produce review artifacts. Publishing versioned
assets is a separate maintainer release step.

## Failure and recovery

Before publication, stop and correct any failed check. After publication, fix a
bad release with a new version rather than changing existing assets or tags.
