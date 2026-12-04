"""Feed the same CMake-built bytes to pack, installer planning and native admission."""
import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile


def check_installer(args, profile, source, artifact):
    result = subprocess.run(
        [sys.executable, "-B", str(args.scripts / "bml_installer.py"), "install", str(profile / "game"),
         "--runtime", str(profile / "runtime"), "--mods", str(source), "--dry-run", "--json", "--force"],
        text=True, capture_output=True)
    if result.returncode:
        assert result.stderr.strip(), result
        return result.stderr.strip()
    plan = json.loads(result.stdout)
    assert plan["dryRun"] and plan["installedMods"] == [artifact.name], plan
    return ""


def stage_installer_profile(profile, installer, host, abi):
    # install --dry-run inspects the executable's target and plans the runtime
    # payload. Its loader placeholder is never executed by the installer.
    player = profile / "game/Bin" / ("Player" + host.suffix)
    player.parent.mkdir(parents=True)
    shutil.copyfile(host, player)
    runtime = profile / "runtime"
    loader = runtime / installer.loader_relative_path(abi)
    loader.parent.mkdir(parents=True)
    loader.touch()
    descriptor = runtime / installer.ABI_DESCRIPTOR_REL
    descriptor.parent.mkdir(parents=True, exist_ok=True)
    descriptor.write_text(json.dumps(abi), encoding="utf-8")


