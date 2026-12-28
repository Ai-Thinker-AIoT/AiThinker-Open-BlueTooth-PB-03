# PB-03 Linux GCC 构建原理、模块清单与 64 KB SRAM / XIP 布局

本文档为 `coder-pb-03` Skill 的按需参考资料，总结 `tools/gcc_build/` 的零修改 SDK 构建原理与 PHY6222 / PHY6252 内存规划。

---

## 1. 模块化构建架构（`tools/gcc_build/`）

`tools/gcc_build/` 通过 5 个 Makefile 片段、4 个 GCC 移植层文件、2 份链接脚本与 3 个 Python 工具，在**零修改** `components/`、`lib/`、`misc/` 的前提下实现与 Keil MDK5（ARMCC 5）1:1 等价的固件输出：

```text
tools/gcc_build/
├── mk/
│   ├── toolchain.mk      # 自动探测 PATH 或 ~/.local/bin/arm-none-eabi-*；DEBUG/V/STACK_SIZE/告警分层
│   ├── sdk_modules.mk    # 按 BLE_ROLE / OTA_MODE / SDK_MODS 声明式装配头文件、源码与原厂 .lib
│   ├── linker.mk         # 生成 rom_sym.ld、xip_objs.ld，预处理 phy6222_app.ld.S
│   ├── pack.mk           # fixhex / hex16 / hexf 打包 + memreport / asm / bins / flash / monitor
│   └── app.mk            # 示例唯一入口（配置签名 .cc_cfg/.ld_cfg 自动触发增量重编）
├── port/
│   ├── gcc_compat.h      # 通过 -include 自动注入，将 Keil __align(x) 映射为 __attribute__((aligned(x)))
│   ├── startup_phy6222.S # 0x1FFF1838 向量表 + 显式重置 MSP + 清零 .bss 与 global_config_area
│   ├── aeabi_compat.c    # 驻留 SRAM（_section_sram_code_）的 ARMCC AEABI 兼容垫片
│   └── flash_gcc_wrap.c  # 零修改 SDK 解决 flash.h extern 与 flash.c static spif_write_dma 冲突
├── linker/
│   ├── phy6222_app.ld.S  # 参数化 GNU ld 模板（等价 Keil scatter_load.sct）
│   └── phy6222_slboot.ld # slboot Bootloader 专用链接脚本
└── tools/
    ├── normalize_armcc_lib.py  # ARMCC5 .lib -> GNU ld .a 构建期 ELF .symtab 规范化
    ├── pack_phyplus_ota.py     # Keil 规范多段 .hex / <=16 KB .hex16 / 合并 _merged.hexf
    ├── flash_phy6222.py        # Linux UART ISP 烧录与串口监视器
    └── test_flash_phy6222.py   # 协议模拟与打包单元测试（make test-tools）
```

### 零修改原厂 SDK 的 5 个关键桥接机制

1. **原厂 `.lib` 规范化（`normalize_armcc_lib.py`）**：
   - 原厂 `lib/rf.lib`、`lib/ble_host.lib` 为 ARMCC 5 生成的 ELF32 ARM 静态库，会把 `STB_LOCAL` 的 `BuildAttributes$$...` 符号放在 `.symtab` 的 `index >= sh_info` 处，触发 GNU `ld`（binutils >= 2.27）报 `local symbol at index >= sh_info`。
   - 构建期自动重排每个成员的 `.symtab`（所有 `STB_LOCAL` 在前）、更新 `sh_info`、重映射所有 `SHT_REL`/`SHT_RELA`/`SHT_GROUP` 符号索引并跑 `ranlib`，输出到 `build/lib/lib<name>_gnu.a`，原 `lib/*.lib` 保持只读。
2. **ROM 符号表转换（`linker.mk`）**：
   - `awk` 解析 Keil 格式的 `misc/bb_rom_sym_m0.txt`（`0xADDR T|D NAME`），自动生成 `build/rom_sym.ld`（`PROVIDE(NAME = 0xADDR);`）。
