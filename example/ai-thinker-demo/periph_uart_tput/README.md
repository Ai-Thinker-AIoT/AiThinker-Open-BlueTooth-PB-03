# periph_uart_tput — Single-role bidirectional BLE-UART bridge / throughput test

> [中文](README.zh-CN.md) | English

Derived from `example/ble_peripheral/simpleBlePeripheral`: single peripheral,
single connection. It keeps the vendor 2M PHY / DLE / notification throughput
skeleton and ports multiconn's **AT framework + UART TX DMA + BLE UART Vendor
Service (bidirectional bridge)**.

Differences from `example/ai-thinker-demo/multiconn`:

- Peripheral role only; no Central / scanning / connection scheduling;
- No FS, PPSP, OTA (`AT+UARTOTA`) or DevInfo;
- Adds the missing **UART → BLE** direction, so the bridge is bidirectional;
- Keil measurements: Flash image 71,560 B (69.88 KB), RW+ZI 28,088 B (27.43 KB),
  SRAM runtime 46.8 KB (about 4.3 KB left before `ER_IROM2`).

## 1. Project and build

- Project: `periph_uart_tput.uvprojx` (Keil MDK5 / ARMCC V5.06) or `Makefile` (Linux GCC: `make -j` → `build/periph_uart_tput.hex`, or from repo root `make DEMO=periph_uart_tput -j`)
- Key defines: `MAX_NUM_LL_CONN=1`, `MTU_SIZE=247`, `HOST_CONFIG=4`,
  `CFG_SLEEP_MODE=PWR_MODE_NO_SLEEP`, `DEF_GAPBOND_MGR_ENABLE=0`, `USE_FS=0`
- All new sources live in `source/user_define/`; no SDK source under
  `components/` was modified.

Startup:

```
main()
 ├─ user_log_uart_init()        UART0 -> P32/P33 @1M (LOG)
 ├─ user_at_init()              UART1 -> P9/P10 @1M + DMA TX engine
 ├─ app_event_init()            application event layer
 ├─ user_at_event_init()        +EVENT reporting
 └─ app_main() -> OSAL
      └─ SimpleBLEPeripheral_Init()
           ├─ UartService_AddService()
           ├─ user_at_ble_uart_init()   BLE UART RX callback + TIM5 guard
           ├─ user_at_bind_task()       AT parsing moved to task context
           ├─ uart_bridge_init()        UART -> BLE bridge
           └─ user_ble_phy_init()       DLE 251 + LE 2M
```

## 1.1 Resource usage (Keil MDK5 / ARMCC, -O3 measured)

| Item | Value |
|---|---|
| Code / RO-data | 66,972 / 2,604 B |
| Total RO | 69,576 B (67.95 KB) |
| Total RW (RW-data + ZI-data) | 28,088 B (27.43 KB) |
| Flash image (Total ROM) | **71,560 B (69.88 KB)** |
| SRAM `ER_IROM1` | **46,800 B**; 4,344 B left to `ER_IROM2` (0x1fffe000) |
| XIP `ER_ROM_XIP` | 44,996 B / 131,072 B |

> The vendor scatter places the RF DTM/direct-test code at 0x1fffc000 (16 KB).
> This demo's SRAM growth would overlap it, so it was moved to **0x1fffe000
> (4 KB)**; RF DTM actually uses about 0xEC0. The change is only in
> `scatter_load.sct` and does not touch the SDK.

## 2. Pins

| Function | Pins | Parameters |
|---|---|---|
| AT / bridge UART1 | P9=TX, P10=RX | 1000000 8N1 |
| LOG UART0 | P32=TX, P33=RX (QFN32 only) | 1000000 |
| SWD | P02 / P03 | — |
| RF direct-test entry | P20 high at boot | `rf_phy_direct_test()` |

> 1 Mbaud is the selected rate for the current hardware/clock scheme (48 MHz:
> pclk/16 = 3 MHz, integer divider). The AT UART is also the bridge data port.

## 3. GATT services

