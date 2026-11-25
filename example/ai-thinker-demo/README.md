<div align="center">

# AI-Thinker Examples

</div>

[![中文](https://img.shields.io/badge/中文-README-blue)](README.zh-CN.md)

AI-Thinker-maintained example projects for the PHY62XX SDK (PHY6222 / PHY6252, PB-03 module).
Everything outside this directory belongs to the upstream SDK and is treated as read-only; AI-Thinker
application code and demos are kept here so the tree can be diffed against upstream and merged cleanly.

---

## 1. Demo List

| Demo | Type | Purpose | Toolchain | Docs |
|------|------|---------|-----------|------|
| **multiconn** | Application | Single-chip BLE **dual role** (1 peripheral + 1 central at the same time). Includes an AT command framework, BLE-UART transparent service, transparent mode (`AT+RAW`), UART Xmodem firmware upgrade and a debug probe. | Keil MDK5 | [README](multiconn/README.md) |
| **low_power_adv** | Application | **Low-power advertising** demo based on `simpleBlePeripheral`. Sleeps between advertising/connection events; the `MOD_USR1` low-power switch is controlled over BLE by writing `07 00` / `07 01` to SimpleProfile CHAR5. Includes AI-Thinker DevInfo and PhyPlus OTA services. | Keil MDK5 | [README](low_power_adv/README.md) |
| **slb_ota** | Application | OTA application based on **SLB (Smart Low-power Bootloader)**. Receives firmware over the **PPSP** service (`0xFEB3`) and soft-resets into the bootloader, which applies the image. | Keil MDK5 + GCC | [README](slb_ota/README.md) |
| **slboot** | Bootloader | SLB OTA **bootloader** derived from the vendor example: checks the Flash exchange area, moves the new image and jumps to it. Required by the OTA flow of both applications above. | Keil MDK5 + GCC | [README](slboot/README.md) |

## 2. How They Fit Together

```
multiconn ──UART Xmodem OTA──┐
                             ├──► slboot (checks the exchange area, moves the image, jumps)
slb_ota   ──PPSP OTA─────────┘
```

- `low_power_adv` is a **standalone application**; it does not depend on `slboot` and is not part of the OTA flow below.
- `multiconn` and `slb_ota` are **applications**; `slboot` is the **bootloader** they boot through.
- Both applications write the new image into the SLB exchange area and set the `"OTAF"` flag, then soft-reset; `slboot` performs the move on the next boot.
- First-time flashing always needs `slboot` plus the application (see each demo's README for the partition layout).

## 3. Choosing a Demo

| If you want to... | Start with |
|-------------------|------------|
| Run a single chip as both BLE peripheral and central, with AT commands and transparent UART | `multiconn` |
| Demonstrate low-power advertising/sleep and a software low-power switch | `low_power_adv` |
| Add BLE OTA (PPSP) to a peripheral application | `slb_ota` (+ `slboot`) |
| Understand or modify the SLB boot / upgrade logic | `slboot` |

## 4. Conventions

- Keep each demo at `example/ai-thinker-demo/<demo>/` (3 levels); do not nest deeper, or the relative paths (`..\..\..\components\...`) in the project files break.
- Put new application code under each demo's `source/user_define/`; do not modify SDK sources under `components/`.
- Build outputs (`Objects/`, `Listings/`, ...) are ignored by `.gitignore`; see the root README for the full list.
- The files under `slboot/bin/` (`ER_ROM_CODE`, `JUMP_TABLE`, `OTA_APP_LOADER`, `OTA_SECTOR`) are segmented `fromelf --bin` outputs retained in the repository (matching upstream) for direct flashing / image merging and are overwritten when `slboot` is rebuilt — do not delete them or ignore `bin/`.