3. **`flash.c` 编译期包装（`flash_gcc_wrap.c`）**：
   - `flash.h` 声明 `extern int spif_write_dma(...)` 而 `flash.c` 定义 `static int spif_write_dma(...)`，ARMCC 放行但 GCC 报错。`SDK_MODS += flash` 实际编译 `flash_gcc_wrap.c`，在 `#include "flash.c"` 前将其重命名为 `_sdk_local_spif_write_dma`，无需改动 `components/driver/flash/flash.c`。
4. **SRAM 驻留 AEABI 垫片（`aeabi_compat.c`）**：
   - ARMCC 预编译库直接引用 `__aeabi_memcpy`、`__aeabi_memcpy4`、`__aeabi_memclr`、`__aeabi_memclr4`、`__aeabi_uread4`，全部标记 `_section_sram_code_` 驻留 SRAM，保证 ISR 与 Flash 擦写期间可安全调用。
5. **启动显式重置 MSP（`startup_phy6222.S`）**：
   - `otaProtocol_RunApp()` 通过 `BX` 直接跳转应用且不重载 MSP，因此在 `Reset_Handler` 入口显式执行 `ldr r0, =__initial_sp; msr msp, r0`，随后清零 `.bss` 和 `global_config_area`（`0x1FFF0400`）再进入 `main()`。

---

## 2. 声明式变量与 `SDK_MODS` 完整目录

所有示例 `Makefile` 只需声明以下变量并 `include $(ROOT)/tools/gcc_build/mk/app.mk`：

### 顶层角色与开关

| 变量 | 可选值 / 默认值 | 说明 |
| :--- | :--- | :--- |
| `BLE_ROLE` | `none` / `peripheral`（默认） / `central` / `multi` | 自动决定是否链接 `ble_host.lib`、`HOST_CONFIG` 及 Roles/GATT 源码 |
| `OTA_MODE` | `none`（默认） / `phy_ota` / `slb_ota` | `phy_ota` 定义 `-DPHY_OTA_ENABLE` + `ota_app`；`slb_ota` 定义 `-DPHY_SLB_OTA_ENABLE` + `ppsp slb_app` |
| `PACK_PHY_OTA` | `OTA_MODE=phy_ota` 时默认 `1`，其余 `0` | 独立控制是否自动生成 `.hex16` 与含 `PB-03_v315_otaboot.hex` 的 `_merged.hexf`（`slb_ota` 须显式设 `0`） |
| `SLEEP` | `1`（默认） / `0` | `1` 设 `PWR_MODE_SLEEP` 且自动开启 `CHECK_SLEEP_SRAM=1` 链接断言 |
| `USE_FS` / `DEBUG_INFO` | `0` / `1` | 文件系统开关与日志级别（`multiconn` 用 `USE_FS=1, DEBUG_INFO=3`） |
| `MTU_SIZE` / `MAX_NUM_LL_CONN` | `247` / `1` | 自动展开 `-DGATT_MAX_NUM_CONN='($(MAX_NUM_LL_CONN)+1)'` |
| `STACK_SIZE` | `0x800`（`slboot` 用 `0x400`） | 传入 `startup_phy6222.S` |
| `DEBUG` / `V` / `APP_STRICT_WARNINGS` | `0` / `0` / `0` | `DEBUG=1` 切 `-Og -g3`（默认 `-Os -g3`）；`APP_STRICT_WARNINGS=1` 对应用代码开启 `-Wextra -Werror=implicit-function-declaration` |
| `CROSS_COMPILE` | 自动探测 `PATH` 或 `~/.local/bin/arm-none-eabi-` | 可命令行覆盖指定自定义工具链前缀 |

### `SDK_MODS` 合法模块名（见 `tools/gcc_build/mk/sdk_modules.mk`）

