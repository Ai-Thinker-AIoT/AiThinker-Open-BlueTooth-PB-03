/**************************************************************************************************
 * @file    test_user_define.c
 * @brief   Linux host unit tests for pure-C user_define modules (app_event & app_logic).
 **************************************************************************************************/

#include "app_event.h"
#include "app_logic.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/*===========================================================================
 * Mock Platform State
 *===========================================================================*/
static uint16_t s_last_notify_handle;
static uint8_t  s_last_notify_buf[64];
static uint16_t s_last_notify_len;
static int      s_notify_calls;

static bool     s_mock_sleep_enabled;
static int      s_adv_sleep_sync_calls;
static bool     s_adv_sleep_synced_val;
static int      s_ota_request_calls;

static void reset_mocks(void)
{
    s_last_notify_handle   = 0xFFFFu;
    memset(s_last_notify_buf, 0, sizeof(s_last_notify_buf));
    s_last_notify_len      = 0u;
    s_notify_calls         = 0;
    s_mock_sleep_enabled   = true;
    s_adv_sleep_sync_calls = 0;
    s_adv_sleep_synced_val = true;
    s_ota_request_calls    = 0;
}

static int mock_send_notify(uint16_t conn_handle, const uint8_t *data, uint16_t len)
{
    s_last_notify_handle = conn_handle;
    assert(len <= sizeof(s_last_notify_buf));
    memcpy(s_last_notify_buf, data, len);
    s_last_notify_len = len;
    s_notify_calls++;
    return 0;
}

static int mock_set_sleep(bool enable)
{
    s_mock_sleep_enabled = enable;
    return 0;
}

static bool mock_is_sleep_enabled(void)
{
    return s_mock_sleep_enabled;
}

static void mock_request_ota(void)
{
    s_ota_request_calls++;
}

static void mock_on_sleep_changed(bool sleep_enabled)
{
    s_adv_sleep_sync_calls++;
    s_adv_sleep_synced_val = sleep_enabled;
}

/*===========================================================================
 * Tests for app_event
 *===========================================================================*/
static int s_sub_a_hits;
static int s_sub_b_hits;

static void sub_a(app_evt_type_t type, const void *data)
{
    (void)data;
    if (type == APP_EVT_BLE_ADV_STARTED)
    {
        s_sub_a_hits++;
    }
}

static void sub_b(app_evt_type_t type, const void *data)
{
    (void)data;
    if (type == APP_EVT_BLE_ADV_STARTED)
    {
        s_sub_b_hits++;
    }
}

static void test_app_event_bus(void)
{
    s_sub_a_hits = 0;
    s_sub_b_hits = 0;

    app_event_init();
    assert(!app_event_register(NULL));
    assert(app_event_register(sub_a));
    assert(!app_event_register(sub_a)); /* reject duplicate */
    assert(app_event_register(sub_b));

    app_event_notify(APP_EVT_BLE_ADV_STARTED, NULL);
    assert(s_sub_a_hits == 1);
    assert(s_sub_b_hits == 1);

    app_event_unregister(sub_a);
    app_event_notify(APP_EVT_BLE_ADV_STARTED, NULL);
    assert(s_sub_a_hits == 1);
    assert(s_sub_b_hits == 2);
}

/*===========================================================================
 * Tests for app_logic
 *===========================================================================*/
static void setup_logic(void)
{
    reset_mocks();
    app_event_init();
    const app_logic_ops_t ops = {
        .send_notify            = mock_send_notify,
        .set_sleep              = mock_set_sleep,
        .is_sleep_enabled       = mock_is_sleep_enabled,
        .request_ota            = mock_request_ota,
        .on_sleep_state_changed = mock_on_sleep_changed,
    };
    app_logic_init(&ops);
}

static void simulate_connect_and_enable_notify(uint16_t handle)
{
    app_ble_conn_evt_t conn = { .conn_handle = handle, .conn_interval = 24u };
    app_event_notify(APP_EVT_BLE_CONNECTED, &conn);

    app_gatt_notify_cfg_evt_t cccd = { .conn_handle = handle, .enabled = true };
    app_event_notify(APP_EVT_GATT_NOTIFY_CFG, &cccd);
}

