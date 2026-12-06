#!/usr/bin/env python3
"""Package a staged BML runtime, its in-tree Mods and the installed SDK for release.

For the runtime's target, <label> is <version>-<runtime>-<platform>-<architecture>:

  BMLPlus-<label>-setup.exe, .run or .pkg
      adds the Loader and the bundled Mods to an installed modular Ballance,
      or on the virtools runtime to a Ballance that runs BallancePlayer.
      The .exe needs makensis and the .pkg needs macOS; without them the setup
      is skipped, unless --require-setup is given.
  BMLPlus-<label>.zip (.tar.gz on Linux)
      the same files in one folder, with README.txt, to copy in by hand
  BMLPlus-SDK-<label>.zip
      the development kit

The payload carries ModLoader/installed-files.txt, which names its files, then
its folders deepest first and ending in a separator. Setups and the uninstallers
remove only those, so Ballance and the Mods, settings and maps that players add
stay.
"""

import argparse
import io
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tarfile
import tempfile
import zipfile

from bml import BmlError, check_abi_match, read_mod_abi_bytes
from bml_installer import angelscript_relative_path, is_allowed_runtime_path, loader_relative_path

SOURCE_DIR = Path(__file__).resolve().parents[1]
SETUP_DIR = SOURCE_DIR / "packaging/setup"
FILE_LIST = "ModLoader/installed-files.txt"
SETUP_EXTENSIONS = {"windows": ".exe", "linux": ".run", "macos": ".pkg"}
SYSTEMS = {"windows": "Windows", "linux": "Linux", "macos": "macOS"}
LINUX_MACHINES = {"x64": "x86_64|amd64", "arm64": "aarch64|arm64"}
MACOS_ARCHITECTURES = {"x64": "x86_64", "arm64": "arm64"}
PKG_IDENTIFIER = "io.github.doyagu.BallanceModLoaderPlus"
MACOS_GAME_FOLDER = "Library/Application Support/Ballance/Game"

# How to install by hand and remove BML+, by platform on the SDL runtime and
# by runtime otherwise, for README.txt.
MANUAL = {
    "windows": (
        "Copy the folders {folders} of this archive into your Ballance\n"
        "folder, the one that holds Bin\\Player.exe. The Ballance setup installs it\n"
        "into %LOCALAPPDATA%\\Programs\\Ballance.",
        "将本压缩包中的 {folders_zh} 文件夹复制到 Ballance 文件夹（包含 Bin\\Player.exe\n"
        "的文件夹，Ballance 安装程序默认安装到 %LOCALAPPDATA%\\Programs\\Ballance）。",
    ),
    "linux": (
        "Copy the folders {folders} of this archive into your Ballance\n"
        "folder, the one that holds Bin/Player. The Ballance setup installs it into\n"
        "~/.local/share/Ballance:\n"
        "\n"
        "    cp -R {command} ~/.local/share/Ballance/",
        "将本压缩包中的 {folders_zh} 文件夹复制到 Ballance 文件夹（包含 Bin/Player 的\n"
        "文件夹，Ballance 安装程序默认安装到 ~/.local/share/Ballance）。",
    ),
    "virtools": (
        "Copy the folders {folders} of this archive into your Ballance\n"
        "folder, the one that holds base.cmo and Bin\\Player.exe. Over BML+ 0.3,\n"
        "first delete its Updater: Bin\\Updater.exe, Bin\\Updater-README.txt and\n"
        "the ModLoader\\Updater folder.",
        "将本压缩包中的 {folders_zh} 文件夹复制到 Ballance 文件夹（包含 base.cmo 和\n"
        "Bin\\Player.exe 的文件夹）。覆盖 BML+ 0.3 时，先删除它的 Updater：Bin\\Updater.exe、\n"
        "Bin\\Updater-README.txt 和 ModLoader\\Updater 文件夹。",
    ),
    "macos": (
        "BML+ goes into your Ballance game folder,\n"
        "~/Library/Application Support/Ballance/Game, not into Ballance.app. In\n"
        "Terminal, in this folder, clear the download quarantine and copy it:\n"
        "\n"
        "    xattr -dr com.apple.quarantine .\n"
        "    cp -R {command} ~/Library/Application\\ Support/Ballance/Game/",
        "BML+ 安装到 Ballance 的游戏文件夹 ~/Library/Application Support/Ballance/Game，\n"
        "而不是 Ballance.app。在终端中进入本文件夹，先清除下载隔离属性再复制：\n"
        "xattr -dr com.apple.quarantine . ，然后\n"
        "cp -R {command} ~/Library/Application\\ Support/Ballance/Game/",
    ),
}
UNINSTALL = {
    "virtools": (
        "use BML+ for BallancePlayer in Settings > Apps if the setup installed\n"
        "it. Otherwise delete the files that ModLoader\\installed-files.txt lists.",
        "如果是用安装程序安装的，在“设置 > 应用”中卸载 BML+ for BallancePlayer；否则删除\n"
        "ModLoader\\installed-files.txt 中列出的文件。",
    ),
    "windows": (
        "use BML+ in Settings > Apps if the setup installed it. Otherwise\n"
        "delete the files that ModLoader\\installed-files.txt lists.",
        "如果是用安装程序安装的，在“设置 > 应用”中卸载 BML+；否则删除\n"
        "ModLoader\\installed-files.txt 中列出的文件。",
    ),
    "linux": (
        "run ModLoader/uninstall.sh in your Ballance folder.",
        "运行 Ballance 文件夹中的 ModLoader/uninstall.sh。",
    ),
    "macos": (
        "run ModLoader/uninstall.sh in your Ballance game folder:\n"
        "\n"
        "    sh ~/Library/Application\\ Support/Ballance/Game/ModLoader/uninstall.sh",
        "运行 sh ~/Library/Application\\ Support/Ballance/Game/ModLoader/uninstall.sh。",
    ),
}
# Ballance.app loads modules from the game folder from the release after 0.2.0.
REQUIREMENT = {
    "macos": (" (a release after 0.2.0)", "（0.2.0 之后的版本）"),
}
# The Ballance that BML+ needs, by runtime, for README.txt.
HOST = {
    "sdl": (
        "It needs the\nmodular variant of Ballance{requirement}, from\n"
        "https://github.com/doyaGu/Ballanced/releases; the static variant cannot load it.",
        "它需要 modular 版本的 Ballance{requirement}\n"
        "（https://github.com/doyaGu/Ballanced/releases）；static 版本无法加载它。",
    ),
    "virtools": (
        "It needs\nBallancePlayer 0.3.9 in the Bin folder of your Ballance, from\n"
        "https://github.com/doyaGu/BallancePlayer/releases; the original Player.exe\n"
        "cannot load it.",
        "它需要放在 Ballance 的 Bin 文件夹中的 BallancePlayer 0.3.9\n"
        "（https://github.com/doyaGu/BallancePlayer/releases）；原版 Player.exe 无法加载它。",
    ),
}


