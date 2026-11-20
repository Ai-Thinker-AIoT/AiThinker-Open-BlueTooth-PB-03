# PHY62xx BLE 多连接（主从一体）示例 —— simpleBleMultiConnection

| 项目       | 说明                                          |
|------------|-----------------------------------------------|
| 适用 SDK   | PHY62XX_SDK_3.1.5（PHY6222 / PHY6252）        |
| 示例目录   | `example/ble_multi/simpleBleMultiConnection`  |
| 工程文件   | `simpleBleMultiConnection/simpleBleMulti.uvprojx`（Keil MDK5） |

---

## 一、示例概述

本示例演示一颗 PHY62xx 同时扮演 BLE **从机（Peripheral / Slave）**与**主机（Central / Master）**的"主从一体"多连接能力：

- **从机侧**：可连接广播（连接间隔可配），注册完整 GATT 服务集；
- **主机侧**：自动扫描并连接"配置地址列表"中的从机，建链后自动完成 MTU 交换（本项目 247）、DLE、服务发现（SDP）并写通知 CCCD；
- **多角色任务调度**（`multi_schedule`）：统一调度广播 / 扫描 / 建链节点，调度节拍 **20ms**，建链超时 **10s**（见 `multi_schedule.h` 中 `MULTI_SCH_DELAY`、`CONNECT_MAX_TIME`）。

默认容量（见 `components/profiles/multiRole/multi.h` 与工程编译宏）：

| 宏                       | 值  | 说明                                |
|--------------------------|-----|-------------------------------------|
| `MAX_CONNECTION_NUM`     | 2   | 总连接数                            |
| `MAX_CONNECTION_SLAVE_NUM`  | 1 | 可并发的从机（广播）链路数          |
| `MAX_CONNECTION_MASTER_NUM` | 1 | 可并发的中央（扫描/建链）链路数     |
| `MAX_NUM_LL_CONN`        | 2   | 工程 Define 中指定                  |

在此基础上，本分支按"**低耦合、高内聚**"原则新增了一层用户代码（全部位于 `simpleBleMultiConnection/source/user_define`，**不改动 `components/` 下 SDK 源码**）：

- **AT 命令框架**：可通过 AT 串口查询 / 控制 / 升级固件；
- **应用事件层**：BLE 连接 / 断开事件通过发布-订阅解耦上报；
- **BLE 串口透传服务（Service 5）**：类似 HM-10 的 BLE-UART；
- **透明传输模式**（`AT+RAW`）；
- **UART Xmodem 固件升级**（用户代码仅做桥接，复用 SDK 的 `xmodem_service`）。

---

## 二、硬件与引脚

至少需要 **2 台 PHY62xx**（如 PB-03 / PHY6222 模块）才能演示主机与从机互连。

引脚在 `source/user_define/user_serial.h` 集中定义，可修改：

| 功能          | 引脚                 | 说明                                      |
|---------------|----------------------|-------------------------------------------|
| AT UART（UART1） | P9 = TX，P10 = RX  | @ 500000 8N1（控制与数据口）              |
| LOG UART（UART0）| P32 = TX，P33 = RX | @ 1000000（LOG 输出，仅 QFN32 封装）      |
| SWD 下载/调试  | P02 / P03            |                                           |
| RF 直测入口    | P20 上电为高电平     | 进入 `rf_phy_direct_test()`               |

> **说明**
>
> - AT 串口需与上位机**交叉相连**（TX↔RX、共地），波特率 **500000**。
> - 为什么 AT 串口用 500000 而不用 460800：UART 时钟为 `pclk/16 = 3MHz`，采用整数分频时 460800 无法精确表示（误差约 7% 会误码），500000 可被 3MHz 精确整除（dll=6），故上位机须设置为 500000。
> - LOG 串口为 1M 波特，若调试板上没有 P32/P33 引脚则忽略 LOG 输出。

---

## 三、从机侧 GATT 服务（作为 Peripheral 广播时对外提供）

- 设备名（GATT）：`Simple BLE MultiRole`
- 广播应答包广播名：`Multi-Role0`（`Multi-Role <idx>`，idx 为广播节点索引）

