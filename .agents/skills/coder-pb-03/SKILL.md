---
name: coder-pb-03
description: 安信可 PB-03 系列模组（PB-03 / PB-03F / PB-03M，奉加微 PHY6222 / PHY6252 芯片）嵌入式 BLE 开发指南。在 AiThinker-Open-BlueTooth-PB-03 仓库中开发或改造例程、编写 PhyPlus OSAL 事件/低功耗锁/BLE GATT/DLE/2M PHY 代码、使用 GPIO/UART/SPI/DMA/ADC/I2C/PWM/Timer/FS/SNV 外设驱动、接入模块化 Linux GCC 构建框架（tools/gcc_build）或同步 Keil MDK5、配置 64 KB SRAM 与 Retention 布局、选型与打包 PhyPlus 原厂 OTA 或 SLB OTA、使用 Linux UART ISP / Windows PhyPlusKit 烧录固件、以及排查 HardFault/看门狗/启动/ADC/Keil 与 GCC 兼容问题时使用。
---

# Ai-Thinker PB-03 系列开发指南（PHY6222 / PHY6252）

本 Skill 面向 **PHY62XX_SDK_3.1.5**（`AiThinker-Open-BlueTooth-PB-03` 仓库），目标芯片为奉加微 **PHY6222 / PHY6252**（ARM Cortex-M0，64 KB SRAM，512 KB Flash），支持 **Keil MDK5 (ARMCC V5.06)** 与 **Linux GCC (`arm-none-eabi-gcc`)** 双工具链。

---

## 一、产品与硬件速查

| 型号 / 开发板 | 芯片 | Flash / SRAM | 供电与电平 | 特点 / 说明 |
| :--- | :--- | :--- | :--- | :--- |
| **PB-03** / `PB-03-Kit` | PHY6252 / PHY6222 | 512 KB / 64 KB | **3.3V TTL（严禁 5V）** | 通用 BLE 模组（30 脚开发板） |
| **PB-03F** / `PB-03F-Kit` | PHY6252 / PHY6222 | 512 KB / 64 KB | **3.3V TTL（严禁 5V）** | 常用板载天线模组（30 脚开发板） |
| **PB-03M** / `PB-03M-Kit` | PHY6252 / PHY6222 | 512 KB / 64 KB | **3.3V TTL（严禁 5V）** | 小尺寸模组（20 脚开发板） |

### 关键特殊引脚（接线前必核）

| 引脚 | 默认/特殊功能 | 注意事项 |
| :--- | :--- | :--- |
| **`P9` / `P10`** | UART0 TX / RX + **ROM ISP 烧录口** | 烧录与默认 `LOG()` 串口（TX/RX 交叉接 USB-TTL，务必共地） |
| **`P2` / `P3`** | SWD 调试口（SWDIO / SWCLK） | 改作普通 GPIO/唤醒脚须先调 `hal_gpio_pin2pin3_control(pin, 1)` |
| **`P16` / `P17`** | 32.768 kHz 外部晶振 | 贴外部晶振时保持 `GPIO_FLOATING` |
| **`P20`** | ADC / **原厂上电 DTM 检测脚** | 原厂 `main.c` 上电读到高电平会卡死在 RF DTM 测试模式，切忌外部上拉 |
| **`P11/P14/P15/P20/P23/P24`** | 6 路单端 ADC 输入 | 仅支持 **0 ~ 3.3 V**（严禁负压或超压） |
| **`P31`** | 普通 GPIO31 | 外部 `board-pins` 的 `pb-03f-kit.md` 第 3 脚误标为 `GPIO11`，以官方规格书为准 |

---

## 二、与安信可通用 Skills 的协作边界 & 编码规范

本仓库配套外部安装 `Ai-Thinker-AIoT/skills` 中的 3 个通用 Skill（`ai-thinker-c-coding-standard`、`embedded-code-review`、`board-pins`），遵守以下边界：

