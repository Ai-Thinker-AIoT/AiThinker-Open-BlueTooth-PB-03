/**************************************************************************************************
    @file     user_ble_phy.h
    @brief    Peripheral-side LE 2M PHY preference / request module.

    Background:
      The simpleBleMultiConnection example never calls any PHY API, and the
      controller's LE 2M feature is disabled unless the application enables it
      with llInitFeatureSet2MPHY().  Consequently every link stays on the
      default LE 1M PHY (1 Mbps).

    What this module does:
      1. Before any connection: enable the controller's LE 2M feature and set
         the host default TX/RX PHY preference to 1M|2M.
      2. On every peripheral (slave) connection: wait for feature exchange to
         finish, then request LE 2M from the peer (the phone) through
         HCI_LE_Set_PHY.  If the controller is still busy with another control
         procedure the request is retried over a short window.

    The PHY update is always a negotiation: the phone must support and accept
    LE 2M, otherwise the link stays on LE 1M.

    Design: all logic lives in user_define.  The only edits outside this module
    are one init call and one event-dispatch hook in multi_role.c.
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

/** 1 = enable LE 2M feature and request it on peripheral connections. */
#ifndef USER_BLE_PHY_REQUEST_2M
#define USER_BLE_PHY_REQUEST_2M             1
#endif

/** Delay after CONNECTED before the first HCI_LE_Set_PHY request (ms).
 *  Gives LL feature exchange / startup procedures time to complete. */
#ifndef USER_BLE_PHY_REQUEST_DELAY_MS
#define USER_BLE_PHY_REQUEST_DELAY_MS       300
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
 * @brief OSAL event bit used on the application (multiRole) task.
 *        Must not collide with the other MULTIROLE_* event bits.
 */
#define USER_BLE_PHY_REQ_EVT                0x0008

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
