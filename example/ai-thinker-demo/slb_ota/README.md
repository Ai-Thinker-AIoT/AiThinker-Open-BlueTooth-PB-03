<div align="center">

# SLB OTA Application Example — slb_ota

</div>

[![中文](https://img.shields.io/badge/中文-README-blue)](README.zh-CN.md)

| Item | Description |
|------|-------------|
| SDK | PHY62XX_SDK_3.1.5 (PHY6222 / PHY6252, PB-03 module) |
| Example directory | `example/ai-thinker-demo/slb_ota` |
| Project files | `slb_ota.uvprojx` (Keil MDK5)<br>`Makefile` (Linux GCC, recommended; legacy upstream `gcc/` kept for reference) |
| Companion example | [`../slboot`](../slboot/README.md) (SLB bootloader) |

---

## 1. Overview

Based on the SDK's official `simpleBlePeripheral`, this example demonstrates **OTA upgrade based on SLB (Smart Low-power Bootloader)**:

- The device advertises as a **peripheral** (single connection, `MAX_NUM_LL_CONN=1`);
- With `PHY_OTA_ENABLE` defined (Keil build), the **PPSP service** (UUID `0xFEB3`) is registered in GATT, so a phone-side PPSP OTA tool can deliver firmware;
- A PPSP reset callback is registered: after firmware transfer completes, the phone sends the completion verification command **`COMP_ISSU` (`0x25`)**; once the device verifies CRC16-CCITT-FALSE over the exchange area and replies `COMP_RESP` (`0x26`), it writes the `"OTAF"` flag and **automatically triggers** the registered reset callback (`ppsp_impl_reset_appCb()`), starting a **3-second** delay (`SLB_OTA_ENDED_EVT`) before calling `hal_system_soft_reset()`;
- After the reset, **slboot** checks the Flash exchange area (`0x11055000`), moves the new image into the running area and jumps to it.

Compared with the original `simpleBlePeripheral` example, AI-Thinker made the following OTA-integration changes:

| Location | Change |
|----------|--------|
| `source/simpleBLEPeripheral.c` | `SimpleBLEPeripheral_Init()` comments out `ota_app_AddService()` and adds `ppsp_serv_add_serv(PPSP_SERV_CFGS_SERV_FEB3_MASK)` + `ppsp_impl_reg_serv_appl()`; adds `ppsp_impl_reset_appCb()` (starts 3 s `SLB_OTA_ENDED_EVT`) and handles `SLB_OTA_ENDED_EVT` (`hal_system_soft_reset()`) |
| `source/simpleBLEPeripheral.h` | Defines `#define SLB_OTA_ENDED_EVT 0x0040` (shares bit `0x0040` with `SBP_ENABLE_SCAN_EVT` under `OBSERVER_CFG`) |
| `scatter_load.sct` | Places `ppsp_impl.o(+RO)` into `ER_ROM_XIP` |
| `slb_ota.uvprojx` | Target/output `slb_ota`; defines `PHY_OTA_ENABLE`; adds `components/profiles/ppsp` include path and `OTA` source group (`ppsp_impl.c`, `ppsp_serv.c`) |
| `ram.ini` / `ram_xip.ini` | Updates debug load targets to `slb_ota.axf` / `slb_ota.hexf` |

Everything else (advertising, connection parameters, SimpleProfile, etc.) keeps the original SDK defaults.

---

## 2. GATT Services

| # | Service | UUID | Description |
|---|---------|------|-------------|
| 1 | Generic Access | GAP (`GGS_AddService`) | Device name / Appearance |
| 2 | Generic Attribute | GATT (`GATTServApp_AddService`) | Service Changed |
| 3 | **PPSP** | `0xFEB3` | Characteristics `0xFED4`–`0xFED8`, OTA data channel |
| 4 | SimpleProfile | `0xFFF0` | Characteristics **`0xFFF4`–`0xFFF7`** (`CHAR4` power, `CHAR5` reset/control, `CHAR6` notify, `CHAR7` `WT_NO_RSP`); `CHAR1`–`CHAR3` (`0xFFF1`–`0xFFF3`) are disabled by `#if 0` |

> - `DevInfo_AddService()` is commented out: the Device Information Service is **not** registered.
> - `components/profiles/ota_app/ota_app_service.c` is still compiled, but `ota_app_AddService()` is never called.
> - Max ATT MTU is **247** (project define `MTU_SIZE=247`).

---

## 3. Device Name, Advertising, and Hardware

- **Device-name template**: `BUMBLE- -XXXXXXXX`, where `XXXXXXXX` is filled at `GAPROLE_STARTED` from the last 4 bytes of the local MAC address (initialised in `simpleBLEPeripheral.c` as `"BUMBLE- -FFFFFF "`, overwritten from index 9, 8 bytes);
- **Advertising packet (`advertData`)**: uses the vendor Apple iBeacon payload; the device name is carried in `scanRspData`;
- **Advertising interval**: `advInt = 800` (625 µs units, **500 ms**); enabled by `SBP_RESET_ADV_EVT` after `GAPROLE_STARTED`;
- **Low power**: `CFG_SLEEP_MODE=PWR_MODE_SLEEP` (both Keil and root `Makefile` default to `SLEEP=1`; override via `make SLEEP=0` if needed);
- **Hardware / UART / Watchdog / DTM**:
  - Debug log UART: **UART0 (`P09` = TX, `P10` = RX, `115200 8N1`)**, `DEBUG_INFO=1`;
  - Watchdog: `watchdog_config(WDG_2S)` (2-second watchdog enabled in `main.c`);
  - **RF Direct Test Mode (DTM)**: `main.c` checks `if (hal_gpio_read(P20) == 1)` at boot and enters `rf_phy_direct_test()` — keep **`P20` low/floating** on power-up for normal BLE + OTA operation.

---

## 4. Memory and Flash Layout

### 4.1 Keil Memory Layout (`scatter_load.sct`)

Addresses follow `scatter_load.sct` (fixed SLB layout — **do not change casually**):

| Region | Medium | Start | Size | Description |
|--------|--------|-------|------|-------------|
| `JUMP_TABLE` | SRAM | `0x1FFF0000` | `0x400` | Jump table |
| `GOLBAL_CONFIG` | SRAM | `0x1FFF0400` | `0x400` | Global configuration (original vendor spelling in `.sct`) |
| `ER_IROM1` (App) | SRAM | `0x1FFF1838` | `0x0E7C8` | Application body |
| `ER_IROM2` | SRAM | `0x1FFFC000` | `0x4000` | RF DTM / direct-test code (`rf_phy_dtm*`, `rf_phy_direct_*`; top 16 KB of `LR_IROM1`) |
| `ER_ROM_XIP` | Flash XIP | `0x11020000` | `0x20000` | XIP code section (`128 KB`, includes `ppsp_impl.o`) |

### 4.2 512 KB Single-Bank SLB Flash Layout

| Flash Address Range | Size | Region | Description |
|---------------------|------|--------|-------------|
| `0x11002000`–`0x11002FFF` | `4 KB` | `OTAF_1st_BOOTINFO_ADDR` | 1st boot info |
| `0x11003000`–`0x11003FFF` | `4 KB` | `OTAF_2nd_BOOTINFO_ADDR` | 2nd boot info / partition table (`0x11003FF0` FastBoot magic) |
| `0x11011000`–`0x1101FFFF` | `60 KB` | `OTAF_APP_BANK_0_ADDR` | Stored SRAM application partitions |
| `0x11020000`–`0x1103FFFF` | `128 KB` | Application XIP | Application XIP code (`ER_ROM_XIP`, aligned across Keil & Linux GCC) |
| `0x11055000`–`0x1107FFFF` | `172 KB` (`0x2B000`) | `SLB_EXCH_AREA_BASE` | PPSP OTA Flash exchange area (`PPSP_IMPL_CFGS_PROG_ADDR_BGNS`) |

### 4.3 Linux GCC Memory Layout

The recommended `Makefile` in this directory uses `tools/gcc_build/linker/phy6222_app.ld.S`, reproducing `scatter_load.sct` 1:1 (including `0x1FFF1838` vector table, `ER_IROM2` at `0x1FFFC000`, and 128 KB `ER_ROM_XIP` at `0x11020000`). The legacy upstream `gcc/sbp.ld` (kept only for reference) used a different 180 KB Flash / `0x1FFF1880` SRAM map.

> Before upgrading, make sure the target chip capacity, the application start address and the [`../slboot`](../slboot/README.md)
> layout all match. If any one of the three does not match, `slboot`'s move or jump will fail.

---

## 5. Building

### Keil MDK5

Open `slb_ota.uvprojx`; the build outputs:

- `Objects/slb_ota.axf`
- `Objects/slb_ota.hex` (project option `CreateHexFile=1`)
- `bin/slb_ota.hex` (generated by `fromelf --i32combined`; note that `fromelf.exe` does **not** create a missing `bin/` directory automatically — create `bin/` manually after a fresh clone if it does not exist)
- `slb_ota.asm` (disassembly generated by `fromelf` in the project directory)

### Linux GCC (`arm-none-eabi-gcc`)

Built on the shared `tools/gcc_build/` framework (1:1 aligned with `slb_ota.uvprojx` and `scatter_load.sct`, with `PHY_OTA_ENABLE` and `CFG_SLEEP_MODE=PWR_MODE_SLEEP` enabled by default):

```bash
cd example/ai-thinker-demo/slb_ota
make -j                   # or from repo root: make DEMO=slb_ota -j
```

Outputs (under `build/`, ignored by `.gitignore`):

- `build/slb_ota.elf`, `build/slb_ota.map`
- `build/slb_ota.hex` (Keil-compatible multi-segment Intel HEX; `PACK_PHY_OTA := 0` is set in `Makefile` so it does not mistakenly bundle vendor `PB-03_v315_otaboot.hex`)

> On Linux you can auto-merge `slboot` and flash in one command via `make flash PORT=/dev/ttyUSB0` (or from repo root: `make flash DEMO=slb_ota PORT=/dev/ttyUSB0`). Legacy upstream `gcc/Makefile` is kept for reference only; prefer the `Makefile` in this directory.

---

## 6. Flashing and Upgrade Flow

1. **First flash**: flash [`../slboot`](../slboot/README.md) first, then this application (with the PHY62xx download tool, following the SLB partitions).
2. **Subsequent upgrades**:
   ```
   Phone PPSP OTA tool ─► connect to the device ─► deliver the image into exchange area (0x11055000)
   → phone sends COMP_ISSU (0x25) → device verifies full-image CRC16 & replies COMP_RESP (0x26)
   → writes "OTAF" flag & auto-triggers reset callback → soft-resets after 3 s
   → slboot detects the "OTAF" flag → moves the image → jumps to the new firmware
   ```
3. You can also use the packing method from [`../multiconn/ota.py`](../multiconn/ota.py) (CRC16 + split at `0x4000`) to generate OTA images.

---

## 7. Directory Structure

```
slb_ota/
├── main.c                     # Application entry (UART0 @ 115200, WDG_2S, P20 DTM check)
├── source/
│   ├── simpleBLEPeripheral.c/.h   # Main application logic (includes the PPSP OTA integration changes)
│   ├── SimpleBLEPeripheral_Main.c # Task initialisation
│   ├── halPeripheral.c/.h         # Legacy upstream file (not built by Keil/GCC; HalPeripheral_Init unused)
│   ├── sbpProfile_ota.c/.h        # SimpleProfile (0xFFF0, active CHAR4–CHAR7)
│   └── OSAL_SimpleBLEPeripheral.c # OSAL task table
├── slb_ota.uvprojx            # Keil project
├── Makefile                   # Linux GCC build (recommended, via tools/gcc_build/)
├── gcc/                       # Legacy upstream GCC scripts (kept for reference)
├── scatter_load.sct           # Memory layout
├── ram.ini / ram_xip.ini      # Debug initialisation scripts
├── readme.txt                 # Empty upstream placeholder file (kept as-is)
└── RTE/Device/ARMCM0/         # Startup files
```

---

## 8. Notes

- The OTA protocol in this example is implemented by the SDK's **PPSP service**; the phone side must use a PPSP-capable upgrade tool — an ordinary BLE serial terminal cannot complete the upgrade.
- If you change `scatter_load.sct`, the application start address or the partition sizes, you must update [`../slboot`](../slboot/README.md) accordingly, otherwise the jump / move will fail.
- Keep `P20` low/floating on power-up; pulling `P20` high enters `rf_phy_direct_test()` (DTM mode) instead of running BLE/OTA.
- If you only need a UART serial-port upgrade, see the `AT+UARTOTA` + `ota.py` approach in [`../multiconn`](../multiconn/README.md).
