<div align="center">

# SLB OTA Bootloader —— slboot

</div>

[![English](https://img.shields.io/badge/English-README-blue)](README.md)

| 项目       | 说明                                                     |
|------------|----------------------------------------------------------|
| 适用 SDK   | PHY62XX_SDK_3.1.5（PHY6222 / PHY6252，PB-03 模块）       |
| 示例目录   | `example/ai-thinker-demo/slboot`                         |
| 工程文件   | `slboot.uvprojx`（Keil MDK5）<br>`Makefile`（Linux GCC，推荐；原厂遗留 `gcc/` 仅作参考） |
| 配套示例   | [`../slb_ota`](../slb_ota/README.zh-CN.md)（PPSP OTA 应用）<br>[`../multiconn`](../multiconn/README.zh-CN.md)（UART Xmodem OTA 应用） |

---

## 一、功能概述

SLB（Smart Low-power Bootloader）是原厂提供的 OTA bootloader 示例。上电后：

```c
int main(void)
{
    /* 时钟 / 中断 / RF / HAL 初始化 */
    slboot_main();          /* 不再返回 */
}
```

`slboot_main()`（`Source/slboot.c`）：

1. **`slb_boot_load_exch_zone()`** —— 检查 Flash 交换区（`SLB_EXCH_AREA_BASE = 0x11055000`）：
   - 读取交换区首 4 字节，若不是 `"OTAF"` 标记则直接进入第 2 步；
   - 校验分区数（`2 ~ OTAF_PARTITION_NUM_MAX`）；
   - 校验分区 0 运行地址高 16 位为 `0xFFFF`（`0xFFFFxxxx` 特殊信息分区），并调用 `slb_check_currfw_exchfw()`（当前在 `slb.c` 中为直接返回 `PPlus_SUCCESS` 的预留空桩，注释预留用于比对版本 / 器件类型 / 硬件版本 / 启动地址）；
   - 调用 `slb_apply_exch_zone_to_fw()`：检查单分区大小上限（`<= SLB_PBUF_SIZE = 16 KB + 16 B`），逐分区校验 CRC16（或加密场景下的 AES MIC），通过后将新镜像搬移到运行区并清除 `"OTAF"` 标记；
   - 任意校验失败都会删除交换区（`SLB_DELETE_EXCHANGE_ZONE()`），避免反复启动失败。
2. **`run_application()`** —— 加载并跳转执行应用：
   - 先调用 `ota_flash_load_app()`（`components/profiles/ota/ota_flash.c`），从 `OTAF_2nd_BOOTINFO_ADDR`（`0x11003000`）解析分区表、将 SRAM 分区从 `OTAF_APP_BANK_0_ADDR`（`0x11011000`）加载到 SRAM 并校验 CRC16 / 加密 MIC；
   - **开启 Cache bypass**（`AP_PCR->CACHE_BYPASS = 1`，即旁路/关闭 Cache 后再跳转）；
   - 调用 `jump2app(app_entry)`。注意：Keil（`__CC_ARM`）下 `jump2app()` 汇编硬编码 `LDR R0, = __APP_RUN_ADDR__`（`0x1FFF1838`），忽略传入参数；仅 GCC（`__GNUC__`）路径使用 `ota_slb_xip_addr`。

交换区与搬移逻辑的实现在 SDK 的 `components/profiles/slb/slb.c`，本目录只是引导入口。

> 本目录基本为原厂 `example/OTA/slboot` 示例，AI-Thinker 未做功能修改
> （仅迁移时同步了 Keil 工程的版本元数据）。

---

## 二、内存与 Flash 布局

### 2.1 片上 SRAM（`scatter_load.sct`）

| 区域 | 起始地址 | 大小 | 说明 |
|------|----------|------|------|
| `JUMP_TABLE` | `0x1FFF0000` | `0x400` | 跳转表（`jump_table_mem_area`） |
| `GOLBAL_CONFIG` | `0x1FFF0400` | `0x400` | 全局配置（`global_config_area`，原厂 `.sct` 原始拼写） |
| `ER_ROM_CODE` | `0x1FFF1838` | 装载 `0x4700` / 执行 `0x9AC8` | bootloader 主体（SRAM 运行代码；`.sct` 注释标注 48KB 总上限 = SRAM 20KB + XIP 28KB，当前 XIP 段已注释） |
| `OTA_SECTOR` | `0x1FFFB300` | `0x4100` | SRAM 中的 16KB + 16B 分区搬移缓冲（`ota_partition_buffer_area`，非 Flash 交换区） |
| `OTA_APP_LOADER` | `0x1FFFF400` | `0xC00` | 跳转加载器 + 栈（`ota_app_loader_area`） |

### 2.2 512 KB Single-Bank SLB Flash 分区

关键编译宏（`CFG_FLASH=512`、`CFG_OTA_BANK_MODE=OTA_SINGLE_BANK`、`USE_FCT=0`、`ON_SLB_BOOTLOADER=1`；定义见 `components/profiles/ota/ota_flash.h` 与 `slb.h`）：

| Flash 地址范围 | 大小 | 宏/分区 | 说明 |
|----------------|------|---------|------|
| `0x11002000`–`0x11002FFF` | `4 KB` | `OTAF_1st_BOOTINFO_ADDR` | 一级引导信息 / Bootloader 元数据 |
| `0x11003000`–`0x11003FFF` | `4 KB` | `OTAF_2nd_BOOTINFO_ADDR` | 应用分区表（`0x11003FF0` 为 `OTAF_2nd_BOOT_FAST_BOOT` 魔数） |
| `0x11011000`–`0x1101FFFF` | `60 KB`（`OTAF_APP_BANK_SIZE`） | `OTAF_APP_BANK_0_ADDR` | 存放应用 SRAM 分区镜像（供 `ota_flash_load_app()` 加载） |
| `0x11020000`–`0x1103FFFF` | `128 KB` | 应用 XIP 区 | 应用 XIP 代码段（`slb_ota` / `multiconn` 的 `ER_ROM_XIP`） |
| `0x11055000`–`0x1107FFFF` | `172 KB`（`0x2B000`） | `SLB_EXCH_AREA_BASE` | SLB OTA Flash 交换区（`"OTAF"` 标记 + 分区表 + 镜像数据） |

> **这些地址必须与应用（`slb_ota` / `multiconn`）的链接脚本保持一致。** 修改分区、应用起始地址、
> 芯片容量时，slboot 与应用要成对修改并重新验证升级流程。

---

## 三、目录结构

```
slboot/
├── Source/
│   ├── main.c              # 入口：时钟/中断/RF/HAL 初始化 → slboot_main()
│   ├── slboot.c/.h         # 引导主流程：交换区检查 + ota_flash_load_app() + 跳转
│   ├── slboot_Main.c       # 原厂遗留文件（未加入 Keil/GCC 构建）
│   ├── ota.c/.h            # 原厂遗留文件（未调用；仅 GCC Makefile 仍编译 ota.c）
│   ├── ota_Main.c          # 原厂遗留文件（未加入 Keil/GCC 构建）
│   ├── OSAL_ota.c          # 原厂遗留文件（未加入 Keil/GCC 构建）
│   └── OSAL_slboot.c       # 原厂遗留文件（未加入 Keil/GCC 构建）
├── RTE/Device/ARMCM0/      # CMSIS 启动文件（startup_ARMCM0.s / system_ARMCM0.c）
├── bin/
│   ├── ER_ROM_CODE         # Keil fromelf --bin 导出的分段产物（沿袭原厂随仓保留）
│   ├── JUMP_TABLE
│   ├── OTA_APP_LOADER
│   └── OTA_SECTOR
├── gcc/                    # 原厂遗留 GCC 脚本（仅作参考）
├── slboot.uvprojx          # Keil 工程（实际编译 Source/main.c + Source/slboot.c）
├── Makefile                # Linux GCC 构建（推荐，基于 tools/gcc_build/）
├── scatter_load.sct        # Keil SRAM 内存布局
├── slb.ld / slb_xip.ld     # 原厂遗留 GCC 链接脚本
├── ram.ini                 # 调试初始化脚本
└── ooo_bin.py              # hex 解析 / 打包辅助脚本
```

> `bin/` 下的 4 个文件是 **Keil `fromelf --bin` 导出的分段产物**（沿袭原厂随仓保留，供直接烧录/合并镜像参考；
> 在 Keil 中重新编译 `slboot` 时会被覆盖），**不要删除，也不要将 `bin/` 加入 `.gitignore`**。

---

## 四、编译

### Keil MDK5

打开 `slboot.uvprojx` 直接编译（推荐），编译输出：

- `Objects/slboot.axf`、`Listings/`（已被 `.gitignore` 忽略）
- `bin/slboot.hex`（`fromelf --i32combined`，已被 `*.hex` 忽略）
- `bin/ER_ROM_CODE`、`bin/JUMP_TABLE`、`bin/OTA_APP_LOADER`、`bin/OTA_SECTOR`（`fromelf --bin`）

### Linux GCC（`arm-none-eabi-gcc`）

基于仓库共享的 `tools/gcc_build/` 框架与专用链接脚本 `tools/gcc_build/linker/phy6222_slboot.ld`（与 `slboot.uvprojx` / `scatter_load.sct` 1:1 对齐，含 `OTA_SECTOR 0x1FFFB300`、`OTA_APP_LOADER 0x1FFFF400`、栈、`CFG_QFN32` 与 `DEBUG_INFO=0`）：

```bash
cd example/ai-thinker-demo/slboot
make -j                   # 或在仓库根目录执行：make DEMO=slboot -j
```

输出 `build/slboot.elf`、`build/slboot.hex`（Keil 规范多段 Intel HEX）及 `build/slboot.map`（可执行 `make bins` 在 `build/bin/` 导出分段二进制）。

> 原厂遗留的 `gcc/Makefile` 仅保留作参考，请优先使用本目录根目录的 `Makefile`。

---

## 五、烧录顺序

1. 用 PHY62xx 下载工具先烧 **slboot**（烧录 `bin/slboot.hex` 或对应 SLB 引导分段；注：`scatter_load.sct` 仅描述片上 SRAM 布局）；
2. 再烧应用（如 [`../slb_ota`](../slb_ota/README.zh-CN.md) 或 [`../multiconn`](../multiconn/README.zh-CN.md)）；
3. 之后应用侧 OTA 升级时，设备复位后由 slboot 自动完成交换区（`0x11055000`）搬移，无需再次接线。

---

## 六、注意事项

- 本目录是**引导器**，不含用户业务逻辑；业务 OTA 通道在应用侧（见 [`../slb_ota`](../slb_ota/README.zh-CN.md) 或 [`../multiconn`](../multiconn/README.zh-CN.md)）。
- `run_application()` 通过 `Source/slboot.c` 中硬编码的宏 `#define __APP_RUN_ADDR__ (0x1FFF1838)` 跳转（Keil 汇编写死该地址；仅 GCC 在 `ota_slb_xip_addr != 0` 时使用该地址）；修改应用起始地址时须同步保持与应用 `scatter_load.sct` 中的 `ER_IROM1` 一致。
- `ooo_bin.py` 依赖 Python 的 `intelhex` 包：`pip install intelhex`。
