---
name: coder-pb-03
description: 安信可 PB-03 系列模组（PB-03 / PB-03F / PB-03M，奉加微 PHY6222 / PHY6252 芯片）嵌入式 BLE 开发指南。在 AiThinker-Open-BlueTooth-PB-03 仓库中开发或改造例程、接入模块化 Linux GCC 编译框架（tools/gcc_build）、配置 64 KB SRAM 与 Retention 睡眠内存布局、选型与打包 PhyPlus 原厂 OTA 或 SLB OTA、使用 Linux UART ISP 烧录固件、以及排查看门狗/启动/ADC/BLE/Keil 与 GCC 兼容问题时使用。
---

# Ai-Thinker PB-03 系列开发指南（PHY6222 / PHY6252）

本 Skill 面向 **PHY62XX_SDK_3.1.5**（`AiThinker-Open-BlueTooth-PB-03` 仓库），目标硬件为奉加微 **PHY6222 / PHY6252**（ARM Cortex-M0，64 KB SRAM，512 KB Flash），支持 **Keil MDK5 (ARMCC V5.06)** 与 **Linux GCC (`arm-none-eabi-gcc`)** 双工具链开发。

---

## 一、与安信可通用 Skills 的协作边界

本仓库配套外部安装 `Ai-Thinker-AIoT/skills` 中的 3 个通用 Skill（`ai-thinker-c-coding-standard`、`embedded-code-review`、`board-pins`），在本仓库使用时遵守以下边界：

1. **编码规范作用域**：`ai-thinker-c-coding-standard`（中文 Doxygen 函数头、`axk` 前缀、4 空格、K&R、120 列）**仅作用于 `example/ai-thinker-demo/*/source/user_define/` 下的新增或重构代码**，严禁为套用规范去修改 `components/`、`lib/`、`misc/` 或原厂模板骨架文件。
2. **调度模型差异（非 FreeRTOS）**：PB-03 运行 **PhyPlus OSAL 单线程协作式事件循环**，没有 FreeRTOS 多任务。执行 `embedded-code-review` 时跳过 FreeRTOS 章节，改为重点审查：OSAL 事件/ISR 不阻塞、ISR 与 Flash 路径代码驻留 SRAM（不放 `XIP_OBJS`）、`SLEEP=1` 时 SRAM 不越界 `0x1FFFC000`、以及 `P20` 启动电平陷阱。
3. **引脚核对**：`board-pins`（`pb-03-kit` / `pb-03f-kit` / `pb-03m-kit`）仅作速查，接线或改引脚前务必对照本仓 `docs/` 与模组官方规格书复核（已知自动解析表 `pb-03f-kit.md` 第 3 脚 `P31` 误标为 `GPIO11`）。

---

## 二、仓库红线与目录约定

- **原厂目录只读**：`components/`、`lib/`、`misc/`、`_bld_script/` 以及 `example/` 下非 `ai-thinker-demo/` 目录**严禁修改**。任何改动提交前必须通过：
  ```bash
  ./scripts/check-sdk-pristine.sh
  ```
- **严格 3 层示例深度**：所有自研示例必须位于 `example/ai-thinker-demo/<demo>/`，**不得再向下嵌套**（否则 Keil 工程中的 `..\..\..\components\...` 相对路径全部失效）。
- **低耦合分层**：自研业务代码集中放入 `example/ai-thinker-demo/<demo>/source/user_define/`；尽量将纯 C 状态机/协议解析与 SDK/OSAL 解耦，并通过 `HOST_TEST_SRCS` 在 Linux 宿主机用 ASan/UBSan 跑单测。
- **保留分段产物**：**严禁删除或忽略** `example/ai-thinker-demo/slboot/bin/` 下的 `ER_ROM_CODE`、`JUMP_TABLE`、`OTA_APP_LOADER`、`OTA_SECTOR`。
- **禁止提交构建产物**：`build/`、`Objects/`、`Listings/`、`*.axf`、`*.hex16`、`*.hexf`、`*.uvguix.*`、`__pycache__/`、`*.pyc`（仅 `tools/gcc_build/bootloader/PB-03_v315_otaboot.hex` 显式跟踪）。

---

## 三、现有 8 个官方示例速查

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

## 四、Linux GCC 环境搭建、编译与烧录

### 4.1 首次搭建与环境自检

新 Linux 机器无需 `sudo` 安装工具链，直接运行锁定版（Arm GNU Toolchain `14.2.rel1`，含 `newlib-nano`）一键脚本：

