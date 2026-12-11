<div align="center">

# 低功耗广播示例 —— low_power_adv

</div>

[![English](https://img.shields.io/badge/English-README-blue)](README.md)

| 项目       | 说明                                                     |
|------------|----------------------------------------------------------|
| 适用 SDK   | PHY62XX_SDK_3.1.5（PHY6222 / PHY6252，PB-03 模块）       |
| 示例目录   | `example/ai-thinker-demo/low_power_adv`                  |
| 工程文件   | `low_power_adv/low_power_adv.uvprojx`（Keil MDK5）<br>`low_power_adv/Makefile`（Linux GCC） |
| 基础例程   | `example/ble_peripheral/simpleBlePeripheral`             |
| 构建方式   | Keil MDK5 + Linux GCC（`arm-none-eabi-gcc`，已实板验证 OTA） |

---

## 一、示例概述

本示例基于 SDK 官方 `simpleBlePeripheral`，只保留**低功耗广播**相关功能：

- 设备作为 **Peripheral** 可连接广播（`LL_ADV_CONNECTABLE_UNDIRECTED_EVT`），
  广播间隔沿用原例程默认 `800 × 625µs = 500ms`；
- 广播/连接间隙由 Link Layer 自动进入睡眠（`CFG_SLEEP_MODE=PWR_MODE_SLEEP`）；
- 通过 **BLE 写 SimpleProfile CHAR5** 软件开关低功耗：
  - 写 `07 00` → `hal_pwrmgr_lock(MOD_USR1)`，禁止睡眠（电流升高）；
  - 写 `07 01` → `hal_pwrmgr_unlock(MOD_USR1)`，允许睡眠（电流降低）；
- 注册 **AI-Thinker Device Information Service**（型号 / 版本号）；
- 注册 **PhyPlus OTA Service**（`0x5833FF01`）；
- **不包含**安信可 BLE UART 透传服务。

---

## 二、硬件与引脚

| 功能 | 引脚 | 说明 |
|------|------|------|
| LOG UART | P9 = TX，P10 = RX | `1000000 8N1`（1M），日志与调试输出 |
| SWD | P02 / P03 | 下载与调试 |
| 供电 | 3.3V | 建议用外部稳压源或电流表串入 VCC 测电流 |

> 本示例**不使用按键驱动**：`components/driver/key/key.c` 虽然参与编译，但
> `key_init()` 不会被调用，因此 `MOD_USR1` 完全留给低功耗开关使用。
> 如果后续要加按键，请不要直接调用 `key_init()`（它同样占用 `MOD_USR1`）。

---

## 三、GATT 服务

| # | 服务 | UUID | 说明 |
|---|------|------|------|
| 1 | Generic Access | `0x1800` | 设备名 `AI-Thinker-LP` |
| 2 | Generic Attribute | `0x1801` | Service Changed |
| 3 | Device Information | `0x180A` | 见下表 |
| 4 | PhyPlus OTA | `0x5833FF01` | Char1 `0x5833FF02` Write（命令），Char2 `0x5833FF03` Notify（响应） |
| 5 | SimpleProfile | `0xFFF0` | CHAR5 `0xFFF5` Read/Write/WriteNoRsp，低功耗开关控制通道 |

### Device Information Service 内容

| 字段 | 值 |
|------|-----|
| Manufacturer Name | `AI-Thinker` |
| Model Number | `PB-03F` |
| Serial Number | 本机 MAC（12 个十六进制字符，运行时填入） |
| Firmware Revision | `FIR-V1.0` |
| Hardware Revision | `V1.0` |
| Software Revision | `SDK-V3.1.5` |
| System ID | 由本机 MAC 派生 |
| PnP ID / 11073 | 保持 SDK 默认 |

> DevInfo 的字符串在 SDK 原文件里是 `static const`，运行时无法修改。
> 因此本示例把 DevInfo 复制到 `source/user_define/ai_devinfo.c` 并改成上表的值，
> **不修改** `components/profiles/DevInfo/`。

### OTA 服务说明

本示例启用的是 **PhyPlus OTA Service**（工程 Define `PHY_OTA_ENABLE`），
与 `slb_ota` 示例使用的 SLB/PPSP 是两套不同方案。OTA 服务本身只提供
命令/响应通道；真正完成固件升级还需要匹配的 OTA bootloader 与 Flash 分区。
如果只是演示低功耗，可以不使用该服务。

---

## 四、广播数据

### 4.1 广播包（ADV_IND）

| 字段 | 内容 |
|------|------|
| Flags（`0x01`） | `0x06`（LE General Discoverable + BR/EDR Not Supported） |
| 16-bit Service UUID（`0x03`） | `0xFFF0`（SimpleProfile） |
| Manufacturer Specific（`0xFF`） | 见下 |

厂商数据（`0xFF`）格式：

```
[len=0x08][0xFF][company_id_lo=0xFF][company_id_hi=0xFF]
[payload_version=0x01][device_type=0x01]['L']['P'][lp_state]
```

- `company_id` 目前使用 `0xFFFF` 占位；量产时请替换为安信可分配的 SIG Company ID；
- `payload_version`：厂商数据版本，当前 `0x01`；
- `device_type`：`0x01` 表示低功耗广播 demo；
- `'L' 'P'`：低功耗（Low Power）签名；
- `lp_state`：`0x01` = 低功耗 ON（允许睡眠），`0x00` = OFF（禁止睡眠）。
  通过 CHAR5 切换时，该字节会同步更新并调用 `GAPRole_SetParameter(GAPROLE_ADVERT_DATA, ...)`。

### 4.2 扫描响应（SCAN_RSP）

| 字段 | 内容 |
|------|------|
| Complete Local Name（`0x09`） | `AI-Thinker-LP` |
| Slave Connection Interval Range（`0x12`） | `simpleBlePeripheral` 默认值（30ms ~ 1s） |
| TX Power Level（`0x0A`） | `-2 dBm`（对应 `main.c` 的 `RF_PHY_TX_POWER_N2DBM`） |

> 如果修改 `main.c` 中的 `g_rfPhyTxPower`，请同步修改
> `simpleBLEPeripheral.c` 中的 `LP_ADV_TX_POWER_DBM`，保证扫描响应中的
> TX Power 字段与实际广播功率一致。

---

## 五、低功耗开关

### 5.1 原理

SDK 电源管理器用一个模块锁列表决定是否允许睡眠：

| 状态 | 调用 | Link Layer | 平均电流 |
|------|------|------------|----------|
| 低功耗 ON | `hal_pwrmgr_unlock(MOD_USR1)` | 广播/连接间隙可睡眠 | 低 |
| 低功耗 OFF | `hal_pwrmgr_lock(MOD_USR1)` | 保持唤醒 | 高 |

上电默认 **低功耗 ON**，由 `LOW_POWER_DEFAULT_ON`（默认 `1`）控制。
实现集中在 `source/user_define/low_power.c`，应用层只需要调用
`low_power_set()` / `low_power_is_enabled()`。

### 5.2 BLE 控制

使用 nRF Connect、LightBlue 或任意 BLE 调试工具：

1. 扫描并连接 `AI-Thinker-LP`；
2. 找到服务 `0xFFF0`，特征 `0xFFF5`（CHAR5）；
3. 写入 2 字节：

| 写入值 | 效果 |
|--------|------|
| `07 00` | 关闭低功耗：`hal_pwrmgr_lock(MOD_USR1)`，芯片保持唤醒 |
| `07 01` | 开启低功耗：`hal_pwrmgr_unlock(MOD_USR1)`，允许睡眠 |

写入后串口会打印：

```
[LP] ON, sleep allowed
或
[LP] OFF, sleep blocked
```

> 读 CHAR5 返回最近一次写入的命令（上电默认 `07 01`）。
> 切换只影响睡眠，不改变广播间隔/广播类型；如需更低电流，可自行把
> `simpleBLEPeripheral.c` 中的 `advInt` 从 `800` 调大。

### 5.3 电流测量建议

1. 先连接手机，写 `07 00` 或 `07 01`；
2. **断开手机**，让设备处于纯广播状态；
3. 用电流表/功耗分析仪测量 VCC 平均电流；
4. 对比两种状态的电流差异；
5. 需要再次切换时重新连接即可（连接事件会正常唤醒设备）。

### 5.4 使用其他硬件外设前必须先关低功耗

> **实测问题**：低功耗 ON 时直接初始化/使用其他硬件外设（UART、SPI、I2C、PWM、ADC 等），
> 可能导致 BLE 无法正常广播/连接。使用外设前请先禁止睡眠。
>
> **GPIO 中断例外**：GPIO 中断可以使用，也可以在 GPIO 中断里直接调用
> `hal_pwrmgr_lock(MOD_USR1)` 禁用休眠（中断里不要打印日志）；需要恢复低功耗时，
> 在任务上下文调用 `low_power_release_peripheral()` / `low_power_set(TRUE)`。

推荐流程：

```c
bool was_on = low_power_acquire_peripheral();   /* 先 hal_pwrmgr_lock(MOD_USR1) */
/* 初始化 / 使用 UART、SPI、I2C、PWM、ADC ... */
low_power_release_peripheral(was_on);           /* 用完恢复原来的低功耗状态 */
```

- `low_power_acquire_peripheral()`：如果低功耗正在开启，会先关掉并返回 `TRUE`；
- `low_power_release_peripheral(was_on)`：根据返回值决定是否重新开启低功耗；
- 休眠/唤醒回调已经在 `low_power.c` 注册：`low_power_sleep_handler()` / `low_power_wakeup_handler()`。
  可以在这两个回调里保存/恢复外设状态，但**不要阻塞、不要在休眠回调里开启新外设**；
- `low_power_is_sleeping()` 可查询模块是否处于睡眠回调状态，主要用于调试；
  真正使用外设前，请以 `low_power_is_enabled()` / `low_power_acquire_peripheral()` 为准；
- **GPIO 中断例外**：GPIO 中断可以使用。在 GPIO 中断里可以直接调用
  `hal_pwrmgr_lock(MOD_USR1)` 禁用休眠（中断上下文不要打印日志）；恢复低功耗请在
  任务上下文调用 `low_power_set(TRUE)` / `low_power_release_peripheral()`。

---

## 六、编译

### Keil MDK5

打开 `low_power_adv.uvprojx`，编译输出：

- `Objects/low_power_adv.axf`
- `Objects/low_power_adv.hex`（工程 `CreateHexFile=1`）

关键宏（工程 Define）：

| 宏 | 值 | 说明 |
|----|-----|------|
| `CFG_SLEEP_MODE` | `PWR_MODE_SLEEP` | 必须开启，否则 `MOD_USR1` 开关无效 |
| `PHY_OTA_ENABLE` | 已定义 | 注册 PhyPlus OTA Service |
| `MAX_NUM_LL_CONN` | `1` | 单连接 |
| `MTU_SIZE` | `247` | 最大 ATT MTU |

### Linux GCC（`arm-none-eabi-gcc`）

基于仓库共享的 `tools/gcc_build/` 模块化构建框架（与 `low_power_adv.uvprojx` 和 `scatter_load.sct` 1:1 对齐）：

```bash
cd example/ai-thinker-demo/low_power_adv
make -j                   # 或在仓库根目录执行：make DEMO=low_power_adv -j
```

构建产物（输出至 `build/`，已被 `.gitignore` 忽略）：

- `build/low_power_adv.hex`：Keil 规范多段 Intel HEX
- `build/low_power_adv.hex16`：≤16 KB 分块的原厂 PhyPlus BLE OTA 升级包
- `build/low_power_adv_merged.hexf`：含 `PB-03_v315_otaboot.hex` 的整包单文件烧录镜像（已实板验证 OTA 通过）

---

## 七、烧录与验证

### 7.1 串口日志

LOG 已经开启：

- UART：**UART0，P9 = TX，P10 = RX，1000000 8N1（1M）**；
- 工程 Define：`DEBUG_INFO=1`；
- `main.c` 的 `hal_init()` 调用 `LOG_INIT()`（`dbg_printf_init()`）。

接线时只需要把模块 **P9 接到 USB-TTL 的 RX**，并共地；P10 在本 demo 中没有命令解析，不接也可以。

上电/连接后可看到类似日志：

```
[GAP] device name: AI-Thinker-LP, MAC: 0x...
[GAP] STARTED, low power ON
[GAP] ADVERTISING, low power ON
[GAP] connected: handle=0, interval=...
[GAP] CONNECTED, low power ON
[WRT_ATT] 07
[LP] OFF, sleep blocked
```

说明：

- `[GAP]` 行是蓝牙状态：`INIT / STARTED / ADVERTISING / CONNECTED / WAITING / ERROR`，并附带当前低功耗状态；
- `[LP]` 行是 CHAR5 写 `07 00/07 01` 后的开关结果；
- 低功耗 ON 时芯片在广播/连接间隙睡眠，日志只会在 BLE 事件唤醒时出现，**不是串口故障**；需要持续观察时先连接手机并写 `07 00` 关闭低功耗；
- P10 作为 UART RX **不能**把芯片从睡眠唤醒，本 demo 也没有串口命令解析。

1. 使用 PHY62xx 下载工具烧录 `Objects/low_power_adv.hex`；
2. 串口（P9/P10，**1000000 8N1**）观察启动日志；
3. 手机扫描，应看到 `AI-Thinker-LP`；
4. 连接后检查：
   - Device Information 服务中的厂商/型号/版本号；
   - OTA 服务 `0x5833FF01`（如不使用可忽略）；
   - SimpleProfile `0xFFF0` 的 CHAR5；
5. 写 `07 00`，日志出现 `[LP] OFF`，断开手机后电流升高；
6. 重新连接，写 `07 01`，日志出现 `[LP] ON`，断开手机后电流降低；
7. 低功耗状态下重新连接，确认睡眠不影响可连接广播。

---

## 八、与 simpleBlePeripheral 的差异

| 文件 | 改动 |
|------|------|
| `source/simpleBLEPeripheral.c` | 设备名改为 `AI-Thinker-LP`；自定义广播包（Flags + `0xFFF0` + `0xFF` 厂商数据）；扫描响应放名字/TX Power；调用 `AiDevInfo_AddService()`；CHAR5 新增 `0x07` 命令；移除 iBeacon 广播数据与 `updateAdvData()` |
| `source/user_define/low_power.c/.h` | 新增：`MOD_USR1` 注册（含 sleep/wakeup 回调）、lock/unlock、状态查询、外设使用辅助接口 |
| `source/user_define/ai_devinfo.c/.h` | 新增：DevInfo 本地副本，写入安信可型号/版本 |
| `source/OSAL_SimpleBLEPeripheral.c` | 移除未使用的 `halPeripheral.h` 引用 |
| `low_power_adv.uvprojx` | 输出名改为 `low_power_adv`；增加 `PHY_OTA_ENABLE`、`user_define` 源文件与 include 路径 |
| `scatter_load.sct` | 把 `ota_app_service.o` 放入 XIP 区 |

---

## 九、注意事项

1. **`CFG_SLEEP_MODE` 必须是 `PWR_MODE_SLEEP`**。`low_power.c` 在编译时会检查，
   如果不是会给出 `#warning`；此时 `MOD_USR1` 的 lock/unlock 不会产生睡眠差异。
2. **不要调用 `key_init()`**。SDK 按键驱动同样使用 `MOD_USR1`，按键释放时的
   unlock 会覆盖“低功耗 OFF”状态。需要按键时请改用 `MOD_USR2` 或自行实现 GPIO 按键。
3. **UART 不能从睡眠中唤醒**。低功耗 ON 时，物理 UART RX 收到的数据会丢失；
   控制入口请使用 BLE 写 CHAR5。连接状态下 BLE 连接事件会正常唤醒设备。
4. **OTA 服务 ≠ SLB OTA**。本示例注册的是 PhyPlus OTA Service，实际升级需要
   匹配的 bootloader/分区；不要与 `slb_ota`/`slboot` 的分区布局混用。
5. **厂商数据 Company ID 为占位值 `0xFFFF`**，量产前请替换为安信可分配的 SIG ID。
6. 低功耗开关只控制睡眠，不改变广播间隔、广播类型或发射功率；需要更低电流时
   自行调整 `advInt` 或 TX Power。
7. **低功耗 ON 时禁止使用其他硬件外设**（GPIO 中断除外，见 5.4）。先调用
   `low_power_acquire_peripheral()` 禁止睡眠，外设用完后调用
   `low_power_release_peripheral()` 恢复，否则容易出现 BLE 连不上/广播异常。
8. `LP_ADV_TX_POWER_DBM` 必须与 `main.c` 中 `g_rfPhyTxPower` 的标称值一致。
