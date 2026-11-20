/**************************************************************************************************
    @file     user_xmodem.h
    @brief    UART Xmodem firmware upgrade module (device side).

              Thin bridge between the AT command layer and the SDK's
              xmodem_service component:

                AT+UARTOTA\r\n     (host, AT UART @ 1000000)
                     -> user_xmodem_start_request()
                     -> event -> user_xmodem_processevent() [OSAL task ctx]
                     -> [pause radio, settle USER_XMODEM_RADIO_QUIET_MS] ->
                     -> xmodem_service_xmit(UART1, USER_XMODEM_DATA_BAUD,
                                            P9, P10, len, callback)
                     -> default cb writes the SLB exchange zone, stamps
                        "OTAF" and soft-resets (slboot applies the image).

              Data-phase baud is USER_XMODEM_DATA_BAUD (default 500000).
              500000 needs USER_XMODEM_PAUSE_RADIO=1 (radio quieted during
              the session, see multiRole_PauseRadio) or the shallow UART1 RX
              FIFO overruns and the xmodem library goes silent. 115200 is
              kept as a compile-time fallback without pausing the radio.

              The actual xmodem_service_xmit() call is deferred to the OSAL
              task context because it re-configures the UART (deinit/init),
              which must not run inside the UART RX ISR where AT commands
              are parsed.

              No SDK source files are modified.
**************************************************************************************************/

#ifndef __USER_XMODEM_H__
#define __USER_XMODEM_H__

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Event that carries a pending upgrade start request into task context */
#define USER_XMODEM_START_EVT        0x0001

/* Fired (after the radio-quiet settle) to actually launch xmodem_service_xmit */
#define USER_XMODEM_GO_EVT           0x0002

/* Fallback image-length cap used when AT+UARTOTA is issued without an
   explicit <len>: equal to the SLB exchange-zone size (172*1024). The SDK
   xmodem receiver only needs an upper bound — it stops counting when the
   actual host file ends. */
#define USER_XMODEM_MAX_IMAGE_SIZE   0x2B000

/**
 * @brief Register the Xmodem user task. Called from osalInitTasks().
 */
void user_xmodem_init(uint8_t task_id);

/**
 * @brief OSAL task event handler. Invokes xmodem_service_xmit() when a
 *        start request is pending. Must be in the OSAL tasksArr[].
 */
uint16_t user_xmodem_processevent(uint8_t task_id, uint16_t events);

/**
 * @brief Request an upgrade start. Safe to call from the AT command
 *        handler (UART ISR) — only stashes the length and posts an event.
 *
 * @param xmodem_len  Length of the upgrade image in bytes. This only needs
 *                    to be an upper bound (the host file size is fine, or
 *                    USER_XMODEM_MAX_IMAGE_SIZE when the command carries no
 *                    length): xmodem stops counting when the stream ends.
 */
void user_xmodem_start_request(uint32_t xmodem_len);

/**
 * @brief Parse an uppercase/lowercase hex string into a uint32_t.
 *        Stops at the first non-hex character.
 */
uint32_t user_xmodem_parse_hex(const char* s);

#ifdef __cplusplus
}
#endif

#endif /* __USER_XMODEM_H__ */
