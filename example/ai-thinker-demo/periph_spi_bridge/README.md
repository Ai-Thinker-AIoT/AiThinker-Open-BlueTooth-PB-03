# periph_spi_bridge — Single-role BLE ↔ SPI-slave bridge

> [中文](README.zh-CN.md) | English

Derived from `periph_uart_tput`: the BLE side still uses the UART Vendor Service
(`55535343-…`), but the data path is now **SPI0 slave + DMA**; the AT UART is
control/log only.

Goal: remove the 1 Mbaud UART (≈100 kB/s) bottleneck and let the BLE link set the
end-to-end ceiling (2M PHY + 5~6 packets per 7.5 ms, about 160~195 kB/s; the
plaintext 8/8 profile runs higher).

## 1. Hardware

The PB-03 is the **SPI slave**; an external MCU is the SPI master (Mode 0, 8 bit,
MSB first).

| PB-03 pin | Direction | Description |
|---|---|---|
| P23 | Input | SPI0 SCK |
| P24 | Input | SPI0 SSN (must go high between frames) |
| P31 | Input | SPI0 MOSI (master → device) |
| P20 | Output | SPI0 MISO (device → master) |
| P32 | Output | **READY**: high = next frame armed, master may clock |
| P9/P10 | — | AT control UART, 1 Mbaud (on-board USB-UART) |

> **The crystal area P15/P16/P17 must not carry signals**: P16=XTALI, P17=XTALO,
> P15 is next to the crystal. READY uses P32 (away from the crystal area).
> DATA/BUSY are not wired; status is carried in the MISO header flags.
> **The slave LOG is disabled (`DEBUG_INFO=0`)**, so P32 is free for READY; all
> statistics go through `AT+SPI` / `AT+TPUT`.
>
> Other PB-03F-Kit (PB-03F-Ku) usage: P25/P26/P27 are not brought out; P7/P11/P18
> are the RGB LED, P34 the white LED, P0 the yellow LED, P15 the Restore key,
> P2/P3 SWD and P9/P10 the USB-UART. The table above avoids them.
>
> **P13 exists on the module but not in the SDK `gpio_pin_e`**; **P33 is too
> close to the crystal area**. Both are unused. MISO uses P20.
>
> **Code note**: `spi_Cfg_t` `.MOSI/.MISO` are named from the **master** point of
> view. In slave mode the driver maps `.MOSI` to MISO and `.MISO` to MOSI.
> `spi_slave.c` swaps them (`.MOSI=GPIO_P20, .MISO=GPIO_P31`); the physical wiring
> still follows the table above — do not cross MOSI/MISO as with UART.

## 2. Frame format (identical in both directions, fixed 248 bytes)

| Offset | Content |
|---|---|
| 0 | magic `0xA5` |
| 1 | flags |
| 2 | sequence (increments per frame) |
| 3 | payload length (0..244) |
| 4..247 | payload, zero-padded to 244 bytes |

flags:

| bit | Direction | Meaning |
|---|---|---|
| 0 | MISO | RX_BUSY: device SPI→BLE ring is above the high watermark; master should pause |
| 1 | MISO | TX_DATA: device has payload for the master |
| 2 | MOSI | HOST_VALID: this host frame carries valid payload |
| 3 | MISO | BLE_UP: BLE link is connected; when 0 the device drops SPI→BLE data |

Every SSN-low cycle must clock exactly 248 bytes (248 SCK). There is no
in-frame handshake; flow control uses the MISO RX_BUSY/TX_DATA/BLE_UP flags.

## 3. Host timing (pseudo-code)

```c
uint8_t last_flags = 0;
for (;;) {
    /* P32 READY: high = slave has armed the next frame.  Never clock while
       it is low (slave is processing/re-arming the previous frame). */
    while (!gpio(READY)) delay_ms(1);

    /* RX_BUSY is still available in-band from the previous MISO header. */
    if (has_data_to_send && !(last_flags & 0x01)) {
        tx[0] = 0xA5;
        tx[1] = 0x04;                 /* HOST_VALID */
        tx[2] = seq++;
        tx[3] = len;                  /* <= 244 */
        memcpy(&tx[4], data, len);
    } else {
        tx[0] = 0xA5; tx[1] = 0; tx[2] = seq++; tx[3] = 0;
    }

    assert_ssn();
    spi_transfer_248_bytes(tx, rx);   /* full duplex */
    deassert_ssn();

    if (rx[0] == 0xA5 && rx[3] <= 244 && (rx[1] & 0x02))
        handle_device_data(&rx[4], rx[3]);

    last_flags = rx[1];

    if (!(rx[1] & 0x08))              /* BLE_UP == 0 */
        wait_for_ble_link();
}
```

Notes:

- Each frame carries host→device and device→host data at the same time (full duplex).
- With nothing to send, the host can still clock a `len=0` poll frame; it can also
  poll only when MISO `TX_DATA` (bit1) is 1.
