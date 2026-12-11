# spi_master_test — SPI master test firmware for periph_spi_bridge

> [中文](README.zh-CN.md) | English

Flash this to a second PB-03; it acts as the **SPI0 master** clocking
`periph_spi_bridge` (the SPI slave). It does no BLE; it only exchanges 248-byte
frames and prints the results.

## 1. Wiring (two PB-03 boards, 3.3 V, common ground)

| Master PB-03 (this firmware) | Direction | Slave PB-03 (periph_spi_bridge) |
|---|---|---|
| P23 SCK (output) | → | P23 SCK (input) |
| P24 SSN (output) | → | P24 SSN (input) |
| P31 MOSI (output) | → | P31 MOSI (input) |
| P20 MISO (input) | ← | P20 MISO (output) |
| P32 READY (input) | ← | P32 READY (output) |
| GND | — | GND |

> **READY handshake on P32**: the slave raises P32 after arming the next frame;
> the master clocks only when READY=1. While the slave processes/re-arms, READY=0
> and the master waits. P32 is away from the P15/P16/P17 crystal area. The slave
> LOG is disabled (`DEBUG_INFO=0`), so P32 is free for READY.
>
> On PB-03F-Kit, P25/P26/P27 are not brought out; P34 is the white LED, P7/P11/P18
> are RGB, P0 is the yellow LED, P15 is the Restore key, P2/P3 are SWD — the table
> above avoids them. P13 is not defined in the SDK and P33 is too close to the
> crystal area; neither is used.

Master log UART: **UART0, P9=TX / P10=RX, 115200 8N1** (`LOG_INIT()`). The slave
control UART is still P9/P10 @ 1 Mbaud; do not swap the two boards' UARTs.

## 2. What it does

- SPI0 master, **4 MHz** default, Mode 0, 8 bit; fall back to 2 MHz when dupont
  wiring/signal integrity is poor;
- **TX/RX both use DMA (CH1/CH2)**; CS stays asserted for the whole 248-byte
  frame, avoiding the polling-mode CS gaps that misalign slave frames;
- a **1 ms** timer retries one frame; when **READY (P32)=0** it skips and waits
  for the next tick, so the actual frame rate is set by the slave ISR parse +
  application-task re-arm (about 505 frames/s at 4 MHz; theoretical 660), and it
  never enters the slave re-arm window;
- with `MASTER_TX_ENABLE=1` each frame carries 244 B of payload; **default 0**
  sends only poll frames (`len=0`) for a phone→master downlink test;
- when the previous MISO RX_BUSY (bit0) is 1, this frame sends only a poll
  (`len=0`);
- with `MASTER_LOG_DATA=0` only header statistics are printed, not per-frame
  payload.

Log example:

```
[SPI-M] master test start, init=0, 4 MHz mode0, frame 248 B
[SPI-M] P23=SCK P24=SSN P31=MOSI P20=MISO P32=READY(in); 1 ms period, TX=0
[SPI] dev seq=12 fl=0B len=8 data=57 4F 52 4C 44 0A ...     <- only MASTER_LOG_DATA=1
[SPI] frm≈505 err≈8% tx=0B/s rx≈100~106kB/s ble=1 busy=0
```

`fl` bits: bit0 RX_BUSY, bit1 TX_DATA, bit3 BLE_UP.

## 3. Test steps

1. Flash `periph_spi_bridge/bin/periph_spi_bridge.hex` to the slave;
2. Flash `spi_master_test/bin/spi_master_test.hex` to the master;
3. Wire per the table (**including P32 READY**), common ground; master P9/P10 to
   a USB serial port @115200;
4. Power up:
   - master log shows `master test start, init=0` and `P32=READY(in)`;
   - `AT+SPI` on the slave AT UART should show `ARM=1`;
5. Connect the phone to the slave and keep writing **Char1** with Write Without
   Response (downlink-only test):
   - slave `AT+SPI` shows `CONN=1`;
   - master log `ble=1`, `frm≈505`, `err≈8%` (4 MHz MISO; READY gated);
