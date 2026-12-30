# PB-03 历史实战踩坑与硬件排障手册

本文档沉淀自 `AiThinker-Open-BlueTooth-PB-03` 实际开发与客户问题排查，遇到对应症状时按条目直接定位。

---

## 1. Keil 注释 `watchdog_config()` 后仍重启/唤醒（压缩 RW 踩坏故障）

### 根因
核查 SDK 源码与 `lib/rf.lib` 反汇编确认：当注释掉 `watchdog_config()` 时，SDK **不会主动开启硬件看门狗**（`DEF_CLKG_CONFIG_1` 不含 `_CLK_WDT`、`jump_table_base[215]` 默认为 `0`、`osal_idle_task0` 仅在 `AP_WDT->CR & 1` 时喂狗）。

出现“注释看门狗后反而异常重启/唤醒”的常见真因有两类：
1. **Keil 启动阶段 `SystemInit()` 踩坏压缩 RW 流**：注释掉 `watchdog_config()` 使 Keil 移除 `watchdog.o`，改变了 SRAM 中压缩 RW 段的排布；Keil `startup_ARMCM0.s` 在 `__scatterload` 解压前调用 `SystemInit()` 向 `SystemCoreClock` 写 `25000000`，如果该地址恰好落在压缩数据区，就会踩坏未解压的 RW 流，导致全局变量（如 `s_config_swClk1`、睡眠状态）错乱并反复重启。
2. **Linux GCC 不受此问题影响**：Linux GCC 使用 `tools/gcc_build/port/startup_phy6222.S`，不编译 `startup_ARMCM0.s`/`system_ARMCM0.c`，也没有 Keil RW 原地压缩。

### 安全修复方式（针对 Keil 工程）
- **切勿直接拿原厂单个模板 `.s`/`.c` 批量覆盖全仓工程**：不同工程的 `Stack_Size` / `Heap_Size` 不同（如 `slboot` 栈空间紧张、`adc` 依赖较大堆，盲目覆盖会引发静默栈溢出或 `malloc` 失败），且外部文件常带 CRLF 换行与 `0600` 权限。
- **方案 A（最推荐、零改源码）**：Keil `Options for Target` → `Linker` → `Misc controls` 添加 `--datacompressor=off`（仅略增 ~1.5–2.5 KB `.hex`，彻底杜绝所有 `__scatterload` 前写 RW 的同类风险）。
- **方案 B（最小 4 行补丁）**：保留原工程 `Stack_Size`/`Heap_Size` 与向量表，仅在 `startup_ARMCM0.s` 注释 `LDR R0, =SystemInit` 与 `BLX R0`，并在 `system_ARMCM0.c` 去掉 `SystemCoreClock` 初值（迁入 ZI）及注释 `SystemInit()` 赋值。

---

## 2. 休眠前真正关闭看门狗，且唤醒后不再自动开启

若应用启动后曾开启过看门狗，后续业务要求在**休眠前彻底关狗且唤醒后保持关闭**：

### 机制要点
- **浅睡眠（`PWR_MODE_SLEEP`）**：唤醒路径 `wakeup_init1` 会按 `s_config_swClk1` 恢复时钟，并通过 `JUMP_FUNCTION(HAL_WATCHDOG_INIT)` 重新调用 `hal_watchdog_init()` 打开看门狗；且 DW_wdt 一旦使能只能靠复位 WDT 外设或关时钟停掉。
- **深睡/关机（`poweroff` / `enter_sleep_rtc_reset`）**：唤醒会冷启动重新执行 `main()`，若 `main()` 无条件调用 `watchdog_config()` 仍会被重新打开。

### 完整关狗与诊断步骤
1. 先在 `LOG_INIT()` 后打印状态定界硬件 WDT 是否真开着：
   ```c
   LOG("[WDT] rst=%d clk1=%x cr=%x jt=%x\n",
       g_system_reset_cause,
       AP_PCR->SW_CLK1 & _CLK_WDT,
       AP_WDT->CR,
       JUMP_FUNCTION(HAL_WATCHDOG_INIT));
   ```
2. 休眠前显式关闭硬件 WDT 并清除唤醒自动重开钩子：
   ```c
   extern uint32_t s_config_swClk1;
   s_config_swClk1 &= ~_CLK_WDT;          /* 防止 pwrmgr 唤醒恢复 WDT 时钟 */
   JUMP_FUNCTION(HAL_WATCHDOG_INIT) = 0;  /* 防止 wakeup_init1 重新调用 hal_watchdog_init */
   hal_clk_reset(MOD_WDT);                /* 复位 WDT 模块，将 AP_WDT->CR 清零 */
   hal_clk_gate_disable(MOD_WDT);         /* 关闭 WDT 时钟门控 */
   ```
