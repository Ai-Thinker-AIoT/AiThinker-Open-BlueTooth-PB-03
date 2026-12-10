/**************************************************************************************************
 * @file    app_event.h
 * @brief   Lightweight publish-subscribe event bus decoupling BLE, BSP, OTA, and app logic.
 *
 * Design:
 * - Zero SDK dependencies (uses only standard C headers).
 * - Runs cleanly on both PHY6222 (Cortex-M0) and Linux host unit tests.
 * - Event payload pointers are valid only during the synchronous callback;
 *   subscribers must copy any data they need to retain.
 **************************************************************************************************/

#ifndef LINUX_BUILD_APP_EVENT_H
#define LINUX_BUILD_APP_EVENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef APP_EVENT_MAX_HANDLERS
#define APP_EVENT_MAX_HANDLERS      6u
#endif

typedef enum
{
    APP_EVT_BLE_READY = 0,          /* data: const app_ble_ready_evt_t*       */
    APP_EVT_BLE_ADV_STARTED,        /* data: NULL                             */
    APP_EVT_BLE_CONNECTED,          /* data: const app_ble_conn_evt_t*        */
    APP_EVT_BLE_DISCONNECTED,       /* data: const app_ble_disconn_evt_t*     */
    APP_EVT_GATT_RX_DATA,           /* data: const app_gatt_rx_evt_t*         */
    APP_EVT_GATT_NOTIFY_CFG,        /* data: const app_gatt_notify_cfg_evt_t* */
    APP_EVT_OTA_REQUESTED           /* data: NULL                             */
} app_evt_type_t;

typedef struct
{
    uint8_t mac[6];
} app_ble_ready_evt_t;

typedef struct
{
    uint16_t conn_handle;
    uint16_t conn_interval;         /* 1.25 ms units */
} app_ble_conn_evt_t;

typedef struct
{
    uint16_t conn_handle;
} app_ble_disconn_evt_t;

typedef struct
{
    uint16_t       conn_handle;
    const uint8_t *data;
    uint16_t       len;
} app_gatt_rx_evt_t;

typedef struct
{
    uint16_t conn_handle;
    bool     enabled;
} app_gatt_notify_cfg_evt_t;

typedef void (*app_evt_handler_t)(app_evt_type_t type, const void *data);

/** Reset the subscriber table. Call once during startup before registrations. */
void app_event_init(void);

/**
 * Register a subscriber callback.
 * @return true on success, false if handler is NULL, duplicate, or table is full.
 */
bool app_event_register(app_evt_handler_t handler);

/** Remove a previously registered subscriber callback. */
void app_event_unregister(app_evt_handler_t handler);

/** Publish an event synchronously to all registered subscribers (task context only). */
void app_event_notify(app_evt_type_t type, const void *data);

#ifdef __cplusplus
}
#endif

#endif /* LINUX_BUILD_APP_EVENT_H */
