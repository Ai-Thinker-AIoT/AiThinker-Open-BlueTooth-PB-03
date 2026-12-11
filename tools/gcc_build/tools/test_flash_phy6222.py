#!/usr/bin/env python3
"""
Unit & protocol-simulation tests for tools/gcc_build/tools/flash_phy6222.py.

Simulates a PHY6222 ROM UART bootloader backed by a 512 KB virtual Flash array,
validating:
  - UXTDWU -> cmd>>: handshake
  - rdrev+ chip/Flash ID parsing
  - uarts baud switch, spifs / sfmod / cpnum ffffffff init
  - era4k / er512 Flash erase & preservation of 0x11004000 factory MAC/RF trim
  - cpbin c<i> wire framing, payload transfer, checksum echo, and #OK>>:
  - Image preparation for .hexf, standalone .hex, and --boot + .hex pairs
"""

import os
import struct
import sys
import tempfile
import unittest

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.abspath(os.path.join(SCRIPT_DIR, "..", "..", ".."))
sys.path.insert(0, SCRIPT_DIR)

import flash_phy6222 as isp  # noqa: E402
import pack_phyplus_ota as pack  # noqa: E402


class MockPhy6222Port:
    """In-memory state machine emulating the PHY6222 ROM UART bootloader."""

    def __init__(self, flash_size: int = 512 * 1024, handshake_after: int = 3) -> None:
        self.flash_size = flash_size
        self.flash = bytearray(b"\xFF" * flash_size)
        # Sentinel factory MAC + RF freq off + XTAL cap at 0x11004000
        self.factory_cal = b"\x11\x22\x33\x44\x55\x66\xFF\xFF\x05\x00\x00\x00\x09\x00\x00\x00"
        self.flash[0x4000 : 0x4000 + len(self.factory_cal)] = self.factory_cal

        self.baudrate = 9600
        self.timeout = 0.1
        self._handshake_after = handshake_after
        self._uxtdwu_count = 0
        self.state = "WAIT_HANDSHAKE"  # WAIT_HANDSHAKE | CMD | RECV_BIN | WAIT_CSUM_ECHO
        self._rx_queue = bytearray()
        self._tx_log = []
        self._pending_cpbin = None  # (offset, size, buf, expected_csum_hex)
        self.commands = []
        self.reset_called = False
        # Virtual AP_SPIF controller state (starts with BP lock bits set to test unlock!)
        self.spif_config = 1 << 14
        self.spif_wr_prot = 2
        self.spif_addr = 0
        self.spif_wrdata = 0
        self.spif_rddata = 0
        self.flash_sr = 0x1C  # BP0..BP2 locked initially
        self.flash_wren = False

    @property
    def in_waiting(self) -> int:
        return len(self._rx_queue)

    def reset_input_buffer(self) -> None:
        self._rx_queue.clear()

    def setRTS(self, val: bool) -> None:
        self._tx_log.append(("RTS", val))

    def read(self, n: int = 1) -> bytes:
        if not self._rx_queue:
            return b""
        take = min(n, len(self._rx_queue))
        out = bytes(self._rx_queue[:take])
        del self._rx_queue[:take]
        return out

    def write(self, data: bytes) -> int:
        if isinstance(data, str):
            data = data.encode("ascii")
        self._tx_log.append(data)

        if self.state == "WAIT_HANDSHAKE":
            # PHY6222 ROM listens for UXTDWU at 9600 baud during boot window
            if self.baudrate == 9600 and b"UXTDWU" in data:
                self._uxtdwu_count += 1
                if self._uxtdwu_count >= self._handshake_after:
                    self.state = "CMD"
                    self._rx_queue.extend(b"cmd>>:")
            return len(data)

        if self.state == "RECV_BIN":
            offset, size, buf, _ = self._pending_cpbin
            buf.extend(data)
            if len(buf) >= size:
                payload = bytes(buf[:size])
                csum = sum(payload) & 0xFFFFFFFF
                csum_hex = f"{csum:08x}".encode("ascii")
                self._pending_cpbin = (offset, size, payload, csum_hex)
                self.state = "WAIT_CSUM_ECHO"
                self._rx_queue.extend(b"checksum is: 0x" + csum_hex)
            return len(data)

        if self.state == "WAIT_CSUM_ECHO":
            offset, size, payload, expected = self._pending_cpbin
            if data.strip().lower() == expected.lower():
                # Program into virtual Flash (AND behavior like real NOR flash)
                for i, b in enumerate(payload):
                    self.flash[offset + i] &= b
                self.state = "CMD"
                self._pending_cpbin = None
                self._rx_queue.extend(b"#OK>>:")
            else:
                self.state = "CMD"
                self._pending_cpbin = None
                self._rx_queue.extend(b"#ERR>>:")
            return len(data)

        # CMD state
        cmd_str = data.decode("ascii", errors="replace").strip()
        self.commands.append(cmd_str)
        if cmd_str == "rdrev+":
            self._rx_queue.extend(b"0x001364c8 6222M005 #OK>>:")
        elif cmd_str.startswith("uarts"):
            self._rx_queue.extend(b"#OK>>:")
        elif cmd_str in ("spifs 0 1 3 0", "sfmod 2 2", "cpnum ffffffff"):
            self._rx_queue.extend(b"#OK>>:")
        elif cmd_str.startswith("rdreg"):
            addr = int(cmd_str[5:], 16)
            if addr == isp.REG_SPIF_CONFIG:
                val = self.spif_config
            elif addr == isp.REG_SPIF_FCMD_RDDATA:
                val = self.spif_rddata
            else:
                val = 0
            self._rx_queue.extend(f"=0x{val:08x}#OK>>:".encode("ascii"))
        elif cmd_str.startswith("wrreg"):
            parts = cmd_str[5:].split()
            addr = int(parts[0], 16)
            val = int(parts[1], 16)
            if addr == isp.REG_SPIF_CONFIG:
                self.spif_config = val
            elif addr == isp.REG_SPIF_WR_PROT:
                self.spif_wr_prot = val
            elif addr == isp.REG_SPIF_FCMD_ADDR:
                self.spif_addr = val
            elif addr == isp.REG_SPIF_FCMD_WRDATA:
                self.spif_wrdata = val
            elif addr == isp.REG_SPIF_FCMD:
                fcmd = (val >> 24) & 0xFF
                if fcmd == 0x06:  # WREN
                    self.flash_wren = True
                elif fcmd == 0x05:  # RDSR
                    self.spif_rddata = self.flash_sr
                elif fcmd == 0x01 and self.flash_wren:  # WRSR
                    self.flash_sr = self.spif_wrdata & 0xFF
                    self.flash_wren = False
                elif fcmd == 0x20 and self.flash_wren and (self.flash_sr & 0x1C) == 0:  # 4K erase
                    off = self.spif_addr & (self.flash_size - 1)
                    assert off % 0x1000 == 0
                    self.flash[off : off + 0x1000] = b"\xFF" * 0x1000
                    self.flash_wren = False
                elif fcmd == 0xC7 and self.flash_wren and (self.flash_sr & 0x1C) == 0:  # Chip erase
                    self.flash[:] = b"\xFF" * self.flash_size
                    self.flash_wren = False
                elif fcmd == 0x03:  # READ 4 bytes
                    off = self.spif_addr & (self.flash_size - 1)
                    self.spif_rddata = struct.unpack_from("<I", self.flash, off)[0]
            self._rx_queue.extend(b"#OK>>:")
        elif cmd_str.startswith("era4k "):
            raw_addr = int(cmd_str.split()[1], 16)
            off = raw_addr & (self.flash_size - 1)
            assert off % 0x1000 == 0
            self.flash[off : off + 0x1000] = b"\xFF" * 0x1000
            self._rx_queue.extend(b"#OK>>:")
        elif cmd_str.startswith("er512"):
            self.flash[:] = b"\xFF" * self.flash_size
            self._rx_queue.extend(b"#OK>>:")
        elif cmd_str.startswith("cpbin "):
            parts = cmd_str.split()
            raw_addr = int(parts[2], 16)
            size = int(parts[3], 16)
            off = raw_addr & (self.flash_size - 1)
            self._pending_cpbin = (off, size, bytearray(), b"")
            self.state = "RECV_BIN"
            self._rx_queue.extend(b"by hex mode:")
        elif cmd_str == "reset":
            self.reset_called = True
            self._rx_queue.extend(b"#OK>>:")
        else:
            self._rx_queue.extend(b"#ERR>>:")

        return len(data)

    def close(self) -> None:
        pass


