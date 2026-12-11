<div align="center">

# PB-03F 模组固件烧录指引

</div>

[![English](https://img.shields.io/badge/English-Flashing%20Guide-blue)](PB-03F_Flashing_Guide.md)

> 🎬 **视频教程**：[一看就会！高性价比蓝牙模组 PB-03F 接线和烧录固件速成](https://www.bilibili.com/video/BV1RV23BKEFs/)
> （Bilibili，中文；第一次接触 PB-03F，可以先看接线与烧录流程，再按本文档操作。）

## 一、前言与适用范围

本文档用于指导 **PB-03 / PB-03F** 蓝牙模组（基于 Phyplus **PHY6222 / PHY6252** 芯片）通过 **UART 串口** 进行固件烧录与升级，支持 **Windows（PhyPlusKit 图形界面）** 与 **Linux（仓库内置 `flash_phy6222.py` / `make flash` 命令行）** 两种方式，适用于以下场景：

- **非开发板裸模组用户**：直接通过 USB 转 TTL 串口工具飞线连接模组引脚进行烧录；
- **开发板 / SDK 开发用户**：将编译生成的 `.hex` 或合并后的 `.hexf` 固件首次烧录到模组中。

> **注意**：若使用本仓库 `example/ai-thinker-demo/` 下的 **SLB OTA 示例**（如 `multiconn`、`slb_ota`），首次烧录必须包含 `slboot` 引导程序与应用固件（可按分区依次烧录，或在 `PhyPlusKit` 的 `HEX Merge` 中合并为 `.hexf` 后烧录），详见 [AI-Thinker 示例说明](../example/ai-thinker-demo/README.zh-CN.md) 与 [slboot 说明](../example/ai-thinker-demo/slboot/README.zh-CN.md)。

---

## 二、硬件准备

### 2.1 所需硬件清单

| 所需硬件 | 硬件属性 / 规格要求 | 数量 | 备注 |
|---|---|---|---|
| USB 转 TTL 串口工具 | 支持 **3.3V TTL 电平**（如安信可 FT232、CH340、CP2102 等） | 1 pcs | **严禁使用 5V 电平**，否则可能损坏模组 |
| PB-03F 模组 | 低功耗蓝牙模组 | 1 pcs | — |
| 杜邦线 | 接线用 | 若干 | 建议尽量短且接触良好 |
| 外部 3.3V DC 电源（可选） | 3.3V 直流稳压电源 | 1 台 | 当 USB 转 TTL 供电能力不足时使用 |

### 2.2 模组接线方式

将 USB 转 TTL 串口工具与 PB-03F 模组按如下对应关系连接（注意串口 **TXD 与 RXD 需交叉连接**）：

| 接线属性 | USB 转 TTL 串口 | PB-03F 模组引脚 | 说明 |
|---|---|---|---|
| 电源正极 | `VCC (3.3V)` | `VDD (3.3V)` | 必须为 3.3V；若外接直流电源，则接外部 3.3V 正极 |
| 电源地 | `GND` | `GND` | 若使用外部电源，**USB 转 TTL 与外部电源必须共地** |
| 串口发送/接收 | `TXD` | `RXD` | 交叉连接 |
| 串口接收/发送 | `RXD` | `TXD` | 交叉连接 |

PB-03F 模组烧录引脚位置如下 **图 1** 所示（红色箭头标注为 `TXD`、`RXD`、`GND`、`VDD`）：

![PB-03F 模组接线示意图](images/pb03f-flashing/01-module-wiring.png)
*图 1：PB-03F 模组烧录引脚标注*

---

## 三、软件准备

1. **烧录上位机**：**PhyPlusKit**（如 `V2.4.3e` / `V2.4.5e` / `V2.5.2b` 等版本，可从安信可官网文档中心或 Phyplus 原厂资料包获取）。
2. **USB 转 TTL 串口驱动**：根据使用的串口芯片安装对应驱动（如 FT232、CH340 驱动），确保在 Windows **设备管理器 → 端口 (COM 和 LPT)** 中能正常识别出 `COMx` 端口号且无异常感叹号。
3. **待烧录固件**：
   - **`.hexf` 后缀固件**：经打包/加密的单文件烧录固件（推荐，加载后直接擦除并烧录）；
   - **`.hex` 后缀固件**：通过 Keil MDK5 或 GCC 编译生成的标准 Intel HEX 固件（若为 `slboot` + App 架构需注意分区地址，或使用 `PhyPlusKit` 的 `HEX Merge` 功能生成 `.hexf`）。

---

## 四、烧录流程

### 4.1 打开烧录上位机与界面总览

双击打开 `PhyPlusKit.exe`，软件默认停留在 `Flash_Writer` 标签页，界面如 **图 2** 所示：

![PhyPlusKit 主界面](images/pb03f-flashing/02-phypluskit-main.png)
*图 2：PhyPlusKit 主界面*

整体烧录操作共分 **5 个核心步骤**（对应 **图 3** 中的标注）：
- **① 设置串口参数**（进入烧录模式）
- **② 选择固件**（`HEX` 标签页）
- **③ 设置 MAC 地址**（`Single` 标签页，可选）
- **④ 擦除固件**（`Erase`）
- **⑤ 烧录固件**（`Write`）

![PhyPlusKit 烧录流程总览](images/pb03f-flashing/03-flashing-overview.png)
*图 3：烧录流程 5 步总览*

---

### 4.2 设置串口参数并进入烧录模式

PHY6222 / PB-03F 模组需要通过串口持续接收特定握手指令 `UXTDWU` 并在复位瞬间进入烧录模式（Bootloader 下载模式），操作步骤如下（对应 **图 4**）：

1. 勾选界面右上方的 **`UART Setting`**，并在 **`Port`** 中选择设备管理器对应的串口号（例如 `COM14`）；
2. **①** **`Baud Rate`** 下拉选择 **`UXTDWU`**（进入烧录模式的握手专用选项；`Stop Bits` 保持 `1`，`Parity` 保持 `No`）；
3. **②** 点击 **`Connect`** 按钮；
4. **③** 右侧 `Log` 窗口会开始持续打印 `UART TX ASCII: UXTDWU`；
5. **触发模组复位**：在上位机持续发送 `UXTDWU` 期间，将模组的 **`GND`（或 `VDD`）杜邦线拔掉再重新插上**（即对模组进行一次断电上电复位）；
6. **④** 当 `Log` 窗口出现 **`UART RX: cmd>>:`** 字样时，说明模组已成功进入烧录模式（上位机随后会自动将波特率切换为 `115200` 进行高速烧录）。

![设置串口参数并进入烧录模式](images/pb03f-flashing/04-enter-download-mode.png)
*图 4：设置串口参数并通过硬件复位进入烧录模式*

---

### 4.3 加载固件与设置 MAC 地址（可选）

模组进入烧录模式后，按照 **图 5** 中的步骤 **①～⑤** 加载固件并配置 MAC 地址：

1. **①** 在左侧中部标签栏点击切换到 **`HEX`** 标签页（若是 `BOOT` + `APP` 多文件合并烧录，可切换到 **`HEX Merge`** 标签页）；
2. **②** **双击** `HEX` 标签页下的固件路径输入框，浏览并选择需要烧录的 **`.hexf`**（或 `.hex`）固件文件；
3. （可选）**烧录自定义 MAC 地址**：
   - **③** 在下方区域点击 **`Single`** 标签页；
   - **④** 在第 `1` 行的 `TYPE` 下拉框中选择 **`MAC`**；
   - **⑤** 在对应的 `VALUE` 列输入 6 字节 MAC 地址（以英文冒号分隔的十六进制格式，例如 `23:10:32:15:64:54`）。
   - *说明*：若无需修改 MAC 地址，可跳过 ③～⑤；若为产线批量烧录不同 MAC，可切换至 **`Batch`** 标签页导入配置文件。

---

### 4.4 擦除 Flash 与烧录

继续按照 **图 5** 中的步骤 **⑥～⑦** 完成擦除与写入：

1. 检查界面顶部的 **`Erase Size`**，PB-03F 模组通常选择 **`512k`**（根据实际 Flash 容量选择）；
2. **⑥** 点击 **`Erase`** 按钮擦除 Flash，等待右侧 `Log` 窗口提示 `Erase successfully!`；
3. **⑦** 擦除完成后，点击 **`Write`** 按钮开始烧录固件（若配置了 MAC 地址也会一并写入），等待 `Write hexf File [xx/xx]` 完成且 `Log` 输出 `Write flash successfully!`。

![加载固件、设置 MAC 地址并擦除烧录](images/pb03f-flashing/05-flash-hex-and-mac.png)
*图 5：加载固件、设置 MAC 地址及擦除/烧录操作*

---

### 4.5 复位运行

烧录完成后：
1. 点击工具中的 **`Disconnect`**（或关闭串口），释放串口占用；
2. 对模组进行一次**断电重新上电**（拔插一次 `VDD` 或 `GND`），模组即可退出烧录模式并开始运行新烧录的固件。

---

## 五、Linux 命令行串口烧录（免 PhyPlusKit）

Linux 开发环境无需切换到 Windows，可使用仓库内置的 [`tools/gcc_build/tools/flash_phy6222.py`](../tools/gcc_build/tools/flash_phy6222.py)（与根 `Makefile` 的 `make flash` / `make monitor` / `make chipinfo` 联动）完成 **编译 → 烧录 → 看日志** 闭环。硬件接线与 **2.2 节**完全一致（3.3V、`TXD↔RXD` 交叉、共地）。

### 5.1 环境准备

```bash
pip install pyserial
# 若提示 /dev/ttyUSB0 权限不足，可将当前用户加入 dialout 组后重新登录：
sudo usermod -aG dialout $USER
```

### 5.2 一键编译并烧录

```bash
# 1) PhyPlus 原厂 OTA 示例（直接烧录 build/low_power_adv_merged.hexf）
make flash DEMO=low_power_adv PORT=/dev/ttyUSB0

# 2) SLB OTA 示例（自动编译并合入 slboot + App 一次烧录）
make flash DEMO=slb_ota PORT=/dev/ttyUSB0
make flash DEMO=multiconn PORT=/dev/ttyUSB0

# 3) 独立应用示例（自动生成 0x11002000 引导头并烧录）
make flash DEMO=periph_uart_tput PORT=/dev/ttyUSB0

# 4) 烧录完成后打开串口日志监视器（自动匹配该例程默认波特率）
make monitor DEMO=low_power_adv PORT=/dev/ttyUSB0

# 5) 仅检测芯片版本与 Flash ID
make chipinfo PORT=/dev/ttyUSB0
```

操作流程：
1. 执行命令后终端提示 `Sending UXTDWU... Please power-cycle or press RESET on the PB-03 module now.`；
2. 拔插一次模组 `VDD`/`GND`（或按复位键），脚本自动捕获 `cmd>>:`、读取芯片/Flash ID、擦除目标扇区、写入并校验所有分块，最后发送 `reset` 启动固件；
3. **默认保护出厂参数**：脚本自动解锁 Flash 并按 4 KB 扇区擦除，**不会触碰 `0x11004000` 处的出厂 MAC 地址、RF 频偏与晶振负载电容校准值**；如需整片 512 KB 擦除，可附加 `ERASE_ALL=1`（或 `--erase-all`）。

---

## 六、常见问题（FAQ）

### Q1：模块无法进入烧录模式（一直打印 `UART TX ASCII: UXTDWU`，始终不出现 `cmd>>:`）

**可能原因与排查方法：**
1. **供电不足**：不同厂家 USB 转 TTL 模块的 3.3V 引脚输出电流能力差异较大，部分转接板无法满足模组瞬间启动电流。**建议使用外部 3.3V DC 直流稳压电源给模组供电，同时将外部电源的 `GND` 与 USB 转 TTL 的 `GND` 共地连接。**
2. **串口线序接反或接触不良**：确认 USB 转 TTL 的 `TXD` 接模组 `RXD`，`RXD` 接模组 `TXD`，并检查杜邦线是否松动。
3. **复位时机不对**：必须先在 `PhyPlusKit` 中选好 `UXTDWU` 并点击 `Connect`（观察到 Log 正在连续打印 `UXTDWU`），**然后再拔插模组 `GND`/`VDD` 进行上电复位**。
4. **波特率选项错误**：确认 `Baud Rate` 选择的是 `UXTDWU` 而非 `115200` 等固定波特率。

### Q2：固件烧录到一半无响应或报错超时

**可能原因与排查方法：**
1. **供电不足**：写 Flash 期间功耗较高，请参考 **Q1** 改用外部 3.3V 直流稳压电源供电并共地。
2. **超时时间过短或线材干扰**：可适当调大界面顶部的 `Timeout` 参数（默认 `4000` ms），缩短杜邦线长度并确保接触牢靠。

### Q3：软件中找不到串口或提示串口打开失败

**可能原因与排查方法：**
1. **驱动未安装或异常**：检查是否已正确安装 USB 转 TTL 芯片驱动（FT232 / CH340 / CP2102 等），在 Windows 设备管理器中确认已出现对应 `COM` 口。
2. **串口被占用**：检查串口是否正被串口调试助手、Keil、Putty 或另一个 `PhyPlusKit` 窗口占用，关闭占用程序后重试。

### Q4：烧录提示成功，但模组上电后没有运行新程序

**可能原因与排查方法：**
1. **未重新上电退出烧录模式**：烧录完成后需断电重连一次 `VDD`/`GND` 使芯片正常启动。
2. **缺少 Bootloader（针对 SLB OTA 固件）**：如果烧录的是 `multiconn` 或 `slb_ota` 等依赖 `slboot` 的应用固件，请确认已烧录 `slboot` 或使用包含 `slboot` 的合并固件。

---

## 七、相关文档

- SDK 总览与构建说明：[README.zh-CN.md](../README.zh-CN.md)
- AI-Thinker 示例与 OTA 选型总览：[example/ai-thinker-demo/README.zh-CN.md](../example/ai-thinker-demo/README.zh-CN.md)
- Linux GCC 构建与烧录框架：[tools/gcc_build/README.md](../tools/gcc_build/README.md)
- SLB Bootloader 分区与烧录顺序：[example/ai-thinker-demo/slboot/README.zh-CN.md](../example/ai-thinker-demo/slboot/README.zh-CN.md)
