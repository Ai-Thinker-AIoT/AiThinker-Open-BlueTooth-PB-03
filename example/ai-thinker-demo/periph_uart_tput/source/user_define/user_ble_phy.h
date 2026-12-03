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

/** 1 = advertise LE Coded PHY support and allow AT+PHY=4|5 to select it.
 *  Coded PHY is 125 kbps (S=8) / 500 kbps (S=2); it must be enabled during
 *  LL feature exchange, i.e. before the connection is established, which is
 *  why this is a compile-time switch.  The auto-request on connection still
 *  uses 2M, so the default throughput behaviour is unchanged. */
#ifndef USER_BLE_PHY_ENABLE_CODED
#define USER_BLE_PHY_ENABLE_CODED           1
#endif

/** HCI_LE_SetPhyMode phyOptions for LE Coded PHY (BT Core 5.0):
 *  0x0001 = prefer S=2 (500 kbps), 0x0002 = prefer S=8 (125 kbps). */
#define USER_BLE_PHY_CODED_S2_OPTION        0x0001
#define USER_BLE_PHY_CODED_S8_OPTION        0x0002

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

/**
 * @brief Read the PHY currently used by the active link.
 *
 *        Reads the controller's per-connection state (pConnContext[0], the
 *        single link of this demo), so the result is the PHY really in use,
 *        not just the last request.  This is a read-only peek at a controller
 *        structure; the 8-bit fields are atomic on Cortex-M0.
 *
 * @param tx_phy   Out: LE_1M_PHY (1), LE_2M_PHY (2) or LE_CODED_PHY (4).
 * @param rx_phy   Out: same encoding as tx_phy.
 * @param pkt_fmt  Out: controller RF packet format, PKT_FMT_* values
 *                 (1 = 1M, 2 = 2M, 3 = 500K, 4 = 125K).  May be 0 if the
 *                 controller has not set it.
 * @return TRUE if a link is active and the outputs were written.
 */
uint8_t user_ble_phy_get_current(uint8_t* tx_phy, uint8_t* rx_phy,
                                 uint8_t* pkt_fmt);

/**
 * @brief Compute the HCI MaxTxTime (microseconds) for a data length on the
 *        PHY currently in use.
 *
 *        Same overhead margin as the SDK's 1M formula (octets + 14),
 *        scaled by the PHY bit period:
 *          1M      (octets + 14) * 8   -> 2120 us for 251
 *          2M      (octets + 14) * 4   -> 1060 us for 251
 *          Coded S=2 (500K) * 16       -> 4240 us for 251
 *          Coded S=8 (125K) * 64       -> 16960 us for 251
 *
 *        With no active link, or a Coded link whose RF packet format is not
 *        known, the conservative 1M / S=2 value is returned.
 */
uint16_t user_ble_phy_tx_time(uint16_t octets);

#ifdef __cplusplus
}
#endif

#endif /* __USER_BLE_PHY_H__ */
