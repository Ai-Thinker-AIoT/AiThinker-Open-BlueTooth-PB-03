# AGENTS.md — AiThinker-Open-BlueTooth-PB-03

本仓库基于 **Phyplus PHY62XX_SDK_3.1.5**（目标芯片 **PHY6222 / PHY6252**，安信可 **PB-03 / PB-03F / PB-03M** 模组，ARM Cortex-M0，64 KB SRAM，512 KB Flash），支持 **Keil MDK5 (ARMCC V5.06)** 与 **Linux GCC (`arm-none-eabi-gcc`)** 双工具链构建。

---

## 1. 仓库硬红线（不可违反）

1. **原厂 SDK 目录严格只读**：严禁修改 `components/`、`lib/`、`misc/`、`_bld_script/` 以及 `example/` 下的原厂目录（`OTA/`、`PhyPlusPhy/`、`ble_*`、`peripheral/`）。所有提交前必须确认以下校验通过：
   ```bash
   ./scripts/check-sdk-pristine.sh
   ```
2. **自研代码边界与目录深度**：
   - 所有 AI-Thinker 自研示例统一放在 `example/ai-thinker-demo/<demo>/`，严格保持 **3 层目录深度**（不得再向下嵌套，否则 Keil `.uvprojx` 中的 `..\..\..\components\...` 相对路径会失效）。
   - 新增业务代码放在各示例的 `source/user_define/` 下，采用低耦合分层（纯 C 逻辑与 SDK/OSAL 解耦，支持 `HOST_TEST_SRCS` 宿主机单测），避免直接改动原厂 profile 源码。
   - Linux GCC 公共构建与烧录基础设施统一放在 `tools/gcc_build/`。
3. **构建产物与保留文件**：
   - 勿提交 `build/`、`Objects/`、`Listings/`、`*.axf`、`*.hex16`、`*.hexf`、`*.uvguix.*`、`__pycache__/`、`*.pyc`（`tools/gcc_build/bootloader/PB-03_v315_otaboot.hex` 为预编译 OTA bootloader 输入，已显式放行）。
   - **严禁删除或忽略** `example/ai-thinker-demo/slboot/bin/`（及原厂 `example/OTA/OTA_internal_flash/bin/`）下的 `ER_ROM_CODE`、`JUMP_TABLE`、`OTA_APP_LOADER`、`OTA_SECTOR` 分段产物。
4. **文档同步与提交签名**：
   - 新增/删除示例或改动构建/使用方式时，须同步更新 `README.md`、`README.zh-CN.md`、`README.html`（以及受影响的 `example/ai-thinker-demo/README.*` 与 HTML 侧边栏）。
   - `origin`（`cnb.cool`）开启了 GPG 提交签名校验，推送前请确保提交包含有效签名。

---

## 2. 常用命令速查（Linux GCC）

```bash
./scripts/setup-linux-env.sh                      # 首次搭建：安装锁定版 Arm GNU Toolchain 14.2.rel1 到 ~/.local 并自检
make check-env                                    # 检查当前机器编译/烧录环境是否就绪
make all-demos -j                                 # 全量编译全部 8 个自研示例
make DEMO=low_power_adv -j                        # 编译单个示例（支持 DEBUG=1 / SLEEP=0 / V=1）
make flash DEMO=low_power_adv PORT=/dev/ttyUSB0   # Linux UART ISP 烧录（默认保留 0x11004000 出厂 MAC/RF 校准；SLB 示例自动合入 slboot）
make monitor DEMO=low_power_adv PORT=/dev/ttyUSB0 # 打开串口日志监视器
make chipinfo PORT=/dev/ttyUSB0                   # 握手读取芯片版本与 Flash ID
make test-tools                                   # 运行 tools/gcc_build/ 主机工具单元测试
./scripts/check-sdk-pristine.sh                   # 校验原厂 SDK 核心目录零改动
```

> 烧录安全提示：`make flash` 默认自动解锁 Flash 并仅按 4 KB 扇区擦除，**不会破坏 `0x11004000` 出厂 MAC / 频偏 / 晶振校准值**；仅在明确需要全片清空时才附加 `ERASE_ALL=1`。

---

## 3. Skills 体系与引用规范

### 3.1 仓内专属 Skill（已随仓提供）

- **`.agents/skills/coder-pb-03/SKILL.md`**：PB-03（PHY6222 / PHY6252）专属开发指南，涵盖低耦合分层新建示例、模块化 Linux GCC 构建框架、64 KB SRAM / Retention 内存布局、PhyPlus OTA vs SLB OTA 选型、UART ISP 烧录协议以及 Keil/GCC 常见踩坑排障。开发或排查本仓库代码时按需加载。

### 3.2 配套公司通用 Skills（方式 A：外部按需安装）

本仓库推荐外部安装安信可官方技能仓库（`https://github.com/Ai-Thinker-AIoT/skills.git`）中的以下 **3 个通用 Skill**（不建议全量安装，避免 BL602/BL616/LoRa/MD5-OTA 等其他芯片 Skill 污染上下文）：

```bash
npx skills add Ai-Thinker-AIoT/skills \
  --skill ai-thinker-c-coding-standard \
  --skill embedded-code-review \
  --skill board-pins
```

### 3.3 公司通用 Skill 在本仓库的适用边界与覆盖规则

当上述公司通用 Skill 与 PB-03 SDK 实际架构存在差异时，**以本节与 `coder-pb-03` 为准**：

1. **`ai-thinker-c-coding-standard`**：
   - 仅应用于 `example/ai-thinker-demo/*/source/user_define/` 下**新增或重构**的业务代码（中文 Doxygen 函数头、4 空格、K&R 大括号、120 字符行宽、统一前缀）。
   - **严禁**为了套用规范去修改 `components/`、`lib/`、`misc/` 或重构原厂模板骨架文件（如 `main.c`、`OSAL_*.c`、`simpleBLEPeripheral.c`）。
2. **`embedded-code-review`**：
   - **跳过第 3 节（FreeRTOS 任务规范）**：PHY6222 / PB-03 运行的是 **PhyPlus OSAL 单线程协作式事件循环**，没有 FreeRTOS 多任务抢占。
   - 审查时重点核对 PB-03 专属风险：禁止在 OSAL 事件或 ISR 中长阻塞；ISR 与 Flash 擦写路径代码必须驻留 SRAM（不得放入 `XIP_OBJS`）；`SLEEP=1` 时确认 `_sram_end <= 0x1FFFC000`；避开 `P20` 上电拉高误入 DTM 模式。
3. **`board-pins`**：
   - 可用于快速查阅 `pb-03-kit` / `pb-03f-kit` / `pb-03m-kit` 引脚表，但接线或改引脚前务必对照本仓 `docs/` 与模组规格书二次核对（已知自动解析的 `pb-03f-kit.md` 将第 3 脚 `P31` 误标为 `GPIO11`）。
