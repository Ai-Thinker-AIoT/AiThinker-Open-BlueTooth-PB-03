<div align="center">

# PHY62xx BLE Multi-Connection (Dual Role) Example — multiconn

</div>

[![中文](https://img.shields.io/badge/中文-README-blue)](README.zh-CN.md)

| Item | Description |
|------|-------------|
| SDK | PHY62XX_SDK_3.1.5 (PHY6222 / PHY6252, PB-03 module) |
| Example directory | `example/ai-thinker-demo/multiconn` |
| Project file | `multiconn/multiconn.uvprojx` (Keil MDK5 / ARMCC V5.06)<br>`multiconn/Makefile` (Linux GCC) |
| Build support | Keil MDK5 + Linux GCC (`arm-none-eabi-gcc`) |

---

## 1. Overview

A single PHY62xx acts as both a BLE **peripheral (slave)** and a **central (master)** at the same time:

- **Peripheral side**: connectable advertising; registers GAP / GATT / MultiProfile / BLE-UART services;
- **Central side**: scans and connects to the slaves in the configured address list, then automatically performs MTU exchange (247 in this project), DLE, service discovery (SDP) and writes the CCCD to enable notifications;
- **Multi-role task scheduling** (`multi_schedule`): one scheduler drives the advertising / scanning / connection nodes; tick **20 ms**, connection timeout **10 s** (`MULTI_SCH_DELAY`, `CONNECT_MAX_TIME` in `multi_schedule.h`);
- **LE 2M PHY**: `user_ble_phy.c` enables the controller's 2M feature at startup and, after the peripheral link is established, actively sends `HCI_LE_Set_PHY` (the peer must support and accept it, otherwise 1M is kept).

Default capacities (`components/profiles/multiRole/multi.h` plus project defines, with `SBCMC_ENABLE` undefined):

| Macro | Value | Description |
|-------|-------|-------------|
| `MAX_CONNECTION_NUM` | 2 | Total connections |
| `MAX_CONNECTION_SLAVE_NUM` | 1 | Concurrent peripheral (advertising) links |
| `MAX_CONNECTION_MASTER_NUM` | 1 | Concurrent central (scan/connect) links |
| `MAX_NUM_LL_CONN` | 2 | Set by project defines |
| `MTU_SIZE` | 247 | Set by project defines |

All new user code lives under `source/user_define`, organised for **low coupling and high cohesion**, and **does not modify SDK sources under `components/`**:

- **AT command framework**: AT UART query / control / firmware upgrade;
- **Application event layer**: BLE connect / disconnect events are reported through a publish-subscribe layer;
- **BLE transparent UART service**: an HM-10-like BLE-UART;
- **Transparent mode** (`AT+RAW`): downlink data goes through a **UART TX DMA ring buffer**, reducing CPU/ISR load;
- **UART Xmodem firmware upgrade**: user code only bridges to the SDK's `xmodem_service`;
- **LE 2M PHY request** (`user_ble_phy.c`);
- **Field debug probe** (`log/dbg_probe.c`): disabled by default (`DBG_PROBE_ENABLE 0`), so nothing needs to be removed for production.

---

## 2. Hardware and Pins

At least **two PHY62xx** devices (e.g. PB-03 / PHY6222 modules) are required to demonstrate central-peripheral interconnect.

Pins and baud rates are defined in `source/user_define/user_serial.h`:

| Function | Pins | Description |
|----------|------|-------------|
| AT UART (UART1) | P9 = TX, P10 = RX | **@ 1000000 8N1** (control and data port) |
| LOG UART (UART0) | P32 = TX, P33 = RX | @ 1000000 (log output; only bonded on QFN32 packages) |
| SWD download/debug | P02 / P03 | |
| RF direct-test entry | P20 high at power-up | enters `rf_phy_direct_test()` |

> **Notes**
>
> - The AT UART must be **cross-connected** to the host (TX↔RX, common ground), at **1000000** baud.
> - If you change `USER_AT_UART_BAUD`, update both the host tool and `ota.py --at-baud`, otherwise you get garbage or a failed upgrade handshake.
> - The **data-phase** baud rate of the Xmodem upgrade is controlled separately by `USER_XMODEM_DATA_BAUD`, default **500000** (see section 8).
> - The LOG UART runs at 1 Mbps; if P32/P33 are not available on your board, simply ignore the log output.

---

## 3. Peripheral GATT Services (offered while advertising)

- GATT device name: `Simple BLE MultiRole`
- Scan response name: `Multi-Role<idx>` (`<idx>` is the advertising node index, 0–9)

Services actually registered (`SimpleBLEPeripheral_Init` equivalent flow in `multi_role.c`):

| # | Service | UUID / Definition | Characteristics |
|---|---------|-------------------|-----------------|
| 1 | Generic Access | GAP (`GGS_AddService`) | Device Name / Appearance, etc. |
| 2 | Generic Attribute | GATT (`GATTServApp_AddService`) | Service Changed |
| 3 | MultiProfile | `components/profiles/multiRole/multiRoleProfile.c` | Char1: `6E400002-B5A3-F393-E0A9-E50E24DC4179`, **Write**<br>Char2: `6E400003-B5A3-F393-E0A9-E50E24DC4179`, **Read + Notify** |
| 4 | BLE UART Vendor Service | `55535343-FE7D-4AE5-8FA9-9FAFD205E455` | Char1 `49535343-8841-43F4-A8D4-ECBE34729BB3`: Write + WriteWithoutResp (RX)<br>Char2 `49535343-1E4D-4BD9-BA61-23C647249616`: Read + Notify (TX) |

> **Notes**
>
> - This example **does not register the Device Information Service**, nor an OTA App service (`PHY_OTA_ENABLE` is not defined in the project, so `ota_app_AddService()` is compiled out).
> - The MultiProfile service UUID is written **big-endian** in `multiRoleProfile.c`
>   (the array is `6E 40 00 01 B5 A3 F3 93 E0 A9 E5 0E 24 DC 41 79`), while the SDK's 128-bit UUID
>   convention is **little-endian storage** (Char1/Char2 in the same file are little-endian). Parsed as little-endian,
>   the service UUID shows as `7941DC24-0EE5-A9E0-93F3-A3B50100406E`. When connecting/filtering, rely on the actual scan result from the phone.
> - Writes to Char1 of service 3 invoke `multiRole_ProfileCBs`; Char2 is used for notifications.
> - Max ATT MTU is **247** (project define `MTU_SIZE=247`).

---

## 4. Central Connection Behaviour

After power-up the central scans periodically. **Only** when a device's MAC matches the configured address list and no link exists yet is that address added to the pending list; the scheduler then initiates the connection. Once connected it automatically performs:

> MTU exchange → DLE → service discovery (SDP) → write CCCD on characteristics with the Notify property

- **Target slave MAC list**: `multiRoleAPP_ScIn_Init()` in `multi_role.c`; `addr[]` is stored **LSB-first**. By default `addr[0] = 0x66 + i`; with i=0 this corresponds to MAC `66:66:89:56:45:66`. Change it to the actual address of the peer module.
- For demonstrations, set the peripheral to a public address and make sure that address is in the central's list.
- Connect / disconnect / connection-failure are all handled with timeouts and automatic rescanning; see `multi_schedule.c`.
- Advertising, scanning and connection parameters are configured via `GAPMultiRole_SetParameter` / `GAP_SetParamValue`; the defaults are at the top of `multi_role.c`.

---

## 5. AT Commands (AT UART, CRLF-terminated, command names are case-insensitive)

**Common responses**

- Success → `\r\nOK\r\n`
- Failure → `\r\nERROR\r\n` (command handler returned non-zero)
- Intermediate → `\r\n<content>\r\n`

**Command table** (`g_user_at_cmd_table[]` in `source/user_define/user_at_cmd.c`, 9 commands)

| Command | Description |
|---------|-------------|
| `AT+HELP` | List all available commands and their descriptions |
| `AT+VERSION` | Returns `+VERSION:PB-03-SDK-V3.1.5,AT-v1.0` |
| `AT+ECHO[=on\|off]` | **Demo stub**: query returns `+ECHO:on`, set returns `+ECHO:ok`; it does not actually toggle echo |
| `AT+SET=<key>,<value>` | **Demo command**: validates the parameters and echoes `+SET:<key>=<value>`; not persisted; returns defaults when no arguments are given |
| `AT+RAW` | Enter transparent mode (see below) |
| `AT+FLASHTEST` | Reads the Flash JEDEC ID → `+FLASHTEST:256K` / `512K` / `UNKNOWN` |
| `AT+STAT` | Query transparent-mode downlink counters: `+STAT:RX=<n>,UART=<n>,DROP=<n>,DCNT=<n>,DRX=<n>,RFULL=<n>`; `AT+STAT=0` clears them |
| `AT+RST` | Software reset (replies `+RST:OK` first, then resets) |
| `AT+UARTOTA[=<hex-len>]` | Enter UART Xmodem firmware upgrade (used with the host tool `ota.py`) |

> `AT+STAT` fields: `RX` = bytes received in the BLE callback, `UART` = bytes written into the UART TX ring,
> `DROP` / `DCNT` = bytes / times dropped because the ring was full, `DRX` = RX count at the first drop,
> `RFULL` = DMA ring full counter. Exit transparent mode before querying.

**Adding an AT command in three steps** (see `user_at_cmd.h` and the file header of `user_at_cmd.c`)

1. Implement the handler: `int handler(uint8_t argc, uint8_t* argv[])`;
2. Add an entry to `g_user_at_cmd_table[]`;
3. Rebuild.

**Events / unsolicited reports** (sent by the module without a request)

| Report | Format | Description |
|--------|--------|-------------|
| Boot banner | `+BOOT:PB-03-SDK-V3.1.5,FIR-V1.0,reset=<n>` | `<n>` is the decimal reset reason |
| Connected | `+EVENT:BLE_CONNECTED,<handle>,<role>,<perIdx>` | |
| Disconnected | `+EVENT:BLE_DISCONNECTED,<handle>,<role>,<perIdx>,<reason>` | reason is 2 hex digits |
| Data | `+DATA,<handle>,<len>,<HEX>` | Data received by the BLE UART service from the peer |

> `<handle>` is the connection handle (4 hex digits); `<len>` is the byte count; `<HEX>` is a `2×len` hex string.

**Transparent mode (`AT+RAW`)**

- AT command parsing is suspended; BLE downlink data (the peer writing to the local BLE-UART Char1) is printed as **raw bytes** on the AT UART (no more `+DATA` hex framing);
- Downlink transmission uses a **UART TX DMA ring buffer** (`user_uart_dma.c`, 4 KB ring), so callers can reuse their buffer as soon as the send function returns;
- Exit: send `+++` on the AT UART, with 1 s of silence before and after (guard time, see `RAW_GUARD_MS`); the reply is `\r\nOK\r\n`. A peer disconnect also exits the mode automatically;
- **Currently one-way (BLE → UART)**: in transparent mode, plain bytes received on the AT UART are not forwarded to the peer; extend it yourself if bidirectional transparent transfer is needed.

---

## 6. Directory Structure

```
multiconn/
├── main.c                        # Entry: connection/LL/heap configuration, RF, clock, UART,
│                                 #   event layer/AT/BLE-UART registration, boot banner, P20 direct test
├── source/
│   ├── multi_role/               # Multi-role core (derived from the SDK multi-connection example)
│   │   ├── multi_role.c/.h       #   BLE tasks and role flow, GATT service registration, adv/scan/connect callbacks
│   │   ├── multi_schedule.c/.h   #   20 ms scheduler for advertising/scanning/connection nodes
│   │   ├── multi_timer.c/.h      #   Multi-role soft timers
│   │   └── OSAL_multi_role.c     #   OSAL task table and init (includes the user_xmodem task)
│   └── user_define/              # User-added code layer (the focus of this example)
│       ├── user_serial.c/.h      #   Centralised UART pin/baud definitions and init
│       ├── user_at.c/.h          #   AT framework: parse/dispatch/respond, no concrete commands
│       ├── user_at_cmd.c/.h      #   Concrete AT commands, +EVENT/+DATA reports, transparent mode, +STAT
│       ├── app_event.c/.h        #   Thin BLE event publish-subscribe layer (multi_role → AT decoupling)
│       ├── uart_service.c/.h     #   Peripheral BLE-UART service
│       ├── user_xmodem.c/.h      #   UART Xmodem upgrade bridge (runs xmodem_service from an OSAL task)
│       ├── user_uart_dma.c/.h    #   Transparent-mode UART TX DMA ring buffer
│       ├── user_ble_phy.c/.h     #   LE 2M PHY enable and post-connection request
│       ├── report.md             #   Peer GATT test report (reference, not code)
│       └── log/
│           ├── dbg_probe.c/.h    #   Stack watermark / OSAL heap / connection-slot probe (disabled by default)
│           └── PORTING.md        #   Probe porting notes
├── multiconn.uvprojx             # Keil project
├── Makefile                      # Linux GCC build (via tools/gcc_build/)
├── ram.ini / scatter_load.sct    # Memory layout
├── ota.py                        # Xmodem upgrade tool (pack + send)
└── ota.bin                       # Pre-packed sample OTA image (for testing `ota.py send`)
```

**Architecture (data-flow sketch)**

```
multi_role.c (BLE events) ─► app_event (publish) ─► user_at_cmd (+EVENT reports)
Peer writes BLE-UART Char1 ─► uart_service (RxCB) ─► user_at_cmd (+DATA, or raw bytes in transparent mode)
                                                       └─► user_at_uart_send ─► user_uart_dma (DMA ring)
AT+UARTOTA                 ─► user_xmodem ─► xmodem_service (write exchange area + soft reset)
```

---

## 7. Building and Flashing

1. **Keil MDK5**: Open `multiconn.uvprojx` and build directly (Device: ARMCM0, ARMCC V5.06).
   **Linux GCC**: Run `make -j` in this directory (or `make DEMO=multiconn -j` from the repository root) to generate `build/multiconn.hex` (1:1 aligned with `scatter_load.sct`, directly usable with `ota.py`).
2. The code / memory layout follows the SDK's **SLB boot scheme**: it contains a RAM-resident code section plus a Flash XIP section (see `scatter_load.sct` / `ram.ini`), and the project defines `PHY_SLB_OTA_ENABLE`. For the **first flash, follow the standard SDK flow (bootloader + App)** — see the PHY62xx download tool and the SDK flashing instructions; address / partition details are defined by the scatter file and the flashing documentation.
3. After that, firmware iterations can use the UART Xmodem upgrade in section 8; no programmer is needed.

---

## 8. UART Xmodem Firmware Upgrade (ota.py)

**How it works**

```
Host sends AT+UARTOTA over the serial port → device pauses the BLE radio (USER_XMODEM_PAUSE_RADIO=1)
→ host switches to the data baud rate → xmodem(1K) transfers the image
→ after EOT the device writes the image into the SLB exchange area and sets the "OTAF" flag
→ soft reset; the bootloader (slboot) automatically moves the image and runs the new firmware
```

`ota.py` combines packing and sending; both the AT and data baud rates are configurable on the command line.

**1) Pack only (hex → OTA bin)**

```bash
python ota.py build <app.hex> [-o output.bin]
```

- Example: `python ota.py build Objects\multiconn.hex -o Objects\multiconn_ota.bin`
- The packing algorithm matches `slboot/ooo_bin.py` (CRC16 0xA001) and splits partitions larger than 16 KB at `0x4000` to stay under the SLBoot partition limit.

**2) Send only (packed bin → device)**

