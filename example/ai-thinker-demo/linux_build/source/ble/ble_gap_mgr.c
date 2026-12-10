/**************************************************************************************************
 * @file    ble_gap_mgr.c
 * @brief   BLE Peripheral GAP manager implementation.
 **************************************************************************************************/

#include "ble_gap_mgr.h"
#include "app_config.h"
#include "app_event.h"
#include "app_osal_events.h"
#include "board_config.h"

#include "OSAL.h"
#include "att.h"
#include "bcomdef.h"
#include "gap.h"
#include "gapgattserver.h"
#include "gatt.h"
#include "gattservapp.h"
#include "hci.h"
#include "ll.h"
#include "ll_def.h"
#include "log.h"
#include "peripheral.h"

#include <string.h>

#define BLE_INVALID_CONN_HANDLE     0xFFFFu

/* SDK global referenced by BLE stack/peripheral helpers */
volatile uint8_t g_current_advType = LL_ADV_CONNECTABLE_UNDIRECTED_EVT;

static uint8_t          s_task_id    = 0u;
static gaprole_States_t s_gap_state  = GAPROLE_INIT;
static uint16_t         s_conn_hdl   = BLE_INVALID_CONN_HANDLE;
static perStatsByChan_t s_per_stats;

static uint8 s_att_device_name[GAP_DEVICE_NAME_LEN] = APP_DEVICE_NAME;

/* Advertising payload (<= 31 bytes): Flags + 16-bit Service UUID + Manufacturer data */
static uint8 s_adv_data[] =
{
    0x02u,
    GAP_ADTYPE_FLAGS,
    (uint8)(GAP_ADTYPE_FLAGS_GENERAL | GAP_ADTYPE_FLAGS_BREDR_NOT_SUPPORTED),

    0x03u,
    GAP_ADTYPE_16BIT_COMPLETE,
    LO_UINT16(APP_USER_SERV_UUID),
    HI_UINT16(APP_USER_SERV_UUID),

    /* [len][0xFF][company_id_lo][company_id_hi][ver]['L']['N']['X'][sleep_flag] */
    0x08u,
    GAP_ADTYPE_MANUFACTURER_SPECIFIC,
    0xFFu, 0xFFu,
    0x01u,
    'L', 'N', 'X',
    (uint8)(APP_LOW_POWER_DEFAULT_ON ? 0x01u : 0x00u)
};

/* Scan response payload (<= 31 bytes): Complete local name + Conn interval + TX power */
static uint8 s_scan_rsp_data[] =
{
    (uint8)(sizeof(APP_DEVICE_NAME)),
    GAP_ADTYPE_LOCAL_NAME_COMPLETE,
    'A', 'I', '-', 'L', 'i', 'n', 'u', 'x', '-', 'P', 'B', '0', '3',

    0x05u,
    GAP_ADTYPE_SLAVE_CONN_INTERVAL_RANGE,
    LO_UINT16(APP_CONN_MIN_INTERVAL),
    HI_UINT16(APP_CONN_MIN_INTERVAL),
    LO_UINT16(APP_CONN_MAX_INTERVAL),
    HI_UINT16(APP_CONN_MAX_INTERVAL),

    0x02u,
    GAP_ADTYPE_POWER_LEVEL,
    (uint8)(int8)BOARD_RF_TX_POWER_DBM
};

static const char *gap_state_name(gaprole_States_t state)
{
    switch (state)
    {
    case GAPROLE_INIT:                  return "INIT";
    case GAPROLE_STARTED:               return "STARTED";
    case GAPROLE_ADVERTISING:           return "ADVERTISING";
    case GAPROLE_WAITING:               return "WAITING";
    case GAPROLE_WAITING_AFTER_TIMEOUT: return "WAITING_TIMEOUT";
    case GAPROLE_CONNECTED:             return "CONNECTED";
    case GAPROLE_CONNECTED_ADV:         return "CONNECTED_ADV";
    case GAPROLE_ERROR:                 return "ERROR";
    default:                            return "UNKNOWN";
    }
}

