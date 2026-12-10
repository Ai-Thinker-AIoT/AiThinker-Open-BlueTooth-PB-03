#!/usr/bin/env python3
"""
PhyPlus (PHY6222 / PHY6252) Intel HEX / HEX16 / HEXF packaging tool.

Subcommands:
  fixhex  <in.hex> <out.hex>
          Re-emit Intel HEX with an explicit :02000004 extended linear address
          record before every discontinuous segment (matches Keil fromelf
          --i32combined so PhyPlusKit never merges separate 0x1FFFxxxx regions).

  hex16   <in.hex> <out.hex16>
          Split every segment into <= 16 KB (0x4000) chunks with explicit
          :02000004 delimiters for PhyPlus original BLE OTA upgrade.

  hexf    --boot <otaboot.hex> --app <app.hex> --out <merged.hexf> [--hex16 <app.hex16>]
          Build a single-file PhyPlusKit flashable image (.hexf) containing:
            - 0x11002000: 1st bootinfo partition table (for OTA bootloader)
            - 0x11005000: OTA bootloader SRAM partitions
            - 0x1100B000+: OTA bootloader XIP partitions
            - 0x11003000: 2nd bootinfo partition table with CRC16-0xA001 (for App)
            - 0x11011000: App SRAM partitions (60 KB bank, single-bank 512 KB layout)
            - 0x11020000+: App XIP partitions (<= 16 KB chunks)
"""

import argparse
import struct
import sys
from typing import List, Tuple

# 512 KB Single-Bank PhyPlus OTA Flash Layout (matches components/profiles/ota/ota_flash.h)
OTAF_BASE_ADDR         = 0x11000000
OTAF_1ST_BOOTINFO_ADDR = 0x11002000
OTAF_2ND_BOOTINFO_ADDR = 0x11003000
OTAF_BOOT_SRAM_FLASH   = 0x11005000
OTAF_APP_BANK_0_ADDR   = 0x11011000
OTAF_APP_BANK_0_SIZE   = 60 * 1024  # 0xF000 (0x11011000 .. 0x1101FFFF)
OTAF_PARTITION_NUM_MAX = 32
OTA_CHUNK_MAX_SIZE     = 0x4000     # 16 KB max per OTA partition
APP_ENTRY_ADDR         = 0x1FFF1838
PART_PAD_GAP_BYTES     = 8          # 8-byte 0x00 separator between SRAM partitions

# Memory regions that App SRAM partitions must NOT overwrite during OTA_internal_flash boot
ROM_RUNTIME_RAM_RANGE  = (0x1FFF0800, 0x1FFF1838)
BOOT_OTA_SECTOR_RANGE  = (0x1FFFB300, 0x1FFFC000)


def crc16_phy(data: bytes, init: int = 0) -> int:
    """CRC16-IBM / Modbus (polynomial 0xA001, init 0), identical to ota_flash.c."""
    crc = init
    for b in data:
        crc ^= b
        for _ in range(8):
            if crc & 1:
                crc = (crc >> 1) ^ 0xA001
            else:
                crc >>= 1
    return crc & 0xFFFF


def parse_ihex(path: str, split_on_gap: bool = True) -> List[Tuple[int, bytes]]:
    """
    Parse an Intel HEX file into a list of (start_addr, data) segments.

    When split_on_gap=True (default), a new segment starts whenever either a
    :02000004 record appears OR the byte address jumps discontinuously.
    When split_on_gap=False (PhyPlusKit raw-hex emulation), gaps within the
    same :02000004 block are filled with 0xFF.
    """
    hi = 0
    segs: List[Tuple[int, bytes]] = []
    cur_start = None
    cur_end = None
    buf = bytearray()

    with open(path, "r", encoding="ascii") as f:
        for line_no, raw in enumerate(f, 1):
            line = raw.strip()
            if not line:
                continue
            if not line.startswith(":"):
                raise ValueError(f"{path}:{line_no}: invalid Intel HEX line")
            n = int(line[1:3], 16)
            off = int(line[3:7], 16)
            rec_type = int(line[7:9], 16)
            payload = bytes.fromhex(line[9 : 9 + 2 * n])

            if rec_type == 4:
                if cur_start is not None:
                    segs.append((cur_start, bytes(buf)))
                    cur_start = cur_end = None
                    buf = bytearray()
                hi = int.from_bytes(payload, "big") << 16
            elif rec_type == 0:
                addr = hi + off
                if cur_start is None:
                    cur_start = addr
                    cur_end = addr
                    buf = bytearray()
                elif addr != cur_end:
                    if split_on_gap or addr < cur_end:
                        segs.append((cur_start, bytes(buf)))
                        cur_start = addr
                        cur_end = addr
                        buf = bytearray()
                    else:
                        buf.extend(b"\xFF" * (addr - cur_end))
                        cur_end = addr
                buf.extend(payload)
                cur_end += n
            elif rec_type == 1:
                if cur_start is not None:
                    segs.append((cur_start, bytes(buf)))
                break
            elif rec_type in (2, 3, 5):
                continue
            else:
                raise ValueError(f"{path}:{line_no}: unsupported record type {rec_type}")

    return segs