6. Watch the slave `AT+TPUT`:
   - `STX` = downlink throughput;
   - `FRM≈442~496`, `ERR≈1~14`;
   - `TXDROP≈0` (occasional with phone bursts), `TXQ≈0~4 KB`,
     `LOSSU≈0~3%`;
   - `C=1`; `N`/`SRX`/`UL` are irrelevant in a downlink-only test.
7. To test master→phone (uplink), set `MASTER_TX_ENABLE` back to 1 and enable
   Char2 CCCD on the phone.

## 4. FAQ

| Symptom | Check |
|---|---|
| No master log at all | P9/P10 serial wiring or baud rate is not 115200 |
| `init != 0` | SPI0 init failed; check `components/driver/spi/spi.c` and `DMAC_USE=1` |
| `frm=0` | SCK/SSN not wired, slave unpowered/not flashed, or slave SPI init failed |
| `frm` stays 0 and READY stays low | P32 not wired/reversed, or slave `spi_slave_init` failed (`AT+SPI` `ARM=0`) |
| `dma start error` | DMA CH1/CH2 config failed; check `DMAC_USE=1` and `dma.c` |
| `dma timeout` | Slave returned no data: check SCK/SSN/MOSI/MISO, Mode 0, 248-byte frame |
| `ble=0` | Phone is not connected to the slave |
| Phone receives no `MASTERx` | Phone did not enable the slave Char2 CCCD (`ULDROP` grows) |
| Master sees no phone data | Phone is not writing Char1, or slave `TXQ` is 0 |

## 5. Tunables

At the top of `Source/dmAc_demo.c`:

| Macro | Default | Description |
|---|---|---|
| `MASTER_FRAME_PERIOD_MS` | **1** | frame period; default 1 ms (still >=500 µs) |
| `MASTER_SEND_EVERY` | **1** | send payload every N frames; default every frame |
| `MASTER_PAYLOAD_LEN` | **244** | master→phone payload length; default full payload |
| `MASTER_LOG_DATA` | **0** | per-frame `dev ... data=...` printing; set 1 only for debug |
| `MASTER_STAT_PERIOD_MS` | 1000 | print `frm/err/tx B/s/rx B/s` once per second |
| `MASTER_TX_ENABLE` | **0** | 0=downlink only (poll frames); 1=also send master→phone payload |
| `MASTER_USE_READY` | **1** | 1=wait for P32 READY before clocking; 0=frame period only (not recommended) |
| `MASTER_SPI_BAUD` | **4000000** | SPI clock; 4 MHz is needed to feed 8 packets/event; fall back to 2000000 with poor wiring |

Note: the P32 READY handshake is enabled by default, so the master never clocks
inside the slave re-arm window; `MASTER_FRAME_PERIOD_MS` is only a **retry
interval/upper bound**. The actual frame rate is about 505 frames/s at 4 MHz
(theoretical 660; limited by the application-task re-arm). Only with
`MASTER_USE_READY=0` must the frame period be increased to >=2~3 ms.

## 5.1 Throughput stress

Recommended master configuration:

```c
#define MASTER_FRAME_PERIOD_MS  1      // retry interval; READY gates the actual rate
#define MASTER_SEND_EVERY       1      // with TX=1, send every frame
#define MASTER_PAYLOAD_LEN      244    // with TX=1, full payload
#define MASTER_LOG_DATA         0      // disable per-frame data printing
#define MASTER_STAT_PERIOD_MS   1000   // one rate line per second
#define MASTER_TX_ENABLE        1      // bidirectional stress; use 0 for downlink-only
```

- The master log becomes one line per second:
  ```
  [SPI] frm≈505 err≈8% tx≈123000B/s rx=...B/s ble=1 busy=0
  ```
  `frm` is the READY-gated actual frame rate (measured about 505 frames/s;
  theoretical 660, limited by the application re-arm); `tx` = payload bytes sent
  by the master; `rx` = payload bytes received from the slave.
- On the slave use `AT+PHY=2`, `AT+DLEN=251`, `AT+CONNINT=6` (or 12);
- After the phone enables Char2 notifications, clear the slave with `AT+SPI=R`,
  run 10~60 seconds, then read `AT+SPI`.

