<div align="center">

# PHY62XX SDK V3.1.5 (with AI-Thinker Examples)

</div>

[![中文](https://img.shields.io/badge/中文-README-blue)](README.zh-CN.md)

This repository is based on the Phyplus **PHY62XX_SDK_3.1.5** (for PHY6222 / PHY6252 / PB-03 modules).
The original SDK sources are kept intact, and AI-Thinker's own examples are added under `example/ai-thinker-demo/`.

- Upstream SDK version: `PHY62XX_SDK_3.1.5` (see [release_note.md](release_note.md))
- Upstream baseline tag: `sdk-v3.1.5-upstream`
- Toolchains: Keil MDK5 (ARMCC V5.06) + GCC (`arm-none-eabi`)

---

## 1. Repository Layout

```
.
├── components/            # Upstream SDK components (drivers / BLE stack / profiles / libraries)
├── lib/                   # Upstream prebuilt libraries (ble_host.lib, rf.lib, mesh.lib, etc.)
├── misc/                  # Linker script fragments, ROM symbol table, jump table
├── _bld_script/           # Upstream build scripts
├── example/
│   ├── OTA/               # Upstream examples (kept as-is)
│   ├── PhyPlusPhy/
│   ├── ble_central/
│   ├── ble_mesh/
│   ├── ble_multi/
│   ├── ble_peripheral/
│   ├── peripheral/
│   └── ai-thinker-demo/   # ★ AI-Thinker examples
│       ├── multiconn/     # BLE dual role (peripheral + central) + AT + transparent UART + Xmodem OTA
│       ├── low_power_adv/ # Low-power advertising + MOD_USR1 software switch
│       ├── periph_uart_tput/  # BLE-UART throughput demo (1 Mbaud UART DMA)
│       ├── periph_spi_bridge/ # BLE-SPI slave bridge (P32 READY, 4 KB rings)
│       ├── spi_master_test/   # SPI master test firmware for periph_spi_bridge
│       ├── ble_ping/          # BLE application-level RTT (ping) test, two PB-03 boards
│       ├── linux_build/       # Linux GCC pure BLE peripheral + PhyPlus OTA + host unit tests
│       ├── slb_ota/           # SLB OTA application example (works with slboot)
│       └── slboot/            # SLB OTA bootloader
├── scripts/               # Repository maintenance scripts
├── docs/                  # Flashing guides & images (PB-03F_Flashing_Guide.md / .html)
├── README.md              # English (default)
├── README.zh-CN.md        # Chinese
└── release_note.md
```

> **Convention**: `components/`, `lib/`, `misc/`, `_bld_script/` and the upstream directories under `example/` are treated as **read-only**
> (only leftover upstream build artifacts and archives were cleaned up).
> AI-Thinker code lives only in `example/ai-thinker-demo/`, so the tree can be diffed against upstream and upgraded smoothly.

---

## 2. Examples

| Example | Path | Description | Docs |
|---------|------|-------------|------|
| **multiconn** | `example/ai-thinker-demo/multiconn` | Single-chip BLE dual role (1 peripheral + 1 central at the same time); built-in AT command framework, BLE-UART transparent service, UART Xmodem firmware upgrade, debug probe | [README](example/ai-thinker-demo/multiconn/README.md) |
| **low_power_adv** | `example/ai-thinker-demo/low_power_adv` | Low-power advertising demo: sleeps between advertising/connection events; the `MOD_USR1` switch is controlled over BLE via CHAR5; includes AI-Thinker DevInfo and PhyPlus OTA services | [README](example/ai-thinker-demo/low_power_adv/README.md) |
| **periph_uart_tput** | `example/ai-thinker-demo/periph_uart_tput` | Single-role bidirectional BLE-UART throughput demo: 1 Mbaud UART TX DMA, BLE UART service, AT commands, 5/5, measured ~81 kB/s zero-loss; no OTA/FS | [README](example/ai-thinker-demo/periph_uart_tput/README.md) |
| **periph_spi_bridge** | `example/ai-thinker-demo/periph_spi_bridge` | BLE ↔ SPI-slave bridge: 248-byte frames, P32 READY, 4 KB rings, DMA RX ISR parse + app re-arm, plaintext 8/8, 4 MHz master; measured ~100 kB/s downlink; 4 MHz MISO ~8% limitation | [README](example/ai-thinker-demo/periph_spi_bridge/README.md) |
| **spi_master_test** | `example/ai-thinker-demo/spi_master_test` | SPI0 master test firmware for `periph_spi_bridge`: 4 MHz, P32 READY input, downlink-only default, second PB-03 | [README](example/ai-thinker-demo/spi_master_test/README.md) |
| **ble_ping** | `example/ai-thinker-demo/ble_ping` | Two-board BLE application-level RTT (ping) test: `AT+ROLE` selects responder/pinger, reports min/avg/max/percentiles/jitter/loss; AT-controlled CI, PHY (1M/2M/Coded), DLE and payload; plaintext, no sleep | [README](example/ai-thinker-demo/ble_ping/README.md) |
| **linux_build** | `example/ai-thinker-demo/linux_build` | Linux GCC + Makefile pure BLE peripheral + PhyPlus original OTA low-coupling demo: 1:1 Keil5 memory map, automated `.hex`/`.hex16`/`_merged.hexf` packaging, and `make test` host unit tests (OTA verified on PB-03) | [README](example/ai-thinker-demo/linux_build/README.md) |
| **slb_ota** | `example/ai-thinker-demo/slb_ota` | OTA application example based on SLB (Smart Low-power Bootloader); receives firmware over the PPSP service | [README](example/ai-thinker-demo/slb_ota/README.md) |
| **slboot** | `example/ai-thinker-demo/slboot` | SLB OTA bootloader; checks the exchange area and moves/jumps to the new firmware | [README](example/ai-thinker-demo/slboot/README.md) |

> See [example/ai-thinker-demo/README.md](example/ai-thinker-demo/README.md) for an overview of all demos and how they relate.

> **Directory depth convention**: `example/ai-thinker-demo/<demo>` sits at the same depth as `example/ble_*/*` (3 levels),
> so relative paths such as `..\..\..\components\...` in the project files can be reused unchanged.
> Do **not** nest any deeper (e.g. `example/ai-thinker-demo/slb_ota/app`), or all those relative paths break.

---

## 3. Building

### 3.1 Keil MDK5

1. Install Keil MDK5, ARMCC V5.06 (ARM Compiler 5) and the `ARM.CMSIS.5.8.0` pack
2. Open the corresponding project:

   | Example | Project file |
   |---------|--------------|
   | multiconn | `example/ai-thinker-demo/multiconn/multiconn.uvprojx` |
   | low_power_adv | `example/ai-thinker-demo/low_power_adv/low_power_adv.uvprojx` |
   | periph_uart_tput | `example/ai-thinker-demo/periph_uart_tput/periph_uart_tput.uvprojx` |
   | periph_spi_bridge | `example/ai-thinker-demo/periph_spi_bridge/periph_spi_bridge.uvprojx` |
   | spi_master_test | `example/ai-thinker-demo/spi_master_test/spi_master_test.uvprojx` |
   | ble_ping | `example/ai-thinker-demo/ble_ping/ble_ping.uvprojx` |
   | slb_ota | `example/ai-thinker-demo/slb_ota/slb_ota.uvprojx` |
   | slboot | `example/ai-thinker-demo/slboot/slboot.uvprojx` |

3. Build outputs go to each project's `Objects/` and `Listings/` (ignored by `.gitignore`; do not commit)

> The **AI-Thinker examples** do not ship `.uvoptx` / `.uvguix.*` files (personal debug settings; Keil generates them on first open).
> A few upstream example directories may contain their own `.uvoptx`; those are kept exactly as upstream.

### 3.2 GCC

AI-Thinker examples that provide a `Makefile`:

| Example | Command | Notes |
|---------|---------|-------|
| **linux_build** | `cd example/ai-thinker-demo/linux_build && make -j` | **Recommended (builds out of the box)**: auto-normalizes `lib/*.lib`, outputs `.hex` / `.hex16` / `_merged.hexf`, supports `make test` host unit tests |
| slb_ota | `cd example/ai-thinker-demo/slb_ota/gcc && make -j` | Follows upstream `components.mk`; requires vendor GCC static libs (`libphy6222_*.a`) |
| slboot  | `cd example/ai-thinker-demo/slboot/gcc && make -j` | Follows upstream `slb_components.mk`; requires vendor GCC static libs (`libphy6222_*.a`) |

Requires the `arm-none-eabi-gcc` toolchain. `multiconn`, `low_power_adv`, `periph_uart_tput`, `periph_spi_bridge`, `spi_master_test` and `ble_ping` currently only provide Keil projects.
For differences between the GCC and Keil configurations of `slb_ota`, see [slb_ota/README.md](example/ai-thinker-demo/slb_ota/README.md#5-building).

---

## 4. Syncing with the Upstream SDK

```bash
# 1) Branch from the current main to import the new SDK (keeps repo maintenance commits such as .gitignore)
git switch -c upstream/v3.1.6 main
# ... overwrite components/ lib/ misc/ _bld_script/ upstream example/ dirs and release_note.md, then commit ...
git tag sdk-v3.1.6-upstream

# 2) Merge into the mainline (all AI-Thinker code lives under example/ai-thinker-demo/, so there are no conflicts)
git switch main
git merge upstream/v3.1.6

# 3) Verify that the SDK core (components/, lib/, misc/) is untouched relative to the baseline tag
./scripts/check-sdk-pristine.sh sdk-v3.1.6-upstream
```

> Maintainers: remember to push the baseline tag on the first push (`git push origin sdk-v3.1.5-upstream`, or the new tag after an upgrade).

---

## 5. Commit Conventions

- Do not commit build artifacts: `Objects/`, `Listings/`, `linux_build/build/`, `*.axf`, `*.htm`, `*.lnp`, `*.dep`,
  `*.uvguix.*`, `*.hex16`, `*.hexf` (already covered by `.gitignore`; `linux_build/bootloader/PB-03_v315_otaboot.hex` is a prebuilt OTA bootloader input explicitly tracked via `linux_build/.gitignore`)
- `ER_ROM_CODE`, `JUMP_TABLE`, `OTA_APP_LOADER`, `OTA_SECTOR` under each OTA bootloader's `bin/` directory
  (e.g. `example/ai-thinker-demo/slboot/bin/`, `example/OTA/OTA_internal_flash/bin/`) are **segmented `fromelf --bin`
  outputs retained in the repository** (matching upstream) for direct flashing / image merging; they are overwritten
  whenever the bootloader is rebuilt — do not delete them or ignore `bin/` in `.gitignore`
- Put new application code under each example's `source/user_define/`; avoid modifying SDK profile sources
- Add new examples under `example/ai-thinker-demo/<demo>/` and keep the 3-level depth

---

## 6. License

The upstream SDK, `lib/*.lib`, `components/ethermind/` (third-party mesh library),
`components/libraries/tinycrypt-0.2.8/` and others are governed by their respective licenses.
Confirm that the required permissions are obtained before public distribution.
See the LICENSE files / copyright notices in each directory.
