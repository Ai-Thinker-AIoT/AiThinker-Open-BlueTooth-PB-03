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
| **slb_ota** | 应用 | 基于 **SLB（Smart Low-power Bootloader）** 的 OTA 应用示例。通过 **PPSP** 服务（`0xFEB3`）接收固件，软复位后由 bootloader 完成搬移。 | Keil MDK5 + GCC | [README](slb_ota/README.zh-CN.md) |
| **slboot** | Bootloader | SLB OTA **引导器**（源自原厂示例）：检查 Flash 交换区、搬移新镜像并跳转执行。上面两个应用的 OTA 流程都依赖它。 | Keil MDK5 + GCC | [README](slboot/README.zh-CN.md) |

## 二、示例关系

```
multiconn ──UART Xmodem 升级──┐
                              ├──► slboot（检查交换区 → 搬移镜像 → 跳转）
slb_ota   ──PPSP 升级─────────┘
```

- `low_power_adv` 是**独立应用**，不依赖 `slboot`，也不参与下面的 OTA 流程；
- `multiconn` 与 `slb_ota` 是**应用**，`slboot` 是它们启动所经过的**引导器**；
- 两个应用都把新镜像写入 SLB 交换区并打上 `"OTAF"` 标记，然后软复位；`slboot` 在下次启动时完成搬移；
- **首次烧录**都必须是 `slboot` + 应用（分区布局见各示例的 README）。

## 三、如何选择

| 你的目标 | 建议从哪个示例开始 |
|----------|--------------------|
| 单芯片同时做 BLE 从机和主机，带 AT 命令与串口透传 | `multiconn` |
| 演示 BLE 广播的低功耗睡眠，以及软件开关低功耗 | `low_power_adv` |
| 给一个从机应用增加 BLE OTA（PPSP）能力 | `slb_ota`（配合 `slboot`） |
| 了解或修改 SLB 引导 / 升级逻辑 | `slboot` |

## 四、约定

- 每个示例保持 `example/ai-thinker-demo/<demo>/` 的 3 层深度，请勿再向下嵌套，否则工程文件中的相对路径（`..\..\..\components\...`）会失效；
- 新增业务代码放在各示例的 `source/user_define/` 下，不要修改 `components/` 下的 SDK 源码；
- 构建产物（`Objects/`、`Listings/` 等）已被 `.gitignore` 忽略，完整列表见根目录 README；
- `slboot/bin/` 下的 `ER_ROM_CODE`、`JUMP_TABLE`、`OTA_APP_LOADER`、`OTA_SECTOR` 是 Keil `fromelf --bin` 导出的分段产物（沿袭原厂随仓保留，供直接烧录/合并镜像参考；重新编译 `slboot` 时会被覆盖），请勿删除或忽略 `bin/`。
