# PB-03 OSAL 编程范式、低功耗电源锁与 BLE 协议栈开发指南

本文档为 `coder-pb-03` Skill 的按需参考资料，所有 API 签名均核对自本仓库 `PHY62XX_SDK_3.1.5` 与 `example/ai-thinker-demo/` 实测代码。

---

## 1. PhyPlus OSAL 编程范式（非 FreeRTOS）

PB-03（PHY6222 / PHY6252）运行 **PhyPlus OSAL 单线程协作式事件循环**，没有 FreeRTOS 抢占式多任务，**禁止调用 `xTaskCreate` / `vTaskDelay` / `HAL_Delay` 或在事件处理函数内写长阻塞循环**。

### 1.1 任务注册（`OSAL_*.c`）

`tasksArr[]` 与 `osalInitTasks()` 的任务顺序必须 **1:1 严格一致**，且 `tasksArr` 与 `tasksCnt` 必须使用 `__ATTR_SECTION_SRAM__` 驻留 SRAM：

```c
__ATTR_SECTION_SRAM__ const pTaskEventHandlerFn tasksArr[] = {
    LL_ProcessEvent,
    HCI_ProcessEvent,
#if defined(OSAL_CBTIMER_NUM_TASKS)
    OSAL_CBTIMER_PROCESS_EVENT(osal_CbTimerProcessEvent),
#endif
    L2CAP_ProcessEvent,
    SM_ProcessEvent,
    GAP_ProcessEvent,
    GATT_ProcessEvent,
    GAPRole_ProcessEvent,
#if (DEF_GAPBOND_MGR_ENABLE == 1)
    GAPBondMgr_ProcessEvent,
#endif
    GATTServApp_ProcessEvent,
    SimpleBLEPeripheral_ProcessEvent,    /* 应用任务放最后 */
};

__ATTR_SECTION_SRAM__ const uint8 tasksCnt = sizeof(tasksArr) / sizeof(tasksArr[0]);
```

### 1.2 事件、软定时器与消息循环

每个任务有 16 位事件掩码（其中 `SYS_EVENT_MSG = 0x8000` 为系统保留位，自定义事件使用 `0x0001 ~ 0x4000`，注意勿与所在工程已占用的 `SBP_*` 事件位冲突）：

```c
#define AXK_APP_PERIODIC_EVT    0x0001u
#define AXK_APP_TX_PUMP_EVT     0x0002u

/* 常用 OSAL API（OSAL.h / OSAL_Timers.h） */
osal_set_event(s_task_id, AXK_APP_TX_PUMP_EVT);                        /* 立即置位事件（ISR 可调用） */
osal_start_timerEx(s_task_id, AXK_APP_PERIODIC_EVT, 100u);             /* 一次性定时（单位 ms） */
osal_start_reload_timer(s_task_id, AXK_APP_PERIODIC_EVT, 1000u);       /* 周期定时（单位 ms） */
osal_stop_timerEx(s_task_id, AXK_APP_PERIODIC_EVT);                    /* 停止定时器 */

/**
 * @brief 应用任务事件处理函数示例
 *
 * @param[in] task_id OSAL 分配的任务 ID
 * @param[in] events  待处理的事件位掩码
 * @return uint16 未处理的剩余事件位掩码
 */
uint16 axk_app_process_event(uint8 task_id, uint16 events)
{
    (void)task_id;

    if (events & SYS_EVENT_MSG) {
        uint8 *p_msg = osal_msg_receive(task_id);
        if (p_msg != NULL) {
            /* 处理 GAP/GATT 等系统消息后必须释放 */
            (void)osal_msg_deallocate(p_msg);
        }
        return (events ^ SYS_EVENT_MSG);
    }

    if (events & AXK_APP_PERIODIC_EVT) {
        /* 非阻塞快速处理业务 */
        return (events ^ AXK_APP_PERIODIC_EVT);
    }

    return 0;
}
```

### 1.3 内存分配规范

- **优先静态分配**（`static` 全局缓冲），严禁在函数栈上定义大数组（默认 `STACK_SIZE = 0x800` = 2 KB）。
- BLE/OSAL 运行堆由 `main.c` 中 `osal_mem_set_heap((osalMemHdr_t *)g_largeHeap, LARGE_HEAP_SIZE)` 初始化，需动态分配时优先使用 `osal_mem_alloc()` / `osal_mem_free()`，避免混用标准 C `malloc()`（Linux GCC 默认未配置大堆）。

### 1.4 仓内推荐的低耦合事件总线（`source/user_define/app_event.c`）

