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
| **multiconn** | Application | Single-chip BLE **dual role** (1 peripheral + 1 central at the same time). Includes an AT command framework, BLE-UART transparent service, transparent mode (`AT+RAW`), UART Xmodem firmware upgrade and a debug probe. | Keil MDK5 + Linux GCC | [README](multiconn/README.md) |
| **low_power_adv** | Application | **Low-power advertising** demo based on `simpleBlePeripheral`. Sleeps between advertising/connection events; the `MOD_USR1` low-power switch is controlled over BLE by writing `07 00` / `07 01` to SimpleProfile CHAR5. Includes AI-Thinker DevInfo and PhyPlus OTA services. | Keil MDK5 + Linux GCC | [README](low_power_adv/README.md) |
| **periph_uart_tput** | Application | Single-role **bidirectional BLE-UART bridge / throughput demo** based on `simpleBlePeripheral`. AT command framework, 1 Mbaud UART TX DMA, AI-Thinker BLE UART service (`55535343-…`), auto DLE 251 + LE 2M, 5/5 packets per event; measured ~81 kB/s zero-loss. No OTA/FS. | Keil MDK5 + Linux GCC | [README](periph_uart_tput/README.md) |
| **periph_spi_bridge** | Application | **BLE ↔ SPI-slave bridge** derived from `periph_uart_tput`: SPI0 slave + DMA CH1/CH2, fixed 248-byte frames, **P32 READY** handshake (no DATA/BUSY), 4 KB TX/RX rings, DMA RX ISR parse + application-task re-arm, plaintext 8/8, 4 MHz master; measured ~100 kB/s downlink. 4 MHz MISO has ~8% error-rate limitation. | Keil MDK5 + Linux GCC | [README](periph_spi_bridge/README.md) |
| **spi_master_test** | Test tool | SPI0 **master** test firmware for `periph_spi_bridge`: **4 MHz**, **P32 READY input**, downlink-only default profile, 248-byte frames, logs over UART0. Flash it to a second PB-03 to exercise the SPI slave demo. | Keil MDK5 + Linux GCC | [README](spi_master_test/README.md) |
| **ble_ping** | Test tool | **BLE application-level RTT / ping** demo. Two PB-03 boards run the same image; `AT+ROLE=1` turns one into the pinger (scan/connect), the other stays responder (advertise/echo). Reports min/avg/max/P50/P95/P99, jitter and loss; AT controls for CI, PHY (1M/2M/Coded), DLE and payload size. Plaintext, no sleep, RTC timestamp (~30 µs). | Keil MDK5 + Linux GCC | [README](ble_ping/README.md) |
| **slb_ota** | Application | OTA application based on **SLB (Smart Low-power Bootloader)**. Receives firmware over the **PPSP** service (`0xFEB3`) and soft-resets into the bootloader, which applies the image. | Keil MDK5 + Linux GCC | [README](slb_ota/README.md) |
| **slboot** | Bootloader | SLB OTA **bootloader** derived from the vendor example: checks the Flash exchange area, moves the new image and jumps to it. Required by the OTA flow of both applications above. | Keil MDK5 + Linux GCC | [README](slboot/README.md) |

## 2. How They Fit Together

```
multiconn   ──UART Xmodem OTA──┐
                               ├──► slboot (checks the exchange area, moves the image, jumps)
slb_ota     ──PPSP OTA─────────┘

low_power_adv ──PhyPlus OTA────► OTA_internal_flash (PB-03_v315_otaboot.hex)
```