def check_sample(cli, args, profile, sdk, host, abi, module, expected):
    major = abi["mod_api_major"]
    directory = profile / module.stem
    project = directory / "project"
    loose = directory / "loose"
    packed = directory / "packed"
    for path in (project, loose, packed):
        path.mkdir(parents=True)
    binary = module.read_bytes()
    raw = cli.extract_embedded_mod_abi_bytes(binary, module, abi["architecture"])
    assert (raw is None) == (module.stem == "AbiGateMissing")
    descriptor = json.loads(raw) if raw else None
    (project / module.name).write_bytes(binary)
    (project / "bml.mod.json").write_text(json.dumps({
        "format": 1, "kind": "native", "id": module.stem, "target": module.stem,
    }), encoding="utf-8")
    (project / "CMakeLists.txt").write_text(
        'cmake_minimum_required(VERSION 3.20)\nproject(StageFixture LANGUAGES NONE)\n'
        f'install(FILES "{module.name}" DESTINATION Mods)\n', encoding="utf-8")
    archive = packed / (module.stem + ".zip")
    env = dict(os.environ)
    env.pop("BML_BALLANCE_ROOT", None)
    pack = subprocess.run([sys.executable, "-B", str(args.scripts / "bml.py"), "pack",
                           "--project", str(project), "--bml-sdk", str(sdk),
                           "--generator", args.generator, "--output", str(archive)],
                          capture_output=True, text=True, env=env)
    accept = expected == major
    assert (pack.returncode == 0) == accept and archive.exists() == accept, (module, major, pack)
    if accept:
        with zipfile.ZipFile(archive) as zf:
            assert zf.read(module.name) == binary
    else:
        with zipfile.ZipFile(archive, "w") as zf:
            zf.writestr(module.name, binary)
    local = loose / module.name
    shutil.copyfile(module, local)
    installer_loose = check_installer(args, profile, loose, local)
    installer_zip = check_installer(args, profile, packed, archive)
    assert bool(installer_loose) == bool(installer_zip) == (not accept), (module, major, installer_loose, installer_zip)

    # The Player discovers every root module, including those in nested ZIPs.
    nested_dir = directory / "nested"
    nested_dir.mkdir()
    nested = nested_dir / "Bundle.zip"
    inner = io.BytesIO()
    with zipfile.ZipFile(inner, "w") as zf:
        zf.writestr("DifferentName.BMODP", binary)
    with zipfile.ZipFile(nested, "w") as zf:
        zf.writestr("Mods.zip", inner.getvalue())
    installer_nested = check_installer(args, profile, nested_dir, nested)
    assert bool(installer_nested) == (not accept), (module, major, installer_nested)

    loaded = subprocess.run([str(host), local.name], cwd=loose, capture_output=True, text=True)
    marker_file = loose / "gate-a-constructors.txt"
    markers = marker_file.read_text().splitlines() if marker_file.exists() else []
    assert loaded.returncode == (0 if accept else 2), (module, major, loaded)
    assert markers == ([module.stem] if accept else []), (module, major, markers)
    if module.stem == "AbiGateDuplicateMajor":
        for diagnostic in (pack.stderr, installer_loose, installer_zip, installer_nested, loaded.stderr):
            assert "Duplicate key" in diagnostic, (module, diagnostic)
    if module.stem in ("AbiGateOld", "AbiGateNext") and not accept:
        for diagnostic in (pack.stderr, installer_loose, installer_zip, loaded.stderr):
            assert "mod_api_major" in diagnostic, (module, diagnostic)
    if module.stem == "AbiGateOtherRuntime" and major == 2:
        for field in ("mod_api_major", "platform", "architecture", "host_linkage"):
            assert descriptor[field] == abi[field], (module, field)
        assert descriptor["runtime"] != abi["runtime"]
        assert "ABI mismatch for runtime" in loaded.stderr, (module, loaded.stderr)
    if module.stem == "AbiGateWrongExtension" and major == 2:
        for diagnostic in (pack.stderr, installer_loose, installer_zip, installer_nested, loaded.stderr):
            assert "extension" in diagnostic.lower() and "imgui" in diagnostic.lower(), (module, diagnostic)
    pack_error = pack.stderr.strip().splitlines()[-1] if pack.stderr.strip() else ""
    return dict(sample=module.name, sha256=hashlib.sha256(binary).hexdigest(), descriptor=descriptor,
                embedded_json=raw.decode("utf-8") if raw else None,
                expected_host_major=major, accepted=accept, pack_exit=pack.returncode, pack_diagnostic=pack_error,
                installer_loose=installer_loose or "accepted", installer_zip=installer_zip or "accepted",
                installer_nested=installer_nested or "accepted",
                host_exit=loaded.returncode, host_diagnostic=loaded.stderr.strip(), constructors=markers)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--scripts", type=Path, required=True)
    parser.add_argument("--work-root", type=Path, required=True)
    parser.add_argument("--shipped", type=Path, required=True)
    parser.add_argument("--generator", required=True)
    parser.add_argument("--profile", nargs=2, action="append", required=True)
    parser.add_argument("--sample", nargs=2, action="append", required=True)
    args = parser.parse_args()
    sys.path.insert(0, str(args.scripts))
    import bml
    import bml_installer

    shipped = json.loads(args.shipped.read_bytes())
    runtime = json.loads(args.shipped.with_name("BML.runtime.abi.json").read_bytes())
    assert all(runtime[key] == value for key, value in shipped.items())
    profiles = {}
    rows = []
    with tempfile.TemporaryDirectory(dir=args.work_root) as tmp:
        for sdk_path, host_path in args.profile:
            sdk = Path(sdk_path)
            abi = bml.sdk_abi(sdk)
            profiles[abi["mod_api_major"]] = abi
            profile = Path(tmp) / str(abi["mod_api_major"])
            stage_installer_profile(profile, bml_installer, Path(host_path), abi)
            for file, expected in args.sample:
                rows.append(check_sample(bml, args, profile, sdk,
                                         Path(host_path), abi, Path(file), int(expected)))
    assert set(profiles) == {1, 2} and profiles[shipped["mod_api_major"]] == shipped
    assert dict(profiles[1], mod_api_major=2) == profiles[2]
    report = args.work_root / f'NativeAbiGate-{shipped["configuration"]}.json'
    report.write_text(json.dumps(rows, indent=2) + "\n", encoding="utf-8")
    print(f"{len(rows)} same-binary cases passed; {report}")


if __name__ == "__main__":
    main()
