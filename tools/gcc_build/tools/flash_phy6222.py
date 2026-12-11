#!/usr/bin/env python3
"""
PB-03 (PHY6222 / PHY6252) Linux UART ISP Flashing & Serial Monitor Tool.

Implements the PHY6222 ROM UART bootloader protocol (9600-baud UXTDWU handshake
-> 115200-baud rdrev+, spifs/sfmod/cpnum, AP_SPIF hardware unlock/erase/verify,
cpbin + checksum echo, reset) with zero third-party dependencies beyond pyserial.

Supported firmware inputs:
  1. Single-file merged .hexf (e.g., build/low_power_adv_merged.hexf)
     - All segments reside in Flash address space (0x11000000..0x1107FFFF) and
       already include the 1st bootinfo partition table at 0x11002000.
  2. Standalone .hex (e.g., build/periph_uart_tput.hex, build/ble_ping.hex,
     build/spi_master_test.hex, build/slboot.hex)
     - Automatically synthesizes the 1st bootinfo table at 0x11002000, packs
       SRAM segments at 0x11005000+, and places XIP segments at 0x11020000+.
  3. Bootloader + App pair (--boot slboot.hex app.hex)
     - Merges bootloader (1st bootinfo @ 0x11002000) and app (2nd bootinfo @
       0x11003000, SRAM @ 0x11011000, XIP @ 0x11020000) in memory and flashes
       both in a single pass.

Default sector-erase mode only erases 4 KB sectors actually written by the image,
preserving the module's factory MAC / RF frequency offset / XTAL16M trim stored
at 0x11004000.

Examples:
  python3 flash_phy6222.py info -p /dev/ttyUSB0
  python3 flash_phy6222.py flash build/low_power_adv_merged.hexf -p /dev/ttyUSB0
  python3 flash_phy6222.py flash build/periph_uart_tput.hex -p /dev/ttyUSB0
  python3 flash_phy6222.py flash --boot ../slboot/build/slboot.hex build/slb_ota.hex -p /dev/ttyUSB0
  python3 flash_phy6222.py monitor -p /dev/ttyUSB0 -b 1000000
"""

import argparse
import os
import re
import struct
import sys
import time
from typing import Any, List, Optional, Sequence, Tuple

# Ensure sibling pack_phyplus_ota.py is importable regardless of CWD
_SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
if _SCRIPT_DIR not in sys.path:
    sys.path.insert(0, _SCRIPT_DIR)

import pack_phyplus_ota as pack  # noqa: E402

FLASH_BASE_ADDR = pack.OTAF_BASE_ADDR          # 0x11000000
DEFAULT_FLASH_SIZE = 512 * 1024                # 0x80000 (PB-03 / PHY6222 = 512 KB)
SECTOR_SIZE = 4 * 1024                         # 0x1000
FACTORY_CAL_SECTOR = 0x00004000                # 0x11004000: MAC + RF freq off + XTAL cap
BOOT_SRAM_OFFSET = 0x00005000                  # 0x11005000: standalone app / bootloader SRAM bank
STREAM_CHUNK_MAX = 0x4000                      # 16 KB per cpbin transfer for responsive progress

# AP_SPIF hardware registers (components/inc/mcu_phy_bumbee.h)
REG_SPIF_CONFIG = 0x4000C800
REG_SPIF_WR_PROT = 0x4000C858
REG_SPIF_FCMD = 0x4000C890
REG_SPIF_FCMD_ADDR = 0x4000C894
REG_SPIF_FCMD_RDDATA = 0x4000C8A0
REG_SPIF_FCMD_WRDATA = 0x4000C8A8

START_BAUD = 9600                              # ROM bootloader UXTDWU handshake baud rate (PhyPlusKit UXTDWU mode)
RUN_BAUD = 115200                              # ROM bootloader command/transfer baud rate after cmd>>:
HANDSHAKE_TOKEN = b"UXTDWU"
PROMPT_CMD = b"cmd>>:"
PROMPT_FCT = b"fct>>:"
PROMPT_OK = b"#OK>>:"
PROMPT_ERR = b"#ER>>:"
PROMPT_HEX_MODE = b"by hex mode:"


def _import_pyserial() -> Any:
    try:
        import serial  # type: ignore
        return serial
    except ImportError as exc:
        raise RuntimeError(
            "pyserial is required for UART flashing/monitoring. "
            "Install it with: pip install pyserial"
        ) from exc


def _parse_int(val: str) -> int:
    return int(val, 0)


# =============================================================================
# Image Preparation (.hexf / standalone .hex / --boot + .hex)
# =============================================================================

def is_hexf_segments(segments: Sequence[Tuple[int, bytes]], flash_size: int = DEFAULT_FLASH_SIZE) -> bool:
    """Return True if all segments are mapped inside Flash space and include 0x11002000."""
    if not segments:
        return False
    flash_end = FLASH_BASE_ADDR + flash_size
    has_bootinfo = False
    for addr, data in segments:
        if not data:
            continue
        if addr < FLASH_BASE_ADDR or (addr + len(data)) > flash_end:
            return False
        if addr == pack.OTAF_1ST_BOOTINFO_ADDR:
            has_bootinfo = True
    return has_bootinfo


