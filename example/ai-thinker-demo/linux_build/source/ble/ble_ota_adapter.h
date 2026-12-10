/**************************************************************************************************
 * @file    ble_ota_adapter.h
 * @brief   PhyPlus original OTA service adapter (UUID 5833ff01-9b8b-5191-6142-22a4536ef123).
 *
 * Isolates all PhyPlus OTA service details behind a minimal interface so GAP
 * and business modules never include ota_app_service.h directly.
 **************************************************************************************************/

#ifndef LINUX_BUILD_BLE_OTA_ADAPTER_H
#define LINUX_BUILD_BLE_OTA_ADAPTER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Register the PhyPlus OTA GATT service (when PHY_OTA_ENABLE is defined). */
int ble_ota_adapter_init(uint8_t app_task_id);

/** Schedule a short-delayed reboot into PhyPlus internal-flash OTA bootloader. */
void ble_ota_adapter_request_ota(void);

/** Execute the pending OTA reboot (call from OSAL task on APP_EVT_OTA_REBOOT). */
void ble_ota_adapter_handle_reboot_evt(void);

#ifdef __cplusplus
}
#endif

#endif /* LINUX_BUILD_BLE_OTA_ADAPTER_H */
