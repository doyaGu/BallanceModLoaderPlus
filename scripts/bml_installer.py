#!/usr/bin/env python3
"""Universal installer for BallanceModLoaderPlus (BML+).

Installs, upgrades, inspects, diagnoses, and uninstalls BML+ across:
  - macOS .app bundles (Ballance.app)
  - Standard Ballance directories (Bin/Player[.exe])
  - Flat Ballance directories (Player[.exe] + base.cmo)

Supports release archives (BMLPlus-Runtime-*.zip / BMLPlus-Mods-*.zip),
staged runtime directories, and CMake build trees (--build-dir).
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass, field
from datetime import datetime, timezone
import hashlib
import importlib.util
import json
import locale
import os
from pathlib import Path
import platform
import re
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
from typing import Any
import zipfile


INSTALL_MANIFEST_REL = "ModLoader/.bml-install-manifest.json"
ABI_DESCRIPTOR_REL = "ModLoader/BML.abi.json"
KNOWN_SUBCOMMANDS = {"install", "uninstall", "status", "doctor", "detect", "help"}

PROTECTED_HOST_EXACT = {
    "player",
    "player.exe",
    "bin/player",
    "bin/player.exe",
    "base.cmo",
    "database.tdb",
    "player.ini",
    "bin/player.ini",
    "player.log",
    "bin/player.log",
}
PROTECTED_HOST_DIRS = (
    "textures/",
    "sounds/",
    "text/",
    "3d entities/",
    "renderengines/",
    "plugins/",
)
PROTECTED_HOST_LIB_PREFIXES = (
    "ck2",
    "libck2",
    "vxmath",
    "libvxmath",
    "sdl3",
    "libsdl3",
    "player",
)
PRESERVED_USER_DIRS = (
    "ModLoader/Configs",
    "ModLoader/Maps",
    "ModLoader/Mods",
    "ModLoader/Themes",
    "ModLoader/Trails",
    "ModLoader/Updater",
)
MACHO_MAGICS = {
    0xFEEDFACE,
    0xCEFAEDFE,
    0xFEEDFACF,
    0xCFFAEDFE,
    0xCAFEBABE,
    0xBEBAFECA,
    0xCAFEBABF,
    0xBFBAFECA,
}


class InstallerError(RuntimeError):
    """User-facing installer error with actionable context."""


@dataclass(frozen=True)
class BinaryInfo:
    platform: str
    architectures: tuple[str, ...]
    is_executable: bool
    is_shared_library: bool

    def matches(self, expected_platform: str, expected_arch: str, executable: bool) -> bool:
        if self.platform != expected_platform:
            return False
        if expected_arch not in self.architectures:
            return False
        return self.is_executable if executable else self.is_shared_library


@dataclass(frozen=True)
class TargetInstallation:
    layout: str  # "macos-app" | "standard" | "flat"
    input_path: Path
    game_root: Path
    player_path: Path
    bin_dir: Path
    bundle_root: Path | None = None
    player_binary: BinaryInfo | None = None
    has_assets: bool = False


@dataclass
class StagedPayload:
    abi: dict[str, Any]
    runtime_files: dict[str, Path] = field(default_factory=dict)
    mod_files: dict[str, Path] = field(default_factory=dict)
    map_files: dict[str, Path] = field(default_factory=dict)
    mod_packages: list[str] = field(default_factory=list)
    runtime_source: str = ""
    mods_source: str = ""


def decode_output(data: bytes | None) -> str:
    if not data:
        return ""
    try:
        return data.decode("utf-8")
    except UnicodeDecodeError:
        return data.decode(locale.getpreferredencoding(False), errors="replace")


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        while True:
            chunk = stream.read(65536)
            if not chunk:
                break
            digest.update(chunk)
    return digest.hexdigest()


def is_inside(path: Path, root: Path) -> bool:
    try:
        common = Path(os.path.commonpath([path, root]))
    except ValueError:
        return False
    return os.path.normcase(str(common)) == os.path.normcase(str(root))


def host_platform_and_arch() -> tuple[str | None, str | None]:
    plat = {"win32": "windows", "linux": "linux", "darwin": "macos"}.get(sys.platform)
    arch = {
        "amd64": "x64",
        "x86_64": "x64",
        "aarch64": "arm64",
        "arm64": "arm64",
        "x86": "x86",
        "i386": "x86",
        "i686": "x86",
    }.get(platform.machine().lower())
    return plat, arch


def read_json(path: Path) -> dict[str, Any]:
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        raise InstallerError(f"Failed to read JSON file {path}: {error}") from error
    if not isinstance(value, dict):
        raise InstallerError(f"Expected a JSON object in {path}")
    return value


def atomic_write_bytes(path: Path, data: bytes, mode: int = 0o644) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp = tempfile.mkstemp(prefix=f".{path.name}.bml-tmp-", dir=path.parent)
    try:
        with os.fdopen(fd, "wb") as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        if os.name != "nt":
            os.chmod(tmp, mode)
        os.replace(tmp, path)
    finally:
        if os.path.exists(tmp):
            os.unlink(tmp)


def atomic_copy_file(source: Path, destination: Path, mode: int | None = None) -> None:
    destination.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp = tempfile.mkstemp(prefix=f".{destination.name}.bml-tmp-", dir=destination.parent)
    os.close(fd)
    try:
        shutil.copy2(source, tmp)
        if os.name != "nt":
            target_mode = mode if mode is not None else (0o755 if source.stat().st_mode & 0o111 else 0o644)
            os.chmod(tmp, target_mode)
        os.replace(tmp, destination)
    finally:
        if os.path.exists(tmp):
            os.unlink(tmp)


def inspect_binary_bytes(data: bytes) -> BinaryInfo | None:
    if len(data) < 28:
        return None

    # PE (Windows)
    if data[:2] == b"MZ" and len(data) >= 64:
        pe_offset, = struct.unpack_from("<I", data, 0x3C)
        if pe_offset >= 64 and pe_offset + 26 <= len(data) and data[pe_offset : pe_offset + 4] == b"PE\0\0":
            machine, = struct.unpack_from("<H", data, pe_offset + 4)
            characteristics, opt_magic = struct.unpack_from("<HH", data, pe_offset + 22)
            arch_map = {
                (0x014C, 0x010B): "x86",
                (0x8664, 0x020B): "x64",
                (0xAA64, 0x020B): "arm64",
            }
            arch = arch_map.get((machine, opt_magic))
            if not arch:
                return None
            is_dll = bool(characteristics & 0x2000)
            return BinaryInfo("windows", (arch,), is_executable=not is_dll, is_shared_library=is_dll)

    # ELF (Linux)
    if data[:4] == b"\x7fELF" and len(data) >= 20:
        elf_class = data[4]
        endian = "<" if data[5] == 1 else ">" if data[5] == 2 else ""
        if not endian or elf_class not in (1, 2):
            return None
        e_type, e_machine = struct.unpack_from(f"{endian}HH", data, 16)
        arch_map = {
            (1, 3): "x86",
            (2, 62): "x64",
            (2, 183): "arm64",
        }
        arch = arch_map.get((elf_class, e_machine))
        if not arch:
            return None
        # Position-independent executables (PIE) have e_type == ET_DYN (3) as well as shared libraries.
        return BinaryInfo(
            "linux",
            (arch,),
            is_executable=e_type in (2, 3),
            is_shared_library=e_type == 3,
        )

    # Mach-O (macOS thin & fat/universal)
    magic_be, = struct.unpack_from(">I", data, 0)
    magic_le, = struct.unpack_from("<I", data, 0)
    cpu_map = {
        0x01000007: "x64",
        0x0100000C: "arm64",
        0x00000007: "x86",
    }

    # Thin Mach-O 64-bit / 32-bit
    if magic_le in (0xFEEDFACF, 0xFEEDFACE) or magic_be in (0xFEEDFACF, 0xFEEDFACE):
        endian = "<" if magic_le in (0xFEEDFACF, 0xFEEDFACE) else ">"
        cputype, _cpusubtype, filetype = struct.unpack_from(f"{endian}III", data, 4)
        arch = cpu_map.get(cputype)
        if not arch:
            return None
        return BinaryInfo(
            "macos",
            (arch,),
            is_executable=filetype == 2,
            is_shared_library=filetype in (6, 8),
        )

    # Universal / Fat Mach-O
    if magic_be in (0xCAFEBABE, 0xCAFEBABF) and len(data) >= 8:
        nfat, = struct.unpack_from(">I", data, 4)
        entry_size = 20 if magic_be == 0xCAFEBABE else 32
        if nfat == 0 or nfat > 16 or 8 + nfat * entry_size > len(data):
            return None
        arches: list[str] = []
        is_exec = False
        is_dylib = False
        for i in range(nfat):
            entry_off = 8 + i * entry_size
            cputype, = struct.unpack_from(">I", data, entry_off)
            if magic_be == 0xCAFEBABE:
                slice_off, = struct.unpack_from(">I", data, entry_off + 8)
            else:
                slice_off, = struct.unpack_from(">Q", data, entry_off + 8)
            arch = cpu_map.get(cputype)
            if arch and arch not in arches:
                arches.append(arch)
            if slice_off + 28 <= len(data):
                sub = inspect_binary_bytes(data[slice_off : slice_off + 28])
                if sub:
                    is_exec = is_exec or sub.is_executable
                    is_dylib = is_dylib or sub.is_shared_library
        if not arches:
            return None
        return BinaryInfo("macos", tuple(arches), is_executable=is_exec, is_shared_library=is_dylib)

    return None


def inspect_binary(path: Path) -> BinaryInfo | None:
    if not path.is_file():
        return None
    try:
        with path.open("rb") as stream:
            head = stream.read(4096)
    except OSError:
        return None
    return inspect_binary_bytes(head)


def is_macho_file(path: Path) -> bool:
    if path.is_symlink() or not path.is_file():
        return False
    try:
        with path.open("rb") as stream:
            header = stream.read(4)
    except OSError:
        return False
    if len(header) < 4:
        return False
    magic, = struct.unpack(">I", header)
    return magic in MACHO_MAGICS


_BML_MODULE: Any = None


def _load_bml_module() -> Any:
    global _BML_MODULE
    if _BML_MODULE is None:
        bml_path = Path(__file__).resolve().with_name("bml.py")
        spec = importlib.util.spec_from_file_location("bml", bml_path)
        if spec is None or spec.loader is None:
            raise InstallerError(f"Cannot load sibling helper module: {bml_path}")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        _BML_MODULE = module
    return _BML_MODULE


def extract_embedded_mod_abi(data: bytes, label: str, target_arch: str | None = None) -> dict[str, Any]:
    bml_cli = _load_bml_module()
    try:
        raw = bml_cli.extract_embedded_mod_abi_bytes(data, label, target_arch=target_arch)
    except bml_cli.BmlError as error:
        raise InstallerError(str(error)) from error
    if raw is None:
        raise InstallerError(f"Native Mod '{label}' is missing its embedded ABI descriptor (.bmlabi)")
    try:
        abi = json.loads(raw.decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as error:
        raise InstallerError(f"Invalid embedded native Mod ABI JSON in '{label}': {error}") from error
    if not isinstance(abi, dict):
        raise InstallerError(f"Invalid embedded native Mod ABI descriptor in '{label}'")
    return abi


def validate_abi_descriptor(abi: dict[str, Any], label: str) -> None:
    schema = abi.get("schema")
    runtime = abi.get("runtime")
    plat = abi.get("platform")
    arch = abi.get("architecture")
    linkage = abi.get("host_linkage")
    sdk_abi = abi.get("sdk_abi", "")

    valid_target = (
        (runtime == "virtools" and (plat, arch, linkage) == ("windows", "x86", "dynamic"))
        or (
            runtime == "sdl"
            and plat in ("windows", "linux", "macos")
            and arch in ("x86", "x64", "arm64")
            and linkage in ("dynamic", "static")
            and (arch != "x86" or plat == "windows")
        )
    )
    if (
        schema not in (1, 2)
        or not valid_target
        or not isinstance(sdk_abi, str)
        or not re.fullmatch(r"[0-9a-f]{64}", sdk_abi)
    ):
        raise InstallerError(f"Invalid or unsupported BML ABI descriptor ({label})")
    if schema == 2 and (abi.get("mod_api") != "bml.mod" or abi.get("mod_api_major") != 1):
        raise InstallerError(f"Unsupported native Mod C protocol in {label}")


def check_mod_abi_compatible(runtime_abi: dict[str, Any], mod_abi: dict[str, Any], label: str) -> None:
    validate_abi_descriptor(mod_abi, label)
    if mod_abi.get("schema") != runtime_abi.get("schema"):
        raise InstallerError(
            f"Mod '{label}' ABI mismatch for 'schema': "
            f"runtime={runtime_abi.get('schema')!r}, mod={mod_abi.get('schema')!r}"
        )
    fields = (
        ("runtime", "platform", "architecture", "host_linkage", "sdk_abi", "configuration")
        if runtime_abi.get("schema") == 1
        else ("runtime", "platform", "architecture", "host_linkage", "mod_api", "mod_api_major")
    )
    for field_name in fields:
        if mod_abi.get(field_name) != runtime_abi.get(field_name):
            raise InstallerError(
                f"Mod '{label}' ABI mismatch for '{field_name}': "
                f"runtime={runtime_abi.get(field_name)!r}, mod={mod_abi.get(field_name)!r}"
            )
    if runtime_abi.get("schema") == 2:
        extensions = mod_abi.get("extensions")
        if not isinstance(extensions, dict):
            raise InstallerError(f"Mod '{label}' is missing a valid extensions object")
        available = runtime_abi.get("extension_abis", {})
        for ext_name, required in extensions.items():
            if ext_name not in ("engine", "imgui") or not isinstance(required, str) or not required:
                raise InstallerError(
                    f"Mod '{label}' contains an invalid extension requirement: {ext_name!r}"
                )
            if required != available.get(ext_name):
                raise InstallerError(
                    f"Mod '{label}' extension '{ext_name}' ABI mismatch: "
                    f"runtime={available.get(ext_name)!r}, mod={required!r}"
                )


def loader_relative_path(abi: dict[str, Any]) -> str:
    if abi["runtime"] == "virtools":
        return "BuildingBlocks/BMLPlus.dll"
    return {
        "windows": "Managers/BMLPlus.dll",
        "linux": "Managers/libBMLPlus.so",
        "macos": "Managers/libBMLPlus.dylib",
    }[abi["platform"]]


def angelscript_relative_path(abi: dict[str, Any]) -> str:
    prefix, suffix = {
        "windows": ("", ".dll"),
        "linux": ("lib", ".so"),
        "macos": ("lib", ".dylib"),
    }[abi["platform"]]
    return f"BuildingBlocks/{prefix}AngelScript{suffix}"


def updater_relative_path(abi: dict[str, Any]) -> str:
    return "Bin/Updater.exe" if abi["platform"] == "windows" else "Bin/Updater"


def is_protected_host_path(rel_posix: str) -> bool:
    lower = rel_posix.lower()
    if lower in PROTECTED_HOST_EXACT:
        return True
    if any(lower.startswith(prefix) for prefix in PROTECTED_HOST_DIRS):
        return True
    if lower.startswith("bin/") and "/" not in lower[4:]:
        name = lower[4:]
        if name.startswith(PROTECTED_HOST_LIB_PREFIXES):
            return True
    return False


def is_allowed_runtime_path(rel_posix: str, abi: dict[str, Any]) -> bool:
    if is_protected_host_path(rel_posix):
        return False
    lower = rel_posix.lower()
    if any(lower == p.lower() or lower.startswith(p.lower() + "/") for p in PRESERVED_USER_DIRS):
        return False
    if rel_posix == ABI_DESCRIPTOR_REL:
        return True
    if rel_posix.startswith(("ModLoader/Fonts/", "ModLoader/Licenses/")):
        return True
    if rel_posix in {
        loader_relative_path(abi),
        angelscript_relative_path(abi),
        updater_relative_path(abi),
    }:
        return True
    if rel_posix.startswith("Bin/") and "/" not in rel_posix[4:]:
        name = rel_posix[4:].lower()
        return name.endswith((".dll", ".dylib", ".so")) or ".so." in name
    return False


def inspect_target(raw_path: Path) -> TargetInstallation:
    path = raw_path.expanduser().resolve()
    if not path.exists():
        raise InstallerError(f"Target path does not exist: {path}")
    if not path.is_dir():
        raise InstallerError(f"Target must be a Ballance directory or macOS .app bundle: {path}")

    # 1. macOS .app bundle (accepts Ballance.app, Ballance.app/Contents, or Ballance.app/Contents/Resources)
    bundle_root: Path | None = None
    game_root: Path | None = None
    if (path / "Contents/Resources").is_dir() and (
        (path / "Contents/Info.plist").is_file() or (path / "Contents/MacOS/Player").is_file()
    ):
        bundle_root = path
        game_root = (path / "Contents/Resources").resolve()
    elif (
        path.name == "Contents"
        and (path / "Resources").is_dir()
        and ((path / "Info.plist").is_file() or (path / "MacOS/Player").is_file())
    ):
        bundle_root = path.parent.resolve()
        game_root = (path / "Resources").resolve()
    elif (
        path.name == "Resources"
        and path.parent.name == "Contents"
        and ((path.parent / "Info.plist").is_file() or (path.parent / "MacOS/Player").is_file())
    ):
        bundle_root = path.parent.parent.resolve()
        game_root = path

    if bundle_root is not None and game_root is not None:
        player_path = bundle_root / "Contents/MacOS/Player"
        if not player_path.is_file():
            raise InstallerError(f"macOS app bundle is missing Contents/MacOS/Player: {bundle_root}")
        bin_dir = game_root / "Bin"
        return TargetInstallation(
            layout="macos-app",
            input_path=path,
            game_root=game_root,
            player_path=player_path,
            bin_dir=bin_dir,
            bundle_root=bundle_root,
            player_binary=inspect_binary(player_path),
            has_assets=(game_root / "base.cmo").is_file(),
        )

    # 2. Standard or flat directory layout
    standard_candidates = [p for p in (path / "Bin/Player.exe", path / "Bin/Player") if p.is_file()]
    flat_candidates = [p for p in (path / "Player.exe", path / "Player") if p.is_file()]

    if standard_candidates and flat_candidates:
        raise InstallerError(
            f"Ambiguous Ballance layout in {path}: found Player in both Bin/ and root directory."
        )
    if len(standard_candidates) == 1:
        player_path = standard_candidates[0]
        return TargetInstallation(
            layout="standard",
            input_path=path,
            game_root=path,
            player_path=player_path,
            bin_dir=path / "Bin",
            bundle_root=None,
            player_binary=inspect_binary(player_path),
            has_assets=(path / "base.cmo").is_file(),
        )
    if len(flat_candidates) == 1:
        player_path = flat_candidates[0]
        if not (path / "base.cmo").is_file():
            raise InstallerError(
                f"Found {player_path.name} in {path}, but flat layouts require base.cmo alongside Player."
            )
        return TargetInstallation(
            layout="flat",
            input_path=path,
            game_root=path,
            player_path=player_path,
            bin_dir=path,
            bundle_root=None,
            player_binary=inspect_binary(player_path),
            has_assets=True,
        )

    raise InstallerError(
        f"Could not find a Ballance installation at {path}. "
        "Expected Ballance.app (macOS bundle), Bin/Player[.exe] (standard), or Player[.exe] + base.cmo (flat)."
    )


def detect_installations(extra_roots: list[Path] | None = None) -> list[TargetInstallation]:
    candidates: list[Path] = []
    env_root = os.environ.get("BML_BALLANCE_ROOT")
    if env_root:
        candidates.append(Path(env_root))
    if extra_roots:
        candidates.extend(extra_roots)

    home = Path.home()
    if sys.platform == "darwin":
        candidates.extend(
            [
                Path("/Applications/Ballance.app"),
                home / "Applications/Ballance.app",
                home / "Games/Ballance.app",
                home / "Games/Ballance",
                home / "Desktop/Ballance.app",
            ]
        )
    elif sys.platform == "win32":
        candidates.extend(
            [
                home / "Games/Ballance",
                Path("C:/Games/Ballance"),
                Path("C:/Program Files/Ballance"),
                Path("C:/Program Files (x86)/Ballance"),
            ]
        )
    else:
        candidates.extend(
            [
                home / "Games/Ballance",
                home / ".local/share/Ballance",
                Path("/opt/Ballance"),
            ]
        )

    found: list[TargetInstallation] = []
    seen_roots: set[str] = set()
    for candidate in candidates:
        try:
            if not candidate.exists():
                continue
            target = inspect_target(candidate)
        except (InstallerError, OSError):
            continue
        key = os.path.normcase(str(target.game_root.resolve()))
        if key not in seen_roots:
            seen_roots.add(key)
            found.append(target)
    return found


def player_is_running() -> bool:
    if os.name != "nt":
        ps = shutil.which("ps")
        if not ps:
            return False
        result = subprocess.run([ps, "-A", "-o", "comm="], capture_output=True, check=False)
        if result.returncode != 0:
            return False
        output = decode_output(result.stdout)
        return any(Path(line.strip()).name in ("Player", "Player.exe") for line in output.splitlines() if line.strip())

    tasklist = shutil.which("tasklist")
    if not tasklist:
        return False
    result = subprocess.run([tasklist, "/FI", "IMAGENAME eq Player.exe", "/NH"], capture_output=True, check=False)
    return result.returncode == 0 and "Player.exe" in decode_output(result.stdout)


def safe_extract_zip(archive_path: Path, destination: Path) -> list[Path]:
    destination.mkdir(parents=True, exist_ok=True)
    resolved_dest = destination.resolve()
    extracted: list[Path] = []
    try:
        with zipfile.ZipFile(archive_path, "r") as zf:
            for info in zf.infolist():
                if info.is_dir():
                    continue
                # Reject symlinks stored inside ZIP archives.
                unix_mode = info.external_attr >> 16
                if stat.S_ISLNK(unix_mode):
                    raise InstallerError(f"Archive contains an unsupported symlink entry: {info.filename}")
                raw_name = info.filename.replace("\\", "/")
                if raw_name.startswith("/") or ".." in Path(raw_name).parts or ":" in raw_name:
                    raise InstallerError(f"Archive contains an unsafe path: {info.filename}")
                target_path = (resolved_dest / raw_name).resolve()
                if not is_inside(target_path, resolved_dest):
                    raise InstallerError(f"Archive entry escapes extraction root: {info.filename}")
                target_path.parent.mkdir(parents=True, exist_ok=True)
                with zf.open(info, "r") as src, target_path.open("wb") as dst:
                    shutil.copyfileobj(src, dst)
                if os.name != "nt" and (unix_mode & 0o111):
                    os.chmod(target_path, 0o755)
                extracted.append(target_path)
    except zipfile.BadZipFile as error:
        raise InstallerError(f"Invalid ZIP archive {archive_path}: {error}") from error
    return extracted


def find_single_root_strip(extract_dir: Path, marker_rel: str) -> Path:
    if (extract_dir / marker_rel).is_file():
        return extract_dir
    children = [p for p in extract_dir.iterdir() if p.name != "__MACOSX" and p.name != ".DS_Store"]
    if len(children) == 1 and children[0].is_dir() and (children[0] / marker_rel).is_file():
        return children[0]
    return extract_dir


def auto_discover_runtime_zip(target: TargetInstallation, script_path: Path) -> Path | None:
    search_dirs = [Path.cwd(), script_path.parent, script_path.parent.parent]
    preferred_plat = target.player_binary.platform if target.player_binary else host_platform_and_arch()[0]
    preferred_arches = set(target.player_binary.architectures) if target.player_binary else (
        {host_platform_and_arch()[1]} if host_platform_and_arch()[1] else set()
    )

    matches: list[Path] = []
    seen: set[Path] = set()
    for directory in search_dirs:
        if not directory.is_dir():
            continue
        for candidate in sorted(directory.glob("BMLPlus-Runtime-*.zip")):
            resolved = candidate.resolve()
            if resolved in seen or not resolved.is_file():
                continue
            seen.add(resolved)
            name = resolved.name.lower()
            if preferred_plat and f"-{preferred_plat}-" not in name:
                continue
            if preferred_arches and not any(f"-{arch}-" in name for arch in preferred_arches):
                continue
            matches.append(resolved)
    if len(matches) == 1:
        return matches[0]
    if len(matches) > 1:
        # Prefer the lexicographically highest versioned archive.
        return sorted(matches)[-1]
    return None


def find_sibling_mods_zip(runtime_zip: Path) -> Path | None:
    name = runtime_zip.name
    if not name.startswith("BMLPlus-Runtime-"):
        return None
    sibling = runtime_zip.with_name("BMLPlus-Mods-" + name[len("BMLPlus-Runtime-") :])
    return sibling if sibling.is_file() else None


def stage_from_cmake_build(
    build_dir: Path,
    target: TargetInstallation,
    work_dir: Path,
    config: str | None,
    include_mods: bool,
) -> tuple[Path, Path | None]:
    build_dir = build_dir.expanduser().resolve()
    if not (build_dir / "CMakeCache.txt").is_file():
        raise InstallerError(f"Not a CMake build directory (missing CMakeCache.txt): {build_dir}")

    cmake = shutil.which("cmake")
    if not cmake:
        raise InstallerError("CMake was not found on PATH; cannot stage from --build-dir.")

    runtime_stage = work_dir / "cmake-runtime-stage"
    runtime_stage.mkdir(parents=True, exist_ok=True)

    # RelocateBMLRuntime.cmake on macOS checks that the staged prefix's Bin/ contains
    # libSDL3*.dylib from the host Player so it never bundles a second SDL3 copy.
    # Temporarily mirror the target's libSDL3*.dylib during staging, then unlink it.
    mirrored_sdl: list[Path] = []
    if sys.platform == "darwin" and target.bin_dir.is_dir():
        stage_bin = runtime_stage / "Bin"
        stage_bin.mkdir(parents=True, exist_ok=True)
        for sdl_file in target.bin_dir.glob("libSDL3*.dylib"):
            if sdl_file.is_symlink() or not sdl_file.is_file():
                continue
            mirror = stage_bin / sdl_file.name
            shutil.copy2(sdl_file, mirror)
            mirrored_sdl.append(mirror)

    cmd = [cmake, "--install", str(build_dir), "--component", "BMLRuntime", "--prefix", str(runtime_stage)]
    if config:
        cmd.extend(["--config", config])
    result = subprocess.run(cmd, capture_output=True, check=False)
    for mirror in mirrored_sdl:
        mirror.unlink(missing_ok=True)
    if result.returncode != 0:
        details = (decode_output(result.stdout) + decode_output(result.stderr)).strip()
        raise InstallerError(f"Failed to stage BMLRuntime from {build_dir}:\n{details}")

    mods_stage: Path | None = None
    if include_mods and (build_dir / "mods/cmake_install.cmake").is_file():
        mods_stage = work_dir / "cmake-mods-stage"
        mods_stage.mkdir(parents=True, exist_ok=True)
        mod_cmd = [cmake, "--install", str(build_dir / "mods"), "--prefix", str(mods_stage)]
        if config:
            mod_cmd.extend(["--config", config])
        mod_res = subprocess.run(mod_cmd, capture_output=True, check=False)
        if mod_res.returncode != 0:
            details = (decode_output(mod_res.stdout) + decode_output(mod_res.stderr)).strip()
            raise InstallerError(f"Failed to stage Mods from {build_dir / 'mods'}:\n{details}")

    return runtime_stage, mods_stage


def collect_runtime_files(stage_root: Path) -> tuple[dict[str, Any], dict[str, Path]]:
    root = find_single_root_strip(stage_root, ABI_DESCRIPTOR_REL)
    abi_path = root / ABI_DESCRIPTOR_REL
    if not abi_path.is_file():
        raise InstallerError(f"Runtime source is missing {ABI_DESCRIPTOR_REL}: {root}")
    abi = read_json(abi_path)
    validate_abi_descriptor(abi, str(abi_path))

    if abi["host_linkage"] != "dynamic":
        raise InstallerError(
            "This installer targets dynamic host builds (ModLoader + Managers/BuildingBlocks plugins). "
            f"Found host_linkage={abi['host_linkage']!r}."
        )

    files: dict[str, Path] = {}
    for candidate in sorted(root.rglob("*")):
        if candidate.name == ".DS_Store" or candidate.is_dir():
            continue
        if candidate.is_symlink():
            # Resolve symlinks that stay within the stage root (e.g. Linux SONAME links).
            resolved = candidate.resolve(strict=True)
            if not is_inside(resolved, root.resolve()):
                raise InstallerError(f"Runtime source contains external symlink: {candidate}")
            source = resolved
        else:
            source = candidate
        rel = candidate.relative_to(root).as_posix()
        if not is_allowed_runtime_path(rel, abi):
            continue
        files[rel] = source

    required = {ABI_DESCRIPTOR_REL, loader_relative_path(abi)}
    if abi.get("scripts", False):
        required.add(angelscript_relative_path(abi))
    missing = sorted(required - files.keys())
    if missing:
        raise InstallerError(f"Runtime source is missing required file(s): {', '.join(missing)}")

    return abi, files


def collect_mods_files(
    mods_source: Path,
    runtime_abi: dict[str, Any],
    work_dir: Path,
    only_mods: list[str] | None = None,
) -> tuple[dict[str, Path], list[str]]:
    mods_source = mods_source.expanduser().resolve()
    if mods_source.is_file() and mods_source.suffix.lower() == ".zip":
        extract_dir = work_dir / "mods-extract"
        safe_extract_zip(mods_source, extract_dir)
        search_root = extract_dir
    elif mods_source.is_dir():
        search_root = mods_source
    else:
        raise InstallerError(f"Mods source must be a directory or ZIP archive: {mods_source}")

    if (search_root / "ModLoader/Mods").is_dir():
        mods_root = search_root / "ModLoader/Mods"
    elif (search_root / "Mods").is_dir():
        mods_root = search_root / "Mods"
    else:
        mods_root = search_root

    only_filter = {name.lower().removesuffix(".zip").removesuffix(".bmodp") for name in (only_mods or [])}

    # Discover top-level mod entries inside mods_root.
    entries_by_stem: dict[str, list[Path]] = {}
    for child in sorted(mods_root.iterdir()):
        if child.name in (".DS_Store", "__MACOSX"):
            continue
        if child.name.endswith(".bmodp.abi.json"):
            continue
        if child.is_file() and child.suffix.lower() in (".zip", ".bmodp"):
            stem = child.stem
            if only_filter and stem.lower() not in only_filter:
                continue
            entries_by_stem.setdefault(stem.lower(), []).append(child)
        elif child.is_dir() and any(child.glob("*.mod.as")):
            stem = child.name
            if only_filter and stem.lower() not in only_filter:
                continue
            entries_by_stem.setdefault(stem.lower(), []).append(child)

    if only_filter:
        found_stems = set(entries_by_stem.keys())
        missing_requested = sorted(only_filter - found_stems)
        if missing_requested:
            raise InstallerError(f"Requested Mod(s) not found in {mods_source}: {', '.join(missing_requested)}")

    files: dict[str, Path] = {}
    packages: list[str] = []

    for stem_key in sorted(entries_by_stem.keys()):
        items = entries_by_stem[stem_key]
        # If both Foo.zip and loose Foo.bmodp exist in the same folder, prefer Foo.zip (packaged archive).
        zip_items = [item for item in items if item.is_file() and item.suffix.lower() == ".zip"]
        selected = zip_items[0] if zip_items else items[0]

        if selected.is_file() and selected.suffix.lower() == ".zip":
            mod_bin_name = f"{selected.stem}.bmodp"
            with zipfile.ZipFile(selected, "r") as zf:
                names = set(zf.namelist())
                if mod_bin_name in names:
                    mod_abi = extract_embedded_mod_abi(
                        zf.read(mod_bin_name), selected.name, target_arch=runtime_abi.get("architecture")
                    )
                    check_mod_abi_compatible(runtime_abi, mod_abi, selected.name)
            files[f"ModLoader/Mods/{selected.name}"] = selected
            packages.append(selected.name)
        elif selected.is_file() and selected.suffix.lower() == ".bmodp":
            mod_abi = extract_embedded_mod_abi(
                selected.read_bytes(), selected.name, target_arch=runtime_abi.get("architecture")
            )
            check_mod_abi_compatible(runtime_abi, mod_abi, selected.name)
            files[f"ModLoader/Mods/{selected.name}"] = selected
            packages.append(selected.name)
        elif selected.is_dir():
            for subfile in sorted(selected.rglob("*")):
                if subfile.is_file() and subfile.name != ".DS_Store":
                    rel = subfile.relative_to(mods_root).as_posix()
                    files[f"ModLoader/Mods/{rel}"] = subfile
            packages.append(selected.name)

    return files, packages


def collect_map_files(map_paths: list[Path]) -> dict[str, Path]:
    maps: dict[str, Path] = {}
    for raw in map_paths:
        path = raw.expanduser().resolve()
        if not path.exists():
            raise InstallerError(f"Map path does not exist: {path}")
        if path.is_file():
            if path.suffix.lower() not in (".nmo", ".cmo"):
                raise InstallerError(f"Unsupported map file (expected .nmo or .cmo): {path}")
            maps[f"ModLoader/Maps/{path.name}"] = path
        elif path.is_dir():
            found_any = False
            for child in sorted(path.iterdir()):
                if child.is_file() and child.suffix.lower() in (".nmo", ".cmo"):
                    maps[f"ModLoader/Maps/{child.name}"] = child
                    found_any = True
            if not found_any:
                raise InstallerError(f"No .nmo or .cmo files found in map directory: {path}")
    return maps


def validate_target_compatibility(target: TargetInstallation, abi: dict[str, Any]) -> None:
    expected_plat = abi["platform"]
    expected_arch = abi["architecture"]

    if target.layout == "macos-app" and expected_plat != "macos":
        raise InstallerError(
            f"Cannot install {expected_plat}/{expected_arch} BML+ into macOS app bundle {target.bundle_root}."
        )

    if target.player_binary is not None:
        if not target.player_binary.matches(expected_plat, expected_arch, executable=True):
            raise InstallerError(
                f"Target Player ({target.player_path}) is "
                f"{target.player_binary.platform}/{'+'.join(target.player_binary.architectures)}, "
                f"which does not match BML+ runtime {expected_plat}/{expected_arch}."
            )

    prefix, suffix = {
        "windows": ("", ".dll"),
        "linux": ("lib", ".so"),
        "macos": ("lib", ".dylib"),
    }[expected_plat]
    for core_name in ("CK2", "VxMath"):
        candidates = list(target.bin_dir.glob(f"{prefix}{core_name}*{suffix}"))
        if candidates:
            info = inspect_binary(candidates[0])
            if info is not None and not info.matches(expected_plat, expected_arch, executable=False):
                raise InstallerError(
                    f"Host engine library {candidates[0]} is "
                    f"{info.platform}/{'+'.join(info.architectures)}, "
                    f"which does not match BML+ runtime {expected_plat}/{expected_arch}."
                )


def load_install_manifest(game_root: Path) -> dict[str, Any] | None:
    manifest_path = game_root / INSTALL_MANIFEST_REL
    if not manifest_path.is_file():
        return None
    try:
        data = read_json(manifest_path)
    except InstallerError:
        return None
    if data.get("schema") != 1:
        return None
    return data


def macos_relocate_and_sign(
    target: TargetInstallation,
    macho_paths: list[Path],
    sign_identity: str,
) -> list[str]:
    notes: list[str] = []
    if sys.platform != "darwin":
        return notes
    if sign_identity.lower() in ("", "none"):
        notes.append("Skipped macOS code signing (--sign-identity=none)")
        return notes

    otool = shutil.which("otool")
    install_name_tool = shutil.which("install_name_tool")
    codesign = shutil.which("codesign")
    if not codesign:
        raise InstallerError("macOS 'codesign' tool not found; cannot sign installed binaries.")

    bin_libs = set()
    if target.bin_dir.is_dir():
        for entry in target.bin_dir.iterdir():
            if entry.name.endswith(".dylib"):
                bin_libs.add(entry.name)

    signed_count = 0
    for binary in macho_paths:
        if not is_macho_file(binary):
            continue
        if otool and install_name_tool and bin_libs:
            otool_res = subprocess.run([otool, "-L", str(binary)], capture_output=True, check=False)
            if otool_res.returncode == 0:
                changes: list[str] = []
                for line in decode_output(otool_res.stdout).splitlines()[1:]:
                    match = re.match(r"^\s+(.+?)\s+\(compatibility version ", line)
                    if not match:
                        continue
                    dep = match.group(1)
                    dep_name = Path(dep).name
                    if dep_name in bin_libs and dep != f"@rpath/{dep_name}":
                        changes.extend(["-change", dep, f"@rpath/{dep_name}"])
                if changes:
                    reloc_res = subprocess.run(
                        [install_name_tool, *changes, str(binary)], capture_output=True, check=False
                    )
                    if reloc_res.returncode != 0:
                        raise InstallerError(
                            f"Failed to relocate dylib references in {binary}: {decode_output(reloc_res.stderr).strip()}"
                        )

        sign_res = subprocess.run(
            [codesign, "--force", "--sign", sign_identity, str(binary)], capture_output=True, check=False
        )
        if sign_res.returncode != 0:
            raise InstallerError(
                f"Failed to code-sign {binary}: {decode_output(sign_res.stderr).strip()}"
            )
        signed_count += 1

    if signed_count:
        notes.append(f"Signed {signed_count} Mach-O binary(ies) with identity '{sign_identity}'")

    if target.layout == "macos-app" and target.bundle_root is not None:
        # Also ensure Contents/MacOS/Player and outer .app bundle carry a consistent valid signature.
        bundle_res = subprocess.run(
            [codesign, "--force", "--sign", sign_identity, str(target.bundle_root)],
            capture_output=True,
            check=False,
        )
        if bundle_res.returncode != 0:
            raise InstallerError(
                f"Failed to code-sign app bundle {target.bundle_root}: {decode_output(bundle_res.stderr).strip()}"
            )
        verify_res = subprocess.run(
            [codesign, "--verify", "--deep", "--strict", str(target.bundle_root)],
            capture_output=True,
            check=False,
        )
        if verify_res.returncode != 0:
            raise InstallerError(
                f"App bundle failed codesign verification after signing {target.bundle_root}: "
                f"{decode_output(verify_res.stderr).strip()}"
            )
        notes.append(f"Signed and verified macOS app bundle {target.bundle_root.name}")

    return notes


def remove_empty_parents(path: Path, stop_at: Path) -> None:
    current = path
    protected_names = {"Bin", "Managers", "BuildingBlocks", "Plugins", "RenderEngines"}
    while current != stop_at and is_inside(current, stop_at):
        if current.parent == stop_at and current.name in protected_names:
            break
        try:
            current.rmdir()
        except OSError:
            break
        current = current.parent


def compute_conflicting_mod_removals(game_root: Path, mod_files: dict[str, Path]) -> list[str]:
    """Avoid duplicate Mod loading when switching between Foo.zip and loose Foo.bmodp."""
    removals: list[str] = []
    mods_dir = game_root / "ModLoader/Mods"
    if not mods_dir.is_dir():
        return removals
    for rel in mod_files:
        if not rel.startswith("ModLoader/Mods/"):
            continue
        leaf = rel[len("ModLoader/Mods/") :]
        if "/" in leaf:
            continue
        if leaf.endswith(".zip"):
            stem = leaf[:-4]
            for stale in (f"ModLoader/Mods/{stem}.bmodp", f"ModLoader/Mods/{stem}.bmodp.abi.json"):
                if stale not in mod_files and (game_root / stale).is_file():
                    removals.append(stale)
        elif leaf.endswith(".bmodp"):
            stem = leaf[:-6]
            for stale in (f"ModLoader/Mods/{stem}.zip", f"ModLoader/Mods/{stem}.bmodp.abi.json"):
                if stale not in mod_files and (game_root / stale).is_file():
                    removals.append(stale)
    return sorted(set(removals))


def prepare_payload(
    target: TargetInstallation,
    args: argparse.Namespace,
    script_path: Path,
    work_dir: Path,
) -> StagedPayload:
    if args.runtime and args.build_dir:
        raise InstallerError("Pass either --runtime or --build-dir, not both.")

    include_mods = True
    if getattr(args, "without_mods", False):
        include_mods = False

    runtime_stage: Path
    mods_source: Path | None = Path(args.mods).expanduser().resolve() if args.mods else None
    runtime_desc = ""
    mods_desc = ""

    if args.build_dir:
        build_dir = Path(args.build_dir).expanduser().resolve()
        want_build_mods = include_mods and mods_source is None and (
            getattr(args, "with_mods", False) or bool(getattr(args, "only_mods", None))
        )
        runtime_stage, build_mods_stage = stage_from_cmake_build(
            build_dir, target, work_dir, getattr(args, "config", None), include_mods=want_build_mods
        )
        runtime_desc = f"CMake build {build_dir}"
        if mods_source is None and build_mods_stage is not None:
            mods_source = build_mods_stage
            mods_desc = f"CMake build {build_dir / 'mods'}"
    else:
        runtime_path = Path(args.runtime).expanduser().resolve() if args.runtime else auto_discover_runtime_zip(target, script_path)
        if runtime_path is None:
            raise InstallerError(
                "No BML+ runtime package found automatically. "
                "Provide --runtime <BMLPlus-Runtime-*.zip or stage dir> or --build-dir <cmake-build-dir>."
            )
        if not runtime_path.exists():
            raise InstallerError(f"Runtime path does not exist: {runtime_path}")
        if runtime_path.is_file() and runtime_path.suffix.lower() == ".zip":
            runtime_stage = work_dir / "runtime-extract"
            safe_extract_zip(runtime_path, runtime_stage)
            runtime_desc = str(runtime_path)
            if include_mods and mods_source is None:
                sibling_mods = find_sibling_mods_zip(runtime_path)
                if sibling_mods is not None:
                    mods_source = sibling_mods
                    mods_desc = str(sibling_mods)
        elif runtime_path.is_dir():
            runtime_stage = runtime_path
            runtime_desc = str(runtime_path)
        else:
            raise InstallerError(f"Unsupported runtime source (expected directory or .zip): {runtime_path}")

    abi, runtime_files = collect_runtime_files(runtime_stage)
    validate_target_compatibility(target, abi)

    mod_files: dict[str, Path] = {}
    mod_packages: list[str] = []
    if include_mods and mods_source is not None:
        mod_files, mod_packages = collect_mods_files(
            mods_source, abi, work_dir, only_mods=getattr(args, "only_mods", None)
        )
        if not mods_desc:
            mods_desc = str(mods_source)
    elif getattr(args, "with_mods", False) and not include_mods:
        raise InstallerError("Cannot combine --with-mods and --without-mods.")
    elif getattr(args, "only_mods", None) and mods_source is None:
        raise InstallerError("--only-mods requires a Mods source (--mods, sibling BMLPlus-Mods-*.zip, or --build-dir with built Mods).")

    map_files = collect_map_files([Path(p) for p in (getattr(args, "map", None) or [])])

    return StagedPayload(
        abi=abi,
        runtime_files=runtime_files,
        mod_files=mod_files,
        map_files=map_files,
        mod_packages=mod_packages,
        runtime_source=runtime_desc,
        mods_source=mods_desc,
    )


def execute_install(
    target: TargetInstallation,
    payload: StagedPayload,
    *,
    dry_run: bool = False,
    force: bool = False,
    sign_identity: str = "-",
) -> dict[str, Any]:
    if not force and player_is_running():
        raise InstallerError("Ballance Player is currently running. Close Player first (or pass --force).")

    previous_manifest = load_install_manifest(target.game_root)
    previous_runtime_paths = {
        entry["path"]
        for entry in (previous_manifest or {}).get("runtimeFiles", [])
        if isinstance(entry, dict) and isinstance(entry.get("path"), str)
    }
    previous_mod_paths = {
        entry["path"]
        for entry in (previous_manifest or {}).get("managedModFiles", [])
        if isinstance(entry, dict) and isinstance(entry.get("path"), str)
    }

    obsolete_runtime = sorted(
        rel
        for rel in (previous_runtime_paths - set(payload.runtime_files.keys()))
        if not is_protected_host_path(rel) and (target.game_root / rel).is_file()
    )
    conflicting_mods = compute_conflicting_mod_removals(target.game_root, payload.mod_files)

    all_writes: dict[str, Path] = {}
    all_writes.update(payload.runtime_files)
    all_writes.update(payload.mod_files)
    all_writes.update(payload.map_files)

    # Guard against any accidental write to protected host files.
    for rel in all_writes:
        if is_protected_host_path(rel):
            raise InstallerError(f"Refusing to overwrite protected host file: {rel}")

    action = "upgrade" if (target.game_root / ABI_DESCRIPTOR_REL).is_file() else "install"
    summary: dict[str, Any] = {
        "action": action,
        "dryRun": dry_run,
        "layout": target.layout,
        "target": str(target.bundle_root or target.game_root),
        "gameRoot": str(target.game_root),
        "player": str(target.player_path),
        "version": payload.abi.get("version", ""),
        "runtimeTarget": f"{payload.abi['runtime']}/{payload.abi['platform']}/{payload.abi['architecture']}/{payload.abi['host_linkage']}",
        "scripts": bool(payload.abi.get("scripts", False)),
        "runtimeSource": payload.runtime_source,
        "modsSource": payload.mods_source,
        "runtimeFilesCount": len(payload.runtime_files),
        "installedMods": payload.mod_packages,
        "installedMaps": sorted(Path(k).name for k in payload.map_files),
        "obsoleteFilesRemoved": obsolete_runtime + conflicting_mods,
        "notes": [],
    }

    if dry_run:
        return summary

    # Prepare rollback journal so any error restores the prior state cleanly.
    with tempfile.TemporaryDirectory(prefix="bml-install-rollback-") as rollback_tmp:
        rollback_dir = Path(rollback_tmp)
        backed_up: list[tuple[Path, Path]] = []
        created: list[Path] = []
        removed_backups: list[tuple[Path, Path]] = []

        try:
            # Ensure standard ModLoader user directories exist for out-of-the-box readiness.
            for user_dir in ("ModLoader/Mods", "ModLoader/Maps", "ModLoader/Configs"):
                (target.game_root / user_dir).mkdir(parents=True, exist_ok=True)

            # Backup and write all target files atomically.
            for index, (rel, src) in enumerate(sorted(all_writes.items())):
                dst = (target.game_root / rel).resolve()
                if not is_inside(dst, target.game_root.resolve()):
                    raise InstallerError(f"Unsafe destination path: {rel}")
                if dst.exists():
                    backup_copy = rollback_dir / f"overwrite-{index}"
                    shutil.copy2(dst, backup_copy)
                    backed_up.append((dst, backup_copy))
                else:
                    created.append(dst)

                is_exec = (
                    rel == updater_relative_path(payload.abi)
                    or rel.endswith((".dylib", ".so", ".bmodp"))
                    or ".so." in Path(rel).name
                    or (os.name != "nt" and bool(src.stat().st_mode & 0o111))
                )
                atomic_copy_file(src, dst, mode=0o755 if is_exec else 0o644)

            # Remove obsolete runtime files from previous install and conflicting duplicate mods.
            for index, rel in enumerate(obsolete_runtime + conflicting_mods):
                stale = (target.game_root / rel).resolve()
                if is_inside(stale, target.game_root.resolve()) and stale.is_file():
                    backup_copy = rollback_dir / f"remove-{index}"
                    shutil.copy2(stale, backup_copy)
                    removed_backups.append((stale, backup_copy))
                    stale.unlink()
                    remove_empty_parents(stale.parent, target.game_root)

            # Persist updated install manifest.
            managed_mod_records: dict[str, dict[str, Any]] = {}
            for rel in sorted(previous_mod_paths):
                if rel in conflicting_mods:
                    continue
                existing = target.game_root / rel
                if existing.is_file():
                    managed_mod_records[rel] = {
                        "path": rel,
                        "sha256": sha256_file(existing),
                        "size": existing.stat().st_size,
                    }
            for rel in sorted(payload.mod_files.keys()):
                installed = target.game_root / rel
                managed_mod_records[rel] = {
                    "path": rel,
                    "sha256": sha256_file(installed),
                    "size": installed.stat().st_size,
                }

            runtime_records = [
                {
                    "path": rel,
                    "sha256": sha256_file(target.game_root / rel),
                    "size": (target.game_root / rel).stat().st_size,
                }
                for rel in sorted(payload.runtime_files.keys())
            ]

            manifest_data = {
                "schema": 1,
                "installer": "bml_installer",
                "installedAt": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
                "layout": target.layout,
                "target": {
                    "version": payload.abi.get("version", ""),
                    "runtime": payload.abi["runtime"],
                    "platform": payload.abi["platform"],
                    "architecture": payload.abi["architecture"],
                    "host_linkage": payload.abi["host_linkage"],
                    "scripts": bool(payload.abi.get("scripts", False)),
                },
                "runtimeFiles": runtime_records,
                "managedModFiles": list(managed_mod_records.values()),
            }
            manifest_path = target.game_root / INSTALL_MANIFEST_REL
            if manifest_path.is_file():
                backup_copy = rollback_dir / "manifest-old"
                shutil.copy2(manifest_path, backup_copy)
                backed_up.append((manifest_path, backup_copy))
            else:
                created.append(manifest_path)
            atomic_write_bytes(
                manifest_path,
                (json.dumps(manifest_data, indent=2, ensure_ascii=False) + "\n").encode("utf-8"),
                mode=0o644,
            )

            # Relocate and sign Mach-O binaries (+ outer .app bundle) on macOS.
            if payload.abi["platform"] == "macos":
                macho_candidates = [target.game_root / rel for rel in sorted(all_writes.keys())]
                summary["notes"] = macos_relocate_and_sign(target, macho_candidates, sign_identity)
        except Exception:
            # Rollback everything we touched on failure.
            for path in reversed(created):
                if path.is_file():
                    path.unlink(missing_ok=True)
                    remove_empty_parents(path.parent, target.game_root)
            for dst, backup_copy in reversed(backed_up):
                if backup_copy.is_file():
                    atomic_copy_file(backup_copy, dst)
            for dst, backup_copy in reversed(removed_backups):
                if backup_copy.is_file():
                    atomic_copy_file(backup_copy, dst)
            raise

    return summary


def execute_uninstall(
    target: TargetInstallation,
    *,
    remove_managed_mods: bool = False,
    purge_all: bool = False,
    dry_run: bool = False,
    force: bool = False,
    sign_identity: str = "-",
) -> dict[str, Any]:
    if not force and player_is_running():
        raise InstallerError("Ballance Player is currently running. Close Player first (or pass --force).")

    manifest = load_install_manifest(target.game_root)
    files_to_remove: set[str] = set()

    if manifest is not None:
        for entry in manifest.get("runtimeFiles", []):
            rel = entry.get("path") if isinstance(entry, dict) else None
            if isinstance(rel, str) and not is_protected_host_path(rel):
                files_to_remove.add(rel)
        if remove_managed_mods:
            for entry in manifest.get("managedModFiles", []):
                rel = entry.get("path") if isinstance(entry, dict) else None
                if isinstance(rel, str) and rel.startswith("ModLoader/Mods/"):
                    files_to_remove.add(rel)
    else:
        # Fallback for manual installations without a manifest: remove well-known BML+ runtime files only.
        known_candidates = [
            "Managers/BMLPlus.dll",
            "Managers/libBMLPlus.so",
            "Managers/libBMLPlus.dylib",
            "BuildingBlocks/BMLPlus.dll",
            "BuildingBlocks/AngelScript.dll",
            "BuildingBlocks/libAngelScript.so",
            "BuildingBlocks/libAngelScript.dylib",
            "Bin/Updater",
            "Bin/Updater.exe",
            ABI_DESCRIPTOR_REL,
        ]
        for rel in known_candidates:
            if (target.game_root / rel).is_file():
                files_to_remove.add(rel)
        for managed_dir in ("ModLoader/Fonts", "ModLoader/Licenses"):
            dir_path = target.game_root / managed_dir
            if dir_path.is_dir():
                for child in dir_path.rglob("*"):
                    if child.is_file():
                        files_to_remove.add(child.relative_to(target.game_root).as_posix())

    if (target.game_root / INSTALL_MANIFEST_REL).is_file():
        files_to_remove.add(INSTALL_MANIFEST_REL)

    existing_to_remove = sorted(
        rel
        for rel in files_to_remove
        if not is_protected_host_path(rel) and (target.game_root / rel).is_file()
    )

    modloader_dir = target.game_root / "ModLoader"
    will_purge_modloader = purge_all and modloader_dir.is_dir()

    summary: dict[str, Any] = {
        "action": "uninstall",
        "dryRun": dry_run,
        "layout": target.layout,
        "target": str(target.bundle_root or target.game_root),
        "gameRoot": str(target.game_root),
        "removedFiles": existing_to_remove,
        "purgedModLoader": will_purge_modloader,
        "preservedUserData": not purge_all,
        "notes": [],
    }

    if dry_run:
        return summary

    for rel in existing_to_remove:
        path = (target.game_root / rel).resolve()
        if is_inside(path, target.game_root.resolve()) and path.is_file():
            path.unlink()
            remove_empty_parents(path.parent, target.game_root)

    if will_purge_modloader:
        shutil.rmtree(modloader_dir)

    if target.layout == "macos-app" and sys.platform == "darwin":
        summary["notes"] = macos_relocate_and_sign(target, [], sign_identity)

    return summary


def inspect_macos_signature(target: TargetInstallation) -> str:
    if sys.platform != "darwin":
        return "not-applicable"
    codesign = shutil.which("codesign")
    if not codesign:
        return "unknown"

    macho_checks: list[Path] = []
    if target.layout != "macos-app":
        macho_checks.append(target.player_path)
    for subdir in ("Bin", "Managers", "BuildingBlocks", "RenderEngines", "Plugins", "ModLoader/Mods"):
        folder = target.game_root / subdir
        if not folder.is_dir():
            continue
        for entry in folder.iterdir():
            if entry.is_symlink() or not entry.is_file():
                continue
            if entry.suffix.lower() in (".dylib", ".bmodp") or entry.name == "Updater":
                if is_macho_file(entry):
                    macho_checks.append(entry)

    for binary in macho_checks:
        res = subprocess.run([codesign, "--verify", "--strict", str(binary)], capture_output=True, check=False)
        if res.returncode != 0:
            return "invalid"

    if target.layout != "macos-app" or target.bundle_root is None:
        return "valid"

    bundle_res = subprocess.run(
        [codesign, "--verify", "--deep", "--strict", str(target.bundle_root)],
        capture_output=True,
        check=False,
    )
    if bundle_res.returncode == 0:
        return "valid"
    err = decode_output(bundle_res.stderr)
    # Runtime logs/configs written inside Contents/Resources after launch invalidate the
    # bundle resource seal while every Mach-O binary signature stays intact and runnable.
    if (
        "a sealed resource is missing or invalid" in err
        and "code or signature have been modified" not in err
        and "code object is not signed at all" not in err
    ):
        disp = subprocess.run([codesign, "-d", str(target.player_path)], capture_output=True, check=False)
        if disp.returncode == 0:
            return "binaries-valid"
    return "invalid"


def inspect_status(target: TargetInstallation) -> dict[str, Any]:
    abi_path = target.game_root / ABI_DESCRIPTOR_REL
    abi = read_json(abi_path) if abi_path.is_file() else None
    manifest = load_install_manifest(target.game_root)

    installed_mods: list[str] = []
    mods_dir = target.game_root / "ModLoader/Mods"
    if mods_dir.is_dir():
        for entry in sorted(mods_dir.iterdir()):
            if entry.name in (".DS_Store", "__MACOSX") or entry.name.endswith(".abi.json"):
                continue
            if entry.is_file() and entry.suffix.lower() in (".bmodp", ".zip"):
                installed_mods.append(entry.name)
            elif entry.is_dir() and any(entry.glob("*.mod.as")):
                installed_mods.append(f"{entry.name}/ (script)")

    installed_maps: list[str] = []
    maps_dir = target.game_root / "ModLoader/Maps"
    if maps_dir.is_dir():
        installed_maps = sorted(
            p.name for p in maps_dir.iterdir() if p.is_file() and p.suffix.lower() in (".nmo", ".cmo")
        )

    codesign_status = inspect_macos_signature(target) if target.layout == "macos-app" else "not-applicable"

    return {
        "layout": target.layout,
        "target": str(target.bundle_root or target.game_root),
        "gameRoot": str(target.game_root),
        "player": str(target.player_path),
        "playerBinary": (
            f"{target.player_binary.platform}/{'+'.join(target.player_binary.architectures)}"
            if target.player_binary
            else "unknown"
        ),
        "hasAssets": target.has_assets,
        "bmlInstalled": abi is not None,
        "bmlVersion": abi.get("version", "") if abi else "",
        "bmlTarget": (
            f"{abi.get('runtime')}/{abi.get('platform')}/{abi.get('architecture')}/{abi.get('host_linkage')}"
            if abi
            else ""
        ),
        "scriptsEnabled": bool(abi.get("scripts", False)) if abi else False,
        "managedByInstaller": manifest is not None,
        "installedMods": installed_mods,
        "installedMaps": installed_maps,
        "macosSignature": codesign_status,
    }


def run_doctor(target: TargetInstallation) -> tuple[bool, dict[str, Any]]:
    status = inspect_status(target)
    checks: list[dict[str, Any]] = []

    def add_check(name: str, ok: bool, detail: str) -> None:
        checks.append({"name": name, "ok": ok, "detail": detail})

    add_check("layout", True, f"{target.layout} ({target.game_root})")
    add_check("player", target.player_path.is_file(), f"{target.player_path} ({status['playerBinary']})")
    if os.name != "nt":
        add_check("player.executable", os.access(target.player_path, os.X_OK), "executable" if os.access(target.player_path, os.X_OK) else "missing +x")
    add_check("assets.base_cmo", target.has_assets, "present" if target.has_assets else "missing base.cmo")

    abi_path = target.game_root / ABI_DESCRIPTOR_REL
    if not abi_path.is_file():
        add_check("bml.installed", False, f"missing {ABI_DESCRIPTOR_REL}")
        return False, {"status": status, "checks": checks}

    try:
        abi = read_json(abi_path)
        validate_abi_descriptor(abi, str(abi_path))
        add_check("bml.abi", True, f"v{abi.get('version', '?')} {status['bmlTarget']}")
    except InstallerError as error:
        add_check("bml.abi", False, str(error))
        return False, {"status": status, "checks": checks}

    try:
        validate_target_compatibility(target, abi)
        add_check("bml.compatibility", True, "target Player & engine match BML+ ABI")
    except InstallerError as error:
        add_check("bml.compatibility", False, str(error))

    loader_rel = loader_relative_path(abi)
    loader_path = target.game_root / loader_rel
    loader_info = inspect_binary(loader_path)
    loader_ok = loader_path.is_file() and (
        loader_info is None or loader_info.matches(abi["platform"], abi["architecture"], executable=False)
    )
    add_check("bml.loader", loader_ok, f"{loader_rel} ({'ok' if loader_ok else 'missing or mismatched'})")

    if abi.get("scripts", False):
        as_rel = angelscript_relative_path(abi)
        as_path = target.game_root / as_rel
        as_info = inspect_binary(as_path)
        as_ok = as_path.is_file() and (
            as_info is None or as_info.matches(abi["platform"], abi["architecture"], executable=False)
        )
        add_check("bml.angelscript", as_ok, f"{as_rel} ({'ok' if as_ok else 'missing or mismatched'})")

    # Check for duplicate .zip + .bmodp mods.
    mods_dir = target.game_root / "ModLoader/Mods"
    duplicates: list[str] = []
    if mods_dir.is_dir():
        zips = {p.stem.lower() for p in mods_dir.glob("*.zip")}
        bmodps = {p.stem.lower() for p in mods_dir.glob("*.bmodp")}
        duplicates = sorted(zips & bmodps)
    add_check(
        "bml.duplicate_mods",
        not duplicates,
        "none" if not duplicates else f"duplicate .zip and .bmodp for: {', '.join(duplicates)}",
    )

    # Check macOS bundle signature if applicable.
    if target.layout == "macos-app" and sys.platform == "darwin":
        sig = status["macosSignature"]
        detail = (
            "binaries valid (runtime files modified in Contents/Resources)"
            if sig == "binaries-valid"
            else sig
        )
        add_check("macos.codesign", sig in ("valid", "binaries-valid"), detail)

    # Run native Bin/Updater doctor if present and compatible with the current host.
    host_plat, _ = host_platform_and_arch()
    updater_path = target.game_root / updater_relative_path(abi)
    if updater_path.is_file() and abi["platform"] == host_plat and (os.name == "nt" or os.access(updater_path, os.X_OK)):
        res = subprocess.run(
            [str(updater_path), "--game-root", str(target.bundle_root or target.game_root), "doctor"],
            capture_output=True,
            check=False,
        )
        out = decode_output(res.stdout).strip()
        last_line = out.splitlines()[-1] if out else f"exit code {res.returncode}"
        add_check("updater.doctor", res.returncode == 0, last_line)

    overall_ok = all(item["ok"] for item in checks)
    return overall_ok, {"status": status, "checks": checks}


def print_status_human(status: dict[str, Any]) -> None:
    print(f"Target:      {status['target']}")
    print(f"Layout:      {status['layout']}")
    print(f"Game Root:   {status['gameRoot']}")
    print(f"Player:      {status['player']} ({status['playerBinary']})")
    print(f"Game Assets: {'present' if status['hasAssets'] else 'missing base.cmo'}")
    if status["bmlInstalled"]:
        print(f"BML+:        v{status['bmlVersion']} ({status['bmlTarget']})")
        print(f"Scripts:     {'enabled' if status['scriptsEnabled'] else 'disabled'}")
        print(f"Installer:   {'managed manifest present' if status['managedByInstaller'] else 'unmanaged / manual install'}")
        mods = status["installedMods"]
        print(f"Mods ({len(mods)}):   {', '.join(mods) if mods else '(none)'}")
        if status["installedMaps"]:
            print(f"Maps ({len(status['installedMaps'])}):   {', '.join(status['installedMaps'])}")
    else:
        print("BML+:        not installed")
    if status["macosSignature"] != "not-applicable":
        print(f"Signature:   {status['macosSignature']}")


def print_install_human(result: dict[str, Any]) -> None:
    prefix = "[DRY RUN] " if result["dryRun"] else ""
    verb = "Upgraded" if result["action"] == "upgrade" else "Installed"
    print(f"{prefix}{verb} BML+ v{result['version']} ({result['runtimeTarget']})")
    print(f"  Target:    {result['target']} [{result['layout']}]")
    print(f"  Game Root: {result['gameRoot']}")
    print(f"  Runtime:   {result['runtimeFilesCount']} file(s) from {result['runtimeSource']}")
    if result["installedMods"]:
        print(f"  Mods ({len(result['installedMods'])}): {', '.join(result['installedMods'])}")
    if result["installedMaps"]:
        print(f"  Maps ({len(result['installedMaps'])}): {', '.join(result['installedMaps'])}")
    if result["obsoleteFilesRemoved"]:
        print(f"  Cleaned:   {len(result['obsoleteFilesRemoved'])} obsolete/conflicting file(s)")
    for note in result["notes"]:
        print(f"  Note:      {note}")


def print_uninstall_human(result: dict[str, Any]) -> None:
    prefix = "[DRY RUN] " if result["dryRun"] else ""
    print(f"{prefix}Uninstalled BML+ from {result['target']} [{result['layout']}]")
    print(f"  Removed:   {len(result['removedFiles'])} file(s)")
    if result["purgedModLoader"]:
        print("  Purged:    ModLoader/ directory removed")
    else:
        print("  Preserved: ModLoader/Maps, ModLoader/Configs, user Mods")
    for note in result["notes"]:
        print(f"  Note:      {note}")


def run_interactive(script_path: Path) -> int:
    print("BML+ Universal Installer")
    print("========================")
    discovered = detect_installations()
    target: TargetInstallation | None = None

    if discovered:
        print("\nDetected Ballance installations:")
        for index, item in enumerate(discovered, start=1):
            st = inspect_status(item)
            bml_label = f"BML+ v{st['bmlVersion']}" if st["bmlInstalled"] else "no BML+"
            print(f"  [{index}] {item.bundle_root or item.game_root}  ({item.layout}, {bml_label})")
        print("  [0] Enter a custom path")
        choice = input("\nSelect installation [1]: ").strip() or "1"
        if choice.isdigit() and 1 <= int(choice) <= len(discovered):
            target = discovered[int(choice) - 1]

    if target is None:
        raw = input("Enter path to Ballance folder or Ballance.app: ").strip().strip("'\"")
        if not raw:
            raise InstallerError("No target path provided.")
        target = inspect_target(Path(raw))

    print()
    st = inspect_status(target)
    print_status_human(st)
    print("\nActions:")
    print("  [1] Install / Upgrade BML+")
    print("  [2] Run Doctor health check")
    print("  [3] Uninstall BML+")
    print("  [0] Exit")
    action = input("\nChoose action [1]: ").strip() or "1"

    if action == "0":
        return 0
    if action == "2":
        ok, report = run_doctor(target)
        print()
        for check in report["checks"]:
            mark = "PASS" if check["ok"] else "FAIL"
            print(f"  [{mark}] {check['name']}: {check['detail']}")
        return 0 if ok else 1
    if action == "3":
        rm_mods = input("Also remove installer-managed Mods? [y/N]: ").strip().lower() in ("y", "yes")
        res = execute_uninstall(target, remove_managed_mods=rm_mods)
        print()
        print_uninstall_human(res)
        return 0
    if action != "1":
        raise InstallerError(f"Unknown selection: {action}")

    detected_zip = auto_discover_runtime_zip(target, script_path)
    prompt = f"Path to BMLPlus-Runtime-*.zip, stage dir, or build dir [{detected_zip}]: " if detected_zip else (
        "Path to BMLPlus-Runtime-*.zip, stage dir, or CMake build dir: "
    )
    source_input = input(prompt).strip().strip("'\"")
    runtime_arg = None
    build_dir_arg = None
    if not source_input and detected_zip:
        runtime_arg = str(detected_zip)
    elif source_input:
        candidate = Path(source_input).expanduser().resolve()
        if (candidate / "CMakeCache.txt").is_file():
            build_dir_arg = str(candidate)
        else:
            runtime_arg = str(candidate)
    else:
        raise InstallerError("No BML+ runtime source provided.")

    mods_prompt = input("Install bundled Mods if available? [Y/n]: ").strip().lower()
    with_mods = mods_prompt not in ("n", "no")

    ns = argparse.Namespace(
        runtime=runtime_arg,
        build_dir=build_dir_arg,
        config=None,
        mods=None,
        with_mods=with_mods,
        without_mods=not with_mods,
        only_mods=None,
        map=None,
    )
    with tempfile.TemporaryDirectory(prefix="bml-installer-") as tmp:
        payload = prepare_payload(target, ns, script_path, Path(tmp))
        res = execute_install(target, payload)
    print()
    print_install_human(res)
    return 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="install-bml",
        description="Universal installer for BallanceModLoaderPlus (macOS .app, standard, and flat Ballance installs).",
        epilog=(
            "Examples:\n"
            "  install-bml ~/Games/Ballance.app\n"
            "  install-bml install ~/Games/Ballance.app --runtime BMLPlus-Runtime-*.zip\n"
            "  install-bml install ~/Games/Ballance.app --build-dir /Volumes/RamBuild/bmlp-release --with-mods\n"
            "  install-bml status ~/Games/Ballance.app\n"
            "  install-bml doctor ~/Games/Ballance.app\n"
            "  install-bml uninstall ~/Games/Ballance.app\n"
        ),
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    sub = parser.add_subparsers(dest="command")

    p_install = sub.add_parser("install", help="Install or upgrade BML+ into a Ballance folder or .app bundle")
    p_install.add_argument("target", type=Path, help="Ballance directory or macOS Ballance.app bundle")
    p_install.add_argument("--runtime", type=Path, help="BMLPlus-Runtime-*.zip or staged runtime directory")
    p_install.add_argument("--build-dir", type=Path, help="CMake build directory of BallanceModLoaderPlus")
    p_install.add_argument("--config", help="Build configuration for multi-config CMake build directories")
    p_install.add_argument("--mods", type=Path, help="BMLPlus-Mods-*.zip or directory containing Mods")
    p_install.add_argument("--with-mods", action="store_true", help="Install in-tree/bundled Mods (default when sibling ZIP exists)")
    p_install.add_argument("--without-mods", action="store_true", help="Install runtime only without Mods")
    p_install.add_argument("--only-mods", nargs="+", help="Install only the named Mod(s) by stem")
    p_install.add_argument("--map", action="append", type=Path, help="Also copy a custom .nmo/.cmo map (or directory of maps) into ModLoader/Maps")
    p_install.add_argument("--sign-identity", default="-", help="macOS codesign identity ('-' for ad-hoc, 'none' to skip)")
    p_install.add_argument("--dry-run", action="store_true", help="Show the install plan without modifying files")
    p_install.add_argument("--force", action="store_true", help="Proceed even if Player is detected as running")
    p_install.add_argument("--json", action="store_true", help="Emit machine-readable JSON output")

    p_uninstall = sub.add_parser("uninstall", help="Remove BML+ runtime while preserving user maps, configs, and saves")
    p_uninstall.add_argument("target", type=Path, help="Ballance directory or macOS Ballance.app bundle")
    p_uninstall.add_argument("--remove-managed-mods", action="store_true", help="Also remove Mods installed by this installer")
    p_uninstall.add_argument("--purge-all", action="store_true", help="Remove the entire ModLoader/ directory including user data")
    p_uninstall.add_argument("--sign-identity", default="-", help="macOS codesign identity for re-signing .app after removal")
    p_uninstall.add_argument("--dry-run", action="store_true", help="Show what would be removed without deleting files")
    p_uninstall.add_argument("--force", action="store_true", help="Proceed even if Player is detected as running")
    p_uninstall.add_argument("--json", action="store_true", help="Emit machine-readable JSON output")

    p_status = sub.add_parser("status", help="Inspect Ballance layout and installed BML+ version/Mods")
    p_status.add_argument("target", type=Path, help="Ballance directory or macOS Ballance.app bundle")
    p_status.add_argument("--json", action="store_true", help="Emit machine-readable JSON output")

    p_doctor = sub.add_parser("doctor", help="Verify BML+ installation health, ABI compatibility, and macOS signature")
    p_doctor.add_argument("target", type=Path, help="Ballance directory or macOS Ballance.app bundle")
    p_doctor.add_argument("--json", action="store_true", help="Emit machine-readable JSON output")

    p_detect = sub.add_parser("detect", help="Discover Ballance installations on this machine")
    p_detect.add_argument("--search", action="append", type=Path, help="Additional path(s) to check")
    p_detect.add_argument("--json", action="store_true", help="Emit machine-readable JSON output")

    return parser


def main(argv: list[str] | None = None) -> int:
    args_list = list(sys.argv[1:] if argv is None else argv)
    script_path = Path(__file__).resolve()

    if not args_list:
        if sys.stdin.isatty():
            return run_interactive(script_path)
        build_parser().print_help()
        return 0

    # Shorthand: `install-bml /path/to/Ballance.app [flags...]` -> `install-bml install /path/to/Ballance.app [flags...]`
    if not args_list[0].startswith("-") and args_list[0] not in KNOWN_SUBCOMMANDS:
        args_list = ["install", *args_list]
    elif args_list[0] == "help":
        build_parser().print_help()
        return 0

    parser = build_parser()
    args = parser.parse_args(args_list)

    if args.command == "detect":
        found = detect_installations(args.search)
        items = [inspect_status(item) for item in found]
        if args.json:
            print(json.dumps(items, indent=2, ensure_ascii=False))
        elif not items:
            print("No Ballance installations were detected automatically.")
        else:
            for item in items:
                bml = f"BML+ v{item['bmlVersion']}" if item["bmlInstalled"] else "no BML+"
                print(f"{item['target']}  [{item['layout']}, {item['playerBinary']}, {bml}]")
        return 0

    target = inspect_target(args.target)

    if args.command == "status":
        status = inspect_status(target)
        if args.json:
            print(json.dumps(status, indent=2, ensure_ascii=False))
        else:
            print_status_human(status)
        return 0

    if args.command == "doctor":
        ok, report = run_doctor(target)
        if args.json:
            print(json.dumps({"ok": ok, **report}, indent=2, ensure_ascii=False))
        else:
            print_status_human(report["status"])
            print("\nDoctor Checks:")
            for check in report["checks"]:
                mark = "PASS" if check["ok"] else "FAIL"
                print(f"  [{mark}] {check['name']}: {check['detail']}")
            print(f"\nResult: {'OK' if ok else 'FAILED'}")
        return 0 if ok else 1

    if args.command == "install":
        with tempfile.TemporaryDirectory(prefix="bml-installer-") as tmp:
            payload = prepare_payload(target, args, script_path, Path(tmp))
            result = execute_install(
                target,
                payload,
                dry_run=args.dry_run,
                force=args.force,
                sign_identity=args.sign_identity,
            )
        if args.json:
            print(json.dumps(result, indent=2, ensure_ascii=False))
        else:
            print_install_human(result)
        return 0

    if args.command == "uninstall":
        result = execute_uninstall(
            target,
            remove_managed_mods=args.remove_managed_mods,
            purge_all=args.purge_all,
            dry_run=args.dry_run,
            force=args.force,
            sign_identity=args.sign_identity,
        )
        if args.json:
            print(json.dumps(result, indent=2, ensure_ascii=False))
        else:
            print_uninstall_human(result)
        return 0

    parser.print_help()
    return 2


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except InstallerError as error:
        print(f"Error: {error}", file=sys.stderr)
        raise SystemExit(1)
    except KeyboardInterrupt:
        print("\nCancelled.", file=sys.stderr)
        raise SystemExit(130)
