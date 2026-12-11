# periph_spi_bridge —— 单从机 BLE ↔ SPI 从机透传骨架

> [English](README.md) | 中文

基于 `periph_uart_tput` 派生：BLE 侧仍是 UART Vendor Service（`55535343-…`），
但**数据通路改为 SPI0 从机 + DMA**，AT 串口只做控制/日志。

目标：去掉 1 Mbaud UART（≈100 kB/s）的瓶颈，把端到端上限交给 BLE 链路
（2M PHY + 5~6 包/7.5 ms，约 160~195 kB/s）。

## 1. 硬件连接

PB-03 做 **SPI 从机**，外部 MCU 做 SPI 主机（Mode 0，8 bit，MSB first）。

| PB-03 引脚 | 方向 | 说明 |
|---|---|---|
| P23 | 输入 | SPI0 SCK |
| P24 | 输入 | SPI0 SSN（每帧必须拉高一次） |
| P31 | 输入 | SPI0 MOSI（主机 → 设备） |
| P20 | 输出 | SPI0 MISO（设备 → 主机） |
| P32 | 输出 | **READY**：高 = 下一帧已装好，主机可以 clock |
| P9/P10 | — | AT 控制串口 1 Mbaud（板载 USB-UART） |

> **晶振区 P15/P16/P17 不能走信号**：P16=XTALI、P17=XTALO，P15 紧邻晶振。
> READY 用 P32（远离晶振区）；DATA/BUSY 不接，状态仍通过 MISO 帧头 flags 传递。
> **从机 LOG 已关闭（`DEBUG_INFO=0`）**，P32 让给 READY；所有统计走
> `AT+SPI` / `AT+TPUT`。
>
> PB-03F-Kit（PB-03F-Ku）其他占用：P25/P26/P27 没有引出；P7/P11/P18 是
> RGB 灯、P34 白灯、P0 黄灯、P15 Restore 键、P2/P3 SWD、P9/P10 USB-UART。
> 上表已避开。
>
> **P13 在模块表上有，但 SDK 的 `gpio_pin_e` 没有定义**；**P33 离晶振区太近**，
> 两者都不使用。MISO 用 P20。
>
> **代码注意**：`spi_Cfg_t` 的 `.MOSI/.MISO` 是按**主模式**命名的；从机模式下
> 驱动会把 `.MOSI` 映射成 MISO、`.MISO` 映射成 MOSI。`spi_slave.c` 里已经
> 按此交换（`.MOSI=GPIO_P20, .MISO=GPIO_P31`），**物理接线仍按上表同名对接**，
> 不要像 UART 那样交叉 MOSI/MISO。

## 2. 帧格式（双向相同，固定 248 字节）

| 偏移 | 内容 |
|---|---|
| 0 | magic `0xA5` |
| 1 | flags |
| 2 | sequence（每帧 +1） |
| 3 | payload length（0..244） |
| 4..247 | payload，不足 244 字节补 0 |

flags：

| bit | 方向 | 含义 |
|---|---|---|
| 0 | MISO | RX_BUSY：设备 SPI→BLE 环水位高，主机暂停发送 |
| 1 | MISO | TX_DATA：设备有数据要发给主机 |
| 2 | MOSI | HOST_VALID：主机本帧 payload 有效 |
| 3 | MISO | BLE_UP：BLE 链路已连接；为 0 时设备会丢弃 SPI→BLE 数据 |

每个 SSN 低电平周期必须正好 248 个字节（248 个 SCK）。帧内不做握手，
流控完全通过 MISO 的 RX_BUSY/TX_DATA/BLE_UP flags 完成。

## 3. 主机侧时序（伪代码）

