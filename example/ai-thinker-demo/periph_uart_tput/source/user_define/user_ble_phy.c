/**************************************************************************************************
    @file     user_ble_phy.c
    @brief    Peripheral-side link tuning: DLE (251-byte payload) followed by
              an LE 2M PHY request.  Single-slave version of the multiconn
              module (no multi.h / role filtering).

    Flow:
      CONNECTED
        └─ timer USER_BLE_PHY_REQUEST_DELAY_MS
             ├─ controller busy?  → retry every USER_BLE_PHY_RETRY_MS
             ├─ DLE not requested → HCI_LE_SetDataLengthCmd(251)
             │                        └─ +USER_BLE_PHY_DLE_SETTLE_MS → PHY
             └─ PHY pending      → HCI_LE_SetPhyMode(2M)
      DISCONNECTED
        └─ cancel timer / clear state

    Design: everything lives in user_define; no SDK source is modified.
**************************************************************************************************/

#include "user_ble_phy.h"
#include "OSAL.h"               /* osal_start_timerEx / osal_stop_timerEx */
#include "hci.h"                /* HCI_LE_SetPhyMode / HCI_LE_SetDataLengthCmd */
#include "ll.h"                 /* LE_2M_PHY (ll_def.h) */
#include "ll_hw_drv.h"          /* ll_hw_set_tfifo_space / LL_HW_FIFO_* */
#include "rf_phy_driver.h"      /* PKT_FMT_BLR125K / PKT_FMT_BLE1M */
#include "app_event.h"          /* BLE connection events */
#include "log.h"

/*==========================================================================
 * Controller ROM / patch APIs
 *
 * llInitFeatureSet2MPHY() is declared in ll_common.h; llPermit_ctrl_procedure()
 * is exported by the controller patch (lib/rf.lib:patch.o) and is used by the
 * OTA examples to check whether a link-layer control procedure is in progress.
 * Declared locally to keep this module's include list small.
 *==========================================================================*/
extern void  llInitFeatureSet2MPHY(uint8 enable);
extern void  llInitFeatureSetDLE(uint8 enable);
extern void  llInitFeatureSetCodedPHY(uint8 enable);

/* main.c: llConnState_t pConnContext[BLE_MAX_ALLOW_CONNECTION]; this demo is
   single-link (BLE_MAX_ALLOW_CONNECTION = 1), so index 0 is the only slot. */
extern llConnState_t pConnContext[];
extern uint8 llPermit_ctrl_procedure(uint16 connId);

/*==========================================================================
 * Local State
 *==========================================================================*/

static uint8_t  m_task_id;                              /* application task   */
static uint16_t m_conn_handle = USER_BLE_PHY_INVALID_CONN;
static uint8_t  m_retry;                                /* retries used        */
static uint8_t  m_dle_done;                             /* DLE sent            */
static uint8_t  m_phy_pending;                          /* PHY not sent yet    */

/*==========================================================================
 * Local — app_event Subscriber
 *==========================================================================*/

static void user_ble_phy_event_handler(app_evt_type_t type, const void* data)
{
    switch (type)
    {
    case APP_EVT_BLE_CONNECTED:
    {
        const ble_conn_evt_t* evt = (const ble_conn_evt_t*)data;

        m_conn_handle = evt->connHandle;
        m_retry       = 0;
        m_dle_done    = 0;
        m_phy_pending = 1;

        /* Defer the requests: let LL feature exchange and any startup
           procedure complete so the peer already knows what we support. */
        (void)osal_start_timerEx(m_task_id, USER_BLE_PHY_REQ_EVT,
                                 USER_BLE_PHY_REQUEST_DELAY_MS);
        break;
    }

    case APP_EVT_BLE_DISCONNECTED:
    {
        const ble_disconn_evt_t* evt = (const ble_disconn_evt_t*)data;

        if (evt->connHandle == m_conn_handle)
        {
            m_conn_handle = USER_BLE_PHY_INVALID_CONN;
            m_dle_done    = 0;
            m_phy_pending = 0;
            (void)osal_stop_timerEx(m_task_id, USER_BLE_PHY_REQ_EVT);
        }
        break;
    }

    default:
        break;
    }
}

/*==========================================================================
 * Public API
 *==========================================================================*/

void user_ble_phy_init(uint8_t task_id)
{
    uint8_t phy_mask;

    m_task_id     = task_id;
    m_conn_handle = USER_BLE_PHY_INVALID_CONN;
    m_retry       = 0;
    m_dle_done    = 0;
    m_phy_pending = 0;

    /* Enable the controller features before any connection.  This SDK leaves
       them disabled unless the application turns them on, so without these
       calls the peer never learns that we support DLE / 2M. */
    llInitFeatureSetDLE(TRUE);
    llInitFeatureSet2MPHY(TRUE);
#if (USER_BLE_PHY_ENABLE_CODED)
    /* Must be set before the first connection: the feature bits are exchanged
       in the LL feature exchange, a peer will not accept a Coded PHY request
       from us otherwise. */
    llInitFeatureSetCodedPHY(TRUE);
#endif

    /* Host default preference: peer-driven PHY procedures may select any of
       the enabled PHYs; AT+PHY=1|2|4|5 still overrides it explicitly. */
    phy_mask = LE_1M_PHY | LE_2M_PHY;
#if (USER_BLE_PHY_ENABLE_CODED)
    phy_mask |= LE_CODED_PHY;
#endif
    (void)HCI_LE_SetDefaultPhyMode(0x0000, 0x00, phy_mask, phy_mask);

    /*
     * 5-packets-per-event configuration.
     *
     * HCI_PPLUS_ExtendTRXCmd(TRUE) is required to go above the controller's
     * default ceiling of 4 Tx / 4 Rx.  NOTE: with 8/8 this caused immediate
     * 0x3D (MIC failure) disconnects on encrypted links; 5/5 and 6/6 have
     * been stable.
     */
    (void)HCI_PPLUS_ExtendTRXCmd(TRUE);

    /* Bidirectional 5/5 burst: 5 x 262 B = 1.3 KB fits in either 2 KB half.
       Use TX_3K_RX_1K / TX_1K_RX_3K only if the test is deliberately one-way. */
    ll_hw_set_tfifo_space(LL_HW_FIFO_TX_2K_RX_2K);

    app_event_register(user_ble_phy_event_handler);
}