- **READY (P32) is the host's pace**: the slave raises it when the next frame is
  armed and lowers it while processing/re-arming. The host clocks only when it is
  high, so it cannot hit the slave's RX FIFO overrun / TX underrun window; `ERR`
  can stay 0.
- Actual frame rate = slave application-task service capability (measured about
  442~496 frames/s, about **97~109 kB/s** at 4 MHz). The host's 1 ms timer is only
  a retry interval/upper bound, not the actual frame rate.
- If the host clocks more or fewer than 248 bytes, DMA will underrun/overrun;
  exactly 248 bytes is mandatory.

## 4. BLE side

- Service: `55535343-FE7D-4AE5-8FA9-9FAFD205E455`
  - Char1 `49535343-8841-43F4-A8D4-ECBE34729BB3`: Write / WriteWithoutResp (phone→device)
  - Char2 `49535343-1E4D-4BD9-BA61-23C647249616`: Read / Notify (device→phone)
- The phone must write CCCD `01 00` on Char2 to enable notifications; otherwise
  `UartService_SendNotify()` returns `bleNotReady` and SPI→BLE data is counted as
  `ULDROP`.
- After connect: request DLE 251 at 300 ms, then LE 2M at 50 ms; AT commands can
  override.

## 5. AT commands (UART1, P9/P10 @ 1 Mbaud)

| Command | Description |
|---|---|
| `AT+SPI` | Query: `+SPI:EN=1,SRX=..,STX=..,FRM=..,ERR=..,UL=..,ULDROP=..,RETRY=..,TXDROP=..,RXDROP=..,TXQ=..,RXQ=..,CONN=1,ARM=1` |
| `AT+SPI=1\|0` | Enable/disable the bridge (counters are kept) |
| `AT+SPI=R` | Reset statistics |
| `AT+STAT[=0]` | Same as `AT+SPI` / reset |
| `AT+TPUT[=1\|0\|<sec>]` | Periodic throughput/loss report: **auto-starts at 1 Hz**; `=1` every second; `=<sec>` every sec seconds (1..60); `=0` stop |
| `AT+PHY=1\|2` | Request 1M / 2M PHY |
| `AT+DLEN=<27..251>` | Request DLE |
| `AT+CONNINT=<1.25ms units>` | Request connection interval (6=7.5 ms, 12=15 ms) |
| `AT+RST` | Soft reset |

Statistics:

- `SRX/STX`: valid SPI payload bytes host→device / device→host
- `FRM/ERR`: SPI frames / magic or length errors
- `UL/ULDROP/RETRY`: BLE notify success / failure (no link or CCCD off) / blePending retries
- `TXDROP`: phone→SPI 4 KB ring full (master reads too slowly)
- `RXDROP`: SPI→phone 4 KB ring full (master sends too fast or BLE cannot drain)
- `TXQ/RXQ`: current occupancy of the two rings
- `CONN/ARM`: BLE connected / SPI frame armed

### AT+TPUT automatic throughput/loss report

**A 1 Hz report starts automatically at boot** (`user_at_cmd_tput_start(1000)`);
`AT+TPUT=1` is not needed. `AT+TPUT=0` stops it.

```
AT+TPUT=1        // every second (restart)
AT+TPUT=5        // every 5 seconds
AT+TPUT=0        // stop
AT+TPUT          // one-shot immediate report
```

Example output:

```
+TPUT:dt=1000,SRX=0,STX=100000,UL=0,LDROP=0,RXDROP=0,TXDROP=0,RETRY=0,FRM≈442~496,ERR≈1~14,LOSSD=0.0,LOSSU≈0~3%,TXQ≈0~4KB,RXQ=0,C=1,A=1,N=0,M=247
```

| Field | Meaning |
|---|---|
| `dt` | report interval (ms) |
| `SRX/STX` | host→device / device→host payload rate (B/s) |
| `UL` | rate handed to BLE notifications (B/s) |
| `LDROP/RXDROP/TXDROP` | ULDROP / RX-ring-full / TX-ring-full rate (B/s) |
| `RETRY` | `blePending` retries in this interval |
| `FRM/ERR` | valid/error SPI frame rate (frames/s) |
| `LOSSD` | host→phone loss % = `(ULDROP + RXDROP) / SRX` |
| `LOSSU` | phone→host loss % = `TXDROP / (STX + TXDROP)` |
| `TXQ/RXQ` | current ring occupancy |
| `C/A` | BLE connected / SPI frame armed |
| `N` | Char2 CCCD enabled; **when C=1 and N=0, `LDROP/LOSSD` must grow** |
| `M` | current ATT MTU; `M=23` means the phone did not negotiate a larger MTU, so notifications are 20 B each |

> The baseline is re-read after each report, so the numbers are the previous
> interval. `AT+SPI=R` also resets the baseline and counters. AT+TPUT uses the
> 1 Mbaud AT UART and does not occupy the SPI data path.

## 6. Resource usage (Keil MDK5 / ARMCC measured)