def valid_target(target: dict) -> bool:
    platform = target["platform"]
    architecture = target["architecture"]
    if target["runtime"] == "virtools":
        return (platform, architecture) == ("windows", "x86")
    return (target["runtime"] == "sdl" and platform in {"windows", "linux", "macos"}
            and architecture in {"x86", "x64", "arm64"}
            and (architecture != "x86" or platform == "windows"))


def validate_dll(stream, architecture: str, name: str) -> None:
    dos = stream.read(64)
    if len(dos) != 64 or dos[:2] != b"MZ":
        raise ValueError(f"Invalid PE binary: {name}")
    offset, = struct.unpack_from("<I", dos, 0x3c)
    if offset < len(dos):
        raise ValueError(f"Invalid PE binary: {name}")
    stream.seek(offset)
    header = stream.read(26)
    if len(header) != 26 or header[:4] != b"PE\0\0":
        raise ValueError(f"Invalid PE binary: {name}")
    machine, = struct.unpack_from("<H", header, 4)
    flags, magic = struct.unpack_from("<HH", header, 22)
    expected = {"x86": (0x14c, 0x10b), "x64": (0x8664, 0x20b), "arm64": (0xaa64, 0x20b)}
    if (machine, magic) != expected[architecture] or not flags & 0x2000:
        raise ValueError(f"PE binary does not match {architecture} target: {name}")


def package_source(path: Path, stage: Path, selected: dict, target: dict) -> Path:
    """Returns the file to package for path, the library a Linux SONAME link names."""
    if not path.is_symlink():
        if target["platform"] == "windows" and path.suffix.lower() == ".dll":
            with path.open("rb") as binary:
                validate_dll(binary, target["architecture"], path.name)
        return path
    if (target["platform"] != "linux" or path.parent != stage / "Bin"
            or not re.fullmatch(r"[^/]+\.so(?:\.[0-9]+)*", path.name)):
        raise ValueError(f"Stage contains an unsupported symlink: {path}")
    try:
        source = path.resolve(strict=True)
    except (OSError, RuntimeError) as error:
        raise ValueError(f"SONAME link does not resolve to a packaged library: {path}") from error
    if (source.parent != path.parent or selected.get(f"Bin/{source.name}") != source
            or not re.fullmatch(r"[^/]+\.so(?:\.[0-9]+)*", source.name)):
        raise ValueError(f"SONAME link does not resolve to a packaged library: {path}")
    return source