def _ihex_line(rec_type: int, addr16: int, payload: bytes) -> str:
    n = len(payload)
    body = bytes([n, (addr16 >> 8) & 0xFF, addr16 & 0xFF, rec_type]) + payload
    cksum = (-sum(body)) & 0xFF
    return ":" + body.hex().upper() + f"{cksum:02X}\r\n"


def write_ihex(path: str, segments: List[Tuple[int, bytes]], force_ext_per_seg: bool = True) -> None:
    """
    Write (addr, data) segments to Intel HEX (CRLF, 16 bytes/line).
    When force_ext_per_seg=True, every segment starts with an explicit :02000004
    record (matching Keil fromelf --i32combined and PhyPlusKit expectations).
    """
    lines: List[str] = []
    last_hi = None

    for start_addr, data in segments:
        if not data:
            continue
        pos = 0
        first_in_seg = True
        while pos < len(data):
            addr = start_addr + pos
            hi = (addr >> 16) & 0xFFFF
            lo = addr & 0xFFFF
            if (force_ext_per_seg and first_in_seg) or (hi != last_hi):
                lines.append(_ihex_line(4, 0, struct.pack(">H", hi)))
                last_hi = hi
                first_in_seg = False
            # Do not cross 64 KB boundary within a single record
            max_before_wrap = 0x10000 - lo
            chunk_len = min(16, len(data) - pos, max_before_wrap)
            lines.append(_ihex_line(0, lo, data[pos : pos + chunk_len]))
            pos += chunk_len

    lines.append(_ihex_line(1, 0, b""))
    with open(path, "wb") as f:
        f.write("".join(lines).encode("ascii"))


def split_chunks(segments: List[Tuple[int, bytes]], max_size: int = OTA_CHUNK_MAX_SIZE) -> List[Tuple[int, bytes]]:
    """Split each segment into chunks of <= max_size bytes without crossing 64 KB boundaries."""
    chunks: List[Tuple[int, bytes]] = []
    for start_addr, data in segments:
        pos = 0
        while pos < len(data):
            addr = start_addr + pos
            max_before_64k = 0x10000 - (addr & 0xFFFF)
            take = min(max_size, len(data) - pos, max_before_64k)
            chunks.append((addr, data[pos : pos + take]))
            pos += take
    return chunks


def is_xip_addr(addr: int) -> bool:
    return (addr & 0xFF000000) == OTAF_BASE_ADDR


def align4(val: int) -> int:
    return (val + 3) & ~3


def ranges_overlap(a0: int, a1: int, b0: int, b1: int) -> bool:
    return (a0 < b1) and (b0 < a1)


def validate_app_segments(app_chunks: List[Tuple[int, bytes]], allow_unsafe: bool = False) -> None:
    if len(app_chunks) == 0:
        raise ValueError("App image contains no loadable segments")
    if len(app_chunks) > OTAF_PARTITION_NUM_MAX:
        raise ValueError(
            f"App partition count {len(app_chunks)} exceeds OTAF_PARTITION_NUM_MAX ({OTAF_PARTITION_NUM_MAX})"
        )

    has_entry = any(addr <= APP_ENTRY_ADDR < (addr + len(data)) for addr, data in app_chunks)
    if not has_entry:
        raise ValueError(f"App image has no segment covering 0x{APP_ENTRY_ADDR:08X} vector table!")

    if allow_unsafe:
        return

    for addr, data in app_chunks:
        end = addr + len(data)
        if ranges_overlap(addr, end, *ROM_RUNTIME_RAM_RANGE):
            raise ValueError(
                f"App segment 0x{addr:08X}..0x{end:08X} overlaps ROM runtime RAM "
                f"0x{ROM_RUNTIME_RAM_RANGE[0]:08X}..0x{ROM_RUNTIME_RAM_RANGE[1]:08X}!"
            )
        if ranges_overlap(addr, end, *BOOT_OTA_SECTOR_RANGE):
            raise ValueError(
                f"App segment 0x{addr:08X}..0x{end:08X} overlaps bootloader OTA_SECTOR "
                f"0x{BOOT_OTA_SECTOR_RANGE[0]:08X}..0x{BOOT_OTA_SECTOR_RANGE[1]:08X}!"
            )


