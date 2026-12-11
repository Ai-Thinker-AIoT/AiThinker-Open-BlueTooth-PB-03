<div align="center">

# PHY62xx BLE 多连接（主从一体）示例 —— multiconn

</div>

[![English](https://img.shields.io/badge/English-README-blue)](README.md)

| 项目       | 说明                                                          |
|------------|---------------------------------------------------------------|
| 适用 SDK   | PHY62XX_SDK_3.1.5（PHY6222 / PHY6252，PB-03 模块）            |
| 示例目录   | `example/ai-thinker-demo/multiconn`                           |
| 工程文件   | `multiconn/multiconn.uvprojx`（Keil MDK5 / ARMCC V5.06）<br>`multiconn/Makefile`（Linux GCC） |
| 构建支持   | Keil MDK5 + Linux GCC（`arm-none-eabi-gcc`）                  |

---

## 一、示例概述

一颗 PHY62xx 同时扮演 BLE **从机（Peripheral / Slave）**与**主机（Central / Master）**的“主从一体”多连接示例：

- **从机侧**：可连接广播，注册 GAP / GATT / MultiProfile / BLE-UART 服务；
- **主机侧**：扫描并连接“配置地址列表”中的从机，建链后自动完成 MTU 交换（本项目 247）、DLE、服务发现（SDP）并写通知 CCCD；
- **多角色任务调度**（`multi_schedule`）：统一调度广播 / 扫描 / 建链节点，调度节拍 **20ms**，建链超时 **10s**（`multi_schedule.h` 的 `MULTI_SCH_DELAY`、`CONNECT_MAX_TIME`）；
- **LE 2M PHY**：`user_ble_phy.c` 在启动时使能控制器 2M 特性，并在从机建链后主动发起 `HCI_LE_Set_PHY` 请求（对端需支持并接受，否则保持 1M）。

默认容量（`components/profiles/multiRole/multi.h` + 工程编译宏，`SBCMC_ENABLE` 未定义时）：

| 宏                           | 值 | 说明                         |
|------------------------------|----|------------------------------|
| `MAX_CONNECTION_NUM`         | 2  | 总连接数                     |
| `MAX_CONNECTION_SLAVE_NUM`   | 1  | 可并发的从机（广播）链路数   |
| `MAX_CONNECTION_MASTER_NUM`  | 1  | 可并发的中央（扫描/建链）链路数 |
| `MAX_NUM_LL_CONN`            | 2  | 工程 Define 指定             |
| `MTU_SIZE`                   | 247| 工程 Define 指定             |

用户新增代码全部位于 `source/user_define`，按“**低耦合、高内聚**”原则组织，**不改动 `components/` 下 SDK 源码**：

- **AT 命令框架**：AT 串口查询 / 控制 / 固件升级；
- **应用事件层**：BLE 连接 / 断开事件通过发布-订阅解耦上报；
- **BLE 串口透传服务**：类似 HM-10 的 BLE-UART；
- **透明传输模式**（`AT+RAW`）：下行数据走 UART TX **DMA 环形缓冲**，降低 CPU/ISR 压力；
- **UART Xmodem 固件升级**：用户代码仅做桥接，复用 SDK 的 `xmodem_service`；
- **LE 2M PHY 请求**（`user_ble_phy.c`）；
- **现场调试探针**（`log/dbg_probe.c`）：默认关闭（`DBG_PROBE_ENABLE 0`），量产前无需删除。

---

## 二、硬件与引脚

至少需要 **2 台 PHY62xx**（如 PB-03 / PHY6222 模块）才能演示主机与从机互连。

引脚与波特率集中在 `source/user_define/user_serial.h`：

| 功能            | 引脚                  | 说明                                         |
|-----------------|-----------------------|----------------------------------------------|
| AT UART（UART1）| P9 = TX，P10 = RX     | **@ 1000000 8N1**（控制与数据口）            |
| LOG UART（UART0）| P32 = TX，P33 = RX   | @ 1000000（LOG 输出，仅 QFN32 封装有引脚）   |
| SWD 下载/调试   | P02 / P03             |                                              |
| RF 直测入口     | P20 上电为高电平      | 进入 `rf_phy_direct_test()`                  |

> **说明**
>
> - AT 串口需与上位机**交叉相连**（TX↔RX、共地），波特率 **1000000**。
> - 修改 `USER_AT_UART_BAUD` 后，上位机与 `ota.py --at-baud` 都要同步修改，否则会出现乱码 / 升级握手失败。
> - Xmodem 升级的**数据段**波特率另由 `USER_XMODEM_DATA_BAUD` 控制，默认 **500000**（见第八节）。
> - LOG 串口为 1M 波特；调试板上没有 P32/P33 时忽略 LOG 输出即可。

---

## 三、从机侧 GATT 服务（作为 Peripheral 广播时对外提供）

- 设备名（GATT Device Name）：`Simple BLE MultiRole`
- 广播应答包名称：`Multi-Role<idx>`（`<idx>` 为广播节点索引，0~9）

实际注册的服务（`multi_role.c` 中 `SimpleBLEPeripheral_Init` 等价流程）：

| # | 服务 | UUID / 定义位置 | 特征 |
|---|------|-----------------|------|
| 1 | Generic Access | GAP（`GGS_AddService`） | Device Name / Appearance 等 |
| 2 | Generic Attribute | GATT（`GATTServApp_AddService`） | Service Changed |
| 3 | MultiProfile | `components/profiles/multiRole/multiRoleProfile.c` | Char1：`6E400002-B5A3-F393-E0A9-E50E24DC4179`，**Write**<br>Char2：`6E400003-B5A3-F393-E0A9-E50E24DC4179`，**Read + Notify** |
| 4 | BLE UART Vendor Service | `55535343-FE7D-4AE5-8FA9-9FAFD205E455` | Char1 `49535343-8841-43F4-A8D4-ECBE34729BB3`：Write + WriteWithoutResp（RX）<br>Char2 `49535343-1E4D-4BD9-BA61-23C647249616`：Read + Notify（TX） |

> **注意事项**
>
> - 本示例**没有注册 Device Information Service**，也**没有注册 OTA App 服务**（工程未定义
>   `PHY_OTA_ENABLE`，`ota_app_AddService()` 被编译掉）。
> - MultiProfile 的服务 UUID 在 `multiRoleProfile.c` 中按“大端书写”
>   （数组为 `6E 40 00 01 B5 A3 F3 93 E0 A9 E5 0E 24 DC 41 79`），而 SDK 的 128 位 UUID
>   惯例是**小端存储**（同文件的 Char1/Char2 即为小端）。按小端解析，服务 UUID 会显示为
>   `7941DC24-0EE5-A9E0-93F3-A3B50100406E`。连接/过滤时请以手机端实际扫描结果为准。
> - 服务 3 的 Char1 写入会回调 `multiRole_ProfileCBs`；Char2 用于通知。
> - ATT MTU 最大 **247**（工程 Define `MTU_SIZE=247`）。

---

## 四、主机侧连接行为

主机上电后周期性扫描，**仅当**发现设备的 MAC 命中“配置地址列表”且尚未建链时，才把该地址加入待连接列表，随后由调度器发起连接。建链成功后自动执行：

> MTU 交换 → DLE → 服务发现（SDP）→ 对具备 Notify 属性的特征写 CCCD 使能通知

- **目标从机 MAC 列表**：`multi_role.c` 的 `multiRoleAPP_ScIn_Init()`，`addr[]` 按 **LSB-first** 存放。默认 `addr[0] = 0x66 + i`，i=0 时对应 MAC `66:66:89:56:45:66`，请改成对端模块实际地址。
- 演示时建议把从机设备设为公开地址，并保证该地址在主机列表内。
- 连接 / 断开 / 建链失败均带超时与自动重扫机制，详见 `multi_schedule.c`。
- 广播、扫描、建链参数通过 `GAPMultiRole_SetParameter` / `GAP_SetParamValue` 配置，默认值集中在 `multi_role.c` 顶部。

---

## 五、AT 命令（AT UART，回车换行结尾，命令名不分大小写）

**通用响应**

- 成功 → `\r\nOK\r\n`
- 失败 → `\r\nERROR\r\n`（命令处理函数返回非 0）
- 中间响应 → `\r\n<内容>\r\n`

**命令表**（`source/user_define/user_at_cmd.c` 的 `g_user_at_cmd_table[]`，共 9 条）

| 命令 | 说明 |
|------|------|
| `AT+HELP` | 列出全部可用命令及其说明 |
| `AT+VERSION` | 返回 `+VERSION:PB-03-SDK-V3.1.5,AT-v1.0` |
| `AT+ECHO[=on\|off]` | **演示用桩函数**：查询返回 `+ECHO:on`，设置返回 `+ECHO:ok`，目前不会真正切换回显 |
| `AT+SET=<key>,<value>` | **演示用命令**：校验参数并回显 `+SET:<key>=<value>`，不持久化；无参数时返回默认值 |
| `AT+RAW` | 进入透明传输模式（详见下文） |
| `AT+FLASHTEST` | 读取 Flash JEDEC ID → `+FLASHTEST:256K` / `512K` / `UNKNOWN` |
| `AT+STAT` | 查询透明模式下行计数：`+STAT:RX=<n>,UART=<n>,DROP=<n>,DCNT=<n>,DRX=<n>,RFULL=<n>`；`AT+STAT=0` 清零 |
| `AT+RST` | 软件复位（先回 `+RST:OK` 再复位） |
| `AT+UARTOTA[=<hex-len>]` | 进入 UART Xmodem 固件升级（配合上位机 `ota.py`） |

> `AT+STAT` 字段含义：`RX` = BLE 回调收到的字节数，`UART` = 写入 UART TX 环的字节数，
> `DROP` / `DCNT` = 环满被丢弃的字节数 / 次数，`DRX` = 首次丢弃时的 RX 计数，
> `RFULL` = DMA 环满计数。查询前请先退出透明模式。

**新增 AT 命令三步法**（详见 `user_at_cmd.h` 与 `user_at_cmd.c` 文件头）

1. 实现 handler：`int handler(uint8_t argc, uint8_t* argv[])`；
2. 在 `g_user_at_cmd_table[]` 增加一项；
3. 重新编译。

**事件 / 主动上报**（无请求时模块主动发出）

| 上报 | 格式 | 说明 |
|------|------|------|
| 上电横幅 | `+BOOT:PB-03-SDK-V3.1.5,FIR-V1.0,reset=<n>` | `<n>` 为十进制复位原因 |
| 建链 | `+EVENT:BLE_CONNECTED,<handle>,<role>,<perIdx>` | |
| 断链 | `+EVENT:BLE_DISCONNECTED,<handle>,<role>,<perIdx>,<reason>` | reason 为 2 位十六进制 |
| 数据 | `+DATA,<handle>,<len>,<HEX>` | BLE 串口服务收到对端数据 |

> `<handle>` 为连接句柄（4 位十六进制）；`<len>` 为字节数；`<HEX>` 为 `2×len` 的十六进制串。

**透明传输模式（`AT+RAW`）**

- 进入后 AT 命令解析暂停，BLE 下行数据（对端写本机 BLE-UART Char1）以**原始字节**直接打印到 AT 串口（不再套 `+DATA` 十六进制帧）；
- 下行发送使用 **UART TX DMA 环形缓冲**（`user_uart_dma.c`，4KB 环），发送函数返回后调用方可立即复用缓冲区；
- 退出：在 AT 串口发送 `+++`，需满足前后各 1s 静默（guard time，见 `RAW_GUARD_MS`），成功后回 `\r\nOK\r\n`；对端断链也会自动退出；
- **当前为单向演示（BLE → 串口）**：透明模式下 AT 串口收到的普通字节不会转发给对端，需要双向透传请自行扩展。

---

## 六、目录结构

```
multiconn/
├── main.c                        # 应用入口：连接/LL/大堆内存配置、RF、时钟、串口，
│                                 #   事件层/AT/BLE-UART 注册、boot 横幅、P20 直测
├── source/
│   ├── multi_role/               # 多角色核心（源自 SDK 多连接示例）
│   │   ├── multi_role.c/.h       #   BLE 任务与角色流程、GATT 服务注册、广播/扫描/建链回调
│   │   ├── multi_schedule.c/.h   #   广播/扫描/建链节点 20ms 调度器
│   │   ├── multi_timer.c/.h      #   多角色软定时器
│   │   └── OSAL_multi_role.c     #   OSAL 任务表与初始化（含 user_xmodem 任务）
│   └── user_define/              # 用户新增代码层（本示例重点）
│       ├── user_serial.c/.h      #   串口管脚/波特率集中定义与初始化
│       ├── user_at.c/.h          #   AT 框架：解析/分发/响应，不含具体命令
│       ├── user_at_cmd.c/.h      #   AT 具体命令、+EVENT/+DATA 上报、透明传输、+STAT
│       ├── app_event.c/.h        #   BLE 事件发布-订阅薄层（multi_role → AT 解耦）
│       ├── uart_service.c/.h     #   从机 BLE-UART 服务
│       ├── user_xmodem.c/.h      #   UART Xmodem 升级桥（转 OSAL 任务调 xmodem_service）
│       ├── user_uart_dma.c/.h    #   透明模式 UART TX DMA 环形缓冲
│       ├── user_ble_phy.c/.h     #   LE 2M PHY 使能与建链后请求
│       ├── report.md             #   对端 GATT 测试报告（参考，非代码）
│       └── log/
│           ├── dbg_probe.c/.h    #   栈水位 / OSAL 堆 / 连接槽调试探针（默认关闭）
│           └── PORTING.md        #   探针移植说明
├── multiconn.uvprojx             # Keil 工程
├── Makefile                      # Linux GCC 构建（基于 tools/gcc_build/）
├── ram.ini / scatter_load.sct    # 内存布局
├── ota.py                        # Xmodem 升级工具（打包 + 发送）
└── ota.bin                       # 预置示例 OTA 镜像（可直接用于测试 `ota.py send`）
```

**架构关系（数据流简图）**

```
multi_role.c（BLE 事件）─► app_event(发布) ─► user_at_cmd（+EVENT 上报）
对端写 BLE-UART Char1 ──► uart_service(RxCB) ─► user_at_cmd（+DATA 或透明模式原始字节）
                                                       └─► user_at_uart_send ─► user_uart_dma（DMA 环）
AT+UARTOTA            ──► user_xmodem ─► xmodem_service（写交换区 + 软复位）
```

---

## 七、编译与烧录

1. **Keil MDK5**：打开 `multiconn.uvprojx` 直接编译（Device: ARMCM0，ARMCC V5.06）。
   **Linux GCC**：在本目录执行 `make -j`（或在仓库根目录执行 `make DEMO=multiconn -j`），产出 `build/multiconn.hex`（与 `scatter_load.sct` 1:1 对齐，可直接配合 `ota.py` 打包升级）。
2. 代码 / 内存布局按 SDK **SLB 引导方案**：包含 RAM 常驻代码段 + Flash XIP 段（见 `scatter_load.sct` / `ram.ini`），工程宏带 `PHY_SLB_OTA_ENABLE`；**首次烧录请沿用 SDK 常规流程（bootloader + App）**，参考 PHY62xx 下载工具与 SDK 烧录说明，地址 / 分区细节以 scatter 与烧录文档为准。
3. 之后固件迭代可直接走第八节的 UART Xmodem 升级，无需再开下载器。

---

## 八、UART Xmodem 固件升级（ota.py）

**原理**

```
上位机串口发 AT+UARTOTA → 设备暂停 BLE 射频（USER_XMODEM_PAUSE_RADIO=1）
→ 上位机切到数据波特率 → xmodem(1K) 传镜像
→ EOT 后设备把镜像写入 SLB 交换区并打 "OTAF" 标记
→ 软复位，bootloader（slboot）自动搬移并运行新固件
```

`ota.py` 合并了打包与发送，AT / 数据段波特率均可命令行配置。

**1) 只打包（hex → OTA bin）**

```bash
python ota.py build <app.hex> [-o 输出.bin]
```

- 例：`python ota.py build Objects\multiconn.hex -o Objects\multiconn_ota.bin`
- 打包算法与 `slboot/ooo_bin.py` 一致（CRC16 0xA001），并把 >16KB 的分区按 `0x4000` 切分，规避 SLBoot 分区上限。

**2) 只发送（已打包的 bin → 设备）**