- **驱动类**：`clock`、`gpio`、`uart`、`timer`、`watchdog`、`pwrmgr`、`log`、`flash`（经 `flash_gcc_wrap.c`）、`dma`、`spi`、`pwm`、`key`、`led_light`、`adc`、`i2c`
- **OSAL / 库类**：`osal_snv`、`fs`、`crc16`、`xmodem`、`cli`
- **Profile / OTA 类**：`devinfo`、`ota_app`、`ota_flash`、`ppsp`、`slb`、`slb_app`
- **纯头文件辅助类**：`ota_hdr`、`simple_profile`、`devinfo_hdr`、`ble_hdrs`
- **自定义追加**：`EXTRA_ARMCC_LIBS`、`EXTRA_SDK_INCS`、`EXTRA_SDK_C_SRCS`、`EXTRA_DEFS`

> 增量构建提示：`app.mk` 和 `linker.mk` 分别把编译/链接参数签名写入 `build/.cc_cfg` 与 `build/.ld_cfg`（依赖 GNU Make >= 4.2 的 `$(file <...)`），修改 `SLEEP`/`DEBUG`/`XIP_OBJS` 等开关会自动触发精准重编/重链，无需盲目 `make clean`。

---

## 3. 64 KB SRAM 完整布局与 Retention 约束

PHY6222 / PHY6252 芯片规格书中的 **64 KB SRAM** 位于 **`0x1FFF0000 ~ 0x1FFFFFFF`**，在硬件电源管理（`components/driver/pwrmgr/pwrmgr.h`）上分为 3 块可独立保持的 Bank：

- **`RET_SRAM0`**：`0x1FFF0000 ~ 0x1FFF7FFF`（**32 KB**）
- **`RET_SRAM1`**：`0x1FFF8000 ~ 0x1FFFBFFF`（**16 KB**）
- **`RET_SRAM2`**：`0x1FFFC000 ~ 0x1FFFFFFF`（**16 KB**）

```text
0x1FFF0000 ┌────────────────────────────────────────────┐ ┐
           │ JUMP_TABLE        (1 KB, 0x0400)           │ │ 前 6.05 KB (0x1838)
0x1FFF0400 ├────────────────────────────────────────────┤ │ ROM 固定占用，App 不可用
           │ GLOBAL_CONFIG     (1 KB, 0x0400)           │ │
0x1FFF0800 ├────────────────────────────────────────────┤ │
           │ ROM Runtime RAM   (~4 KB, 0x1038)          │ ┘ 严禁被镜像段覆盖
0x1FFF1838 ╞════════════════════════════════════════════╡
           │ ER_IROM1 (.isr_vector @ 0x1FFF1838 必须对齐)│
           │ + SRAM 代码 / .rodata / .data / .bss / .stack
           │   • 默认睡眠边界: 0x1FFFC000 (41.95 KB)     │  ← RET_SRAM0 | RET_SRAM1
0x1FFFC000 ├────────────────────────────────────────────┤
           │ ER_IROM2（可选，默认放 rf_phy_dtm*）        │  ← RET_SRAM2 (16 KB)
           │ 或在 HAS_ER_IROM2=0 时并入 ER_IROM1        │    （全 SRAM 模式共 57.95 KB）
0x1FFFFFFF └────────────────────────────────────────────┘
```

### 三种常见 SRAM 布局配置

| 配置模式 | 关键 Makefile 变量 | `ER_IROM1` 范围与容量 | 对应 `hal_pwrmgr_RAM_retention` | 代表示例 |
| :--- | :--- | :--- | :--- | :--- |
| **默认低功耗模式** | `SLEEP=1`，默认 `HAS_ER_IROM2=1`、`ER_IROM2_ORIGIN=0x1FFFC000` | `0x1FFF1838 ~ 0x1FFFBFFF`（`0xA7C8` = **41.95 KB**） | `RET_SRAM0 \| RET_SRAM1`（睡眠给 `RET_SRAM2` 断电省电） | `low_power_adv`、`slb_ota` |
| **扩展 SRAM 模式** | `HAS_ER_IROM2=1`、`ER_IROM2_ORIGIN=0x1FFFE000`、`ER_IROM2_LEN=0x1000` | `0x1FFF1838 ~ 0x1FFFDFFF`（`0xC7C8` = **49.95 KB**） | 非睡眠或需同时保持 `RET_SRAM2` | `periph_uart_tput` |
| **全 SRAM 模式** | `HAS_ER_IROM2=0`、`ER_IROM1_LEN=0x0E7C8` | `0x1FFF1838 ~ 0x1FFFFFFF`（`0x0E7C8` = **57.95 KB**） | `SLEEP=0` 或 `RET_SRAM0 \| RET_SRAM1 \| RET_SRAM2` | `ble_ping`、`multiconn`、`periph_spi_bridge`、`spi_master_test` |