def pack_sram_bank(chunks: List[Tuple[int, bytes]], base_offset: int) -> Tuple[bytes, List[Tuple[int, int, int, int]]]:
    """
    Pack SRAM chunks sequentially with 4-byte alignment and 8-byte 0x00 gap between partitions.
    Returns (bank_bytes, [(flash_offset, run_addr, size, crc16), ...]).
    """
    bank = bytearray()
    entries: List[Tuple[int, int, int, int]] = []
    for idx, (run_addr, data) in enumerate(chunks):
        off = base_offset + len(bank)
        entries.append((off, run_addr, len(data), crc16_phy(data)))
        bank.extend(data)
        if idx + 1 < len(chunks):
            pad_align = align4(len(bank)) - len(bank)
            bank.extend(b"\x00" * (pad_align + PART_PAD_GAP_BYTES))
    return bytes(bank), entries


def build_hexf_segments(
    boot_segs: List[Tuple[int, bytes]],
    app_chunks: List[Tuple[int, bytes]],
    allow_unsafe: bool = False,
) -> List[Tuple[int, bytes]]:
    validate_app_segments(app_chunks, allow_unsafe=allow_unsafe)

    # --- 1. OTA Bootloader (1st bootinfo @ 0x11002000, SRAM @ 0x11005000, XIP @ 0x1100B000+) ---
    boot_xip = [(a, d) for a, d in boot_segs if is_xip_addr(a)]
    boot_sram = [(a, d) for a, d in boot_segs if not is_xip_addr(a)]

    boot_sram_bank, boot_sram_entries = pack_sram_bank(
        boot_sram, base_offset=(OTAF_BOOT_SRAM_FLASH - OTAF_BASE_ADDR)
    )

    if boot_xip:
        min_boot_xip = min(a for a, _ in boot_xip)
        if (OTAF_BOOT_SRAM_FLASH + len(boot_sram_bank)) > min_boot_xip:
            raise ValueError(
                f"Bootloader SRAM bank overflows into XIP: "
                f"0x{OTAF_BOOT_SRAM_FLASH + len(boot_sram_bank):08X} > 0x{min_boot_xip:08X}"
            )

    # Match PhyPlusKit 1st bootinfo ordering: XIP entries (descending flash addr) + SRAM entries
    boot_table_entries: List[Tuple[int, int, int, int]] = []
    for addr, data in sorted(boot_xip, key=lambda x: x[0], reverse=True):
        boot_table_entries.append((addr, len(data), addr, 0xFFFFFFFF))
    for flash_off, run_addr, size, _ in boot_sram_entries:
        boot_table_entries.append((flash_off, size, run_addr, 0xFFFFFFFF))

    boot1 = bytearray(b"\xFF" * 0x100)
    struct.pack_into("<IIII", boot1, 0, len(boot_table_entries), 0xFFFFFFFF, APP_ENTRY_ADDR, 0xFFFFFFFF)
    for faddr, size, raddr, rsv in boot_table_entries:
        boot1.extend(struct.pack("<IIII", faddr, size, raddr, rsv))

    # --- 2. Application (2nd bootinfo @ 0x11003000, SRAM @ 0x11011000, XIP @ 0x11020000+) ---
    app_xip = [(a, d) for a, d in app_chunks if is_xip_addr(a)]
    app_sram = [(a, d) for a, d in app_chunks if not is_xip_addr(a)]

    app_sram_bank, app_sram_entries = pack_sram_bank(app_sram, base_offset=0)
    if len(app_sram_bank) > OTAF_APP_BANK_0_SIZE:
        raise ValueError(
            f"App SRAM bank size {len(app_sram_bank)} bytes exceeds 60 KB bank limit ({OTAF_APP_BANK_0_SIZE})"
        )

    boot2 = bytearray()
    boot2.extend(struct.pack("<IIII", len(app_xip) + len(app_sram_entries), 0, 0, 0))
    for addr, data in app_xip:
        boot2.extend(struct.pack("<IIII", addr, addr, len(data), crc16_phy(data)))
    for flash_off, run_addr, size, csum in app_sram_entries:
        boot2.extend(struct.pack("<IIII", flash_off, run_addr, size, csum))

    # Assemble output segments in PhyPlusKit order
    out_segs: List[Tuple[int, bytes]] = []
    out_segs.append((OTAF_1ST_BOOTINFO_ADDR, bytes(boot1)))
    for addr, data in boot_xip:
        out_segs.append((addr, data))
    if boot_sram_bank:
        out_segs.append((OTAF_BOOT_SRAM_FLASH, boot_sram_bank))
    out_segs.append((OTAF_2ND_BOOTINFO_ADDR, bytes(boot2)))
    if app_sram_bank:
        out_segs.append((OTAF_APP_BANK_0_ADDR, app_sram_bank))
    for addr, data in app_xip:
        out_segs.append((addr, data))

    return out_segs


