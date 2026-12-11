# spi_master_test —— 给 periph_spi_bridge 用的 SPI 主机测试固件

> [English](README.md) | 中文

另一块 PB-03 烧这个固件，作为 **SPI0 主机**去 clock `periph_spi_bridge`
（SPI 从机）。它不做 BLE，只负责按 248 字节帧格式收发并打印结果。

## 1. 接线（两块 PB-03，3.3 V，共地）

| 主机 PB-03（本固件） | 方向 | 从机 PB-03（periph_spi_bridge） |
|---|---|---|
| P23 SCK（输出） | → | P23 SCK（输入） |
| P24 SSN（输出） | → | P24 SSN（输入） |
| P31 MOSI（输出） | → | P31 MOSI（输入） |
| P20 MISO（输入） | ← | P20 MISO（输出） |
| P32 READY（输入） | ← | P32 READY（输出） |
| GND | — | GND |

> **READY 握手在 P32**：从机装好下一帧后把 P32 拉高，主机只在 READY=1 时
> 才 clock；从机处理/重装期间 READY=0，主机等待。P32 远离 P15/P16/P17
> 晶振区。从机 LOG 已关闭（`DEBUG_INFO=0`），P32 让给 READY。
>
> PB-03F-Kit 上 P25/P26/P27 未引出，P34 是白灯、P7/P11/P18 是 RGB、
> P0 是黄灯、P15 是 Restore 键、P2/P3 是 SWD——上表已避开。P13 SDK 没有
> 定义、P33 离晶振区太近，都不使用。

主机日志串口：**UART0，P9=TX / P10=RX，115200 8N1**（`LOG_INIT()`）。
从机控制串口仍是 P9/P10 @1 Mbaud，注意两块板的串口不要接错。

## 2. 它做什么

- SPI0 主机，**4 MHz**（默认），Mode 0，8 bit；杜邦线/信号完整性差时回退 2 MHz；
- **TX/RX 都走 DMA（CH1/CH2）**，整帧 248 字节期间 CS 保持有效，避免轮询
  方式在 FIFO 补充间隙拉 CS 导致从机帧错位；
- 每 **1 ms** 定时器重试 clock 一帧；**READY(P32)=0 时跳过并等下次**，所以
  实际帧率由从机 ISR 解析 + 应用任务 re-arm 决定（4 MHz 目标约 600+ 帧/s），
  不会打进从机重装窗口；
- `MASTER_TX_ENABLE=1` 时每帧发 244 字节 payload；**默认 0**，只发轮询帧
  （`len=0`），用于单独测**手机→主机**下行；
- 上一帧 MISO 的 RX_BUSY(bit0) 为 1 时，本帧只发轮询（`len=0`）；
- `MASTER_LOG_DATA=0` 时只打印 header 统计，不逐帧打印 payload；

日志示例：

```
[SPI-M] master test start, init=0, 4 MHz mode0, frame 248 B
[SPI-M] P23=SCK P24=SSN P31=MOSI P20=MISO P32=READY(in); 1 ms period, TX=0
[SPI] dev seq=12 fl=0B len=8 data=57 4F 52 4C 44 0A ...     <- 仅 MASTER_LOG_DATA=1
[SPI] frm≈505 err≈8% tx=0B/s rx≈100~106kB/s ble=1 busy=0
```

`fl` 位：bit0 RX_BUSY、bit1 TX_DATA、bit3 BLE_UP。

## 3. 测试步骤

1. 从机烧 `periph_spi_bridge/bin/periph_spi_bridge.hex`；
2. 主机烧 `spi_master_test/bin/spi_master_test.hex`；
3. 按上表接线（**含 P32 READY**），两块板共地，主机 P9/P10 接 USB 串口 @115200；
4. 上电：
   - 主机日志出现 `master test start, init=0` 和 `P32=READY(in)`；
   - 从机 AT 串口发 `AT+SPI`，应看到 `ARM=1`；
5. 手机连接从机，连续对 **Char1** 做 Write Without Response（仅下行测试）：
   - 从机 `AT+SPI` 的 `CONN=1`；
   - 主机日志 `ble=1`，`frm≈505`、`err≈8%`（4 MHz MISO；READY 门控）；
6. 观察从机 `AT+TPUT`：
   - `STX` = 下行吞吐；
   - `FRM≈442~496`、`ERR≈1~14`；
   - `TXDROP≈0`（手机突发时偶发）、`TXQ≈0~4 KB`、`LOSSU≈0~3%`；
   - `C=1`；`N`/`SRX`/`UL` 在单向下行时可以忽略。
