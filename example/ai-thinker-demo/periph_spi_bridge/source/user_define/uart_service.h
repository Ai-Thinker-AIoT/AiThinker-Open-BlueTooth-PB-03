/**************************************************************************************************
    @file     uart_service.h
    @brief    BLE UART-like Vendor Service (Service 5: UUID 55535343).

              Implements a simple bidirectional serial-port-over-BLE service
              with two characteristics:

              - Char 1 (RX): Write + WriteWithoutResp  — peer writes data to device
              - Char 2 (TX): Read + Notify              — device sends data to peer

    Architecture:
              The service lives entirely in user_define/ — it does NOT modify any
              SDK source file under components/.  Consumer modules (e.g. AT command
              layer) register a receive callback via UartService_RegisterRxCB() to
              be notified when the peer writes data.  They send data back via
              UartService_SendNotify().

    Usage:
              1. simpleBLEPeripheral.c calls UartService_AddService(GATT_ALL_SERVICES)
                 during BLE slave init (same spot as SimpleProfile_AddService).
              2. Consumer (e.g. AT module) implements uart_service_rx_cb_t and calls
                 UartService_RegisterRxCB() during its init.
              3. When the consumer has data to send, it calls UartService_SendNotify()
                 with the target connHandle.

    Design:
              - Zero SDK dependencies beyond standard BLE host headers (gattservapp.h,
                gatt.h, linkdb.h).  No components/profiles/ files are modified.
              - Follows the same GATT service pattern as DevInfo / multiRoleProfile.
              - CCCD is managed internally; consumers don't need to worry about it.

    Service 5 spec (from report.md):
              ┌──────────────────────────────────────────────────────────────┐
              │ Service   UUID: 55535343-FE7D-4AE5-8FA9-9FAFD205E455        │
              │ Char 1    UUID: 49535343-8841-43F4-A8D4-ECBE34729BB3        │
              │           Prop: Write, WriteWithoutResp                      │
              │ Char 2    UUID: 49535343-1E4D-4BD9-BA61-23C647249616        │
              │           Prop: Read, Notify                                 │
              │           Desc: CCCD (00002902)                              │
              └──────────────────────────────────────────────────────────────┘
**************************************************************************************************/

#ifndef __UART_SERVICE_H__
#define __UART_SERVICE_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "bcomdef.h"
#include "types.h"

/*==========================================================================
 * Receive Callback Type
 *
 * Called when the peer writes data to Char 1 (RX).
 * Runs in GATT server callback context (OSAL task context).
 *
 * IMPORTANT: The data pointer is only valid for the duration of the call.
 * If the handler needs to retain data, it must copy it.
 *==========================================================================*/
typedef void (*uart_service_rx_cb_t)(uint16 connHandle, uint8* data, uint16 len);

/*==========================================================================
 * Public API
 *==========================================================================*/

/**
 * @brief Register the UART Vendor Service (Service 5) with the GATT server.
 *        Call once during BLE slave init, guarded by MAX_CONNECTION_SLAVE_NUM > 0.
 *
 * @param services  Bitmap of services to add (pass GATT_ALL_SERVICES).
 * @return SUCCESS or error status.
 */
bStatus_t UartService_AddService(uint32 services);

/**
 * @brief Register a callback for received data (Char 1 writes from peer).
 *
 * @param cb  Function to call when the peer writes to the RX characteristic.
 *            NULL to unregister.
 * @return SUCCESS on success, bleInvalidRange if cb is NULL.
 */
bStatus_t UartService_RegisterRxCB(uart_service_rx_cb_t cb);

/**
 * @brief Send notification data to a connected peer over Char 2 (TX).
 *        Silently succeeds or fails based on CCCD state — callers should
 *        not assume delivery without checking return value.
 *
 * @param connHandle  Connection to send to (from BLE connect event).
 * @param data        Data buffer to send.
 * @param len         Length of data in bytes.
 * @return SUCCESS if notification was queued, bleNotReady if notify is
 *         not enabled for this connection, or an error code.
 */
bStatus_t UartService_SendNotify(uint16 connHandle, uint8* data, uint16 len);

/**
 * @brief Check whether the peer on connHandle has enabled notifications
 *        (CCCD bit 0) for Char 2.
 *        Useful for diagnostics: C=1 but N=0 means the phone is connected but
 *        has not subscribed, so all SPI->BLE data will be dropped.
 */
bool UartService_IsNotifyEnabled(uint16 connHandle);

#ifdef __cplusplus
}
#endif

#endif /* __UART_SERVICE_H__ */