def build_standalone_flash_segments(
    hex_segs: Sequence[Tuple[int, bytes]],
    entry_addr: int = pack.APP_ENTRY_ADDR,
) -> List[Tuple[int, bytes]]:
    """
    Convert a standalone multi-region .hex (SRAM 0x1FFFxxxx + optional XIP 0x1102xxxx)
    into raw Flash segments with a 1st bootinfo partition table at 0x11002000.
    Matches the exact 1st bootinfo layout expected by PHY6222 ROM bootloader.
    """
    if not hex_segs:
        raise ValueError("Input HEX file contains no loadable segments")

    xip_segs = [(a, d) for a, d in hex_segs if pack.is_xip_addr(a)]
    sram_segs = [(a, d) for a, d in hex_segs if not pack.is_xip_addr(a)]

    has_entry = any(a <= entry_addr < (a + len(d)) for a, d in sram_segs)
    if not has_entry:
        raise ValueError(
            f"Standalone HEX has no SRAM segment covering entry vector 0x{entry_addr:08X}"
        )

    sram_bank, sram_entries = pack.pack_sram_bank(sram_segs, base_offset=BOOT_SRAM_OFFSET)

    if xip_segs:
        min_xip = min(a for a, _ in xip_segs)
        sram_flash_end = FLASH_BASE_ADDR + BOOT_SRAM_OFFSET + len(sram_bank)
        if sram_flash_end > min_xip:
            raise ValueError(
                f"Standalone SRAM bank (end 0x{sram_flash_end:08X}) overlaps XIP segment "
                f"at 0x{min_xip:08X}"
            )

    table_entries: List[Tuple[int, int, int, int]] = []
    for addr, data in sorted(xip_segs, key=lambda x: x[0], reverse=True):
        table_entries.append((addr, len(data), addr, 0xFFFFFFFF))
    for flash_off, run_addr, size, _ in sram_entries:
        table_entries.append((flash_off, size, run_addr, 0xFFFFFFFF))

    boot1 = bytearray(b"\xFF" * 0x100)
    struct.pack_into("<IIII", boot1, 0, len(table_entries), 0xFFFFFFFF, entry_addr, 0xFFFFFFFF)
    for faddr, size, raddr, rsv in table_entries:
        boot1.extend(struct.pack("<IIII", faddr, size, raddr, rsv))

    out_segs: List[Tuple[int, bytes]] = [(pack.OTAF_1ST_BOOTINFO_ADDR, bytes(boot1))]
    if sram_bank:
        out_segs.append((FLASH_BASE_ADDR + BOOT_SRAM_OFFSET, sram_bank))
    for addr, data in sorted(xip_segs, key=lambda x: x[0]):
        out_segs.append((addr, data))
    return out_segs


def prepare_flash_segments(
    firmware_path: str,
    boot_path: Optional[str] = None,
    mode: str = "auto",
    flash_size: int = DEFAULT_FLASH_SIZE,
) -> Tuple[str, List[Tuple[int, bytes]]]:
    """
    Load firmware (.hexf or .hex, optionally paired with --boot .hex) and return
    (detected_mode_label, [(flash_offset, raw_bytes), ...]) sorted by flash_offset.
    """
    if not os.path.isfile(firmware_path):
        raise FileNotFoundError(f"Firmware file not found: {firmware_path}")

    if boot_path:
        if not os.path.isfile(boot_path):
            raise FileNotFoundError(f"Bootloader file not found: {boot_path}")
        boot_segs = pack.parse_ihex(boot_path, split_on_gap=True)
        app_segs = pack.parse_ihex(firmware_path, split_on_gap=True)
        app_chunks = pack.split_chunks(app_segs, pack.OTA_CHUNK_MAX_SIZE)
        abs_segs = pack.build_hexf_segments(boot_segs, app_chunks)
        label = "boot+app (merged in memory)"
    else:
        raw_segs = pack.parse_ihex(firmware_path, split_on_gap=True)
        if mode == "hexf" or (mode == "auto" and is_hexf_segments(raw_segs, flash_size=flash_size)):
            if not is_hexf_segments(raw_segs, flash_size=flash_size):
                raise ValueError(
                    f"{firmware_path} does not look like a raw Flash .hexf image "
                    f"(expected segments in 0x11000000..0x{FLASH_BASE_ADDR + flash_size:08X} "
                    f"including 0x11002000 bootinfo)"
                )
            abs_segs = raw_segs
            label = "hexf (raw Flash image)"
        elif mode in ("auto", "hex"):
            abs_segs = build_standalone_flash_segments(raw_segs)
            label = "hex (standalone with synthesized 0x11002000 bootinfo)"
        else:
            raise ValueError(f"Unsupported mode: {mode}")

    # Convert 0x110xxxxx absolute addresses to flash offsets and validate bounds/overlaps
    rel_segs: List[Tuple[int, bytes]] = []
    for addr, data in abs_segs:
        if not data:
            continue
        if addr < FLASH_BASE_ADDR or (addr + len(data)) > (FLASH_BASE_ADDR + flash_size):
            raise ValueError(
                f"Flash segment 0x{addr:08X}..0x{addr + len(data):08X} out of bounds "
                f"(Flash size {flash_size // 1024} KB)"
            )
        rel_segs.append((addr - FLASH_BASE_ADDR, data))

    rel_segs.sort(key=lambda item: item[0])
    for i in range(1, len(rel_segs)):
        prev_off, prev_data = rel_segs[i - 1]
        cur_off, _ = rel_segs[i]
        if prev_off + len(prev_data) > cur_off:
            raise ValueError(
                f"Overlapping Flash segments: 0x{FLASH_BASE_ADDR + prev_off:08X}..0x{FLASH_BASE_ADDR + prev_off + len(prev_data):08X} "
                f"and 0x{FLASH_BASE_ADDR + cur_off:08X}"
            )

    return label, rel_segs