| Item | Value |
|---|---|
| Total RO | 64,792 B (63.27 KB) |
| Total RW (RW+ZI) | 28,672 B (28.00 KB) |
| **Flash image (Total ROM)** | **65,352 B (63.82 KB)** |
| SRAM `ER_IROM1` | 46,056 B; about **13.0 KB** left to 0x20000000 |
| XIP `ER_ROM_XIP` | 45,360 B / 128 KB |

> This demo uses P20 as SPI MISO and removes the vendor P20-high DTM check, so
> the `ER_IROM2` RF DTM/direct-test region was deleted from `scatter_load.sct`;
> the linker also drops unreferenced `rf_phy_direct_test()` code, which is why
> Flash is smaller than the UART version.

Compared with `periph_uart_tput`: the 4 KB UART TX DMA ring and 4 KB BLE→UART
ring are replaced by **4 KB + 4 KB** SPI rings and 2×248 B frame buffers. SRAM is
about the same as the UART version (ER_IROM1 46,056 vs 46,800), with about 13 KB
free.

## 6.1 SPI service location (P1 split)

- **DMA RX ISR** (`spi_dma_rx_done -> spi_slave_process_isr`) only parses MOSI,
  calls `rx_push`, `tx_consume/tx_peek`, and prepares the next MISO payload.
- **Re-arming** (`hal_dma_config/start` + `S->DMACR` + READY high) runs in the
  application task through `spi_slave_rearm()`, **not inside the
  `hal_DMA_IRQHandler` callback**: the DMA driver already
  `hal_dma_stop_channel(ch)` before the callback, and reconfiguring the same
  channel inside the callback conflicts with the handler state; measured `ERR`
  rose from a dozen to 200/s.
- Application task = `spi_slave_rearm() + spi_bridge_drain_ul()`: drains the
  SPI→BLE 4 KB ring to BLE with up to 8 notifications per event.
- Ring indexes are `volatile` single-producer/single-consumer; 16-bit indexes are
  atomic on Cortex-M0.

## 7. Build

- Project: `periph_spi_bridge.uvprojx` (Keil MDK5 / ARMCC V5.06) or `Makefile` (Linux GCC: `make -j` → `build/periph_spi_bridge.hex`, or from repo root `make DEMO=periph_spi_bridge -j`)
- Key defines: `DMAC_USE=1` (SPI driver DMA code), `MAX_NUM_LL_CONN=1`,
  `MTU_SIZE=247`, `HOST_CONFIG=4`, `CFG_SLEEP_MODE=PWR_MODE_NO_SLEEP`
- New sources: `source/user_define/spi_slave.c`, `spi_bridge.c`; SDK sources
  used: `components/driver/spi/spi.c`, `components/driver/dma/dma.c`
- No SDK source under `components/` was modified.

## 8. Known limitations

- This is a **skeleton**: the frame format has no CRC and no retransmission; the
  host side must implement the timing above.
- The device parses in the **DMA RX ISR** and re-arms in the application task
  `spi_slave_rearm()`; the host must wait for **P32 READY=1**. Without READY
  (`MASTER_USE_READY=0`), use a frame interval of 2~3 ms or more, otherwise the
  re-arm window is hit.
- The SDK has few SPI-slave driver examples; this demo's DMA arming is custom.
  If the host clocks an inexact number of bytes or READY is wired incorrectly,
  `ERR` / data misalignment appears.
- If the phone does not enable Char2 CCCD, SPI→BLE data is dropped (`ULDROP`
  grows).
- If BLE is not connected, SPI→BLE data is dropped directly (MISO `BLE_UP=0`).
- This project is **plaintext**, so 8/8 is usable; the encrypted-link 0x3D MIC
  failure does not apply. If encryption is enabled later, re-validate 8/8 and
  fall back to 5/5.
- `user_ble_phy.c` sets the LL HW FIFO for the **downlink-only 8/8** profile to
  `LL_HW_FIFO_TX_1K_RX_3K`: 8×262 B=2,096 B needs the 3 KB RX half. Bidirectional
  8/8 does not fit the 4 KB total; use `TX_2K_RX_2K` + 7/7 for bidirectional.
- Host 4 MHz, slave ISR parse + application re-arm: 8 frames/event ≈ 3.97 ms,
  which fits a 7.5 ms connection event; theoretical target ~160 kB/s, measured
  downlink about 100~106 kB/s.
- 4 MHz MISO has about 8% frame errors (dupont wiring / signal integrity);
  improve the wiring or fall back to 2 MHz.
- 8/8 is not fully saturated: measured about 505 frames/s, while 8 packets/event
  needs about 1065 frames/s; the application-task re-arm is the limit.
- Phone write bursts can fill the 4 KB TX ring and cause occasional
  TXDROP / LOSSU (measured about 2.7%).
- SPI clock 4~8 MHz is recommended; the four pins above (P20/P23/P24/P31) are all
  available on PB-03F-Kit and defined in the SDK `gpio_pin_e`; the crystal area
  (P15/P16/P17), LEDs, SWD and UART pins are avoided.
- This demo uses P20 as MISO, so the vendor **P20-high RF DTM entry is disabled**;
  the DTM/direct-test region in `scatter_load.sct` has also been removed.
