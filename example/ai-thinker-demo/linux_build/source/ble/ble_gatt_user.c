/**************************************************************************************************
 * @file    ble_gatt_user.c
 * @brief   Custom user GATT service implementation (0xFFF0 / 0xFFF1 RX / 0xFFF2 TX).
 **************************************************************************************************/

#include "ble_gatt_user.h"
#include "app_config.h"
#include "app_event.h"

#include "OSAL.h"
#include "att.h"
#include "bcomdef.h"
#include "gatt.h"
#include "gatt_uuid.h"
#include "gattservapp.h"
#include "linkdb.h"
#include "log.h"

#include <string.h>

#define USER_TX_VAL_ATTR_IDX    4u

static CONST uint8 s_serv_uuid[ATT_BT_UUID_SIZE] =
{
    LO_UINT16(APP_USER_SERV_UUID), HI_UINT16(APP_USER_SERV_UUID)
};

static CONST uint8 s_rx_uuid[ATT_BT_UUID_SIZE] =
{
    LO_UINT16(APP_USER_RX_CHAR_UUID), HI_UINT16(APP_USER_RX_CHAR_UUID)
};

static CONST uint8 s_tx_uuid[ATT_BT_UUID_SIZE] =
{
    LO_UINT16(APP_USER_TX_CHAR_UUID), HI_UINT16(APP_USER_TX_CHAR_UUID)
};

static CONST gattAttrType_t s_user_service = { ATT_BT_UUID_SIZE, s_serv_uuid };

static uint8 s_rx_props = GATT_PROP_WRITE | GATT_PROP_WRITE_NO_RSP;
static uint8 s_rx_dummy = 0u;

static uint8 s_tx_props = GATT_PROP_READ | GATT_PROP_NOTIFY;
static uint8 s_tx_val[APP_USER_CHAR_MAX_LEN];
static uint16_t s_tx_len = 0u;
static gattCharCfg_t s_tx_cccd[GATT_MAX_NUM_CONN];

static gattAttribute_t s_user_attr_tbl[] =
{
    /* 0: Primary Service */
    {
        { ATT_BT_UUID_SIZE, primaryServiceUUID },
        GATT_PERMIT_READ,
        0,
        (uint8 *)&s_user_service
    },
    /* 1: RX Characteristic Declaration */
    {
        { ATT_BT_UUID_SIZE, characterUUID },
        GATT_PERMIT_READ,
        0,
        &s_rx_props
    },
    /* 2: RX Characteristic Value (0xFFF1) */
    {
        { ATT_BT_UUID_SIZE, s_rx_uuid },
        GATT_PERMIT_WRITE,
        0,
        &s_rx_dummy
    },
    /* 3: TX Characteristic Declaration */
    {
        { ATT_BT_UUID_SIZE, characterUUID },
        GATT_PERMIT_READ,
        0,
        &s_tx_props
    },
    /* 4: TX Characteristic Value (0xFFF2) */
    {
        { ATT_BT_UUID_SIZE, s_tx_uuid },
        GATT_PERMIT_READ,
        0,
        s_tx_val
    },
    /* 5: TX Client Characteristic Configuration (CCCD 0x2902) */
    {
        { ATT_BT_UUID_SIZE, clientCharCfgUUID },
        GATT_PERMIT_READ | GATT_PERMIT_WRITE,
        0,
        (uint8 *)s_tx_cccd
    }
};

static uint8 user_read_attr_cb(uint16 conn_handle, gattAttribute_t *p_attr,
                               uint8 *p_value, uint16 *p_len, uint16 offset, uint8 max_len)
{
    (void)conn_handle;

    if (p_attr->type.len != ATT_BT_UUID_SIZE)
    {
        *p_len = 0u;
        return ATT_ERR_INVALID_HANDLE;
    }

    uint16 uuid = BUILD_UINT16(p_attr->type.uuid[0], p_attr->type.uuid[1]);
    if (uuid == APP_USER_TX_CHAR_UUID)
    {
        if (offset >= s_tx_len)
        {
            *p_len = 0u;
            return (s_tx_len == 0u) ? SUCCESS : ATT_ERR_INVALID_OFFSET;
        }
        uint16 avail = (uint16)(s_tx_len - offset);
        *p_len = (avail < max_len) ? avail : max_len;
        memcpy(p_value, &s_tx_val[offset], *p_len);
        return SUCCESS;
    }

    *p_len = 0u;
    return ATT_ERR_ATTR_NOT_FOUND;
}