`periph_uart_tput`、`periph_spi_bridge`、`ble_ping`、`multiconn` 均采用轻量发布-订阅模式解耦原厂 `simpleBLEPeripheral.c` 与自研模块：
- `app_event.c/.h` **零 SDK 依赖**（仅 `types.h`），纯栈上结构体同步回调，支持宿主机单测；
- 生产者（BLE GAP 回调）调用 `app_event_notify(APP_EVT_BLE_CONNECTED, &evt)`；
- 消费者（AT、PHY 调优、桥接模块）在初始化时调用 `app_event_register(cb)`，互不包含头文件。

---

## 2. 低功耗电源管理（`pwrmgr` / `MOD_USR1`）

当开启 `SLEEP=1`（`-DCFG_SLEEP_MODE=PWR_MODE_SLEEP`）时，芯片会在 BLE 广播/连接间隙自动休眠；外设操作或软件禁睡必须通过 `pwrmgr` 锁机制协调（参考 `example/ai-thinker-demo/low_power_adv/source/user_define/low_power.c`）：

```c
#include "pwrmgr.h"
#include "error.h"

static void axk_sleep_cb(void)
{
    /* 休眠前钩子：必须极短、不阻塞、不新开外设；将用户外设置于安全低功耗态 */
}

static void axk_wakeup_cb(void)
{
    /* 唤醒后钩子：时钟与中断优先级已恢复，按需重初始化用户外设 */
}

void axk_lp_init(void)
{
    /* 注册用户模块（可用 MOD_USR1 ~ MOD_USR8；HAL_PWRMGR_TASK_MAX_NUM = 9） */
    int ret = hal_pwrmgr_register(MOD_USR1, axk_sleep_cb, axk_wakeup_cb);
    if ((ret == PPlus_SUCCESS) || (ret == PPlus_ERR_INVALID_STATE)) {
        hal_pwrmgr_unlock(MOD_USR1);   /* unlock = 允许睡眠；lock = 禁止睡眠 */
    }
}
```

### 低功耗高频避坑点
1. **操作耗时外设前先加锁**：发起 UART/SPI/ADC/Flash 传输前先 `hal_pwrmgr_lock(MOD_USR1)`，传输完成后再 `hal_pwrmgr_unlock(MOD_USR1)`，否则芯片会在传输中途掉电休眠。
2. **输出 IO 睡眠保持**：休眠期间普通 GPIO 会失态，需要保持电平的引脚须调用 `hal_gpioretention_register(pin)`。
3. **SRAM 保持区匹配**：`low_power_adv` / `slb_ota` 在 `main.c` 仅保持 `RET_SRAM0 | RET_SRAM1`（`0x1FFF0000 ~ 0x1FFFBFFF`），因此 `SLEEP=1` 时链接脚本强制校验 `_sram_end <= 0x1FFFC000`。

---

## 3. 自定义 BLE GATT Service 标准模板

参考 `example/ai-thinker-demo/periph_uart_tput/source/user_define/uart_service.c`（独立于业务模块、通过 RX 回调解耦）：

### 3.1 关键约定
- **128-bit UUID 必须按小端（字节倒序）存放**：BLE 协议栈按数组顺序直接发空口，若按字符串正序存放，对端看到的 UUID 会反转。
  - 例如 `55535343-FE7D-4AE5-8FA9-9FAFD205E455` 写作：
    `{ 0x55, 0xE4, 0x05, 0xD2, 0xAF, 0x9F, 0xA9, 0x8F, 0xE5, 0x4A, 0x7D, 0xFE, 0x43, 0x53, 0x53, 0x55 }`。
- **CCCD 断连清理**：初始化服务时必须调用 `GATTServApp_InitCharCfg(INVALID_CONNHANDLE, s_tx_cccd)` 并通过 `linkDB_Register(conn_status_cb)` 在断连时重置对应连接的 CCCD，防止下次重连沿用脏状态。

### 3.2 注册服务与发送 Notify 骨架