| Service | UUID | Characteristics |
|---|---|---|
| AI-Thinker BLE UART | `55535343-FE7D-4AE5-8FA9-9FAFD205E455` | Char1 `49535343-8841-43F4-A8D4-ECBE34729BB3`: Write / WriteWithoutResp (phone→device)<br>Char2 `49535343-1E4D-4BD9-BA61-23C647249616`: Read / Notify (device→phone) |
| SimpleProfile | `0xFFF0` | Keeps the vendor Char6 (0xFFF6 Notify) / Char7 (0xFFF7 control) for vendor throughput/latency tests |

Write CCCD `01 00` to Char2 on the phone to enable notifications before use.

## 4. AT commands (UART1, CR/LF terminated)

| Command | Description |
|---|---|
| `AT` | Handshake, returns OK |
| `AT+HELP` | List commands |
| `AT+VERSION` | Version |
| `AT+RAW` | Enter **bidirectional** bridge mode (`+++` or disconnect to exit) |
| `AT+STAT` | Statistics: `RX/UART/DROP/DCNT/DRX/RFULL/UL/ULDROP/RETRY/RINGDROP/ATDROP/CONN` |
| `AT+STAT=0` | Clear statistics |
| `AT+PHY` | Query the PHY **actually in use**: `+PHY:CUR:2M,TX=2,RX=2,FMT=2` |
| `AT+PHY=1\|2\|4\|5` | Request 1M / 2M / Coded S=8 (125K) / Coded S=2 (500K) PHY |
| `AT+DLEN=<27..251>` | Request DLE (251 recommended); MaxTxTime follows the PHY in use |
| `AT+CONNINT=<units>` | Request connection interval, 1.25 ms units (6=7.5 ms, 12=15 ms) |
| `AT+RST` | Soft reset |

In bridge mode:

- UART → BLE: every serial byte enters a 4 KB ring and is sent to Char2 by
  `UartService_SendNotify()` in task context; on `blePending` the data is kept
  and retried after 5 ms.
- BLE → UART: the Char1 write callback sends data directly to the UART TX DMA
  ring (4 KB); in AT mode it is reported as `+DATA,<handle>,<len>,<hex>`, in RAW
  mode it is output as-is.
- `+++` still has a 1 s guard before and after.

## 5. Throughput configuration

| Item | Value |
|---|---|
| Packets per event TX / RX | 5 / 5 |
| `LL_LINKBUF_CFG_NUM` | 8 (= (5+5-2)×1) |
| LL packet version | BLE 5.1 (251-byte LL payload, MTU 247 → 244-byte notifications) |
| Automatic tuning | 300 ms after connect request DLE 251; 50 ms later request 2M PHY |
| RF FIFO | `LL_HW_FIFO_TX_2K_RX_2K` (each direction 5×262 B ≈ 1.3 KB) |
| System clock | 48 MHz, `PWR_MODE_NO_SLEEP` (during test) |
| OSAL heap | 4 KB + 512 (5 queued 244 B notifications + GATT messages) |

Expected (244 B/packet, theoretical):

| PHY | Packets/event | Interval | Throughput |
|---|---|---|---|
| 1M | 5 | 15 ms | ≈81 kB/s (UART 1 Mbaud zero-loss baseline) |
| 2M | 5 | 10 ms | ≈122 kB/s |
| 2M | 5 | 7.5 ms | ≈163 kB/s |
| 2M | 6 | 7.5 ms | ≈195 kB/s (borderline) |

> The AT UART is only 1 Mbaud (≈100 kB/s theoretical ceiling), so the BLE↔UART
> bridge is limited to about 81~100 kB/s by the UART. To measure the 2M PHY air
> ceiling, test on the BLE side directly (SimpleProfile notification test or a
> second PB-03 as Central), without the serial port.

### 5.1 LE Coded PHY (125K / 500K)

- `AT+PHY=4` (S=8, 125 kbps), `AT+PHY=5` (S=2, 500 kbps); the build switch
  `USER_BLE_PHY_ENABLE_CODED` is on by default (see `user_ble_phy.h`).
- `AT+PHY` without parameters reports the PHY **actually in use**:
  `+PHY:CUR:<mode>,TX=<1|2|4>,RX=<1|2|4>,FMT=<1|2|3|4>`.
  TX/RX use the BLE PHY encoding (1=1M, 2=2M, 4=Coded); FMT is the controller
  RF packet format (1=1M, 2=2M, 3=500K, 4=125K).  It reads the controller's
  connection state, not the last request, so a rejected switch leaves the old
  values — which is exactly how you confirm what the peer accepted.
