/**************************************************************************************************
 * @file    ble_devinfo.h
 * @brief   Device Information Service (UUID 0x180A) with automatic MAC population.
 **************************************************************************************************/

#ifndef LINUX_BUILD_BLE_DEVINFO_H
#define LINUX_BUILD_BLE_DEVINFO_H

#ifdef __cplusplus
extern "C" {
#endif

/** Register Device Information Service and subscribe to APP_EVT_BLE_READY. */
int ble_devinfo_init(void);

#ifdef __cplusplus
}
#endif

#endif /* LINUX_BUILD_BLE_DEVINFO_H */