```c
#include "bcomdef.h"
#include "OSAL.h"
#include "linkdb.h"
#include "att.h"
#include "gatt.h"
#include "gatt_uuid.h"
#include "gattservapp.h"

static gattCharCfg_t s_tx_cccd[GATT_MAX_NUM_CONN];

static CONST gattServiceCBs_t s_svc_cbs = {
    axk_svc_read_attr_cb,     /* Read 回调 */
    axk_svc_write_attr_cb,    /* Write 回调（含 GATTServApp_ProcessCCCWriteReq） */
    NULL                      /* Authorization 回调 */
};

bStatus_t axk_svc_add(void)
{
    GATTServApp_InitCharCfg(INVALID_CONNHANDLE, s_tx_cccd);
    linkDB_Register(axk_svc_conn_status_cb);
    return GATTServApp_RegisterService(s_attr_tbl,
                                       GATT_NUM_ATTRS(s_attr_tbl),
                                       &s_svc_cbs);
}

/* 发送 Notify（先检查 CCCD 与协商后的 MTU，ATT_MTU - 3 为单包最大负载） */
bStatus_t axk_svc_notify(uint16 conn_handle, const uint8 *data, uint16 len)
{
    uint16 cfg = GATTServApp_ReadCharCfg(conn_handle, s_tx_cccd);
    if ((cfg & GATT_CLIENT_CFG_NOTIFY) == 0u) {
        return bleIncorrectMode;
    }

    uint16 max_payload = (uint16)(ATT_GetCurrentMTUSize(conn_handle) - 3u);
    if ((data == NULL) || (len == 0u) || (len > max_payload)) {
        return INVALIDPARAMETER;
    }

    attHandleValueNoti_t noti;
    noti.handle = s_attr_tbl[TX_VAL_ATTR_IDX].handle;
    noti.len    = len;
    osal_memcpy(noti.value, data, len);
    return GATT_Notification(conn_handle, &noti, FALSE);
}
```

---

## 4. BLE 高吞吐与链路参数调优（DLE / 2M PHY / Coded PHY）

参考 `example/ai-thinker-demo/periph_uart_tput/source/user_define/user_ble_phy.c` 与 `ble_ping` 实测经验：

### 4.1 必须在首次连接前开启 Controller 特性
SDK 默认关闭 DLE、LE 2M PHY 与 Coded PHY，不提前开启则 LL Feature Exchange 不会通告能力，对端会直接拒绝切换请求：

```c
extern void llInitFeatureSetDLE(uint8 enable);
extern void llInitFeatureSet2MPHY(uint8 enable);
extern void llInitFeatureSetCodedPHY(uint8 enable);

/* 在任务初始化阶段（开始广播/连接前）调用 */
llInitFeatureSetDLE(TRUE);
llInitFeatureSet2MPHY(TRUE);
llInitFeatureSetCodedPHY(TRUE);   /* 仅需远距离 Coded PHY 时开启 */

uint8 phy_mask = LE_1M_PHY | LE_2M_PHY;
(void)HCI_LE_SetDefaultPhyMode(0x0000, 0x00, phy_mask, phy_mask);
```

### 4.2 多包突发与硬件 FIFO 分配（实测稳定性边界）
- Controller 默认每连接事件上限为 4 TX / 4 RX；调用 `HCI_PPLUS_ExtendTRXCmd(TRUE)` 可扩展上限。
- **加密链路避坑**：实测 **5/5 或 6/6** 包每事件在加密链路上稳定（`periph_uart_tput` 实测 ~81 kB/s 零丢包）；**8/8 在加密链路上会触发 `0x3D`（MIC failure）断连**，仅适用于明文链路（如 `periph_spi_bridge`）。
- 配置硬件收发 FIFO：`ll_hw_set_tfifo_space(LL_HW_FIFO_TX_2K_RX_2K)`（双向吞吐）；纯单向压测可改为 `TX_3K_RX_1K` 或 `TX_1K_RX_3K`。

### 4.3 连接后发起 DLE 与 PHY 切换的安全时序
不要在 `CONNECTED` 回调瞬间立即发 HCI 请求，应延时（如 `100~300 ms`）等待链路层初始协商完成，并先查 `llPermit_ctrl_procedure(connHandle)`：
1. 若 Controller 正忙，延时重试；
2. 先发 `HCI_LE_SetDataLengthCmd(connHandle, 251, 2120)` 请求 DLE 251；
3. 稍作间隔后再发 `HCI_LE_SetPhyMode(connHandle, 0x00, LE_2M_PHY, LE_2M_PHY, 0x00)` 切 2M PHY；
4. 查询当前有效连接状态时判断 `pConnContext[idx].active`（`allocConn` 断连后可能残留）。

### 4.4 `multi` 主从一体角色要点
- `Makefile` 设置 `BLE_ROLE := multi` 与 `MAX_NUM_LL_CONN := 2`（自动定义 `HOST_CONFIG=0xC` 与 `GATT_MAX_NUM_CONN=(MAX_NUM_LL_CONN+1)`）。
- 多连接会显著增加 `g_pConnectionBuffer` 与 `g_largeHeap` 的 SRAM 占用，参考 `multiconn/Makefile` 配置 `HAS_ER_IROM2 := 0`、`ER_IROM1_LEN := 0x0E7C8`、`XIP_CONSTDATA := 1` 并把 `multi*.o` 及业务 `.o` 放入 `XIP_OBJS`。
