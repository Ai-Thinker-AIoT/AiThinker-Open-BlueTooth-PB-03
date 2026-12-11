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
| **multiconn** | 应用 | 单芯片 BLE **主从一体**（可同时 1 从机 + 1 主机）。内置 AT 命令框架、BLE-UART 透传服务、透明传输模式（`AT+RAW`）、UART Xmodem 固件升级与调试探针。 | Keil MDK5 + Linux GCC | [README](multiconn/README.zh-CN.md) |
| **low_power_adv** | 应用 | 基于 `simpleBlePeripheral` 的**低功耗广播**示例。广播/连接间隙自动睡眠，通过 BLE 写 SimpleProfile CHAR5 的 `07 00/07 01` 软件开关 `MOD_USR1`；含 AI-Thinker DevInfo 与 PhyPlus OTA 服务。 | Keil MDK5 + Linux GCC | [README](low_power_adv/README.zh-CN.md) |
| **periph_uart_tput** | 应用 | 基于 `simpleBlePeripheral` 的**单从机双向 BLE-UART 透传 / 吞吐测试**示例。AT 命令框架、1 Mbaud UART TX DMA、AI-Thinker BLE UART 服务（`55535343-…`）、连接后自动 DLE 251 + LE 2M、5/5 包每事件；实测约 81 kB/s 零丢包。不含 OTA/FS。 | Keil MDK5 + Linux GCC | [README](periph_uart_tput/README.zh-CN.md) |
| **periph_spi_bridge** | 应用 | 由 `periph_uart_tput` 派生的 **BLE ↔ SPI 从机透传**：SPI0 从机 + DMA CH1/CH2、固定 248 字节帧、**P32 READY** 握手（无 DATA/BUSY）、4 KB TX/RX 环、DMA RX ISR 解析 + 应用任务 re-arm、明文 8/8、4 MHz 主机；实测下行约 100 kB/s。4 MHz MISO 存在约 8% 错帧率限制。 | Keil MDK5 + Linux GCC | [README](periph_spi_bridge/README.zh-CN.md) |
| **spi_master_test** | 测试工具 | 给 `periph_spi_bridge` 用的 SPI0 **主机**测试固件：**4 MHz**、**P32 READY 输入**、默认仅下行、248 字节帧，日志走 UART0。烧到第二块 PB-03 即可验证 SPI 从机例程。 | Keil MDK5 + Linux GCC | [README](spi_master_test/README.zh-CN.md) |
| **ble_ping** | 测试工具 | **BLE 应用层往返时延 / ping** 示例。两块 PB-03 烧同一固件，`AT+ROLE=1` 把其中一块切成 Pinger（扫描/连接），另一块保持 Responder（广播/回显）；统计 min/avg/max/P50/P95/P99、抖动与丢包，支持 AT 调节 CI、PHY（1M/2M/Coded）、DLE 和负载长度。明文、no sleep、RTC 时间戳（约 30 µs）。 | Keil MDK5 + Linux GCC | [README](ble_ping/README.zh-CN.md) |
| **slb_ota** | 应用 | 基于 **SLB（Smart Low-power Bootloader）** 的 OTA 应用示例。通过 **PPSP** 服务（`0xFEB3`）接收固件，软复位后由 bootloader 完成搬移。 | Keil MDK5 + Linux GCC | [README](slb_ota/README.zh-CN.md) |
| **slboot** | Bootloader | SLB OTA **引导器**（源自原厂示例）：检查 Flash 交换区、搬移新镜像并跳转执行。上面两个应用的 OTA 流程都依赖它。 | Keil MDK5 + Linux GCC | [README](slboot/README.zh-CN.md) |

## 二、示例关系

```
multiconn     ──UART Xmodem 升级──┐
                                  ├──► slboot（检查交换区 → 搬移镜像 → 跳转）
slb_ota       ──PPSP 升级─────────┘

low_power_adv ──PhyPlus 原厂 OTA──► OTA_internal_flash（PB-03_v315_otaboot.hex）
```

- `low_power_adv` 是**独立应用**，采用原厂 PhyPlus 内部 Flash OTA（不依赖 `slboot`，Linux GCC 构建自动产出 `build/low_power_adv_merged.hexf` 与 `build/low_power_adv.hex16`）；
- `periph_uart_tput` 同样是**独立应用**（不依赖 OTA/bootloader），是单从机双向 BLE-UART 透传的参考实现；
- `periph_spi_bridge` 是同一桥接的 SPI 从机版本，独立运行，面向需要超过 1 Mbaud UART 上限的主机；
- `spi_master_test` 是 `periph_spi_bridge` 的配套 SPI 主机测试固件，本身不是 BLE 应用；
- `ble_ping` 是**独立的两板时延测试工具**，由 `multiconn` 裁剪而来（只保留双角色调度、AT 框架与 BLE UART 服务），不含 OTA/FS；
- `multiconn` 与 `slb_ota` 是**应用**，`slboot` 是它们启动所经过的**引导器**；
- 两个应用都把新镜像写入 SLB 交换区并打上 `"OTAF"` 标记，然后软复位；`slboot` 在下次启动时完成搬移；
- **首次烧录**都必须是 `slboot` + 应用（分区布局见各示例的 README）。

## 三、两套 OTA 方案对比与选型

PB-03（PHY6222 / 512 KB Flash）在本仓库中提供**两套架构不同、不可混用的 OTA 方案**，请按业务需求选择其一：

