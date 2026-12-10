<div align="center">

# Linux GCC 构建纯 BLE 从机 + 原厂 OTA 示例 —— `linux_build`

</div>

[![English](https://img.shields.io/badge/English-README-blue)](README.md)

| 项目 | 说明 |
|------|------|
| 适用 SDK | PHY62XX_SDK_3.1.5（PHY6222 / PHY6252，PB-03 模块） |
| 示例目录 | `example/ai-thinker-demo/linux_build` |
| 构建方式 | Linux `Makefile` + `arm-none-eabi-gcc`（已验证 14.2.Rel1） |
| OTA 方案 | PhyPlus 原厂内部 Flash OTA（`ota_app_service`，配合 `bootloader/PB-03_v315_otaboot.hex`） |
| 实板状态 | 已在 PB-03 实板验证广播、连接与原厂 BLE OTA 升级通过 |
| 宿主机测试 | `make test`（Linux `gcc` + AddressSanitizer / UBSan） |

---

## 一、设计目标与特点

1. **与 Keil MDK5 编译效果保持一致**：
   - 预处理器宏与 Keil5 BLE Peripheral + 原厂 OTA 工程 1:1 对齐（`CFG_SLEEP_MODE=PWR_MODE_SLEEP`、`PHY_OTA_ENABLE`、`MTU_SIZE=247`、`HOST_CONFIG=4`、`MAX_NUM_LL_CONN=1` 等）；
   - [linker/phy6222_keil_compat.ld](linker/phy6222_keil_compat.ld) 与 [source/port/startup_phy6222.S](source/port/startup_phy6222.S) 精确复刻 Keil5 `scatter_load.sct` 内存布局（`0x1FFF0000`、`0x1FFF0400`、`0x1FFF1838` 向量表、`0x1FFFC000` DTM、`0x11020000` XIP），通过 `ASSERT(__Vectors == 0x1FFF1838)` 锁死原厂 `OTA_internal_flash` 跳转入口；
   - 不修改只读原厂 SDK（`components/`、`lib/`、`misc/`）：构建期自动从 `misc/bb_rom_sym_m0.txt` 生成 ROM 符号脚本，并由 [tools/normalize_armcc_lib.py](tools/normalize_armcc_lib.py) 将 Keil `lib/rf.lib`、`lib/ble_host.lib` 规范化到 `build/lib/*.a` 后链接；
   - 一条 `make` 命令同时产出三类与 Keil5 / PhyPlusKit 完全兼容的固件：
     - `build/linux_build.hex`（Keil5 `fromelf --i32combined` 规范多段 HEX，供独立导入 PhyPlusKit）
     - `build/linux_build.hex16`（≤16 KB 分块原厂 BLE OTA 升级包）
     - `build/linux_build_merged.hexf`（含 `bootloader/PB-03_v315_otaboot.hex` 的整包单文件烧录镜像）
2. **低耦合、高内聚的四层架构**：
   - **配置层**（`source/config/`）：集中管理硬件引脚、业务参数与 OSAL 事件位，杜绝事件 bit 冲突；
   - **平台 / BSP 层**（`source/port/`、`source/bsp/`）：屏蔽 GCC 启动、AEABI 垫片、UART 日志与 `MOD_USR1` 低功耗锁；
   - **BLE 模块层**（`source/ble/`）：拆分为 GAP 管理、自定义 GATT 服务（`0xFFF0`）、设备信息服务（`0x180A`）与原厂 OTA 适配层（`0x5833FF01`），各模块互不 `#include`，统一通过事件总线交互；
   - **核心业务层**（`source/user_define/`）：`app_event` 与 `app_logic` **零 SDK 依赖**，通过依赖注入结构体 `app_logic_ops_t` 调用下层能力，可在 Linux 宿主机直接运行单元测试。

---

## 二、目录结构

```text
linux_build/
├── .gitignore                        # 忽略 build/，放行 !bootloader/*.hex
├── Makefile                          # 交叉编译 + 打包 + 宿主机单测入口
├── README.md                         # 英文文档
├── README.zh-CN.md                   # 中文文档
├── README.html                       # 离线双语 HTML 文档
├── main.c                            # 极薄芯片启动入口（时钟/RF/IO/WDT -> app_main）
├── linker/
│   └── phy6222_keil_compat.ld        # Keil5 scatter_load.sct 等价 GNU 链接脚本
├── bootloader/
│   └── PB-03_v315_otaboot.hex        # 原厂 PhyPlus OTA bootloader 预编译镜像
├── tools/
│   ├── normalize_armcc_lib.py        # ARMCC 5 .lib -> GNU ld .a 构建期规范化脚本
│   └── pack_phyplus_ota.py           # Keil 规范多段 .hex / OTA .hex16 / 合并 .hexf 打包工具
├── source/
│   ├── config/
│   │   ├── board_config.h            # 引脚、LOG UART0、RF、看门狗配置
│   │   ├── app_config.h              # 设备名、广播/连接参数、GATT UUID、版本信息
│   │   └── app_osal_events.h         # OSAL 应用任务事件位集中分配表
│   ├── port/
│   │   ├── startup_phy6222.S         # Cortex-M0 向量表(0x1FFF1838)与 Reset_Handler
│   │   ├── aeabi_compat.c            # SRAM 驻留的 5 个 ARMCC AEABI 兼容实现
│   │   └── flash_gcc_wrap.c          # 零修改 SDK 解决 flash.c static/extern 冲突
│   ├── osal/
│   │   ├── osal_app.c                # OSAL 任务表与初始化
│   │   └── app_bootstrap.c/.h        # 唯一模块装配点与事件分发
│   ├── bsp/
│   │   ├── bsp_log.c/.h              # UART0 (P9/P10 @ 115200) 日志封装
│   │   └── bsp_pwr.c/.h              # MOD_USR1 睡眠锁与 SRAM 休眠钩子
│   ├── ble/
│   │   ├── ble_gap_mgr.c/.h          # 纯从机 GAP 广播/连接管理
│   │   ├── ble_gatt_user.c/.h        # 自定义 0xFFF0 服务（0xFFF1 RX / 0xFFF2 TX）
│   │   ├── ble_devinfo.c/.h          # 0x180A 设备信息服务（自动订阅 MAC）
│   │   └── ble_ota_adapter.c/.h      # 原厂 PhyPlus OTA 服务适配层
│   └── user_define/                  # 纯 C 业务层（零 SDK 头文件）
│       ├── app_event.c/.h            # 发布-订阅事件总线
│       └── app_logic.c/.h            # 业务命令与回显逻辑
└── tests/
    └── test_user_define.c            # Linux 宿主机单元测试
```

---

## 三、BLE 参数、GATT 服务与内置命令

### 3.1 广播与连接参数（见 `source/config/app_config.h`、`board_config.h`）

| 参数 | 默认值 | 说明 |
|------|--------|------|
| 设备名 | `AI-Linux-PB03` | 扫描响应 + GAP Device Name |
| 广播间隔 | `500 ms`（`800 × 625 µs`） | 可连接非定向广播，37/38/39 全信道 |
| 广播制造商数据 | `FF FF 01 'L' 'N' 'X' <sleep>` | 末字节实时同步 `MOD_USR1` 睡眠状态（`0x01`=允许睡眠，`0x00`=禁止） |
| 期望连接间隔 | `30 ms – 1000 ms`（`24 – 800` × 1.25 ms） | `Slave Latency = 0`，超时 `5000 ms` |
| 发射功率 / PHY / MTU | `-2 dBm` / 1M+2M PHY + DLE / MTU `247` | 与 Keil5 低功耗示例一致 |
| 调试串口 / 看门狗 | `UART0`（`P9` TX / `P10` RX，`115200 8N1`）/ `WDG_2S` | `P20` 上电拉高进入 RF DTM 直测模式 |

### 3.2 GATT 服务

| 服务 | UUID | 特征 / 说明 |
|------|------|-------------|
| Generic Access (GAP) | `0x1800` | 设备名 `AI-Linux-PB03` |
| Generic Attribute (GATT) | `0x1801` | Service Changed |
| Device Information | `0x180A` | Model `PB-03F`、Manufacturer `AI-Thinker`、Firmware `V1.0.0`、Hardware `V1.0`、Software `SDK-V3.1.5`、Serial Number（本机 12 位 MAC）、System ID |
| **PhyPlus OTA Service** | `5833ff01-9b8b-5191-6142-22a4536ef123` | `5833ff02`（命令写）、`5833ff03`（响应通知），与 PhyPlus 原厂 OTA 工具及 `OTA_internal_flash` bootloader 配合使用 |
| User Service | `0xFFF0` | `0xFFF1`（Write / Write No Rsp，下行通道）、`0xFFF2`（Notify / Read + CCCD，上行通道） |

### 3.3 `0xFFF1` 内置命令（需先使能 `0xFFF2` Notify）

| 写入数据（Hex） | 行为 | Notify 回复（`0xFFF2`） |
|-----------------|------|-------------------------|
| `01` | 查询运行状态 | `81 <sleep_on> <connected> <rx_cnt_lo> <rx_cnt_hi>` |
| `07 00` / `07 01` | 关闭 / 开启低功耗睡眠（`MOD_USR1`），同步更新广播包末字节 | `87 <sleep_on>` |
| `0F` | 200 ms 后软复位进入原厂 OTA Bootloader | `8F 00` |
| 其他任意字节 | 原样回显（用于连通性测试） | 原数据 |

---

## 四、内存与 512 KB Single-Bank Flash 分区布局

### 4.1 片上 SRAM 布局（`-Os` 默认构建实测）

| 段 | 地址范围 | 实测占用 | 说明 |
|----|----------|----------|------|
| `.jump_table` | `0x1FFF0000` – `0x1FFF0400` | `1,024 B` | ROM 跳转表（`JUMP_TABLE`） |
| `.global_config` | `0x1FFF0400` – `0x1FFF0800` | `1,024 B`（ZI） | 全局配置区（启动清零） |
| `.er_irom1` + `.bss` + `.stack` | `0x1FFF1838` – `0x1FFFA518` | `36,064 B` | 向量表固定 `0x1FFF1838`，全部落在 `RET_SRAM0\|RET_SRAM1`（48 KB）休眠保持区内，剩余约 `6.9 KB` |
| `.er_irom2` | `0x1FFFC000` – `0x1FFFCF80` | `3,968 B` | RF DTM 直测段（位于 `RET_SRAM2`） |

### 4.2 512 KB Single-Bank Flash 分区（`build/linux_build_merged.hexf`）

| Flash 地址范围 | 容量 | 分区 | 实测占用 |
|----------------|------|------|----------|
| `0x11002000` – `0x11002FFF` | `4 KB` | `OTAF_1st_BOOTINFO_ADDR`（Bootloader 分区表） | `352 B` |
| `0x11003000` – `0x11003FFF` | `4 KB` | `OTAF_2nd_BOOTINFO_ADDR`（App 分区表 + CRC16-`0xA001`） | `128 B`（7 分区） |
| `0x11005000` – `0x1100AFFF` | `24 KB` | Bootloader SRAM 镜像区 | `22,368 B` |
| `0x1100B000` – `0x11010FFF` | `24 KB` | Bootloader XIP 代码区 | `23,608 B` |
| `0x11011000` – `0x1101FFFF` | `60 KB` | `OTAF_APP_BANK_0_ADDR`（App SRAM 镜像区） | `30,724 B`（约 50%） |
| `0x11020000` – `0x1103FFFF` | `128 KB` | App XIP 代码区（`ER_ROM_XIP`） | `39,976 B`（约 31%） |

---

## 五、编译与测试

### 5.1 环境要求
- `arm-none-eabi-gcc`（已验证 Arm GNU Toolchain 14.2.Rel1，自动检测 `PATH` 或 `~/.local/bin/`，也可通过 `CROSS_COMPILE=/path/to/arm-none-eabi-` 指定）
- `make`、`python3`、`awk`
- 宿主机单元测试需要本地 `gcc`

### 5.2 构建目标与可调参数

```bash
cd example/ai-thinker-demo/linux_build

# 一键编译并打包 .hex / .hex16 / _merged.hexf（默认 -Os，开启睡眠与原厂 OTA）
make -j

# 常用编译开关
make DEBUG=1 -j          # -Og -g3 调试优化
make SLEEP=0 -j          # 关闭低功耗睡眠（PWR_MODE_NO_SLEEP）
make OTA=0 -j            # 关闭 PhyPlus OTA 服务注册
make V=1                 # 显示完整编译命令行
make CROSS_COMPILE=/opt/arm/bin/arm-none-eabi- -j
make BOOT_HEX=/path/to/custom_otaboot.hex hexf

# 独立目标
make hex16               # 仅生成原厂 OTA 升级包 build/linux_build.hex16
make hexf                # 仅生成整包合并镜像 build/linux_build_merged.hexf
make asm                 # 生成反汇编文件 build/linux_build.asm
make bins                # 导出分段二进制 build/bin/{JUMP_TABLE,ER_IROM1,ER_IROM2,ER_ROM_XIP}
make size                # 查看 ELF 段大小统计
make test                # 在 Linux 宿主机编译运行 user_define 单元测试（ASan + UBSan）
make clean               # 删除 build/ 目录
```

构建产物统一输出到 `build/`（已被 `.gitignore` 忽略）：
- `build/linux_build_merged.hexf`（`322 KB`）：Bootloader + App 整包单文件烧录镜像
- `build/linux_build.hex16`（`195 KB`）：≤16 KB 分块的原厂 BLE OTA 升级包
- `build/linux_build.hex`（`195 KB`）：Keil5 `fromelf --i32combined` 规范的多段 Intel HEX
- `build/linux_build.elf` / `build/linux_build.map`：调试 ELF 与内存映射表

---

## 六、烧录、原厂 OTA 与注意事项

### 6.1 烧录与升级流程
1. **首次烧录（一键单文件）**：使用 `PhyPlusKit` 直接烧录 `build/linux_build_merged.hexf`，即可一次性写入 OTA bootloader 与本应用，无需在上位机手动二次合并。
2. **空中 OTA 升级**：使用 PhyPlus OTA 手机工具连接 `AI-Linux-PB03`，直接下发 OTA 指令（或向 `0xFFF1` 写入 `0x0F`），设备重启进入 `PPlusOTA` 广播后传输 `build/linux_build.hex16` 即可完成升级。

### 6.2 注意事项
- **上电切勿拉高 `P20`**：`main.c` 沿用原厂约定，上电检测到 `P20 == 1` 会进入 RF DTM 直测模式而非正常广播。
- **看门狗默认 2 秒**：`main.c` 开启了 `WDG_2S`，应用任务中切勿长时间死等阻塞。
- **链接器 `wchar_t` 告警无害**：链接 Keil 预编译库 `rf.lib(lib_efuse3.o)` 时会出现 1 条 `uses 2-byte wchar_t yet the output is to use 4-byte wchar_t` 告警，因整个工程与 SDK 均未使用 `wchar_t`，可安全忽略。
- **为何必须用 `pack_phyplus_ota.py` 处理 `.hex`**：GNU `objcopy` 会省略同高位段的重复 `:020000041FFFDC` 记录，直接导入 PhyPlusKit 会把 `0x1FFF0000..0x1FFFCF80` 合并为单段并覆盖 ROM RAM 与 Bootloader `OTA_SECTOR`；本工程的 `fixhex` 与越界检查已在构建期彻底规避该问题。
- **`bootloader/*.hex` 跟踪规则**：仓库根目录 `.gitignore` 忽略了 `*.hex`，本目录 `.gitignore` 显式放行了 `!bootloader/*.hex`，请勿误删该规则。