```bash
python ota.py send <ota.bin> -p <COM口> [--at-baud 1000000] [--data-baud 500000] [--delay-ms 0]
```

**3) 打包并立即发送**

```bash
python ota.py flash <app.hex> -p <COM口> [-o 输出.bin] [--at-baud ...] [--data-baud ...] [--delay-ms ...]
```

- 例：`python ota.py flash Objects\multiconn.hex -p COM5`

**参数说明**

| 参数 | 默认 | 说明 |
|------|------|------|
| `--at-baud` | `1000000` | 发 `AT+UARTOTA` 的波特率，须与固件 `USER_AT_UART_BAUD` 一致 |
| `--data-baud` | `500000` | Xmodem 数据段波特率，须与固件 `USER_XMODEM_DATA_BAUD` 一致 |
| `--delay-ms` | `0` | 每块发送后的额外延时，规避“长帧 + Flash 擦除边界”丢帧 |

- `--data-baud 500000` = 快路径，要求固件 `USER_XMODEM_PAUSE_RADIO=1`（本示例默认开启，避免浅 UART1 FIFO 溢出丢帧）；
- `--data-baud 115200` = 兜底路径（不要求停射频）；
- 固件里改了两个波特率宏以后，脚本用对应命令行参数匹配即可，无需再改脚本。

