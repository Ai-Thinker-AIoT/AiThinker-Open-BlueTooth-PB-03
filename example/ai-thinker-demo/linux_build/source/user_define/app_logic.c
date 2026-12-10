/**************************************************************************************************
 * @file    app_logic.c
 * @brief   Pure-C peripheral business logic implementation (zero SDK dependencies).
 **************************************************************************************************/

#include "app_logic.h"
#include "app_event.h"

#include <string.h>

#define APP_INVALID_CONN_HANDLE     0xFFFFu

static app_logic_ops_t   s_ops;
static app_logic_state_t s_state;

static void reply_if_possible(const uint8_t *buf, uint16_t len)
{
    if (!s_state.connected || !s_state.notify_enabled || (buf == NULL) || (len == 0u))
    {
        return;
    }

    if (s_ops.send_notify != NULL)
    {
        (void)s_ops.send_notify(s_state.conn_handle, buf, len);
    }
}

static bool query_sleep_state(void)
{
    if (s_ops.is_sleep_enabled != NULL)
    {
        return s_ops.is_sleep_enabled();
    }
    return false;
}

static void handle_rx_frame(const uint8_t *data, uint16_t len)
{
    if ((data == NULL) || (len == 0u))
    {
        return;
    }

    s_state.rx_frame_count++;

    if ((len == 1u) && (data[0] == APP_CMD_QUERY_STATUS))
    {
        uint8_t rsp[5];
        rsp[0] = (uint8_t)(APP_CMD_QUERY_STATUS | APP_RSP_FLAG);
        rsp[1] = query_sleep_state() ? 1u : 0u;
        rsp[2] = s_state.connected ? 1u : 0u;
        rsp[3] = (uint8_t)(s_state.rx_frame_count & 0xFFu);
        rsp[4] = (uint8_t)((s_state.rx_frame_count >> 8) & 0xFFu);
        reply_if_possible(rsp, (uint16_t)sizeof(rsp));
        return;
    }

    if ((len == 2u) && (data[0] == APP_CMD_SET_LOW_POWER))
    {
        bool enable = (data[1] != 0u);
        if (s_ops.set_sleep != NULL)
        {
            (void)s_ops.set_sleep(enable);
        }

        bool current = query_sleep_state();
        if (s_ops.on_sleep_state_changed != NULL)
        {
            s_ops.on_sleep_state_changed(current);
        }

        uint8_t rsp[2];
        rsp[0] = (uint8_t)(APP_CMD_SET_LOW_POWER | APP_RSP_FLAG);
        rsp[1] = current ? 1u : 0u;
        reply_if_possible(rsp, (uint16_t)sizeof(rsp));
        return;
    }

    if ((len == 1u) && (data[0] == APP_CMD_ENTER_OTA))
    {
        uint8_t rsp[2];
        rsp[0] = (uint8_t)(APP_CMD_ENTER_OTA | APP_RSP_FLAG);
        rsp[1] = 0x00u;
        reply_if_possible(rsp, (uint16_t)sizeof(rsp));

        if (s_ops.request_ota != NULL)
        {
            s_ops.request_ota();
        }
        return;
    }

    /* Default behavior: echo received frame back to peer via Notify */
    reply_if_possible(data, len);
}

static void on_app_event(app_evt_type_t type, const void *data)
{
    switch (type)
    {
    case APP_EVT_BLE_CONNECTED:
        if (data != NULL)
        {
            const app_ble_conn_evt_t *evt = (const app_ble_conn_evt_t *)data;
            s_state.connected      = true;
            s_state.conn_handle    = evt->conn_handle;
            s_state.notify_enabled = false;
        }
        break;

    case APP_EVT_BLE_DISCONNECTED:
        s_state.connected      = false;
        s_state.notify_enabled = false;
        s_state.conn_handle    = APP_INVALID_CONN_HANDLE;
        break;

    case APP_EVT_GATT_NOTIFY_CFG:
        if (data != NULL)
        {
            const app_gatt_notify_cfg_evt_t *evt = (const app_gatt_notify_cfg_evt_t *)data;
            if (evt->conn_handle == s_state.conn_handle)
            {
                s_state.notify_enabled = evt->enabled;
            }
        }
        break;

    case APP_EVT_GATT_RX_DATA:
        if (data != NULL)
        {
            const app_gatt_rx_evt_t *evt = (const app_gatt_rx_evt_t *)data;
            if (evt->conn_handle == s_state.conn_handle)
            {
                handle_rx_frame(evt->data, evt->len);
            }
        }
        break;

    case APP_EVT_BLE_READY:
    case APP_EVT_BLE_ADV_STARTED:
    case APP_EVT_OTA_REQUESTED:
    default:
        break;
    }
}

void app_logic_init(const app_logic_ops_t *ops)
{
    memset(&s_ops, 0, sizeof(s_ops));
    if (ops != NULL)
    {
        s_ops = *ops;
    }

    s_state.connected      = false;
    s_state.notify_enabled = false;
    s_state.conn_handle    = APP_INVALID_CONN_HANDLE;
    s_state.rx_frame_count = 0u;

    (void)app_event_register(on_app_event);
}

void app_logic_get_state(app_logic_state_t *out_state)
{
    if (out_state != NULL)
    {
        *out_state = s_state;
    }
}