```bash
./scripts/setup-linux-env.sh                      # 在线安装到 ~/.local/opt 并软链 ~/.local/bin + 自检
./scripts/setup-linux-env.sh --offline <目录/包>   # 离线/内网机器安装（支持 .tar.xz 与 pyserial .whl）
./scripts/setup-linux-env.sh --skip-pyserial      # 仅搭建纯编译环境
make check-env                                    # 随时检查编译与烧录依赖
```

> 关键依赖：`arm-none-eabi-gcc`（**必须含 `newlib-nano`**，Ubuntu 用 `apt` 时别漏 `libnewlib-arm-none-eabi`）、`make >= 4.2`（使用 `$(file <...)`）、`python3 >= 3.7`、`awk`；串口烧录另需 `pyserial` 与 `dialout`/`uucp` 组权限。

### 4.2 常用编译、烧录与验证命令

```bash
# 编译（仓库根目录）
make all-demos -j                                 # 全量编译全部 8 个示例
make DEMO=low_power_adv -j                        # 编译单个示例（支持 DEBUG=1 / SLEEP=0 / V=1）
make clean-all                                    # 清理全部示例 build/

# 示例目录内辅助目标（cd example/ai-thinker-demo/<demo>）
make memreport                                    # 查看各段内存占用（检查 SRAM / XIP 余量）
make asm                                          # 导出反汇编 build/<TARGET>.asm
make bins                                         # 导出分段裸 bin
make test                                         # 若定义了 HOST_TEST_SRCS，用主机 gcc + ASan/UBSan 跑单测

# Linux UART ISP 烧录与监视（接线：P9=TX, P10=RX, GND；按提示断电重上电或按 RESET 触发 UXTDWU 握手）
make chipinfo PORT=/dev/ttyUSB0                   # 握手并读取芯片版本（如 6222M005）与 Flash ID
make flash DEMO=low_power_adv PORT=/dev/ttyUSB0   # 烧录（默认自动解锁 + 4 KB 扇区擦除，保留 0x11004000 出厂 MAC/RF 校准）
make flash DEMO=slb_ota PORT=/dev/ttyUSB0         # SLB 示例自动先编 slboot 并一次合刷
make monitor DEMO=low_power_adv PORT=/dev/ttyUSB0 # 按示例默认 MON_BAUD 打开串口监视器

# 仓内主机工具与 SDK 完整性校验
make test-tools                                   # 运行 flash_phy6222.py 协议模拟与打包单元测试
./scripts/check-sdk-pristine.sh                   # 确认 components/、lib/、misc/ 零改动
```

> **烧录前动作**：执行 `make flash` 前先确认可用串口（`ls -l /dev/ttyUSB* /dev/ttyACM*`）并确保没有串口助手占用该端口；**非必要勿加 `ERASE_ALL=1`**（全片 512 KB 擦除会清除 `0x11004000` 出厂 MAC 与 RF 校准值）。

---

## 五、新增示例或接入 Linux GCC 的标准工作流

### 第 1 步：选择基线模板与目录结构

按目标场景复制最相近的官方示例到 `example/ai-thinker-demo/<my_demo>/`（保持 3 层深度），将新增业务代码全部放入 `source/user_define/`：

```text
example/ai-thinker-demo/<my_demo>/
├── main.c                  # 芯片时钟、外设初始化、hal_pwrmgr_RAM_retention、app_main()
├── Makefile                # 声明式 Linux GCC 入口（include ../../../tools/gcc_build/mk/app.mk）
├── <my_demo>.uvprojx       # （若需双端支持）Keil MDK5 工程，保持与 Makefile 宏/源文件 1:1 对齐
├── scatter_load.sct        # Keil 分散加载脚本
├── source/
│   ├── OSAL_*.c            # OSAL 任务表与初始化
│   └── user_define/        # ★ 自研高内聚业务模块（遵循 ai-thinker-c-coding-standard）
├── tests/                  # （推荐）纯 C 业务模块的宿主机单测（HOST_TEST_SRCS）
└── README.md / README.zh-CN.md / README.html
```

### 第 2 步：编写声明式 `Makefile`

在示例目录下创建约 30~50 行的声明式 `Makefile`（完整可用模块见 [references/gcc-build-and-memory.md](./references/gcc-build-and-memory.md)）：

