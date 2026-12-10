/**************************************************************************************************
 * @file    app_logic.h
 * @brief   Pure-C peripheral business logic module (zero SDK dependencies).
 *
 * All platform interactions (BLE notify, low-power sleep control, OTA trigger)
 * are injected through app_logic_ops_t, and all BLE state/data inputs arrive
 * through app_event. This makes the module trivially unit-testable on Linux.
 *
 * Built-in command protocol on User GATT RX (0xFFF1):
 * - [0x01]            -> Query status -> Notify [0x81, sleep_on, connected, rx_cnt_lo, rx_cnt_hi]
 * - [0x07, 0x00|0x01] -> Disable/enable low-power sleep -> Notify [0x87, sleep_on]
 * - [0x0F]            -> Request PhyPlus OTA reboot -> Notify [0x8F, 0x00] + request_ota()
 * - Any other frame   -> Echo payload back via Notify (0xFFF2)
 **************************************************************************************************/

#ifndef LINUX_BUILD_APP_LOGIC_H
#define LINUX_BUILD_APP_LOGIC_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define APP_CMD_QUERY_STATUS        0x01u
#define APP_CMD_SET_LOW_POWER       0x07u
#define APP_CMD_ENTER_OTA           0x0Fu

#define APP_RSP_FLAG                0x80u

typedef struct
{
    int  (*send_notify)(uint16_t conn_handle, const uint8_t *data, uint16_t len);
    int  (*set_sleep)(bool enable);
    bool (*is_sleep_enabled)(void);
    void (*request_ota)(void);
    void (*on_sleep_state_changed)(bool sleep_enabled);
} app_logic_ops_t;

typedef struct
{
    bool     connected;
    bool     notify_enabled;
    uint16_t conn_handle;
    uint16_t rx_frame_count;
} app_logic_state_t;

/**
 * Initialize business logic and register its subscriber on app_event.
 * Must be called after app_event_init().
 */
void app_logic_init(const app_logic_ops_t *ops);

/** Inspect current business logic state (useful for diagnostics & unit tests). */
void app_logic_get_state(app_logic_state_t *out_state);

#ifdef __cplusplus
}
#endif

#endif /* LINUX_BUILD_APP_LOGIC_H */
