/**************************************************************************************************
 * @file    ble_gap_mgr.h
 * @brief   BLE Peripheral GAP manager (advertising, connection lifecycle, MTU/DLE/2M PHY).
 *
 * Publishes BLE lifecycle events through app_event; never depends on business logic
 * or application GATT profiles.
 **************************************************************************************************/

#ifndef LINUX_BUILD_BLE_GAP_MGR_H
#define LINUX_BUILD_BLE_GAP_MGR_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Configure GAP / GAPRole parameters, MTU, DLE, and 2M PHY. */
void ble_gap_mgr_init(uint8_t app_task_id);

/** Start the GAP Peripheral Role state machine (call on APP_EVT_START_DEVICE). */
void ble_gap_mgr_start_device(void);

/** Enable connectable undirected advertising (call on APP_EVT_START_ADV). */
void ble_gap_mgr_start_adv(void);

/** Update the low-power status byte inside advertising manufacturer data. */
void ble_gap_mgr_set_adv_sleep_flag(bool sleep_enabled);

#ifdef __cplusplus
}
#endif

#endif /* LINUX_BUILD_BLE_GAP_MGR_H */
