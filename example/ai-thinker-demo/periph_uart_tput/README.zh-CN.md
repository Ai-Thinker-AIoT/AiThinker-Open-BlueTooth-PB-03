# periph_uart_tput —— 单从机双向 BLE-UART 透传 / 吞吐测试

> [English](README.md) | 中文

基于 `example/ble_peripheral/simpleBlePeripheral` 裁剪而来：单从机、单连接，
保留原厂的 2M PHY / DLE / 通知吞吐测试骨架，并移植了 multiconn 的
**AT 框架 + UART TX DMA + BLE UART Vendor Service（双向透传）**。

与 `example/ai-thinker-demo/multiconn` 的区别：

- 只有从机角色，没有 Central / 扫描 / 建链调度；
- 不包含 FS、PPSP、OTA（AT+UARTOTA）、DevInfo；
- 新增了 multiconn 缺失的 **UART → BLE** 方向，透传是双向的；
- Keil 实测：Flash 镜像 71,560 B（69.88 KB），RW+ZI 28,088 B（27.43 KB），
  SRAM 运行区 46.8 KB（到 ER_IROM2 还剩约 4.3 KB）。

## 1. 工程与构建

- 工程：`periph_uart_tput.uvprojx`（Keil MDK5 / ARMCC V5.06）或 `Makefile`（Linux GCC：`make -j` → `build/periph_uart_tput.hex`，根目录可执行 `make DEMO=periph_uart_tput -j`）
- 主要编译宏：`MAX_NUM_LL_CONN=1`、`MTU_SIZE=247`、`HOST_CONFIG=4`、
  `CFG_SLEEP_MODE=PWR_MODE_NO_SLEEP`、`DEF_GAPBOND_MGR_ENABLE=0`、`USE_FS=0`
- 新增源文件全部在 `source/user_define/`，未修改 `components/` 下 SDK 源码。

启动流程：

```
main()
 ├─ user_log_uart_init()        UART0 -> P32/P33 @1M（LOG）
 ├─ user_at_init()              UART1 -> P9/P10 @1M + DMA TX 引擎
 ├─ app_event_init()            应用事件层
 ├─ user_at_event_init()        +EVENT 上报
 └─ app_main() -> OSAL
      └─ SimpleBLEPeripheral_Init()
           ├─ UartService_AddService()
           ├─ user_at_ble_uart_init()   BLE UART 服务 RX 回调 + TIM5 守卫
           ├─ user_at_bind_task()       AT 解析移入任务上下文
           ├─ uart_bridge_init()        UART -> BLE 桥
           └─ user_ble_phy_init()       DLE 251 + LE 2M
```

## 1.1 资源占用（Keil MDK5 / ARMCC，-O3 实测）

| 项 | 值 |
|---|---|
| Code / RO-data | 66,972 / 2,604 B |
| Total RO | 69,576 B（67.95 KB） |
| Total RW（RW-data + ZI-data） | 28,088 B（27.43 KB） |
| Flash 镜像（Total ROM） | **71,560 B（69.88 KB）** |
| SRAM 运行区 `ER_IROM1` | **46,800 B**；到 `ER_IROM2`（0x1fffe000）还剩 4,344 B |
| XIP `ER_ROM_XIP` | 44,996 B / 131,072 B |

> 原厂 scatter 把 RF DTM/直测代码放在 0x1fffc000（16 KB），本 demo 的 SRAM
> 增量会与之重叠，因此把它移到 **0x1fffe000（4 KB）**；RF DTM 实际只占约
> 0xEC0。改动只在 `scatter_load.sct`，不影响 SDK。

## 2. 引脚

| 功能 | 引脚 | 参数 |
|---|---|---|
| AT / 透传 UART1 | P9=TX，P10=RX | 1000000 8N1 |
| LOG UART0 | P32=TX，P33=RX（仅 QFN32） | 1000000 |
| SWD | P02 / P03 | — |
| RF 直测入口 | P20 上电为高 | `rf_phy_direct_test()` |

> 1 Mbaud 是当前硬件/时钟方案下选定的速率（48 MHz 时 pclk/16 = 3 MHz，分频整数）。
> AT 串口同时是透传数据口。

## 3. GATT 服务