> **链接期硬保护（`phy6222_app.ld.S`）**：
> 1. `ASSERT(__Vectors == 0x1FFF1838)`：保证 ROM Boot 与 PhyPlus OTA Bootloader 跳转入口正确；
> 2. `SLEEP=1` 时自动开启 `ASSERT(_sram_end <= 0x1FFFC000)`：防止未保留 `RET_SRAM2` 时业务 RAM 越界导致睡眠唤醒后静默死机。若业务既要休眠又要超过 42 KB SRAM，必须在 `main.c` 中加入 `RET_SRAM2` 再覆写 `CHECK_SLEEP_SRAM := 0` 与 `HAS_ER_IROM2 := 0`。

---

## 4. `XIP_OBJS` 瘦身原则（SRAM 不足时怎么挪）

`ER_ROM_XIP` 位于 Flash 映射地址 `0x11020000`（默认 `ER_ROM_XIP_LEN=0x20000` = 128 KB）。当 `make memreport` 显示 SRAM 接近上限时，可把非时间敏感目标文件加入 `XIP_OBJS`（同时链接脚本默认 `XIP_SOFTFLOAT=1`，自动把 `libgcc` 软浮点库移至 XIP，省约 4.8 KB SRAM；如需连同 `.constdata` 一并外置可设 `XIP_CONSTDATA := 1`）：

- **适合放入 `XIP_OBJS`**：BLE Host/Profile 常规逻辑（`gattservapp.o`、`gap.o`、`gapbondmgr.o`、`gapgattserver.o`、`peripheral.o`、`ota_app_service.o`、`ppsp_impl.o`）、日志格式化（`my_printf.o`）、AT 命令解析、业务状态机（`source/user_define/*.o` 中不含 ISR 的模块）。
- **严禁放入 `XIP_OBJS`（必须驻留 SRAM）**：
  - Flash / SPIF 擦写与驱动代码（`flash_gcc_wrap.o` / `flash.o`）—— 擦写 Flash 时 XIP 总线不可取指，放 XIP 必死机；
  - 睡眠/唤醒与低功耗待机代码（`pwrmgr.o`、`_section_standby_code_`）；
  - 时钟/RF/LL 关键路径（`clock.o`、`rf_phy_driver.o`、`patch*.o`）；
  - 任何高频硬件中断服务函数（如高速 DMA / SPI / ADC ISR）；
  - `startup_phy6222.o`、`aeabi_compat.o`、`jump_table.o`。

---

## 5. 新 Linux 机器环境搭建踩坑提示

- **推荐使用 `./scripts/setup-linux-env.sh`**：锁定官方 Arm GNU Toolchain `14.2.rel1`（内置 `x86_64` 与 `aarch64` 官方 SHA256 校验，解压到 `~/.local/opt/` 并软链到 `~/.local/bin/`，免 `sudo`，团队编译体积一致）。
- **切勿把工具链提交进 Git 仓库**：解压后体积超过 1 GB，且存在主机架构差异；内网/离线环境应将官方 `.tar.xz` 与 `pyserial*.whl` 放至本地目录后执行 `./scripts/setup-linux-env.sh --offline <dir>`。
- **Ubuntu/Debian 系统包坑**：用 `apt` 安装时仅装 `gcc-arm-none-eabi` 会报找不到 `nano.specs`/`-lc_nano`，必须同时安装 `libnewlib-arm-none-eabi`；在 Ubuntu 24.04+/26.04（PEP 668）上优先用 `sudo apt install python3-serial` 安装 `pyserial`。
