"""Shared synthetic binary and ABI record builders for SDK/updater/installer tests."""

from __future__ import annotations

import json
import struct
from typing import Any


def make_abi_record(abi: dict[str, Any]) -> bytes:
    payload = json.dumps(abi, separators=(",", ":")).encode("utf-8")
    return b"BMLABI\x00\x01" + struct.pack("<II", len(payload), 0) + payload + b"\x00"


def make_pe_binary(
    arch: str,
    executable: bool,
    abi: dict[str, Any] | None = None,
    virtual_size: int | None = None,
    raw_override: bytes | None = None,
) -> bytes:
    is64 = arch != "x86"
    opt_size = 224 if arch == "x86" else 240
    raw_off = 0x200
    buf = bytearray(raw_off if (abi is not None or raw_override is not None) else 128)
    buf[0:2] = b"MZ"
    struct.pack_into("<I", buf, 0x3C, 64)
    buf[64:68] = b"PE\0\0"
    machine = {"x86": 0x014C, "x64": 0x8664, "arm64": 0xAA64}[arch]
    magic = 0x010B if arch == "x86" else 0x020B
    has_sec = abi is not None or raw_override is not None
    struct.pack_into("<HH", buf, 68, machine, 1 if has_sec else 0)
    struct.pack_into("<HHH", buf, 64 + 20, opt_size, 0 if executable else 0x2000, magic)
    if has_sec:
        rec = raw_override if raw_override is not None else make_abi_record(abi or {})
        vsize = len(rec) if virtual_size is None else virtual_size
        sec_off = 64 + 24 + opt_size
        buf[sec_off : sec_off + 8] = b".bmlabi\x00"
        struct.pack_into("<III", buf, sec_off + 8, vsize, 0, len(rec))
        struct.pack_into("<I", buf, sec_off + 20, raw_off)
        buf.extend(rec)
    return bytes(buf)


def make_elf_binary(
    arch: str,
    executable: bool,
    abi: dict[str, Any] | None = None,
    big_endian: bool = False,
    shn_xindex: bool = False,
) -> bytes:
    is64 = arch != "x86"
    e_type = 2 if executable else 3
    e_machine = {"x86": 3, "x64": 62, "arm64": 183}[arch]
    endian = ">" if big_endian else "<"
    data_enc = 2 if big_endian else 1
    if abi is None:
        buf = bytearray(128)
        buf[0:4] = b"\x7fELF"
        buf[4] = 2 if is64 else 1
        buf[5] = data_enc
        struct.pack_into(f"{endian}HH", buf, 16, e_type, e_machine)
        return bytes(buf)

    rec = make_abi_record(abi)
    strtab = bytearray(b"\x00.shstrtab\x00.bmlabi\x00")
    hdr_size = 64 if is64 else 52
    buf = bytearray(hdr_size)
    buf[0:4] = b"\x7fELF"
    buf[4:7] = bytes((2 if is64 else 1, data_enc, 1))
    struct.pack_into(f"{endian}HHI", buf, 16, e_type, e_machine, 1)
    str_off = len(buf)
    buf.extend(strtab)
    abi_off = len(buf)
    buf.extend(rec)
    sh_off = len(buf)
    sh_num = 3
    shstr_idx = 1

    if is64:
        buf.extend(
            struct.pack(
                f"{endian}IIQQQQIIQQ",
                0,
                0,
                0,
                0,
                0,
                sh_num if shn_xindex else 0,
                shstr_idx if shn_xindex else 0,
                0,
                1,
                0,
            )
        )
        buf.extend(struct.pack(f"{endian}IIQQQQIIQQ", 1, 3, 0, 0, str_off, len(strtab), 0, 0, 1, 0))
        buf.extend(struct.pack(f"{endian}IIQQQQIIQQ", 11, 1, 0, 0, abi_off, len(rec), 0, 0, 1, 0))
        struct.pack_into(f"{endian}Q", buf, 40, sh_off)
        struct.pack_into(
            f"{endian}HHH",
            buf,
            58,
            64,
            0 if shn_xindex else sh_num,
            0xFFFF if shn_xindex else shstr_idx,
        )
    else:
        buf.extend(
            struct.pack(
                f"{endian}IIIIIIIIII",
                0,
                0,
                0,
                0,
                0,
                sh_num if shn_xindex else 0,
                shstr_idx if shn_xindex else 0,
                0,
                1,
                0,
            )
        )
        buf.extend(struct.pack(f"{endian}IIIIIIIIII", 1, 3, 0, 0, str_off, len(strtab), 0, 0, 1, 0))
        buf.extend(struct.pack(f"{endian}IIIIIIIIII", 11, 1, 0, 0, abi_off, len(rec), 0, 0, 1, 0))
        struct.pack_into(f"{endian}I", buf, 32, sh_off)
        struct.pack_into(
            f"{endian}HHH",
            buf,
            46,
            40,
            0 if shn_xindex else sh_num,
            0xFFFF if shn_xindex else shstr_idx,
        )
    return bytes(buf)