| 服务 | UUID | 特征 |
|---|---|---|
| AI-Thinker BLE UART | `55535343-FE7D-4AE5-8FA9-9FAFD205E455` | Char1 `49535343-8841-43F4-A8D4-ECBE34729BB3`：Write / WriteWithoutResp（手机→设备）<br>Char2 `49535343-1E4D-4BD9-BA61-23C647249616`：Read / Notify（设备→手机） |
| SimpleProfile | `0xFFF0` | 保留原有 Char6（0xFFF6 Notify）/ Char7（0xFFF7 控制）用于原厂吞吐/延迟测试 |

使用前请在手机端对 Char2 写 CCCD `01 00` 使能通知。

## 4. AT 命令（UART1，回车换行结尾）

| 命令 | 说明 |
|---|---|
| `AT` | 握手，返回 OK |
| `AT+HELP` | 列出命令 |
| `AT+VERSION` | 版本 |
| `AT+RAW` | 进入**双向**透传模式（`+++` 或断连退出） |
| `AT+STAT` | 统计：`RX/UART/DROP/DCNT/DRX/RFULL/UL/ULDROP/RETRY/RINGDROP/ATDROP/CONN` |
| `AT+STAT=0` | 清零统计 |
| `AT+PHY` | 查询当前**实际** PHY：`+PHY:CUR:2M,TX=2,RX=2,FMT=2` |
| `AT+PHY=1\|2\|4\|5` | 请求 1M / 2M / Coded S=8(125K) / Coded S=2(500K) PHY |
| `AT+DLEN=<27..251>` | 请求 DLE（建议 251），MaxTxTime 按当前实际 PHY 计算 |
| `AT+CONNINT=<units>` | 请求连接间隔，单位 1.25 ms（6=7.5 ms，12=15 ms） |
| `AT+RST` | 软复位 |

透传模式下：

- UART → BLE：所有串口字节进入 4 KB 环形缓冲，在任务上下文通过
  `UartService_SendNotify()` 发往 Char2；`blePending` 时保留数据并在 5 ms 后重试。
- BLE → UART：Char1 写入回调把数据直接送 UART TX（DMA 环 4 KB）；AT 模式下以
  `+DATA,<handle>,<len>,<hex>` 上报，RAW 模式下原样输出。
- `+++` 退出仍保留 1 s 前后守卫。

## 5. 吞吐配置

| 项 | 值 |
|---|---|
| 每事件包数 TX / RX | 5 / 5 |
| `LL_LINKBUF_CFG_NUM` | 8（= (5+5-2)×1） |
| LL 包版本 | BLE 5.1（251 字节 LL payload，MTU 247 → 244 字节通知） |
| 自动链路调优 | 连接后 300 ms 请求 DLE 251，再过 50 ms 请求 2M PHY |
| RF FIFO | `LL_HW_FIFO_TX_2K_RX_2K`（双向各 5×262 B ≈ 1.3 KB） |
| 系统时钟 | 48 MHz，`PWR_MODE_NO_SLEEP`（测试期） |
| OSAL 堆 | 4 KB + 512（5 个 244 B 通知排队 + GATT 消息） |

预期（244 B/包，理论值）：

| PHY | 包/事件 | 间隔 | 吞吐 |
|---|---|---|---|
| 1M | 5 | 15 ms | ≈81 kB/s（UART 1 Mbaud 零丢包基线） |
| 2M | 5 | 10 ms | ≈122 kB/s |
| 2M | 5 | 7.5 ms | ≈163 kB/s |
| 2M | 6 | 7.5 ms | ≈195 kB/s（临界） |

> 注意：AT UART 只有 1 Mbaud（≈100 kB/s 理论上限），所以 BLE↔UART 透传的
> 端到端吞吐会被 UART 卡在约 81~100 kB/s；若要验证 2M PHY 的空口上限，
> 请直接用 BLE 侧测试（SimpleProfile 通知测试或第二块 PB-03 作为 Central），
> 不要经过串口。

### 5.1 LE Coded PHY（125K / 500K）

- 命令：`AT+PHY=4`（S=8，125 kbps）、`AT+PHY=5`（S=2，500 kbps），
  编译开关 `USER_BLE_PHY_ENABLE_CODED` 默认开启（见 `user_ble_phy.h`）。
- `AT+PHY`（不带参数）查询**实际生效**的 PHY，返回
  `+PHY:CUR:<mode>,TX=<1|2|4>,RX=<1|2|4>,FMT=<1|2|3|4>`。
  TX/RX 是 BLE PHY 编码（1=1M、2=2M、4=Coded），FMT 是控制器 RF 包格式
  （1=1M、2=2M、3=500K、4=125K）。它读的是控制器连接上下文，不是最后一次
  请求；对端拒绝切换时这里仍保持原值，正好用来确认协商结果。
