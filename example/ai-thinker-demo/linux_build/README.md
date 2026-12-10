<div align="center">

# Linux GCC Pure BLE Peripheral + PhyPlus Original OTA — `linux_build`

</div>

[![中文](https://img.shields.io/badge/中文-README-blue)](README.zh-CN.md)

| Item | Description |
|------|-------------|
| SDK | PHY62XX_SDK_3.1.5 (PHY6222 / PHY6252, PB-03 module) |
| Directory | `example/ai-thinker-demo/linux_build` |
| Build system | Linux `Makefile` + `arm-none-eabi-gcc` (verified on 14.2.Rel1) |
| OTA scheme | PhyPlus original internal-flash OTA (`ota_app_service` + `bootloader/PB-03_v315_otaboot.hex`) |
| Hardware status | Verified on PB-03 hardware (advertising, connection, and BLE OTA upgrade passed) |
| Host unit tests | `make test` (Linux `gcc` + AddressSanitizer / UBSan) |

---

## 1. Design Goals & Highlights

1. **Output parity with Keil MDK5**:
   - Preprocessor defines match Keil5 BLE Peripheral + PhyPlus OTA projects 1:1 (`CFG_SLEEP_MODE=PWR_MODE_SLEEP`, `PHY_OTA_ENABLE`, `MTU_SIZE=247`, `HOST_CONFIG=4`, `MAX_NUM_LL_CONN=1`, etc.);
   - [linker/phy6222_keil_compat.ld](linker/phy6222_keil_compat.ld) and [source/port/startup_phy6222.S](source/port/startup_phy6222.S) reproduce the Keil5 `scatter_load.sct` memory map (`0x1FFF0000`, `0x1FFF0400`, `0x1FFF1838` vector table, `0x1FFFC000` DTM, `0x11020000` XIP), enforcing `ASSERT(__Vectors == 0x1FFF1838)` for `OTA_internal_flash`;
   - Leaves upstream read-only SDK directories (`components/`, `lib/`, `misc/`) completely untouched: ROM symbols are generated at build time from `misc/bb_rom_sym_m0.txt`, and [tools/normalize_armcc_lib.py](tools/normalize_armcc_lib.py) normalizes Keil `lib/rf.lib` and `lib/ble_host.lib` into `build/lib/*.a`;
   - A single `make` invocation outputs all three Keil5 / PhyPlusKit-compatible firmware artifacts:
     - `build/linux_build.hex` (Keil `fromelf --i32combined` multi-segment Intel HEX)
     - `build/linux_build.hex16` (≤16 KB chunked PhyPlus BLE OTA package)
     - `build/linux_build_merged.hexf` (single-file flashable image merging `bootloader/PB-03_v315_otaboot.hex` and the application)
2. **Low-coupling, high-cohesion 4-layer architecture**:
   - **Config layer** (`source/config/`): centralizes pins, BLE parameters, and OSAL event bits to eliminate bit collisions;
   - **Port / BSP layer** (`source/port/`, `source/bsp/`): isolates GCC startup, AEABI shims, UART logging, and the `MOD_USR1` sleep lock;
   - **BLE layer** (`source/ble/`): splits GAP management, custom GATT service (`0xFFF0`), Device Information Service (`0x180A`), and PhyPlus OTA adapter (`0x5833FF01`) with zero cross-includes between siblings;
   - **Core business layer** (`source/user_define/`): `app_event` and `app_logic` have **zero SDK dependencies**, interact with platform services exclusively through injected `app_logic_ops_t` callbacks, and run natively under Linux host unit tests.

---

## 2. Directory Layout

```text
linux_build/
├── .gitignore                        # Ignores build/, tracks !bootloader/*.hex
├── Makefile                          # Cross-build + OTA packaging + host tests
├── README.md                         # English documentation
├── README.zh-CN.md                   # Chinese documentation
├── README.html                       # Offline bilingual HTML documentation
├── main.c                            # Thin chip entry (clocks/RF/IO/WDT -> app_main)
├── linker/
│   └── phy6222_keil_compat.ld        # Keil5 scatter_load.sct equivalent GNU ld script
├── bootloader/
│   └── PB-03_v315_otaboot.hex        # Prebuilt PhyPlus original OTA bootloader
├── tools/
│   ├── normalize_armcc_lib.py        # Build-time ARMCC 5 .lib -> GNU ld .a normalizer
│   └── pack_phyplus_ota.py           # Keil-compat .hex / OTA .hex16 / merged .hexf packer
├── source/
│   ├── config/
│   │   ├── board_config.h            # Pins, UART0 log, RF, watchdog settings
│   │   ├── app_config.h              # Device name, adv/conn params, GATT UUIDs, versions
│   │   └── app_osal_events.h         # Centralized OSAL event bitmask table
│   ├── port/
│   │   ├── startup_phy6222.S         # Cortex-M0 vector table (0x1FFF1838) & Reset_Handler
│   │   ├── aeabi_compat.c            # 5 SRAM-resident ARMCC AEABI compatibility shims
│   │   └── flash_gcc_wrap.c          # Compiles SDK flash.c under GCC without editing SDK
│   ├── osal/
│   │   ├── osal_app.c                # OSAL task table and initialization
│   │   └── app_bootstrap.c/.h        # Sole composition root & event dispatcher
│   ├── bsp/
│   │   ├── bsp_log.c/.h              # UART0 (P9/P10 @ 115200) log wrapper
│   │   └── bsp_pwr.c/.h              # MOD_USR1 sleep lock & SRAM sleep/wakeup hooks
│   ├── ble/
│   │   ├── ble_gap_mgr.c/.h          # Peripheral GAP advertising & connection manager
│   │   ├── ble_gatt_user.c/.h        # Custom 0xFFF0 service (0xFFF1 RX / 0xFFF2 TX)
│   │   ├── ble_devinfo.c/.h          # 0x180A Device Info Service (subscribes to MAC)
│   │   └── ble_ota_adapter.c/.h      # PhyPlus original OTA service adapter
│   └── user_define/                  # Pure-C business logic (zero SDK headers)
│       ├── app_event.c/.h            # Publish-subscribe event bus
│       └── app_logic.c/.h            # Command handler & echo logic
└── tests/
    └── test_user_define.c            # Linux host unit tests
```

---

## 3. BLE Parameters, GATT Services & Commands

### 3.1 Advertising & Connection Defaults (`source/config/app_config.h`, `board_config.h`)

| Parameter | Default | Notes |
|-----------|---------|-------|
| Device name | `AI-Linux-PB03` | Scan response + GAP Device Name |
| Adv interval | `500 ms` (`800 × 625 µs`) | Connectable undirected, channels 37/38/39 |
| Manufacturer data | `FF FF 01 'L' 'N' 'X' <sleep>` | Last byte tracks `MOD_USR1` sleep (`0x01`=allowed, `0x00`=blocked) |
| Connection interval | `30 ms – 1000 ms` (`24 – 800` × 1.25 ms) | `Slave Latency = 0`, timeout `5000 ms` |
| TX power / PHY / MTU | `-2 dBm` / 1M+2M PHY + DLE / MTU `247` | Matches Keil5 low-power peripheral defaults |
| Debug UART / Watchdog | `UART0` (`P9` TX / `P10` RX, `115200 8N1`) / `WDG_2S` | Pull `P20` HIGH at boot for RF DTM direct test |

### 3.2 GATT Services

| Service | UUID | Characteristics / Notes |
|---------|------|-------------------------|
| Generic Access (GAP) | `0x1800` | Device name `AI-Linux-PB03` |
| Generic Attribute (GATT) | `0x1801` | Service Changed |
| Device Information | `0x180A` | Model `PB-03F`, Manufacturer `AI-Thinker`, Firmware `V1.0.0`, Hardware `V1.0`, Software `SDK-V3.1.5`, Serial Number (runtime 12-hex MAC), System ID |
| **PhyPlus OTA Service** | `5833ff01-9b8b-5191-6142-22a4536ef123` | `5833ff02` (command write), `5833ff03` (response notify); works with PhyPlus OTA mobile tools and `OTA_internal_flash` |
| User Service | `0xFFF0` | `0xFFF1` (Write / Write No Rsp, downlink), `0xFFF2` (Notify / Read + CCCD, uplink) |

### 3.3 Built-in Commands on `0xFFF1` (enable Notify on `0xFFF2` first)

| Write payload (Hex) | Behavior | Notify reply (`0xFFF2`) |
|---------------------|----------|-------------------------|
| `01` | Query runtime status | `81 <sleep_on> <connected> <rx_cnt_lo> <rx_cnt_hi>` |
| `07 00` / `07 01` | Disable / enable deep sleep (`MOD_USR1`) and sync adv byte | `87 <sleep_on>` |
| `0F` | Soft-reset into PhyPlus OTA bootloader after 200 ms | `8F 00` |
| Any other bytes | Echo payload back (connectivity smoke test) | Same bytes |

---

## 4. Memory & 512 KB Single-Bank Flash Layout

### 4.1 On-Chip SRAM (default `-Os` build)

| Section | Address range | Measured size | Notes |
|---------|---------------|---------------|-------|
| `.jump_table` | `0x1FFF0000` – `0x1FFF0400` | `1,024 B` | ROM jump table (`JUMP_TABLE`) |
| `.global_config` | `0x1FFF0400` – `0x1FFF0800` | `1,024 B` (ZI) | Global config block (zeroed at boot) |
| `.er_irom1` + `.bss` + `.stack` | `0x1FFF1838` – `0x1FFFA518` | `36,064 B` | Vector table locked at `0x1FFF1838`; fits inside `RET_SRAM0\|RET_SRAM1` (48 KB) with ~`6.9 KB` headroom |
| `.er_irom2` | `0x1FFFC000` – `0x1FFFCF80` | `3,968 B` | RF DTM region (`RET_SRAM2`) |

### 4.2 512 KB Single-Bank Flash Map (`build/linux_build_merged.hexf`)

| Flash range | Capacity | Partition | Measured size |
|-------------|----------|-----------|---------------|
| `0x11002000` – `0x11002FFF` | `4 KB` | `OTAF_1st_BOOTINFO_ADDR` (Bootloader table) | `352 B` |
| `0x11003000` – `0x11003FFF` | `4 KB` | `OTAF_2nd_BOOTINFO_ADDR` (App table + CRC16-`0xA001`) | `128 B` (7 parts) |
| `0x11005000` – `0x1100AFFF` | `24 KB` | Bootloader SRAM bank | `22,368 B` |
| `0x1100B000` – `0x11010FFF` | `24 KB` | Bootloader XIP code | `23,608 B` |
| `0x11011000` – `0x1101FFFF` | `60 KB` | `OTAF_APP_BANK_0_ADDR` (App SRAM bank) | `30,724 B` (~50%) |
| `0x11020000` – `0x1103FFFF` | `128 KB` | App XIP code (`ER_ROM_XIP`) | `39,976 B` (~31%) |

---

## 5. Building & Testing

### 5.1 Prerequisites
- `arm-none-eabi-gcc` (verified with Arm GNU Toolchain 14.2.Rel1; auto-detected in `PATH` or `~/.local/bin/`, or override via `CROSS_COMPILE=/path/to/arm-none-eabi-`)
- `make`, `python3`, `awk`
- Native `gcc` for Linux host unit tests

### 5.2 Targets & Build Options

```bash
cd example/ai-thinker-demo/linux_build

# Build firmware + package .hex / .hex16 / _merged.hexf (default -Os, sleep ON, OTA ON)
make -j

# Build switches
make DEBUG=1 -j          # -Og -g3 debug build
make SLEEP=0 -j          # Disable sleep (PWR_MODE_NO_SLEEP)
make OTA=0 -j            # Disable PhyPlus OTA service registration
make V=1                 # Verbose compiler commands
make CROSS_COMPILE=/opt/arm/bin/arm-none-eabi- -j
make BOOT_HEX=/path/to/custom_otaboot.hex hexf

# Standalone targets
make hex16               # Generate BLE OTA package build/linux_build.hex16
make hexf                # Generate merged flash image build/linux_build_merged.hexf
make asm                 # Generate disassembly build/linux_build.asm
make bins                # Export per-region raw bins build/bin/{JUMP_TABLE,ER_IROM1,ER_IROM2,ER_ROM_XIP}
make size                # Print ELF section size summary
make test                # Compile & run Linux host unit tests (ASan + UBSan)
make clean               # Remove build/
```

All build outputs go to `build/` (ignored by `.gitignore`):
- `build/linux_build_merged.hexf` (`322 KB`): merged Bootloader + App single-file flash image
- `build/linux_build.hex16` (`195 KB`): ≤16 KB chunked PhyPlus BLE OTA upgrade file
- `build/linux_build.hex` (`195 KB`): Keil5 `fromelf --i32combined`-compatible multi-segment Intel HEX
- `build/linux_build.elf` / `build/linux_build.map`: debug ELF and linker map

---

## 6. Flashing, OTA & Notes

### 6.1 Flashing & BLE OTA
1. **First-time flashing**: Flash `build/linux_build_merged.hexf` directly with `PhyPlusKit` to program both the OTA bootloader and the application in one step.
2. **BLE OTA upgrade**: Connect to `AI-Linux-PB03` with the PhyPlus OTA mobile tool, trigger OTA (or write `0x0F` to `0xFFF1`), wait for `PPlusOTA` advertising, and send `build/linux_build.hex16`.

### 6.2 Notes
- **Keep `P20` low at power-on**: `main.c` enters RF DTM direct test mode if `P20 == 1` on boot.
- **2-second watchdog**: `WDG_2S` is enabled by default; avoid blocking loops in application tasks.
- **Harmless `wchar_t` linker warning**: Linking `rf.lib(lib_efuse3.o)` prints one `2-byte wchar_t vs 4-byte wchar_t` warning; neither the SDK nor this demo uses `wchar_t`, so it is safe to ignore.
- **Why `pack_phyplus_ota.py` post-processes `.hex`**: GNU `objcopy` omits repeated `:020000041FFFDC` records, which causes PhyPlusKit to merge `0x1FFF0000..0x1FFFCF80` and clobber ROM RAM and the bootloader's `OTA_SECTOR`; `fixhex` plus built-in overlap assertions prevent this at build time.
- **`.gitignore` exception**: The root `.gitignore` ignores `*.hex`, while `linux_build/.gitignore` explicitly allows `!bootloader/*.hex`; keep this exception intact.