1. **编码规范作用域**：`ai-thinker-c-coding-standard`（中文 Doxygen 函数头、`axk` 前缀、4 空格、K&R 大括号、120 列）**仅应用于 `example/ai-thinker-demo/*/source/user_define/` 下的新增或重构代码**；严禁为套用规范去修改 `components/`、`lib/`、`misc/` 或原厂模板骨架文件。新增函数默认使用中文 Doxygen 头：
   ```c
   /**
    * @brief 函数概述与作用
    *
    * @param[in]  param1  输入参数说明
    * @param[out] *param2 输出参数说明
    * @return     int     返回值说明（0: 成功, <0: 错误码）
    */
   ```
2. **调度模型（PhyPlus OSAL，非 FreeRTOS）**：PB-03 是 **OSAL 单线程协作式事件循环**，没有 FreeRTOS 多任务。执行 `embedded-code-review` 时跳过 FreeRTOS 章节，重点核对：OSAL 事件/ISR 不阻塞、ISR 与 Flash 擦写路径必须驻留 SRAM（不得放入 `XIP_OBJS`）、`SLEEP=1` 时 `_sram_end <= 0x1FFFC000`、`P20` 上电电平陷阱。
3. **引脚核对**：`board-pins` 仅作速查，接线或改引脚前务必对照本仓 `docs/` 与模组规格书二次复核。

---

## 三、仓库红线与目录约定

- **原厂目录只读**：`components/`、`lib/`、`misc/`、`_bld_script/` 以及 `example/` 下非 `ai-thinker-demo/` 目录**严禁修改**。提交前确认 `git diff --stat -- components lib misc` 为空（或运行 `./scripts/check-sdk-pristine.sh`）。
- **严格 3 层示例深度**：自研示例统一位于 `example/ai-thinker-demo/<demo>/`，**不得再向下嵌套**（否则 Keil `.uvprojx` 的 `..\..\..\components\...` 相对路径失效）。
- **低耦合分层**：自研业务代码集中放入 `example/ai-thinker-demo/<demo>/source/user_define/`；纯 C 状态机/协议解析尽量零 SDK 依赖，通过 `HOST_TEST_SRCS` 在 Linux 宿主机跑 ASan/UBSan 单测。
- **保留分段产物**：**严禁删除或忽略** `example/ai-thinker-demo/slboot/bin/` 下的 `ER_ROM_CODE`、`JUMP_TABLE`、`OTA_APP_LOADER`、`OTA_SECTOR`。
- **禁止提交构建产物**：`build/`、`Objects/`、`Listings/`、`*.axf`、`*.hex16`、`*.hexf`、`*.uvguix.*`、`__pycache__/`、`*.pyc`（仅 `tools/gcc_build/bootloader/PB-03_v315_otaboot.hex` 显式跟踪）。

---

## 四、现有 8 个官方示例速查

| 示例 | `BLE_ROLE` | `OTA_MODE` | 默认 `SLEEP` | 核心用途 / 选型参考 |
| :--- | :--- | :--- | :---: | :--- |
| `low_power_adv` | `peripheral` | `phy_ota` | `1` | 低功耗广播 + `MOD_USR1` 开关 + **PhyPlus 原厂 OTA**（产出 `.hex`/`.hex16`/`_merged.hexf`） |
| `periph_uart_tput` | `peripheral` | `none` | `0` | 单从机 BLE-UART 高吞吐透传（1 Mbaud UART TX DMA、DLE 251 + LE 2M，~81 kB/s 零丢包） |
| `periph_spi_bridge` | `peripheral` | `none` | `0` | BLE ↔ SPI0 从机透传（248 B 帧、P32 READY、4 KB 环、~100 kB/s 下行） |
| `spi_master_test` | `none` | `none` | `0` | 配合 `periph_spi_bridge` 的 SPI0 主机测试固件（非 BLE） |
| `ble_ping` | `multi` | `none` | `0` | 两板 BLE 应用层 RTT 时延测试（AT 调 CI / 1M/2M/Coded PHY / DLE） |
| `multiconn` | `multi` | `slb_ota` | `0` | BLE 主从一体（1 从 + 1 主）+ AT + 透传 + **UART Xmodem SLB OTA**（配合 `slboot`） |
| `slb_ota` | `peripheral` | `phy_ota`（`PACK_PHY_OTA=0`） | `1` | **BLE PPSP（`0xFEB3`）SLB OTA** 示例（配合 `slboot`，不捆绑原厂 otaboot） |
| `slboot` | `none` | `none` | `0` | SLB OTA Bootloader（检查 `0x11055000` 交换区、搬移镜像并跳转） |