def installed_files(stage: Path, manifest: Path) -> list[Path]:
    paths = set()
    for line in manifest.read_text(encoding="utf-8").splitlines():
        if not line.strip():
            continue
        entry = Path(line)
        path = entry.parent.resolve() / entry.name
        if stage not in path.parents or not (path.is_symlink() or path.is_file()):
            raise ValueError(f"Install manifest references a missing or external file: {line}")
        paths.add(path)
    return sorted(paths)


def fill(template: str, values: dict[str, str]) -> str:
    for key, value in values.items():
        template = template.replace(f"@{key}@", value)
    unfilled = re.search(r"@[A-Z_]+@", template)
    if unfilled:
        raise ValueError(f"Unfilled template variable: {unfilled[0]}")
    return template


def write_zip(path: Path, files: dict[str, Path]) -> None:
    with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as package:
        for name, source in sorted(files.items()):
            package.write(source, name)


def tar_entry(info: tarfile.TarInfo) -> tarfile.TarInfo:
    info.uid = info.gid = 0
    info.uname = info.gname = ""
    if info.name.split("/")[-2:] == ["ModLoader", "uninstall.sh"]:
        info.mode = 0o755
    return info


def write_tar(path: Path, files: dict[str, Path]) -> None:
    with tarfile.open(path, "w:gz", format=tarfile.PAX_FORMAT) as package:
        for name, source in sorted(files.items()):
            package.add(source, name, recursive=False, filter=tar_entry)


def tree(root: Path, prefix: str = "") -> dict[str, Path]:
    return {prefix + path.relative_to(root).as_posix(): path
            for path in sorted(root.rglob("*")) if path.is_file()}


def write_payload(folder: Path, files: dict[str, Path], separator: str) -> None:
    """Copies files into folder and lists them in its installed-files.txt."""
    folders = set()
    for name, source in files.items():
        destination = folder / name
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, destination)
        folders.update(parent.as_posix() for parent in Path(name).parents if parent != Path("."))
    folders.add(Path(FILE_LIST).parent.as_posix())
    deepest_first = sorted(folders, key=lambda name: (-name.count("/"), name))
    lines = sorted(files) + [name + "/" for name in deepest_first]
    text = "".join(line.replace("/", separator) + "\n" for line in lines)
    (folder / FILE_LIST).write_bytes(text.encode("utf-8"))


def file_version(version: str) -> str:
    numbers = re.match(r"(\d+)\.(\d+)\.(\d+)", version)
    return ".".join(numbers.groups()) + ".0" if numbers else "0.0.0.0"


def windows_setup(payload: Path, output: Path, version: str, runtime: str, makensis: str) -> None:
    environment = dict(os.environ)
    if os.name != "nt" and not any(environment.get(name) for name in ("LC_ALL", "LC_CTYPE", "LANG")):
        environment["LC_ALL"] = "C.UTF-8"  # makensis aborts without a locale
    subprocess.run([makensis, "-V2", "-WX", "-INPUTCHARSET", "UTF8", f"-DVERSION={version}",
                    f"-DFILE_VERSION={file_version(version)}", f"-DRUNTIME={runtime}", f"-DPAYLOAD_FILES={payload / '*'}",
                    f"-DOUTFILE={output}", str(SETUP_DIR / "BMLPlusSetup.nsi")], check=True, env=environment)


def linux_setup(payload: Path, output: Path, values: dict[str, str]) -> None:
    header = fill((SETUP_DIR / "BMLPlusSetup.sh.in").read_text(encoding="utf-8"), values)
    archive = output.with_name(output.name + ".tar.gz")
    write_tar(archive, tree(payload))
    with output.open("wb") as setup:
        setup.write(header.encode("utf-8"))
        setup.write(archive.read_bytes())
    archive.unlink()
    output.chmod(0o755)


