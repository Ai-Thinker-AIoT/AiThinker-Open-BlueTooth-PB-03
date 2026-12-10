<div align="center">

# AI-Thinker 自研示例

</div>

[![English](https://img.shields.io/badge/English-README-blue)](README.md)

本目录是 AI-Thinker 为 PHY62XX SDK（PHY6222 / PHY6252，PB-03 模块）维护的示例工程。
目录之外的代码属于原厂 SDK，视为只读；AI-Thinker 的应用代码与示例统一放在这里，
便于随时与上游 SDK 做 diff 并平滑合并升级。

---

## 一、示例列表

| 示例 | 类型 | 用途 | 构建方式 | 文档 |
|------|------|------|----------|------|
| **multiconn** | 应用 | 单芯片 BLE **主从一体**（可同时 1 从机 + 1 主机）。内置 AT 命令框架、BLE-UART 透传服务、透明传输模式（`AT+RAW`）、UART Xmodem 固件升级与调试探针。 | Keil MDK5 | [README](multiconn/README.zh-CN.md) |
| **low_power_adv** | 应用 | 基于 `simpleBlePeripheral` 的**低功耗广播**示例。广播/连接间隙自动睡眠，通过 BLE 写 SimpleProfile CHAR5 的 `07 00/07 01` 软件开关 `MOD_USR1`；含 AI-Thinker DevInfo 与 PhyPlus OTA 服务。 | Keil MDK5 | [README](low_power_adv/README.zh-CN.md) |
| **periph_uart_tput** | 应用 | 基于 `simpleBlePeripheral` 的**单从机双向 BLE-UART 透传 / 吞吐测试**示例。AT 命令框架、1 Mbaud UART TX DMA、AI-Thinker BLE UART 服务（`55535343-…`）、连接后自动 DLE 251 + LE 2M、5/5 包每事件；实测约 81 kB/s 零丢包。不含 OTA/FS。 | Keil MDK5 | [README](periph_uart_tput/README.zh-CN.md) |
| **periph_spi_bridge** | 应用 | 由 `periph_uart_tput` 派生的 **BLE ↔ SPI 从机透传**：SPI0 从机 + DMA CH1/CH2、固定 248 字节帧、**P32 READY** 握手（无 DATA/BUSY）、4 KB TX/RX 环、DMA RX ISR 解析 + 应用任务 re-arm、明文 8/8、4 MHz 主机；实测下行约 100 kB/s。4 MHz MISO 存在约 8% 错帧率限制。 | Keil MDK5 | [README](periph_spi_bridge/README.zh-CN.md) |
| **spi_master_test** | 测试工具 | 给 `periph_spi_bridge` 用的 SPI0 **主机**测试固件：**4 MHz**、**P32 READY 输入**、默认仅下行、248 字节帧，日志走 UART0。烧到第二块 PB-03 即可验证 SPI 从机例程。 | Keil MDK5 | [README](spi_master_test/README.zh-CN.md) |
| **ble_ping** | 测试工具 | **BLE 应用层往返时延 / ping** 示例。两块 PB-03 烧同一固件，`AT+ROLE=1` 把其中一块切成 Pinger（扫描/连接），另一块保持 Responder（广播/回显）；统计 min/avg/max/P50/P95/P99、抖动与丢包，支持 AT 调节 CI、PHY（1M/2M/Coded）、DLE 和负载长度。明文、no sleep、RTC 时间戳（约 30 µs）。 | Keil MDK5 | [README](ble_ping/README.zh-CN.md) |
| **linux_build** | 应用 | **Linux GCC + Makefile** 纯 BLE 从机 + **原厂 PhyPlus OTA**（`ota_app_service`）低耦合分层示例：1:1 对齐 Keil5 内存布局，构建期自动规范化原厂 `.lib` 并一键打包 `.hex` / `.hex16` / `_merged.hexf`，纯 C 业务层支持 `make test` 宿主机单测；已实板验证 OTA 升级通过。 | Linux GCC (Makefile) | [README](linux_build/README.zh-CN.md) |
| **slb_ota** | 应用 | 基于 **SLB（Smart Low-power Bootloader）** 的 OTA 应用示例。通过 **PPSP** 服务（`0xFEB3`）接收固件，软复位后由 bootloader 完成搬移。 | Keil MDK5 + GCC | [README](slb_ota/README.zh-CN.md) |
| **slboot** | Bootloader | SLB OTA **引导器**（源自原厂示例）：检查 Flash 交换区、搬移新镜像并跳转执行。上面两个应用的 OTA 流程都依赖它。 | Keil MDK5 + GCC | [README](slboot/README.zh-CN.md) |

## 二、示例关系

```
multiconn   ──UART Xmodem 升级──┐
                                ├──► slboot（检查交换区 → 搬移镜像 → 跳转）
slb_ota     ──PPSP 升级─────────┘

linux_build ──PhyPlus 原厂 OTA──► OTA_internal_flash（PB-03_v315_otaboot.hex）
```

- `low_power_adv` 是**独立应用**，不依赖 `slboot`，也不参与下面的 OTA 流程；
- `periph_uart_tput` 同样是**独立应用**（不依赖 OTA/bootloader），是单从机双向 BLE-UART 透传的参考实现；
- `periph_spi_bridge` 是同一桥接的 SPI 从机版本，独立运行，面向需要超过 1 Mbaud UART 上限的主机；
- `spi_master_test` 是 `periph_spi_bridge` 的配套 SPI 主机测试固件，本身不是 BLE 应用；
- `ble_ping` 是**独立的两板时延测试工具**，由 `multiconn` 裁剪而来（只保留双角色调度、AT 框架与 BLE UART 服务），不含 OTA/FS；
- `linux_build` 使用**原厂 PhyPlus 内部 Flash OTA**（内置 `bootloader/PB-03_v315_otaboot.hex`，构建时直接合并为 `build/linux_build_merged.hexf`，空中升级使用 `build/linux_build.hex16`），不依赖 `slboot`；
- `multiconn` 与 `slb_ota` 是**应用**，`slboot` 是它们启动所经过的**引导器**；
- 两个应用都把新镜像写入 SLB 交换区并打上 `"OTAF"` 标记，然后软复位；`slboot` 在下次启动时完成搬移；
- **首次烧录**都必须是 `slboot` + 应用（分区布局见各示例的 README）。

## 三、如何选择

| 你的目标 | 建议从哪个示例开始 |
|----------|--------------------|
| 单芯片同时做 BLE 从机和主机，带 AT 命令与串口透传 | `multiconn` |
| 演示 BLE 广播的低功耗睡眠，以及软件开关低功耗 | `low_power_adv` |
| 做单从机双向 BLE-UART 透传（AT + UART DMA） | `periph_uart_tput` |
| 突破 1 Mbaud UART 上限，用 BLE ↔ SPI 从机透传 | `periph_spi_bridge` |
| 用第二块 PB-03 作为 SPI 主机验证 SPI 从机 | `spi_master_test`（配合 `periph_spi_bridge`） |
| 测 BLE 主机 ↔ 从机的往返时延（ping 式） | `ble_ping` |
| 在 Linux 下用 GCC + Makefile 编译纯 BLE 从机并支持原厂 OTA 与宿主机单测 | `linux_build` |
| 给一个从机应用增加 BLE OTA（PPSP）能力 | `slb_ota`（配合 `slboot`） |
| 了解或修改 SLB 引导 / 升级逻辑 | `slboot` |

## 四、约定

- 每个示例保持 `example/ai-thinker-demo/<demo>/` 的 3 层深度，请勿再向下嵌套，否则工程文件中的相对路径（`..\..\..\components\...`）会失效；
- 新增业务代码放在各示例的 `source/user_define/` 下，不要修改 `components/` 下的 SDK 源码；
- 构建产物（`Objects/`、`Listings/` 等）已被 `.gitignore` 忽略，完整列表见根目录 README；
- `slboot/bin/` 下的 `ER_ROM_CODE`、`JUMP_TABLE`、`OTA_APP_LOADER`、`OTA_SECTOR` 是 Keil `fromelf --bin` 导出的分段产物（沿袭原厂随仓保留，供直接烧录/合并镜像参考；重新编译 `slboot` 时会被覆盖），请勿删除或忽略 `bin/`。