def make_thin_macho(
    arch: str,
    executable: bool,
    abi: dict[str, Any] | None = None,
    is32: bool = False,
    big_endian: bool = False,
) -> bytes:
    cputype = {"x64": 0x01000007, "arm64": 0x0100000C, "x86": 0x00000007}[arch]
    filetype = 2 if executable else 6
    endian = ">" if big_endian else "<"
    magic = 0xFEEDFACE if is32 else 0xFEEDFACF
    if abi is None:
        buf = bytearray(128)
        struct.pack_into(f"{endian}IIII", buf, 0, magic, cputype, 0, filetype)
        return bytes(buf)

    rec = make_abi_record(abi)
    if is32:
        cmdsize = 56 + 68
        sec_off = 28 + cmdsize
        buf = bytearray(struct.pack(f"{endian}IIIIIII", magic, cputype, 0, filetype, 1, cmdsize, 0))
        buf.extend(struct.pack(f"{endian}II16sIIIIIIII", 0x01, cmdsize, b"__TEXT", 0, 0x1000, 0, sec_off + len(rec), 5, 5, 1, 0))
        buf.extend(struct.pack(f"{endian}16s16sIIIIIIIII", b"__bmlabi", b"__TEXT", 0, len(rec), sec_off, 2, 0, 0, 0, 0, 0))
        buf.extend(rec)
        return bytes(buf)

    cmdsize = 72 + 80
    sec_off = 32 + cmdsize
    buf = bytearray(struct.pack(f"{endian}IIIIIIII", magic, cputype, 0, filetype, 1, cmdsize, 0, 0))
    buf.extend(struct.pack(f"{endian}II16sQQQQIIII", 0x19, cmdsize, b"__TEXT", 0, 0x1000, 0, sec_off + len(rec), 5, 5, 1, 0))
    buf.extend(struct.pack(f"{endian}16s16sQQIIIIIIII", b"__bmlabi", b"__TEXT", 0, len(rec), sec_off, 2, 0, 0, 0, 0, 0, 0))
    buf.extend(rec)
    return bytes(buf)


def make_fat_macho(slices: list[tuple[str, bytes]], fat64: bool = False) -> bytes:
    cpu_map = {"x64": 0x01000007, "arm64": 0x0100000C, "x86": 0x00000007}
    magic = 0xCAFEBABF if fat64 else 0xCAFEBABE
    entry_size = 32 if fat64 else 20
    offset = 8 + len(slices) * entry_size
    header = bytearray(struct.pack(">II", magic, len(slices)))
    body = bytearray()
    for arch, slice_bytes in slices:
        if fat64:
            header.extend(struct.pack(">IIQQII", cpu_map[arch], 0, offset, len(slice_bytes), 0, 0))
        else:
            header.extend(struct.pack(">IIIII", cpu_map[arch], 0, offset, len(slice_bytes), 0))
        body.extend(slice_bytes)
        offset += len(slice_bytes)
    return bytes(header) + bytes(body)


def fake_binary(plat: str, arch: str, executable: bool, abi: dict[str, Any] | None = None) -> bytes:
    if plat == "windows":
        return make_pe_binary(arch, executable, abi)
    if plat == "linux":
        return make_elf_binary(arch, executable, abi)
    if plat == "macos":
        return make_thin_macho(arch, executable, abi)
    raise ValueError(plat)