```bash
python ota.py send <ota.bin> -p <COM port> [--at-baud 1000000] [--data-baud 500000] [--delay-ms 0]
```

**3) Pack and send immediately**

```bash
python ota.py flash <app.hex> -p <COM port> [-o output.bin] [--at-baud ...] [--data-baud ...] [--delay-ms ...]
```

- Example: `python ota.py flash Objects\multiconn.hex -p COM5`

**Parameters**

| Parameter | Default | Description |
|-----------|---------|-------------|
| `--at-baud` | `1000000` | Baud rate used to send `AT+UARTOTA`; must match the firmware's `USER_AT_UART_BAUD` |
| `--data-baud` | `500000` | Xmodem data-phase baud rate; must match the firmware's `USER_XMODEM_DATA_BAUD` |
| `--delay-ms` | `0` | Extra delay after each block, to avoid losing frames at long-frame + Flash-erase boundaries |

- `--data-baud 500000` = fast path, requires firmware `USER_XMODEM_PAUSE_RADIO=1` (enabled by default in this example to avoid overflowing the shallow UART1 FIFO);
- `--data-baud 115200` = fallback path (the radio does not need to be paused);
- After changing either baud-rate macro in the firmware, pass the matching command-line option; the script itself needs no edits.

**Python dependencies**: `pyserial`, `xmodem` (`pip install pyserial xmodem`); not needed when only running `build`.

