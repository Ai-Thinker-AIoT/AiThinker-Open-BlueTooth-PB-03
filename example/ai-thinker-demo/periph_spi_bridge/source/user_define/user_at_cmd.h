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

/* App-task event used by AT+TPUT's periodic report (0x0080 is unused by the
   application task). */
#define USER_TPUT_EVT               0x0080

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
 * @brief Handle the AT module's periodic events (AT+TPUT).
 *        Call from the application task's ProcessEvent.
 * @return events with USER_TPUT_EVT cleared.
 */
uint16_t user_at_cmd_process_event(uint16_t events);

/**
 * @brief Start the periodic AT+TPUT report without an AT command.
 *        Used by the application init to auto-start at boot.
 * @param period_ms  report period, clamped to 1000..60000 ms.
 */
void user_at_cmd_tput_start(uint32_t period_ms);

#ifdef __cplusplus
}
#endif

#endif /* __USER_AT_CMD_H__ */