**Python 依赖**：`pyserial`、`xmodem`（`pip install pyserial xmodem`）；只做 `build` 时无需安装。

---

## 九、常用改动点速查

| 需求             | 修改位置 |
|------------------|----------|
| 改容量 / 角色数  | 在工程 Define 加 `SBCMC_ENABLE=1` 可无侵入切到 8 主 / 0 从；如需自定义角色数，须改 `components/profiles/multiRole/multi.h`（`MAX_CONNECTION_NUM` / `MAX_CONNECTION_SLAVE_NUM`，注意会改动上游 `components/` 并触发 `check-sdk-pristine.sh` 告警），并同步更新工程 Define `MAX_NUM_LL_CONN` |
| 改串口 / 波特率  | `source/user_define/user_serial.h` |
| 改设备名 / 广播名 | `multi_role.c` 的 `multiRoleAPP_AdvInit()`（`simpleBLEDeviceName`）与 `multiRole_setup_adv_scanRspData()`（`gapMultiRole_ScanRspData[]`） |
| 改主机目标地址   | `multi_role.c` 的 `multiRoleAPP_ScIn_Init()`，`addr[]`（LSB-first） |
| 改连接参数 / 扫描 | `multi_role.c` 顶部 `DEFAULT_*` 宏 |
| 关闭 / 调整 2M PHY | `source/user_define/user_ble_phy.h`（`USER_BLE_PHY_REQUEST_2M`、延时与重试） |
| 加 AT 命令       | `source/user_define/user_at_cmd.c`（三步法，见第五节） |
| 打开调试探针     | `source/user_define/log/dbg_probe.h`（`DBG_PROBE_ENABLE` 改为 1） |
| 内存配置         | `main.c`：`g_pConnectionBuffer` / `g_largeHeap` / `g_llLinkHeap`（注意 `LL_LINKBUF_CFG_NUM`、`LL_PKT_BUFSIZE` 与连接数的匹配） |

---

## 十、版本与修订

对应 SDK `release_note.md` 中 `[example] ble_multi` 3.1.5 变更，以及本示例的历史提交：

- 连接创建移入 `pfnEachScan` 回调处理；取消 `AT+BLECONNECT`，改为自动建链；
- 增加建链超时机制；多角色调度节拍 500ms → 20ms；
- 主机写 CCCD 处理优化（数据 + 事件处理）；修复大堆使用错误；
- 新增 UART Xmodem 固件升级并重构升级流程（停射频 + OSAL 任务上下文启动）；
- 新增 AT 命令框架 / 事件层 / BLE-UART 服务 / 透明传输（`AT+RAW`）；
- 透明模式下行改用 UART TX DMA 环形缓冲，新增 `AT+STAT` 计数诊断；
- 新增 LE 2M PHY 使能与从机建链后请求；
- 新增 `dbg_probe` 现场调试探针（默认关闭）。