7. 若要测主机→手机（上行），把主机 `MASTER_TX_ENABLE` 改回 1，并在手机上
   使能 Char2 的 CCCD。

## 4. 常见问题

| 现象 | 排查 |
|---|---|
| 主机日志完全没有 | P9/P10 串口接错或波特率不是 115200 |
| `init != 0` | SPI0 初始化失败，检查工程是否带 `components/driver/spi/spi.c` 和 `DMAC_USE=1` |
| `frm=0` | SCK/SSN 没接、从机没供电/没烧从机固件、或从机 SPI 初始化失败 |
| `frm` 持续为 0 且 READY 一直低 | P32 没接/接反，或从机 `spi_slave_init` 失败（`AT+SPI` 的 `ARM=0`） |
| `dma start error` | DMA 通道 CH1/CH2 配置失败，检查 `DMAC_USE=1` 和 `dma.c` |
| `dma timeout` | 从机没有回数据：检查 SCK/SSN/MOSI/MISO 接线、Mode 0、248 字节帧 |
| `ble=0` | 手机没连上从机 |
| 手机收不到 `MASTERx` | 手机没使能从机 Char2 的 CCCD（从机 `ULDROP` 会增长） |
| 主机看不到手机数据 | 手机没写 Char1，或从机 `TXQ` 为 0 |

## 5. 可调参数

在 `Source/dmAc_demo.c` 顶部：

| 宏 | 默认 | 说明 |
|---|---|---|
| `MASTER_FRAME_PERIOD_MS` | **1** | 帧周期；默认 1 ms（仍 >=500 µs） |
| `MASTER_SEND_EVERY` | **1** | 每 N 帧发一次 payload；默认每帧都发 |
| `MASTER_PAYLOAD_LEN` | **244** | 主机→手机 payload 长度；默认满 payload |
| `MASTER_LOG_DATA` | **0** | 默认关闭每帧 `dev ... data=...` 打印；只有调试时设 1 |
| `MASTER_STAT_PERIOD_MS` | 1000 | 每秒打印一次 `frm/err/tx B/s/rx B/s` |
| `MASTER_TX_ENABLE` | **0** | 0=只下行（只发轮询帧）；1=同时发主机→手机 payload |
| `MASTER_USE_READY` | **1** | 1=等 P32 READY 再 clock；0=只靠帧周期（不推荐） |
| `MASTER_SPI_BAUD` | **4000000** | SPI 时钟；4 MHz 才能喂满 8 包/事件；线材差时回退 2000000 |

注意：默认有 P32 READY 握手，主机不会在从机重装窗口内 clock；`MASTER_FRAME_PERIOD_MS`
只是**重试间隔/上限**，实际帧率约 505 帧/s（4 MHz；理论上限 660，应用任务 re-arm 限制）。
`MASTER_USE_READY=0` 时才需要把帧周期放到 >=2~3 ms 来避开重装窗口。

## 5.1 压测吞吐量

主机侧建议配置：

```c
#define MASTER_FRAME_PERIOD_MS  1      // 重试间隔；READY 门控实际帧率
#define MASTER_SEND_EVERY       1      // TX=1 时每帧都发
#define MASTER_PAYLOAD_LEN      244    // TX=1 时满 payload
#define MASTER_LOG_DATA         0      // 关每帧数据打印
#define MASTER_STAT_PERIOD_MS   1000   // 每秒一行速率
#define MASTER_TX_ENABLE        1      // 双向压测；只测下行用 0
```

- 主机日志变成每秒一行：
  ```
  [SPI] frm≈505 err≈8% tx≈123000B/s rx=...B/s ble=1 busy=0
  ```
  `frm` 是 READY 门控后的实际帧率（实测约 505 帧/s；理论上限 660，应用 re-arm 限制）；
  `tx` = 主机发给从机的 payload 字节/秒；`rx` = 主机从从机收到的 payload 字节/秒。
- 从机用 `AT+PHY=2`、`AT+DLEN=251`、`AT+CONNINT=6`（或 12）；
- 手机使能 Char2 通知后，从机 `AT+SPI=R` 清零，跑 10~60 秒，再 `AT+SPI`。

压测结束后按从机 `AT+SPI` 计算（T = 运行秒数）：