```c
uint8_t last_flags = 0;
for (;;) {
    /* P32 READY: high = slave has armed the next frame.  Never clock while
       it is low (slave is processing/re-arming the previous frame). */
    while (!gpio(READY)) delay_ms(1);

    /* RX_BUSY is still available in-band from the previous MISO header. */
    if (has_data_to_send && !(last_flags & 0x01)) {
        tx[0] = 0xA5;
        tx[1] = 0x04;                 /* HOST_VALID */
        tx[2] = seq++;
        tx[3] = len;                  /* <= 244 */
        memcpy(&tx[4], data, len);
    } else {
        tx[0] = 0xA5; tx[1] = 0; tx[2] = seq++; tx[3] = 0;
    }

    assert_ssn();
    spi_transfer_248_bytes(tx, rx);   /* 全双工 */
    deassert_ssn();

    if (rx[0] == 0xA5 && rx[3] <= 244 && (rx[1] & 0x02))
        handle_device_data(&rx[4], rx[3]);

    last_flags = rx[1];

    if (!(rx[1] & 0x08))              /* BLE_UP == 0 */
        wait_for_ble_link();
}
```

说明：

- 主机每帧都可以"发自己的数据 + 收设备的数据"，是全双工。
- 没有数据要发时仍然可以 clock 一个 `len=0` 的轮询帧来取设备数据；
  也可以只在 MISO header 的 `TX_DATA`(bit1) 为 1 时才轮询。
- **READY(P32) 是主机的节拍**：从机装帧完成拉高，处理/重装期间拉低；主机只在
  高电平时 clock。这样主机不会打进从机的 RX FIFO overrun / TX underrun 窗口，
  `ERR` 可保持 0。
- 实际帧率 = 从机应用任务的服务能力（实测约 442~496 帧/s，即约 **97~109 kB/s**，4 MHz），
  主机定时器的 1 ms 只是重试间隔/上限，不是实际帧率。
- 若主机在 248 字节前后多 clock 或少 clock，DMA 会 underrun/overrun；
  必须保证精确 248 字节。

## 4. BLE 侧

- 服务：`55535343-FE7D-4AE5-8FA9-9FAFD205E455`
  - Char1 `49535343-8841-43F4-A8D4-ECBE34729BB3`：Write / WriteWithoutResp（手机→设备）
  - Char2 `49535343-1E4D-4BD9-BA61-23C647249616`：Read / Notify（设备→手机）
- 手机必须先对 Char2 写 CCCD `01 00` 使能通知，否则 `UartService_SendNotify()`
  返回 `bleNotReady`，SPI→BLE 数据会被丢弃并计入 `ULDROP`。
- 连接后自动：300 ms 请求 DLE 251，再过 50 ms 请求 LE 2M；可用 AT 命令覆盖。

## 5. AT 命令（UART1，P9/P10 @1 Mbaud）

| 命令 | 说明 |
|---|---|
| `AT+SPI` | 查询：`+SPI:EN=1,SRX=..,STX=..,FRM=..,ERR=..,UL=..,ULDROP=..,RETRY=..,TXDROP=..,RXDROP=..,TXQ=..,RXQ=..,CONN=1,ARM=1` |
| `AT+SPI=1\|0` | 使能/关闭桥接（关闭时停止收发，计数保留） |
| `AT+SPI=R` | 清零统计 |
| `AT+STAT[=0]` | 同 `AT+SPI` / 清零 |
| `AT+TPUT[=1\|0\|<sec>]` | 周期吞吐/丢包报告：**上电自动 1 Hz**；`=1`=每秒；`=<sec>`=每 sec 秒（1..60）；`=0`=停止 |
| `AT+PHY=1\|2` | 请求 1M / 2M PHY |
| `AT+DLEN=<27..251>` | 请求 DLE |
| `AT+CONNINT=<1.25ms单位>` | 请求连接间隔（6=7.5 ms，12=15 ms） |
| `AT+RST` | 软复位 |

统计含义：

- `SRX/STX`：SPI 主机→设备 / 设备→主机的有效 payload 字节
- `FRM/ERR`：SPI 帧数 / magic 或长度错误
- `UL/ULDROP/RETRY`：BLE 通知成功 / 失败（无链路或 CCCD 未开）/ blePending 重试
- `TXDROP`：手机→SPI 的 4 KB 环满丢弃（主机读得太慢）
- `RXDROP`：SPI→手机 4 KB 环满丢弃（主机发得太快或 BLE 排不出去）
- `TXQ/RXQ`：两个环当前占用
- `CONN/ARM`：BLE 已连接 / SPI 已装帧