def macos_setup(payload: Path, output: Path, work: Path, values: dict[str, str]) -> None:
    scripts = work / "scripts"
    resources = work / "resources"
    packages = work / "packages"
    for folder in (scripts, resources, packages):
        folder.mkdir(parents=True)
    shutil.copy2(SETUP_DIR / "macos/preinstall", scripts / "preinstall")
    (scripts / "preinstall").chmod(0o755)
    (resources / "Welcome.txt").write_text(
        fill((SETUP_DIR / "macos/Welcome.txt").read_text(encoding="utf-8"), values), encoding="utf-8")
    (work / "Distribution.xml").write_text(
        fill((SETUP_DIR / "macos/Distribution.xml.in").read_text(encoding="utf-8"), values), encoding="utf-8")
    # Extended attributes, such as a download quarantine, would install with the files.
    subprocess.run(["xattr", "-cr", str(payload)], check=True)
    subprocess.run(["pkgbuild", "--quiet", "--root", str(payload), "--install-location", "/" + MACOS_GAME_FOLDER,
                    "--scripts", str(scripts), "--identifier", PKG_IDENTIFIER, "--version", values["VERSION"],
                    str(packages / "bmlplus.pkg")], check=True)
    subprocess.run(["productbuild", "--quiet", "--distribution", str(work / "Distribution.xml"),
                    "--resources", str(resources), "--package-path", str(packages), str(output)], check=True)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--install-manifest", type=Path, required=True)
    parser.add_argument("--sdk", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--require-setup", action="store_true",
                        help="fail when the setup cannot be built on this machine")
    parser.add_argument("--makensis", default=shutil.which("makensis"),
                        help="NSIS compiler for the Windows setup (default: makensis on PATH)")
    args = parser.parse_args()
    stage, sdk, output = (path.resolve() for path in (args.stage, args.sdk, args.output))
    if any(output == root or root in output.parents for root in (stage, sdk)):
        parser.error("Output must be outside the runtime and SDK stages")

    try:
        abi_name = "ModLoader/BML.abi.json"
        abi = json.loads((stage / abi_name).read_bytes())
        sdk_abi = json.loads((sdk / "share/BML/BML.abi.json").read_bytes())
        if any(abi.get(key) != value for key, value in sdk_abi.items()):
            raise ValueError("Runtime stage and installed SDK target do not match")
        platform = abi["platform"]
        version = abi["version"]
        architecture = abi["architecture"]
        if (not valid_target(abi) or abi["host_linkage"] != "dynamic"
                or not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9.+_-]{0,127}", version)):
            raise ValueError("Expected a versioned dynamic BML runtime stage")
        runtime = {path.relative_to(stage).as_posix(): path
                   for path in installed_files(stage, args.install_manifest)}
        required = {abi_name, loader_relative_path(abi)}
        if abi["scripts"]:
            required.add(angelscript_relative_path(abi))
        if required - runtime.keys():
            raise ValueError(f"Runtime manifest is missing {', '.join(sorted(required - runtime.keys()))}")
        for name in runtime:
            if not is_allowed_runtime_path(name, abi):
                raise ValueError(f"Runtime manifest includes an unowned path: {name}")
        runtime = {name: package_source(path, stage, runtime, abi) for name, path in runtime.items()}

        development = {}
        mods = {}
        for path in sdk.rglob("*"):
            if not path.is_file() or path.name == ".DS_Store":
                continue
            relative = path.relative_to(sdk)
            source = path.resolve(strict=True)
            if sdk not in source.parents:
                raise ValueError(f"SDK entry points outside the installation: {relative}")
            if relative.parts[0] == "Mods":
                mods[f"ModLoader/{relative.as_posix()}"] = source
            else:
                development[relative.as_posix()] = source
        packages_list = sdk / "share/BML/mods.txt"
        modules = packages_list.read_text(encoding="utf-8").splitlines() if packages_list.is_file() else []
        if not modules:
            raise ValueError("Build and install the in-tree Mods before archiving")
        def validate_mod_binary(mod_bytes: bytes, mod_label: str) -> None:
            mod_abi = read_mod_abi_bytes(mod_bytes, mod_label, target_arch=architecture)
            check_abi_match(abi, mod_abi, mod_label, require_mod_extensions=True)
            if platform == "windows":
                validate_dll(io.BytesIO(mod_bytes), architecture, mod_label)

        for module in modules:
            path = f"ModLoader/Mods/{module}"
            if Path(module).name != module or path not in mods:
                raise ValueError(f"Mod package is missing from the SDK installation: {module}")
            if module.endswith(".zip"):
                name = f"{Path(module).stem}.bmodp"
                with zipfile.ZipFile(mods[path]) as package:
                    if name not in package.namelist():
                        raise ValueError(f"Mod archive is missing its module: {module}")
                    validate_mod_binary(package.read(name), f"{module}/{name}")
            elif not module.endswith(".bmodp"):
                raise ValueError(f"Unsupported Mod package entry: {module}")
            else:
                validate_mod_binary(mods[path].read_bytes(), module)

        label = f"{version}-{abi['runtime']}-{platform}-{architecture}"
        base = f"BMLPlus-{label}"
        setup_name = f"{base}-setup{SETUP_EXTENSIONS[platform]}"
        archive_name = f"{base}.tar.gz" if platform == "linux" else f"{base}.zip"
        sdk_name = f"BMLPlus-SDK-{label}.zip"
        files = {**runtime, **mods, "ModLoader/Licenses/BMLPlus.txt": SOURCE_DIR / "LICENSE"}
        if platform != "windows":
            files["ModLoader/uninstall.sh"] = SETUP_DIR / "uninstall.sh"
        folders = sorted({name.split("/")[0] for name in files})
        folder_names = {"folders": ", ".join(folders[:-1]) + " and " + folders[-1],
                        "folders_zh": "、".join(folders), "command": " ".join(folders)}
        runtime_kind = abi["runtime"]
        manual_key = platform if runtime_kind == "sdl" else runtime_kind
        manual, manual_zh = (text.format(**folder_names) for text in MANUAL[manual_key])
        uninstall, uninstall_zh = UNINSTALL[manual_key]
        requirement, requirement_zh = REQUIREMENT.get(platform, ("", ""))
        host, host_zh = HOST[runtime_kind]
        host, host_zh = host.format(requirement=requirement), host_zh.format(requirement=requirement_zh)
        values = {
            "VERSION": version, "LABEL": label, "SYSTEM": SYSTEMS[platform], "ARCH": architecture,
            "SETUP_NAME": setup_name, "SETUP_EXT": SETUP_EXTENSIONS[platform],
            "MACHINES": LINUX_MACHINES.get(architecture, architecture),
            "HOST_ARCHITECTURES": MACOS_ARCHITECTURES.get(architecture, architecture),
            "IDENTIFIER": PKG_IDENTIFIER, "MANUAL": manual, "MANUAL_ZH": manual_zh,
            "UNINSTALL": uninstall, "UNINSTALL_ZH": uninstall_zh,
            "HOST": host, "HOST_ZH": host_zh,
        }

        setup_reason = None
        if platform == "windows" and not args.makensis:
            setup_reason = "makensis is not installed"
        elif platform == "macos" and not (shutil.which("pkgbuild") and shutil.which("productbuild")):
            setup_reason = "pkgbuild and productbuild need macOS"
        if setup_reason and args.require_setup:
            raise ValueError(f"Cannot build {setup_name}: {setup_reason}")

        names = [archive_name, sdk_name] + ([] if setup_reason else [setup_name])
        output.mkdir(parents=True, exist_ok=True)
        if any((output / name).exists() for name in names):
            raise ValueError("Release archive already exists")
        with tempfile.TemporaryDirectory(prefix=".bml-release-", dir=output) as temporary:
            work = Path(temporary)
            payload = work / "payload"
            write_payload(payload, files, "\\" if platform == "windows" else "/")
            if platform != "windows":
                (payload / "ModLoader/uninstall.sh").chmod(0o755)

            folder = work / "archive" / base
            shutil.copytree(payload, folder)
            (folder / "README.txt").write_text(
                fill((SETUP_DIR / "README.txt.in").read_text(encoding="utf-8"), values),
                encoding="utf-8", newline="\r\n" if platform == "windows" else "\n")
            contents = tree(folder, f"{base}/")
            (write_tar if platform == "linux" else write_zip)(work / archive_name, contents)
            write_zip(work / sdk_name, development)

            if not setup_reason:
                if platform == "windows":
                    windows_setup(payload, work / setup_name, version, runtime_kind, args.makensis)
                elif platform == "linux":
                    linux_setup(payload, work / setup_name, values)
                else:
                    macos_setup(payload, work / setup_name, work / "pkg", values)
            for name in names:
                os.replace(work / name, output / name)
                print(output / name)
        if setup_reason:
            print(f"Skipped {setup_name}: {setup_reason}")
    except subprocess.CalledProcessError as error:
        parser.error(f"{Path(str(error.cmd[0])).name} failed with exit code {error.returncode}")
    except (BmlError, OSError, KeyError, ValueError, TypeError, zipfile.BadZipFile) as error:
        parser.error(str(error))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