```makefile
TARGET      := my_demo
ROOT        := ../../..

BLE_ROLE    := peripheral          # none | peripheral | central | multi
OTA_MODE    := phy_ota             # none | phy_ota | slb_ota
MON_BAUD    ?= 115200
SLEEP       ?= 1                   # 1: 启用低功耗并强制校验 _sram_end <= 0x1FFFC000
USE_FS      := 0
DEBUG_INFO  ?= 1

SDK_MODS    := clock gpio uart timer watchdog pwrmgr log flash osal_snv
EXTRA_DEFS  := -DAPP_CFG=0 -DCFG_HCLK_DYNAMIC_CHANGE=0 -DDEF_GAPBOND_MGR_ENABLE=0
APP_INCS    := -Isource -Isource/user_define
APP_C_SRCS  := main.c source/OSAL_app.c source/app.c source/user_define/my_logic.c

# 将非 ISR / 非 Flash / 非休眠路径目标文件放入 Flash XIP 以节省 SRAM
XIP_OBJS    := gattservapp.o gap.o gapbondmgr.o gapgattserver.o peripheral.o my_printf.o gpio.o

# 可选：开启应用层严格告警与 Linux 宿主机单测（make test）
# APP_STRICT_WARNINGS := 1
# HOST_TEST_INCS      := -Isource/user_define
# HOST_TEST_SRCS      := tests/test_my_logic.c source/user_define/my_logic.c

include $(ROOT)/tools/gcc_build/mk/app.mk
```

> 若新示例使用 **SLB OTA**（配合 `slboot`）：
> - `multiconn` 风格设 `OTA_MODE := slb_ota` + `FLASH_BOOT ?= ../slboot/build/slboot.hex`；
> - `slb_ota` 风格（用 `PHY_OTA_ENABLE` 注册 PPSP）必须额外设 `PACK_PHY_OTA := 0` + `FLASH_BOOT ?= ../slboot/build/slboot.hex`，防止误合入 `PB-03_v315_otaboot.hex`。

### 第 3 步：注册与文档同步（准备合入仓库时）

1. 将 `<my_demo>` 加入根目录 `Makefile` 的 `DEMOS` 变量列表。
2. 同步更新根目录 `README.md`、`README.zh-CN.md`、`README.html` 以及 `example/ai-thinker-demo/README.{md,zh-CN.md,html}`（示例总数、目录树、表格、选型说明）。
3. 同步所有离线 HTML 页面（含 `docs/PB-03F模组烧录指引.html` 与各示例 `README.html`）的 `<aside class="sidebar">` 导航栏，并校验零断链。

### 第 4 步：提交前验证闭环

```bash
make DEMO=<my_demo> -j && make -C example/ai-thinker-demo/<my_demo> memreport
make all-demos -j                  # 回归确保未破坏其他 8 个示例
make test-tools                    # 验证打包与烧录主机工具单测
./scripts/check-sdk-pristine.sh    # 确认原厂 SDK 零修改
git status --short                 # 确认无 build/、__pycache__/、*.pyc 等脏文件
```

---

## 六、深入参考手册（按需阅读）

需要底层细节或遇到疑难故障时，按主题读取对应参考文档：

- **Linux GCC 构建原理、模块表与 64 KB SRAM / XIP 布局** → 见 [references/gcc-build-and-memory.md](./references/gcc-build-and-memory.md)
  - 适用场景：查阅全部 `SDK_MODS` 名称、排查 SRAM 溢出（`0x1FFFC000` Retention 断言失败）、调整 `HAS_ER_IROM2` / `XIP_OBJS`、理解 ARMCC `.lib` 规范化与 ROM 符号表原理。
- **两套 OTA 选型、镜像打包与 Linux UART ISP 烧录协议** → 见 [references/ota-and-flashing.md](./references/ota-and-flashing.md)
  - 适用场景：在 PhyPlus 原厂 OTA 与 SLB OTA 间选型、排查 `.hex`/`.hex16`/`_merged.hexf` 烧录启动失败、`UXTDWU` 握手/解锁/`fct>>:` 异常处理、保护 `0x11004000` 出厂校准区。
- **历史踩坑与硬件排障手册** → 见 [references/pitfalls-and-hardware.md](./references/pitfalls-and-hardware.md)
  - 适用场景：Keil 注释看门狗仍重启（`SystemInit` 踩坏压缩 RW 流 / `--datacompressor=off`）、休眠前真正关闭看门狗、`P20` 上电误入 DTM、`JUMP_FUNCTION` 零改 SDK 接管中断与 ADC 采样抖动、Linux 大小写头文件与 CNB GPG 签名提交。
