/**************************************************************************************************
 * @file    osal_app.c
 * @brief   OSAL task registration table for pure BLE Peripheral + PhyPlus OTA.
 **************************************************************************************************/

#include "OSAL.h"
#include "OSAL_Tasks.h"

#include "ll.h"
#include "hci_tl.h"
#if defined(OSAL_CBTIMER_NUM_TASKS)
#include "osal_cbTimer.h"
#endif
#include "l2cap.h"
#include "gap.h"
#include "gapgattserver.h"
#include "gapbondmgr.h"
#include "gatt.h"
#include "gattservapp.h"
#include "peripheral.h"

#include "app_bootstrap.h"

__ATTR_SECTION_SRAM__ const pTaskEventHandlerFn tasksArr[] =
{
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
    app_bootstrap_process_event,
};

__ATTR_SECTION_SRAM__ const uint8 tasksCnt = (uint8)(sizeof(tasksArr) / sizeof(tasksArr[0]));
uint16 *tasksEvents;

void osalInitTasks(void)
{
    uint8 task_id = 0u;

    tasksEvents = (uint16 *)osal_mem_alloc((uint16)(sizeof(uint16) * tasksCnt));
    osal_memset(tasksEvents, 0, (int)(sizeof(uint16) * tasksCnt));

    LL_Init(task_id++);
    HCI_Init(task_id++);
#if defined(OSAL_CBTIMER_NUM_TASKS)
    osal_CbTimerInit(task_id);
    task_id += OSAL_CBTIMER_NUM_TASKS;
#endif
    L2CAP_Init(task_id++);
    SM_Init(task_id++);
    GAP_Init(task_id++);
    GATT_Init(task_id++);
    GAPRole_Init(task_id++);
#if (DEF_GAPBOND_MGR_ENABLE == 1)
    GAPBondMgr_Init(task_id++);
#endif
    GATTServApp_Init(task_id++);
    app_bootstrap_init(task_id);
}
