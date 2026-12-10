/**************************************************************************************************
    @file     ping_link.c
    @brief    Link tuning helpers for the BLE ping latency demo.

    Keeps the link deliberately simple: no automatic 2M switch at connect.
    The AT layer decides the PHY / DLE / connection interval so a latency run
    is reproducible.
**************************************************************************************************/

#include "ping_link.h"
#include "ping_config.h"

#include "bcomdef.h"
#include "ll.h"                 /* llConnState_t, LE_*_PHY */
#include "ll_common.h"          /* llInitFeatureSet*, llPermit_ctrl_procedure */
#include "ll_hw_drv.h"          /* ll_hw_set_tfifo_space */
#include "rf_phy_driver.h"      /* PKT_FMT_BLR125K */
#include "hci.h"
#include "gap.h"
#include "multi.h"              /* MAX_CONNECTION_NUM */
#include "log.h"

/* main.c defines the connection-context array.  The demo only ever has one
   active link, but the slot index is allocated by the controller, so scan the
   array instead of assuming index 0. */
extern llConnState_t pConnContext[];

static const llConnState_t* active_ctx(void)
{
    uint8_t i;

    for (i = 0; i < MAX_CONNECTION_NUM; i++)
    {
        if (pConnContext[i].active)
            return &pConnContext[i];
    }

    return NULL;
}

/* Controller patch helper used by the SDK to serialise control procedures. */
extern uint8 llPermit_ctrl_procedure(uint16 connId);

/*==========================================================================
 * Initialisation
 *==========================================================================*/

void ping_link_init(void)
{
    /* Enable the optional link-layer features BEFORE the first connection so
       the LL feature exchange advertises them to the peer.  This SDK leaves
       them disabled unless the application turns them on. */
    llInitFeatureSetDLE(1);
    llInitFeatureSet2MPHY(1);
    llInitFeatureSetCodedPHY(1);

    /* Host default preference: allow 1M/2M/Coded.  The demo still starts on
       1M because no automatic PHY request is issued at connect. */
    (void)HCI_LE_SetDefaultPhyMode(0x0000, 0x00,
                                    LE_1M_PHY | LE_2M_PHY | LE_CODED_PHY,
                                    LE_1M_PHY | LE_2M_PHY | LE_CODED_PHY);

    /* Above 4 packets per event the controller needs this vendor command.
       The demo sends one ping at a time, but the throughput of the debug AT
       path benefits from the larger FIFO. */
    (void)HCI_PPLUS_ExtendTRXCmd(1);
    ll_hw_set_tfifo_space(LL_HW_FIFO_TX_2K_RX_2K);

    LOG("[PING] link features: DLE/2M/Coded enabled, default PHY=1M\n");
}

/*==========================================================================
 * State readback
 *==========================================================================*/

uint8_t ping_link_get_state(ping_link_state_t* st)
{
    const llConnState_t* ctx = active_ctx();

    if (st == NULL)
        return 0;

    if (ctx == NULL)
    {
        st->active = 0;
        return 0;
    }

    st->active        = 1;
    /* The controller's curParam.connInterval is in 625 us units; the GAP/AT
       layer uses 1.25 ms units.  Convert so AT+CONNINT and AT+PINGSTAT agree
       with the values accepted by AT+CONNINT. */
    st->conn_interval = (uint16_t)(ctx->curParam.connInterval / 2);
    st->slave_latency = ctx->curParam.slaveLatency;
    st->tx_phy        = ctx->llPhyModeCtrl.local.txPhy;
    st->rx_phy        = ctx->llPhyModeCtrl.local.rxPhy;
    st->pkt_fmt       = ctx->llRfPhyPktFmt;
    return 1;
}

uint8_t ping_link_ctrl_ready(uint16 conn)
{
    return llPermit_ctrl_procedure(conn) ? 1 : 0;
}

int8_t ping_link_rssi(void)
{
    const llConnState_t* ctx = active_ctx();
    int8_t rssi = 127;

    if (ctx == NULL)
        return 127;

    if (LL_ReadRssi(ctx->connId, &rssi) != LL_STATUS_SUCCESS)
        return 127;

    return rssi;
}

