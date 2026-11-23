<div align="center">

# SLB OTA Bootloader —— slboot

</div>

[![English](https://img.shields.io/badge/English-README-blue)](README.md)

| 项目       | 说明                                                     |
|------------|----------------------------------------------------------|
| 适用 SDK   | PHY62XX_SDK_3.1.5（PHY6222 / PHY6252，PB-03 模块）       |
| 示例目录   | `example/ai-thinker-demo/slboot`                         |
| 工程文件   | `slboot/slboot.uvprojx`（Keil MDK5）<br>`slboot/gcc/Makefile`（GCC） |
| 配套示例   | `example/ai-thinker-demo/slb_ota`（OTA 应用）            |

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

1. **`slb_boot_load_exch_zone()`** —— 检查 Flash 交换区：
   - 读取交换区首 4 字节，若不是 `"OTAF"` 标记则直接进入第 2 步；
   - 校验分区数（`2 ~ OTAF_PARTITION_NUM_MAX`）；
   - 校验交换区固件的版本 / 器件类型 / 硬件版本 / 启动地址与当前固件是否匹配；
   - 校验通过则调用 `slb_apply_exch_zone_to_fw()` 把新镜像搬移到运行区，并清除交换区标记；
   - 任意校验失败都会删除交换区（`SLB_DELETE_EXCHANGE_ZONE()`），避免反复启动失败。
2. **`run_application()`** —— 读取应用入口地址（`__APP_RUN_ADDR__` / `ota_slb_xip_addr`），
   关闭 Cache bypass 后跳转执行应用。

交换区与搬移逻辑的实现在 SDK 的 `components/profiles/slb/slb.c`，本目录只是引导入口。

> 本目录基本为原厂 `example/OTA/slboot` 示例，AI-Thinker 未做功能修改
> （仅迁移时同步了 Keil 工程的版本元数据）。

---

## 二、Flash 分区（`scatter_load.sct`）

| 区域 | 起始地址 | 大小 | 说明 |
|------|----------|------|------|
| `JUMP_TABLE` | `0x1FFF0000` | `0x400` | 跳转表（`jump_table_mem_area`） |
| `GOLBAL_CONFIG` | `0x1FFF0400` | `0x400` | 全局配置（`global_config_area`） |
| `ER_ROM_CODE` | `0x1FFF1838` | 装载区 `0x4700` | bootloader 主体（ROM 代码，注释标注 48KB 上限） |
| `OTA_SECTOR` | `0x1FFFB300` | `0x4100` | OTA 交换区（16KB + 16B，`ota_partition_buffer_area`） |
| `OTA_APP_LOADER` | `0x1FFFF400` | `0xC00` | 跳转加载器 + 栈（`ota_app_loader_area`） |

> **这些地址必须与应用（`slb_ota`）的链接脚本保持一致。** 修改分区、应用起始地址、
> 芯片容量时，slboot 与应用要成对修改并重新验证升级流程。

---

## 三、目录结构

```
slboot/
├── Source/
│   ├── main.c              # 入口：时钟/中断/RF/HAL 初始化 → slboot_main()
│   ├── slboot.c/.h         # 引导主流程：交换区检查 + 跳转应用
│   ├── ota.c/.h            # OTA 协议与 Flash 读写（原厂）
│   ├── ota_Main.c          # OTA 任务初始化
│   ├── OSAL_ota.c          # OSAL 任务表（OTA）
│   └── OSAL_slboot.c       # OSAL 任务表（bootloader）
├── bin/
│   ├── ER_ROM_CODE         # 预编译组件（SLB 合并镜像用）
│   ├── JUMP_TABLE
│   ├── OTA_APP_LOADER
│   └── OTA_SECTOR
├── gcc/                    # GCC 构建：Makefile、slb.ld/slb_xip.ld、
│                           # phy6222_slb_start.s、phy6222_slb_cstart.c
├── slboot.uvprojx          # Keil 工程
├── scatter_load.sct        # 内存布局
├── ram.ini                 # 调试初始化脚本
└── ooo_bin.py              # hex 解析 / 打包辅助脚本
```

> `bin/` 下的 4 个文件是 **SLB 方案的预编译组件**（用于合并/生成镜像），
> 不是普通构建产物，**不要删除，也不要加入 `.gitignore`**。

---

## 四、编译

### Keil MDK5

打开 `slboot.uvprojx` 直接编译，输出到 `Objects/`、`Listings/`（已被忽略）。

### GCC

```bash
cd gcc
make -j
```

输出 `gcc/output/slboot.elf`、`slboot.bin`、`slboot.ihex`。

---

## 五、烧录顺序

1. 用 PHY62xx 下载工具先烧 **slboot**（按 `scatter_load.sct` 的分区）；
2. 再烧应用（如 `slb_ota`）；
3. 之后应用侧 OTA 升级时，设备复位后由 slboot 自动完成交换区搬移，无需再次接线。

---

## 六、注意事项

- 本目录是**引导器**，不含用户业务逻辑；业务 OTA 通道在应用侧（见 `../slb_ota`）。
- `run_application()` 通过 `__APP_RUN_ADDR__` 跳转，地址由链接配置决定；不要手工改成
  与 `slb_ota` 不一致的值。
- `ooo_bin.py` 依赖 Python 的 `intelhex` 包：`pip install intelhex`。
