/**************************************************************************************************
    @file     app_event.h
    @brief    Application Event Layer — decouples BLE stack events from consumers.
              Provides a lightweight publish-subscribe mechanism so that BLE
              callbacks (in simpleBLEPeripheral.c) can notify AT, the UART
              bridge, PHY tuning, or future modules without depending on them.

    Architecture:
      ┌────────────────────┐  notify()  ┌──────────────┐  callback  ┌──────────────┐
      │ simpleBLEPeripheral│ ─────────► │  app_event   │ ─────────► │ user_at_cmd  │
      │ (GAP state cb)     │            │  (thin layer)│            │ spi_bridge   │
      └────────────────────┘            └──────────────┘            │ user_ble_phy │
                                                                   └──────────────┘

    Usage:
      1. Consumer (e.g. AT module) implements app_evt_handler_t and calls
         app_event_register() during init.
      2. Producer (e.g. BLE callbacks) calls app_event_notify() with the
         event type and a pointer to the matching event structure.
      3. No module includes another module's header — all coupling is through
         the types defined in this file.

    Design:
      - Zero SDK dependencies (uses only types.h for uint8_t/uint16_t).
      - Multi-subscriber model — up to APP_EVENT_MAX_HANDLERS consumers
        (AT output, BLE PHY control, ...) are called in registration order.
      - Event structs are stack-allocated at the call site; handlers must copy
        data if they need to retain it beyond the callback.
**************************************************************************************************/

#ifndef __APP_EVENT_H__
#define __APP_EVENT_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "types.h"

/*==========================================================================
 * Configuration
 *==========================================================================*/

/** Maximum number of concurrently registered event handlers. */
#ifndef APP_EVENT_MAX_HANDLERS
#define APP_EVENT_MAX_HANDLERS      4
#endif

/*==========================================================================
 * Event Type Enumeration
 *==========================================================================*/

typedef enum
{
    APP_EVT_BLE_CONNECTED,           /* data: ble_conn_evt_t*              */
    APP_EVT_BLE_DISCONNECTED,        /* data: ble_disconn_evt_t*           */
} app_evt_type_t;

/*==========================================================================
 * Event Payload Structures
 *==========================================================================*/

/** Payload for APP_EVT_BLE_CONNECTED */
typedef struct
{
    uint16_t connHandle;             /* Connection handle from BLE stack   */
    uint8_t  role;                   /* Master_Role or Slave_Role          */
    uint8_t  perIdx;                 /* Peripheral index                   */
    uint8_t  addr[6];                /* Peer device MAC address            */
} ble_conn_evt_t;

/** Payload for APP_EVT_BLE_DISCONNECTED */
typedef struct
{
    uint16_t connHandle;             /* Connection handle from BLE stack   */
    uint8_t  role;                   /* Master_Role or Slave_Role          */
    uint8_t  perIdx;                 /* Peripheral index                   */
    uint8_t  reason;                 /* Disconnection reason code          */
} ble_disconn_evt_t;

/*==========================================================================
 * Event Handler Type
 *
 * Called by app_event_notify() from the producer context (typically a
 * BLE callback running in OSAL task context).
 *
 * IMPORTANT: The data pointer is only valid for the duration of the call.
 * If the handler needs to retain data, it must copy it.
 *==========================================================================*/

typedef void (*app_evt_handler_t)(app_evt_type_t type, const void* data);

/*==========================================================================
 * Public API
 *==========================================================================*/

/**
 * @brief Initialize the application event layer.
 *        Call once at boot, before any module registers a handler.
 */
void app_event_init(void);

/**
 * @brief Register an event handler.
 *        Handlers are appended to an internal list and called in
 *        registration order. Registrations beyond APP_EVENT_MAX_HANDLERS
 *        (or a NULL handler) are silently ignored.
 *
 * @param handler  Function to call when events are published.
 */
void app_event_register(app_evt_handler_t handler);

/**
 * @brief Publish an event. Called by event producers (e.g. BLE callbacks).
 *        Safe to call from OSAL task context. NOT ISR-safe.
 *
 * @param type  Event type.
 * @param data  Pointer to the matching event payload struct.
 *              Must not be NULL for the defined event types.
 */
void app_event_notify(app_evt_type_t type, const void* data);

#ifdef __cplusplus
}
#endif

#endif /* __APP_EVENT_H__ */