| 方向 / 指标 | 吞吐 | 丢包率 |
|---|---|---|
| 主机 → 手机（BLE 通知） | `UL / T` | `(ULDROP + RXDROP) / SRX` |
| 手机 → 主机（SPI 读取） | `STX / T` | `TXDROP / (STX + TXQ + TXDROP)` |
| SPI 帧 | `FRM / T` | `ERR / (FRM + ERR)` |
| 端到端（手机 App 计数） | 手机收到 / T | `(手机发送 − 手机接收) / 手机发送` |

补充：

- `SRX` 是主机→从机的 payload 总量，`UL` 是其中已交给 BLE 通知的量，
  `RXQ` 是仍留在 SPI→BLE 环里的量，三者满足
  `SRX ≈ UL + ULDROP + RXDROP + RXQ`（还需等 BLE host 队列排空）。
- `STX` 是手机→主机的 payload 总量，`TXQ` 是还留在 BLE→SPI 环里的量，
  `TXDROP` 是环满丢弃量。
- `RETRY` 是 `blePending` 背压次数，不算丢包；`ERR` 是 SPI 帧 Magic/长度错。
- 手机 App 的收发计数是最准确的端到端依据；从机计数用于判断丢在桥的哪一段
  （`RXDROP` = SPI→BLE 环满，`ULDROP` = 无链路/CCCD 未开，`TXDROP` = BLE→SPI 环满）。
- `115200` LOG 只需**精简**，不需要提高：它只承载每秒一行统计，不是数据通路；
  压测时不要开 `MASTER_LOG_DATA=1`。如果要非常详细的日志，再把主机 LOG
  UART 提到 1 Mbaud（同时改上位机波特率），但会占用任务时间，不建议在压测时开。

## 5.2 仅下行（手机 → 从机 → SPI 主机）

主机默认就是这个模式：`MASTER_TX_ENABLE=0`，只发 `len=0` 的轮询帧，不产生
主机→手机的数据。

**手机侧**：只需要连接从机，并连续对 Char1 做 **Write Without Response**；
这个方向**不依赖 Char2 CCCD**（`N=0` 也正常）。

**主机日志**（每秒一行）：

```
[SPI] frm≈505 err≈8% tx=0B/s rx≈100~106kB/s ble=1 busy=0
```

- `tx=0`：主机没有发 payload；
- `rx` = 主机从从机读到的手机数据速率；
- `frm≈505/s`（P32 READY 门控；理论上限 660，应用任务 re-arm 限制）、`err≈8%`（4 MHz MISO）。

**从机 `AT+TPUT`**（每秒一行）：

```
+TPUT:dt=1000,SRX=0,STX=...,UL=0,LDROP=0,RXDROP=0,TXDROP=0,RETRY=0,
      FRM≈442~496,ERR≈1~14,LOSSD=0.0,LOSSU≈0~3%,TXQ≈0~4KB,RXQ=0,C=1,A=1,N=0,M=247
```

| 指标 | 只看这些 |
|---|---|
| 下行吞吐 | `STX`（B/s），或主机 `rx` |
| 下行丢包率 | `TXDROP / (STX + TXQ + TXDROP)`，正常应为 0 |
| 主机侧帧错误 | 主机 `err`；主机的 `rx` 与从机 `STX` 不一致时，差值是 SPI 帧错误造成的 |
| 环占用 | `TXQ` 应很小；`TXQ` 持续接近 4 KB 说明主机读得太慢 |
| 无关字段 | `SRX`、`UL`、`LDROP`、`LOSSD`、`N` 在这个单向下行测试里都为 0/无意义 |

> 下行不需要 Char2 CCCD，所以 `N=0` 是正常的；`M` 仍表示手机协商到的 MTU，
> `M=23` 时每次 Write 只有 20 B，速率会低。
> READY 门控下，主机实际读取能力 = 从机服务帧率 × 244 B（4 MHz 目标
> 约 505 × 244 ≈ 123 kB/s；手机写入 100~125 kB/s 时偶发 `TXDROP`（约 0~3%）。

## 6. 构建

- 工程：`spi_master_test.uvprojx`（Keil MDK5 / ARMCC V5.06）或 `Makefile`（Linux GCC：`make -j` → `build/spi_master_test.hex`，根目录可执行 `make DEMO=spi_master_test -j`）
- 基于 SDK 的 `example/peripheral/dmac` 主模式 SPI 工程改写；
- 编译：**0 Error(s)，0 Warning(s)**。