- **The peer must support and accept Coded PHY**: most phone stacks do not.
  Use two PB-03 boards, or a long-range central/sniffer, to verify.
- After switching to Coded, send `AT+DLEN=251` again: MaxTxTime is recomputed
  from the PHY in use (1M=2120, 2M=1060, 500K=4240, 125K=16960 us) and echoed
  as `+DLEN:REQ,LEN=251,TIME=<us>`.  `+DLEN:ERR:busy` means the controller
  rejected that time (this SDK declares 2120 us as its supported maximum), so
  only shorter payloads are possible on Coded.
- A 251-byte DLE packet takes about 16.7 ms on air at S=8, which does not fit a
  15 ms interval: start from `AT+CONNINT=24` (30 ms), one packet per event; the
  `5/5 + ExtendTRX` setup does not apply.
- Effective throughput is about **8~14 kB/s** (set by the PHY rate), roughly an
  order of magnitude below 1M.
- At Coded PHY the UART→BLE direction fills the 4 KB ring quickly (`RINGDROP`
  rises); measure throughput in the BLE→UART direction.
- The automatic tuning still requests 2M right after connecting; set
  `USER_BLE_PHY_REQUEST_2M` to 0 to avoid that switch, then send `AT+PHY=4`.

## 6. Test steps

1. Flash the firmware, open the AT UART at 1 Mbaud, send `AT`; expect `OK`.
2. Connect the phone, find the `55535343-…` service, enable Char2 notifications.
3. Send `AT+PHY=2`, `AT+DLEN=251`, `AT+CONNINT=6` (or 12).
   **For zero-loss bridging use 1M PHY + 15 ms** (`AT+PHY=1` + `AT+CONNINT=12`,
   about 81 kB/s). At 7.5 ms + 2M the air rate can reach 120~160 kB/s, above the
   1 Mbaud UART drain capacity; `RFULL/DROP` will keep growing — that is the UART
   bottleneck, not BLE packet loss.
4. Send `AT+RAW` to enter bridge mode; type on the serial port → the phone should
   receive notifications; write Char1 on the phone → the serial port should
   receive data.
5. Send `+++` (1 s silence before and after) to exit; use `AT+STAT` to inspect
   byte counts and loss counters.
6. Per-direction stress tests:
   - **Phone → device (Char1 Write Without Response)**: watch
     `DROP/DCNT/RFULL`; `DROP = RX - UART`; `RFULL = DCNT` means all loss is from
     the UART TX DMA ring being full.
   - **Serial → phone**: watch `UL/ULDROP/RETRY/RINGDROP`; `ULDROP` growing while
     `UL=0` usually means the phone did not enable Char2 CCCD.
   - Clear with `AT+STAT=0`, run a fixed 10 s, then read; throughput = bytes ÷ time.

## 7. Known constraints

- **8/8 on an encrypted link** causes an immediate 0x3D (MIC failure) disconnect.
  This demo is plaintext (`DEF_GAPBOND_MGR_ENABLE=0`), but
  `LL_HW_FIFO_TX_2K_RX_2K` has only 2 KB per direction, so 8 × 262 B = 2,096 B
  does not fit; the practical maximum is 7/7. 5/5 is the validated stable profile.
- UART1 RX FIFO is only 16 bytes; at 1 Mbaud there is only about 160 µs of
  margin. A BLE interrupt can overflow it. The current design uses a 4 KB
  software ring and task-context processing; if `RINGDROP` grows in practice,
  lower the AT baud rate or add hardware flow control.
- With both UART1 directions at full rate, 1 Mbaud is the bottleneck; this is a
  hardware/host limit, not a BLE limit.
- `AT+STAT` `RX` is BLE→UART; `UL` is UART→BLE.
- `DROP` and `DCNT/RFULL`: loss rejects a whole notification, about 244 B per
  event; `DROP / DCNT ≈ 244` means the UART TX DMA ring is full, not an
  ATT/BLE-layer loss.
- The 4 KB TX ring only absorbs bursts; sustained overload must drop. For zero
  loss, keep the BLE input below the UART drain capacity (1M/15ms/5 packets
  ≈ 81 kB/s), or add application-level BLE flow control (credit/stop notify).
