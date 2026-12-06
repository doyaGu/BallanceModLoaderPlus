#!/usr/bin/env python3
"""Exercise the release packager's runtime selection and package layout."""

import argparse
import importlib.util
import json
import os
import re
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tarfile
import tempfile
import unittest
import zipfile


parser = argparse.ArgumentParser()
parser.add_argument("--packager", required=True, type=Path)
parser.add_argument("--cmake", default="cmake")
args, remaining = parser.parse_known_args()

helper_spec = importlib.util.spec_from_file_location(
    "ModAbiFixtureHelper", Path(__file__).resolve().with_name("ModAbiFixtureHelper.py"))
fixture_helper = importlib.util.module_from_spec(helper_spec)
helper_spec.loader.exec_module(fixture_helper)


class ReleasePackageTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.stage = self.root / "stage"
        self.sdk = self.root / "sdk"
        self.output = self.root / "output"
        self.inventory = self.root / "install_manifest_BMLRuntime.txt"
        self.abi_path = self.stage / "ModLoader/BML.abi.json"
        self.abi_path.parent.mkdir(parents=True)
        self.abi = {"schema": 2, "runtime": "sdl", "platform": "linux",
                    "architecture": "x64", "host_linkage": "dynamic", "version": "0.4.0",
                    "scripts": False, "mod_api": "bml.mod", "mod_api_major": 2, "sdk_abi": "a" * 64}
        self.loader = self.stage / "Managers/libBMLPlus.so"
        self.loader.parent.mkdir()
        self.loader.write_bytes(b"loader")
        (self.sdk / "Mods").mkdir(parents=True)
        (self.sdk / "share/BML").mkdir(parents=True)
        (self.sdk / "share/BML/mods.txt").write_text("Fixture.bmodp\n", encoding="utf-8")
        self.descriptor()
        self.mod()
        self.manifest(self.abi_path, self.loader)

    def descriptor(self):
        text = json.dumps(self.abi)
        self.abi_path.write_text(text, encoding="utf-8")
        (self.sdk / "share/BML/BML.abi.json").write_text(text, encoding="utf-8")

    def mod(self):
        mod_abi = {**self.abi, "configuration": "Release", "extensions": {}}
        (self.sdk / "Mods/Fixture.bmodp").write_bytes(fixture_helper.fake_binary(
            self.abi["platform"], self.abi["architecture"], False, abi=mod_abi))

    def manifest(self, *paths):
        self.inventory.write_text("\n".join(str(path) for path in paths), encoding="utf-8")

    def release(self, *options, error=None):
        result = subprocess.run([sys.executable, str(args.packager), "--stage", str(self.stage),
                                 "--sdk", str(self.sdk), "--install-manifest", str(self.inventory),
                                 "--output", str(self.output), *options], text=True, capture_output=True)
        if error:
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(error, result.stderr)
            self.assertFalse(self.output.exists())
        else:
            self.assertEqual(result.returncode, 0, result.stderr)

    def archive(self):
        return tarfile.open(self.output / "BMLPlus-0.4.0-sdl-linux-x64.tar.gz")

    def test_linux_release_layout(self):
        self.release()
        label = "0.4.0-sdl-linux-x64"
        self.assertEqual(sorted(path.name for path in self.output.iterdir()),
                         [f"BMLPlus-{label}-setup.run", f"BMLPlus-{label}.tar.gz", f"BMLPlus-SDK-{label}.zip"])
        folder = f"BMLPlus-{label}/"
        with self.archive() as archive:
            names = archive.getnames()
            listed = archive.extractfile(folder + "ModLoader/installed-files.txt").read().decode().splitlines()
            readme = archive.extractfile(folder + "README.txt").read().decode()
            descriptor = archive.extractfile(folder + "ModLoader/BML.abi.json").read()
            uninstall = archive.getmember(folder + "ModLoader/uninstall.sh")
        self.assertTrue(all(name.startswith(folder) for name in names))
        self.assertIn(folder + "Managers/libBMLPlus.so", names)
        self.assertIn(folder + "ModLoader/Mods/Fixture.bmodp", names)
        self.assertIn(folder + "ModLoader/Licenses/BMLPlus.txt", names)
        self.assertEqual(stat.S_IMODE(uninstall.mode), 0o755)
        self.assertEqual(descriptor, self.abi_path.read_bytes())
        self.assertIn("ModLoader/Mods/Fixture.bmodp", listed)
        self.assertEqual(listed[-1], "ModLoader/")
        self.assertIn("cp -R Managers ModLoader ~/.local/share/Ballance/", readme)

    def test_virtools_rejects_x64_script_runtime(self):
        self.abi.update(runtime="virtools", platform="windows", architecture="x86", scripts=True)
        self.descriptor()
        self.mod()
        loader = self.stage / "BuildingBlocks/BMLPlus.dll"
        plugin = loader.with_name("AngelScript.dll")
        loader.parent.mkdir()
        loader.write_bytes(fixture_helper.make_pe_binary("x86", False))
        plugin.write_bytes(fixture_helper.make_pe_binary("x64", False))
        self.manifest(self.abi_path, loader, plugin)

        self.release(error="PE binary does not match x86 target: AngelScript.dll")
        plugin.write_bytes(fixture_helper.make_pe_binary("x86", False))
        # The setup needs NSIS; with it, the packager must build one.
        makensis = shutil.which("makensis")
        self.release(*(["--require-setup"] if makensis else []))
        label = "0.4.0-virtools-windows-x86"
        expected = [f"BMLPlus-{label}.zip", f"BMLPlus-SDK-{label}.zip"]
        if makensis:
            expected.append(f"BMLPlus-{label}-setup.exe")
        self.assertEqual(sorted(path.name for path in self.output.iterdir()), sorted(expected))
        folder = f"BMLPlus-{label}/"
        with zipfile.ZipFile(self.output / f"BMLPlus-{label}.zip") as archive:
            listed = archive.read(folder + "ModLoader/installed-files.txt").decode("utf-8").splitlines()
            readme = archive.read(folder + "README.txt").decode("utf-8")
        self.assertIn("ModLoader\\Mods\\Fixture.bmodp", listed)
        self.assertEqual(listed[-1], "ModLoader\\")
        self.assertIn("BallancePlayer 0.3.9", readme)
        self.assertIn("base.cmo", readme)
        self.assertNotIn("modular", readme)

    @unittest.skipUnless(shutil.which("makensis"), "requires NSIS")
    def test_windows_setup_runs_with_invoker_permissions(self):
        for runtime, arch, folder in (("sdl", "x64", "Managers"),
                                      ("virtools", "x86", "BuildingBlocks")):
            with self.subTest(runtime=runtime):
                shutil.rmtree(self.output, ignore_errors=True)
                self.abi.update(runtime=runtime, platform="windows", architecture=arch)
                self.descriptor()
                self.mod()
                loader = self.stage / folder / "BMLPlus.dll"
                loader.parent.mkdir(exist_ok=True)
                loader.write_bytes(fixture_helper.make_pe_binary(arch, False))
                self.manifest(self.abi_path, loader)
                self.release("--require-setup")

                setup = self.output / f"BMLPlus-0.4.0-{runtime}-windows-{arch}-setup.exe"
                self.assertEqual([b"asInvoker"], re.findall(
                    br'<requestedExecutionLevel\s+level="([^"]+)"', setup.read_bytes()))

    def test_manifest_requires_descriptor(self):
        self.manifest(self.loader)
        self.release(error="Runtime manifest is missing ModLoader/BML.abi.json")

    def test_manifest_requires_loader(self):
        self.manifest(self.abi_path)
        self.release(error="Runtime manifest is missing Managers/libBMLPlus.so")

    def test_manifest_requires_enabled_script_runtime(self):
        self.abi["scripts"] = True
        self.descriptor()
        self.mod()
        self.release(error="Runtime manifest is missing BuildingBlocks/libAngelScript.so")

    def test_manifest_cannot_claim_host_or_unowned_files(self):
        for name in ("Bin/Updater", "Bin/libSDL3.so.0", "Bin/Player"):
            with self.subTest(name=name):
                path = self.stage / name
                path.parent.mkdir(exist_ok=True)
                path.write_bytes(b"host")
                self.manifest(self.abi_path, self.loader, path)
                self.release(error=f"unowned path: {name}")

    def library_chain(self):
        binary = self.stage / "Bin/libexample.so.1.2"
        binary.parent.mkdir()
        binary.write_bytes(b"ELF test fixture")
        binary.chmod(0o755)
        soname = binary.with_name("libexample.so.1")
        soname.symlink_to(binary.name)
        return binary, soname

    @unittest.skipIf(sys.platform == "win32", "POSIX symlink fixture")
    def test_soname_link_is_packaged_as_a_regular_file(self):
        binary, soname = self.library_chain()
        self.manifest(self.abi_path, self.loader, binary, soname)
        self.release()
        with self.archive() as archive:
            member = archive.getmember("BMLPlus-0.4.0-sdl-linux-x64/Bin/" + soname.name)
            self.assertTrue(member.isfile())
            self.assertEqual(stat.S_IMODE(member.mode), 0o755)
            self.assertEqual(archive.extractfile(member).read(), binary.read_bytes())

    @unittest.skipIf(sys.platform == "win32", "POSIX symlink fixture")
    def test_link_target_must_be_in_manifest(self):
        _, soname = self.library_chain()
        self.manifest(self.abi_path, self.loader, soname)
        self.release(error="packaged library")

    @unittest.skipIf(sys.platform == "win32", "POSIX symlink fixture")
    def test_link_cannot_leave_stage(self):
        binary, soname = self.library_chain()
        outside = self.root / binary.name
        binary.rename(outside)
        soname.unlink()
        soname.symlink_to(outside)
        self.manifest(self.abi_path, self.loader, soname)
        self.release(error="packaged library")

    @unittest.skipIf(sys.platform == "win32", "POSIX symlink fixture")
    def test_link_to_game_asset_is_rejected(self):
        font = self.stage / "ModLoader/Fonts/font.ttf"
        font.parent.mkdir()
        font.write_bytes(b"font")
        link = font.with_name("link.ttf")
        link.symlink_to(font.name)
        self.manifest(self.abi_path, self.loader, font, link)
        self.release(error="unsupported symlink")

    @unittest.skipUnless(sys.platform == "linux", "native ELF loader fixture")
    def test_installed_elf_loads_using_packaged_soname(self):
        def run(*command, env=None):
            subprocess.run(command, env=env, check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)

        sources = self.root / "sources"
        sources.mkdir()
        (sources / "dependency.c").write_text("int fixture(void) { return 42; }\n", encoding="utf-8")
        (sources / "loader.c").write_text("int fixture(void); int load(void) { return fixture(); }\n", encoding="utf-8")
        (sources / "CMakeLists.txt").write_text('''cmake_minimum_required(VERSION 3.25)
project(SonameFixture LANGUAGES C)
if(NOT DEFINED SDK)
    add_library(fixture SHARED dependency.c)
    set_target_properties(fixture PROPERTIES VERSION 1.2 SOVERSION 1)
    install(TARGETS fixture LIBRARY DESTINATION lib)
else()
    add_library(fixture SHARED IMPORTED)
    set_property(TARGET fixture PROPERTY IMPORTED_LOCATION "${SDK}/lib/libfixture.so.1.2")
    add_library(BMLPlus SHARED loader.c)
    target_link_libraries(BMLPlus PRIVATE fixture)
    set_property(TARGET BMLPlus PROPERTY INSTALL_RPATH "$ORIGIN/../Bin")
    install(TARGETS BMLPlus RUNTIME_DEPENDENCY_SET Owned LIBRARY DESTINATION Managers)
    install(RUNTIME_DEPENDENCY_SET Owned LIBRARY DESTINATION Bin)
endif()
''', encoding="utf-8")
        dependency, library_sdk, build = (self.root / name for name in ("dependency", "library-sdk", "loader"))
        run(args.cmake, "-S", sources, "-B", dependency)
        run(args.cmake, "--build", dependency)
        run(args.cmake, "--install", dependency, "--prefix", library_sdk)
        run(args.cmake, "-S", sources, "-B", build, f"-DSDK={library_sdk}")
        run(args.cmake, "--build", build)
        run(args.cmake, "--install", build, "--prefix", self.stage)
        installed = (build / "install_manifest.txt").read_text(encoding="utf-8").splitlines()
        soname = self.stage / "Bin/libfixture.so.1"
        self.assertIn(str(soname), installed)
        self.assertTrue(soname.is_symlink())
        self.manifest(self.abi_path, *installed)
        self.release()
        unpacked = self.root / "unpacked"
        unpacked.mkdir()
        # Remove the development copy so only the package can supply this SONAME.
        library_sdk.rename(self.root / "hidden-sdk")
        run(args.cmake, "-E", "chdir", unpacked, args.cmake, "-E", "tar", "xf",
            self.output / "BMLPlus-0.4.0-sdl-linux-x64.tar.gz")
        environment = os.environ.copy()
        environment.pop("LD_LIBRARY_PATH", None)
        run(sys.executable, "-c", "import ctypes, sys; assert ctypes.CDLL(sys.argv[1]).load() == 42",
            unpacked / "BMLPlus-0.4.0-sdl-linux-x64/Managers/libBMLPlus.so", env=environment)


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0], *remaining])
