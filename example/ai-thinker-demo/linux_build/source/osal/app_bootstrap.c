/**************************************************************************************************
 * @file    app_bootstrap.c
 * @brief   Sole composition root: wires BSP, BLE, OTA, and pure-C business logic.
 *
 * No business logic lives here. This module only initializes subsystems in
 * dependency order, injects platform operations into app_logic, and dispatches
 * OSAL task events.
 **************************************************************************************************/

#include "app_bootstrap.h"
#include "app_config.h"
#include "app_event.h"
#include "app_logic.h"
#include "app_osal_events.h"
#include "ble_devinfo.h"
#include "ble_gap_mgr.h"
#include "ble_gatt_user.h"
#include "ble_ota_adapter.h"
#include "bsp_pwr.h"

#include "OSAL.h"
#include "OSAL_PwrMgr.h"
#include "OSAL_Tasks.h"
#include "hci.h"
#include "hci_tl.h"
#include "log.h"

static uint8 s_app_task_id = 0u;

static void handle_osal_msg(const osal_event_hdr_t *p_msg)
{
    if (p_msg->event == HCI_GAP_EVENT_EVENT)
    {
        if (p_msg->status == HCI_COMMAND_COMPLETE_EVENT_CODE)
        {
            const hciEvt_CmdComplete_t *p_hci = (const hciEvt_CmdComplete_t *)p_msg;
            LOG("[HCI] cmd complete: 0x%04X\n", p_hci->cmdOpcode);
        }
    }
}

void app_bootstrap_init(uint8 task_id)
{
    s_app_task_id = task_id;

    /* 1. Event bus (zero dependencies) */
    app_event_init();

    /* 2. Power management */
    bsp_pwr_init(APP_LOW_POWER_DEFAULT_ON != 0u);

    /* 3. BLE GAP + GATT Services + PhyPlus Original OTA */
    ble_gap_mgr_init(task_id);
    (void)ble_devinfo_init();
    (void)ble_ota_adapter_init(task_id);
    (void)ble_gatt_user_init();

    /* 4. Inject platform operations into pure-C business logic */
    const app_logic_ops_t ops = {
        .send_notify            = ble_gatt_user_notify,
        .set_sleep              = bsp_pwr_set_sleep,
        .is_sleep_enabled       = bsp_pwr_is_sleep_enabled,
        .request_ota            = ble_ota_adapter_request_ota,
        .on_sleep_state_changed = ble_gap_mgr_set_adv_sleep_flag,
    };
    app_logic_init(&ops);

    /* 5. Trigger GAPRole peripheral startup */
    (void)osal_set_event(s_app_task_id, APP_EVT_START_DEVICE);
    LOG("[APP] bootstrap done (device=%s, MTU=%u)\n", APP_DEVICE_NAME, APP_ATT_MTU_SIZE);
}

uint16 app_bootstrap_process_event(uint8 task_id, uint16 events)
{
    (void)task_id;

    if ((events & SYS_EVENT_MSG) != 0u)
    {
        uint8 *p_msg = osal_msg_receive(s_app_task_id);
        if (p_msg != NULL)
        {
            handle_osal_msg((const osal_event_hdr_t *)p_msg);
            (void)osal_msg_deallocate(p_msg);
        }
        return (uint16)(events ^ SYS_EVENT_MSG);
    }

    if ((events & APP_EVT_START_DEVICE) != 0u)
    {
        ble_gap_mgr_start_device();
        return (uint16)(events ^ APP_EVT_START_DEVICE);
    }

    if ((events & APP_EVT_START_ADV) != 0u)
    {
        ble_gap_mgr_start_adv();
        return (uint16)(events ^ APP_EVT_START_ADV);
    }

    if ((events & APP_EVT_OTA_REBOOT) != 0u)
    {
        ble_ota_adapter_handle_reboot_evt();
        return (uint16)(events ^ APP_EVT_OTA_REBOOT);
    }

    return 0u;
}

int app_main(void)
{
    osal_init_system();
    osal_pwrmgr_device(PWRMGR_BATTERY);
    osal_start_system(); /* Never returns */
    return 0;
}