3. 若走 `poweroff` / `rtc_reset` 冷启动路径，可在 `main()` 中结合 `g_system_reset_cause` 或 AON 标志位（注意 `AP_AON->SLEEP_R[0]`、`SLEEP_R[1]` 已被 SDK 占用）按需跳过 `watchdog_config()`。

---

## 3. `P20` 上电电平陷阱（误入 RF DTM 测试模式）

- SDK 多数示例的 `main.c` 在初始化末尾执行：
  ```c
  if (hal_gpio_read(P20) == 1) {
      rf_phy_direct_test();
  }
  ```
- **避坑**：若外部电路将 `P20` 上拉或接入直流信号（如当作 ADC/SPI 引脚时上电为高），模组上电会直接卡死在 RF DTM 测试模式，不广播且无业务日志。设计硬件或复用 `P20`（如 `periph_spi_bridge` 将其用作 SPI MISO）时须保证上电瞬间为低电平或在对应示例中移除该检测。

---

## 4. 零修改 SDK 接管外设中断（`JUMP_FUNCTION`）与 ADC 实战要点

在严禁修改 `components/` 的前提下，若原厂驱动回调性能/行为不足（如高速 ADC 连续采帧），可直接覆写 RAM 跳表（`0x1FFF0000`）：

- **接管中断**：将自定义 ISR 放进 SRAM（`_section_sram_code_` + `__attribute__((used))`），在初始化时写入 `JUMP_FUNCTION(<IRQ_HANDLER>) = (uint32_t)my_isr;`（例如 `ADCC_IRQ_HANDLER`）。
- **PHY6222 片内 ADC 实战经验**：
  - 仅支持 **0 ~ 3.3 V 单端输入**（严禁负压或超压），常用通道为 `P14 (ADC_CH2P_P14)`、`P11`/`P23`/`P24`/`P15`/`P20`（避开 `P20` 上电高电平）。
  - **丢弃前 2 个启动 64 点块**：实板实测 PHY6222 使能/重启 ADC 后，首个 FIFO 中断可能约 3 µs 就触发（残留/半满块），丢弃启动前 2 个块可将块间隔稳定在 ~196 µs（320K 档实测 ~325 kSPS 无抖动）。
  - **静默采帧降底噪**：RF TX 脉冲电流会串扰片内 ADC 底噪；高质量采集应采用「暂停 BLE 主动发包 → 采满整帧停 ADC → `MTU=247 + DLE=251 + LE 2M` 批量上报」策略。
  - **校准与微秒计时**：出厂校准值存于 `0x11001000`；高精度耗时可用 ROM `read_current_fine_time()`（1 µs 分辨率）。

---

## 5. Linux 大小写、GCC 14 告警与仓库协作踩坑

1. **Linux 大小写敏感**：Windows Keil 不区分 `#include` 大小写，迁到 Linux GCC 常因大小写不匹配报错（历史在 `ble_ping`、`multiconn` 及 `cbTimer.h` 均出现过）。每次修改后在 Linux 跑 `make all-demos -j` 验证。
2. **GCC 14 严格类型检查**：`toolchain.mk` 对只读 SDK 放行了 `-Wno-error=incompatible-pointer-types`，但对 `port/` 与开启 `APP_STRICT_WARNINGS=1` 的自研代码强制 `-Werror=implicit-function-declaration`，新代码须补全函数原型与精确指针类型。
3. **合并后多份 README 与 HTML 侧边栏漏项**：本仓库维护 3 份格式（`.md`、`.zh-CN.md`、`.html`）以及各页面内的 `<aside class="sidebar">`。多人并发新增示例或合并分支后，务必审计：
   - 根目录与 `example/ai-thinker-demo/` 的示例数量、目录树、表格/卡片一致；
   - 所有 HTML（含 `docs/PB-03F模组烧录指引.html` 与每个示例的 `README.html`）侧边栏列表一致且无断链。
4. **CNB 远端强制 GPG 签名**：推送 `origin`（`cnb.cool`）要求提交包含有效 GPG 签名；若被 `pre-receive hook declined` 拒绝，配置 `git config --global user.signingkey <KEY_ID>`、`commit.gpgsign true` 与 `export GPG_TTY=$(tty)`，再用 `git commit --amend -S --no-edit` 补签。
5. **警惕误提交缓存**：Python 运行脚本会在目录生成 `__pycache__/*.pyc`，推送前务必 `git status` 检查确认未误跟踪。

---

## 6. HardFault 崩溃日志解读与 `DEBUG_INFO` 日志分级

