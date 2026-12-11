<div align="center">

# BLE Ping — Central ↔ Peripheral Round-Trip Latency

</div>

[![中文](https://img.shields.io/badge/中文-README-blue)](README.zh-CN.md)

| Item | Description |
|------|-------------|
| SDK | PHY62XX_SDK_3.1.5 (PHY6222 / PHY6252, PB-03 module) |
| Example directory | `example/ai-thinker-demo/ble_ping` |
| Project file | `ble_ping/ble_ping.uvprojx` (Keil MDK5 / ARMCC V5.06)<br>`ble_ping/Makefile` (Linux GCC) |
| Output | `Objects/ble_ping.hex` (Keil) / `build/ble_ping.hex` (Linux GCC) — the same image goes to both boards |

---

## 1. Overview

Two PB-03 boards measure **application-level round-trip time (RTT)**, in the
spirit of `ping`:

```
Pinger (Central)                                Responder (Peripheral)
  t0 ── WriteNoRsp {magic, seq, flags, ...} ──►
                                                Notify(same bytes) from the
                                                GATT write callback
  t1 ◄──────────────────────────────────────────
  RTT = t1 - t0 (both timestamps on the pinger)
```

- The pinger reports **min / avg / max / P50 / P95 / P99 / jitter / loss**.
- The responder calls Notify immediately from its GATT write callback; the
  callback, L2CAP/GATT tasks and the central GAP callback still cross connection
  events, so the application-level RTT is larger than one or two events.
- The same firmware runs on both boards. The role is selected at run time with
  `AT+ROLE=0|1`; the boot default is Responder.
- An optional `Write Request + ATT Response` mode (`AT+PING=...,1`) is provided
  as an ATT-layer comparison.

### 1.1 Why the RTT is quantised

BLE transfers happen in **connection events**, so the RTT is dominated by the
connection interval (CI):

- the central's write goes out in the next connection event;
- the peripheral's GATT callback runs after that event, so the notification is
  normally sent in the **following** connection event;
- the **event-level** minimum is roughly [CI, 2×CI], depending on the phase of
  the write relative to the connection event;
- the **application-level measurement** (t0 to the central `dataNotify` callback)
  also crosses GATT/L2CAP/central-GAP task hops; on this dual-role stack it is
  typically **3–4×CI**, not pure air time.

Report the distribution and percentiles, not just the mean. Theoretical
event-scheduling floor for an 8-byte Notify payload:

| CI | Floor (close to CI) |
|----|---------------------|
| 7.5 ms | ≈ 7.6 ms |
| 15 ms | ≈ 15 ms |

**Measured note**: the ping is started from an OSAL timer, so the write usually
lands after a connection event and the RTT includes the wait for the next event.
With **CI = 7.5 ms (GAP 6 units), 100 pings, 8 bytes, Notify mode**, the current
firmware measured: min 25.1 ms, avg 27.3 ms, P50 25.75 ms, P95 33.75 ms,
max 48.2 ms, jitter 2.72 ms, zero loss. That is about 3–4×CI and includes the
responder's notification path and OSAL scheduling, not just BLE air time.

> Earlier builds printed the controller's raw `curParam.connInterval` (625 µs
> units) as if it were GAP units (1.25 ms), so `CUR=12` looked like 15 ms but
> was actually **7.5 ms**. The current firmware divides by 2 and also reports
> `US`, so this ambiguity is gone.

---

## 2. Build and flash

1. **Keil MDK5**: Open `ble_ping.uvprojx` and Rebuild (`Objects/ble_ping.hex`).
   **Linux GCC**: Run `make -j` in this directory (or `make DEMO=ble_ping -j` from the repository root) to generate `build/ble_ping.hex`.
2. Flash the `.hex` image to **both** PB-03 boards.
3. Both boards run the same image; no source change or separate target.

Command line (optional):

```bash
# Keil MDK5
UV4.exe -b ble_ping.uvprojx -j0 -o build.log
# Linux GCC
make -j
```

Resource usage (ARMCC V5.06, current project):

| Item | Value |
|------|-------|
| Code | 112,748 B |
| RO-data | 3,388 B |
| RW + ZI | 27,548 B |
| Flash image (Total ROM) | 116,608 B |
| `ER_IROM1` (SRAM code) | 0xE500 / 0xE7C8, 696 B free |
| `ER_ROM_XIP` | 0x14434 / 0x1C000 |

> `ping_app.o` / `ping_at.o` / `ping_link.o` are placed in `ER_ROM_XIP` because
> `ER_IROM1` is nearly full on the multiconn baseline. The raw RTT ring holds
> 128 samples (enough for the default 100-ping run); the histogram keeps
> statistics for the full run.

---

## 3. Pins

| Function | Pins | Parameters |
|----------|------|------------|
| AT command / control | P9 = TX, P10 = RX | 1000000 8N1 |
| LOG | P32 = TX, P33 = RX (QFN32) | 1000000 |
| SWD | P02 / P03 | — |

> The AT UART is the control port only; ping data travels over BLE. Do not put
> `LOG` or AT output inside the notification callback — it would pollute the
> measurement.

---

## 4. GATT service

The demo reuses the AI-Thinker BLE UART service:

| Service | UUID | Characteristics |
|---------|------|-----------------|
| AI-Thinker BLE UART | `55535343-FE7D-4AE5-8FA9-9FAFD205E455` | Char1 `49535343-8841-43F4-A8D4-ECBE34729BB3`: Write / WriteWithoutResp (central → peripheral)<br>Char2 `49535343-1E4D-4BD9-BA61-23C647249616`: Read / Notify (peripheral → central) |

After SDP the pinger writes `01 00` to Char2's CCCD, then starts pinging. On the
responder, `uartService_WriteAttrCB()` forwards the write to its RX callback and
`ping_app_on_ble_rx()` calls `UartService_SendNotify()` to echo.

---

## 5. Roles and connection

| Role | Behaviour |
|------|-----------|
| **Responder (0, default)** | Advertises with the complete local name `AI-PING`; waits for a central; echoes ping writes |
| **Pinger (1)** | Stops advertising, scans for `AI-PING`; after connect performs MTU/DLE/SDP and CCCD write; start with `AT+PING` |

- Both boards boot as Responder. Send `AT+ROLE=1` to one board to make it the Pinger.
- **The role is not persisted**: after a reset/power cycle both boards are Responder
  again, so send `AT+ROLE=1` to the Pinger once more.
- A role switch terminates any existing link and restarts the radio scheduler
  (advertising ↔ scanning).
- The Pinger keeps a single peer and stops scanning after the link is up, to
  keep radio activity (and jitter) low.
- No hard-coded MAC: the scan callback parses the advertising data and matches
  the name `AI-PING`. With several identical boards powered, it connects to the
  first one found.

---

## 6. AT commands

AT UART: 1 Mbaud, CR/LF terminated, command names are case-insensitive.

### 6.1 Role and test control

| Command | Description |
|---------|-------------|
| `AT+ROLE` | Query role: `+ROLE:0` / `+ROLE:1` |
| `AT+ROLE=0\|1` | Switch to Responder / Pinger (radio is restarted) |
| `AT+PING[=<count>[,<intv_ms>[,<len>[,<mode>]]]]` | Start a run. `count=0` means until `AT+PINGSTOP`; defaults `100,200,8,0`. Mode 0 = WriteNoRsp+Notify, mode 1 = Write Request + ATT Response |
| `AT+PINGSTOP` | Stop the current run |
| `AT+PINGSTAT` | Three lines: state / counters / RTT percentiles |
| `AT+PINGSTAT=0` | Clear statistics and samples (rejected while running) |
| `AT+PINGDUMP` | Stream raw samples as `+PINGRTT,idx,seq,us,rssi` (max 128) |
| `AT+RSSI` | RSSI of the last reply |

### 6.2 Link parameters

| Command | Description |
|---------|-------------|
| `AT+CONNINT` | Query current CI: `+CONNINT:CUR=<units>,US=<us>,LAT=<n>`; `units` is 1.25 ms, `US` is exact microseconds |
| `AT+CONNINT=<units>` | Request CI in 1.25 ms units (6 = 7.5 ms, 12 = 15 ms, 24 = 30 ms). **The Pinger must set it before connecting**: run-time updates are not reliable on the multi-role central. While connected it submits one HCI update (`+CONNINT:UPDATE,...,RC=0` only means the command was accepted); the result is not guaranteed — use `AT+ROLE=0` → `AT+ROLE=1` to reconnect. On the connected Responder it returns `central_only` |
| `AT+PHY` | Query the PHY in use: `+PHY:CUR=<1|2|4|5>,TX=,RX=,FMT=` |
| `AT+PHY=1\|2\|4\|5` | 1M / 2M / Coded S=8 (125K) / Coded S=2 (500K) |
| `AT+DLEN` | Query DLE: `+DLEN:LOCAL_TX=,LOCAL_RX=,PEER_TX=,PEER_RX=` |
| `AT+DLEN=<27..251>` | Request a data-length change |

### 6.3 Example output

```
+PING:ROLE=1,RUN=0,RDY=1,CI=6,LAT=0,PHY=1/1,FMT=1,LEN=8,MODE=0
+PING:TX=100,RX=100,LOST=0,DUP=0,ERR=0,RSSI=-52
+PING:RTT:MIN=27648,AVG=30843,MAX=43914,P50=28750,P95=36750,P99=43250,JIT=3520
```

- `CI` is in 1.25 ms units; `PHY`/`FMT` are read from the controller.
- The RTT line is in **microseconds** (the values above are the measured 7.5 ms
  CI, 137 ms-interval run); `JIT` is the mean absolute difference between
  consecutive samples.

---

## 7. Test procedure

1. Flash `Objects/ble_ping.hex` to both boards.
2. Open both AT UARTs at 1 Mbaud.
3. **Responder** (default): send `AT+ROLE`, expect `+ROLE:0`; leave it advertising.
4. **Pinger**: send `AT+ROLE=1`, expect `+ROLE:SET,1`.
5. The Pinger scans and connects automatically, then prints:
   ```
   +EVENT:BLE_CONNECTED,0000,...
   +PING:READY,H=0,C1=<handle>,C2=<handle>
   ```
6. Wait about 1.2 s (CCCD/DLE settle window), then send `AT+PING` or
   `AT+PING=100,200,8`. If sent inside the window, the response is
   `+PING:WAIT,peer_ready` and the run starts automatically when the window ends.
7. When the run completes: `+PING:DONE,TX=...,RX=...,LOST=...,DUP=...,ERR=...`.
8. Send `AT+PINGSTAT` for statistics, or `AT+PINGDUMP` for raw samples.

### 7.1 Quick regression

```
Pinger:
  AT+ROLE=1
  (wait for +PING:READY)
  AT+PING=100,200,8
  (wait for +PING:DONE)
  AT+PINGSTAT
```

### 7.2 Re-run with different link parameters

```
AT+CONNINT=12        # 15 ms; must be set before connecting
AT+ROLE=0
AT+ROLE=1            # force a reconnect with the new establish parameters
(wait for +PING:READY)
AT+CONNINT           # expect +CONNINT:CUR=12,US=15000,LAT=0
AT+PHY=2             # LE 2M
AT+DLEN=251
(wait ~1 s for the control procedures)
AT+PING=100,137,8
```

> **The CI must be set before connecting.** Run-time updates are not reliable
> on the multiconn dual-role central (`multi.c`: “for multi-role as master not
> support parameter update”). `AT+CONNINT` on a live link submits an HCI update
> and prints `+CONNINT:UPDATE,...,RC=0`, but the result is not guaranteed; use
> `AT+ROLE=0` → `AT+ROLE=1` to reconnect.
>
> This demo clears `g_ll_conn_ctx.connInterval` in
> `MultiScheduleInitating()` so `GAPMultiRole_EstablishLink()` uses the GAP
> establish parameters. Without it, the profile feeds the controller's
> internal 625 µs value into a 1.25 ms GAP parameter, which doubles the
> interval.

---

## 8. Suggested test matrix

| Variable | Values | Purpose |
|----------|--------|---------|
| CI | 7.5 / 10 / 15 / 20 / 30 / 50 ms | Dominant factor |
| Slave latency | 0 (project default) | Non-zero makes RTT jump to `(L+1)×CI` |
| PHY | 1M / 2M / Coded S2 / Coded S8 | Small effect on small packets |
| Payload | 8 / 32 / 128 / 244 B | Serialisation time |
| Mode | 0 (NoRsp+Notify) / 1 (WriteReq+ACK) | ATT-layer comparison |
| Ping interval | e.g. 137 ms (not a CI multiple) | Avoid phase bias |
| Distance | near / mid / far | Retries, loss, RTT steps |

Theoretical floor vs application-level measurement:

| Condition | Theoretical event floor | Application-level measurement (100/50 pings, zero loss) |
|-----------|--------------------------|----------------------------------------------------------|
| 7.5 ms CI, 8 B, mode 0 | ≈7.6 ms | 200 ms interval: min 25.1 / avg 27.3 / P50 25.75 / P95 33.75 / max 48.2 ms<br>137 ms interval: min 27.6 / avg 30.8 / P50 28.75 / P95 36.75 / max 43.9 ms |
| 30 ms CI, 8 B, mode 0 | ≈30 ms | 137 ms interval: min 102.6 / avg 112.5 / P50 103.75 / P95 134.25 / max 163.2 ms |
| 15 ms CI | ≈15 ms | TBD; the linear model predicts avg ≈ 58 ms |
| 7.5 ms CI + latency=4 | ≈7.5 ms | — |
| Coded S8, 244 B | — | ≥2×CI + 17 ms |

> The application-level RTT includes the responder's GATT callback → Notify
> enqueue → central GAP callback OSAL scheduling, plus the ping timer phase,
> so it is noticeably above the event floor. Use it for **relative comparisons**
> across CI/PHY/payload; absolute air latency needs a sniffer or GPIO + logic
> analyser.
>
> Fitting the 7.5 ms and 30 ms averages gives `RTT ≈ 3.6 × CI + 4 ms`, i.e. the
> application path spans about **3–4 connection events**. This is normal for a
> task-based stack; changing the ping interval (200 → 137 ms) does not
> significantly lower MIN, so the cost is in the responder echo + central
> callback task/event hops, not in the send phase.
>
> For an 8-byte payload the 1M/2M air-time difference is under 0.2 ms, so
> **2M does not meaningfully reduce ping RTT**; DLE/2M mainly improve
> throughput. On Coded S8 a 251-byte packet takes about 16.7 ms, so the CI must
> be increased.

---

## 9. Measurement notes

- **Timestamp**: `rtc_get_counter()` at 32.768 kHz (~30.5 µs/tick). The two
  endpoints have independent clocks, but the RTT is computed on the pinger only,
  so no clock synchronisation is needed.
- **Do not** use `osal_sys_tick` / `hal_systick` / `getMcuPrecisionCount()`:
  they are 625 µs granular, too coarse for 7.5 ms RTTs.
- **Do not log inside the notify callback**: at 1 Mbaud a character costs about
  10 µs, and tens of bytes visibly inflate the result. This demo only prints
  after the run.
- The project uses `PWR_MODE_NO_SLEEP` and slave latency 0. Enabling sleep or
  slave latency adds extra waiting.
- The link is **plaintext, no pairing/bonding**. The known 8/8 + encryption
  MIC-failure (0x3D) issue is avoided; the link-buffer profile stays 5/5.
- **`AT+RAW` shares the BLE UART service**: ping payloads are recognised and
  consumed first, but do not enter `AT+RAW` during a measurement — READY/DONE
  events would mix with transparent data.
- The ping header is `A5 5A <seq_lo> <seq_hi> <flags>`; the responder treats
  writes with this prefix as pings. Avoid the same prefix in other BLE UART
  data tests.
- The ping code lives in `ER_ROM_XIP` (only a few hundred bytes remain in the
  SRAM code region). The first sample may include instruction-cache fill; run a
  few pings first, or discard the first sample when reading min/percentiles.

---

## 10. File layout

```
ble_ping/
├── ble_ping.uvprojx
├── Makefile                      # Linux GCC build (via tools/gcc_build/)
├── main.c                     # multiconn-derived, dbg_probe removed
├── scatter_load.sct           # ping objects in ER_ROM_XIP
├── ram.ini
├── source/
│   ├── multi_role/            # dual-role GAP scheduler (multiconn baseline)
│   │   ├── multi_role.c       # scan/connect/SDP/notify hooks into ping
│   │   ├── multi_schedule.c
│   │   └── ...
│   └── user_define/
│       ├── app_event.*        # connection event publisher
│       ├── uart_service.*     # AI-Thinker BLE UART service (echo carrier)
│       ├── user_at.*          # AT framework
│       ├── user_at_cmd.*      # generic AT + ping command table
│       ├── user_serial.*
│       ├── user_uart_dma.*
│       └── ping/
│           ├── ping_config.h  # roles, protocol, event bits, defaults
│           ├── ping_app.c/h   # state machine, stats, echo, role switch
│           ├── ping_at.c/h    # AT+ROLE / AT+PING / AT+CONNINT / AT+PHY ...
│           └── ping_link.c/h  # DLE / PHY / CI / RSSI wrappers
└── README.md / README.zh-CN.md
```

---

## 11. Differences from multiconn

- **Removed**: Xmodem/OTA, PPSP, SLB, DevInfo, dbg_probe, PWM, watchdog, CRC16.
- **Roles**: no longer simultaneous; `AT+ROLE` selects advertising (Responder)
  or scanning (Pinger).
- **Peer selection**: no hard-coded MAC; matches the advertising name `AI-PING`.
- **Added**: ping protocol, RTT statistics/percentiles/histogram/raw samples,
  link-parameter AT commands.
- **Stack**: no sleep, plaintext, no pairing; 2M/Coded features are enabled but
  **not auto-requested** — `AT+PHY` controls them explicitly so the measurement
  conditions are reproducible.