uint8_t ping_link_get_dle(uint16_t* local_tx, uint16_t* local_rx,
                          uint16_t* peer_tx, uint16_t* peer_rx)
{
    const llConnState_t* ctx = active_ctx();

    if (ctx == NULL)
        return 0;

    if (local_tx != NULL) *local_tx = ctx->llPduLen.local.MaxTxOctets;
    if (local_rx != NULL) *local_rx = ctx->llPduLen.local.MaxRxOctets;
    if (peer_tx  != NULL) *peer_tx  = ctx->llPduLen.remote.MaxTxOctets;
    if (peer_rx  != NULL) *peer_rx  = ctx->llPduLen.remote.MaxRxOctets;

    return 1;
}

/*==========================================================================
 * MaxTxTime calculation
 *==========================================================================*/

uint16_t ping_link_tx_time(uint16_t octets)
{
    const llConnState_t* ctx = active_ctx();
    uint8_t tx_phy = LE_1M_PHY;
    uint8_t fmt    = 0;
    uint8_t shift;

    if (ctx != NULL)
    {
        tx_phy = ctx->llPhyModeCtrl.local.txPhy;
        fmt    = ctx->llRfPhyPktFmt;
    }

    if (tx_phy == LE_2M_PHY)
        shift = 2;
    else if (tx_phy == LE_CODED_PHY)
        shift = (fmt == PKT_FMT_BLR125K) ? 6 : 4;
    else
        shift = 3;

    /* Same +14-octet overhead margin the SDK uses for its 1M formula:
       251 octets -> 2120 us on 1M, 1060 us on 2M. */
    return (uint16_t)((octets + 14u) << shift);
}

/*==========================================================================
 * Control requests
 *==========================================================================*/

int ping_link_set_dle(uint16_t conn, uint16_t octets)
{
    if (octets < 27 || octets > 251)
        return -1;

    if (HCI_LE_SetDataLengthCmd(conn, octets, ping_link_tx_time(octets)) != SUCCESS)
        return -1;

    return 0;
}

int ping_link_set_phy(uint16_t conn, uint8_t phy, uint16_t option)
{
    if (phy != LE_1M_PHY && phy != LE_2M_PHY && phy != LE_CODED_PHY)
        return -1;

    if (HCI_LE_SetPhyMode(conn, 0x00, phy, phy, option) != SUCCESS)
        return -1;

    return 0;
}

/* Supervision timeout in 10 ms units: 2*CI plus a 1 s margin, never below
   the 2 s value the peer was configured with.  The BLE spec requires
   timeout > (1 + latency) * CI * 2. */
static uint16_t ci_supervision_timeout(uint16_t units)
{
    uint32_t t = ((uint32_t)units * 25u) / 100u;    /* 2*CI expressed in 10 ms */

    t += 100;                                       /* 1 s margin */
    if (t < 200)
        t = 200;                                    /* keep the peer's 2 s policy */
    if (t > 3200)
        t = 3200;

    return (uint16_t)t;
}

int ping_link_set_ci(uint16_t conn, uint16_t units)
{
    hciStatus_t status;

    if (units < 6 || units > 3200)
        return -1;

    /*
     * The central initiates a connection update with the HCI LE Connection
     * Update command.  GAP_UpdateLinkParamReq() is the peripheral-side L2CAP
     * request path; using it here submitted a request that the link never
     * applied.
     */
    status = HCI_LE_ConnUpdateCmd(conn,
                                  units, units,
                                  0,
                                  ci_supervision_timeout(units),
                                  0, 0);
    if (status != SUCCESS)
        return -1;

    return 0;
}

void ping_link_set_conn_ci(uint16_t units)
{
    GAP_SetParamValue(TGAP_CONN_EST_INT_MIN, units);
    GAP_SetParamValue(TGAP_CONN_EST_INT_MAX, units);
    GAP_SetParamValue(TGAP_CONN_EST_SUPERV_TIMEOUT,
                      ci_supervision_timeout(units));
}