---

## 9. Common Modifications

| Task | Where to change |
|------|-----------------|
| Change capacities / role counts | Define `SBCMC_ENABLE=1` in project Defines to switch to 8 central / 0 peripheral without touching `components/`; custom counts require editing `components/profiles/multiRole/multi.h` (`MAX_CONNECTION_NUM` / `MAX_CONNECTION_SLAVE_NUM`) — note this modifies upstream `components/` (flagged by `check-sdk-pristine.sh`) — and updating the project define `MAX_NUM_LL_CONN` accordingly |
| Change UART pins / baud rate | `source/user_define/user_serial.h` |
| Change device / advertising name | `multi_role.c`: `multiRoleAPP_AdvInit()` (`simpleBLEDeviceName`) and `multiRole_setup_adv_scanRspData()` (`gapMultiRole_ScanRspData[]`) |
| Change the central target address | `multi_role.c`: `multiRoleAPP_ScIn_Init()`, `addr[]` (LSB-first) |
| Change connection parameters / scanning | `DEFAULT_*` macros at the top of `multi_role.c` |
| Disable / tune 2M PHY | `source/user_define/user_ble_phy.h` (`USER_BLE_PHY_REQUEST_2M`, delay and retries) |
| Add an AT command | `source/user_define/user_at_cmd.c` (three-step method, see section 5) |
| Enable the debug probe | `source/user_define/log/dbg_probe.h` (set `DBG_PROBE_ENABLE` to 1) |
| Memory configuration | `main.c`: `g_pConnectionBuffer` / `g_largeHeap` / `g_llLinkHeap` (keep `LL_LINKBUF_CFG_NUM`, `LL_PKT_BUFSIZE` consistent with the connection count) |

---

## 10. Version History

Corresponds to the `[example] ble_multi` 3.1.5 changes in the SDK `release_note.md`, plus this example's own commit history:

- Connection creation moved into the `pfnEachScan` callback; `AT+BLECONNECT` removed in favour of automatic connection;
- Added a connection timeout mechanism; multi-role scheduler tick 500 ms → 20 ms;
- Improved central CCCD write handling (data + event processing); fixed a large-heap usage bug;
- Added UART Xmodem firmware upgrade and reworked the flow (pause radio + start in an OSAL task context);
- Added the AT command framework / event layer / BLE-UART service / transparent mode (`AT+RAW`);
- Transparent-mode downlink switched to a UART TX DMA ring buffer; added `AT+STAT` counter diagnostics;
- Added LE 2M PHY enable and the post-connection request from the peripheral;
- Added the `dbg_probe` field debug probe (disabled by default).
