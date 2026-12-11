<div align="center">

# SLB OTA Bootloader — slboot

</div>

[![中文](https://img.shields.io/badge/中文-README-blue)](README.zh-CN.md)

| Item | Description |
|------|-------------|
| SDK | PHY62XX_SDK_3.1.5 (PHY6222 / PHY6252, PB-03 module) |
| Example directory | `example/ai-thinker-demo/slboot` |
| Project files | `slboot.uvprojx` (Keil MDK5)<br>`Makefile` (Linux GCC, recommended; legacy upstream `gcc/` kept for reference) |
| Companion examples | [`../slb_ota`](../slb_ota/README.md) (PPSP OTA application)<br>[`../multiconn`](../multiconn/README.md) (UART Xmodem OTA application) |

---

## 1. Overview

SLB (Smart Low-power Bootloader) is the OTA bootloader example provided by the vendor. On power-up:

```c
int main(void)
{
    /* clock / interrupt / RF / HAL initialisation */
    slboot_main();          /* never returns */
}
```

`slboot_main()` (`Source/slboot.c`):

1. **`slb_boot_load_exch_zone()`** — checks the Flash exchange area (`SLB_EXCH_AREA_BASE = 0x11055000`):
   - Reads the first 4 bytes of the exchange area; if they are not the `"OTAF"` marker, continues to step 2;
   - Validates the partition count (`2 ~ OTAF_PARTITION_NUM_MAX`);
   - Validates that partition 0 has a special run address (`0xFFFFxxxx`) and calls `slb_check_currfw_exchfw()` (currently a reserved vendor stub in `slb.c` that returns `PPlus_SUCCESS` directly; comments note version / device type / hardware version / boot address matching as an extension hook);
   - Calls `slb_apply_exch_zone_to_fw()`, which checks each partition size (`<= SLB_PBUF_SIZE = 16 KB + 16 B`), verifies per-partition CRC16 (or AES MIC when encrypted), moves the new image into the running Flash/SRAM area, and clears the `"OTAF"` exchange-area marker;
   - If any check fails, deletes the exchange area (`SLB_DELETE_EXCHANGE_ZONE()`) to avoid repeated boot failures.
2. **`run_application()`** — loads and jumps to the application:
   - Calls `ota_flash_load_app()` (`components/profiles/ota/ota_flash.c`) to read partition metadata from `OTAF_2nd_BOOTINFO_ADDR` (`0x11003000`), copy SRAM partitions from `OTAF_APP_BANK_0_ADDR` (`0x11011000`), and verify CRC16 / encryption MIC;
   - **Enables cache bypass** (`AP_PCR->CACHE_BYPASS = 1`, bypassing/disabling Cache before jumping);
   - Calls `jump2app(app_entry)`. Note: in Keil (`__CC_ARM`), `jump2app()` assembly hardcodes `LDR R0, = __APP_RUN_ADDR__` (`0x1FFF1838`), ignoring the `entry` argument; `ota_slb_xip_addr` is only used on the GCC (`__GNUC__`) path.

The exchange area and move logic are implemented in the SDK's `components/profiles/slb/slb.c`; this directory only contains the boot entry.

> This directory is essentially the vendor `example/OTA/slboot` example; AI-Thinker made no functional changes
> (only the Keil project version metadata was synchronised during the migration).

---

## 2. Memory and Flash Layout

### 2.1 On-chip SRAM (`scatter_load.sct`)

| Region | Start | Size | Description |
|--------|-------|------|-------------|
| `JUMP_TABLE` | `0x1FFF0000` | `0x400` | Jump table (`jump_table_mem_area`) |
| `GOLBAL_CONFIG` | `0x1FFF0400` | `0x400` | Global configuration (`global_config_area`, original vendor spelling in `.sct`) |
| `ER_ROM_CODE` | `0x1FFF1838` | load `0x4700` / exec `0x9AC8` | Bootloader body (SRAM code; `.sct` comment notes 48 KB limit = 20 KB SRAM + 28 KB XIP, with XIP commented out) |
| `OTA_SECTOR` | `0x1FFFB300` | `0x4100` | SRAM 16 KB + 16 B partition move buffer (`ota_partition_buffer_area`, not the Flash exchange area) |
| `OTA_APP_LOADER` | `0x1FFFF400` | `0xC00` | Jump loader + stack (`ota_app_loader_area`) |

### 2.2 512 KB Single-Bank SLB Flash Layout

Key project defines (`CFG_FLASH=512`, `CFG_OTA_BANK_MODE=OTA_SINGLE_BANK`, `USE_FCT=0`, `ON_SLB_BOOTLOADER=1`; see `components/profiles/ota/ota_flash.h` and `slb.h`):

| Address Range | Size | Region | Description |
|---------------|------|--------|-------------|
| `0x11002000`–`0x11002FFF` | `4 KB` | `OTAF_1st_BOOTINFO_ADDR` | 1st boot info / bootloader boot metadata |
| `0x11003000`–`0x11003FFF` | `4 KB` | `OTAF_2nd_BOOTINFO_ADDR` | Application partition table (`0x11003FF0` = `OTAF_2nd_BOOT_FAST_BOOT` magic) |
| `0x11011000`–`0x1101FFFF` | `60 KB` (`OTAF_APP_BANK_SIZE`) | `OTAF_APP_BANK_0_ADDR` | Stored SRAM application partitions (loaded by `ota_flash_load_app()`) |
| `0x11020000`–`0x1103FFFF` | `128 KB` | Application XIP | Application XIP code (`ER_ROM_XIP` in `slb_ota` / `multiconn`) |
| `0x11055000`–`0x1107FFFF` | `172 KB` (`0x2B000`) | `SLB_EXCH_AREA_BASE` | SLB OTA Flash exchange area (`"OTAF"` header + partition table + image data) |

> **These addresses must match the application's (`slb_ota` / `multiconn`) linker script.** When changing
> partitions, the application start address or the chip capacity, modify `slboot` and the application as a pair
> and re-verify the upgrade flow.

---

## 3. Directory Structure

```
slboot/
├── Source/
│   ├── main.c              # Entry: clock/interrupt/RF/HAL init → slboot_main()
│   ├── slboot.c/.h         # Main boot flow: exchange-area check + ota_flash_load_app() + jump
│   ├── slboot_Main.c       # Legacy vendor file (not built by Keil/GCC)
│   ├── ota.c/.h            # Legacy vendor file (unused; ota.c is compiled by GCC only)
│   ├── ota_Main.c          # Legacy vendor file (not built by Keil/GCC)
│   ├── OSAL_ota.c          # Legacy vendor file (not built by Keil/GCC)
│   └── OSAL_slboot.c       # Legacy vendor file (not built by Keil/GCC)
├── RTE/Device/ARMCM0/      # CMSIS startup_ARMCM0.s / system_ARMCM0.c
├── bin/
│   ├── ER_ROM_CODE         # Keil fromelf --bin segmented outputs (retained in-repo from upstream)
│   ├── JUMP_TABLE
│   ├── OTA_APP_LOADER
│   └── OTA_SECTOR
├── gcc/                    # Legacy upstream GCC scripts (kept for reference)
├── slboot.uvprojx          # Keil project (builds Source/main.c + Source/slboot.c)
├── Makefile                # Linux GCC build (recommended, via tools/gcc_build/)
├── scatter_load.sct        # Keil SRAM memory layout
├── slb.ld / slb_xip.ld     # Legacy upstream GCC linker scripts
├── ram.ini                 # Debug initialisation script
└── ooo_bin.py              # Hex parsing / packing helper
```

> The four files under `bin/` are **segmented `fromelf --bin` outputs** retained in the repository
> (matching upstream) for direct flashing / image merging; they are overwritten whenever `slboot` is rebuilt
> in Keil. **Do not delete them and do not add `bin/` to `.gitignore`.**

---

## 4. Building

### Keil MDK5

Open `slboot.uvprojx` and build (recommended); outputs:

- `Objects/slboot.axf` and `Listings/` (ignored by `.gitignore`)
- `bin/slboot.hex` (`fromelf --i32combined`, ignored by `*.hex`)
- `bin/ER_ROM_CODE`, `bin/JUMP_TABLE`, `bin/OTA_APP_LOADER`, `bin/OTA_SECTOR` (`fromelf --bin`)

### Linux GCC (`arm-none-eabi-gcc`)

Built on the shared `tools/gcc_build/` framework with the dedicated linker script `tools/gcc_build/linker/phy6222_slboot.ld` (1:1 aligned with `slboot.uvprojx` and `scatter_load.sct`, including `OTA_SECTOR` at `0x1FFFB300`, `OTA_APP_LOADER` + stack at `0x1FFFF400`, `CFG_QFN32`, and `DEBUG_INFO=0`):

```bash
cd example/ai-thinker-demo/slboot
make -j                   # or from repo root: make DEMO=slboot -j
```

Outputs `build/slboot.elf`, `build/slboot.hex` (Keil-compatible multi-segment Intel HEX), and `build/slboot.map` (use `make bins` to export per-region binaries under `build/bin/`).

> Legacy upstream `gcc/Makefile` is kept for reference only; prefer the `Makefile` in this directory.

---

## 5. Flashing Order

1. Flash **slboot** first with the PHY62xx download tool (using `bin/slboot.hex` / the SLB Flash boot partitions; note `scatter_load.sct` only maps SRAM execution regions);
2. Then flash the application (e.g. [`../slb_ota`](../slb_ota/README.md) or [`../multiconn`](../multiconn/README.md));
3. Afterwards, OTA upgrades on the application side are applied automatically by `slboot` from the exchange area (`0x11055000`) after a reset — no programmer connection is needed again.

---

## 6. Notes

- This directory is the **bootloader** and contains no user application logic; the business OTA channel is on the application side (see [`../slb_ota`](../slb_ota/README.md) or [`../multiconn`](../multiconn/README.md)).
- `run_application()` jumps via `#define __APP_RUN_ADDR__ (0x1FFF1838)` in `Source/slboot.c` (hardcoded in Keil `jump2app()`; GCC passes `ota_slb_xip_addr` when non-zero); keep it consistent with the application's `ER_IROM1` start address (`scatter_load.sct`).
- `ooo_bin.py` depends on Python's `intelhex` package: `pip install intelhex`.