static void test_logic_echo_and_notify_gating(void)
{
    setup_logic();

    /* Connected, but notifications NOT enabled yet */
    app_ble_conn_evt_t conn = { .conn_handle = 1u, .conn_interval = 24u };
    app_event_notify(APP_EVT_BLE_CONNECTED, &conn);

    const uint8_t payload[] = { 'H', 'e', 'l', 'l', 'o' };
    app_gatt_rx_evt_t rx = { .conn_handle = 1u, .data = payload, .len = sizeof(payload) };
    app_event_notify(APP_EVT_GATT_RX_DATA, &rx);
    assert(s_notify_calls == 0);

    /* Enable notifications and send again -> should echo */
    app_gatt_notify_cfg_evt_t cccd = { .conn_handle = 1u, .enabled = true };
    app_event_notify(APP_EVT_GATT_NOTIFY_CFG, &cccd);

    app_event_notify(APP_EVT_GATT_RX_DATA, &rx);
    assert(s_notify_calls == 1);
    assert(s_last_notify_handle == 1u);
    assert(s_last_notify_len == sizeof(payload));
    assert(memcmp(s_last_notify_buf, payload, sizeof(payload)) == 0);

    /* Disconnect resets state */
    app_ble_disconn_evt_t disconn = { .conn_handle = 1u };
    app_event_notify(APP_EVT_BLE_DISCONNECTED, &disconn);
    app_logic_state_t st;
    app_logic_get_state(&st);
    assert(!st.connected);
    assert(!st.notify_enabled);
    assert(st.rx_frame_count == 2u);
}

static void test_logic_commands_status_sleep_ota(void)
{
    setup_logic();
    simulate_connect_and_enable_notify(0u);

    /* 1. Query status [0x01] */
    const uint8_t cmd_status[] = { APP_CMD_QUERY_STATUS };
    app_gatt_rx_evt_t rx = { .conn_handle = 0u, .data = cmd_status, .len = 1u };
    app_event_notify(APP_EVT_GATT_RX_DATA, &rx);
    assert(s_notify_calls == 1);
    assert(s_last_notify_len == 5u);
    assert(s_last_notify_buf[0] == (APP_CMD_QUERY_STATUS | APP_RSP_FLAG));
    assert(s_last_notify_buf[1] == 1u); /* sleep ON */
    assert(s_last_notify_buf[2] == 1u); /* connected */
    assert(s_last_notify_buf[3] == 1u); /* rx_count = 1 */

    /* 2. Disable low-power sleep [0x07, 0x00] */
    const uint8_t cmd_lp_off[] = { APP_CMD_SET_LOW_POWER, 0x00u };
    rx.data = cmd_lp_off;
    rx.len  = 2u;
    app_event_notify(APP_EVT_GATT_RX_DATA, &rx);
    assert(!s_mock_sleep_enabled);
    assert(s_adv_sleep_sync_calls == 1);
    assert(!s_adv_sleep_synced_val);
    assert(s_last_notify_len == 2u);
    assert(s_last_notify_buf[0] == (APP_CMD_SET_LOW_POWER | APP_RSP_FLAG));
    assert(s_last_notify_buf[1] == 0u);

    /* 3. Request PhyPlus OTA reboot [0x0F] */
    const uint8_t cmd_ota[] = { APP_CMD_ENTER_OTA };
    rx.data = cmd_ota;
    rx.len  = 1u;
    app_event_notify(APP_EVT_GATT_RX_DATA, &rx);
    assert(s_ota_request_calls == 1);
    assert(s_last_notify_len == 2u);
    assert(s_last_notify_buf[0] == (APP_CMD_ENTER_OTA | APP_RSP_FLAG));
    assert(s_last_notify_buf[1] == 0x00u);
}

int main(void)
{
    test_app_event_bus();
    test_logic_echo_and_notify_gating();
    test_logic_commands_status_sleep_ota();
    printf("[PASS] all user_define unit tests passed!\n");
    return 0;
}
