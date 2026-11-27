/**************************************************************************************************
    @file     uart_bridge.h
    @brief    UART -> BLE direction of the bidirectional transparent bridge.

    The multiconn example only implements BLE -> UART.  This module adds the
    missing direction:

        AT UART RX ISR  ->  4 KB ring  ->  application task  ->  UartService_SendNotify()

    Running the notification in task context is mandatory: GATT/HCI calls
    allocate from the OSAL heap and are not ISR-safe.

    Backpressure: when UartService_SendNotify() returns blePending (host/LL
    buffers full) the ring read pointer is NOT advanced; a short timer retries
    the same bytes.  Data is only dropped when the UART ring itself overflows
    (host cannot keep up) or notifications are not enabled by the peer.

    Design: no SDK source is modified; the BLE service is used through its
    public API only.
**************************************************************************************************/

#ifndef __UART_BRIDGE_H__
#define __UART_BRIDGE_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "types.h"

/*==========================================================================
 * Configuration
 *==========================================================================*/

/* Task event used to drain the ring.  Must not collide with the host
   application's own event bits (see simpleBLEPeripheral.h). */
#define UART_BRIDGE_EVT             0x2000

/* Retry delay after the stack reported blePending. */
#define UART_BRIDGE_RETRY_MS        5

/* UART RX ring: 4 KB ~= 40 ms of slack at 1 Mbaud.  The ring is only used
   in RAW/transparent mode. */
#define UART_BRIDGE_RING_SIZE       4096

/*==========================================================================
 * Public API
 *==========================================================================*/

/**
 * @brief Initialize the bridge, register the BLE event subscriber and bind
 *        to the application task.  Call once from the app task init.
 */
void uart_bridge_init(uint8_t task_id);

/**
 * @brief Push UART RX bytes into the bridge ring (ISR/task safe).
 *        Called from the AT UART passthrough callback while RAW mode is on.
 */
void uart_bridge_feed(const uint8_t* data, uint16_t len);

/**
 * @brief Drain the ring into BLE notifications.  Call from the app task.
 * @return events with UART_BRIDGE_EVT cleared.
 */
uint16_t uart_bridge_process_event(uint16_t events);

/**
 * @brief TRUE while a BLE link is connected and notifications can be sent.
 */
bool uart_bridge_is_connected(void);

/*==========================================================================
 * Diagnostics (AT+STAT)
 *==========================================================================*/

uint32_t uart_bridge_ul_bytes(void);        /* bytes actually notified     */
uint32_t uart_bridge_ul_drops(void);        /* bytes discarded             */
uint32_t uart_bridge_retries(void);         /* blePending retries          */
uint32_t uart_bridge_ring_drops(void);      /* bytes lost in the RX ring   */
void     uart_bridge_reset_stats(void);

#ifdef __cplusplus
}
#endif

#endif /* __UART_BRIDGE_H__ */
