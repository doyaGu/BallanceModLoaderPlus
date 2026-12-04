#!/usr/bin/env python3
"""Verify the built BML shared library (and optional MSVC import library) export table.

Checks:
1. All 68 retained BML.h exports are exported (and match include/BML/BML.h).
2. All 78 removed legacy BML.h exports (37 *A/*W pairs + 4 ACP conversion helpers) are absent.
3. All other public C ABI exports (Defines.h, Interface.h, DataShare.h, Imc.h) and CK plugin
   entry points are present, and no unexpected BML_* symbol leaks into the export table.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import re
import shutil
import subprocess
import sys


RETAINED_BML_H_EXPORTS = (
    # Version
    "BML_GetVersion",
    "BML_GetVersionString",
    # Heap & free helpers
    "BML_Malloc",
    "BML_Calloc",
    "BML_Realloc",
    "BML_Free",
    "BML_FreeString",
    "BML_FreeWString",
    "BML_FreeStringArray",
    "BML_FreeWStringArray",
    # String utilities
    "BML_Strdup",
    "BML_SplitString",
    "BML_SplitStringChar",
    "BML_TrimString",
    "BML_TrimStringCopy",
    "BML_JoinString",
    "BML_JoinStringChar",
    "BML_ToLower",
    "BML_ToUpper",
    "BML_StartsWith",
    "BML_EndsWith",
    "BML_Contains",
    # Explicit UTF-8 / UTF-16 conversions
    "BML_Utf8ToUtf16",
    "BML_Utf16ToUtf8",
    # Hashes & escape/terminal utilities
    "BML_HashString",
    "BML_HashWString",
    "BML_UnescapeString",
    "BML_EscapeString",
    "BML_StripAnsiCodes",
    # UTF-8 file & directory operations (10)
    "BML_FileExistsUtf8",
    "BML_DirectoryExistsUtf8",
    "BML_PathExistsUtf8",
    "BML_CreateDirectoryUtf8",
    "BML_CreateFileTreeUtf8",
    "BML_DeleteFileUtf8",
    "BML_DeleteDirectoryUtf8",
    "BML_CopyFileUtf8",
    "BML_MoveFileUtf8",
    "BML_ExtractZipUtf8",
    # Lexical UTF-8 path manipulation (14)
    "BML_GetDriveUtf8",
    "BML_GetDirectoryUtf8",
    "BML_GetDriveAndDirectoryUtf8",
    "BML_GetFileNameUtf8",
    "BML_GetExtensionUtf8",
    "BML_RemoveExtensionUtf8",
    "BML_CombinePathUtf8",
    "BML_NormalizePathUtf8",
    "BML_IsPathValidUtf8",
    "BML_IsAbsolutePathUtf8",
    "BML_IsRelativePathUtf8",
    "BML_IsPathRootedUtf8",
    "BML_ResolvePathUtf8",
    "BML_MakeRelativePathUtf8",
    # System paths & attributes (6)
    "BML_GetTempPathUtf8",
    "BML_GetCurrentDirectoryUtf8",
    "BML_SetCurrentDirectoryUtf8",
    "BML_GetExecutablePathUtf8",
    "BML_GetFileSizeUtf8",
    "BML_GetFileTimeUtf8",
    # UTF-8 file I/O, temp files & directory listing (9 = 7 + 2 Ex)
    "BML_ReadTextFileUtf8",
    "BML_WriteTextFileUtf8",
    "BML_ReadBinaryFileUtf8",
    "BML_WriteBinaryFileUtf8",
    "BML_CreateTempFileUtf8",
    "BML_ListFilesUtf8",
    "BML_ListFilesUtf8Ex",
    "BML_ListDirectoriesUtf8",
    "BML_ListDirectoriesUtf8Ex",
)

REMOVED_AW_STEMS = (
    # File operations (10)
    "FileExists",
    "DirectoryExists",
    "PathExists",
    "CreateDirectory",
    "CreateFileTree",
    "DeleteFile",
    "DeleteDirectory",
    "CopyFile",
    "MoveFile",
    "ExtractZip",
    # Lexical paths (14)
    "GetDrive",
    "GetDirectory",
    "GetDriveAndDirectory",
    "GetFileName",
    "GetExtension",
    "RemoveExtension",
    "CombinePath",
    "NormalizePath",
    "IsPathValid",
    "IsAbsolutePath",
    "IsRelativePath",
    "IsPathRooted",
    "ResolvePath",
    "MakeRelativePath",
    # System paths & attributes (6)
    "GetTempPath",
    "GetCurrentDirectory",
    "SetCurrentDirectory",
    "GetExecutablePath",
    "GetFileSize",
    "GetFileTime",
    # File I/O & listing (7)
    "ReadTextFile",
    "WriteTextFile",
    "ReadBinaryFile",
    "WriteBinaryFile",
    "CreateTempFile",
    "ListFiles",
    "ListDirectories",
)

REMOVED_BML_H_EXPORTS = tuple(
    [f"BML_{stem}{suffix}" for stem in REMOVED_AW_STEMS for suffix in ("A", "W")]
    + [
        "BML_AnsiToUtf16",
        "BML_Utf16ToAnsi",
        "BML_ToWString",
        "BML_ToString",
    ]
)

OTHER_PUBLIC_BML_EXPORTS = (
    # Defines.h (1)
    "BML_GetErrorString",
    # Interface.h (4)
    "BML_GetInterface",
    "BML_GetModInterfaceFor",
    "BML_RegisterInterface",
    "BML_UnregisterInterface",
    # DataShare.h (12)
    "BML_GetDataShare",
    "BML_DataShare_AddRef",
    "BML_DataShare_Release",
    "BML_DataShare_Set",
    "BML_DataShare_Remove",
    "BML_DataShare_Get",
    "BML_DataShare_Copy",
    "BML_DataShare_CopyEx",
    "BML_DataShare_Has",
    "BML_DataShare_SizeOf",
    "BML_DataShare_Watch",
    "BML_DataShare_CancelWatch",
    # Imc.h (25)
    "BML_Imc_OpenClient",
    "BML_Imc_CloseClient",
    "BML_Imc_GetRpcId",
    "BML_Imc_GetTopicId",
    "BML_Imc_GetPayloadTypeId",
    "BML_Imc_IsRpcAvailable",
    "BML_Imc_RegisterRpc",
    "BML_Imc_UnregisterRpc",
    "BML_Imc_CallRpc",
    "BML_Imc_ResponseReserve",
    "BML_Imc_ResponseCommit",
    "BML_Imc_ResponseWrite",
    "BML_Imc_FutureGetState",
    "BML_Imc_FutureAwait",
    "BML_Imc_FutureCancel",
    "BML_Imc_FutureGetResult",
    "BML_Imc_FutureGetError",
    "BML_Imc_FutureOnComplete",
    "BML_Imc_FutureRelease",
    "BML_Imc_Subscribe",
    "BML_Imc_Unsubscribe",
    "BML_Imc_GetSubscriptionDroppedCount",
    "BML_Imc_Publish",
    "BML_Imc_GetTopicSubscriberCount",
    "BML_Imc_GetStats",
)

CK_PLUGIN_EXPORTS = (
    "CKGetPluginInfoCount",
    "CKGetPluginInfo",
    "RegisterBehaviorDeclarations",
)

assert len(RETAINED_BML_H_EXPORTS) == 68
assert len(REMOVED_AW_STEMS) == 37
assert len(REMOVED_BML_H_EXPORTS) == 78


def run_tool(cmd: list[str]) -> str:
    result = subprocess.run(
        cmd,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        encoding="utf-8",
        errors="replace",
    )
    if result.returncode != 0:
        raise RuntimeError(f"Command failed ({result.returncode}): {cmd}\n{result.stdout}")
    return result.stdout


def parse_dumpbin_dll_exports(output: str) -> set[str]:
    symbols: set[str] = set()
    # Format: "    1    0 00012340 BML_GetVersion" or "1 0 00012340 BML_GetVersion = ..."
    row_re = re.compile(r"^\s*\d+\s+[0-9A-Fa-f]+\s+[0-9A-Fa-f]+\s+([A-Za-z0-9_@?$]+)")
    for line in output.splitlines():
        match = row_re.match(line)
        if match:
            symbols.add(match.group(1))
    return symbols


def parse_dumpbin_lib_exports(output: str) -> set[str]:
    symbols: set[str] = set()
    in_exports = False
    for line in output.splitlines():
        stripped = line.strip()
        if stripped.startswith("Exports"):
            in_exports = True
            continue
        if in_exports and stripped.startswith("Summary"):
            break
        if not in_exports or not stripped or stripped.startswith("ordinal"):
            continue
        # x86 cdecl entries appear as "_BML_GetVersion"; x64 entries as "BML_GetVersion"
        token = stripped.split()[0]
        if token.startswith("_") and not token.startswith("__"):
            token = token[1:]
        symbols.add(token)
    return symbols


def parse_nm_exports(output: str, strip_leading_underscore: bool) -> set[str]:
    symbols: set[str] = set()
    for line in output.splitlines():
        parts = line.strip().split()
        if len(parts) < 3:
            continue
        sym_type = parts[1]
        if len(sym_type) != 1 or not sym_type.isupper() or sym_type == "U":
            continue
        name = parts[2]
        # Strip ELF symbol version suffix (e.g. foo@@VER)
        if "@" in name:
            name = name.split("@", 1)[0]
        if strip_leading_underscore and name.startswith("_"):
            name = name[1:]
        symbols.add(name)
    return symbols


def extract_binary_exports(binary: Path, dumpbin: Path | None, nm_tool: str | None) -> set[str]:
    if sys.platform == "win32":
        if dumpbin and dumpbin.is_file():
            out = run_tool([str(dumpbin), "/nologo", "/exports", str(binary)])
            return parse_dumpbin_dll_exports(out)
        objdump = shutil.which("objdump") or shutil.which("llvm-objdump")
        if objdump:
            out = run_tool([objdump, "-p", str(binary)])
            symbols: set[str] = set()
            in_table = False
            for line in out.splitlines():
                if "[Ordinal/Name Pointer] Table" in line:
                    in_table = True
                    continue
                if in_table:
                    m = re.match(r"^\s*\[\s*\d+\]\s+([A-Za-z0-9_@?$]+)", line)
                    if m:
                        symbols.add(m.group(1))
                    elif line.strip() == "":
                        in_table = False
            return symbols
        raise RuntimeError("Neither dumpbin nor objdump was found on Windows")

    nm = nm_tool or shutil.which("nm")
    if not nm:
        raise RuntimeError("nm tool was not found")

    if sys.platform == "darwin":
        out = run_tool([nm, "-gU", str(binary)])
        return parse_nm_exports(out, strip_leading_underscore=True)

    out = run_tool([nm, "-D", "--defined-only", str(binary)])
    return parse_nm_exports(out, strip_leading_underscore=False)


def verify_export_set(label: str, exported: set[str]) -> list[str]:
    errors: list[str] = []

    retained_set = set(RETAINED_BML_H_EXPORTS)
    removed_set = set(REMOVED_BML_H_EXPORTS)
    other_bml_set = set(OTHER_PUBLIC_BML_EXPORTS)
    expected_all_bml = retained_set | other_bml_set

    missing_bml_h = sorted(retained_set - exported)
    if missing_bml_h:
        errors.append(f"[{label}] Missing retained BML.h exports ({len(missing_bml_h)}): {missing_bml_h}")

    present_removed = sorted(removed_set & exported)
    if present_removed:
        errors.append(f"[{label}] Removed legacy BML.h exports still present ({len(present_removed)}): {present_removed}")

    missing_other = sorted(other_bml_set - exported)
    if missing_other:
        errors.append(f"[{label}] Missing public C ABI exports ({len(missing_other)}): {missing_other}")

    missing_ck = sorted(set(CK_PLUGIN_EXPORTS) - exported)
    if missing_ck:
        errors.append(f"[{label}] Missing CK plugin entry exports: {missing_ck}")

    actual_bml = {sym for sym in exported if sym.startswith("BML_")}
    unexpected_bml = sorted(actual_bml - expected_all_bml)
    if unexpected_bml:
        errors.append(f"[{label}] Unexpected BML_* exports ({len(unexpected_bml)}): {unexpected_bml}")

    return errors


def verify_header_sync(header: Path) -> list[str]:
    text = header.read_text(encoding="utf-8")
    declared = re.findall(r"BML_EXPORT\s+[^;]*?\b(BML_[A-Za-z0-9_]+)\s*\(", text)
    declared_set = set(declared)
    expected_set = set(RETAINED_BML_H_EXPORTS)
    errors: list[str] = []
    if len(declared) != len(declared_set):
        errors.append(f"[header] Duplicate declarations found in {header}")
    if declared_set != expected_set:
        missing = sorted(expected_set - declared_set)
        extra = sorted(declared_set - expected_set)
        errors.append(f"[header] {header} drifted from allowlist: missing={missing}, extra={extra}")
    return errors


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True, type=Path)
    parser.add_argument("--header", type=Path)
    parser.add_argument("--import-lib", type=Path)
    parser.add_argument("--dumpbin", type=Path)
    parser.add_argument("--nm", default="")
    args = parser.parse_args()

    errors: list[str] = []
    if args.header:
        errors.extend(verify_header_sync(args.header))

    binary_exports = extract_binary_exports(args.binary, args.dumpbin, args.nm or None)
    errors.extend(verify_export_set(args.binary.name, binary_exports))

    if args.import_lib and args.import_lib.is_file() and args.dumpbin and args.dumpbin.is_file():
        lib_out = run_tool([str(args.dumpbin), "/nologo", "/exports", str(args.import_lib)])
        lib_exports = parse_dumpbin_lib_exports(lib_out)
        errors.extend(verify_export_set(args.import_lib.name, lib_exports))

    if errors:
        for err in errors:
            print(err, file=sys.stderr)
        return 1

    print(
        f"Export ABI check passed for {args.binary.name}: "
        f"{len(RETAINED_BML_H_EXPORTS)} BML.h exports present, "
        f"{len(REMOVED_BML_H_EXPORTS)} legacy exports absent, "
        f"{len(OTHER_PUBLIC_BML_EXPORTS)} other C ABI exports present."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
