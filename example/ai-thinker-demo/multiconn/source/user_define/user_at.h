/**************************************************************************************************
    @file     user_at.h
    @brief    User-defined AT command protocol framework.
              Operates over the AT UART (UART1: P9/P10 @ 1000000).

    Features:
      - Extensible AT command registration
      - Standard AT response format ("\r\nOK\r\n", "\r\nERROR\r\n", etc.)
      - Command handler dispatch with parameter parsing

    Usage:
      1. Define AT command handlers matching the user_at_handler_t signature.
      2. Build a command table (user_at_cmd_t array) terminated by an empty entry.
      3. Call user_at_init() with the table and count.
      4. AT commands received on UART1 are automatically parsed and dispatched.

    Design: Low coupling — uses only user_serial.h for transport,
            does not depend on or modify any SDK source files.
**************************************************************************************************/

#ifndef __USER_AT_H__
#define __USER_AT_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "types.h"

/*==========================================================================
 * Constants
 *==========================================================================*/

#define USER_AT_CMD_NAME_MAX        16    /* Max AT command name length */
#define USER_AT_PARAM_MAX           8     /* Max parameters per command */

/*==========================================================================
 * AT Command Handler Type
 *
 * Parameters:
 *   argc  - Number of parameters (0 = no parameters)
 *   argv  - Array of parameter strings (NULL-terminated)
 *
 * Returns:
 *   0 on success (framework sends "OK"), non-zero on error (framework sends "ERROR")
 *==========================================================================*/
typedef int (*user_at_handler_t)(uint8_t argc, uint8_t* argv[]);

/*==========================================================================
 * AT Command Table Entry
 *==========================================================================*/
typedef struct _user_at_cmd_t
{
    const char*          name;        /* Command name (e.g., "AT", "AT+RESET") */
    const char*          desc;        /* Description for help */
    user_at_handler_t    handler;     /* Command handler function */
} user_at_cmd_t;

/*==========================================================================
 * Public API
 *==========================================================================*/

/**
 * @brief Initialize the AT command framework.
 *        This also initializes the AT UART (UART1) hardware.
 *
 * @param cmd_table  Pointer to command table array.
 * @param cmd_count  Number of commands in the table.
 */
void user_at_init(const user_at_cmd_t* cmd_table, uint8_t cmd_count);

/**
 * @brief Send an AT response string over the AT UART.
 *        Automatically wraps with "\r\n" prefix and "\r\n" suffix.
 *
 * @param response  Response string (NULL for no body, just "\r\n")
 */
void user_at_response(const char* response);

/**
 * @brief Send an AT "OK" response: "\r\nOK\r\n"
 */
void user_at_response_ok(void);

/**
 * @brief Send an AT "ERROR" response: "\r\nERROR\r\n"
 */
void user_at_response_error(void);

/**
 * @brief Send raw data over the AT UART without "\r\n" wrapping.
 *        Use this when you need to assemble a custom response body
 *        (e.g., dynamic key-value pairs) that already includes the
 *        terminal formatting.
 *
 *        Prefer user_at_response() for simple strings — this is the
 *        escape hatch for complex payloads.
 *
 * @param data  Raw data to send (should include \r\n if needed).
 * @param len   Length of data in bytes.
 * @return PPlus_SUCCESS on success, PPlus_ERR_BUSY if TX buffer is full.
 */
int user_at_response_raw(uint8_t* data, uint16_t len);

/**
 * @brief Process raw bytes received from AT UART (call from RX handler).
 *
 * @param data  Received data buffer.
 * @param len   Length of received data.
 */
void user_at_process_rx(uint8_t* data, uint8_t len);

/*==========================================================================
 * Transparent (Passthrough) Mode
 *==========================================================================*/

/**
 * @brief Callback for raw AT UART bytes while in passthrough mode.
 *        The command layer uses this to detect the "+++" exit sequence.
 *
 * @param data  Received data buffer (valid only for the duration of the call).
 * @param len   Number of bytes received.
 */
typedef void (*user_at_passthrough_rx_t)(uint8_t* data, uint8_t len);

/**
 * @brief Enter passthrough mode.
 *        AT command parsing is suspended; every byte received on the AT UART
 *        is forwarded to @p rx_cb (e.g. for "+++" detection).
 *
 * @param rx_cb  Callback to receive raw UART bytes. NULL disables passthrough.
 */
void user_at_passthrough_enter(user_at_passthrough_rx_t rx_cb);

/**
 * @brief Exit passthrough mode and resume normal AT command parsing.
 */
void user_at_passthrough_exit(void);

#ifdef __cplusplus
}
#endif

#endif /* __USER_AT_H__ */
