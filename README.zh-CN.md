<div align="center">

# PHY62XX SDK V3.1.5（含 AI-Thinker 示例）

</div>

[![English](https://img.shields.io/badge/English-README-blue)](README.md)

本仓库基于 Phyplus **PHY62XX_SDK_3.1.5**（适用 PHY6222 / PHY6252 / PB-03 模块），
在保持原厂 SDK 源码完整的前提下，增加了 AI-Thinker 自研示例（`example/ai-thinker-demo/`）。

- 原厂 SDK 版本：`PHY62XX_SDK_3.1.5`（见 [release_note.md](release_note.md)）
- 上游基线标签：`sdk-v3.1.5-upstream`
- 开发工具：Keil MDK5（ARMCC V5.06）+ GCC（`arm-none-eabi`）

---

## 一、目录结构

```
.
├── components/            # 原厂 SDK 组件（驱动 / BLE 协议栈 / profile / 库）
├── lib/                   # 原厂预编译库（ble_host.lib、rf.lib、mesh.lib 等）
├── misc/                  # 链接脚本片段、ROM 符号表、jump table
├── _bld_script/           # 原厂构建脚本
├── example/
│   ├── OTA/               # 原厂示例（保持原样）
│   ├── PhyPlusPhy/
│   ├── ble_central/
│   ├── ble_mesh/
│   ├── ble_multi/
│   ├── ble_peripheral/
│   ├── peripheral/
│   └── ai-thinker-demo/   # ★ AI-Thinker 自研示例
│       ├── multiconn/     # BLE 主从一体多连接 + AT + 透传 + Xmodem 升级
│       ├── low_power_adv/ # 低功耗广播 + MOD_USR1 软件开关
│       ├── periph_uart_tput/  # BLE-UART 吞吐示例（1 Mbaud UART DMA）
│       ├── periph_spi_bridge/ # BLE-SPI 从机透传（P32 READY、4 KB 环）
│       ├── spi_master_test/   # periph_spi_bridge 的 SPI 主机测试固件
│       ├── ble_ping/          # BLE 应用层往返时延（ping）测试，两块 PB-03
│       ├── slb_ota/           # SLB OTA 应用示例（配合 slboot 使用）
│       └── slboot/            # SLB OTA bootloader
├── tools/
│   └── gcc_build/         # 模块化 Linux GCC 构建框架（全部 8 个自研示例共用）
├── .agents/
│   └── skills/
│       └── coder-pb-03/   # PB-03 / PHY6222 专属 AI Agent Skill（Agent Skills 开放标准）
├── AGENTS.md              # 跨工具 AI 规则基线（CLAUDE.md 通过 @AGENTS.md 复用）
├── Makefile               # 根目录 Linux GCC 总控构建入口（`make all-demos -j`）
├── scripts/               # 仓库维护脚本
├── docs/                  # 烧录指引与配图（PB-03F模组烧录指引.md / .html）
├── README.md              # 英文版（默认）
├── README.zh-CN.md        # 中文版
└── release_note.md
```

> **约定**：`components/`、`lib/`、`misc/`、`_bld_script/` 以及 `example/` 下的原厂目录视为**只读**
> （仅清理了原厂遗留的编译产物与压缩包），AI-Thinker 应用代码集中在 `example/ai-thinker-demo/`，共享 Linux GCC 构建框架位于 `tools/gcc_build/` 与根目录 `Makefile`。
> 这样可以随时与上游 SDK 做 diff 并平滑升级。

---

## 二、示例列表

| 示例 | 路径 | 说明 | 文档 |
|------|------|------|------|
| **multiconn** | `example/ai-thinker-demo/multiconn` | 单芯片 BLE 主从一体（可同时 1 从机 + 1 主机），内置 AT 命令框架、BLE-UART 透传、UART Xmodem 固件升级、调试探针 | [README](example/ai-thinker-demo/multiconn/README.zh-CN.md) |
| **low_power_adv** | `example/ai-thinker-demo/low_power_adv` | 低功耗广播示例：广播/连接间隙睡眠，BLE 写 CHAR5 软件开关 `MOD_USR1`，含 AI-Thinker DevInfo 与 PhyPlus OTA 服务 | [README](example/ai-thinker-demo/low_power_adv/README.zh-CN.md) |
| **periph_uart_tput** | `example/ai-thinker-demo/periph_uart_tput` | 单从机双向 BLE-UART 吞吐示例：1 Mbaud UART TX DMA、BLE UART 服务、AT 命令、5/5、实测约 81 kB/s 零丢包；无 OTA/FS | [README](example/ai-thinker-demo/periph_uart_tput/README.zh-CN.md) |
| **periph_spi_bridge** | `example/ai-thinker-demo/periph_spi_bridge` | BLE ↔ SPI 从机透传：248 字节帧、P32 READY、4 KB 环、DMA RX ISR 解析 + 应用 re-arm、明文 8/8、4 MHz 主机；实测下行约 100 kB/s；4 MHz MISO 约 8% 错帧限制 | [README](example/ai-thinker-demo/periph_spi_bridge/README.zh-CN.md) |
| **spi_master_test** | `example/ai-thinker-demo/spi_master_test` | `periph_spi_bridge` 的 SPI0 主机测试固件：4 MHz、P32 READY 输入、默认仅下行、第二块 PB-03 | [README](example/ai-thinker-demo/spi_master_test/README.zh-CN.md) |
| **ble_ping** | `example/ai-thinker-demo/ble_ping` | 两块 PB-03 的 BLE 应用层往返时延（ping）测试：`AT+ROLE` 切换 Responder/Pinger，统计 min/avg/max/百分位/抖动/丢包；AT 调节 CI、PHY（1M/2M/Coded）、DLE 和负载；明文、no sleep | [README](example/ai-thinker-demo/ble_ping/README.zh-CN.md) |
| **slb_ota** | `example/ai-thinker-demo/slb_ota` | 基于 SLB（Smart Low-power Bootloader）的 OTA 应用示例，通过 PPSP 服务接收固件 | [README](example/ai-thinker-demo/slb_ota/README.zh-CN.md) |
| **slboot** | `example/ai-thinker-demo/slboot` | SLB OTA bootloader，检查交换区并搬移/跳转新固件 | [README](example/ai-thinker-demo/slboot/README.zh-CN.md) |

> 各示例的用途与相互关系见 [example/ai-thinker-demo/README.zh-CN.md](example/ai-thinker-demo/README.zh-CN.md)。

> **目录深度约定**：`example/ai-thinker-demo/<demo>` 与 `example/ble_*/*` 同为 3 层，
> 工程文件里的 `..\..\..\components\...` 等相对路径可直接复用。
> **请勿**再向下嵌套（如 `example/ai-thinker-demo/slb_ota/app`），否则相对路径全部失效。

---

## 三、构建

### 3.1 Keil MDK5

1. 安装 Keil MDK5、ARMCC V5.06（ARM Compiler 5）及 `ARM.CMSIS.5.8.0` Pack
2. 打开对应工程：

   | 示例 | 工程文件 |
   |------|----------|
   | multiconn | `example/ai-thinker-demo/multiconn/multiconn.uvprojx` |
   | low_power_adv | `example/ai-thinker-demo/low_power_adv/low_power_adv.uvprojx` |
   | periph_uart_tput | `example/ai-thinker-demo/periph_uart_tput/periph_uart_tput.uvprojx` |
   | periph_spi_bridge | `example/ai-thinker-demo/periph_spi_bridge/periph_spi_bridge.uvprojx` |
   | spi_master_test | `example/ai-thinker-demo/spi_master_test/spi_master_test.uvprojx` |
   | ble_ping | `example/ai-thinker-demo/ble_ping/ble_ping.uvprojx` |
   | slb_ota | `example/ai-thinker-demo/slb_ota/slb_ota.uvprojx` |
   | slboot | `example/ai-thinker-demo/slboot/slboot.uvprojx` |

3. 编译输出到各工程的 `Objects/`、`Listings/`（已被 `.gitignore` 忽略，请勿提交）

> 本仓库的**自研示例**不提供 `.uvoptx` / `.uvguix.*`（个人调试配置，Keil 首次打开会自动生成）；
> 原厂示例中个别目录可能自带 `.uvoptx`，保持上游原样。

### 3.2 Linux GCC（`arm-none-eabi-gcc`）

全部 8 个自研示例均已通过 [tools/gcc_build/](tools/gcc_build/README.md) 模块化框架实现 Linux GCC 开箱即编（零改动 `components/`、`lib/`、`misc/`，构建期自动规范化 Keil `lib/*.lib`）：

```bash
./scripts/setup-linux-env.sh                        # 首次搭建：自动安装锁定版 Arm GNU Toolchain 到 ~/.local 并校验环境
make check-env                                      # 仅校验当前机器 Linux 编译/烧录环境是否就绪
make all-demos -j                                   # 一键编译全部 8 个自研示例
make DEMO=low_power_adv -j                          # 编译单个示例（也可 cd example/ai-thinker-demo/<demo> && make -j）
make flash DEMO=low_power_adv PORT=/dev/ttyUSB0     # Linux 串口烧录（SLB 示例自动编译并合入 slboot）
make monitor DEMO=low_power_adv PORT=/dev/ttyUSB0   # 打开串口日志监视器
make clean-all                                      # 清理全部示例的 build/ 目录
```

- 依赖 `arm-none-eabi-gcc`（含 `newlib-nano`）、`make >= 4.2`、`python3 >= 3.7`、`awk`（自动查找 `PATH` 或 `~/.local/bin/`，也可通过 `CROSS_COMPILE=...` 指定）；串口烧录与监视需 `pyserial`（见 `tools/gcc_build/requirements.txt`）。离线机器可使用 `./scripts/setup-linux-env.sh --offline <目录或压缩包>` 安装。
- 产物统一输出到各示例的 `build/` 目录：Keil 规范多段 `.hex`（采用 PhyPlus 原厂 OTA 的 `low_power_adv` 还会自动产出 BLE OTA `.hex16` 与含 `PB-03_v315_otaboot.hex` 的整包 `_merged.hexf`；SLB OTA 示例 `slb_ota` / `multiconn` 输出 `.hex`，执行 `make flash` 时自动合入 `slboot` 烧录）。两套 OTA 方案对比详见 [example/ai-thinker-demo/README.zh-CN.md](example/ai-thinker-demo/README.zh-CN.md)。

---

## 四、与上游 SDK 同步

```bash
# 1) 从当前 main 拉出导入分支（保留 .gitignore 等仓库维护提交）
git switch -c upstream/v3.1.6 main
# ... 用新 SDK 覆盖 components/ lib/ misc/ _bld_script/、原厂 example/ 目录及 release_note.md 并提交 ...
git tag sdk-v3.1.6-upstream

# 2) 合入主干（自研代码全在 example/ai-thinker-demo/ 下，不会冲突）
git switch main
git merge upstream/v3.1.6

# 3) 校验 SDK 核心（components/、lib/、misc/）相对新基线未被本地改动
./scripts/check-sdk-pristine.sh sdk-v3.1.6-upstream
```

> 仓库维护者首次推送时记得把基线标签一起推上去（`git push origin sdk-v3.1.5-upstream`，升级后推送新标签）。

---

## 五、提交约定

- 不要提交构建产物：`Objects/`、`Listings/`、`example/ai-thinker-demo/*/build/`、`*.axf`、`*.htm`、`*.lnp`、`*.dep`、
  `*.uvguix.*`、`*.hex16`、`*.hexf`（`.gitignore` 已覆盖；`tools/gcc_build/bootloader/PB-03_v315_otaboot.hex` 为预编译 OTA bootloader 输入文件，已通过 `tools/gcc_build/.gitignore` 放行）
- 各 OTA bootloader 工程 `bin/` 目录下的 `ER_ROM_CODE`、`JUMP_TABLE`、`OTA_APP_LOADER`、
  `OTA_SECTOR`（如 `example/ai-thinker-demo/slboot/bin/`、`example/OTA/OTA_internal_flash/bin/`）
  是 **Keil `fromelf --bin` 导出的分段产物**（沿袭原厂随仓保留，供直接烧录/合并镜像参考；
  重新编译对应工程时会被覆盖），请勿删除或将 `bin/` 加入 `.gitignore`
- 新增业务代码请放在各示例的 `source/user_define/` 下，避免修改 SDK profile 源码
- 新增示例请放在 `example/ai-thinker-demo/<demo>/`，并保持 3 层深度

---

## 六、AI 辅助开发（Skills）

本仓库内置跨工具 AI 规则基线（[AGENTS.md](AGENTS.md) 与 [CLAUDE.md](CLAUDE.md)）及 PB-03 专属开发技能 [`.agents/skills/coder-pb-03/`](.agents/skills/coder-pb-03/SKILL.md)（遵循 Agent Skills 开放标准，兼容 Antigravity、Codex、Cursor、Claude Code、GitHub Copilot、Windsurf 与 Gemini CLI）。

如需配套使用安信可官方通用嵌入式 C 规范、代码审查与开发板引脚查询能力，建议从 [`Ai-Thinker-AIoT/skills`](https://github.com/Ai-Thinker-AIoT/skills) **定向外部安装**以下 3 个通用 Skill：

```bash
npx skills add Ai-Thinker-AIoT/skills \
  --skill ai-thinker-c-coding-standard \
  --skill embedded-code-review \
  --skill board-pins
```

> 请勿全量安装 `Ai-Thinker-AIoT/skills`（其中 BL602/BL616/LoRa 或 MD5 `ota-generator` 等其他芯片 Skill 不适用于 PHY6222）。通过上述命令在项目内本地安装的外部 Skill 已被 `.gitignore` 忽略，本仓仅跟踪自研 `.agents/skills/coder-pb-03/`。公司通用规范在 PB-03 下的适用范围（只读原厂 SDK 边界、OSAL 非 FreeRTOS 等）见 [AGENTS.md](AGENTS.md)。

---

## 七、许可证

原厂 SDK、`lib/*.lib`、`components/ethermind/`（第三方 mesh 库）、
`components/libraries/tinycrypt-0.2.8/` 等均遵循其各自的授权条款，
公开分发前请确认已获得相应授权。详见各目录内的 LICENSE / 版权声明。