### 6.1 `DEBUG_INFO` 宏分级（见 `components/driver/log/log.h`）

| `DEBUG_INFO` 值 | `LOG(...)` | `AT_LOG(...)` / `LOG_DEBUG(...)` | 常见用法 |
| :---: | :---: | :---: | :--- |
| `0` | 关闭 | 关闭 | 量产/Bootloader（如 `slboot`） |
| `1` | 开启 | 关闭 | 常规应用默认（如 `low_power_adv`、`slb_ota`） |
| `2` | 关闭 | 开启 | 仅关注 AT / 调试日志 |
| `3` | 开启 | 开启 | 全量调试（如 `multiconn`） |

### 6.2 HardFault 现场还原与定位（`misc/jump_table.c`）

当芯片发生 HardFault 且 `DEF_HARD_FAULT_LOG_DEBUG=1` 时，`misc/jump_table.c` 的 `_hard_fault()` 会自动通过 **UART0 `P9 @ 115200`** 打印完整现场并停机（`while(1)`）：

```text
[Hard fault handler]
R0-R3        = 0x... 0x... 0x... 0x...
R4-R7        = 0x... 0x... 0x... 0x...
R8-R11       = 0x... 0x... 0x... 0x...
R12,SP,LR,PC = 0x... 0x... 0x... 0x...
PSR  = 0x...  ICSR = 0x...
[OSAL]idx <task_id> Func 0x<task_handler_addr> systick <tick> rtc <rtc>
-----------dump stack--------------
```

**快速定位死机源码行（Linux GCC 默认 `-g3` 带完整调试信息）**：
```bash
# 将日志中的 PC、LR、Func 地址直接还原为函数名与源码行号
arm-none-eabi-addr2line -e example/ai-thinker-demo/<demo>/build/<demo>.elf -f -i 0x<PC> 0x<LR> 0x<Func>

# 若 PC 落在 0x0000xxxx（芯片 ROM 内），查 misc/bb_rom_sym_m0.txt 找最近符号并回溯 LR
# 若需对照汇编与内存分布，查看 build/<demo>.map 或执行 make -C example/ai-thinker-demo/<demo> asm
```

常见 HardFault 诱因自查：
- Cortex-M0 **非对齐内存访问**（将未 4 字节对齐的 `uint8_t*` 强转为 `uint32_t*` 解引用，如 BLE/UART 协议包解析未用 `osal_memcpy` 或逐字节拼装）；
- Flash 擦写期间调用了位于 Flash XIP（`0x1102xxxx`）的函数或 ISR；
- 栈溢出（默认 `STACK_SIZE = 0x800` = 2 KB，函数内定义了大局部数组）；
- `SLEEP=1` 下变量落在未保持的 `RET_SRAM2`（`>= 0x1FFFC000`），唤醒后指针全变乱码。

---

## 7. Windows Keil MDK5 与 PhyPlusKit 同步/烧录要点

1. **双端工程 1:1 对齐清单**：新增 `.c` 文件、头文件目录、宏定义或调整 `XIP_OBJS` 时，若示例需支持 Keil，须同步更新：
   - `<demo>.uvprojx` 的源文件列表、Include Path、`Define` 宏；
   - `scatter_load.sct` 的 `ER_IROM1` / `ER_IROM2` / `ER_ROM_XIP` 布局；
   - 不提交 `.uvoptx`（个人调试配置）与 `.uvguix.*`。
2. **PhyPlusKit 烧录常见坑（详见 `docs/PB-03F模组烧录指引.md`）**：
   - **始终卡在 `UART TX ASCII: UXTDWU` 不出 `cmd>>:`**：最常见原因是 USB-TTL 的 3.3V 供电电流不足（尤其部分廉价转换板），改用外部 3.3V DC 稳压电源供电并与 USB-TTL **共地（GND）**；其次核对先点 `Connect` 发 `UXTDWU` **再**拔插 `VDD`/`GND` 复位，且 TX/RX 交叉正确。
   - **慎用全片 `Erase 512k`**：PhyPlusKit 默认点击 `Erase (512k)` 会清空 `0x11004000` 出厂 MAC，若执行了全片擦除，务必在 `Single` 标签页重新填写 `MAC` 再点 `Write`（Linux 端 `make flash` 则默认按 4 KB 扇区擦除，自动保留出厂 MAC/RF 校准）。
   - **SLB 示例（`slb_ota` / `multiconn`）首次烧录**：在 PhyPlusKit 必须通过 `HEX Merge` 合入 `slboot` + 应用 `.hex`（或按分区顺序刷写），切勿漏刷 `slboot` 或误刷原厂 `PB-03_v315_otaboot.hex`。
