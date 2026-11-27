/**************************************************************************************************
    @file     user_ble_phy.h
    @brief    Peripheral-side link tuning: DLE + LE 2M PHY.

    What this module does (single-slave demo):
      1. Before any connection: enable the controller's LE 2M and DLE features
         and set the host default TX/RX PHY preference to 1M|2M.
      2. On every slave connection: wait for feature exchange to finish, then
         request DLE (251-byte LL payload), and after a short settle delay
         request LE 2M from the peer through HCI_LE_Set_PHY.

    Both are negotiations: the central must support and accept them, otherwise
    the link stays on the previous setting.  DLE matters as much as 2M: without
    a 251-byte LL payload a 244-byte notification is fragmented and throughput
    collapses even on 2M.

    Design: all logic lives in user_define.  The only edits outside this module
    are one init call and one event-dispatch hook in simpleBLEPeripheral.c.
**************************************************************************************************/

#ifndef __USER_BLE_PHY_H__
#define __USER_BLE_PHY_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "types.h"

/*==========================================================================
 * Configuration
 *==========================================================================*/

/** 1 = enable LE 2M feature and request it on connections. */
#ifndef USER_BLE_PHY_REQUEST_2M
#define USER_BLE_PHY_REQUEST_2M             1
#endif

/** 1 = request 251-byte DLE on connections. */
#ifndef USER_BLE_PHY_REQUEST_DLE
#define USER_BLE_PHY_REQUEST_DLE            1
#endif

/** Delay after CONNECTED before the first control procedure (ms).
 *  Gives LL feature exchange / startup procedures time to complete. */
#ifndef USER_BLE_PHY_REQUEST_DELAY_MS
#define USER_BLE_PHY_REQUEST_DELAY_MS       300
#endif

/** Delay between the DLE request and the PHY request (ms). */
#ifndef USER_BLE_PHY_DLE_SETTLE_MS
#define USER_BLE_PHY_DLE_SETTLE_MS          50
#endif

/** Retry period while the controller is busy with another control (ms). */
#ifndef USER_BLE_PHY_RETRY_MS
#define USER_BLE_PHY_RETRY_MS               20
#endif

/** Maximum retries after the initial attempt (total window ≈ 300+25*20 ms). */
#ifndef USER_BLE_PHY_MAX_RETRY
#define USER_BLE_PHY_MAX_RETRY              25
#endif

/** Value used when no peripheral link is tracked. */
#define USER_BLE_PHY_INVALID_CONN           0xFFFF

/**
 * @brief OSAL event bit used on the application task.
 *        Must not collide with SBP_* / user_at / uart_bridge event bits.
 */
#define USER_BLE_PHY_REQ_EVT                0x4000

/*==========================================================================
 * Public API
 *==========================================================================*/

/**
 * @brief Initialize the PHY module.
 *        Must be called once from multiRoleApp_Init() (after LL_Init and
 *        before the first connection), passing the application task ID.
 *        Registers itself with the app_event layer.
 */
void user_ble_phy_init(uint8_t task_id);

/**
 * @brief Handle the PHY module's OSAL event.
 *        Call from the application task's ProcessEvent() when
 *        USER_BLE_PHY_REQ_EVT is set.  Returns the remaining events.
 */
uint16_t user_ble_phy_process_event(uint16_t events);

#ifdef __cplusplus
}
#endif

#endif /* __USER_BLE_PHY_H__ */
