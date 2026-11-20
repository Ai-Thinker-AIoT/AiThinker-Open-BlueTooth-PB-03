/**************************************************************************************************
    @file     user_at_cmd.h
    @brief    AT command definitions — all custom AT commands are declared here.

    Architecture:
      - user_at.h/c   → Framework (parser, dispatcher, response helpers)
      - user_at_cmd.h/c → Commands (handlers + command table)
      - main.c        → Application (registers commands via user_at_init)

    To add a new AT command:
      1. Implement a handler function (signature: user_at_handler_t).
      2. Add an entry to the command table (user_at_cmd_t array).
      3. Rebuild.

    Design: Low coupling — the framework knows nothing about specific commands.
            High cohesion — all command logic lives in this single file pair.
**************************************************************************************************/

#ifndef __USER_AT_CMD_H__
#define __USER_AT_CMD_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "user_at.h"

/*==========================================================================
 * Exported Command Table
 *==========================================================================*/

/** Pointer to the complete AT command table. Terminated by {NULL, NULL, NULL}. */
extern const user_at_cmd_t g_user_at_cmd_table[];

/** Number of entries in the command table (excluding terminator). */
extern const uint8_t g_user_at_cmd_count;

/*==========================================================================
 * Unsolicited Event Init
 *==========================================================================*/

/**
 * @brief Register the AT module as a consumer of application events.
 *        Must be called once at boot (after app_event_init(), before
 *        BLE activity starts) so that BLE connection/disconnection
 *        events are automatically reported as +EVENT:... on the AT UART.
 */
void user_at_event_init(void);

/**
 * @brief Register the AT module as a consumer of BLE UART service data
 *        (Service 5, Char 1 RX).
 *
 *        Must be called after UartService_AddService() has run (which
 *        happens inside multiRoleApp_Init() during OSAL start).  Call
 *        this from the first application-level init that runs after
 *        OSAL tasks are created, or from an appropriate OSAL event
 *        handler.
 *
 *        This is separate from user_at_event_init() because the GATT
 *        service must be registered before the RX callback is set.
 */
void user_at_ble_uart_init(void);

#ifdef __cplusplus
}
#endif

#endif /* __USER_AT_CMD_H__ */