---

## 五、环境搭建、双工具链编译与烧录

### 5.1 Linux GCC（推荐日常开发与自动化验证）

新 Linux 机器无需 `sudo` 安装工具链，直接运行一键脚本安装锁定版 Arm GNU Toolchain `14.2.rel1`（含 `newlib-nano`）：

```bash
# 首次环境搭建（支持离线包 --offline <dir_or_tarball> / 仅编译 --skip-pyserial）
./scripts/setup-linux-env.sh
make check-env

# 编译
make all-demos -j                                 # 全量编译全部 8 个示例
make DEMO=low_power_adv -j                        # 编译单个示例（支持 DEBUG=1 / SLEEP=0 / V=1）
make -C example/ai-thinker-demo/low_power_adv memreport  # 查看 SRAM / XIP 分段占用

# Linux UART ISP 烧录与日志（接线：3.3V、GND、P9=TX、P10=RX；按提示断电重上电触发 UXTDWU）
make chipinfo PORT=/dev/ttyUSB0                   # 读取芯片版本（如 6222M005）与 Flash ID
make flash DEMO=low_power_adv PORT=/dev/ttyUSB0   # 默认自动解锁 + 4 KB 扇区擦除，保留 0x11004000 MAC/校准
make flash DEMO=slb_ota PORT=/dev/ttyUSB0         # SLB 示例自动先编 slboot 并一次合刷
make monitor DEMO=low_power_adv PORT=/dev/ttyUSB0 # 按例程默认 MON_BAUD 打开串口监视器
make test-tools                                   # 运行主机工具单元测试
```

> **烧录前动作**：先枚举可用串口（`ls -l /dev/ttyUSB* /dev/ttyACM*`）让用户确认端口并关闭其他串口助手；**非必要勿加 `ERASE_ALL=1`**（全片 512 KB 擦除会清除 `0x11004000` 出厂 MAC 与 RF 校准值）。

### 5.2 Windows Keil MDK5 & PhyPlusKit

- 需安装 **Keil MDK5 + ARMCC V5.06（ARM Compiler 5）+ `ARM.CMSIS.5.8.0` Pack**，打开 `example/ai-thinker-demo/<demo>/<demo>.uvprojx` 编译（产物输出到 `Objects/`、`Listings/`，勿提交）。
- Windows 串口烧录使用 **PhyPlusKit**（选 `UXTDWU` → `Connect` → 断电重上电出现 `cmd>>:` → 选 `.hexf`/`.hex` → `Erase` → `Write`），完整图文指引见 `docs/PB-03F模组烧录指引.md`。

---

## 六、新增示例或接入 Linux GCC 的标准工作流