def cmd_fixhex(args: argparse.Namespace) -> None:
    segs = parse_ihex(args.input, split_on_gap=True)
    write_ihex(args.output, segs, force_ext_per_seg=True)
    print(f"[HEX]   {args.output} ({len(segs)} segments, Keil fromelf compatible)")


def cmd_hex16(args: argparse.Namespace) -> None:
    segs = parse_ihex(args.input, split_on_gap=(not args.emulate_raw_hex))
    chunks = split_chunks(segs, OTA_CHUNK_MAX_SIZE)
    validate_app_segments(chunks, allow_unsafe=args.emulate_raw_hex)
    write_ihex(args.output, chunks, force_ext_per_seg=True)
    sram_bytes = sum(len(d) for a, d in chunks if not is_xip_addr(a))
    xip_bytes = sum(len(d) for a, d in chunks if is_xip_addr(a))
    print(
        f"[HEX16] {args.output} ({len(chunks)} chunks: XIP {xip_bytes} B, SRAM {sram_bytes} B)"
    )


def cmd_hexf(args: argparse.Namespace) -> None:
    boot_segs = parse_ihex(args.boot, split_on_gap=True)
    app_segs = parse_ihex(args.app, split_on_gap=(not args.emulate_raw_hex))
    app_chunks = split_chunks(app_segs, OTA_CHUNK_MAX_SIZE)

    if args.hex16:
        validate_app_segments(app_chunks, allow_unsafe=args.emulate_raw_hex)
        write_ihex(args.hex16, app_chunks, force_ext_per_seg=True)

    hexf_segs = build_hexf_segments(boot_segs, app_chunks, allow_unsafe=args.emulate_raw_hex)
    write_ihex(args.out, hexf_segs, force_ext_per_seg=True)

    app_sram_total = sum(len(d) for a, d in hexf_segs if a == OTAF_APP_BANK_0_ADDR)
    app_xip_total = sum(len(d) for a, d in app_chunks if is_xip_addr(a))
    print(
        f"[HEXF]  {args.out} (App: {len(app_chunks)} parts, "
        f"SRAM bank {app_sram_total}/{OTAF_APP_BANK_0_SIZE} B, XIP {app_xip_total} B)"
    )


def main() -> None:
    parser = argparse.ArgumentParser(description="PhyPlus HEX / HEX16 / HEXF packaging tool")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_fix = sub.add_parser("fixhex", help="Re-emit Keil-compatible multi-segment Intel HEX")
    p_fix.add_argument("input")
    p_fix.add_argument("output")
    p_fix.set_defaults(func=cmd_fixhex)

    p_h16 = sub.add_parser("hex16", help="Generate <=16KB chunked OTA .hex16 file")
    p_h16.add_argument("input")
    p_h16.add_argument("output")
    p_h16.add_argument("--emulate-raw-hex", action="store_true", help=argparse.SUPPRESS)
    p_h16.set_defaults(func=cmd_hex16)

    p_hf = sub.add_parser("hexf", help="Merge OTA bootloader + app into .hexf flash image")
    p_hf.add_argument("--boot", required=True, help="OTA bootloader .hex (e.g. PB-03_v315_otaboot.hex)")
    p_hf.add_argument("--app", required=True, help="Application .hex or .hex16")
    p_hf.add_argument("--out", required=True, help="Output merged .hexf path")
    p_hf.add_argument("--hex16", help="Optional path to also write .hex16")
    p_hf.add_argument("--emulate-raw-hex", action="store_true", help=argparse.SUPPRESS)
    p_hf.set_defaults(func=cmd_hexf)

    args = parser.parse_args()
    args.func(args)


if __name__ == "__main__":
    try:
        main()
    except Exception as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        sys.exit(1)
