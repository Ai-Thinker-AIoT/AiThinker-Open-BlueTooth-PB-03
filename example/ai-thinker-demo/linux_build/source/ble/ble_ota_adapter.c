/**************************************************************************************************
 * @file    ble_ota_adapter.c
 * @brief   PhyPlus original OTA service adapter implementation.
 **************************************************************************************************/

#include "ble_ota_adapter.h"
#include "app_event.h"
#include "app_osal_events.h"

#include "OSAL.h"
#include "bcomdef.h"
#include "log.h"

#ifdef PHY_OTA_ENABLE
#include "ota_app_service.h"
#endif

#define BLE_OTA_REBOOT_DELAY_MS     200u

static uint8_t s_app_task_id = 0u;

int ble_ota_adapter_init(uint8_t app_task_id)
{
    s_app_task_id = app_task_id;

#ifdef PHY_OTA_ENABLE
    bStatus_t ret = ota_app_AddService();
    LOG("[OTA] PhyPlus OTA service reg=%d\n", ret);
    return (int)ret;
#else
    LOG("[OTA] disabled (PHY_OTA_ENABLE not defined)\n");
    return SUCCESS;
#endif
}

void ble_ota_adapter_request_ota(void)
{
    app_event_notify(APP_EVT_OTA_REQUESTED, NULL);
    LOG("[OTA] scheduling reboot into OTA bootloader in %u ms\n", BLE_OTA_REBOOT_DELAY_MS);
    (void)osal_start_timerEx(s_app_task_id, APP_EVT_OTA_REBOOT, BLE_OTA_REBOOT_DELAY_MS);
}

void ble_ota_adapter_handle_reboot_evt(void)
{
#ifdef PHY_OTA_ENABLE
    LOG("[OTA] entering PhyPlus OTA mode...\n");
    (void)ota_vendor_module_StartOTA(OTA_MODE_OTA);
#endif
}
