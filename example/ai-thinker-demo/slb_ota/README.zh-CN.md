<div align="center">

# SLB OTA 应用示例 —— slb_ota

</div>

[![English](https://img.shields.io/badge/English-README-blue)](README.md)

| 项目       | 说明                                                     |
|------------|----------------------------------------------------------|
| 适用 SDK   | PHY62XX_SDK_3.1.5（PHY6222 / PHY6252，PB-03 模块）       |
| 示例目录   | `example/ai-thinker-demo/slb_ota`                        |
| 工程文件   | `slb_ota.uvprojx`（Keil MDK5）<br>`Makefile`（Linux GCC，推荐；原厂遗留 `gcc/` 仅作参考） |
| 配套示例   | [`../slboot`](../slboot/README.zh-CN.md)（SLB bootloader）       |

---

## 一、示例概述

本示例基于 SDK 官方 `simpleBlePeripheral`，演示**基于 SLB（Smart Low-power Bootloader）的 OTA 升级**：

- 设备作为 **Peripheral** 广播（单连接，`MAX_NUM_LL_CONN=1`）；
- 开启 `PHY_OTA_ENABLE`（Keil 工程默认开启），GATT 中注册 **PPSP 服务**（UUID `0xFEB3`），供手机端 PPSP OTA 工具下发固件；
- 注册 PPSP 的 reset 回调：手机发送完固件后下发传输完成校验命令 **`COMP_ISSU`（`0x25`）**，设备对交换区整包计算 CRC16-CCITT-FALSE 并回复 `COMP_RESP`（`0x26`）；校验通过后写入 `"OTAF"` 标记并**自动触发** reset 回调（`ppsp_impl_reset_appCb()`），启动 **3 秒**延时（`SLB_OTA_ENDED_EVT`），延时到后调用 `hal_system_soft_reset()`；
- 复位后由 **slboot** 检查 Flash 交换区（`0x11055000`），把新镜像搬移到运行区并跳转执行。

与 SDK 原版 `simpleBlePeripheral` 相比，AI-Thinker 做的 OTA 接入改动如下：

| 位置 | 改动 |
|------|------|
| `source/simpleBLEPeripheral.c` | `SimpleBLEPeripheral_Init()` 注释 `ota_app_AddService()`，改用 `ppsp_serv_add_serv(PPSP_SERV_CFGS_SERV_FEB3_MASK)` 并通过 `ppsp_impl_reg_serv_appl()` 注册回调；新增 `ppsp_impl_reset_appCb()` 启动 3s 定时器 `SLB_OTA_ENDED_EVT`，事件处理中调用 `hal_system_soft_reset()` |
| `source/simpleBLEPeripheral.h` | 新增 `#define SLB_OTA_ENDED_EVT 0x0040`（注意与 `OBSERVER_CFG` 下的 `SBP_ENABLE_SCAN_EVT` 共用 bit `0x0040`） |
| `scatter_load.sct` | 将 `ppsp_impl.o(+RO)` 放入 `ER_ROM_XIP` 段 |
| `slb_ota.uvprojx` | 输出名改为 `slb_ota`；定义 `PHY_OTA_ENABLE`；增加 `components/profiles/ppsp` 头文件路径与 `OTA` 源码组（`ppsp_impl.c`、`ppsp_serv.c`） |
| `ram.ini` / `ram_xip.ini` | 更新调试加载目标为 `slb_ota.axf` / `slb_ota.hexf` |

其余代码（广播、连接参数、SimpleProfile 等）保持原厂示例默认值。

---

## 二、GATT 服务

| # | 服务 | UUID | 说明 |
|---|------|------|------|
| 1 | Generic Access | GAP（`GGS_AddService`） | 设备名 / Appearance |
| 2 | Generic Attribute | GATT（`GATTServApp_AddService`） | Service Changed |
| 3 | **PPSP** | `0xFEB3` | 特征 `0xFED4` ~ `0xFED8`，OTA 数据通道 |
| 4 | SimpleProfile | `0xFFF0` | 特征 **`0xFFF4` ~ `0xFFF7`**（`CHAR4` 功率、`CHAR5` reset/控制、`CHAR6` 通知、`CHAR7` `WT_NO_RSP`）；`CHAR1` ~ `CHAR3`（`0xFFF1` ~ `0xFFF3`）默认被 `#if 0` 屏蔽 |

> - `DevInfo_AddService()` 被注释，**未注册 Device Information Service**。
> - 工程中仍编译了 `components/profiles/ota_app/ota_app_service.c`，但 `ota_app_AddService()` 未被调用。
> - ATT MTU 最大 **247**（工程 Define `MTU_SIZE=247`）。

---

## 三、设备名、广播与硬件配置

- **设备名模板**：`BUMBLE- -XXXXXXXX`，其中 `XXXXXXXX` 在 `GAPROLE_STARTED` 时由本机 MAC 的后 4 字节填充（`simpleBLEPeripheral.c` 中初值为 `"BUMBLE- -FFFFFF "`，从下标 9 覆盖 8 字节）；
- **广播包（`advertData`）**：沿用原厂 Apple iBeacon 广播包，设备名放在扫描响应 `scanRspData` 中；
- **广播间隔**：`advInt = 800`（单位 625µs，精确为 **500ms**），在 `GAPROLE_STARTED` 后由 `SBP_RESET_ADV_EVT` 使能；
- **低功耗**：`CFG_SLEEP_MODE=PWR_MODE_SLEEP`（Keil 工程与本目录 `Makefile` 默认均开启 `SLEEP=1`，可按需 `make SLEEP=0` 关闭）；
- **硬件 / 串口 / 看门狗 / DTM**：
  - 调试日志串口：**UART0（`P09` = TX，`P10` = RX，波特率 `115200 8N1`）**，`DEBUG_INFO=1`；
  - 看门狗：`main.c` 中使能了 2 秒看门狗 `watchdog_config(WDG_2S)`；
  - **RF 直测模式（DTM）**：`main.c` 上电检测 `if (hal_gpio_read(P20) == 1)` 会直接进入 `rf_phy_direct_test()`，正常启动请勿将 **`P20` 上电拉高**。

---

## 四、内存与 Flash 分区布局

### 4.1 Keil 内存布局（`scatter_load.sct`）

地址以 `scatter_load.sct` 为准（SLB 方案固定布局，**不要随意修改**）：

| 区域 | 介质 | 起始地址 | 大小 | 说明 |
|------|------|----------|------|------|
| `JUMP_TABLE` | SRAM | `0x1FFF0000` | `0x400` | 跳转表 |
| `GOLBAL_CONFIG` | SRAM | `0x1FFF0400` | `0x400` | 全局配置（原厂 `.sct` 原始拼写） |
| `ER_IROM1`（App） | SRAM | `0x1FFF1838` | `0x0E7C8` | 应用主体 |
| `ER_IROM2` | SRAM | `0x1FFFC000` | `0x4000` | RF DTM / 直测代码区（`rf_phy_dtm*`、`rf_phy_direct_*`，位于 `LR_IROM1` 高端 16KB） |
| `ER_ROM_XIP` | Flash XIP | `0x11020000` | `0x20000` | XIP 代码段（`128KB`，含 `ppsp_impl.o`） |

### 4.2 512 KB Single-Bank SLB Flash 分区

| Flash 地址范围 | 大小 | 宏/分区 | 说明 |
|----------------|------|---------|------|
| `0x11002000`–`0x11002FFF` | `4 KB` | `OTAF_1st_BOOTINFO_ADDR` | 一级引导信息 |
| `0x11003000`–`0x11003FFF` | `4 KB` | `OTAF_2nd_BOOTINFO_ADDR` | 二级引导信息 / 应用分区表（`0x11003FF0` 为 FastBoot 魔数） |
| `0x11011000`–`0x1101FFFF` | `60 KB` | `OTAF_APP_BANK_0_ADDR` | 应用 SRAM 分区存储区 |
| `0x11020000`–`0x1103FFFF` | `128 KB` | 应用 XIP 区 | 应用 XIP 代码段（`ER_ROM_XIP`，Keil 与 Linux GCC 一致） |
| `0x11055000`–`0x1107FFFF` | `172 KB`（`0x2B000`） | `SLB_EXCH_AREA_BASE` | PPSP OTA Flash 交换区（`PPSP_IMPL_CFGS_PROG_ADDR_BGNS`） |

### 4.3 Linux GCC 内存布局

本目录推荐使用的 `Makefile` 基于 `tools/gcc_build/linker/phy6222_app.ld.S`，与 `scatter_load.sct` 1:1 对齐（向量表 `0x1FFF1838`、`ER_IROM2` `0x1FFFC000`、128 KB `ER_ROM_XIP` `0x11020000`）。原厂遗留的 `gcc/sbp.ld`（仅作参考）采用旧的 180 KB Flash / `0x1FFF1880` SRAM 布局。

> 升级前请确认目标芯片容量、应用起始地址与 [`../slboot`](../slboot/README.zh-CN.md) 的布局完全一致；三者中任意一项
> 不匹配，都会导致 slboot 搬移或跳转失败。

---

## 五、编译

### Keil MDK5

打开 `slb_ota.uvprojx`，编译输出：

- `Objects/slb_ota.axf`
- `Objects/slb_ota.hex`（工程 `CreateHexFile=1`）
- `bin/slb_ota.hex`（`fromelf --i32combined` 生成；注意 `fromelf.exe` **不会自动创建**缺失的 `bin/` 目录，若全新克隆仓库后无该目录，请先手动新建 `bin/` 再编译）
- `slb_ota.asm`（`fromelf` 生成的反汇编文件，位于工程根目录）

### Linux GCC（`arm-none-eabi-gcc`）

基于仓库共享的 `tools/gcc_build/` 框架（与 `slb_ota.uvprojx` / `scatter_load.sct` 1:1 对齐，默认开启 `PHY_OTA_ENABLE` 与 `CFG_SLEEP_MODE=PWR_MODE_SLEEP`）：

```bash
cd example/ai-thinker-demo/slb_ota
make -j                   # 或在仓库根目录执行：make DEMO=slb_ota -j
```

输出至 `build/`（已被 `.gitignore` 忽略）：

- `build/slb_ota.elf`、`build/slb_ota.map`
- `build/slb_ota.hex`（Keil 规范多段 Intel HEX；`Makefile` 已设置 `PACK_PHY_OTA := 0`，不会错误合入原厂 `PB-03_v315_otaboot.hex`）

> 在 Linux 下可直接一键合并 `slboot` 并串口烧录：`make flash PORT=/dev/ttyUSB0`（或仓库根目录 `make flash DEMO=slb_ota PORT=/dev/ttyUSB0`）。原厂遗留的 `gcc/Makefile` 仅保留作参考，请优先使用本目录根目录的 `Makefile`。

---

## 六、烧录与升级流程

1. **首次烧录**：先烧 [`../slboot`](../slboot/README.zh-CN.md)，再烧本应用（使用 PHY62xx 下载工具，按 SLB 分区烧录）。
2. **后续升级**：按以下流程自动完成
   ```
   手机 PPSP OTA 工具 ─► 连接设备 ─► 下发镜像写入交换区（0x11055000）
   → 手机发送 COMP_ISSU（0x25）→ 设备整包 CRC16 校验并回 COMP_RESP（0x26）
   → 写入 "OTAF" 标记并自动触发 reset 回调 → 3s 后软复位
   → slboot 检测到 "OTAF" 标记 → 搬移镜像 → 跳转新固件
   ```
3. 也可以参考 [`../multiconn/ota.py`](../multiconn/ota.py) 的打包方式（CRC16 + 按 `0x4000` 切分）生成 OTA 镜像。

---

## 七、目录结构

```
slb_ota/
├── main.c                     # 应用入口（UART0 @ 115200、WDG_2S、P20 DTM 检测）
├── source/
│   ├── simpleBLEPeripheral.c/.h   # 应用主逻辑（含 PPSP OTA 接入改动）
│   ├── SimpleBLEPeripheral_Main.c # 任务初始化
│   ├── halPeripheral.c/.h         # 原厂遗留文件（未加入 Keil/GCC 构建，未被调用）
│   ├── sbpProfile_ota.c/.h        # SimpleProfile（0xFFF0，实际启用 CHAR4~CHAR7）
│   └── OSAL_SimpleBLEPeripheral.c # OSAL 任务表
├── slb_ota.uvprojx            # Keil 工程
├── Makefile                   # Linux GCC 构建（推荐，基于 tools/gcc_build/）
├── gcc/                       # 原厂遗留 GCC 脚本（仅作参考）
├── scatter_load.sct           # 内存布局
├── ram.ini / ram_xip.ini      # 调试初始化脚本
├── readme.txt                 # 原厂空文件占位（保留）
└── RTE/Device/ARMCM0/         # 启动文件
```

---

## 八、注意事项

- 本示例的 OTA 协议由 SDK 的 **PPSP 服务**实现，手机端需使用支持 PPSP 的升级工具，普通 BLE 串口工具无法完成升级。
- 修改 `scatter_load.sct`、应用起始地址或分区大小时，必须同步修改 [`../slboot`](../slboot/README.zh-CN.md)，否则跳转 / 搬移会失败。
- 上电时请确保 `P20` 不为高电平，否则设备会进入 `rf_phy_direct_test()`（RF 直测模式）而不会正常广播。
- 如果只需要 UART 串口升级，请参考 [`../multiconn`](../multiconn/README.zh-CN.md) 的 `AT+UARTOTA` + `ota.py` 方案。