1. **目录与分层**：复制最相近官方示例到 `example/ai-thinker-demo/<my_demo>/`（保持 3 层深度），新增业务逻辑放入 `source/user_define/`，参考 `app_event.c` 解耦原厂 `simpleBLEPeripheral.c`。
2. **声明式 `Makefile`**（约 30~50 行，`include $(ROOT)/tools/gcc_build/mk/app.mk`）：
   ```makefile
   TARGET      := my_demo
   ROOT        := ../../..
   BLE_ROLE    := peripheral          # none | peripheral | central | multi
   OTA_MODE    := phy_ota             # none | phy_ota | slb_ota
   MON_BAUD    ?= 115200
   SLEEP       ?= 1                   # 1: 开启低功耗并强制校验 _sram_end <= 0x1FFFC000
   USE_FS      := 0
   DEBUG_INFO  ?= 1

   SDK_MODS    := clock gpio uart timer watchdog pwrmgr log flash osal_snv
   EXTRA_DEFS  := -DAPP_CFG=0 -DCFG_HCLK_DYNAMIC_CHANGE=0 -DDEF_GAPBOND_MGR_ENABLE=0
   APP_INCS    := -Isource -Isource/user_define
   APP_C_SRCS  := main.c source/OSAL_app.c source/app.c source/user_define/my_logic.c
   XIP_OBJS    := gattservapp.o gap.o gapbondmgr.o gapgattserver.o peripheral.o my_printf.o gpio.o

   # 可选：APP_STRICT_WARNINGS := 1 ；HOST_TEST_SRCS / HOST_TEST_INCS 启用 `make test`
   include $(ROOT)/tools/gcc_build/mk/app.mk
   ```
   > SLB OTA 示例须配 `FLASH_BOOT ?= ../slboot/build/slboot.hex`；若代码用 `PHY_OTA_ENABLE` 注册 PPSP（类似 `slb_ota`），还必须显式设 `PACK_PHY_OTA := 0`。
3. **注册与同步**：加入根目录 `Makefile` 的 `DEMOS`；若提供 Keil 工程，确保 `.uvprojx` 与 `scatter_load.sct` 同 `Makefile` 1:1 对齐；同步根目录与 `example/ai-thinker-demo/` 的 `.md` / `.zh-CN.md` / `.html` 及全部 HTML 侧边栏。
4. **提交前验证闭环**：
   ```bash
   make DEMO=<my_demo> -j && make -C example/ai-thinker-demo/<my_demo> memreport
   make all-demos -j && make test-tools
   git diff --stat -- components lib misc   # 必须为空（或运行 ./scripts/check-sdk-pristine.sh）
   git status --short                       # 确认无 build/、__pycache__/、*.pyc 等脏文件
   ```

---

## 七、深入参考手册（按需阅读）

| 参考文档 | 何时读取 |
| :--- | :--- |
| [references/osal-and-ble.md](./references/osal-and-ble.md) | 编写 OSAL 任务/事件/定时器、`app_event` 事件总线、`pwrmgr` 低功耗锁、自定义 GATT Service（小端 128-bit UUID）、DLE/2M/Coded PHY 调优与 `multi` 主从一体代码时 |
| [references/peripherals.md](./references/peripherals.md) | 编写 GPIO/中断/唤醒、UART/UART DMA、DMA 通道分配（CH0=2047B vs CH1~3=255B）、SPI、ADC、I2C、PWM、Timer5/6、以及 `osal_snv`/`hal_fs`/`hal_flash` 持久化代码时 |
| [references/gcc-build-and-memory.md](./references/gcc-build-and-memory.md) | 查阅全部 `SDK_MODS` 名称、排查 SRAM 溢出（`0x1FFFC000` Retention 边界）、调整 `HAS_ER_IROM2`/`XIP_OBJS`、理解 ARMCC `.lib` 规范化与 ROM 符号表原理时 |
| [references/ota-and-flashing.md](./references/ota-and-flashing.md) | 在 PhyPlus 原厂 OTA 与 SLB OTA 间选型、理解 `fixhex`/`hex16`/`hexf` 打包、排查 Linux UART ISP 烧录协议（`UXTDWU`/`AP_SPIF`/`fct>>:`）与出厂校准区保护时 |
| [references/pitfalls-and-hardware.md](./references/pitfalls-and-hardware.md) | 排查 Keil 看门狗/压缩 RW 故障、休眠关狗、`P20` DTM 陷阱、`JUMP_FUNCTION` 零改 SDK 接管中断与 ADC 抖动、**HardFault 崩溃日志定位**、`DEBUG_INFO` 日志分级、Keil/PhyPlusKit 排障与 GPG 推送时 |