| # | 服务                          | UUID                                        | 特征                                                          |
|---|-------------------------------|---------------------------------------------|---------------------------------------------------------------|
| 1 | Generic Access               | `00001800-...`                              | Device Name / Appearance 等                                   |
| 2 | Generic Attribute            | `00001801-...`                              | Service Changed                                               |
| 3 | Device Information           | `0000180A-...`                              | 型号 / 固件版本 / PnP ID 等                                   |
| 4 | Simple GATT Profile          | `5833ff01-9b8b-5191-6142-22a4536ef123`      | Char `5833ff02`: Write<br>Char `5833ff03`: Notify |
| 5 | BLE UART Vendor Service      | `55535343-fe7d-4ae5-8fa9-9fafd205e455`      | Char1 `49535343-8841-43f4-a8d4-ecbe34729bb3`: Write + WriteWithoutResp（RX）<br>Char2 `49535343-1e4d-4bd9-ba61-23c647249616`: Read + Notify（TX）|

- 服务 4（Simple GATT Profile）：多主读写演示，**Char1 写入会触发 Char2 通知**。
- 服务 5 实现位于 `source/user_define/uart_service.c`（`UartService_*`），CCCD 由服务内部管理；对端向 Char1 写入的数据会回调到已注册的接收者（AT 层）。
- ATT MTU 最大 **247**（工程 Define `MTU_SIZE=247`）。

---

## 四、主机侧连接行为

主机上电后周期性扫描，**仅当**发现设备的 MAC 命中"配置地址列表"且尚未建链时，才把该地址加入从机待连接列表，随后由调度器发起连接。建链成功后自动执行：

> MTU 交换 → DLE → 服务发现（SDP）→ 对具备 Notify 属性的特征写 CCCD 使能通知

- **目标从机 MAC 列表**：`multi_role.c` 的 `multiRoleAPP_ScIn_Init()`，`addr[]` 按 **LSB-first** 存放。默认值对应 MAC `66:66:89:56:45:66`（i=0），请改成对端模块实际地址。
- 演示时建议把从机设备改为公开地址并保证该地址在主机列表内。
- 连接 / 断开 / 建链失败均带超时与自动重扫机制，详见 `multi_schedule.c`。
- RSSI 阈值 / 扫描时长 / 连接参数等常量集中在 `multi_role.c` 顶部 `DEFAULT_*` 宏，广播、扫描、建链行为通过 `GAPMultiRole_SetParameter` / `GAP_SetParamValue` 配置。

---

## 五、AT 命令（AT UART，回车换行结尾，命令名不分大小写）

**通用响应**

- 成功 → `\r\nOK\r\n`
- 失败 → `\r\nERROR\r\n`（命令处理函数返回非 0）
- 中间响应 → `\r\n<内容>\r\n`

**命令表**（`simpleBleMultiConnection/source/user_define/user_at_cmd.c`）

| 命令 | 说明 |
|------|------|
| `AT+HELP` | 列出全部可用命令及其说明 |
| `AT+VERSION` | 返回固件版本，例：`+VERSION:PB-03-SDK-V3.1.5,AT-v1.0` |
| `AT+ECHO[=on\|off]` | （演示项）查询 / 切换字符回显 |
| `AT+SET=<key>,<value>` | （示例命令）演示参数解析 / 回显，例：`AT+SET=name,abc` |
| `AT+RAW` | 进入透明传输模式（详见下文） |
| `AT+FLASHTEST` | 读取 Flash JEDEC ID 判断容量 → `+FLASHTEST:256K` / `512K` |
| `AT+RST` | 软件复位（先回 `+RST:OK` 再复位） |
| `AT+UARTOTA[=<hex-len>]` | 进入 UART Xmodem 固件升级（配合上位机 `ota.py`） |

**新增 AT 命令三步法**（详见 `user_at_cmd.h` 顶部）

1. 实现 handler：`int handler(uint8_t argc, uint8_t* argv[])`；
2. 在 `g_user_at_cmd_table[]` 增加一项；
3. 重新编译。

**事件 / 主动上报**（无请求时模块主动发出）