### AT+TPUT 自动吞吐/丢包报告

**上电自动开启 1 Hz 报告**（`user_at_cmd_tput_start(1000)`），不需要手动发
`AT+TPUT=1`；`AT+TPUT=0` 可停止。

```
AT+TPUT=1        // 每秒一行（重新开启）
AT+TPUT=5        // 每 5 秒一行
AT+TPUT=0        // 停止
AT+TPUT          // 单次立即输出
```

输出示例：

```
+TPUT:dt=1000,SRX=0,STX=100000,UL=0,LDROP=0,RXDROP=0,TXDROP=0,RETRY=0,FRM≈442~496,ERR≈1~14,LOSSD=0.0,LOSSU≈0~3%,TXQ≈0~4KB,RXQ=0,C=1,A=1,N=0,M=247
```

| 字段 | 含义 |
|---|---|
| `dt` | 本次统计间隔（ms） |
| `SRX/STX` | 主机→设备 / 设备→主机 payload 速率（B/s） |
| `UL` | 交给 BLE 通知的速率（B/s） |
| `LDROP/RXDROP/TXDROP` | ULDROP / RX 环满 / TX 环满 的速率（B/s） |
| `RETRY` | 本周期 `blePending` 次数 |
| `FRM/ERR` | SPI 有效帧/错误帧速率（帧/s） |
| `LOSSD` | 主机→手机丢包率 % = `(ULDROP + RXDROP) / SRX` |
| `LOSSU` | 手机→主机丢包率 % = `TXDROP / (STX + TXDROP)` |
| `TXQ/RXQ` | 两个环当前占用 |
| `C/A` | BLE 已连接 / SPI 已装帧 |
| `N` | 手机是否已使能 Char2 通知（CCCD）；**C=1 但 N=0 时 `LDROP/LOSSD` 必然增长** |
| `M` | 当前 ATT MTU；`M=23` 说明手机没协商大 MTU，通知只能 20 B/包 |

> 每次报告后自动重新取基线，所以数字是“上一周期”的速率；
> `AT+SPI=R` 也会重置基线和累计计数。AT+TPUT 走 1 Mbaud AT UART，
> 不占用 SPI 数据通路。

## 6. 资源占用（Keil MDK5 / ARMCC 实测）

| 项 | 值 |
|---|---|
| Total RO | 64,792 B（63.27 KB） |
| Total RW（RW+ZI） | 28,672 B（28.00 KB） |
| **Flash 镜像（Total ROM）** | **65,352 B（63.82 KB）** |
| SRAM `ER_IROM1` | 46,056 B；到 0x20000000 还剩约 **13.0 KB** |
| XIP `ER_ROM_XIP` | 45,360 B / 128 KB |

> 本 demo 把 P20 用作 SPI MISO，同时移除了原厂 P20 高电平进 DTM 的检查，
> 因此 `scatter_load.sct` 里的 `ER_IROM2`（RF DTM/直测代码）已删除，链接器
> 也把 `rf_phy_direct_test()` 等未引用代码裁掉，Flash 因此比 UART 版更小。

与 `periph_uart_tput` 相比：去掉 4 KB UART TX DMA 环和 4 KB BLE→UART 环，
新增 **4 KB + 4 KB** SPI 双向环和 2×248 B 帧缓冲，SRAM 与 UART 版基本相当
（ER_IROM1 46,056 vs 46,800），仍余约 13 KB。

## 6.1 SPI 服务位置（P1 拆分版）

- **DMA RX ISR**（`spi_dma_rx_done -> spi_slave_process_isr`）只做：
  解析 MOSI、`rx_push`、`tx_consume/tx_peek`、填好下一帧 MISO；