static void on_gap_state_change(gaprole_States_t new_state)
{
    gaprole_States_t prev_state = s_gap_state;
    s_gap_state = new_state;

    LOG("[GAP] %s -> %s\n", gap_state_name(prev_state), gap_state_name(new_state));

    switch (new_state)
    {
    case GAPROLE_STARTED:
    {
        uint8 own_addr[B_ADDR_LEN];
        uint8 adv_enable = FALSE;

        (void)GAPRole_GetParameter(GAPROLE_BD_ADDR, own_addr);
        LOG("[GAP] name=%s mac=%02X:%02X:%02X:%02X:%02X:%02X\n",
            APP_DEVICE_NAME,
            own_addr[5], own_addr[4], own_addr[3],
            own_addr[2], own_addr[1], own_addr[0]);

        (void)GAPRole_SetParameter(GAPROLE_SCAN_RSP_DATA, (uint8)sizeof(s_scan_rsp_data), s_scan_rsp_data);
        (void)GGS_SetParameter(GGS_DEVICE_NAME_ATT, GAP_DEVICE_NAME_LEN, s_att_device_name);
        (void)GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED, sizeof(uint8), &adv_enable);

        app_ble_ready_evt_t evt;
        memcpy(evt.mac, own_addr, sizeof(evt.mac));
        app_event_notify(APP_EVT_BLE_READY, &evt);

        (void)osal_set_event(s_task_id, APP_EVT_START_ADV);
        break;
    }

    case GAPROLE_ADVERTISING:
        app_event_notify(APP_EVT_BLE_ADV_STARTED, NULL);
        break;

    case GAPROLE_CONNECTED:
    {
        uint16 conn_handle = BLE_INVALID_CONN_HANDLE;
        uint16 conn_intv   = 0u;

        (void)GAPRole_GetParameter(GAPROLE_CONNHANDLE, &conn_handle);
        (void)GAPRole_GetParameter(GAPROLE_CONN_INTERVAL, &conn_intv);
        s_conn_hdl = conn_handle;

        LOG("[GAP] connected handle=%u intv=%u (1.25ms)\n", conn_handle, conn_intv);

        app_ble_conn_evt_t evt = {
            .conn_handle   = conn_handle,
            .conn_interval = conn_intv,
        };
        app_event_notify(APP_EVT_BLE_CONNECTED, &evt);
        break;
    }

    case GAPROLE_WAITING:
    case GAPROLE_WAITING_AFTER_TIMEOUT:
        if ((prev_state == GAPROLE_CONNECTED) || (prev_state == GAPROLE_CONNECTED_ADV))
        {
            app_ble_disconn_evt_t evt = { .conn_handle = s_conn_hdl };
            s_conn_hdl = BLE_INVALID_CONN_HANDLE;
            app_event_notify(APP_EVT_BLE_DISCONNECTED, &evt);
        }
        break;

    default:
        break;
    }
}

static gapRolesCBs_t s_gap_role_cbs =
{
    on_gap_state_change,
    NULL
};