uint8_t user_ble_phy_get_current(uint8_t* tx_phy, uint8_t* rx_phy,
                                 uint8_t* pkt_fmt)
{
    const llConnState_t* ctx = &pConnContext[0];

    /* active is set when the connection is established and cleared when the
       link is torn down; allocConn alone can stay set after a disconnect. */
    if (!ctx->active)
        return FALSE;

    if (tx_phy != NULL)
        *tx_phy = ctx->llPhyModeCtrl.local.txPhy;
    if (rx_phy != NULL)
        *rx_phy = ctx->llPhyModeCtrl.local.rxPhy;
    if (pkt_fmt != NULL)
        *pkt_fmt = ctx->llRfPhyPktFmt;

    return TRUE;
}

uint16_t user_ble_phy_tx_time(uint16_t octets)
{
    uint8_t tx_phy = LE_1M_PHY;
    uint8_t rx_phy = LE_1M_PHY;
    uint8_t fmt    = PKT_FMT_BLE1M;
    uint8_t shift;

    (void)user_ble_phy_get_current(&tx_phy, &rx_phy, &fmt);

    /* MaxTxTime is in microseconds.  The +14 octets is the overhead margin
       used by the SDK's 1M formula (251 + 14 -> 2120 us); the same figure
       scaled by the bit period gives the 2M / Coded values.  For a Coded
       link the RF packet format distinguishes S=2 (500K) from S=8 (125K);
       if the controller did not set it, assume the shorter S=2 time. */
    if (tx_phy == LE_2M_PHY)
        shift = 2;
    else if (tx_phy == LE_CODED_PHY)
        shift = (fmt == PKT_FMT_BLR125K) ? 6 : 4;
    else
        shift = 3;

    return (uint16_t)((octets + 14u) << shift);
}

uint16_t user_ble_phy_process_event(uint16_t events)
{
    if ((events & USER_BLE_PHY_REQ_EVT) == 0)
    {
        return events;
    }

    if (m_conn_handle == USER_BLE_PHY_INVALID_CONN)
    {
        return (events ^ USER_BLE_PHY_REQ_EVT);
    }

    if (!llPermit_ctrl_procedure(m_conn_handle))
    {
        /* One control procedure at a time: if the link is busy (encryption,
           connection parameter update, ...) try again shortly instead of
           letting the controller reject the command. */
        if (m_retry < USER_BLE_PHY_MAX_RETRY)
        {
            m_retry++;
            (void)osal_start_timerEx(m_task_id, USER_BLE_PHY_REQ_EVT,
                                     USER_BLE_PHY_RETRY_MS);
        }
        else
        {
            LOG("[PHY] conn %d: controller busy, requests abandoned\n",
                m_conn_handle);
            m_dle_done    = 1;
            m_phy_pending = 0;
        }

        return (events ^ USER_BLE_PHY_REQ_EVT);
    }

    m_retry = 0;

#if (USER_BLE_PHY_REQUEST_DLE)
    if (!m_dle_done)
    {
        uint16_t tx_time = user_ble_phy_tx_time(251);

        m_dle_done = 1;

        if (HCI_LE_SetDataLengthCmd(m_conn_handle, 251, tx_time) != SUCCESS)
        {
            LOG("[DLE] conn %d: request rejected\n", m_conn_handle);
        }
        else
        {
            LOG("[DLE] conn %d: requested 251\n", m_conn_handle);
        }

        (void)osal_start_timerEx(m_task_id, USER_BLE_PHY_REQ_EVT,
                                 USER_BLE_PHY_DLE_SETTLE_MS);
        return (events ^ USER_BLE_PHY_REQ_EVT);
    }
#endif

#if (USER_BLE_PHY_REQUEST_2M)
    if (m_phy_pending)
    {
        m_phy_pending = 0;

        if (HCI_LE_SetPhyMode(m_conn_handle, 0x00,
                              LE_2M_PHY, LE_2M_PHY, 0x0000) == SUCCESS)
        {
            LOG("[PHY] conn %d: requested LE 2M\n", m_conn_handle);
        }
        else
        {
            LOG("[PHY] conn %d: HCI_LE_SetPhyMode rejected\n", m_conn_handle);
        }
    }
#endif

    return (events ^ USER_BLE_PHY_REQ_EVT);
}