- **对端必须支持并接受 Coded PHY**：多数手机的协议栈不支持/不接受，建议用
  两块 PB-03 互测，或支持长距的中心/抓包器确认。
- 切到 Coded 后重新发一次 `AT+DLEN=251`：MaxTxTime 会按当前 PHY 重算
  （1M=2120、2M=1060、500K=4240、125K=16960 µs），返回
  `+DLEN:REQ,LEN=251,TIME=<µs>`。若返回 `+DLEN:ERR:busy`，说明控制器拒绝了
  该时间量（本 SDK 声明上限为 2120 µs），Coded 下只能用更小的包长。
- 251 B 的 DLE 包在 S=8 下空中时间约 16.7 ms，15 ms 间隔放不下：建议
  `AT+CONNINT=24`（30 ms）起，每事件 1 包；`5/5 + ExtendTRX` 的配置不适用。
- 有效吞吐约 **8~14 kB/s**（物理速率决定），比 1M 低约一个数量级。
- Coded 下 UART→BLE 方向会很快填满 4 KB 环（`RINGDROP` 上涨），测吞吐建议
  只压 BLE→UART 方向。
- 连接后自动调优仍会先请求 2M；若不想要这次切换，可把
  `USER_BLE_PHY_REQUEST_2M` 设为 0，再手动 `AT+PHY=4`。

## 6. 测试步骤

1. 烧录固件，AT 串口 1 Mbaud 打开，发 `AT` 应回 `OK`。
2. 手机连接设备，找到 `55535343-…` 服务，使能 Char2 通知。
3. 发 `AT+PHY=2`、`AT+DLEN=251`、`AT+CONNINT=6`（或 12）。
   **零丢包透传请用 1M PHY + 15 ms**（`AT+PHY=1` + `AT+CONNINT=12`，约 81 kB/s）；
   7.5 ms + 2M 的空口速率可到 120~160 kB/s，超过 1 Mbaud UART 的排水能力，
   `RFULL/DROP` 会持续增长——这是 UART 瓶颈，不是 BLE 丢包。
4. 发 `AT+RAW` 进入透传；串口打字 → 手机应收到通知；手机写 Char1 → 串口应收到数据。
5. 发 `+++`（前后各静默 1 s）退出，`AT+STAT` 查看双向字节数与丢包计数。
6. 分方向压力测试：
   - **手机 → 设备（Char1 Write Without Response）**：看 `DROP/DCNT/RFULL`；
     `DROP = RX - UART`，`RFULL = DCNT` 表示全部丢失都来自 UART TX DMA 环满。
   - **串口 → 手机**：看 `UL/ULDROP/RETRY/RINGDROP`；`ULDROP` 增长而 `UL=0`
     通常说明手机没有使能 Char2 的 CCCD 通知。
   - `AT+STAT=0` 清零后跑固定 10 s 再读，才能算吞吐（字节数 ÷ 时间）。

## 7. 已知约束

- 8/8 在**加密链路**上会出现 0x3D（MIC failure）立即断连；本项目明文
  （`DEF_GAPBOND_MGR_ENABLE=0`），但 `LL_HW_FIFO_TX_2K_RX_2K` 每方向只有
  2 KB，8×262 B=2,096 B 放不下，实际只能 7/7；5/5 是已验证的稳定配置。
- UART1 RX FIFO 只有 16 字节，1 Mbaud 下仅约 160 µs 余量；BLE 中断抢占时可能
  溢出。当前用 4 KB 软件环 + 任务上下文处理，若实测 `RINGDROP` 增长，请降低
  AT 波特率或增加硬件流控。
- UART1 双向同时跑满时，1 Mbaud 就是瓶颈；这是硬件/主机限制，不是 BLE 侧。
- `AT+STAT` 的 `RX` 是 BLE→UART 方向，`UL` 是 UART→BLE 方向。
- `DROP` 与 `DCNT/RFULL` 的关系：丢包按**整条通知**拒绝，单次约 244 B；
  `DROP / DCNT ≈ 244` 就说明是 UART TX DMA 环满导致的，而不是 ATT/BLE 层丢包。
- 4 KB TX 环只能吸收突发；持续过载时丢包是必然的。要零丢包，必须把 BLE
  输入速率压到 UART 排水能力以下（1M/15ms/5 包 ≈ 81 kB/s），或在应用层做
  BLE 流控（credit/stop notify）。