void ble_gap_mgr_init(uint8_t app_task_id)
{
    s_task_id   = app_task_id;
    s_gap_state = GAPROLE_INIT;
    s_conn_hdl  = BLE_INVALID_CONN_HANDLE;

    VOID GAP_SetParamValue(TGAP_CONN_PAUSE_PERIPHERAL, APP_CONN_PAUSE_PERIPHERAL_S);

    {
        uint8  initial_adv_en  = FALSE;
        uint8  param_upd_en    = (uint8)(APP_CONN_PARAM_UPDATE_EN ? TRUE : FALSE);
        uint8  adv_chn_map     = GAP_ADVCHAN_37 | GAP_ADVCHAN_38 | GAP_ADVCHAN_39;
        uint8  adv_type        = g_current_advType;
        uint16 adv_off_time    = 0u;
        uint16 min_interval    = APP_CONN_MIN_INTERVAL;
        uint16 max_interval    = APP_CONN_MAX_INTERVAL;
        uint16 slave_latency   = APP_CONN_SLAVE_LATENCY;
        uint16 conn_timeout    = APP_CONN_SUPERVISION_TO;

        (void)GAPRole_SetParameter(GAPROLE_ADV_EVENT_TYPE, sizeof(uint8), &adv_type);
        (void)GAPRole_SetParameter(GAPROLE_ADV_CHANNEL_MAP, sizeof(uint8), &adv_chn_map);
        (void)GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED, sizeof(uint8), &initial_adv_en);
        (void)GAPRole_SetParameter(GAPROLE_ADVERT_OFF_TIME, sizeof(uint16), &adv_off_time);
        (void)GAPRole_SetParameter(GAPROLE_SCAN_RSP_DATA, (uint8)sizeof(s_scan_rsp_data), s_scan_rsp_data);
        (void)GAPRole_SetParameter(GAPROLE_ADVERT_DATA, (uint8)sizeof(s_adv_data), s_adv_data);
        (void)GAPRole_SetParameter(GAPROLE_PARAM_UPDATE_ENABLE, sizeof(uint8), &param_upd_en);
        (void)GAPRole_SetParameter(GAPROLE_MIN_CONN_INTERVAL, sizeof(uint16), &min_interval);
        (void)GAPRole_SetParameter(GAPROLE_MAX_CONN_INTERVAL, sizeof(uint16), &max_interval);
        (void)GAPRole_SetParameter(GAPROLE_SLAVE_LATENCY, sizeof(uint16), &slave_latency);
        (void)GAPRole_SetParameter(GAPROLE_TIMEOUT_MULTIPLIER, sizeof(uint16), &conn_timeout);
    }

    (void)GGS_SetParameter(GGS_DEVICE_NAME_ATT, GAP_DEVICE_NAME_LEN, s_att_device_name);

    {
        uint16 adv_int = APP_ADV_INTERVAL_UNITS;
        (void)GAP_SetParamValue(TGAP_LIM_DISC_ADV_INT_MIN, adv_int);
        (void)GAP_SetParamValue(TGAP_LIM_DISC_ADV_INT_MAX, adv_int);
        (void)GAP_SetParamValue(TGAP_GEN_DISC_ADV_INT_MIN, adv_int);
        (void)GAP_SetParamValue(TGAP_GEN_DISC_ADV_INT_MAX, adv_int);
    }

    /* Core GAP / GATT services */
    (void)GGS_AddService(GATT_ALL_SERVICES);
    (void)GATTServApp_AddService(GATT_ALL_SERVICES);

    /* PHY & MTU capabilities */
    llInitFeatureSet2MPHY(APP_ENABLE_2M_PHY ? TRUE : FALSE);
    llInitFeatureSetDLE(APP_ENABLE_DLE ? TRUE : FALSE);
    ATT_SetMTUSizeMax(APP_ATT_MTU_SIZE);

    GAP_RegisterForHCIMsgs(s_task_id);
    LL_PLUS_PerStats_Init(&s_per_stats);
}

void ble_gap_mgr_start_device(void)
{
    (void)GAPRole_StartDevice(&s_gap_role_cbs);
    (void)HCI_LE_ReadResolvingListSizeCmd();
}

void ble_gap_mgr_start_adv(void)
{
    uint8 adv_enable = TRUE;
    (void)GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED, sizeof(uint8), &adv_enable);
}

void ble_gap_mgr_set_adv_sleep_flag(bool sleep_enabled)
{
    s_adv_data[sizeof(s_adv_data) - 1u] = sleep_enabled ? 0x01u : 0x00u;
    (void)GAPRole_SetParameter(GAPROLE_ADVERT_DATA, (uint8)sizeof(s_adv_data), s_adv_data);
}