def compute_touched_sectors(rel_segs: Sequence[Tuple[int, bytes]]) -> List[int]:
    """Return sorted unique 4 KB sector offsets covered by rel_segs."""
    sectors = set()
    for off, data in rel_segs:
        if not data:
            continue
        first = (off // SECTOR_SIZE) * SECTOR_SIZE
        last = ((off + len(data) - 1) // SECTOR_SIZE) * SECTOR_SIZE
        for sec in range(first, last + 1, SECTOR_SIZE):
            sectors.add(sec)
    return sorted(sectors)


def chunk_flash_segments(
    rel_segs: Sequence[Tuple[int, bytes]], max_chunk: int = STREAM_CHUNK_MAX
) -> List[Tuple[int, bytes]]:
    """Split Flash segments into chunks of <= max_chunk bytes."""
    chunks: List[Tuple[int, bytes]] = []
    for off, data in rel_segs:
        pos = 0
        while pos < len(data):
            take = min(max_chunk, len(data) - pos)
            chunks.append((off + pos, data[pos : pos + take]))
            pos += take
    return chunks


# =============================================================================
# PHY6222 ROM UART ISP Client
# =============================================================================

class Phy6222IspError(RuntimeError):
    """Protocol or transport error during PHY6222 UART ISP session."""


class Phy6222IspClient:
    """
    Wire-level client for the PHY6222 / PHY6252 ROM UART bootloader.
    Accepts any pyserial-compatible port object (making mocked unit tests easy).
    """

    def __init__(self, port_obj: Any, verbose: bool = False) -> None:
        self._port = port_obj
        self.verbose = verbose
        self.flash_id: int = 0
        self.flash_size: int = DEFAULT_FLASH_SIZE
        self.chip_rev: str = "unknown"
        self._cpbin_addr_mode: Optional[str] = None  # "offset" | "xip" | "or_size"

    def _log(self, msg: str) -> None:
        if self.verbose:
            print(f"[ISP] {msg}", file=sys.stderr)

    def _read_until_any(self, tokens: Sequence[bytes], timeout: float) -> bytes:
        deadline = time.monotonic() + timeout
        buf = bytearray()
        old_timeout = getattr(self._port, "timeout", 0.1)
        self._port.timeout = min(0.05, timeout)
        try:
            while time.monotonic() < deadline:
                chunk = self._port.read(64)
                if chunk:
                    buf.extend(chunk)
                    if any(tok in buf for tok in tokens):
                        return bytes(buf)
            return bytes(buf)
        finally:
            self._port.timeout = old_timeout

    def _read_until_token(self, token: bytes, timeout: float) -> bytes:
        return self._read_until_any((token,), timeout=timeout)

    def _drain_input(self) -> None:
        if hasattr(self._port, "reset_input_buffer"):
            self._port.reset_input_buffer()
        else:
            old_timeout = getattr(self._port, "timeout", 0.1)
            self._port.timeout = 0.01
            try:
                while self._port.read(256):
                    pass
            finally:
                self._port.timeout = old_timeout

    def handshake(
        self,
        timeout: float = 30.0,
        rts_reset: bool = False,
        start_baud: int = START_BAUD,
        run_baud: int = RUN_BAUD,
    ) -> None:
        """
        Enter ROM UART bootloader mode by continuously transmitting 'UXTDWU'
        at 9600 8N1 (matching PhyPlusKit's UXTDWU mode / rdwr_phy62x2 START_BAUD)
        until the chip responds with 'cmd>>:', then switch to 115200 8N1.
        """
        if getattr(self._port, "baudrate", None) != start_baud:
            self._port.baudrate = start_baud
            time.sleep(0.02)

        self._drain_input()

        if rts_reset and hasattr(self._port, "setRTS"):
            self._log("Pulsing RTS to reset target...")
            self._port.setRTS(True)
            time.sleep(0.08)
            self._port.setRTS(False)

        deadline = time.monotonic() + timeout
        buf = bytearray()
        old_timeout = getattr(self._port, "timeout", 0.1)
        # Send UXTDWU cleanly, flush TX, then listen for ~35 ms before the next burst.
        # This guarantees the TX line is idle while the ROM replies 'cmd>>:' so no
        # trailing UXTDWU bytes corrupt the ROM command buffer or baud-switch transition.
        self._port.timeout = 0.005
        listen_window = 0.035
        try:
            while time.monotonic() < deadline:
                self._port.write(HANDSHAKE_TOKEN)
                if hasattr(self._port, "flush"):
                    self._port.flush()

                window_end = min(deadline, time.monotonic() + listen_window)
                while time.monotonic() < window_end:
                    waiting = getattr(self._port, "in_waiting", 64)
                    data = self._port.read(max(1, min(waiting, 64))) if waiting else self._port.read(64)
                    if data:
                        self._log(f"RX during handshake ({start_baud} baud): {data!r}")
                        buf.extend(data)
                        if len(buf) > 512:
                            del buf[:-256]
                        if PROMPT_CMD in buf or PROMPT_FCT in buf:
                            prompt = PROMPT_CMD if PROMPT_CMD in buf else PROMPT_FCT
                            self._log(f"Handshake OK ({prompt!r} received at {start_baud} baud)")
                            # Let ROM finish printing prompt & switching its UART divider
                            time.sleep(0.05)
                            self._drain_input()
                            if run_baud != start_baud:
                                self._log(f"Switching host UART from {start_baud} -> {run_baud} baud")
                                self._port.baudrate = run_baud
                                time.sleep(0.05)
                                self._drain_input()
                            return
        finally:
            self._port.timeout = old_timeout

        raise Phy6222IspError(
            f"Timed out ({timeout:.0f}s) waiting for PHY6222 bootloader 'cmd>>:' prompt "
            f"(start_baud={start_baud}).\n"
            "Troubleshooting:\n"
            "  1. Power-cycle (unplug/replug VDD or GND) or press RESET while 'UXTDWU' is running.\n"
            "  2. Check 3.3V power supply and cross-wired UART (USB-TX -> PB-03 RXD/P10, USB-RX <- PB-03 TXD/P09).\n"
            "  3. Try '--start-baud 115200' if your board variant uses 115200 for handshake, or pass '-v' to inspect raw RX bytes.\n"
            "  4. Make sure no other serial monitor holds the port open."
        )

    def write_cmd(self, cmd: str, timeout: float = 1.5) -> bytes:
        """Send an ASCII bootloader command and wait for '#OK>>:' (fails fast on '#ER>>:')."""
        self._log(f"TX: {cmd!r}")
        self._port.write(cmd.encode("ascii"))
        resp = self._read_until_any((PROMPT_OK, PROMPT_ERR), timeout=timeout)
        self._log(f"RX: {resp!r}")
        if PROMPT_OK not in resp:
            raise Phy6222IspError(f"Command {cmd.strip()!r} failed (response: {resp!r})")
        return resp

    def read_reg(self, addr: int, timeout: float = 1.0) -> int:
        """Read a 32-bit register via ROM command 'rdreg<addr:08x>'."""
        resp = self.write_cmd(f"rdreg{addr:08x}", timeout=timeout)
        text = resp.decode("ascii", errors="replace")
        m = re.search(r"=0x([0-9a-fA-F]{1,8})", text)
        if not m:
            raise Phy6222IspError(f"Unexpected rdreg 0x{addr:08X} response: {resp!r}")
        return int(m.group(1), 16)

    def write_reg(self, addr: int, val: int, timeout: float = 1.0) -> None:
        """Write a 32-bit register via ROM command 'wrreg<addr:08x> <val:08x> '."""
        self.write_cmd(f"wrreg{addr:08x} {val:08x} ", timeout=timeout)

    def wr_flash_cmd(
        self,
        cmd: int,
        data: int = 0,
        wrlen: int = 0,
        addr: int = 0,
        addrlen: int = 0,
        rdlen: int = 0,
    ) -> None:
        """Execute a raw SPI Flash command through AP_SPIF->fcmd (0x4000C890)."""
        regcmd = (cmd & 0xFF) << 24
        if wrlen > 0:
            regcmd |= 0x8000 | ((wrlen - 1) << 12)
            self.write_reg(REG_SPIF_FCMD_WRDATA, data)
        if addrlen > 0:
            regcmd |= 0x80000 | ((addrlen - 1) << 16)
            self.write_reg(REG_SPIF_FCMD_ADDR, addr)
        if rdlen > 0:
            regcmd |= 0x800000 | ((rdlen - 1) << 20)
        self.write_reg(REG_SPIF_FCMD, regcmd | 1)

    def read_flash_status(self) -> int:
        """Read SPI Flash Status Register-1 via RDSR (0x05)."""
        self.wr_flash_cmd(0x05, rdlen=1)
        return self.read_reg(REG_SPIF_FCMD_RDDATA) & 0xFF

    def wait_flash_ready(self, timeout: float = 5.0) -> None:
        """Poll SPI Flash WIP (bit 0) until erase/write completes."""
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            sr = self.read_flash_status()
            if (sr & 0x01) == 0:
                return
            time.sleep(0.01)
        raise Phy6222IspError(f"SPI Flash busy timeout ({timeout:.1f}s)")

    def read_flash_word(self, offset: int) -> int:
        """Read 4 bytes from SPI Flash at byte offset via READ (0x03)."""
        self.wr_flash_cmd(0x03, addr=offset, addrlen=3, rdlen=4)
        return self.read_reg(REG_SPIF_FCMD_RDDATA)

    def flash_unlock(self) -> int:
        """
        Unlock SPI Flash write protection:
          1. Clear AP_SPIF->config WP bit (bit 14) & disable HW wr_protection
          2. Send WREN (0x06) + WRSR (0x01, 0x00) to clear BP0..BP3 lock bits
        Returns the status register value read before unlocking.
        """
        cfg = self.read_reg(REG_SPIF_CONFIG)
        if cfg & (1 << 14):
            self._log(f"Clearing AP_SPIF->config WP bit (0x{cfg:08X})")
            self.write_reg(REG_SPIF_CONFIG, cfg & ~(1 << 14))
        self.write_reg(REG_SPIF_WR_PROT, 0)

        sr_before = self.read_flash_status()
        self._log(f"SPI Flash SR before unlock: 0x{sr_before:02X}")
        if sr_before & 0xFC:
            self.wr_flash_cmd(0x06)
            self.wr_flash_cmd(0x01, data=0x00, wrlen=1)
            self.wait_flash_ready(timeout=2.0)
            sr_after = self.read_flash_status()
            self._log(f"SPI Flash SR after unlock:  0x{sr_after:02X}")
        return sr_before

    def read_revision(self, cmd: str = "rdrev+ ", timeout: float = 0.6) -> Tuple[int, int, str]:
        """Query chip revision and SPI Flash JEDEC ID via 'rdrev+ ' (or variant)."""
        resp = self.write_cmd(cmd, timeout=timeout)
        text = resp.decode("ascii", errors="replace")
        # Typical format: "0x001364c8 6222M005 #OK>>:" or "001364c8 6222M005#OK>>:"
        m = re.search(r"(?:0x)?([0-9a-fA-F]{8})\s+([0-9A-Za-z_+-]+)", text)
        if not m:
            # Some ROM revisions (or plain 'rdrev') return only chip rev without flash_id
            m_rev = re.search(r"(62\d\d[0-9A-Za-z_+-]*)", text)
            if m_rev:
                self.flash_id = 0
                self.chip_rev = m_rev.group(1)
                self.flash_size = DEFAULT_FLASH_SIZE
                return self.flash_id, self.flash_size, self.chip_rev
            raise Phy6222IspError(f"Unexpected rdrev response: {resp!r}")
        self.flash_id = int(m.group(1), 16)
        self.chip_rev = m.group(2)
        size_exp = (self.flash_id >> 16) & 0xFF
        if 0x10 <= size_exp <= 0x18:
            self.flash_size = 1 << size_exp
        else:
            self.flash_size = DEFAULT_FLASH_SIZE
        return self.flash_id, self.flash_size, self.chip_rev

    def set_baud(self, baud: int) -> None:
        """Switch ROM bootloader UART baud rate via 'uarts<baud>'."""
        if getattr(self._port, "baudrate", RUN_BAUD) == baud:
            return
        self.write_cmd(f"uarts{baud}", timeout=1.0)
        self._port.baudrate = baud
        time.sleep(0.05)
        self._drain_input()

    def init_flash(self) -> None:
        """Initialize SPI Flash interface, unlock Flash protection, and enter raw-flash mode."""
        self.write_cmd("spifs 0 1 3 0 ", timeout=1.0)
        self.write_cmd("sfmod 2 2 ", timeout=1.0)
        self.write_cmd("cpnum ffffffff ", timeout=1.0)
        self.flash_unlock()

    def erase_sector_4k(self, offset: int) -> None:
        """
        Erase one 4 KB sector via hardware SPI Flash controller (WREN 0x06 + SE 0x20),
        identical to components/driver/flash/flash.c and slb_ota/ram_xip.ini.
        """
        if offset % SECTOR_SIZE != 0 or offset < 0 or offset >= self.flash_size:
            raise ValueError(f"Invalid 4 KB sector offset: 0x{offset:X}")
        self.wr_flash_cmd(0x06)
        self.wr_flash_cmd(0x20, addr=offset, addrlen=3)
        self.wait_flash_ready(timeout=2.0)

    def erase_512k(self, offset: int = 0) -> None:
        """Full SPI Flash chip erase via WREN (0x06) + Chip Erase (0xC7)."""
        _ = offset
        self.wr_flash_cmd(0x06)
        self.wr_flash_cmd(0xC7)
        self.wait_flash_ready(timeout=15.0)

    def _format_cpbin_addr(self, offset: int, mode: str) -> str:
        if mode == "offset":
            return f"{offset:06X}"
        if mode == "xip":
            return f"{(FLASH_BASE_ADDR + offset):08X}"
        if mode == "or_size":
            return f"{(offset | self.flash_size):X}"
        raise ValueError(f"Unknown cpbin addr mode: {mode}")

    def write_block(self, blknum: int, offset: int, data: bytes, run_addr: Optional[int] = None) -> int:
        """
        Transfer one binary block to Flash via:
          cpbin c<blknum> <flash_addr> <len> <run_addr>
          <- "by hex mode:"
          -> <raw payload>
          <- "checksum is: 0xXXXXXXXX"
          -> "XXXXXXXX"
          <- "#OK>>:"
        Returns the 32-bit checksum reported by the chip.
        """
        if not data:
            return 0
        if run_addr is None:
            run_addr = FLASH_BASE_ADDR + offset

        modes = [self._cpbin_addr_mode] if self._cpbin_addr_mode else ["offset", "xip", "or_size"]
        resp = b""
        for mode in modes:
            addr_str = self._format_cpbin_addr(offset, mode)
            cmd = f"cpbin c{blknum} {addr_str} {len(data):X} {run_addr:X}"
            self._log(f"TX: {cmd!r} ({len(data)} bytes)")
            self._port.write(cmd.encode("ascii"))
            resp = self._read_until_any((PROMPT_HEX_MODE, PROMPT_ERR), timeout=2.0)
            self._log(f"RX: {resp!r}")
            if PROMPT_HEX_MODE in resp:
                self._cpbin_addr_mode = mode
                break
        if PROMPT_HEX_MODE not in resp:
            raise Phy6222IspError(
                f"cpbin c{blknum} @ 0x{offset:06X}: expected {PROMPT_HEX_MODE!r}, got {resp!r}"
            )

        self._port.write(data)

        # Read "checksum is: 0xXXXXXXXX" (23 bytes; tolerate optional leading space)
        tx_time = max(1.0, (len(data) * 10.0) / max(getattr(self._port, "baudrate", RUN_BAUD), 9600) + 1.5)
        csum_resp = self._read_until_token(b"checksum is: 0x", timeout=tx_time)
        if b"checksum is: 0x" not in csum_resp:
            raise Phy6222IspError(
                f"cpbin c{blknum} @ 0x{offset:06X}: missing checksum header (got {csum_resp!r})"
            )

        idx = csum_resp.index(b"checksum is: 0x") + len(b"checksum is: 0x")
        tail = bytearray(csum_resp[idx:])
        deadline = time.monotonic() + 1.0
        while len(tail) < 8 and time.monotonic() < deadline:
            more = self._port.read(8 - len(tail))
            if more:
                tail.extend(more)

        if len(tail) < 8:
            raise Phy6222IspError(
                f"cpbin c{blknum} @ 0x{offset:06X}: truncated checksum value ({bytes(tail)!r})"
            )

        csum_hex = bytes(tail[:8])
        try:
            csum_val = int(csum_hex.decode("ascii"), 16)
        except ValueError as exc:
            raise Phy6222IspError(
                f"cpbin c{blknum} @ 0x{offset:06X}: non-hex checksum {csum_hex!r}"
            ) from exc

        # Echo the 8 hex digits back to confirm and commit the block
        self._log(f"TX checksum echo: {csum_hex!r}")
        self._port.write(csum_hex)

        ok_resp = self._read_until_token(PROMPT_OK, timeout=3.0)
        if PROMPT_OK not in ok_resp:
            raise Phy6222IspError(
                f"cpbin c{blknum} @ 0x{offset:06X}: missing #OK>>: after checksum echo (got {ok_resp!r})"
            )
        return csum_val

    def reset(self) -> None:
        """Request ROM bootloader software reset to launch flashed firmware."""
        self._log("TX: 'reset '")
        self._port.write(b"reset ")
        # Some ROM builds reply #OK>>: right before resetting; others reset immediately.
        self._read_until_token(PROMPT_OK, timeout=0.3)


# =============================================================================
# High-level CLI Commands
# =============================================================================

def _open_serial(port: str, baud: int = START_BAUD) -> Any:
    serial = _import_pyserial()
    return serial.Serial(
        port=port,
        baudrate=baud,
        bytesize=serial.EIGHTBITS,
        parity=serial.PARITY_NONE,
        stopbits=serial.STOPBITS_ONE,
        timeout=0.1,
        write_timeout=5.0,
    )


def _connect_and_probe(
    port: str,
    timeout: float,
    rts_reset: bool,
    verbose: bool,
    start_baud: int = START_BAUD,
) -> Tuple[Any, Phy6222IspClient]:
    ser = _open_serial(port, start_baud)
    client = Phy6222IspClient(ser, verbose=verbose)
    print(f"[INFO] Port: {port} (handshake @ {start_baud} baud -> cmd @ {RUN_BAUD} baud)")
    print("[INFO] Sending UXTDWU... Please power-cycle or press RESET on the PB-03 module now.")
    try:
        client.handshake(timeout=timeout, rts_reset=rts_reset, start_baud=start_baud, run_baud=RUN_BAUD)
        # Probe rdrev+ across baud/terminator combinations in case ROM stayed at
        # start_baud or expects newline/plain 'rdrev'.
        probe_plan = [
            (RUN_BAUD, "rdrev+ "),
            (RUN_BAUD, "rdrev+\n"),
            (RUN_BAUD, "rdrev "),
        ]
        if start_baud != RUN_BAUD:
            probe_plan.extend([
                (start_baud, "rdrev+ "),
                (start_baud, "rdrev+\n"),
            ])

        last_err: Optional[Exception] = None
        flash_id = flash_size = 0
        chip_rev = "unknown"
        for probe_baud, probe_cmd in probe_plan:
            if ser.baudrate != probe_baud:
                client._log(f"Probing at {probe_baud} baud...")
                ser.baudrate = probe_baud
                time.sleep(0.03)
                client._drain_input()
            try:
                flash_id, flash_size, chip_rev = client.read_revision(cmd=probe_cmd, timeout=0.5)
                if ser.baudrate != RUN_BAUD:
                    client.set_baud(RUN_BAUD)
                last_err = None
                break
            except Phy6222IspError as exc:
                last_err = exc
        if last_err is not None:
            raise last_err
        print(
            f"[OK]   Connected: chip={chip_rev}, flash_id=0x{flash_id:08X}, "
            f"flash_size={flash_size // 1024} KB"
        )
        return ser, client
    except Exception:
        ser.close()
        raise


def cmd_info(args: argparse.Namespace) -> None:
    ser, _ = _connect_and_probe(args.port, args.timeout, args.rts_reset, args.verbose, args.start_baud)
    ser.close()


def cmd_erase(args: argparse.Namespace) -> None:
    ser, client = _connect_and_probe(args.port, args.timeout, args.rts_reset, args.verbose, args.start_baud)
    try:
        client.init_flash()
        if args.all:
            print(
                "[WARN] Full 512 KB erase (er512) also clears factory MAC/RF trim at 0x11004000!"
            )
            client.erase_512k(0)
            print("[OK]   Full 512 KB Flash erased.")
        else:
            addr = args.addr
            if addr >= FLASH_BASE_ADDR:
                addr -= FLASH_BASE_ADDR
            if addr % SECTOR_SIZE != 0:
                raise ValueError(f"--addr must be 4 KB aligned (got 0x{args.addr:X})")
            size = args.size
            count = (size + SECTOR_SIZE - 1) // SECTOR_SIZE
            for i in range(count):
                off = addr + i * SECTOR_SIZE
                print(f"[ERASE] 4 KB sector 0x{FLASH_BASE_ADDR + off:08X} ({i + 1}/{count})")
                client.erase_sector_4k(off)
            print(f"[OK]   Erased {count} sector(s) ({count * 4} KB).")
    finally:
        ser.close()


def cmd_flash(args: argparse.Namespace) -> None:
    label, rel_segs = prepare_flash_segments(
        firmware_path=args.firmware,
        boot_path=args.boot,
        mode=args.mode,
    )
    sectors = compute_touched_sectors(rel_segs)
    chunks = chunk_flash_segments(rel_segs, max_chunk=args.chunk_size)
    total_bytes = sum(len(d) for _, d in chunks)

    print(f"[PLAN] Input : {args.firmware}")
    if args.boot:
        print(f"[PLAN] Boot  : {args.boot}")
    print(f"[PLAN] Mode  : {label}")
    print(
        f"[PLAN] Image : {len(rel_segs)} Flash segment(s), {len(chunks)} chunk(s), "
        f"{total_bytes} bytes ({total_bytes / 1024:.1f} KB)"
    )
    for off, data in rel_segs:
        print(f"       0x{FLASH_BASE_ADDR + off:08X} .. 0x{FLASH_BASE_ADDR + off + len(data):08X} ({len(data)} B)")

    if args.save_hexf:
        abs_segs = [(FLASH_BASE_ADDR + off, data) for off, data in rel_segs]
        pack.write_ihex(args.save_hexf, abs_segs, force_ext_per_seg=True)
        print(f"[SAVE] Wrote Flash image to {args.save_hexf}")

    if FACTORY_CAL_SECTOR in sectors:
        print("[WARN] Image touches factory calibration/MAC sector 0x11004000!")
    else:
        print(
            f"[PLAN] Erase : {'full 512 KB (er512)' if args.erase_all else ('skip (--no-erase)' if args.no_erase else f'{len(sectors)} x 4 KB sector(s), preserving 0x11004000 factory MAC/RF trim')}"
        )

    if args.dry_run:
        print("[DRY]  Dry-run complete (no serial port opened).")
        return

    if not args.port:
        raise ValueError("Serial port is required (pass -p /dev/ttyUSB0 or PORT=/dev/ttyUSB0)")

    t0 = time.monotonic()
    ser, client = _connect_and_probe(args.port, args.timeout, args.rts_reset, args.verbose, args.start_baud)
    try:
        if args.baud != RUN_BAUD:
            print(f"[INFO] Switching UART baud rate to {args.baud}...")
            client.set_baud(args.baud)

        client.init_flash()

        # 1. Erase
        if args.erase_all:
            print("[ERASE] Full 512 KB Flash (er512)...")
            client.erase_512k(0)
        elif not args.no_erase:
            for idx, sec in enumerate(sectors, 1):
                print(
                    f"\r[ERASE] Sector {idx}/{len(sectors)} (0x{FLASH_BASE_ADDR + sec:08X})",
                    end="",
                    flush=True,
                )
                client.erase_sector_4k(sec)
            print(f"\r[ERASE] Erased {len(sectors)} sector(s) ({len(sectors) * 4} KB) successfully.   ")

        # 2. Write chunks
        written = 0
        for idx, (off, data) in enumerate(chunks):
            client.write_block(idx, off, data)
            written += len(data)
            pct = (written * 100.0) / total_bytes if total_bytes else 100.0
            print(
                f"\r[WRITE] {idx + 1}/{len(chunks)} @ 0x{FLASH_BASE_ADDR + off:08X} "
                f"({written}/{total_bytes} B, {pct:5.1f}%)",
                end="",
                flush=True,
            )
        elapsed = time.monotonic() - t0
        print(f"\r[WRITE] Programmed {total_bytes} bytes in {elapsed:.1f}s ({len(chunks)} chunks).          ")

        # 2.5 Verify 1st bootinfo header word at 0x11002000 landed in NOR Flash
        first_off, first_data = rel_segs[0]
        if len(first_data) >= 4:
            expected_word = struct.unpack_from("<I", first_data, 0)[0]
            actual_word = client.read_flash_word(first_off)
            if actual_word != expected_word:
                raise Phy6222IspError(
                    f"Flash verify mismatch @ 0x{FLASH_BASE_ADDR + first_off:08X}: "
                    f"expected 0x{expected_word:08X}, read back 0x{actual_word:08X}"
                )
            print(
                f"[VERIFY] 0x{FLASH_BASE_ADDR + first_off:08X} = 0x{actual_word:08X} (OK)"
            )

        # 3. Reset
        if not args.no_reset:
            print("[INFO] Sending software reset...")
            client.reset()
            print("[OK]   Flash complete! If firmware does not start automatically, power-cycle the module.")
        else:
            print("[OK]   Flash complete (--no-reset set; power-cycle module to run firmware).")
    finally:
        ser.close()


def cmd_monitor(args: argparse.Namespace) -> None:
    ser = _open_serial(args.port, args.baud)
    print(f"[MON]  Connected to {args.port} @ {args.baud} 8N1 (Ctrl+C to exit)")
    print("-" * 68)
    try:
        ser.timeout = 0.05
        while True:
            data = ser.read(1024)
            if data:
                sys.stdout.buffer.write(data)
                sys.stdout.buffer.flush()
    except KeyboardInterrupt:
        print("\n" + "-" * 68)
        print("[MON]  Disconnected.")
    finally:
        ser.close()


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="PB-03 (PHY6222 / PHY6252) Linux UART ISP Flasher & Monitor"
    )
    sub = parser.add_subparsers(dest="cmd", required=True)

    # flash
    p_flash = sub.add_parser("flash", help="Flash .hexf or .hex (optionally with --boot) via UART ISP")
    p_flash.add_argument("firmware", help="Firmware .hexf or .hex file")
    p_flash.add_argument("-p", "--port", help="Serial port (e.g. /dev/ttyUSB0)")
    p_flash.add_argument("-b", "--baud", type=int, default=RUN_BAUD,
                         help=f"Data transfer baud rate (default: {RUN_BAUD}; optional e.g. 460800)")
    p_flash.add_argument("--start-baud", type=int, default=START_BAUD,
                         help=f"Initial UXTDWU handshake baud rate (default: {START_BAUD})")
    p_flash.add_argument("--boot", help="Optional bootloader .hex (e.g. slboot.hex) to merge before flashing")
    p_flash.add_argument("--mode", choices=["auto", "hexf", "hex"], default="auto",
                         help="Input interpretation mode (default: auto)")
    p_flash.add_argument("--chunk-size", type=_parse_int, default=STREAM_CHUNK_MAX,
                         help=f"Max bytes per cpbin block (default: 0x{STREAM_CHUNK_MAX:X})")
    p_flash.add_argument("--save-hexf", help="Optionally save the prepared Flash image as .hexf")
    erase_grp = p_flash.add_mutually_exclusive_group()
    erase_grp.add_argument("--erase-all", action="store_true",
                           help="Erase entire 512 KB Flash (er512; WARNING: wipes 0x11004000 MAC/RF trim)")
    erase_grp.add_argument("--no-erase", action="store_true",
                           help="Skip erase step (only if Flash was already erased)")
    p_flash.add_argument("--no-reset", action="store_true", help="Do not send 'reset' after flashing")
    p_flash.add_argument("--rts-reset", action="store_true", help="Pulse RTS line during handshake")
    p_flash.add_argument("--timeout", type=float, default=30.0, help="Handshake timeout in seconds (default: 30)")
    p_flash.add_argument("--dry-run", action="store_true", help="Parse and validate image without opening serial port")
    p_flash.add_argument("-v", "--verbose", action="store_true", help="Print low-level ISP wire traffic")
    p_flash.set_defaults(func=cmd_flash)

    # info
    p_info = sub.add_parser("info", help="Connect to ROM bootloader and print chip/Flash revision")
    p_info.add_argument("-p", "--port", required=True, help="Serial port (e.g. /dev/ttyUSB0)")
    p_info.add_argument("--start-baud", type=int, default=START_BAUD,
                        help=f"Initial UXTDWU handshake baud rate (default: {START_BAUD})")
    p_info.add_argument("--rts-reset", action="store_true", help="Pulse RTS line during handshake")
    p_info.add_argument("--timeout", type=float, default=30.0, help="Handshake timeout in seconds (default: 30)")
    p_info.add_argument("-v", "--verbose", action="store_true", help="Print low-level ISP wire traffic")
    p_info.set_defaults(func=cmd_info)

    # erase
    p_erase = sub.add_parser("erase", help="Erase 4 KB sector range or full 512 KB Flash")
    p_erase.add_argument("-p", "--port", required=True, help="Serial port (e.g. /dev/ttyUSB0)")
    p_erase.add_argument("--start-baud", type=int, default=START_BAUD,
                         help=f"Initial UXTDWU handshake baud rate (default: {START_BAUD})")
    p_erase.add_argument("--all", action="store_true",
                         help="Erase full 512 KB Flash (er512; wipes 0x11004000 MAC/RF trim)")
    p_erase.add_argument("--addr", type=_parse_int, default=0x11002000,
                         help="Start address for sector erase (default: 0x11002000)")
    p_erase.add_argument("--size", type=_parse_int, default=0x1000,
                         help="Byte length for sector erase (default: 0x1000 = 4 KB)")
    p_erase.add_argument("--rts-reset", action="store_true", help="Pulse RTS line during handshake")
    p_erase.add_argument("--timeout", type=float, default=30.0, help="Handshake timeout in seconds (default: 30)")
    p_erase.add_argument("-v", "--verbose", action="store_true", help="Print low-level ISP wire traffic")
    p_erase.set_defaults(func=cmd_erase)

    # monitor
    p_mon = sub.add_parser("monitor", help="Open a lightweight UART log monitor")
    p_mon.add_argument("-p", "--port", required=True, help="Serial port (e.g. /dev/ttyUSB0)")
    p_mon.add_argument("-b", "--baud", type=int, default=115200,
                       help="Monitor baud rate (default: 115200; e.g. 1000000 for low_power_adv/multiconn)")
    p_mon.set_defaults(func=cmd_monitor)

    return parser


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(argv)
    try:
        args.func(args)
        return 0
    except Exception as exc:
        print(f"\nERROR: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
