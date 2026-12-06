#!/usr/bin/env python3
"""Unit and integration tests for scripts/bml_installer.py."""

from __future__ import annotations

import argparse
import importlib.util
import io
import json
import os
from pathlib import Path
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile


parser = argparse.ArgumentParser()
parser.add_argument("--source-root", type=Path, required=True)
arguments, remaining = parser.parse_known_args()
source_root = arguments.source_root.resolve()
spec = importlib.util.spec_from_file_location("bml_installer", source_root / "scripts/bml_installer.py")
installer = importlib.util.module_from_spec(spec)
sys.modules["bml_installer"] = installer
spec.loader.exec_module(installer)

helper_spec = importlib.util.spec_from_file_location(
    "ModAbiFixtureHelper", source_root / "tests/sdk/ModAbiFixtureHelper.py"
)
fixture_helper = importlib.util.module_from_spec(helper_spec)
helper_spec.loader.exec_module(fixture_helper)
fake_binary = fixture_helper.fake_binary


def fake_universal_macho(executable: bool) -> bytes:
    return fixture_helper.make_fat_macho([
        ("arm64", fake_binary("macos", "arm64", executable)),
        ("x64", fake_binary("macos", "x64", executable)),
    ])


def make_abi(
    plat: str = "macos",
    arch: str = "arm64",
    version: str = "0.4.0",
    scripts: bool = True,
    ext_hash: str = "b" * 64,
) -> dict:
    return {
        "schema": 2,
        "runtime": "sdl",
        "platform": plat,
        "architecture": arch,
        "host_linkage": "dynamic",
        "sdk_abi": "a" * 64,
        "mod_api": "bml.mod",
        "mod_api_major": 2,
        "configuration": "Release",
        "extension_abis": {
            "engine": f"{ext_hash}-Release",
            "imgui": f"{'c' * 64}-Release",
        },
        "version": version,
        "scripts": scripts,
    }


def make_mod_abi(runtime_abi: dict, ext_hash: str | None = None) -> dict:
    engine_abi = f"{ext_hash}-Release" if ext_hash else runtime_abi["extension_abis"]["engine"]
    return {
        "schema": 2,
        "runtime": runtime_abi["runtime"],
        "platform": runtime_abi["platform"],
        "architecture": runtime_abi["architecture"],
        "host_linkage": runtime_abi["host_linkage"],
        "sdk_abi": runtime_abi["sdk_abi"],
        "mod_api": "bml.mod",
        "mod_api_major": 2,
        "configuration": runtime_abi["configuration"],
        "extensions": {"engine": engine_abi},
    }


def create_zip(path: Path, entries: dict[str, bytes]) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        for name, data in sorted(entries.items()):
            info = zipfile.ZipInfo(name)
            info.create_system = 3
            mode = 0o755 if name.endswith((".dylib", ".so", ".bmodp", "Updater")) else 0o644
            info.external_attr = (stat.S_IFREG | mode) << 16
            zf.writestr(info, data)
    return path


class BmlInstallerTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="bml-installer-test-")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name).resolve() / "测试 workspace"
        self.root.mkdir(parents=True)

    def make_standard_game(self, name: str, plat: str, arch: str, with_assets: bool = True) -> Path:
        game = self.root / name
        exe = "Player.exe" if plat == "windows" else "Player"
        prefix, suffix = {"windows": ("", ".dll"), "linux": ("lib", ".so"), "macos": ("lib", ".dylib")}[plat]
        player = game / "Bin" / exe
        player.parent.mkdir(parents=True, exist_ok=True)
        player.write_bytes(fake_binary(plat, arch, True))
        player.chmod(0o755)
        (game / "Bin" / f"{prefix}CK2{suffix}").write_bytes(fake_binary(plat, arch, False))
        (game / "Bin" / f"{prefix}VxMath{suffix}").write_bytes(fake_binary(plat, arch, False))
        (game / "RenderEngines").mkdir(parents=True, exist_ok=True)
        (game / "RenderEngines" / f"{prefix}CK2_3D{suffix}").write_bytes(fake_binary(plat, arch, False))
        if with_assets:
            (game / "base.cmo").write_bytes(b"CMO")
        return game

    def make_macos_app(self, name: str = "Ballance.app", arch: str = "arm64") -> Path:
        bundle = self.root / name
        contents = bundle / "Contents"
        resources = contents / "Resources"
        player = contents / "MacOS/Player"
        player.parent.mkdir(parents=True, exist_ok=True)
        player.write_bytes(fake_binary("macos", arch, True))
        player.chmod(0o755)
        (contents / "Info.plist").write_text("<plist/>", encoding="utf-8")
        (resources / "Bin").mkdir(parents=True, exist_ok=True)
        (resources / "Bin/libCK2.dylib").write_bytes(fake_binary("macos", arch, False))
        (resources / "Bin/libVxMath.dylib").write_bytes(fake_binary("macos", arch, False))
        (resources / "RenderEngines").mkdir(parents=True, exist_ok=True)
        (resources / "RenderEngines/libCK2_3D.dylib").write_bytes(fake_binary("macos", arch, False))
        (resources / "base.cmo").write_bytes(b"CMO")
        return bundle

    def make_release_zips(
        self,
        folder: Path,
        plat: str = "macos",
        arch: str = "arm64",
        version: str = "0.4.0",
        extra_font: str | None = None,
        include_mods: bool = True,
        mod_ext_hash: str | None = None,
    ) -> tuple[Path, Path | None]:
        abi = make_abi(plat=plat, arch=arch, version=version, scripts=True)
        label = f"{version}-sdl-{plat}-{arch}-dynamic"
        loader = installer.loader_relative_path(abi)
        angelscript = installer.angelscript_relative_path(abi)
        updater = installer.updater_relative_path(abi)
        runtime_entries = {
            "ModLoader/BML.abi.json": (json.dumps(abi, indent=2) + "\n").encode("utf-8"),
            loader: fake_binary(plat, arch, False),
            angelscript: fake_binary(plat, arch, False),
            updater: fake_binary(plat, arch, True),
            "ModLoader/Fonts/Core.ttf": b"font-v-" + version.encode("ascii"),
            "ModLoader/Licenses/CRYPTO-NOTICES.txt": b"license",
        }
        if extra_font:
            runtime_entries[f"ModLoader/Fonts/{extra_font}"] = b"legacy-font"
        runtime_zip = create_zip(folder / f"BMLPlus-Runtime-{label}.zip", runtime_entries)

        mods_zip = None
        if include_mods:
            mod_abi = make_mod_abi(abi, ext_hash=mod_ext_hash)
            mod_bytes = fake_binary(plat, arch, False, abi=mod_abi)
            # Packaged zip mod (like BMLModuls.zip)
            nested_buf = io.BytesIO()
            with zipfile.ZipFile(nested_buf, "w", compression=zipfile.ZIP_DEFLATED) as nzf:
                nzf.writestr("BMLModuls.bmodp", mod_bytes)
                nzf.writestr("assets/readme.txt", b"hello")
            mod_entries = {
                "ModLoader/Mods/BMLModuls.zip": nested_buf.getvalue(),
                "ModLoader/Mods/TASSupport.bmodp": mod_bytes,
            }
            mods_zip = create_zip(folder / f"BMLPlus-Mods-{label}.zip", mod_entries)
        return runtime_zip, mods_zip

    def test_binary_header_inspection(self):
        for plat, arch in (
            ("windows", "x86"),
            ("windows", "x64"),
            ("windows", "arm64"),
            ("linux", "x64"),
            ("linux", "arm64"),
            ("macos", "x64"),
            ("macos", "arm64"),
        ):
            exe = installer.inspect_binary_bytes(fake_binary(plat, arch, True))
            lib = installer.inspect_binary_bytes(fake_binary(plat, arch, False))
            self.assertIsNotNone(exe)
            self.assertIsNotNone(lib)
            self.assertTrue(exe.matches(plat, arch, True))
            self.assertTrue(lib.matches(plat, arch, False))
            if plat != "linux":
                self.assertFalse(exe.matches(plat, arch, False))
                self.assertFalse(lib.matches(plat, arch, True))

        uni = installer.inspect_binary_bytes(fake_universal_macho(True))
        self.assertIsNotNone(uni)
        self.assertTrue(uni.matches("macos", "arm64", True))
        self.assertTrue(uni.matches("macos", "x64", True))

    def test_layout_detection_all_three_modes(self):
        app = self.make_macos_app("Ballance.app", "arm64")
        for candidate in (app, app / "Contents", app / "Contents/Resources"):
            target = installer.inspect_target(candidate)
            self.assertEqual(target.layout, "macos-app")
            self.assertEqual(target.bundle_root, app)
            self.assertEqual(target.game_root, app / "Contents/Resources")
            self.assertEqual(target.player_path, app / "Contents/MacOS/Player")

        std = self.make_standard_game("StdBallance", "linux", "x64")
        target = installer.inspect_target(std)
        self.assertEqual(target.layout, "standard")
        self.assertEqual(target.bin_dir, std / "Bin")

        flat = self.root / "FlatBallance"
        flat.mkdir()
        (flat / "Player.exe").write_bytes(fake_binary("windows", "x64", True))
        with self.assertRaisesRegex(installer.InstallerError, "base.cmo"):
            installer.inspect_target(flat)
        (flat / "base.cmo").write_bytes(b"CMO")
        target = installer.inspect_target(flat)
        self.assertEqual(target.layout, "flat")
        self.assertEqual(target.bin_dir, flat)

    def test_cli_reports_unicode_paths_to_legacy_output_streams(self):
        game = self.make_standard_game("Ballance \U0001f3ae", "linux", "x64")
        encoding = "cp1252"
        command = [sys.executable, str(source_root / "scripts/bml_installer.py"), "status", str(game)]
        env = {**os.environ, "PYTHONIOENCODING": f"{encoding}:strict"}

        human = subprocess.run(command, env=env, capture_output=True, encoding=encoding, check=False)
        self.assertEqual(human.returncode, 0, human.stderr)
        displayed_path = str(game).encode(encoding, "backslashreplace").decode(encoding)
        self.assertIn(displayed_path, human.stdout)

        machine = subprocess.run(command + ["--json"], env=env, capture_output=True, encoding=encoding, check=False)
        self.assertEqual(machine.returncode, 0, machine.stderr)
        self.assertEqual(json.loads(machine.stdout)["gameRoot"], str(game))

    def test_install_upgrade_and_uninstall_preserve_user_data_and_clean_conflicts(self):
        game = self.make_standard_game("MyBallance", "linux", "x64")
        releases = self.root / "releases"
        rt_v1, _ = self.make_release_zips(releases / "v1", "linux", "x64", version="0.4.0", extra_font="OldFont.ttf")
        rt_v2, _ = self.make_release_zips(releases / "v2", "linux", "x64", version="0.5.0", extra_font=None)

        # Pre-existing user files + stale loose BMLModuls.bmodp that conflicts with BMLModuls.zip
        (game / "ModLoader/Configs").mkdir(parents=True)
        (game / "ModLoader/Configs/user.cfg").write_text("keep-me=1\n", encoding="utf-8")
        (game / "ModLoader/Mods").mkdir(parents=True)
        (game / "ModLoader/Mods/UserCustom.bmodp").write_bytes(b"user-mod")
        (game / "ModLoader/Mods/BMLModuls.bmodp").write_bytes(b"stale-loose")
        (game / "ModLoader/Mods/BMLModuls.bmodp.abi.json").write_text("{}", encoding="utf-8")
        custom_map = self.root / "Skyrail_Cross.nmo"
        custom_map.write_bytes(b"MAPDATA")

        with patch.object(installer, "player_is_running", return_value=False):
            # Shorthand install (without explicit 'install' subcommand) + sibling Mods auto-discovery
            rc = installer.main([str(game), "--runtime", str(rt_v1), "--map", str(custom_map), "--sign-identity", "none"])
            self.assertEqual(rc, 0)

            self.assertTrue((game / "Managers/libBMLPlus.so").is_file())
            self.assertTrue((game / "BuildingBlocks/libAngelScript.so").is_file())
            self.assertTrue((game / "Bin/Updater").is_file())
            self.assertTrue((game / "ModLoader/Fonts/OldFont.ttf").is_file())
            self.assertTrue((game / "ModLoader/Mods/BMLModuls.zip").is_file())
            self.assertTrue((game / "ModLoader/Mods/TASSupport.bmodp").is_file())
            self.assertTrue((game / "ModLoader/Maps/Skyrail_Cross.nmo").is_file())
            # Conflicting loose BMLModuls.bmodp was cleaned automatically!
            self.assertFalse((game / "ModLoader/Mods/BMLModuls.bmodp").exists())
            self.assertFalse((game / "ModLoader/Mods/BMLModuls.bmodp.abi.json").exists())

            # Upgrade to v0.5.0 removes obsolete OldFont.ttf while keeping user files
            rc = installer.main(["install", str(game), "--runtime", str(rt_v2), "--sign-identity", "none"])
            self.assertEqual(rc, 0)
            self.assertFalse((game / "ModLoader/Fonts/OldFont.ttf").exists())
            self.assertEqual((game / "ModLoader/Fonts/Core.ttf").read_bytes(), b"font-v-0.5.0")
            self.assertEqual((game / "ModLoader/Configs/user.cfg").read_text(encoding="utf-8"), "keep-me=1\n")
            self.assertTrue((game / "ModLoader/Mods/UserCustom.bmodp").is_file())

            # The fixture Updater has an ELF header for ABI checks and cannot be launched.
            doctor_command = [str(game / "Bin/Updater"), "--game-root", str(game), "doctor"]
            with (
                patch.object(installer, "host_platform_and_arch", return_value=("linux", "x64")),
                patch.object(installer.subprocess, "run", autospec=True) as run,
            ):
                run.return_value = subprocess.CompletedProcess(
                    doctor_command, 0, stdout=b"Updater ready\n", stderr=b""
                )
                ok, report = installer.run_doctor(installer.inspect_target(game))
            run.assert_called_once_with(doctor_command, capture_output=True, check=False)
            self.assertTrue(ok)
            self.assertIn({"name": "updater.doctor", "ok": True, "detail": "Updater ready"}, report["checks"])

            # Uninstall preserves user configs, maps, and user mods; --remove-managed-mods removes only managed mods
            rc = installer.main(["uninstall", str(game), "--remove-managed-mods", "--sign-identity", "none"])
            self.assertEqual(rc, 0)
            self.assertFalse((game / "Managers/libBMLPlus.so").exists())
            self.assertFalse((game / "BuildingBlocks/libAngelScript.so").exists())
            self.assertFalse((game / "Bin/Updater").exists())
            self.assertFalse((game / "ModLoader/BML.abi.json").exists())
            self.assertFalse((game / "ModLoader/Mods/BMLModuls.zip").exists())
            self.assertFalse((game / "ModLoader/Mods/TASSupport.bmodp").exists())
            # User data & host engine files preserved!
            self.assertTrue((game / "ModLoader/Configs/user.cfg").is_file())
            self.assertTrue((game / "ModLoader/Maps/Skyrail_Cross.nmo").is_file())
            self.assertTrue((game / "ModLoader/Mods/UserCustom.bmodp").is_file())
            self.assertTrue((game / "Bin/Player").is_file())
            self.assertTrue((game / "Bin/libCK2.so").is_file())
            self.assertTrue((game / "base.cmo").is_file())

    def test_install_from_release_archive_with_bundled_mods(self):
        game = self.make_standard_game("ArchiveBallance", "linux", "x64")
        runtime_zip, mods_zip = self.make_release_zips(self.root / "parts", "linux", "x64")
        # A release archive holds one folder with the runtime, the Mods and extras.
        folder = "BMLPlus-0.4.0-sdl-linux-x64/"
        entries = {folder + "README.txt": b"readme", folder + "ModLoader/installed-files.txt": b"list"}
        for part in (runtime_zip, mods_zip):
            with zipfile.ZipFile(part) as archive:
                entries.update({folder + name: archive.read(name) for name in archive.namelist()})
        release = create_zip(self.root / "release" / "BMLPlus-0.4.0-sdl-linux-x64.zip", entries)
        with patch.object(installer, "player_is_running", return_value=False):
            rc = installer.main(["install", str(game), "--runtime", str(release), "--sign-identity", "none"])
        self.assertEqual(rc, 0)
        self.assertTrue((game / "Managers/libBMLPlus.so").is_file())
        self.assertTrue((game / "ModLoader/Mods/BMLModuls.zip").is_file())
        self.assertTrue((game / "ModLoader/Mods/TASSupport.bmodp").is_file())
        self.assertFalse((game / "README.txt").exists())

    def test_rejects_architecture_and_mod_abi_mismatches(self):
        app = self.make_macos_app("Ballance.app", "arm64")
        releases = self.root / "bad-releases"
        x64_zip, _ = self.make_release_zips(releases / "x64", "macos", "x64", include_mods=False)
        with patch.object(installer, "player_is_running", return_value=False):
            with self.assertRaisesRegex(installer.InstallerError, "does not match BML\\+ runtime"):
                with tempfile.TemporaryDirectory() as tmp:
                    args = installer.build_parser().parse_args(["install", str(app), "--runtime", str(x64_zip)])
                    installer.prepare_payload(installer.inspect_target(app), args, Path(__file__), Path(tmp))

        bad_mod_rt, bad_mod_zip = self.make_release_zips(
            releases / "badmod", "macos", "arm64", include_mods=True, mod_ext_hash="f" * 64
        )
        with self.assertRaisesRegex(installer.InstallerError, "extension 'engine' ABI mismatch"):
            with tempfile.TemporaryDirectory() as tmp:
                args = installer.build_parser().parse_args(
                    ["install", str(app), "--runtime", str(bad_mod_rt), "--mods", str(bad_mod_zip)]
                )
                installer.prepare_payload(installer.inspect_target(app), args, Path(__file__), Path(tmp))

        runtime_abi = make_abi("macos", "arm64")
        valid_mod = make_mod_abi(runtime_abi)
        for bad_mod in (
            {k: v for k, v in valid_mod.items() if k != "extensions"},
            {**valid_mod, "extensions": []},
            {**valid_mod, "extensions": {"engine": ""}},
            {**valid_mod, "extensions": {"unknown": ""}},
            {**valid_mod, "schema": 1},
        ):
            with self.assertRaises(installer.InstallerError):
                installer.check_mod_abi_compatible(runtime_abi, bad_mod, "BadMod.bmodp")

        fat_mod = fixture_helper.make_fat_macho([
            ("x64", fake_binary("macos", "x64", False, abi={**valid_mod, "architecture": "x64"})),
            ("arm64", fake_binary("macos", "arm64", False, abi={**valid_mod, "architecture": "arm64"})),
        ])
        extracted_arm64 = installer.extract_embedded_mod_abi(fat_mod, "Universal.bmodp", target_arch="arm64")
        installer.check_mod_abi_compatible(runtime_abi, extracted_arm64, "Universal.bmodp")
        extracted_x64 = installer.extract_embedded_mod_abi(fat_mod, "Universal.bmodp", target_arch="x64")
        with self.assertRaisesRegex(installer.InstallerError, "ABI mismatch for 'architecture'"):
            installer.check_mod_abi_compatible(runtime_abi, extracted_x64, "Universal.bmodp")

    def test_rejects_zip_traversal_and_running_player_and_dry_run_is_noop(self):
        game = self.make_standard_game("SafeBallance", "linux", "x64")
        evil_zip = create_zip(self.root / "evil.zip", {"../escape.txt": b"nope"})
        with self.assertRaisesRegex(installer.InstallerError, "unsafe path"):
            with tempfile.TemporaryDirectory() as tmp:
                installer.safe_extract_zip(evil_zip, Path(tmp))

        rt_zip, _ = self.make_release_zips(self.root / "rel", "linux", "x64")
        with patch.object(installer, "player_is_running", return_value=True):
            with self.assertRaisesRegex(installer.InstallerError, "currently running"):
                with tempfile.TemporaryDirectory() as tmp:
                    args = installer.build_parser().parse_args(["install", str(game), "--runtime", str(rt_zip)])
                    payload = installer.prepare_payload(installer.inspect_target(game), args, Path(__file__), Path(tmp))
                    installer.execute_install(installer.inspect_target(game), payload)

        with patch.object(installer, "player_is_running", return_value=False):
            rc = installer.main(["install", str(game), "--runtime", str(rt_zip), "--dry-run", "--sign-identity", "none"])
            self.assertEqual(rc, 0)
            self.assertFalse((game / "ModLoader/BML.abi.json").exists())

    def test_rollback_restores_previous_install_on_failure(self):
        game = self.make_standard_game("RollbackBallance", "macos", "arm64")
        rt_v1, _ = self.make_release_zips(self.root / "r1", "macos", "arm64", version="0.4.0", include_mods=False)
        rt_v2, _ = self.make_release_zips(self.root / "r2", "macos", "arm64", version="0.5.0", include_mods=False)
        with patch.object(installer, "player_is_running", return_value=False):
            self.assertEqual(
                installer.main(["install", str(game), "--runtime", str(rt_v1), "--sign-identity", "none"]), 0
            )
            self.assertEqual((game / "ModLoader/Fonts/Core.ttf").read_bytes(), b"font-v-0.4.0")

            with patch.object(installer, "macos_relocate_and_sign", side_effect=installer.InstallerError("sign boom")):
                with self.assertRaisesRegex(installer.InstallerError, "sign boom"):
                    with tempfile.TemporaryDirectory() as tmp:
                        args = installer.build_parser().parse_args(["install", str(game), "--runtime", str(rt_v2)])
                        target = installer.inspect_target(game)
                        payload = installer.prepare_payload(target, args, Path(__file__), Path(tmp))
                        installer.execute_install(target, payload)

            # Previous v0.4.0 font and ABI descriptor were restored cleanly!
            self.assertEqual((game / "ModLoader/Fonts/Core.ttf").read_bytes(), b"font-v-0.4.0")
            self.assertEqual(installer.read_json(game / "ModLoader/BML.abi.json")["version"], "0.4.0")

    def test_detect_finds_app_bundle_and_standard_dir(self):
        app = self.make_macos_app("Ballance.app", "arm64")
        std = self.make_standard_game("BallanceDir", "macos", "arm64")
        found = installer.detect_installations(extra_roots=[app, std])
        roots = {item.game_root for item in found}
        self.assertIn((app / "Contents/Resources").resolve(), roots)
        self.assertIn(std.resolve(), roots)

    @unittest.skipUnless(sys.platform == "darwin", "macOS codesign integration")
    def test_macos_app_real_codesign_install_and_uninstall(self):
        clang = shutil.which("clang")
        codesign = shutil.which("codesign")
        if not clang or not codesign:
            self.skipTest("clang or codesign unavailable")

        _, arch = installer.host_platform_and_arch()
        clang_arch = "arm64" if arch == "arm64" else "x86_64"
        bundle = self.root / "SignedBallance.app"
        contents = bundle / "Contents"
        resources = contents / "Resources"
        (contents / "MacOS").mkdir(parents=True)
        (resources / "Bin").mkdir(parents=True)
        (resources / "RenderEngines").mkdir(parents=True)
        (contents / "Info.plist").write_text(
            '<?xml version="1.0" encoding="UTF-8"?>\n'
            '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" '
            '"http://www.apple.com/DTDs/PropertyList-1.0.dtd">\n'
            '<plist version="1.0"><dict>\n'
            '<key>CFBundleExecutable</key><string>Player</string>\n'
            '<key>CFBundleIdentifier</key><string>org.ballanced.test</string>\n'
            '<key>CFBundleName</key><string>SignedBallance</string>\n'
            '<key>CFBundlePackageType</key><string>APPL</string>\n'
            '</dict></plist>\n',
            encoding="utf-8",
        )
        (contents / "PkgInfo").write_text("APPL????", encoding="utf-8")
        (resources / "base.cmo").write_bytes(b"CMO")

        src_main = self.root / "main.c"
        src_lib = self.root / "lib.c"
        src_main.write_text("int main(void) { return 0; }\n", encoding="utf-8")
        src_lib.write_text("int fn(void) { return 1; }\n", encoding="utf-8")

        subprocess.run([clang, "-arch", clang_arch, str(src_main), "-o", str(contents / "MacOS/Player")], check=True)
        for lib_path in (
            resources / "Bin/libCK2.dylib",
            resources / "Bin/libVxMath.dylib",
            resources / "RenderEngines/libCK2_3D.dylib",
        ):
            subprocess.run([clang, "-arch", clang_arch, "-dynamiclib", str(src_lib), "-o", str(lib_path)], check=True)
            subprocess.run([codesign, "--force", "--sign", "-", str(lib_path)], check=True)
        subprocess.run([codesign, "--force", "--sign", "-", str(contents / "MacOS/Player")], check=True)
        subprocess.run([codesign, "--force", "--sign", "-", str(bundle)], check=True)

        # Build a real Mach-O runtime stage for macOS
        stage = self.root / "real-stage"
        (stage / "Managers").mkdir(parents=True)
        (stage / "BuildingBlocks").mkdir(parents=True)
        (stage / "ModLoader").mkdir(parents=True)
        abi = make_abi(plat="macos", arch=arch, version="0.4.0", scripts=True)
        (stage / "ModLoader/BML.abi.json").write_text(json.dumps(abi, indent=2) + "\n", encoding="utf-8")
        subprocess.run(
            [clang, "-arch", clang_arch, "-dynamiclib", str(src_lib), "-o", str(stage / "Managers/libBMLPlus.dylib")],
            check=True,
        )
        subprocess.run(
            [clang, "-arch", clang_arch, "-dynamiclib", str(src_lib), "-o", str(stage / "BuildingBlocks/libAngelScript.dylib")],
            check=True,
        )

        with patch.object(installer, "player_is_running", return_value=False):
            self.assertEqual(installer.main(["install", str(bundle), "--runtime", str(stage)]), 0)
            ok, report = installer.run_doctor(installer.inspect_target(bundle))
            self.assertTrue(ok, json.dumps(report, indent=2))
            self.assertEqual(report["status"]["macosSignature"], "valid")

            # Simulate runtime log written inside Contents/Resources after playing the game.
            (resources / "Player.log").write_text("[INFO] test\n", encoding="utf-8")
            ok_after_log, report_after_log = installer.run_doctor(installer.inspect_target(bundle))
            self.assertTrue(ok_after_log, json.dumps(report_after_log, indent=2))
            self.assertEqual(report_after_log["status"]["macosSignature"], "binaries-valid")

            self.assertEqual(installer.main(["uninstall", str(bundle)]), 0)
            verify = subprocess.run([codesign, "--verify", "--deep", "--strict", str(bundle)], capture_output=True)
            self.assertEqual(verify.returncode, 0, verify.stderr.decode("utf-8", errors="replace"))


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0], *remaining])