| 上报 | 格式 | 说明 |
|------|------|------|
| 上电横幅 | `+BOOT:PB-03-SDK-V3.1.5,FIR-V1.0,reset=<复位原因>` | 十进制复位原因 |
| 建链 | `+EVENT:BLE_CONNECTED,<handle>,<role>,<perIdx>` | |
| 断链 | `+EVENT:BLE_DISCONNECTED,<handle>,<role>,<perIdx>,<reason>` | reason 为 2 位十六进制 |
| 数据 | `+DATA,<handle>,<len>,<HEX>` | BLE 串口服务收到对端数据 |

> `<handle>` 为连接句柄（4 位十六进制）；`<len>` 为字节数；`<HEX>` 为 `2×len` 的十六进制串。

**透明传输模式（`AT+RAW`）**

- 进入后 AT 命令解析暂停，BLE 下行数据（对端写本机 Service5 Char1）以**原始字节**直接打印到 AT 串口（不再套 `+DATA` 十六进制帧）；
- 退出：在 AT 串口发送 `+++`，需满足前后各 1s 静默（guard time），成功后回 `\r\nOK\r\n`；对端断链也会自动退出。
- 注：当前版本透明模式为**单向演示（BLE → 串口）**，AT 串口收到的普通字节不会转发给对端，如需要可自行扩展。

---

## 六、目录结构

```
simpleBleMultiConnection/
├── main.c                        # 应用入口：连接/LL/大堆内存配置、RF、时钟、串口，
│                                 #   事件层/AT/BLE-UART 注册、boot 横幅、开机自检
├── source/
│   ├── multi_role/               # 多角色核心（多来自 SDK 多连接示例）
│   │   ├── multi_role.c/.h       #   BLE 任务与角色流程、GATT 服务注册、广播/扫描/建链回调
│   │   ├── multi_schedule.c/.h   #   广播/扫描/建链节点 20ms 调度器
│   │   ├── multi_timer.c/.h      #   多角色软定时器
│   │   └── OSAL_multi_role.c     #   OSAL 任务表与初始化（含 user_xmodem 任务）
│   └── user_define/              # 用户新增代码层（本分支重点，低耦合高内聚）
│       ├── user_serial.c/.h      #   串口管脚/波特率集中定义与初始化
│       ├── user_at.c/.h          #   AT 框架：解析/分发/响应，不含具体命令
│       ├── user_at_cmd.c/.h      #   AT 具体命令与命令表、+EVENT/+DATA 上报、透明传输
│       ├── app_event.c/.h        #   BLE 事件发布-订阅薄层（multi_role → AT 解耦）
│       ├── uart_service.c/.h     #   从机 BLE-UART 服务（Service 5）
│       ├── user_xmodem.c/.h      #   UART Xmodem 升级桥（转 OSAL 任务调 xmodem_service）
│       └── report.md             #   （测试过程导出的对端 GATT 报告，可作参考，非代码）
├── simpleBleMulti.uvprojx        # Keil 工程
├── ram.ini / scatter_load.sct    # 内存布局
├── ota.py                        # Xmodem 升级工具（打包 + 发送，波特率可配）
└── ota.bin                       # 示例产物
```

**架构关系（数据流简图）**

```
multi_role.c（BLE 事件）─► app_event(发布) ─► user_at_cmd（+EVENT 上报）
对端写 Service5 Char1  ─► uart_service(RxCB) ─► user_at_cmd（+DATA 上报）
AT+UARTOTA             ─► user_xmodem ─► xmodem_service（写交换区 + 软复位）
```

---

## 七、编译与烧录

1. Keil MDK5 打开 `simpleBleMulti.uvprojx`，直接编译（Device: ARMCM0）。
2. 代码 / 内存布局按 SDK **SLB 引导方案**：包含 RAM 常驻代码段 + Flash XIP 段（详见 `scatter_load.sct` / `ram.ini`），编译宏带 `PHY_SLB_OTA_ENABLE`；**首次烧录请沿用 SDK 常规流程（bootloader + App）**，参考 PHY62xx 下载工具与 SDK 烧录说明，地址 / 分区细节以 scatter 与烧录文档为准。
3. 之后固件迭代可直接走**第八节 UART Xmodem 升级**，无需再开下载器。

---

## 八、UART Xmodem 固件升级（ota.py）

**原理**

