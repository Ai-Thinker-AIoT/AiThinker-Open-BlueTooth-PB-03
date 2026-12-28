# PB-03 OTA 选型、镜像打包与 Linux UART ISP 烧录协议

本文档为 `coder-pb-03` Skill 的按需参考资料，涵盖本仓库两套 OTA 架构的选型与打包细节，以及 `tools/gcc_build/tools/flash_phy6222.py` 的实机烧录协议。

---

## 1. 两套 OTA 方案对比与选型（严禁混用）

PB-03（512 KB Flash）在本仓库提供**两套完全不同的 OTA 方案**，其 Bootloader 与分区布局**不可互换**：

| 对比维度 | PhyPlus 原厂内部 Flash OTA | SLB OTA（BLE PPSP） | SLB OTA（UART Xmodem） |
| :--- | :--- | :--- | :--- |
| **代表示例** | `low_power_adv` | `slb_ota` + `slboot` | `multiconn` + `slboot` |
| **Bootloader** | `tools/gcc_build/bootloader/PB-03_v315_otaboot.hex`（原厂预编译，含独立 BLE OTA 栈） | `example/ai-thinker-demo/slboot/`（纯搬移引导，不含 BLE） | 同左（`slboot`） |
| **升级通道** | App 收到命令后切入 Bootloader，由 Bootloader 独立广播并经 OTA Service（`5833FF01-...`）接收 | App 运行态经 GATT **PPSP 服务（`0xFEB3`）** 后台接收 | App 运行态经串口 `AT+UARTOTA` + Xmodem-1K 接收 |
| **512 KB Flash 布局** | `0x11002000` 一级引导、`0x11003000` 二级引导、`0x11011000` App SRAM（60 KB）、`0x11020000` App XIP；**不占 172 KB 交换区** | 同左运行区 + **`0x11055000 ~ 0x1107FFFF`（172 KB）SLB 交换区**；整包 CRC16 通过并写 `"OTAF"` 标记后软复位由 `slboot` 搬移 | 同左 |
| **中断容错** | 擦写运行区时掉电停留在 Bootloader（可用原厂 OTA App 重刷恢复） | 接收期间旧固件完全未动，中断或校验失败丢弃交换区，**无缝回退旧版本** | 同左 |
| **Makefile 关键配置** | `OTA_MODE := phy_ota`（默认 `PACK_PHY_OTA=1`） | `OTA_MODE := phy_ota` + **`PACK_PHY_OTA := 0`** + `FLASH_BOOT ?= ../slboot/build/slboot.hex` | `OTA_MODE := slb_ota` + `FLASH_BOOT ?= ../slboot/build/slboot.hex` |
| **Linux GCC 产物** | `.hex` + `.hex16` + `_merged.hexf` | `.hex` | `.hex` |
| **Linux 一键首次烧录** | `make flash DEMO=low_power_adv PORT=/dev/ttyUSB0`（刷 `_merged.hexf`） | `make flash DEMO=slb_ota PORT=/dev/ttyUSB0`（自动编并合刷 `slboot`） | `make flash DEMO=multiconn PORT=/dev/ttyUSB0`（自动编并合刷 `slboot`） |

### 选型决策

- **选 PhyPlus 原厂 OTA**：仅需手机 BLE 直连升级、不想维护 Bootloader 与手机端私有协议、需要最大化可用 Flash 空间（不划 172 KB 交换区）。
- **选 SLB OTA**：需要运行态静默下载与断电零风险回退、需要主控 MCU 经串口/SPI 升级 PB-03、或需在 Bootloader 自定义校验/加密策略。
- **高频避坑**：`slb_ota` 源码里沿用了 `PHY_OTA_ENABLE` 宏来注册 PPSP 服务，但实际必须配合 `slboot` 运行，因此其 `Makefile` 显式设置 `PACK_PHY_OTA := 0` 解耦原厂 `PB-03_v315_otaboot.hex` 打包。

---

## 2. 为什么必须用 `pack_phyplus_ota.py` 打包（`.hex` / `.hex16` / `_merged.hexf`）

不能直接拿 `arm-none-eabi-objcopy -O ihex` 的原始输出去烧录：

1. **`fixhex`（生成 Keil 规范多段 `.hex`）**：
   - `JUMP_TABLE`（`0x1FFF0000`）与 `ER_IROM1`（`0x1FFF1838`）高 16 位地址相同（同属 `0x1FFF`）。GNU `objcopy` 只在开头输出一次 `:020000041FFF`，中间地址跳变时不重发扩展线性地址记录；但 PhyPlusKit 与芯片 ROM 依赖 `:02000004` 切分独立段，缺失时会将中间 `0x1FFF0800 ~ 0x1FFF1837`（ROM 运行时 RAM）填满 `0xFF` 导致启动崩溃。
   - `pack_phyplus_ota.py fixhex` 会在每个非连续段起始处强制重发 `:02000004`，与 Keil `fromelf --i32combined` 行为 1:1 一致。
