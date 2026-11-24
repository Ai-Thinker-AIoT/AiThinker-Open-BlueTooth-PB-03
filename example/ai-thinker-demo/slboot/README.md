<div align="center">

# SLB OTA Bootloader — slboot

</div>

[![中文](https://img.shields.io/badge/中文-README-blue)](README.zh-CN.md)

| Item | Description |
|------|-------------|
| SDK | PHY62XX_SDK_3.1.5 (PHY6222 / PHY6252, PB-03 module) |
| Example directory | `example/ai-thinker-demo/slboot` |
| Project files | `slboot/slboot.uvprojx` (Keil MDK5)<br>`slboot/gcc/Makefile` (GCC) |
| Companion examples | `example/ai-thinker-demo/slb_ota` (PPSP OTA application)<br>`example/ai-thinker-demo/multiconn` (UART Xmodem OTA application) |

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

1. **`slb_boot_load_exch_zone()`** — checks the Flash exchange area:
   - Reads the first 4 bytes of the exchange area; if they are not the `"OTAF"` marker, continue to step 2;
   - Validates the partition count (`2 ~ OTAF_PARTITION_NUM_MAX`);
   - Validates that the version / device type / hardware version / start address of the firmware in the exchange area match the current firmware;
   - If validation succeeds, calls `slb_apply_exch_zone_to_fw()` to move the new image into the running area and clears the exchange-area marker;
   - If any check fails, the exchange area is deleted (`SLB_DELETE_EXCHANGE_ZONE()`) to avoid repeated boot failures.
2. **`run_application()`** — reads the application entry address (`__APP_RUN_ADDR__` / `ota_slb_xip_addr`), disables cache bypass and jumps to the application.

The exchange area and move logic are implemented in the SDK's `components/profiles/slb/slb.c`; this directory only contains the boot entry.

> This directory is essentially the vendor `example/OTA/slboot` example; AI-Thinker made no functional changes
> (only the Keil project version metadata was synchronised during the migration).

---

## 2. Memory Layout (`scatter_load.sct`, SRAM)

| Region | Start | Size | Description |
|--------|-------|------|-------------|
| `JUMP_TABLE` | `0x1FFF0000` | `0x400` | Jump table (`jump_table_mem_area`) |
| `GOLBAL_CONFIG` | `0x1FFF0400` | `0x400` | Global configuration (`global_config_area`, original vendor spelling in `.sct`) |
| `ER_ROM_CODE` | `0x1FFF1838` | load region `0x4700` | Bootloader body (SRAM code; comment notes 48 KB total OTA ROM limit) |
| `OTA_SECTOR` | `0x1FFFB300` | `0x4100` | SRAM 16 KB + 16 B partition move buffer (`ota_partition_buffer_area`, not the Flash exchange area) |
| `OTA_APP_LOADER` | `0x1FFFF400` | `0xC00` | Jump loader + stack (`ota_app_loader_area`) |

> **These addresses must match the application's (`slb_ota` / `multiconn`) linker script.** When changing
> partitions, the application start address or the chip capacity, modify slboot and the application as a pair
> and re-verify the upgrade flow.

---

## 3. Directory Structure

```
slboot/
├── Source/
│   ├── main.c              # Entry: clock/interrupt/RF/HAL init → slboot_main()
│   ├── slboot.c/.h         # Main boot flow: exchange-area check + jump to application
│   ├── slboot_Main.c       # Bootloader OSAL entry
│   ├── ota.c/.h            # OTA protocol and Flash read/write (vendor)
│   ├── ota_Main.c          # OTA task initialisation
│   ├── OSAL_ota.c          # OSAL task table (OTA)
│   └── OSAL_slboot.c       # OSAL task table (bootloader)
├── bin/
│   ├── ER_ROM_CODE         # Keil `fromelf --bin` segmented outputs (retained in-repo from upstream)
│   ├── JUMP_TABLE
│   ├── OTA_APP_LOADER
│   └── OTA_SECTOR
├── gcc/                    # GCC build: Makefile, slb_components.cflags/.mk,
│                           # phy6222_slb_start.s, phy6222_slb_cstart.c
├── slboot.uvprojx          # Keil project
├── scatter_load.sct        # Keil memory layout
├── slb.ld / slb_xip.ld     # GCC linker scripts
├── ram.ini                 # Debug initialisation script
└── ooo_bin.py              # Hex parsing / packing helper
```

> The four files under `bin/` are **segmented `fromelf --bin` outputs** retained in the repository
> (matching upstream) for direct flashing / image merging; they are overwritten whenever `slboot` is rebuilt
> in Keil. **Do not delete them and do not add `bin/` to `.gitignore`.**

---

## 4. Building

### Keil MDK5

Open `slboot.uvprojx` and build; outputs:

- `Objects/slboot.axf` and `Listings/` (ignored by `.gitignore`)
- `bin/slboot.hex` (`fromelf --i32combined`, ignored by `*.hex`)
- `bin/ER_ROM_CODE`, `bin/JUMP_TABLE`, `bin/OTA_APP_LOADER`, `bin/OTA_SECTOR` (`fromelf --bin`)

### GCC

```bash
cd gcc
make -j
```

Outputs `gcc/output/slboot.elf`, `slboot.bin`, `slboot.ihex`.

---

## 5. Flashing Order

1. Flash **slboot** first with the PHY62xx download tool (using the partitions in `scatter_load.sct`);
2. Then flash the application (e.g. `slb_ota` or `multiconn`);
3. Afterwards, OTA upgrades on the application side are applied automatically by slboot from the exchange area after a reset — no programmer connection is needed again.

---

## 6. Notes

- This directory is the **bootloader** and contains no user application logic; the business OTA channel is on the application side (see `../slb_ota` or `../multiconn`).
- `run_application()` jumps via `#define __APP_RUN_ADDR__ (0x1FFF1838)` in `Source/slboot.c` (or `ota_slb_xip_addr` for XIP apps); keep it consistent with the application's `ER_IROM1` start address (`scatter_load.sct`).
- `ooo_bin.py` depends on Python's `intelhex` package: `pip install intelhex`.