Compute from the slave `AT+SPI` (T = seconds): 

| Direction / metric | Throughput | Loss |
|---|---|---|
| Master → phone (BLE notify) | `UL / T` | `(ULDROP + RXDROP) / SRX` |
| Phone → master (SPI read) | `STX / T` | `TXDROP / (STX + TXQ + TXDROP)` |
| SPI frames | `FRM / T` | `ERR / (FRM + ERR)` |
| End to end (phone app counters) | phone received / T | `(phone sent − phone received) / phone sent` |

Notes:

- `SRX` is the host→device payload total, `UL` the part handed to BLE
  notifications, `RXQ` the part still in the SPI→BLE ring; they satisfy
  `SRX ≈ UL + ULDROP + RXDROP + RXQ` (after the BLE host queue drains).
- `STX` is the phone→master payload total, `TXQ` the part still in the BLE→SPI
  ring, `TXDROP` the ring-full drops.
- `RETRY` is `blePending` backpressure, not loss; `ERR` is SPI magic/length errors.
- The phone app counters are the most accurate end-to-end source; slave counters
  show where the loss happened (`RXDROP` = SPI→BLE ring full, `ULDROP` = no link
  or CCCD off, `TXDROP` = BLE→SPI ring full).
- The `115200` log needs only to be **concise**, not faster: it carries one
  statistics line per second, not data. Do not enable `MASTER_LOG_DATA=1` during a
  stress test. Very verbose logging can be moved to 1 Mbaud (and the host baud
  changed), but it costs task time and is not recommended under load.

## 5.2 Downlink only (phone → slave → SPI master)

This is the master default: `MASTER_TX_ENABLE=0`, only `len=0` poll frames, no
master→phone data.

**Phone side**: just connect to the slave and keep writing **Char1** with
**Write Without Response**; this direction does **not** need Char2 CCCD (`N=0` is
fine).

**Master log** (one line per second):

```
[SPI] frm≈505 err≈8% tx=0B/s rx≈100~106kB/s ble=1 busy=0
```

- `tx=0`: the master sends no payload;
- `rx` = phone data read by the master;
- `frm≈505/s` (P32 READY gated; theoretical 660, limited by application-task
  re-arm), `err≈8%` (4 MHz MISO).

**Slave `AT+TPUT`** (one line per second):

```
+TPUT:dt=1000,SRX=0,STX=...,UL=0,LDROP=0,RXDROP=0,TXDROP=0,RETRY=0,
      FRM≈442~496,ERR≈1~14,LOSSD=0.0,LOSSU≈0~3%,TXQ≈0~4KB,RXQ=0,C=1,A=1,N=0,M=247
```

| Metric | Look at |
|---|---|
| Downlink throughput | `STX` (B/s), or master `rx` |
| Downlink loss | `TXDROP / (STX + TXQ + TXDROP)`, normally 0 |
| Master-side frame errors | master `err`; when master `rx` differs from slave `STX`, the difference is SPI frame errors |
| Ring occupancy | `TXQ` should be small; `TXQ` near 4 KB means the master reads too slowly |
| Irrelevant fields | `SRX`, `UL`, `LDROP`, `LOSSD`, `N` are 0/meaningless in a downlink-only test |

> Downlink does not need Char2 CCCD, so `N=0` is normal; `M` is still the phone's
> negotiated MTU, and `M=23` means 20 B per Write and lower throughput.
> With READY gating, the master's actual read capacity = slave service frame rate
> × 244 B (about 505 × 244 ≈ 123 kB/s at 4 MHz; occasional `TXDROP`, about 0~3%,
> with 100~125 kB/s phone writes).

## 6. Build

- Project: `spi_master_test.uvprojx` (Keil MDK5 / ARMCC V5.06) or `Makefile` (Linux GCC: `make -j` → `build/spi_master_test.hex`, or from repo root `make DEMO=spi_master_test -j`)
- Derived from the SDK `example/peripheral/dmac` SPI master project;
- Build: **0 Error(s), 0 Warning(s)**.
