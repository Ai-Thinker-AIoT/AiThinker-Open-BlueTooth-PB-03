/**************************************************************************************************
 * @file    ble_gatt_user.h
 * @brief   Custom user GATT service (UUID 0xFFF0: 0xFFF1 RX Write + 0xFFF2 TX Notify).
 *
 * Incoming writes and CCCD changes are published via app_event; outgoing data
 * is sent through ble_gatt_user_notify().
 **************************************************************************************************/

#ifndef LINUX_BUILD_BLE_GATT_USER_H
#define LINUX_BUILD_BLE_GATT_USER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Register the custom 0xFFF0 GATT service with GATTServApp. */
int ble_gatt_user_init(void);

/**
 * Send a GATT notification on TX characteristic (0xFFF2).
 * @return SUCCESS (0) on success, or a BLE/ATT error code.
 */
int ble_gatt_user_notify(uint16_t conn_handle, const uint8_t *data, uint16_t len);

#ifdef __cplusplus
}
#endif

#endif /* LINUX_BUILD_BLE_GATT_USER_H */
