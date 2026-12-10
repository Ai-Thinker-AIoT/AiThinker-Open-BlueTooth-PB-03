/**************************************************************************************************
 * @file    ble_devinfo.c
 * @brief   Device Information Service (0x180A) implementation.
 *
 * Subscribes to APP_EVT_BLE_READY so System ID and Serial Number are populated
 * automatically from the module MAC without coupling to ble_gap_mgr.
 **************************************************************************************************/

#include "ble_devinfo.h"
#include "app_config.h"
#include "app_event.h"

#include "att.h"
#include "bcomdef.h"
#include "gatt.h"
#include "gatt_profile_uuid.h"
#include "gatt_uuid.h"
#include "gattservapp.h"

#include <string.h>

#define DEVINFO_SYS_ID_LEN      8u
#define DEVINFO_SERIAL_LEN      12u

static CONST uint8 s_serv_uuid[ATT_BT_UUID_SIZE] = { LO_UINT16(DEVINFO_SERV_UUID), HI_UINT16(DEVINFO_SERV_UUID) };
static CONST uint8 s_sys_id_uuid[ATT_BT_UUID_SIZE] = { LO_UINT16(SYSTEM_ID_UUID), HI_UINT16(SYSTEM_ID_UUID) };
static CONST uint8 s_model_uuid[ATT_BT_UUID_SIZE] = { LO_UINT16(MODEL_NUMBER_UUID), HI_UINT16(MODEL_NUMBER_UUID) };
static CONST uint8 s_serial_uuid[ATT_BT_UUID_SIZE] = { LO_UINT16(SERIAL_NUMBER_UUID), HI_UINT16(SERIAL_NUMBER_UUID) };
static CONST uint8 s_fw_rev_uuid[ATT_BT_UUID_SIZE] = { LO_UINT16(FIRMWARE_REV_UUID), HI_UINT16(FIRMWARE_REV_UUID) };
static CONST uint8 s_hw_rev_uuid[ATT_BT_UUID_SIZE] = { LO_UINT16(HARDWARE_REV_UUID), HI_UINT16(HARDWARE_REV_UUID) };
static CONST uint8 s_sw_rev_uuid[ATT_BT_UUID_SIZE] = { LO_UINT16(SOFTWARE_REV_UUID), HI_UINT16(SOFTWARE_REV_UUID) };
static CONST uint8 s_mfr_uuid[ATT_BT_UUID_SIZE] = { LO_UINT16(MANUFACTURER_NAME_UUID), HI_UINT16(MANUFACTURER_NAME_UUID) };

static CONST gattAttrType_t s_devinfo_service = { ATT_BT_UUID_SIZE, s_serv_uuid };

static uint8 s_read_props = GATT_PROP_READ;
static uint8 s_sys_id[DEVINFO_SYS_ID_LEN] = { 0 };
static uint8 s_serial[DEVINFO_SERIAL_LEN + 1u] = "000000000000";
static const uint8 s_model[]  = APP_MODEL_NUMBER;
static const uint8 s_fw_rev[] = APP_FIRMWARE_REV;
static const uint8 s_hw_rev[] = APP_HARDWARE_REV;
static const uint8 s_sw_rev[] = APP_SOFTWARE_REV;
static const uint8 s_mfr[]    = APP_MANUFACTURER_NAME;

static gattAttribute_t s_devinfo_attr_tbl[] =
{
    { { ATT_BT_UUID_SIZE, primaryServiceUUID }, GATT_PERMIT_READ, 0, (uint8 *)&s_devinfo_service },

    { { ATT_BT_UUID_SIZE, characterUUID }, GATT_PERMIT_READ, 0, &s_read_props },
    { { ATT_BT_UUID_SIZE, s_sys_id_uuid }, GATT_PERMIT_READ, 0, s_sys_id },

    { { ATT_BT_UUID_SIZE, characterUUID }, GATT_PERMIT_READ, 0, &s_read_props },
    { { ATT_BT_UUID_SIZE, s_model_uuid },  GATT_PERMIT_READ, 0, (uint8 *)s_model },

    { { ATT_BT_UUID_SIZE, characterUUID }, GATT_PERMIT_READ, 0, &s_read_props },
    { { ATT_BT_UUID_SIZE, s_serial_uuid }, GATT_PERMIT_READ, 0, s_serial },

    { { ATT_BT_UUID_SIZE, characterUUID }, GATT_PERMIT_READ, 0, &s_read_props },
    { { ATT_BT_UUID_SIZE, s_fw_rev_uuid }, GATT_PERMIT_READ, 0, (uint8 *)s_fw_rev },

    { { ATT_BT_UUID_SIZE, characterUUID }, GATT_PERMIT_READ, 0, &s_read_props },
    { { ATT_BT_UUID_SIZE, s_hw_rev_uuid }, GATT_PERMIT_READ, 0, (uint8 *)s_hw_rev },

    { { ATT_BT_UUID_SIZE, characterUUID }, GATT_PERMIT_READ, 0, &s_read_props },
    { { ATT_BT_UUID_SIZE, s_sw_rev_uuid }, GATT_PERMIT_READ, 0, (uint8 *)s_sw_rev },

    { { ATT_BT_UUID_SIZE, characterUUID }, GATT_PERMIT_READ, 0, &s_read_props },
    { { ATT_BT_UUID_SIZE, s_mfr_uuid },    GATT_PERMIT_READ, 0, (uint8 *)s_mfr },
};

