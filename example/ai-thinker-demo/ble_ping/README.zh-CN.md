<div align="center">

# BLE Ping — 主机 ↔ 从机往返时延测试

</div>

[![English](https://img.shields.io/badge/English-README-blue)](README.md)

| 项目 | 说明 |
|------|------|
| SDK | PHY62XX_SDK_3.1.5（PHY6222 / PHY6252，PB-03 模块） |
| 示例目录 | `example/ai-thinker-demo/ble_ping` |
| 工程文件 | `ble_ping/ble_ping.uvprojx`（Keil MDK5 / ARMCC V5.06）<br>`ble_ping/Makefile`（Linux GCC） |
| 输出 | `Objects/ble_ping.hex`（Keil）/ `build/ble_ping.hex`（Linux GCC）（同一份固件烧两块板） |

---

## 1. 概述

用两块 PB-03 测 **应用层往返时延（RTT）**，语义类似 `ping`：

```
Pinger（Central / 主机）                       Responder（Peripheral / 从机）
  t0 ── WriteNoRsp {magic, seq, flags, ...} ──►
                                                GATT 写回调里立即 Notify(原样回显)
  t1 ◄──────────────────────────────────────────
  RTT = t1 - t0（同一块板计时，无需两端时钟同步）
```

- 主机记录 `t0`/`t1`，统计 **min / avg / max / P50 / P95 / P99 / 抖动 / 丢包**；
- 从机在 GATT 写回调里立即调用 Notify 回显；但从机回调、L2CAP/GATT 任务和主机
  GAP 回调仍会跨连接事件，所以应用层 RTT 通常明显大于单个/两个事件；
- 同一份固件烧到两块板，角色用 `AT+ROLE=0|1` 在运行时切换，默认是 Responder；
- 可选 `Write Request + ATT Response` 模式（`AT+PING=...,1`），用于对比 ATT 层 ACK 时延。

### 1.1 为什么 RTT 不是固定值

BLE 的收发由 **连接事件（Connection Event）** 驱动，RTT 会被连接间隔（CI）量化：

- 主机的写命令落在下一个连接事件；
- 从机的 GATT 回调在事件结束后才把 Notify 入队，通常到 **下一个** 连接事件才发出；
- **事件级**的最小往返大约是 [CI, 2×CI]，取决于写命令相对于连接事件的相位；
- **应用层实测**（从 `t0` 到主机 `dataNotify` 回调的 `t1`）还要经过 GATT/L2CAP/
  主机 GAP 的任务跳转，双角色栈上通常约 **3~4×CI**，不要把它当成空中时延。

所以统计应看 **分布和百分位**，而不是只看平均值。事件级理论下限（8 字节、Notify 模式）：

| CI | 理论下限（接近 CI） |
|----|---------------------|
| 7.5 ms | ≈ 7.6 ms |
| 15 ms | ≈ 15 ms |

**实测注意**：ping 由 OSAL 定时器发起，写命令通常落在连接事件之后，RTT 会包含
“等待下一个事件”的相位。当前固件在 **CI=7.5 ms（GAP 6 单位）、100 次、8 字节、
Notify 模式** 下的实测为：min 25.1 ms，avg 27.3 ms，P50 25.75 ms，P95 33.75 ms，
max 48.2 ms，抖动 2.72 ms，丢包 0。这个结果约为 3~4×CI，包含从机通知路径的
OSAL 调度和定时器相位，不代表 BLE 空中时延。

> 早期版本把控制器内部的 `curParam.connInterval`（625 µs 单位）直接当成 GAP 的
> 1.25 ms 单位显示，所以 `CUR=12` 看起来像 15 ms，实际是 **7.5 ms**。当前固件已
> 除以 2，`AT+CONNINT` 同时输出 `US`，不会再误判。

---

## 2. 编译与烧录

1. **Keil MDK5**：打开 `ble_ping.uvprojx` 并 Rebuild（产出 `Objects/ble_ping.hex`）；
   **Linux GCC**：在本目录执行 `make -j`（或在仓库根目录执行 `make DEMO=ble_ping -j`），产出 `build/ble_ping.hex`；
2. 将 `.hex` 烧录到 **两块** PB-03；
3. 两块板使用同一固件，不需要改代码或换工程。

命令行编译（可选）：

```bash
# Keil MDK5
UV4.exe -b ble_ping.uvprojx -j0 -o build.log
# Linux GCC
make -j
```

资源占用（ARMCC V5.06，当前工程）：

| 项目 | 数值 |
|------|------|
| Code | 112,748 B |
| RO-data | 3,388 B |
| RW-data + ZI-data | 27,548 B |
| Flash 镜像（Total ROM） | 116,608 B |
| `ER_IROM1`（SRAM 代码区） | 0xE500 / 0xE7C8，余 696 B |
| `ER_ROM_XIP` | 0x14434 / 0x1C000 |

> `ping_app.o` / `ping_at.o` / `ping_link.o` 已放入 `ER_ROM_XIP`，因为 `ER_IROM1`
> 在 multiconn 基线上已接近满。原始 RTT 样本环为 128 条（覆盖默认 100 次 ping），
> 直方图保留全量统计。

---

## 3. 引脚

| 功能 | 引脚 | 参数 |
|------|------|------|
| AT 命令 / 控制 | P9 = TX，P10 = RX | 1000000 8N1 |
| LOG | P32 = TX，P33 = RX（QFN32） | 1000000 |
| SWD | P02 / P03 | — |

> AT 串口是控制口，不是本次测试的数据通路；ping 数据全部走 BLE。
> 不要把 LOG 或 AT 的打印放在 notify 回调里，否则会污染 RTT。

---

## 4. GATT 服务

复用 AI-Thinker BLE UART 服务：

| 服务 | UUID | 特征 |
|------|------|------|
| AI-Thinker BLE UART | `55535343-FE7D-4AE5-8FA9-9FAFD205E455` | Char1 `49535343-8841-43F4-A8D4-ECBE34729BB3`：Write / WriteWithoutResp（主机 → 从机）<br>Char2 `49535343-1E4D-4BD9-BA61-23C647249616`：Read / Notify（从机 → 主机） |

主机在 SDP 后自动写 Char2 的 CCCD（`01 00`）使能通知，然后开始 ping。
从机的回显由 `uartService_WriteAttrCB()` 的 RX 回调进入
`ping_app_on_ble_rx()`，在其中调用 `UartService_SendNotify()` 完成。

---

## 5. 角色与连接

| 角色 | 行为 |
|------|------|
| **Responder（0，默认）** | 广播，广播数据带完整名称 `AI-PING`；等待主机连接；收到 ping 写后回显 |
| **Pinger（1）** | 停止广播，扫描 `AI-PING`；连上后做 MTU/DLE/SDP、写 CCCD，然后等待 `AT+PING` |

- 两块板默认都是 Responder。对其中一块发 `AT+ROLE=1`，它就切换成 Pinger；
- **角色不持久化**：复位/重新上电后两块板都会回到 Responder，需要再次对 Pinger 发 `AT+ROLE=1`；
- 角色切换会断开已有链路并重启射频调度（广播 ↔ 扫描）；
- Pinger 只连一个对端，连上后停止扫描，减少射频活动对时延的干扰。

### 5.1 从机地址过滤

不需要预先写死 MAC：Pinger 在扫描回调里解析广播数据，匹配名称 `AI-PING` 后再发起连接。
附近有多块同名板时，会连接最先扫到的一块；做对比测试时请只上电一对板。

---

## 6. AT 命令

AT 串口 1 Mbaud，CR/LF 结尾，命令名大小写不敏感。

### 6.1 角色与测试

| 命令 | 说明 |
|------|------|
| `AT+ROLE` | 查询当前角色：`+ROLE:0` / `+ROLE:1` |
| `AT+ROLE=0\|1` | 切换为 Responder / Pinger（会重启射频） |
| `AT+PING[=<count>[,<intv_ms>[,<len>[,<mode>]]]]` | 开始测试。`count=0` 表示一直测到 `AT+PINGSTOP`；默认 `100,200,8,0`。`mode 0` = WriteNoRsp+Notify，`mode 1` = Write Request + ATT Response |
| `AT+PINGSTOP` | 停止当前测试 |
| `AT+PINGSTAT` | 输出三行统计（状态 / 计数 / RTT 百分位） |
| `AT+PINGSTAT=0` | 清空统计和样本（测试运行中返回错误） |
| `AT+PINGDUMP` | 以 `+PINGRTT,idx,seq,us,rssi` 流式输出原始样本（最多 128 条） |
| `AT+RSSI` | 最近一次回包的 RSSI |

### 6.2 链路参数

| 命令 | 说明 |
|------|------|
| `AT+CONNINT` | 查询当前连接间隔：`+CONNINT:CUR=<units>,US=<us>,LAT=<n>`；`units` 为 1.25 ms 单位，`US` 是精确微秒 |
| `AT+CONNINT=<units>` | 请求连接间隔，单位 1.25 ms（6 = 7.5 ms，12 = 15 ms，24 = 30 ms）。**Pinger 必须在连接前设置**：多角色主机的运行时更新不可靠；已连接时会提交一次 HCI 更新（`+CONNINT:UPDATE,...,RC=0` 仅表示命令被接受），不保证生效；建议 `AT+ROLE=0` → `AT+ROLE=1` 重连并在连接前设置。Responder 已连接时返回 `central_only` |
| `AT+PHY` | 查询实际 PHY：`+PHY:CUR=<1|2|4|5>,TX=,RX=,FMT=` |
| `AT+PHY=1\|2\|4\|5` | 1M / 2M / Coded S=8（125K）/ Coded S=2（500K） |
| `AT+DLEN` | 查询 DLE：`+DLEN:LOCAL_TX=,LOCAL_RX=,PEER_TX=,PEER_RX=` |
| `AT+DLEN=<27..251>` | 请求数据长度扩展 |

### 6.3 统计输出示例

```
+PING:ROLE=1,RUN=0,RDY=1,CI=6,LAT=0,PHY=1/1,FMT=1,LEN=8,MODE=0
+PING:TX=100,RX=100,LOST=0,DUP=0,ERR=0,RSSI=-52
+PING:RTT:MIN=27648,AVG=30843,MAX=43914,P50=28750,P95=36750,P99=43250,JIT=3520
```

- `CI` 单位 1.25 ms；`PHY`/`FMT` 是控制器实际值；
- 第三行 RTT 单位 **微秒**（示例为 7.5 ms CI、137 ms 间隔的实测值）；
- `JIT` 是相邻样本绝对差的平均值。

---

## 7. 测试步骤

1. 两块板都烧 `Objects/ble_ping.hex`；
2. 打开两块板的 AT 串口（1 Mbaud）；
3. **Responder**（默认）：发 `AT+ROLE`，确认 `+ROLE:0`，保持广播；
4. **Pinger**：发 `AT+ROLE=1`，确认 `+ROLE:SET,1`；
5. Pinger 自动扫描并连接，随后输出：
   ```
   +EVENT:BLE_CONNECTED,0000,...
   +PING:READY,H=0,C1=<handle>,C2=<handle>
   ```
6. 等待约 1.2 s（CCCD/DLE 稳定窗口），然后发 `AT+PING` 或 `AT+PING=100,200,8`：
   - 若在稳定窗口内发送，会返回 `+PING:WAIT,peer_ready`，窗口结束后自动开始；
7. 测试结束输出 `+PING:DONE,TX=...,RX=...,LOST=...,DUP=...,ERR=...`；
8. 发 `AT+PINGSTAT` 查看统计；需要原始数据时发 `AT+PINGDUMP`。

### 7.1 快速回归

```
Pinger:
  AT+ROLE=1
  (等待 +PING:READY)
  AT+PING=100,200,8
  (等待 +PING:DONE)
  AT+PINGSTAT
```

### 7.2 更换链路参数后重测

```
AT+CONNINT=12        # 15 ms；必须在连接前设置
AT+ROLE=0
AT+ROLE=1            # 强制重连，使用新的建链参数
（等 +PING:READY）
AT+CONNINT           # 应显示 +CONNINT:CUR=12,US=15000,LAT=0
AT+PHY=2             # LE 2M
AT+DLEN=251
（等约 1 s 让控制流程完成）
AT+PING=100,137,8
```

> **CI 必须在连接前设置**。multiconn 双角色主机的运行时参数更新不被支持
>（`multi.c` 注释：“for multi-role as master not support parameter update”），
> 连接后再发 `AT+CONNINT` 会提交 HCI 更新并打印 `+CONNINT:UPDATE,...,RC=0`，
> 但多角色主机不保证运行时生效；可靠做法是 `AT+ROLE=0` → `AT+ROLE=1` 重连后再测。
>
> 本示例在 `MultiScheduleInitating()` 里清掉 `g_ll_conn_ctx.connInterval`，
> 让 `GAPMultiRole_EstablishLink()` 使用 GAP 建链参数；否则该函数会把控制器
> 内部的 625 µs 单位值直接写回 1.25 ms 的 GAP 参数，导致连接间隔翻倍。
>
> `AT+PHY` / `AT+DLEN` 需要已有连接；参数切换是异步的，查询 `AT+PHY` /
> `AT+CONNINT` 确认实际生效后再开始 ping。

---

## 8. 建议的测试矩阵

| 变量 | 取值 | 目的 |
|------|------|------|
| CI | 7.5 / 10 / 15 / 20 / 30 / 50 ms | 主要影响因素 |
| Slave Latency | 0（工程默认） | 非 0 会让 RTT 跳到 `(L+1)×CI` |
| PHY | 1M / 2M / Coded S2 / Coded S8 | 小包时延差异很小，主要看吞吐 |
| Payload | 8 / 32 / 128 / 244 B | 串行化时间 |
| 模式 | 0（NoRsp+Notify）/ 1（WriteReq+ACK） | ATT 层对照 |
| ping 间隔 | 137 ms 等非 CI 整数倍 | 避免固定相位偏差 |
| 距离 | 近 / 中 / 远 | 重传、丢包、RTT 台阶 |

理论下限与应用层实测（注意两者不是一回事）：

| 条件 | 理论事件下限 | 应用层实测（100/50 次，零丢包） |
|------|--------------|----------------------------------|
| 7.5 ms CI，8 B，模式 0 | ≈7.6 ms | 200 ms 间隔：min 25.1 / avg 27.3 / P50 25.75 / P95 33.75 / max 48.2 ms<br>137 ms 间隔：min 27.6 / avg 30.8 / P50 28.75 / P95 36.75 / max 43.9 ms |
| 30 ms CI，8 B，模式 0 | ≈30 ms | 137 ms 间隔：min 102.6 / avg 112.5 / P50 103.75 / P95 134.25 / max 163.2 ms |
| 15 ms CI | ≈15 ms | 待测，按线性模型预期 avg ≈ 58 ms |
| 7.5 ms CI + latency=4 | ≈7.5 ms | — |
| Coded S8，244 B | — | ≥2×CI + 17 ms |

> 应用层 RTT 包含从机 GATT 回调 → Notify 入队 → 主机 GAP 回调的 OSAL 调度，
> 以及 ping 定时器相位，因此会明显高于“事件下限”。用它做不同 CI/PHY/负载的
> **相对比较**最可靠；要测绝对空中时延，需要抓包或 GPIO + 逻辑分析仪。
>
> 用 7.5 ms 和 30 ms 两组 avg 拟合：`RTT ≈ 3.6 × CI + 4 ms`，即应用层路径
> 大约占 **3~4 个连接事件**。这是任务型协议栈的正常量级；改变 ping 间隔
> （200 ms → 137 ms）不会显著降低 MIN，说明主要开销不在发送相位，而在
> 从机回显 + 主机回调的任务/事件跳转。
>
> 8 字节小包时，1M 与 2M 的空中时间差不到 0.2 ms，**2M 基本不会降低 ping RTT**；
> DLE/2M 主要提升吞吐。Coded PHY 下 251 字节包约 16.7 ms，必须加大 CI。

---

## 9. 测量原理与注意事项

- **时间戳**：`rtc_get_counter()`，32.768 kHz，约 30.5 µs/计数；两端时钟独立，
  但 RTT 只在 Pinger 一侧做差，不需要同步。
- **不要用** `osal_sys_tick` / `hal_systick` / `getMcuPrecisionCount()`：它们都是 625 µs 粒度，
  对 7.5 ms 级 RTT 太粗。
- **不要在 notify 回调里 `LOG`**：1 Mbaud 串口每字符约 10 µs，几十字节就能明显抬高结果。
  本示例只在测试结束后输出统计。
- 工程使用 `PWR_MODE_NO_SLEEP`，且从机不做 latency；开启睡眠/从机延迟会引入额外等待。
- 链路是**明文、无配对/绑定**；项目已知加密链路 8/8 会触发 0x3D（MIC failure），
  本示例不启用 8/8，默认 5/5 链路缓冲。
- **`AT+RAW` 透明模式与 ping 共用 BLE UART 服务**：ping 负载会被优先识别并消费，
  但建议测试期间不要进入 `AT+RAW`，避免 READY/DONE 等事件与透传数据混在一起。
- ping 负载头部固定为 `A5 5A <seq_lo> <seq_hi> <flags>`；从机会把这种写入当作 ping
  回显。做其他 BLE UART 数据测试时，避免使用相同开头的数据。
- ping 代码位于 `ER_ROM_XIP`（SRAM 代码区只剩几百字节）。第一条样本可能包含
  指令 cache 填充，建议先跑几条或在统计时忽略第一条。

---

## 10. 文件结构

```
ble_ping/
├── ble_ping.uvprojx
├── Makefile                      # Linux GCC 构建（基于 tools/gcc_build/）
├── main.c                     # 从 multiconn 裁剪：去掉 dbg_probe
├── scatter_load.sct           # ping 代码放入 ER_ROM_XIP
├── ram.ini
├── source/
│   ├── multi_role/            # 双角色 GAP 调度（multiconn 骨架）
│   │   ├── multi_role.c       # 接 ping 的扫描/连接/SDP/通知钩子
│   │   ├── multi_schedule.c
│   │   ├── ...
│   └── user_define/
│       ├── app_event.*        # 连接事件发布
│       ├── uart_service.*     # AI-Thinker BLE UART 服务（回显载体）
│       ├── user_at.*          # AT 框架
│       ├── user_at_cmd.*      # 通用 AT + ping 命令表
│       ├── user_serial.*
│       ├── user_uart_dma.*
│       └── ping/
│           ├── ping_config.h  # 角色、协议、事件位、默认参数
│           ├── ping_app.c/h   # 协议状态机、统计、回显、角色切换
│           ├── ping_at.c/h    # AT+ROLE / AT+PING / AT+CONNINT / AT+PHY ...
│           └── ping_link.c/h  # DLE / PHY / CI / RSSI 封装
└── README.md / README.zh-CN.md
```

---

## 11. 与 multiconn 的差异

- **裁剪**：去掉 Xmodem/OTA、PPSP、SLB、DevInfo、dbg_probe、PWM、看门狗、CRC16；
- **角色**：不再主从同时工作；由 `AT+ROLE` 选择广播（Responder）或扫描（Pinger）；
- **对端选择**：去掉写死 MAC，改为按广播名称 `AI-PING` 匹配；
- **新增**：ping 协议、RTT 统计/百分位/直方图/原始样本、链路参数 AT 命令；
- **协议栈**：no sleep、明文、无配对；2M/Coded 特性使能但**不自动切换**，
  由 `AT+PHY` 显式控制，保证测试条件可复现。
