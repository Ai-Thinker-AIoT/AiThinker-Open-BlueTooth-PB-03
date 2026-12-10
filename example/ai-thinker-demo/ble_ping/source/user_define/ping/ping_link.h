/**************************************************************************************************
    @file     ping_link.h
    @brief    Link tuning helpers for the BLE ping latency demo.

    Wraps the controller/host calls used by the AT commands:
      - enable DLE / LE 2M / LE Coded features at boot
      - request DLE, PHY and connection-interval changes
      - read back the parameters actually in use

    The demo keeps exactly one active link per board, so controller state is
    read from pConnContext[0].

    Design: all logic lives in user_define; no SDK source is modified.
**************************************************************************************************/

#ifndef __PING_LINK_H__
#define __PING_LINK_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "types.h"

/*==========================================================================
 * PHY encodings (match the controller / HCI values)
 *==========================================================================*/

#define PING_PHY_1M                     0x01
#define PING_PHY_2M                     0x02
#define PING_PHY_CODED                  0x04

/* AT+PHY argument mapping:
 *   1 -> 1M
 *   2 -> 2M
 *   4 -> Coded S=8 (125 kbps)
 *   5 -> Coded S=2 (500 kbps)
 */
#define PING_ATPHY_1M                   1
#define PING_ATPHY_2M                   2
#define PING_ATPHY_CODED_S8             4
#define PING_ATPHY_CODED_S2             5

/* HCI_LE_SetPhyMode phyOptions for LE Coded PHY */
#define PING_CODED_OPTION_S2            0x0001
#define PING_CODED_OPTION_S8            0x0002

/*==========================================================================
 * State snapshot
 *==========================================================================*/

typedef struct
{
    uint8_t  active;            /* 1 = a link is up                      */
    uint16_t conn_interval;     /* units of 1.25 ms                       */
    uint16_t slave_latency;     /* connection events skipped by the slave */
    uint8_t  tx_phy;            /* PING_PHY_*                             */
    uint8_t  rx_phy;            /* PING_PHY_*                             */
    uint8_t  pkt_fmt;           /* controller RF format (PKT_FMT_*), 0 if unknown */
} ping_link_state_t;

/*==========================================================================
 * Public API
 *==========================================================================*/

/** Enable controller features (DLE / 2M / Coded) and default PHY policy.
 *  Call once from multiRoleApp_Init(), before any connection. */
void ping_link_init(void);

/** Read the parameters actually in use for the single active link.
 *  Returns 1 if a link is active and the snapshot is valid, 0 otherwise. */
uint8_t ping_link_get_state(ping_link_state_t* st);

/** HCI MaxTxTime (us) for an LL payload on the PHY currently in use. */
uint16_t ping_link_tx_time(uint16_t octets);

/** Request a DLE change.  Returns 0 on success (queued), -1 otherwise. */
int ping_link_set_dle(uint16_t conn, uint16_t octets);

/** Request a PHY change.  phy is PING_PHY_*; option is the Coded option
 *  (0x0001 = S=2, 0x0002 = S=8) and is ignored for 1M/2M. */
int ping_link_set_phy(uint16_t conn, uint8_t phy, uint16_t option);

/** Request a connection-interval change (central role). */
int ping_link_set_ci(uint16_t conn, uint16_t units);

/** Set the connection interval used for the next connection attempt. */
void ping_link_set_conn_ci(uint16_t units);

/** 1 if the controller accepts a link-layer control procedure now. */
uint8_t ping_link_ctrl_ready(uint16_t conn);

/** Last received RSSI of the single link (127 when unavailable). */
int8_t ping_link_rssi(void);

/** Read the DLE state: local (our side) and remote (peer) maxima.
 *  Any pointer may be NULL.  Returns 1 if a link is active. */
uint8_t ping_link_get_dle(uint16_t* local_tx, uint16_t* local_rx,
                          uint16_t* peer_tx, uint16_t* peer_rx);

#ifdef __cplusplus
}
#endif

#endif /* __PING_LINK_H__ */
