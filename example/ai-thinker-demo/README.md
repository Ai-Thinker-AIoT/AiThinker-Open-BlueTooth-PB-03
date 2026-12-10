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
| **periph_uart_tput** | Application | Single-role **bidirectional BLE-UART bridge / throughput demo** based on `simpleBlePeripheral`. AT command framework, 1 Mbaud UART TX DMA, AI-Thinker BLE UART service (`55535343-…`), auto DLE 251 + LE 2M, 5/5 packets per event; measured ~81 kB/s zero-loss. No OTA/FS. | Keil MDK5 | [README](periph_uart_tput/README.md) |
| **periph_spi_bridge** | Application | **BLE ↔ SPI-slave bridge** derived from `periph_uart_tput`: SPI0 slave + DMA CH1/CH2, fixed 248-byte frames, **P32 READY** handshake (no DATA/BUSY), 4 KB TX/RX rings, DMA RX ISR parse + application-task re-arm, plaintext 8/8, 4 MHz master; measured ~100 kB/s downlink. 4 MHz MISO has ~8% error-rate limitation. | Keil MDK5 | [README](periph_spi_bridge/README.md) |
| **spi_master_test** | Test tool | SPI0 **master** test firmware for `periph_spi_bridge`: **4 MHz**, **P32 READY input**, downlink-only default profile, 248-byte frames, logs over UART0. Flash it to a second PB-03 to exercise the SPI slave demo. | Keil MDK5 | [README](spi_master_test/README.md) |
| **ble_ping** | Test tool | **BLE application-level RTT / ping** demo. Two PB-03 boards run the same image; `AT+ROLE=1` turns one into the pinger (scan/connect), the other stays responder (advertise/echo). Reports min/avg/max/P50/P95/P99, jitter and loss; AT controls for CI, PHY (1M/2M/Coded), DLE and payload size. Plaintext, no sleep, RTC timestamp (~30 µs). | Keil MDK5 | [README](ble_ping/README.md) |
| **linux_build** | Application | **Linux GCC + Makefile** pure BLE peripheral + **PhyPlus original OTA** (`ota_app_service`) low-coupling layered demo: 1:1 Keil5 memory layout, automatic build-time `.lib` normalization and `.hex` / `.hex16` / `_merged.hexf` packaging, pure-C business layer with `make test` Linux host unit tests; OTA verified on PB-03 hardware. | Linux GCC (Makefile) | [README](linux_build/README.md) |
| **slb_ota** | Application | OTA application based on **SLB (Smart Low-power Bootloader)**. Receives firmware over the **PPSP** service (`0xFEB3`) and soft-resets into the bootloader, which applies the image. | Keil MDK5 + GCC | [README](slb_ota/README.md) |
| **slboot** | Bootloader | SLB OTA **bootloader** derived from the vendor example: checks the Flash exchange area, moves the new image and jumps to it. Required by the OTA flow of both applications above. | Keil MDK5 + GCC | [README](slboot/README.md) |

## 2. How They Fit Together

```
multiconn   ──UART Xmodem OTA──┐
                               ├──► slboot (checks the exchange area, moves the image, jumps)
slb_ota     ──PPSP OTA─────────┘

linux_build ──PhyPlus OTA──────► OTA_internal_flash (PB-03_v315_otaboot.hex)
```

- `low_power_adv` is a **standalone application**; it does not depend on `slboot` and is not part of the OTA flow below.
- `periph_uart_tput` is also **standalone** (no OTA/bootloader dependency) and is the reference for a single-role bidirectional BLE-UART bridge.
- `periph_spi_bridge` is the SPI-slave variant of the same bridge; it is standalone and intended for hosts that need more than the 1 Mbaud UART ceiling.
- `spi_master_test` is the companion SPI master firmware for `periph_spi_bridge`; it is a test tool, not a BLE application.
- `ble_ping` is a **standalone two-board latency test tool**. It is derived from `multiconn` but pared down to the dual-role scheduler, AT framework and BLE UART service; no OTA/FS.
- `linux_build` uses **PhyPlus original internal-flash OTA** (bundles `bootloader/PB-03_v315_otaboot.hex`, builds `build/linux_build_merged.hexf` for single-file flashing and `build/linux_build.hex16` for BLE OTA), independent of `slboot`.
- `multiconn` and `slb_ota` are **applications**; `slboot` is the **bootloader** they boot through.
- Both applications write the new image into the SLB exchange area and set the `"OTAF"` flag, then soft-reset; `slboot` performs the move on the next boot.
- First-time flashing always needs `slboot` plus the application (see each demo's README for the partition layout).

## 3. Choosing a Demo

| If you want to... | Start with |
|-------------------|------------|
| Run a single chip as both BLE peripheral and central, with AT commands and transparent UART | `multiconn` |
| Demonstrate low-power advertising/sleep and a software low-power switch | `low_power_adv` |
| Build a single-role bidirectional BLE-UART bridge with AT + UART DMA | `periph_uart_tput` |
| Go beyond the 1 Mbaud UART ceiling with a BLE ↔ SPI-slave bridge | `periph_spi_bridge` |
| Exercise the SPI slave with a second PB-03 acting as SPI master | `spi_master_test` (+ `periph_spi_bridge`) |
| Measure BLE central↔peripheral round-trip latency (ping-style) | `ble_ping` |
| Build a pure BLE peripheral + PhyPlus original OTA under Linux GCC/Makefile with host unit tests | `linux_build` |
| Add BLE OTA (PPSP) to a peripheral application | `slb_ota` (+ `slboot`) |
| Understand or modify the SLB boot / upgrade logic | `slboot` |

## 4. Conventions

- Keep each demo at `example/ai-thinker-demo/<demo>/` (3 levels); do not nest deeper, or the relative paths (`..\..\..\components\...`) in the project files break.
- Put new application code under each demo's `source/user_define/`; do not modify SDK sources under `components/`.
- Build outputs (`Objects/`, `Listings/`, ...) are ignored by `.gitignore`; see the root README for the full list.
- The files under `slboot/bin/` (`ER_ROM_CODE`, `JUMP_TABLE`, `OTA_APP_LOADER`, `OTA_SECTOR`) are segmented `fromelf --bin` outputs retained in the repository (matching upstream) for direct flashing / image merging and are overwritten when `slboot` is rebuilt — do not delete them or ignore `bin/`.