- **重新装帧**（`hal_dma_config/start` + `S->DMACR` + READY 拉高）在应用任务
  的 `spi_slave_rearm()` 里执行，**不在 `hal_DMA_IRQHandler` 回调内**：
  DMA 驱动在回调前已经 `hal_dma_stop_channel(ch)`，在回调里重配同一通道会和
  handler 自身状态冲突，实测 `ERR` 会从十几涨到 200/s；
- 应用任务 = `spi_slave_rearm() + spi_bridge_drain_ul()`：把 SPI→BLE 4 KB 环
  按每事件最多 8 个 notify 排给 BLE；
- 环索引为 `volatile` 单生产者/单消费者，16 位索引在 Cortex-M0 上原子。

## 7. 构建

- 工程：`periph_spi_bridge.uvprojx`（Keil MDK5 / ARMCC V5.06）或 `Makefile`（Linux GCC：`make -j` → `build/periph_spi_bridge.hex`，根目录可执行 `make DEMO=periph_spi_bridge -j`）
- 关键宏：`DMAC_USE=1`（打开 SPI 驱动的 DMA 代码）、`MAX_NUM_LL_CONN=1`、
  `MTU_SIZE=247`、`HOST_CONFIG=4`、`CFG_SLEEP_MODE=PWR_MODE_NO_SLEEP`
- 新增源文件：`source/user_define/spi_slave.c`、`spi_bridge.c`；
  SDK 源文件：`components/driver/spi/spi.c`、`components/driver/dma/dma.c`
- 未改动 `components/` 下任何源码。

## 8. 已知限制

- 这是**骨架**：帧格式没有 CRC、没有重传；主机侧需要按上面的时序实现。
- 设备在 **DMA RX ISR 中解析**、应用任务中 `spi_slave_rearm()`；主机应等
  **P32 READY=1** 再 clock。若不用
  READY（`MASTER_USE_READY=0`），帧间隔必须放到 2~3 ms 以上，否则会撞上
  重装窗口。
- SPI 从模式的 SDK 驱动示例较少；本 demo 的 DMA 装帧是自定义的。若主机
  clock 数不精确或 READY 接线错误，会出现 `ERR` / 数据错位。
- 手机没使能 Char2 CCCD 时，SPI→BLE 数据会被丢弃（`ULDROP` 增长）。
- BLE 未连接时，SPI→BLE 数据直接丢弃（MISO 的 `BLE_UP=0`）。
- 本项目**明文**，8/8 可用；加密链路的 0x3D MIC failure 不适用（不加密）。
  若未来启用加密，8/8 必须重新验证，5/5 回退。
- `user_ble_phy.c` 的 LL HW FIFO 已按**单向下行 8/8**设为
  `LL_HW_FIFO_TX_1K_RX_3K`：8×262 B=2,096 B 需要 3 KB RX 半区；
  双向 8/8 放不下 4 KB 总 FIFO，双向请用 `TX_2K_RX_2K` + 7/7。
- 主机 4 MHz、从机 ISR 解析 + 应用任务 re-arm：8 帧/事件 ≈ 3.97 ms，
  可塞进 7.5 ms 连接事件；理论目标 ~160 kB/s，实测下行约 100~106 kB/s。
- 4 MHz MISO 约 8% 错帧（杜邦线/信号完整性），可优先改善线材或回退 2 MHz。
- 8/8 尚未完全吃满：实测约 505 帧/s，8 包/事件需约 1065 帧/s；
  瓶颈在应用任务 re-arm。
- 手机写入突发时 4 KB TX 环会满，偶发 TXDROP / LOSSU（实测约 2.7%）。
- SPI 时钟建议 4~8 MHz；上表 4 个脚（P20/P23/P24/P31）在 PB-03F-Kit 上
  均可用，且都在 SDK 的 `gpio_pin_e` 里；已避开晶振区（P15/P16/P17）、
  LED、SWD、UART 等占用脚。
- 本 demo 把 P20 用作 MISO，因此 **P20 高电平进 RF DTM 的原厂入口已禁用**；
  `scatter_load.sct` 里的 DTM/直测区域也已删除。
