<div align="center">

# SLB OTA 应用示例 —— slb_ota

</div>

[![English](https://img.shields.io/badge/English-README-blue)](README.md)

| 项目       | 说明                                                     |
|------------|----------------------------------------------------------|
| 适用 SDK   | PHY62XX_SDK_3.1.5（PHY6222 / PHY6252，PB-03 模块）       |
| 示例目录   | `example/ai-thinker-demo/slb_ota`                        |
| 工程文件   | `slb_ota/slb_ota.uvprojx`（Keil MDK5）<br>`slb_ota/gcc/Makefile`（GCC） |
| 配套示例   | `example/ai-thinker-demo/slboot`（SLB bootloader）       |

---

## 一、示例概述

本示例基于 SDK 官方 `simpleBlePeripheral`，演示**基于 SLB（Smart Low-power Bootloader）的 OTA 升级**：

- 设备作为 **Peripheral** 广播（单连接，`MAX_NUM_LL_CONN=1`）；
- 开启 `PHY_OTA_ENABLE`，GATT 中注册 **PPSP 服务**（UUID `0xFEB3`），供手机端 PPSP OTA 工具下发固件；
- 注册 PPSP 的 reset 回调：OTA 结束后收到 reset 指令，启动 **3 秒**延时（`SLB_OTA_ENDED_EVT`），延时到后软复位；
- 复位后由 **slboot** 检查 Flash 交换区，把新镜像搬移到运行区并跳转执行。

与 SDK 原版相比，AI-Thinker 只做了 OTA 接入相关的改动，集中在
`source/simpleBLEPeripheral.c`：

| 位置 | 改动 |
|------|------|
| `SimpleBLEPeripheral_Init()` | `ota_app_AddService()` 注释掉，改为 `ppsp_serv_add_serv(PPSP_SERV_CFGS_SERV_FEB3_MASK)` |
| `SimpleBLEPeripheral_Init()` | 通过 `ppsp_impl_reg_serv_appl()` 注册 reset 回调 |
| 新增 `ppsp_impl_reset_appCb()` | 启动 3s 定时器 `SLB_OTA_ENDED_EVT` |
| 事件处理 | `SLB_OTA_ENDED_EVT` 到时调用 `hal_system_soft_reset()` |

其余代码（广播、连接参数、SimpleProfile 等）保持原厂示例默认值。

---

## 二、GATT 服务

| # | 服务 | UUID | 说明 |
|---|------|------|------|
| 1 | Generic Access | GAP（`GGS_AddService`） | 设备名 / Appearance |
| 2 | Generic Attribute | GATT（`GATTServApp_AddService`） | Service Changed |
| 3 | **PPSP** | `0xFEB3` | 特征 `0xFED4` ~ `0xFED8`，OTA 数据通道 |
| 4 | SimpleProfile | `0xFD50` | 特征 `0xFFF1` ~ `0xFFF6`（本示例用 `CHAR4` 功率、`CHAR5` reset、`CHAR6` 通知） |

> - `DevInfo_AddService()` 被注释，**未注册 Device Information Service**。
> - 工程中仍编译了 `components/profiles/ota_app/ota_app_service.c`，但 `ota_app_AddService()` 未被调用。
> - ATT MTU 最大 **247**（工程 Define `MTU_SIZE=247`）。

---

## 三、设备名与广播

- 设备名模板：`BUMBLE- -XXXXXXXX`，其中 `XXXXXXXX` 在 `GAPROLE_STARTED` 时由本机 MAC 的后 4 字节填充（`simpleBLEPeripheral.c` 中初值为 `"BUMBLE- -FFFFFF "`，从下标 9 覆盖 8 字节）；
- 广播间隔：`advInt = 800`（单位 625µs，约 500ms）；
- 广播在 `GAPROLE_STARTED` 后由 `SBP_RESET_ADV_EVT` 事件使能；
- 低功耗（Keil 工程）：`CFG_SLEEP_MODE=PWR_MODE_SLEEP`（注：GCC 构建默认继承 `components/gcc/components.cflags` 中的 `PWR_MODE_NO_SLEEP`）。

---

## 四、内存与 Flash 分区布局

地址以 `scatter_load.sct` 为准（SLB 方案固定布局，**不要随意修改**）：

| 区域 | 介质 | 起始地址 | 大小 | 说明 |
|------|------|----------|------|------|
| `JUMP_TABLE` | SRAM | `0x1FFF0000` | `0x400` | 跳转表 |
| `GOLBAL_CONFIG` | SRAM | `0x1FFF0400` | `0x400` | 全局配置（原厂 `.sct` 原始拼写） |
| `ER_IROM1`（App） | SRAM | `0x1FFF1838` | `0x0E7C8` | 应用主体 |
| `ER_IROM2` | SRAM | `0x1FFFC000` | `0x4000` | 附加区 |
| `ER_ROM_XIP` | Flash XIP | `0x11020000` | `0x20000` | XIP 代码段 |

> 升级前请确认目标芯片容量、应用起始地址与 `slboot` 的布局完全一致；三者中任意一项
> 不匹配，都会导致 slboot 搬移或跳转失败。

---

## 五、编译

### Keil MDK5

打开 `slb_ota.uvprojx`，编译输出：

- `Objects/slb_ota.axf`
- `Objects/slb_ota.hex`（工程 `CreateHexFile=1`）
- `bin/slb_ota.hex`（`fromelf --i32combined` 生成，`bin/` 目录由构建自动创建）
- `slb_ota.asm`（`fromelf` 生成的反汇编文件，位于工程根目录）

### GCC

```bash
cd gcc
make -j
```

输出 `gcc/output/sbp.elf`、`sbp.bin`、`sbp.ihex`。

> **注意（Keil 与 GCC 宏配置差异）**：当前 `gcc/Makefile` 定义的是 `-DPHY_SLB_OTA_ENABLE=1`，
> 未定义 `-DPHY_OTA_ENABLE`，而 `source/simpleBLEPeripheral.c` 中 PPSP 服务注册受 `#ifdef PHY_OTA_ENABLE`
> 控制；此外 `components/gcc/components.cflags` 默认使用 `PWR_MODE_NO_SLEEP`。如需用 GCC 构建完整
> PPSP OTA 示例，请补充 `-DPHY_OTA_ENABLE`（并按需调整 `CFG_SLEEP_MODE`），或优先使用 Keil 工程。

---

## 六、烧录与升级流程

1. **首次烧录**：先烧 `slboot`，再烧本应用（使用 PHY62xx 下载工具，按 SLB 分区烧录）。
2. **后续升级**：
   ```
   手机 PPSP OTA 工具 ─► 连接设备 ─► 下发镜像
   → 设备校验并写入交换区
   → 手机下发 reset
   → 设备 3s 后软复位
   → slboot 检测到 "OTAF" 标记 → 搬移镜像 → 跳转新固件
   ```
3. 也可以参考 `../multiconn/ota.py` 的打包方式（CRC16 + 按 `0x4000` 切分）生成 OTA 镜像。

---

## 七、目录结构

```
slb_ota/
├── main.c                     # 应用入口
├── source/
│   ├── simpleBLEPeripheral.c/.h   # 应用主逻辑（含 PPSP OTA 接入改动）
│   ├── SimpleBLEPeripheral_Main.c # 任务初始化
│   ├── halPeripheral.c/.h         # 外设初始化
│   ├── sbpProfile_ota.c/.h        # SimpleProfile
│   └── OSAL_SimpleBLEPeripheral.c # OSAL 任务表
├── slb_ota.uvprojx            # Keil 工程
├── gcc/                       # GCC 构建（Makefile、sbp.ld）
├── scatter_load.sct           # 内存布局
├── ram.ini / ram_xip.ini      # 调试初始化脚本
├── readme.txt                 # （原厂空文件，保留）
└── RTE/Device/ARMCM0/         # 启动文件
```

---

## 八、注意事项

- 本示例的 OTA 协议由 SDK 的 **PPSP 服务**实现，手机端需使用支持 PPSP 的升级工具，普通 BLE 串口工具无法完成升级。
- 修改 `scatter_load.sct`、应用起始地址或分区大小时，必须同步修改 `slboot`，否则跳转 / 搬移会失败。
- 如果只需要 UART 串口升级，请参考 `../multiconn` 的 `AT+UARTOTA` + `ota.py` 方案。