- `low_power_adv` is a **standalone application** with PhyPlus original OTA (`PB-03_v315_otaboot.hex`); it does not depend on `slboot` (Linux GCC builds emit `build/low_power_adv_merged.hexf` and `build/low_power_adv.hex16` automatically).
- `periph_uart_tput` is also **standalone** (no OTA/bootloader dependency) and is the reference for a single-role bidirectional BLE-UART bridge.
- `periph_spi_bridge` is the SPI-slave variant of the same bridge; it is standalone and intended for hosts that need more than the 1 Mbaud UART ceiling.
- `spi_master_test` is the companion SPI master firmware for `periph_spi_bridge`; it is a test tool, not a BLE application.
- `ble_ping` is a **standalone two-board latency test tool**. It is derived from `multiconn` but pared down to the dual-role scheduler, AT framework and BLE UART service; no OTA/FS.
- `multiconn` and `slb_ota` are **applications**; `slboot` is the **bootloader** they boot through.
- Both applications write the new image into the SLB exchange area and set the `"OTAF"` flag, then soft-reset; `slboot` performs the move on the next boot.
- First-time flashing always needs `slboot` plus the application (see each demo's README for the partition layout).

## 3. OTA Scheme Comparison & Selection

This repository provides **two distinct, non-interchangeable OTA architectures** for PB-03 (PHY6222 / 512 KB Flash). Choose one based on your product requirements:

| Aspect | PhyPlus Original Internal-Flash OTA | SLB OTA (BLE PPSP) | SLB OTA (UART Xmodem) |
|--------|-------------------------------------|--------------------|-----------------------|
| **Reference demo** | `low_power_adv` | `slb_ota` + `slboot` | `multiconn` + `slboot` |
| **Bootloader** | `PB-03_v315_otaboot.hex` (prebuilt vendor `OTA_internal_flash` with standalone BLE OTA stack) | `slboot` (source in `example/ai-thinker-demo/slboot/`, lightweight mover only, no BLE stack) | Same (`slboot`) |
| **Upgrade channel / service** | App enters bootloader on OTA command; bootloader advertises and receives firmware (OTA Service `5833FF01-…`) | App receives firmware in the background over GATT **PPSP (`0xFEB3`)** | App receives firmware over UART `AT+UARTOTA` + Xmodem-1K |
| **Flash layout & exchange area** | 512 KB single-bank: `0x11002000` 1st bootinfo, `0x11003000` 2nd bootinfo, `0x11011000` App SRAM (60 KB), `0x11020000` App XIP; **no 172 KB exchange area overhead** | Same running layout + **`0x11055000`–`0x1107FFFF` (172 KB) SLB exchange area**; full-image CRC16 + `"OTAF"` flag, then soft-reset into `slboot` to apply | Same (writes to `0x11055000` SLB exchange area + `"OTAF"` flag) |
| **Power-loss resilience** | Power loss while overwriting app stays in bootloader (recoverable by re-flashing via PhyPlus OTA App) | Running app is untouched during transfer; failed/aborted transfers discard the exchange area and **keep the old firmware running** | Same (old firmware remains intact until apply) |
| **Upgrade package & tool** | `.hex16` (`<= 16 KB` chunks), using vendor PhyPlus BLE OTA App / WeChat mini-program | SLB exchange image, using a mobile PPSP (`0xFEB3`) OTA tool | `*_ota.bin` (CRC16 + 16 KB chunks), using [`multiconn/ota.py`](multiconn/ota.py) |
| **Linux GCC outputs** | Auto-emits `.hex` / `.hex16` / `_merged.hexf` (bundled with `PB-03_v315_otaboot.hex`) | Emits `.hex` (`PACK_PHY_OTA := 0`, does not bundle vendor otaboot) | Emits `.hex` |
| **Linux one-shot initial flash** | `make flash DEMO=low_power_adv PORT=/dev/ttyUSB0` (flashes `_merged.hexf`) | `make flash DEMO=slb_ota PORT=/dev/ttyUSB0` (auto-builds & merges `slboot`) | `make flash DEMO=multiconn PORT=/dev/ttyUSB0` (auto-builds & merges `slboot`) |

**Selection guidance:**

- **Choose PhyPlus Original OTA (`low_power_adv`)** if you only need phone-direct BLE OTA with the vendor app, prefer zero custom bootloader maintenance, and want to keep the full Flash space without reserving a 172 KB exchange area.
- **Choose SLB OTA (`slboot` + `slb_ota` / `multiconn`)** if you need background download with zero downtime on aborted transfers, host-MCU firmware upgrade over UART/SPI, or custom version/encryption verification inside the bootloader.
- **Do not mix bootloaders**: `PB-03_v315_otaboot.hex` and `slboot` are not interchangeable. Although `slb_ota` reuses the `PHY_OTA_ENABLE` macro to enable PPSP registration, it must be paired with `slboot` (`PACK_PHY_OTA := 0` in its `Makefile`).

## 4. Choosing a Demo

| If you want to... | Start with |
|-------------------|------------|
| Run a single chip as both BLE peripheral and central, with AT commands and transparent UART | `multiconn` |
| Demonstrate low-power advertising/sleep and a software low-power switch | `low_power_adv` |
| Build a single-role bidirectional BLE-UART bridge with AT + UART DMA | `periph_uart_tput` |
| Go beyond the 1 Mbaud UART ceiling with a BLE ↔ SPI-slave bridge | `periph_spi_bridge` |
| Exercise the SPI slave with a second PB-03 acting as SPI master | `spi_master_test` (+ `periph_spi_bridge`) |
| Measure BLE central↔peripheral round-trip latency (ping-style) | `ble_ping` |
| Add BLE OTA (PPSP) to a peripheral application | `slb_ota` (+ `slboot`) |
| Understand or modify the SLB boot / upgrade logic | `slboot` |

## 5. Conventions

- Keep each demo at `example/ai-thinker-demo/<demo>/` (3 levels); do not nest deeper, or the relative paths (`..\..\..\components\...`) in the project files break.
- Put new application code under each demo's `source/user_define/`; do not modify SDK sources under `components/`.
- Build outputs (`Objects/`, `Listings/`, `build/`, ...) are ignored by `.gitignore`; see the root README for the full list.
- The files under `slboot/bin/` (`ER_ROM_CODE`, `JUMP_TABLE`, `OTA_APP_LOADER`, `OTA_SECTOR`) are segmented `fromelf --bin` outputs retained in the repository (matching upstream) for direct flashing / image merging and are overwritten when `slboot` is rebuilt — do not delete them or ignore `bin/`.