static uint8 read_slice(const uint8 *src, uint16 total_len,
                        uint8 *dst, uint16 *p_len, uint16 offset, uint8 max_len)
{
    if (offset >= total_len)
    {
        *p_len = 0u;
        return ATT_ERR_INVALID_OFFSET;
    }

    uint16 avail = (uint16)(total_len - offset);
    *p_len = (avail < max_len) ? avail : max_len;
    memcpy(dst, &src[offset], *p_len);
    return SUCCESS;
}

static uint8 devinfo_read_cb(uint16 conn_handle, gattAttribute_t *p_attr,
                             uint8 *p_value, uint16 *p_len, uint16 offset, uint8 max_len)
{
    (void)conn_handle;
    uint16 uuid = BUILD_UINT16(p_attr->type.uuid[0], p_attr->type.uuid[1]);

    switch (uuid)
    {
    case SYSTEM_ID_UUID:
        return read_slice(s_sys_id, DEVINFO_SYS_ID_LEN, p_value, p_len, offset, max_len);
    case MODEL_NUMBER_UUID:
        return read_slice(s_model, (uint16)(sizeof(s_model) - 1u), p_value, p_len, offset, max_len);
    case SERIAL_NUMBER_UUID:
        return read_slice(s_serial, DEVINFO_SERIAL_LEN, p_value, p_len, offset, max_len);
    case FIRMWARE_REV_UUID:
        return read_slice(s_fw_rev, (uint16)(sizeof(s_fw_rev) - 1u), p_value, p_len, offset, max_len);
    case HARDWARE_REV_UUID:
        return read_slice(s_hw_rev, (uint16)(sizeof(s_hw_rev) - 1u), p_value, p_len, offset, max_len);
    case SOFTWARE_REV_UUID:
        return read_slice(s_sw_rev, (uint16)(sizeof(s_sw_rev) - 1u), p_value, p_len, offset, max_len);
    case MANUFACTURER_NAME_UUID:
        return read_slice(s_mfr, (uint16)(sizeof(s_mfr) - 1u), p_value, p_len, offset, max_len);
    default:
        *p_len = 0u;
        return ATT_ERR_ATTR_NOT_FOUND;
    }
}

static void on_ble_event(app_evt_type_t type, const void *data)
{
    static const char hex_digits[] = "0123456789ABCDEF";

    if ((type != APP_EVT_BLE_READY) || (data == NULL))
    {
        return;
    }

    const app_ble_ready_evt_t *evt = (const app_ble_ready_evt_t *)data;
    s_sys_id[0] = evt->mac[0];
    s_sys_id[1] = evt->mac[1];
    s_sys_id[2] = evt->mac[2];
    s_sys_id[3] = 0x00u;
    s_sys_id[4] = 0x00u;
    s_sys_id[5] = evt->mac[3];
    s_sys_id[6] = evt->mac[4];
    s_sys_id[7] = evt->mac[5];

    /* Format MAC MSB-first into 12 uppercase hex characters */
    for (int i = 0; i < 6; i++)
    {
        uint8_t b = evt->mac[5 - i];
        s_serial[i * 2]     = (uint8)hex_digits[(b >> 4) & 0x0Fu];
        s_serial[i * 2 + 1] = (uint8)hex_digits[b & 0x0Fu];
    }
    s_serial[DEVINFO_SERIAL_LEN] = '\0';
}

static CONST gattServiceCBs_t s_devinfo_cbs =
{
    devinfo_read_cb,
    NULL,
    NULL
};

int ble_devinfo_init(void)
{
    (void)app_event_register(on_ble_event);
    return (int)GATTServApp_RegisterService(
        s_devinfo_attr_tbl, GATT_NUM_ATTRS(s_devinfo_attr_tbl), &s_devinfo_cbs);
}
