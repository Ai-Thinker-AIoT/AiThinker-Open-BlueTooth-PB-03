<div align="center">

# Low-Power Advertising Demo — low_power_adv

</div>

[![中文](https://img.shields.io/badge/中文-README-blue)](README.zh-CN.md)

| Item | Description |
|------|-------------|
| SDK | PHY62XX_SDK_3.1.5 (PHY6222 / PHY6252, PB-03 module) |
| Directory | `example/ai-thinker-demo/low_power_adv` |
| Project | `low_power_adv/low_power_adv.uvprojx` (Keil MDK5)<br>`low_power_adv/Makefile` (Linux GCC) |
| Base example | `example/ble_peripheral/simpleBlePeripheral` |
| Build | Keil MDK5 + Linux GCC (`arm-none-eabi-gcc`, OTA verified on PB-03) |

---

## 1. Overview

This demo is based on the SDK's `simpleBlePeripheral` example and keeps only the
**low-power advertising** functionality:

- The device advertises as a connectable peripheral
  (`LL_ADV_CONNECTABLE_UNDIRECTED_EVT`) with the original interval of
  `800 × 625µs = 500ms`;
- The Link Layer sleeps between advertising/connection events
  (`CFG_SLEEP_MODE=PWR_MODE_SLEEP`);
- The low-power switch is controlled over BLE by writing SimpleProfile CHAR5:
  - `07 00` → `hal_pwrmgr_lock(MOD_USR1)`, sleep blocked (higher current);
  - `07 01` → `hal_pwrmgr_unlock(MOD_USR1)`, sleep allowed (lower current);
- The **AI-Thinker Device Information Service** is registered (model/revisions);
- The **PhyPlus OTA Service** (`0x5833FF01`) is registered;
- The AI-Thinker BLE UART transparent service is **not** included.

---

## 2. Hardware and Pins

| Function | Pin | Notes |
|----------|-----|-------|
| LOG UART | P9 = TX, P10 = RX | `1000000 8N1` (1M), logs and debug output |
| SWD | P02 / P03 | Flash and debug |
| Power | 3.3V | Use a stable supply or a current meter in series with VCC |

> The key driver is not used. `components/driver/key/key.c` is still compiled,
> but `key_init()` is never called, so `MOD_USR1` is free for the low-power
> switch. If you add a key later, do not call `key_init()` directly — it also
> uses `MOD_USR1`.

---

## 3. GATT Services

| # | Service | UUID | Notes |
|---|---------|------|-------|
| 1 | Generic Access | `0x1800` | Device name `AI-Thinker-LP` |
| 2 | Generic Attribute | `0x1801` | Service Changed |
| 3 | Device Information | `0x180A` | See below |
| 4 | PhyPlus OTA | `0x5833FF01` | Char1 `0x5833FF02` Write (command), Char2 `0x5833FF03` Notify (response) |
| 5 | SimpleProfile | `0xFFF0` | CHAR5 `0xFFF5` Read/Write/WriteNoRsp, low-power control channel |

### Device Information values

| Field | Value |
|-------|-------|
| Manufacturer Name | `AI-Thinker` |
| Model Number | `PB-03F` |
| Serial Number | Module MAC (12 hex chars, filled at runtime) |
| Firmware Revision | `FIR-V1.0` |
| Hardware Revision | `V1.0` |
| Software Revision | `SDK-V3.1.5` |
| System ID | Derived from the module MAC |
| PnP ID / 11073 | SDK defaults |

> The SDK DevInfo strings are `static const`, so they cannot be changed at
> runtime. This demo keeps a local copy in `source/user_define/ai_devinfo.c`
> with the values above and does **not** modify `components/profiles/DevInfo/`.

### OTA service

This demo enables the **PhyPlus OTA Service** (`PHY_OTA_ENABLE`), which is a
different scheme from the SLB/PPSP flow used by `slb_ota`. The service only
provides the command/response channel; a matching OTA bootloader and Flash
layout are still required for a real upgrade. It can be ignored for a pure
low-power demo.

---

## 4. Advertising Data

### 4.1 Advertising packet (ADV_IND)

| Field | Content |
|-------|---------|
| Flags (`0x01`) | `0x06` (LE General Discoverable + BR/EDR Not Supported) |
| 16-bit Service UUID (`0x03`) | `0xFFF0` (SimpleProfile) |
| Manufacturer Specific (`0xFF`) | See below |

Manufacturer data (`0xFF`) layout:

```
[len=0x08][0xFF][company_id_lo=0xFF][company_id_hi=0xFF]
[payload_version=0x01][device_type=0x01]['L']['P'][lp_state]
```

- `company_id` is the placeholder `0xFFFF`; replace it with AI-Thinker's
  assigned SIG Company ID for production;
- `payload_version`: vendor payload version, currently `0x01`;
- `device_type`: `0x01` = low-power advertising demo;
- `'L' 'P'`: low-power signature;
- `lp_state`: `0x01` = low power ON (sleep allowed), `0x00` = OFF (sleep blocked).
  When the switch changes, this byte is updated and
  `GAPRole_SetParameter(GAPROLE_ADVERT_DATA, ...)` is called.

### 4.2 Scan response (SCAN_RSP)

| Field | Content |
|-------|---------|
| Complete Local Name (`0x09`) | `AI-Thinker-LP` |
| Slave Connection Interval Range (`0x12`) | `simpleBlePeripheral` defaults (30ms ~ 1s) |
| TX Power Level (`0x0A`) | `-2 dBm` (matches `RF_PHY_TX_POWER_N2DBM` in `main.c`) |

> If you change `g_rfPhyTxPower` in `main.c`, update `LP_ADV_TX_POWER_DBM` in
> `simpleBLEPeripheral.c` as well so the scan-response TX Power stays correct.

---

## 5. Low-Power Switch

### 5.1 How it works

The SDK power manager uses a module lock list to decide whether sleep is allowed:

| State | Call | Link Layer | Average current |
|-------|------|------------|-----------------|
| Low power ON | `hal_pwrmgr_unlock(MOD_USR1)` | Can sleep between events | Low |
| Low power OFF | `hal_pwrmgr_lock(MOD_USR1)` | Stays awake | High |

The power-on default is **low power ON**, controlled by
`LOW_POWER_DEFAULT_ON` (default `1`). The implementation lives in
`source/user_define/low_power.c`; application code only calls
`low_power_set()` / `low_power_is_enabled()`.

### 5.2 BLE control

Using nRF Connect, LightBlue, or any BLE debug tool:

1. Scan and connect to `AI-Thinker-LP`;
2. Open service `0xFFF0`, characteristic `0xFFF5` (CHAR5);
3. Write 2 bytes:

| Value | Effect |
|-------|--------|
| `07 00` | Low power OFF: `hal_pwrmgr_lock(MOD_USR1)`, stay awake |
| `07 01` | Low power ON: `hal_pwrmgr_unlock(MOD_USR1)`, sleep allowed |

The serial log prints:

```
[LP] ON, sleep allowed
or
[LP] OFF, sleep blocked
```

> Reading CHAR5 returns the last written command (default `07 01` after boot).
> The switch only affects sleep; it does not change the advertising interval or
> type. For even lower current, increase `advInt` in `simpleBLEPeripheral.c`.

### 5.3 Current measurement

1. Connect the phone and write `07 00` or `07 01`;
2. **Disconnect the phone** so the device is advertising only;
3. Measure the average VCC current with a meter/power analyzer;
4. Compare the two states;
5. Reconnect whenever you need to switch again (connection events wake the device).

### 5.4 Block sleep before using other hardware peripherals

> **Observed issue**: enabling/using other hardware peripherals (UART, SPI, I2C,
> PWM, ADC, ...) while low power is ON can prevent the device from advertising or
> accepting a BLE connection. Block sleep first.
>
> **GPIO interrupt exception**: GPIO interrupts are allowed. A GPIO ISR may call
> `hal_pwrmgr_lock(MOD_USR1)` directly to block sleep (do not log from the ISR);
> restore low power later from task context with `low_power_release_peripheral()`
> / `low_power_set(TRUE)`.

Recommended flow:

```c
bool was_on = low_power_acquire_peripheral();   /* hal_pwrmgr_lock(MOD_USR1) */
/* init / use UART, SPI, I2C, PWM, ADC ... */
low_power_release_peripheral(was_on);           /* restore the previous state */
```

- `low_power_acquire_peripheral()` blocks sleep if low power is currently ON and
  returns `TRUE`; `low_power_release_peripheral(was_on)` restores it afterwards.
- The sleep/wakeup hooks are registered in `low_power.c`
  (`low_power_sleep_handler()` / `low_power_wakeup_handler()`). Use them to
  save/restore peripheral state, but never block or enable a new peripheral
  from the sleep hook.
- `low_power_is_sleeping()` reports whether the module is inside the sleep hook
  (for diagnostics). Before touching a peripheral, check
  `low_power_is_enabled()` / call `low_power_acquire_peripheral()`;
- **GPIO interrupt exception**: GPIO interrupts are allowed. A GPIO ISR may call
  `hal_pwrmgr_lock(MOD_USR1)` directly to block sleep (do not log from the ISR);
  restore low power later from task context with `low_power_set(TRUE)` /
  `low_power_release_peripheral()`.

---

## 6. Building

### Keil MDK5

Open `low_power_adv.uvprojx`; the build produces:

- `Objects/low_power_adv.axf`
- `Objects/low_power_adv.hex` (`CreateHexFile=1`)

Key defines:

| Define | Value | Notes |
|--------|-------|-------|
| `CFG_SLEEP_MODE` | `PWR_MODE_SLEEP` | Required; otherwise the `MOD_USR1` switch has no effect |
| `PHY_OTA_ENABLE` | defined | Registers the PhyPlus OTA Service |
| `MAX_NUM_LL_CONN` | `1` | Single connection |
| `MTU_SIZE` | `247` | Maximum ATT MTU |

### Linux GCC (`arm-none-eabi-gcc`)

Built on the shared modular framework in `tools/gcc_build/` (1:1 aligned with `low_power_adv.uvprojx` and `scatter_load.sct`):

```bash
cd example/ai-thinker-demo/low_power_adv
make -j                   # or from repo root: make DEMO=low_power_adv -j
```

Build outputs (under `build/`, ignored by `.gitignore`):

- `build/low_power_adv.hex`: Keil-compatible multi-segment Intel HEX
- `build/low_power_adv.hex16`: ≤16 KB chunked PhyPlus BLE OTA upgrade package
- `build/low_power_adv_merged.hexf`: single-file PhyPlusKit image merging `PB-03_v315_otaboot.hex` + App (verified on PB-03 hardware)

---

## 7. Flashing and Verification

### 7.1 Serial log

LOG is enabled:

- UART: **UART0, P9 = TX, P10 = RX, 1000000 8N1 (1M)**;
- Project define: `DEBUG_INFO=1`;
- `main.c` calls `LOG_INIT()` (`dbg_printf_init()`) from `hal_init()`.

For viewing logs, connect only the module **P9 to the USB-TTL RX** and share GND. P10 is not used for command input in this demo, so it can be left unconnected.

Typical output after boot/connection:

```
[GAP] device name: AI-Thinker-LP, MAC: 0x...
[GAP] STARTED, low power ON
[GAP] ADVERTISING, low power ON
[GAP] connected: handle=0, interval=...
[GAP] CONNECTED, low power ON
[WRT_ATT] 07
[LP] OFF, sleep blocked
```

Notes:

- `[GAP]` lines show the BLE state (`INIT / STARTED / ADVERTISING / CONNECTED / WAITING / ERROR`) and the current low-power state;
- `[LP]` lines show the result of writing `07 00` / `07 01` to CHAR5;
- With low power ON the chip sleeps between advertising/connection events, so logs only appear when a BLE event wakes it. This is expected, not a UART failure. To keep it awake, connect and write `07 00` first;
- P10 as UART RX **cannot** wake the chip from sleep, and this demo has no UART command parser.

1. Flash `Objects/low_power_adv.hex` with the PHY62xx download tool;
2. Open the serial port (P9/P10, **1000000 8N1**) and check the boot log;
3. Scan with a phone; the device should appear as `AI-Thinker-LP`;
4. After connecting, check:
   - the Device Information values;
   - the OTA service `0x5833FF01` (ignore if not used);
   - CHAR5 in service `0xFFF0`;
5. Write `07 00`; the log shows `[LP] OFF`, and the current rises after the phone disconnects;
6. Reconnect, write `07 01`; the log shows `[LP] ON`, and the current drops after the phone disconnects;
7. Reconnect while low power is ON to confirm sleep does not break connectable advertising.

---

## 8. Differences from simpleBlePeripheral

| File | Change |
|------|--------|
| `source/simpleBLEPeripheral.c` | Device name `AI-Thinker-LP`; custom advertising data (Flags + `0xFFF0` + `0xFF` vendor data); name/TX power in scan response; calls `AiDevInfo_AddService()`; CHAR5 gains the `0x07` command; iBeacon advertising data and `updateAdvData()` removed |
| `source/user_define/low_power.c/.h` | New: `MOD_USR1` registration (with sleep/wakeup hooks), lock/unlock, status query, peripheral helpers |
| `source/user_define/ai_devinfo.c/.h` | New: local DevInfo copy with AI-Thinker model/revisions |
| `source/OSAL_SimpleBLEPeripheral.c` | Removed the unused `halPeripheral.h` include |
| `low_power_adv.uvprojx` | Output name `low_power_adv`; added `PHY_OTA_ENABLE`, user_define sources and include path |
| `scatter_load.sct` | Places `ota_app_service.o` in the XIP region |

---

## 9. Notes

1. **`CFG_SLEEP_MODE` must be `PWR_MODE_SLEEP`**. `low_power.c` emits a
   `#warning` at compile time otherwise; in that case lock/unlock has no effect.
2. **Do not call `key_init()`**. The SDK key driver also uses `MOD_USR1`, and
   its unlock-on-release would override "low power OFF". Use `MOD_USR2` or a
   local GPIO key if a key is needed.
3. **UART cannot wake the device from sleep**. While low power is ON, bytes
   arriving on the physical UART RX are lost; use BLE writes to CHAR5 instead.
   Connection events do wake the device normally.
4. **The OTA service is not SLB OTA**. This demo registers the PhyPlus OTA
   Service; a real upgrade needs the matching bootloader/partition. Do not mix
   it with the `slb_ota`/`slboot` layout.
5. **Company ID `0xFFFF` is a placeholder**; replace it with AI-Thinker's SIG
   company ID for production.
6. The switch only controls sleep; it does not change advertising interval,
   type, or TX power.
7. **Do not use other hardware peripherals while low power is ON** (GPIO
   interrupts are the exception; see 5.4). Call
   `low_power_acquire_peripheral()` to block sleep first, and
   `low_power_release_peripheral()` when done; otherwise BLE advertising or
   connection may fail.
8. `LP_ADV_TX_POWER_DBM` must match the nominal `g_rfPhyTxPower` value in `main.c`.