```
上位机串口发 AT+UARTOTA → 设备停 BLE 射频（可配）→ 上位机切到数据波特率
→ xmodem(1K) 传镜像 → EOT 后设备把镜像写入 SLB 交换区并打 "OTAF" 标记
→ 软复位，bootloader（slboot）自动搬移并运行新固件
```

`ota.py` 合并了原来的 `build_ota.py` 与 `uart_ota.py`：打包与发送共用一个脚本，AT / 数据段波特率均可命令行配置。

**1) 只打包（hex → OTA bin）**

```bash
python ota.py build <app.hex> [-o 输出.bin]
```

- 例：`python ota.py build Objects\simpleBleMulti.hex` → 生成 `Objects\simpleBleMulti_ota.bin`
- 打包算法与 `ooo_bin.py` 一致（CRC16 0xA001），并把 >16KB 的分区按 `0x4000` 切分，规避 SLBoot 分区上限。

**2) 只发送（已打包的 bin → 设备）**

```bash
python ota.py send <ota.bin> -p <COM口> [--at-baud 1000000] [--data-baud 500000] [--delay-ms 0]
```

**3) 打包并立即发送**

```bash
python ota.py flash <app.hex> -p <COM口> [-o 输出.bin] [--at-baud ...] [--data-baud ...] [--delay-ms ...]
```

- 例：`python ota.py flash Objects\simpleBleMulti.hex -p COM5`

**参数说明**

| 参数 | 默认 | 说明 |
|------|------|------|
| `--at-baud` | `1000000` | 发 `AT+UARTOTA` 的波特率，须与固件 `USER_AT_UART_BAUD` 一致 |
| `--data-baud` | `500000` | Xmodem 数据段波特率，须与固件 `USER_XMODEM_DATA_BAUD` 一致 |
| `--delay-ms` | `0` | 每块发送后的额外延时，规避"长帧 + Flash 擦除边界"丢帧 |

- `--data-baud 500000` = 快路径，要求固件 `USER_XMODEM_PAUSE_RADIO=1`（本项目默认开启，避免浅 UART1 FIFO 溢出丢帧）；
- `--data-baud 115200` = 兜底路径（不要求停射频）；
- 固件里改了两个波特率宏以后，脚本用对应命令行参数匹配即可，无需再改脚本。

**Python 依赖**：`pyserial`、`xmodem`（`pip install pyserial xmodem`）；只做 `build` 时无需安装。

---

## 九、常用改动点速查

| 需求             | 修改位置 |
|------------------|----------|
| 改容量 / 角色数  | `components/profiles/multiRole/multi.h`（`MAX_CONNECTION_NUM` / `MAX_CONNECTION_SLAVE_NUM`），并同步工程 Define `MAX_NUM_LL_CONN` |
| 改串口 / 波特率  | `source/user_define/user_serial.h` |
| 改设备名 / 广播名 | `multi_role.c` 的 `multiRole_setup_adv_scanRspData()`（`gapMultiRole_ScanRspData[]`）与 `multiRoleAPP_AdvInit()`（`simpleBLEDeviceName`） |
| 改主机目标地址   | `multi_role.c` 的 `multiRoleAPP_ScIn_Init()`，`addr[]`（LSB-first） |
| 改连接参数 / 扫描 | `multi_role.c` 顶部 `DEFAULT_*` 宏 |
| 加 AT 命令       | `source/user_define/user_at_cmd.c`（三步法，见第五节） |
| 内存配置         | `main.c`：`g_pConnectionBuffer` / `g_largeHeap` / `g_llLinkHeap`（注意 `LL_LINKBUF_CFG_NUM`、`LL_PKT_BUFSIZE` 与连接数的匹配） |

---

## 十、版本与修订

对应 SDK `release_note.md` 中 `[example] ble_multi` 3.1.5 变更，以及本分支近期提交：

- 连接创建移入 `pfnEachScan` 回调处理；取消 `AT+BLECONNECT`，改为自动建链；
- 增加建链超时机制；多角色调度节拍 500ms → 20ms；
- 主机写 CCCD 处理优化（数据 + 事件处理）；修复大堆使用错误；
- 新增 UART Xmodem 固件升级并重构升级流程（停射频 + OSAL 任务上下文启动）；
- 新增 AT 命令框架 / 事件层 / BLE-UART 服务 / 透明传输（`AT+RAW`）。
