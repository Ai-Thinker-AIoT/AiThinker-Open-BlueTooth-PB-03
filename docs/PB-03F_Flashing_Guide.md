<div align="center">

# PB-03F Module Firmware Flashing Guide

</div>

[![中文](https://img.shields.io/badge/中文-烧录指引-blue)](PB-03F模组烧录指引.md)

> 🎬 **Video tutorial**: [PB-03F wiring and firmware flashing quick start](https://www.bilibili.com/video/BV1RV23BKEFs/)
> (Bilibili, Chinese audio; useful for the first wiring and flashing walkthrough before following this guide.)

## 1. Overview & Scope

This guide explains how to flash and upgrade firmware on the **PB-03 / PB-03F** BLE module (based on Phyplus **PHY6222 / PHY6252** SoCs) over **UART**, supporting both **Windows (PhyPlusKit GUI)** and **Linux (built-in `flash_phy6222.py` / `make flash` CLI)**. It applies to:

- **Standalone module users (without a dev board)**: Wiring a USB-to-TTL serial adapter directly to the module pins;
- **Dev board / SDK developers**: Flashing compiled `.hex` or merged `.hexf` images onto the module for the first time.

> **Note**: If you are using the **SLB OTA examples** under `example/ai-thinker-demo/` (such as `multiconn` or `slb_ota`), the initial flash **must** include both the `slboot` bootloader and the application firmware (either flashed by partition or merged into a single `.hexf` via `HEX Merge`). See [AI-Thinker Examples](../example/ai-thinker-demo/README.md) and [slboot README](../example/ai-thinker-demo/slboot/README.md) for details.

---

## 2. Hardware Preparation

### 2.1 Required Hardware

| Item | Specification / Requirement | Qty | Notes |
|---|---|---|---|
| USB-to-TTL Adapter | **3.3V TTL logic level** (e.g., Ai-Thinker FT232, CH340, CP2102) | 1 | **Never use 5V logic**, or you may damage the module |
| PB-03F Module | BLE module | 1 | — |
| Jumper Wires | Dupont wires | Several | Keep wires short with reliable contact |
| External 3.3V DC Power Supply (Optional) | Regulated 3.3V DC supply | 1 | Recommended if USB-to-TTL 3.3V rail lacks sufficient current |

### 2.2 Wiring Diagram

Connect the USB-to-TTL adapter to the PB-03F module as shown below (**cross-connect TXD and RXD**):

| Signal | USB-to-TTL Adapter | PB-03F Pin | Notes |
|---|---|---|---|
| Power (+) | `VCC (3.3V)` | `VDD (3.3V)` | Must be 3.3V; if using an external DC supply, connect to its 3.3V output |
| Ground | `GND` | `GND` | **Common ground required** if using an external power supply |
| UART TX → RX | `TXD` | `RXD` | Cross-connected |
| UART RX ← TX | `RXD` | `TXD` | Cross-connected |

The flashing pins (`TXD`, `RXD`, `GND`, `VDD`) on the PB-03F module are indicated in **Figure 1**:

![PB-03F Module Wiring](images/pb03f-flashing/01-module-wiring.png)
*Figure 1: PB-03F module flashing pinout*

---

## 3. Software Preparation

1. **Flashing Tool**: **PhyPlusKit** (e.g., `V2.4.3e` / `V2.4.5e` / `V2.5.2b`, available from the Ai-Thinker documentation center or the Phyplus SDK package).
2. **USB-to-TTL Driver**: Install the driver matching your adapter chip (FT232 / CH340 / CP2102) and verify that a `COMx` port appears cleanly under Windows **Device Manager → Ports (COM & LPT)**.
3. **Firmware File**:
   - **`.hexf` file**: Packed/encrypted single-file firmware image (recommended — load, erase, and write directly).
   - **`.hex` file**: Standard Intel HEX output built with Keil MDK5 or GCC (for `slboot` + App layouts, ensure partition addresses match or combine them using `HEX Merge`).

---

## 4. Flashing Procedure

### 4.1 Launch PhyPlusKit & Workflow Overview

Open `PhyPlusKit.exe`. It defaults to the `Flash_Writer` tab as shown in **Figure 2**:

![PhyPlusKit Main Window](images/pb03f-flashing/02-phypluskit-main.png)
*Figure 2: PhyPlusKit main window*

The flashing workflow consists of **5 main steps** (numbered in **Figure 3**):
- **①** Configure UART settings (enter download mode)
- **②** Select firmware (`HEX` tab)
- **③** Set MAC address (`Single` tab, optional)
- **④** Erase Flash (`Erase`)
- **⑤** Write firmware (`Write`)

![Flashing Workflow Overview](images/pb03f-flashing/03-flashing-overview.png)
*Figure 3: 5-step flashing workflow overview*

---

### 4.2 Configure UART & Enter Download Mode

The PHY6222 / PB-03F enters ROM download mode when it receives the `UXTDWU` handshake sequence during power-on reset. Follow **Figure 4**:

1. Check **`UART Setting`** in the top-right panel and select your **`Port`** (e.g., `COM14`).
2. **①** Set **`Baud Rate`** to **`UXTDWU`** (keep `Stop Bits` = `1`, `Parity` = `No`).
3. **②** Click **`Connect`**.
4. **③** Verify the **`Log`** window continuously prints `UART TX ASCII: UXTDWU`.
5. **Hardware Reset**: While `UXTDWU` is being transmitted, **unplug and reconnect the module's `GND` (or `VDD`) wire** to power-cycle the module.
6. **④** When **`UART RX: cmd>>:`** appears in the `Log` window, the module has entered download mode (PhyPlusKit will automatically switch the baud rate to `115200` for high-speed flashing).

![Enter Download Mode](images/pb03f-flashing/04-enter-download-mode.png)
*Figure 4: UART handshake (`UXTDWU`) and entering download mode (`cmd>>:`)*

---

### 4.3 Load Firmware & Set MAC Address (Optional)

Once in download mode, configure the firmware and optional MAC address as shown in **Figure 5**:

1. **①** Switch to the **`HEX`** tab (for multi-image merging such as `BOOT` + `APP`, use **`HEX Merge`**).
2. **②** **Double-click** the firmware path box and select your **`.hexf`** (or `.hex`) file.
3. *(Optional)* **Program a custom MAC address**:
   - **③** Select the **`Single`** tab at the bottom-left;
   - **④** In row `1`, set **`TYPE`** to **`MAC`**;
   - **⑤** In the **`VALUE`** column, enter the 6-byte MAC address in colon-separated hex format (e.g., `23:10:32:15:64:54`).
   - *Note*: Skip ③–⑤ if you do not need to overwrite the MAC address. For mass production with sequential/list MACs, use the **`Batch`** tab.

---

### 4.4 Erase Flash & Write Firmware

Continue with steps **⑥** and **⑦** in **Figure 5**:

1. Verify **`Erase Size`** at the top is set appropriately (typically **`512k`** for PB-03F).
2. **⑥** Click **`Erase`** and wait until the `Log` window reports `Erase successfully!`.
3. **⑦** Click **`Write`** to flash the firmware (and the configured MAC address, if set). Wait for `Write hexf File [xx/xx]` to finish and `Write flash successfully!` to appear in the `Log`.

![Load Firmware, Set MAC, Erase and Write](images/pb03f-flashing/05-flash-hex-and-mac.png)
*Figure 5: Loading firmware, setting MAC address, erasing, and writing*

---

### 4.5 Reset & Run

1. Click **`Disconnect`** (or close the serial port in PhyPlusKit) to release the COM port.
2. **Power-cycle** the module (`VDD` or `GND`) once to exit download mode and boot the newly flashed firmware.

---

## 5. Linux CLI UART Flashing (No PhyPlusKit Needed)

On Linux, you can complete the full **build → flash → monitor** loop without switching to Windows by using the built-in [`tools/gcc_build/tools/flash_phy6222.py`](../tools/gcc_build/tools/flash_phy6222.py) script (wired into the root `Makefile`). Hardware wiring is identical to **Section 2.2** (3.3V, cross-connected `TXD↔RXD`, common `GND`).

### 5.1 Setup

```bash
pip install pyserial
# If /dev/ttyUSB0 reports Permission denied, add your user to dialout and re-login:
sudo usermod -aG dialout $USER
```

### 5.2 One-Command Build & Flash

```bash
# 1) PhyPlus original OTA demo (flashes build/low_power_adv_merged.hexf directly)
make flash DEMO=low_power_adv PORT=/dev/ttyUSB0

# 2) SLB OTA demos (auto-builds and merges slboot + app in one pass)
make flash DEMO=slb_ota PORT=/dev/ttyUSB0
make flash DEMO=multiconn PORT=/dev/ttyUSB0

# 3) Standalone demos (synthesizes 0x11002000 1st bootinfo automatically)
make flash DEMO=periph_uart_tput PORT=/dev/ttyUSB0

# 4) Open UART log monitor using the demo's default baud rate
make monitor DEMO=low_power_adv PORT=/dev/ttyUSB0

# 5) Probe chip revision and Flash JEDEC ID only
make chipinfo PORT=/dev/ttyUSB0
```

Workflow:
1. When prompted with `Sending UXTDWU... Please power-cycle or press RESET on the PB-03 module now.`, power-cycle `VDD`/`GND` (or press RESET); the script captures `cmd>>:`, verifies the chip/Flash ID, erases target sectors, programs & checksum-verifies every block, and issues a software `reset`.
2. **Factory calibration protection**: By default the tool unlocks Flash and erases only the 4 KB sectors written by the image, **preserving the factory MAC address, RF frequency offset, and XTAL16M trim at `0x11004000`**. Pass `ERASE_ALL=1` (or `--erase-all`) only if you intentionally want a full 512 KB wipe.

---

## 6. Troubleshooting (FAQ)

### Q1: Module fails to enter download mode (keeps printing `UART TX ASCII: UXTDWU` without `cmd>>:`)
- **Insufficient power**: Many USB-to-TTL 3.3V pins cannot supply enough peak current. Power the module from an **external 3.3V DC supply** and **connect its `GND` to the USB-to-TTL `GND`**.
- **Swapped TX/RX or loose wires**: Ensure adapter `TXD` → module `RXD` and adapter `RXD` → module `TXD`.
- **Reset timing**: Click `Connect` first so `UXTDWU` is actively transmitting, *then* power-cycle `GND`/`VDD`.
- **Wrong baud rate**: Make sure `Baud Rate` is set to `UXTDWU` before clicking `Connect`.

### Q2: Flashing stalls or times out midway
- **Insufficient power**: Use an external 3.3V DC supply with common ground (Flash write draws higher current).
- **Timeout or wiring**: Increase `Timeout` (default `4000` ms) at the top of PhyPlusKit and check jumper wire connections.

### Q3: COM port not found or fails to open
- **Missing driver**: Install the USB-to-TTL driver (FT232 / CH340 / CP2102) and check Windows Device Manager.
- **Port in use**: Close other serial monitors, Keil, PuTTY, or duplicate PhyPlusKit instances using the same COM port.

### Q4: Write succeeds, but the module does not run the new firmware
- **Not power-cycled**: Power-cycle the module after flashing to exit ROM download mode.
- **Missing bootloader (SLB OTA firmware)**: If flashing `multiconn` or `slb_ota`, ensure `slboot` is flashed first or included in a merged `.hexf` image.

---

## 7. Related Documentation

- SDK Overview & Build Guide: [README.md](../README.md)
- AI-Thinker Examples & OTA Selection Guide: [example/ai-thinker-demo/README.md](../example/ai-thinker-demo/README.md)
- Linux GCC Build & Flash Framework: [tools/gcc_build/README.md](../tools/gcc_build/README.md)
- SLB Bootloader Partitions & Flashing Order: [example/ai-thinker-demo/slboot/README.md](../example/ai-thinker-demo/slboot/README.md)