def _make_sample_app_hex(path: str) -> None:
    """Create a valid minimal PHY6222 multi-segment .hex (JUMP_TABLE + ER_IROM1 + XIP)."""
    segs = [
        (0x1FFF0000, bytes(range(0x40))),                  # JUMP_TABLE
        (0x1FFF1838, b"\x00\xFC\xFF\x1F\x41\x18\xFF\x1F" + b"\xAA" * 512),  # ER_IROM1
        (0x11020000, b"\x55" * 4096 + b"\xCC" * 512),      # ER_ROM_XIP
    ]
    pack.write_ihex(path, segs, force_ext_per_seg=True)


def _make_sample_boot_hex(path: str) -> None:
    """Create a valid minimal bootloader .hex (like slboot: SRAM-only)."""
    segs = [
        (0x1FFF0000, b"\x10" * 0x40),
        (0x1FFF1838, b"\x00\x00\x00\x20\x41\x18\xFF\x1F" + b"\x22" * 256),
        (0x1FFFF400, b"\x33" * 128),
    ]
    pack.write_ihex(path, segs, force_ext_per_seg=True)


class TestFlashPhy6222(unittest.TestCase):
    def test_protocol_full_sequence_and_factory_cal_preserved(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            app_hex = os.path.join(tmp, "app.hex")
            _make_sample_app_hex(app_hex)

            label, rel_segs = isp.prepare_flash_segments(app_hex)
            self.assertIn("standalone", label)
            sectors = isp.compute_touched_sectors(rel_segs)
            self.assertNotIn(isp.FACTORY_CAL_SECTOR, sectors)

            port = MockPhy6222Port()
            # Pre-dirty target sectors with 0x00 to prove era4k actually runs before cpbin
            for sec in sectors:
                port.flash[sec : sec + 0x1000] = b"\x00" * 0x1000

            client = isp.Phy6222IspClient(port)
            client.handshake(timeout=2.0, rts_reset=True)
            self.assertEqual(port.baudrate, 115200)
            fid, fsize, rev = client.read_revision()
            self.assertEqual(fid, 0x001364C8)
            self.assertEqual(fsize, 512 * 1024)
            self.assertEqual(rev, "6222M005")

            client.set_baud(460800)
            self.assertEqual(port.baudrate, 460800)

            client.init_flash()
            self.assertEqual(port.flash_sr, 0x00)
            self.assertEqual(port.spif_config & (1 << 14), 0)
            for sec in sectors:
                client.erase_sector_4k(sec)

            chunks = isp.chunk_flash_segments(rel_segs)
            for idx, (off, data) in enumerate(chunks):
                csum = client.write_block(idx, off, data)
                self.assertEqual(csum, sum(data) & 0xFFFFFFFF)

            self.assertEqual(client.read_flash_word(0x2000), 3)
            client.reset()
            self.assertTrue(port.reset_called)

            # Verify every segment was programmed byte-for-byte
            for off, data in rel_segs:
                self.assertEqual(bytes(port.flash[off : off + len(data)]), data)

            # Verify 1st bootinfo header at 0x11002000
            part_cnt, rsv1, entry, rsv2 = struct.unpack_from("<IIII", port.flash, 0x2000)
            self.assertEqual(part_cnt, 3)  # 1 XIP + 2 SRAM
            self.assertEqual(entry, 0x1FFF1838)
            self.assertEqual(rsv1, 0xFFFFFFFF)
            self.assertEqual(rsv2, 0xFFFFFFFF)

            # Verify factory MAC + RF calibration at 0x11004000 is untouched!
            self.assertEqual(
                bytes(port.flash[0x4000 : 0x4000 + len(port.factory_cal)]),
                port.factory_cal,
            )

    def test_boot_plus_app_merge_and_flash(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            boot_hex = os.path.join(tmp, "slboot.hex")
            app_hex = os.path.join(tmp, "slb_ota.hex")
            saved_hexf = os.path.join(tmp, "merged.hexf")
            _make_sample_boot_hex(boot_hex)
            _make_sample_app_hex(app_hex)

            label, rel_segs = isp.prepare_flash_segments(app_hex, boot_path=boot_hex)
            self.assertIn("boot+app", label)
            offs = [off for off, _ in rel_segs]
            self.assertIn(0x2000, offs)   # 1st bootinfo (bootloader)
            self.assertIn(0x3000, offs)   # 2nd bootinfo (app)
            self.assertIn(0x5000, offs)   # bootloader SRAM
            self.assertIn(0x11000, offs)  # app SRAM bank
            self.assertIn(0x20000, offs)  # app XIP

            sectors = isp.compute_touched_sectors(rel_segs)
            self.assertNotIn(isp.FACTORY_CAL_SECTOR, sectors)

            # Save as .hexf and re-load in auto mode -> must auto-detect hexf
            pack.write_ihex(saved_hexf, [(isp.FLASH_BASE_ADDR + o, d) for o, d in rel_segs])
            label2, rel_segs2 = isp.prepare_flash_segments(saved_hexf, mode="auto")
            self.assertIn("hexf", label2)
            self.assertEqual(rel_segs, rel_segs2)

    def test_erase_512k(self) -> None:
        port = MockPhy6222Port()
        client = isp.Phy6222IspClient(port)
        client.handshake(timeout=1.0)
        client.read_revision()
        client.init_flash()
        client.erase_512k(0)
        self.assertEqual(bytes(port.flash[0x4000:0x4010]), b"\xFF" * 16)

    def test_real_repo_artifacts_dry_run(self) -> None:
        """If demo build artifacts exist in repo, verify prepare_flash_segments on them."""
        checks = [
            (os.path.join(REPO_ROOT, "example/ai-thinker-demo/low_power_adv/build/low_power_adv_merged.hexf"), None, "hexf"),
            (os.path.join(REPO_ROOT, "example/ai-thinker-demo/periph_uart_tput/build/periph_uart_tput.hex"), None, "hex"),
            (os.path.join(REPO_ROOT, "example/ai-thinker-demo/slboot/build/slboot.hex"), None, "hex"),
            (
                os.path.join(REPO_ROOT, "example/ai-thinker-demo/slb_ota/build/slb_ota.hex"),
                os.path.join(REPO_ROOT, "example/ai-thinker-demo/slboot/build/slboot.hex"),
                "boot+app",
            ),
            (
                os.path.join(REPO_ROOT, "example/ai-thinker-demo/multiconn/build/multiconn.hex"),
                os.path.join(REPO_ROOT, "example/ai-thinker-demo/slboot/build/slboot.hex"),
                "boot+app",
            ),
        ]
        for fw, boot, expected_tag in checks:
            if not os.path.isfile(fw) or (boot and not os.path.isfile(boot)):
                continue
            label, rel_segs = isp.prepare_flash_segments(fw, boot_path=boot)
            self.assertIn(expected_tag, label)
            sectors = isp.compute_touched_sectors(rel_segs)
            self.assertNotIn(
                isp.FACTORY_CAL_SECTOR,
                sectors,
                f"{fw} unexpectedly touches 0x11004000 factory MAC/RF sector!",
            )


if __name__ == "__main__":
    unittest.main(verbosity=2)