2. **`hex16`（PhyPlus 原厂 BLE OTA 升级包）**：
   - 将所有段按 `<= 16 KB`（`0x4000`）切块且不跨越 64 KB 边界，适配原厂 OTA Bootloader 的接收缓冲。
3. **`hexf`（单文件合并烧录镜像 `_merged.hexf`）**：
   - 按 512 KB Single-Bank 布局合入 `PB-03_v315_otaboot.hex` 与应用 `.hex`，自动生成 `0x11002000`（1st bootinfo）和 `0x11003000`（2nd bootinfo + `CRC16-0xA001`），并校验应用段不侵占 ROM RAM 或 Bootloader 的 `OTA_SECTOR`（`0x1FFFB300 ~ 0x1FFFC000`）。

---

## 3. Linux UART ISP 烧录机制与安全保护（`flash_phy6222.py`）

### 3.1 硬件接线与握手方式

- 串口引脚：**`P9` = UART0 TX**、**`P10` = UART0 RX**、**`GND` 共地**（USB-TTL 交叉接 RX/TX）。
- 执行 `make flash ...` 后终端周期性发送 `UXTDWU`，此时对 PB-03 **断电重上电**或按一次 **RESET** 即可自动完成握手。

### 3.2 底层协议流（已在 `6222M005` 实机验证）

1. **9600 bps 握手**：发送 `UXTDWU`（注意发送间隔与清缓冲，避免溢出冲坏 ROM 解析器）→ 收到 `cmd>>:` → 切换至 `115200 bps`。
2. **芯片识别**：发 `rdrev+` 读取版本（如 `6222M005`）并配置 `spifs` / `sfmod` / `cpnum`（可选 `BAUD=460800` 升速）。
3. **Flash 硬件解锁（关键！）**：`6222M005` 上电进入 ROM 后 SPI Flash 写保护位可能处于锁定状态，`flash_phy6222.py` 自动通过 `wrreg` 解锁 `AP_SPIF->config (0x4000C800)`、`wr_protection (0x4000C858)`，并向 `AP_SPIF->fcmd (0x4000C890)` 发送 `WREN (0x06)` + `WRSR (0x01, 0x00)` 清除状态寄存器 BP 位。
4. **安全扇区擦除（保护出厂校准区）**：
   - 使用 `AP_SPIF` 硬件指令 `WREN (0x06)` + `4K Erase (0x20)` + 轮询 `RDSR (0x05)` WIP 位，仅擦除本次镜像实际写入的 4 KB 扇区，避开 ROM `era4k` 地址兼容差异。
   - **默认严格保护 `0x11004000` 扇区**：该扇区存有模块出厂 MAC 地址、RF 频偏与 XTAL16M 晶振负载电容校准值。只有显式传入 `ERASE_ALL=1`（`--erase-all`）才会执行全片 512 KB 擦除（会清掉出厂 MAC）。
5. **分块写入与真回读校验**：每块最多 16 KB 走 `cpbin` + checksum 回显，全部写完后通过 SPI `READ (0x03)` 回读 `0x11002000` 首字校验真写入成功，最后发送 `reset` 启动应用。

### 3.3 常见烧录输入形态与排障

- **3 种输入形态**：
  1. `_merged.hexf`（如 `low_power_adv`）：自带 `0x11002000` 一级分区表，直接刷写；
  2. 独立 `.hex`（如 `periph_uart_tput`、`ble_ping`、`spi_master_test`、`slboot`）：脚本自动合成 `0x11002000` 分区表，SRAM 段放 `0x11005000+`，XIP 段放 `0x11020000+`；
  3. `--boot slboot.hex app.hex`（如 `slb_ota`、`multiconn`）：内存中自动合入一级引导（`0x11002000`）与二级引导（`0x11003000`）一次刷完。
- **常见异常排查**：
  - 握手返回 `fct>>:`：芯片卡在出厂测试模式，需用 `make erase PORT=/dev/ttyUSB0 ERASE_ALL=1` 清空后再烧录（注意重新写入 MAC 或恢复备份）。
  - 权限被拒（`Permission denied: '/dev/ttyUSB0'`）：执行 `sudo usermod -aG dialout "$USER" && newgrp dialout`（Arch 系为 `uucp`）。
  - 干跑调试与详细日志：`make flash DEMO=low_power_adv FLASH_FLAGS="--dry-run -v"` 可不接板校验分段与扇区计划；实板排查可附加 `FLASH_FLAGS="-v"` 查看解锁前后 Flash SR 状态。
  - 修改烧录/打包工具后务必运行 `make test-tools` 验证全部模拟协议单元测试。