| 对比维度 | PhyPlus 原厂内部 Flash OTA | SLB OTA（BLE PPSP） | SLB OTA（UART Xmodem） |
|----------|----------------------------|---------------------|------------------------|
| **代表例程** | `low_power_adv` | `slb_ota` + `slboot` | `multiconn` + `slboot` |
| **Bootloader** | `PB-03_v315_otaboot.hex`（原厂预编译 `OTA_internal_flash`，含独立 BLE OTA 协议栈） | `slboot`（源码在 `example/ai-thinker-demo/slboot/`，纯搬移引导，不含 BLE） | 同左（`slboot`） |
| **升级通道 / 服务** | 应用收到 OTA 命令后切入 Bootloader，由 Bootloader 独立广播并接收固件（OTA Service `5833FF01-…`） | 应用运行态通过 GATT **PPSP 服务（`0xFEB3`）** 后台接收固件 | 应用运行态通过串口 `AT+UARTOTA` + Xmodem-1K 接收固件 |
| **Flash 布局与交换区** | 512 KB Single-Bank：`0x11002000` 一级引导、`0x11003000` 二级引导、`0x11011000` App SRAM（60 KB）、`0x11020000` App XIP；**不占 172 KB 交换区** | 同左侧运行区 + **`0x11055000`–`0x1107FFFF`（172 KB）SLB 交换区**；整包 CRC16 通过并写 `"OTAF"` 后软复位由 `slboot` 搬移 | 同左（写入 `0x11055000` SLB 交换区 + `"OTAF"` 标记） |
| **传输中断容错** | 擦写运行区期间掉电会停留在 Bootloader（仍可通过原厂 OTA App 重刷恢复） | 传输期间旧固件完全未动，中断/校验失败直接丢弃交换区，**无缝回退旧版本** | 同左（搬移前旧固件完整保留） |
| **升级包与工具** | `.hex16`（`<= 16 KB` 分段），使用原厂 PhyPlus BLE OTA App / 微信小程序 | SLB 交换区镜像，使用支持 PPSP（`0xFEB3`）的手机 OTA 工具 | `ota.py` 打包的 `*_ota.bin`（CRC16 + 16 KB 切分），使用 [`multiconn/ota.py`](multiconn/ota.py) |
| **Linux GCC 产物** | 自动产出 `.hex` / `.hex16` / `_merged.hexf`（已合入 `PB-03_v315_otaboot.hex`） | 产出 `.hex`（`PACK_PHY_OTA := 0`，不捆绑原厂 otaboot） | 产出 `.hex` |
| **Linux 一键首次烧录** | `make flash DEMO=low_power_adv PORT=/dev/ttyUSB0`（直接刷 `_merged.hexf`） | `make flash DEMO=slb_ota PORT=/dev/ttyUSB0`（自动编译并合入 `slboot`） | `make flash DEMO=multiconn PORT=/dev/ttyUSB0`（自动编译并合入 `slboot`） |

**选型建议：**

- **优先选 PhyPlus 原厂 OTA（`low_power_adv`）**：只需要手机直连 BLE 升级、不想维护自研 Bootloader 或手机端私有协议、希望保留更多 Flash 空间给业务代码或文件系统（不划 172 KB 交换区）。
- **优先选 SLB OTA（`slboot` + `slb_ota` / `multiconn`）**：需要应用运行期间静默下载（传输中断零风险）、需要主控 MCU 通过串口/SPI 升级 PB-03、或需要在 Bootloader 阶段自定义版本校验 / 加密策略。
- **避坑提醒（严禁混用）**：`PB-03_v315_otaboot.hex` 与 `slboot` 不可互换；`slb_ota` 虽然在代码里沿用了 `PHY_OTA_ENABLE` 宏来注册 PPSP 服务，但实际必须配合 `slboot` 烧录运行。

## 四、如何选择示例

| 你的目标 | 建议从哪个示例开始 |
|----------|--------------------|
| 单芯片同时做 BLE 从机和主机，带 AT 命令与串口透传 | `multiconn` |
| 演示 BLE 广播的低功耗睡眠，以及软件开关低功耗 | `low_power_adv` |
| 做单从机双向 BLE-UART 透传（AT + UART DMA） | `periph_uart_tput` |
| 突破 1 Mbaud UART 上限，用 BLE ↔ SPI 从机透传 | `periph_spi_bridge` |
| 用第二块 PB-03 作为 SPI 主机验证 SPI 从机 | `spi_master_test`（配合 `periph_spi_bridge`） |
| 测 BLE 主机 ↔ 从机的往返时延（ping 式） | `ble_ping` |
| 给一个从机应用增加 BLE OTA（PPSP）能力 | `slb_ota`（配合 `slboot`） |
| 了解或修改 SLB 引导 / 升级逻辑 | `slboot` |

## 五、约定

- 每个示例保持 `example/ai-thinker-demo/<demo>/` 的 3 层深度，请勿再向下嵌套，否则工程文件中的相对路径（`..\..\..\components\...`）会失效；
- 新增业务代码放在各示例的 `source/user_define/` 下，不要修改 `components/` 下的 SDK 源码；
- 构建产物（`Objects/`、`Listings/`、`build/` 等）已被 `.gitignore` 忽略，完整列表见根目录 README；
- `slboot/bin/` 下的 `ER_ROM_CODE`、`JUMP_TABLE`、`OTA_APP_LOADER`、`OTA_SECTOR` 是 Keil `fromelf --bin` 导出的分段产物（沿袭原厂随仓保留，供直接烧录/合并镜像参考；重新编译 `slboot` 时会被覆盖），请勿删除或忽略 `bin/`。