static bStatus_t user_write_attr_cb(uint16 conn_handle, gattAttribute_t *p_attr,
                                    uint8 *p_value, uint16 len, uint16 offset)
{
    if (p_attr->type.len != ATT_BT_UUID_SIZE)
    {
        return ATT_ERR_INVALID_HANDLE;
    }

    uint16 uuid = BUILD_UINT16(p_attr->type.uuid[0], p_attr->type.uuid[1]);

    if (uuid == APP_USER_RX_CHAR_UUID)
    {
        if (offset != 0u)
        {
            return ATT_ERR_ATTR_NOT_LONG;
        }
        if ((len == 0u) || (len > APP_USER_CHAR_MAX_LEN))
        {
            return ATT_ERR_INVALID_VALUE_SIZE;
        }

        app_gatt_rx_evt_t evt = {
            .conn_handle = conn_handle,
            .data        = p_value,
            .len         = len,
        };
        app_event_notify(APP_EVT_GATT_RX_DATA, &evt);
        return SUCCESS;
    }

    if (uuid == GATT_CLIENT_CHAR_CFG_UUID)
    {
        bStatus_t status = GATTServApp_ProcessCCCWriteReq(
            conn_handle, p_attr, p_value, len, offset, GATT_CLIENT_CFG_NOTIFY);
        if (status == SUCCESS)
        {
            uint16 cfg_val = BUILD_UINT16(p_value[0], p_value[1]);
            app_gatt_notify_cfg_evt_t evt = {
                .conn_handle = conn_handle,
                .enabled     = ((cfg_val & GATT_CLIENT_CFG_NOTIFY) != 0u),
            };
            app_event_notify(APP_EVT_GATT_NOTIFY_CFG, &evt);
        }
        return status;
    }

    return ATT_ERR_ATTR_NOT_FOUND;
}

static void user_conn_status_cb(uint16 conn_handle, uint8 change_type)
{
    if ((conn_handle != LOOPBACK_CONNHANDLE) &&
        ((change_type == LINKDB_STATUS_UPDATE_REMOVED) ||
         ((change_type == LINKDB_STATUS_UPDATE_STATEFLAGS) && !linkDB_Up(conn_handle))))
    {
        GATTServApp_InitCharCfg(conn_handle, s_tx_cccd);
    }
}

static CONST gattServiceCBs_t s_user_serv_cbs =
{
    user_read_attr_cb,
    user_write_attr_cb,
    NULL
};

int ble_gatt_user_init(void)
{
    GATTServApp_InitCharCfg(INVALID_CONNHANDLE, s_tx_cccd);
    (void)linkDB_Register(user_conn_status_cb);

    bStatus_t ret = GATTServApp_RegisterService(
        s_user_attr_tbl, GATT_NUM_ATTRS(s_user_attr_tbl), &s_user_serv_cbs);
    LOG("[GATT] user service 0x%04X reg=%d\n", APP_USER_SERV_UUID, ret);
    return (int)ret;
}

int ble_gatt_user_notify(uint16_t conn_handle, const uint8_t *data, uint16_t len)
{
    if ((data == NULL) || (len == 0u) || (len > APP_USER_CHAR_MAX_LEN))
    {
        return INVALIDPARAMETER;
    }

    uint16 cccd = GATTServApp_ReadCharCfg(conn_handle, s_tx_cccd);
    if ((cccd & GATT_CLIENT_CFG_NOTIFY) == 0u)
    {
        return bleNotReady;
    }

    memcpy(s_tx_val, data, len);
    s_tx_len = len;

    attHandleValueNoti_t noti;
    memset(&noti, 0, sizeof(noti));
    noti.handle = s_user_attr_tbl[USER_TX_VAL_ATTR_IDX].handle;
    noti.len    = len;
    memcpy(noti.value, data, len);

    return (int)GATT_Notification(conn_handle, &noti, FALSE);
}
