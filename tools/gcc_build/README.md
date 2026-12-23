# PB-03 (PHY6222 / PHY6252) 模块化 Linux GCC 构建框架

`tools/gcc_build/` 为本仓库提供统一、模块化的 Linux `arm-none-eabi-gcc` 构建基础设施，**零修改**原厂只读 SDK 目录（`components/`、`lib/`、`misc/`，可通过 `./scripts/check-sdk-pristine.sh` 校验）。

## 目录结构

```text
tools/gcc_build/
├── mk/
│   ├── toolchain.mk      # 工具链定位、优化与告警分层、V/DEBUG/STACK_SIZE 开关
│   ├── sdk_modules.mk    # 按 BLE_ROLE / OTA_MODE / SDK_MODS 声明式装配 SDK
│   ├── linker.mk         # 生成 rom_sym.ld、xip_objs.ld，预处理参数化链接脚本
│   ├── pack.mk           # 按 PACK_PHY_OTA 打包 .hex / .hex16 / _merged.hexf，并集成 flash/monitor/chipinfo
│   └── app.mk            # 例程唯一入口（include 上述全部模块 + 通用构建规则）
├── port/
│   ├── gcc_compat.h      # 自动 -include，兼容 Keil 关键字（如 __align(x)）
│   ├── startup_phy6222.S # 0x1FFF1838 向量表与 Reset_Handler（支持 STACK_SIZE 覆盖）
│   ├── aeabi_compat.c    # SRAM 驻留的 ARMCC AEABI 兼容实现
│   └── flash_gcc_wrap.c  # 零修改 SDK 解决 flash.c static/extern 冲突
├── linker/
│   ├── phy6222_app.ld.S  # Keil scatter_load.sct 等价参数化 GNU 链接脚本模板
│   └── phy6222_slboot.ld # SLB Bootloader (slboot) 专用链接脚本
├── tools/
│   ├── normalize_armcc_lib.py  # ARMCC5 .lib -> GNU ld .a 构建期规范化
│   ├── pack_phyplus_ota.py     # Keil 规范多段 .hex / OTA .hex16 / 合并 .hexf 打包
│   ├── flash_phy6222.py        # Linux UART ISP 烧录与串口日志监视工具（依赖 pyserial）
│   └── test_flash_phy6222.py   # flash_phy6222.py 协议模拟与镜像打包单元测试
├── requirements.txt            # 可选 Python 依赖声明（pyserial，仅串口烧录/监视需要）
└── bootloader/
    └── PB-03_v315_otaboot.hex  # 原厂 PhyPlus OTA Bootloader 预编译镜像
```

## 环境搭建与自检

新 Linux 机器可直接运行仓库根目录的一键环境脚本（免 `sudo`，自动按架构下载并校验 SHA256，安装锁定版官方 Arm GNU Toolchain `14.2.rel1` 到 `~/.local/opt/` 并软链到 `~/.local/bin/`，与 `toolchain.mk` 自动探测无缝衔接）：

```bash
./scripts/setup-linux-env.sh                      # 自动安装锁定版工具链并校验环境
./scripts/setup-linux-env.sh --offline <目录/包>  # 离线安装（支持本地 .tar.xz 及 pyserial .whl）
./scripts/setup-linux-env.sh --skip-pyserial      # 仅搭建纯编译环境
make check-env                                    # 随时检查编译/烧录环境是否就绪
```

## 已接入例程（共 8 个）

可在仓库根目录直接一键构建，或进入单个例程目录执行 `make -j`：

```bash
make all-demos -j              # 全量构建 example/ai-thinker-demo/ 下全部 8 个例程
make DEMO=low_power_adv -j     # 构建单个例程（也可直接 make low_power_adv -j）
make clean-all                 # 清理全部例程 build/
```

| 例程 | `BLE_ROLE` | `OTA_MODE` | 默认 `SLEEP` | 产物 |
|---|---|---|---|---|
| `low_power_adv` | `peripheral` | `phy_ota` | `1` | `.hex` / `.hex16` / `_merged.hexf`（`make flash` 直接刷整包） |
| `slb_ota` | `peripheral` | `phy_ota`（`PACK_PHY_OTA=0`） | `1` | `.hex`（`make flash` 自动合入 `slboot`） |
| `periph_uart_tput` | `peripheral` | `none` | `0` | `.hex` |
| `periph_spi_bridge` | `peripheral` | `none` | `0` | `.hex` |
| `ble_ping` | `multi` | `none` | `0` | `.hex` |
| `multiconn` | `multi` | `slb_ota` | `0` | `.hex`（`make flash` 自动合入 `slboot`） |
| `spi_master_test` | `none` | `none` | `0` | `.hex` |
| `slboot` | `none` | `none` | `0` | `.hex`（专用 Bootloader 布局） |

## 为新例程接入 Linux 编译

在例程目录下新增一个声明式 `Makefile`（约 30~40 行）：

```makefile
TARGET      := my_demo
ROOT        := ../../..
BLE_ROLE    := peripheral          # none | peripheral | central | multi
OTA_MODE    := phy_ota             # none | phy_ota | slb_ota
SLEEP       ?= 1

SDK_MODS    := clock gpio uart timer watchdog pwrmgr log flash osal_snv
EXTRA_DEFS  := -DAPP_CFG=0 -DCFG_HCLK_DYNAMIC_CHANGE=0 -DDEF_GAPBOND_MGR_ENABLE=0
APP_INCS    := -Isource
APP_C_SRCS  := main.c source/app.c

XIP_OBJS    := gattservapp.o gap.o gapbondmgr.o gapgattserver.o peripheral.o ota_app_service.o my_printf.o gpio.o

include $(ROOT)/tools/gcc_build/mk/app.mk
```

## 常用构建、烧录与调试命令

```bash
# 编译
make -j                # 默认编译（-Os -g3），产出 .elf/.hex（PACK_PHY_OTA=1 同时产出 .hex16/_merged.hexf）
make DEBUG=1 -j        # 调试编译（-Og -g3）
make SLEEP=0 -j        # 关闭低功耗睡眠
make V=1               # 打印完整编译命令
make asm               # 导出反汇编 build/<TARGET>.asm
make bins              # 导出分段裸 bin（JUMP_TABLE / ER_IROM1 / ER_IROM2 / ER_ROM_XIP）
make size              # 查看各段内存占用
make clean             # 清理 build/

# Linux 串口烧录与日志（需 pip install pyserial；接线同 docs/PB-03F模组烧录指引.md）
make flash PORT=/dev/ttyUSB0                      # 烧录当前例程（默认按扇区擦除，保留 0x11004000 校准/MAC）
make flash PORT=/dev/ttyUSB0 BAUD=460800          # 可选高速 ISP 波特率
make flash PORT=/dev/ttyUSB0 ERASE_ALL=1          # 全片 512 KB 擦除后再烧（会清除 0x11004000 MAC）
make monitor PORT=/dev/ttyUSB0                    # 按例程默认波特率打开串口日志监视器
make chipinfo PORT=/dev/ttyUSB0                   # 握手并读取芯片版本与 Flash ID
make test-tools                                   # 在仓库根目录运行主机工具单元测试
```

> 也可在仓库根目录直接调用：`make flash DEMO=low_power_adv PORT=/dev/ttyUSB0`、`make flash DEMO=slb_ota PORT=/dev/ttyUSB0`、`make monitor DEMO=low_power_adv PORT=/dev/ttyUSB0`。执行 `flash` 后按终端提示对 PB-03 断电重上电（或按 RESET）即可自动完成 `UXTDWU` 握手、扇区擦除、分块写入校验与复位启动。
