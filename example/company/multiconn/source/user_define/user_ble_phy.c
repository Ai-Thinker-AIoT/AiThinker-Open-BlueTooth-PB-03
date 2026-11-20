/**************************************************************************************************
    @file     user_ble_phy.c
    @brief    Peripheral-side LE 2M PHY request implementation.

    Flow:
      CONNECTED (slave role)
        └─ timer USER_BLE_PHY_REQUEST_DELAY_MS
             └─ USER_BLE_PHY_REQ_EVT in the application task
                  ├─ controller busy?  → retry every USER_BLE_PHY_RETRY_MS
                  └─ idle              → HCI_LE_SetPhyMode(2M/2M)
      DISCONNECTED (same handle)
        └─ cancel pending request / timer

    Design: everything lives in user_define; no SDK source is modified.
**************************************************************************************************/

#include "user_ble_phy.h"
#include "OSAL.h"               /* osal_start_timerEx / osal_stop_timerEx */
#include "hci.h"                /* HCI_LE_SetPhyMode / HCI_LE_SetDefaultPhyMode */
#include "ll.h"                 /* LE_2M_PHY (ll_def.h) */
#include "ll_hw_drv.h"          /* ll_hw_set_tfifo_space / LL_HW_FIFO_* */
#include "multi.h"              /* Slave_Role */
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
extern uint8 llPermit_ctrl_procedure(uint16 connId);

/*==========================================================================
 * Local State
 *==========================================================================*/

static uint8_t  m_task_id;                              /* application task   */
static uint16_t m_conn_handle = USER_BLE_PHY_INVALID_CONN;
static uint8_t  m_pending;                              /* request outstanding */
static uint8_t  m_retry;                                /* retries used        */

/*==========================================================================
 * Local — app_event Subscriber
 *==========================================================================*/

static void user_ble_phy_event_handler(app_evt_type_t type, const void* data)
{
    switch (type)
    {
    case APP_EVT_BLE_CONNECTED:
    {
#if (USER_BLE_PHY_REQUEST_2M)
        const ble_conn_evt_t* evt = (const ble_conn_evt_t*)data;

        /* Only peripheral links: the phone is the central and this module is
           the slave, so we are the side that asks for the 2M PHY. */
        if (evt->role != (uint8_t)Slave_Role)
        {
            break;
        }

        m_conn_handle = evt->connHandle;
        m_retry       = 0;
        m_pending     = 1;

        /* Defer the request: let LL feature exchange and any startup procedure
           complete so the peer already knows we support LE 2M. */
        (void)osal_start_timerEx(m_task_id, USER_BLE_PHY_REQ_EVT,
                                 USER_BLE_PHY_REQUEST_DELAY_MS);
#endif
        break;
    }

    case APP_EVT_BLE_DISCONNECTED:
    {
        const ble_disconn_evt_t* evt = (const ble_disconn_evt_t*)data;

        if (evt->connHandle == m_conn_handle)
        {
            m_pending     = 0;
            m_conn_handle = USER_BLE_PHY_INVALID_CONN;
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
    m_task_id     = task_id;
    m_conn_handle = USER_BLE_PHY_INVALID_CONN;
    m_pending     = 0;
    m_retry       = 0;

#if (USER_BLE_PHY_REQUEST_2M)
    /* Enable LE 2M in the controller feature set.  This SDK leaves the feature
       disabled unless the application turns it on, so without this call the
       peer never learns that we support 2M and will reject the request. */
    llInitFeatureSet2MPHY(TRUE);

    /* Host default preference: allow both 1M and 2M (peer-driven procedure). */
    (void)HCI_LE_SetDefaultPhyMode(0x0000, 0x00,
                                   LE_1M_PHY | LE_2M_PHY,
                                   LE_1M_PHY | LE_2M_PHY);
#endif

    /*
     * 5-packets-per-event configuration.
     *
     * HCI_PPLUS_ExtendTRXCmd(TRUE) is required to go above the controller's
     * default ceiling of 4 Tx / 4 Rx.  NOTE: with 8/8 this caused immediate
     * 0x3D (MIC failure) disconnects on encrypted links; 5/5 and 6/6 have
     * been stable.
     */
    (void)HCI_PPLUS_ExtendTRXCmd(TRUE);

    /* RX-heavy burst: five incoming 251-byte packets per event fit comfortably
       in the 3 KB RX FIFO; the 1 KB TX FIFO still covers ACKs and the small
       control PDUs the peripheral sends. */
    ll_hw_set_tfifo_space(LL_HW_FIFO_TX_1K_RX_3K);

    app_event_register(user_ble_phy_event_handler);
}

uint16_t user_ble_phy_process_event(uint16_t events)
{
    if ((events & USER_BLE_PHY_REQ_EVT) == 0)
    {
        return events;
    }

    if (m_pending)
    {
        /* One control procedure at a time: if the link is busy (encryption,
           connection parameter update, ...) try again shortly instead of
           letting the controller reject the command. */
        if (llPermit_ctrl_procedure(m_conn_handle))
        {
            if (HCI_LE_SetPhyMode(m_conn_handle, 0x00,
                                  LE_2M_PHY, LE_2M_PHY, 0x0000) == SUCCESS)
            {
                LOG("[PHY] conn %d: requested LE 2M\n", m_conn_handle);
            }
            else
            {
                LOG("[PHY] conn %d: HCI_LE_SetPhyMode rejected\n", m_conn_handle);
            }

            /* Either way the command was handed to the controller; the peer's
               decision arrives later as PHY_UPDATE_COMPLETE (logged by the
               GAP profile).  Do not keep retrying a negotiation. */
            m_pending = 0;
        }
        else if (m_retry < USER_BLE_PHY_MAX_RETRY)
        {
            m_retry++;
            (void)osal_start_timerEx(m_task_id, USER_BLE_PHY_REQ_EVT,
                                     USER_BLE_PHY_RETRY_MS);
        }
        else
        {
            LOG("[PHY] conn %d: controller busy, request abandoned\n",
                m_conn_handle);
            m_pending = 0;
        }
    }

    return (events ^ USER_BLE_PHY_REQ_EVT);
}
