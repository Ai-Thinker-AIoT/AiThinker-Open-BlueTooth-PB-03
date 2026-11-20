/**************************************************************************************************
    @file     user_xmodem.c
    @brief    UART Xmodem firmware upgrade module (device side).

    Upgrade transport: AT UART (UART1) P9(TX)/P10(RX).

    Flow with host ota.py:
      1. Host sends   AT+UARTOTA\r\n      (AT command, AT UART @ 1000000)
      2. handler      -> user_xmodem_start_request() posts USER_XMODEM_START_EVT
      3. user_xmodem_processevent() [OSAL task ctx]:
           USER_XMODEM_START_EVT -> multiRole_PauseRadio() (radio off),
                                     wait USER_XMODEM_RADIO_QUIET_MS via OSAL timer
           USER_XMODEM_GO_EVT    -> xmodem_service_xmit(UART1, USER_XMODEM_DATA_BAUD, ...)
      4. xmodem_service re-inits UART1 with its own RX hook, sends the 'C'
         CRC handshake, receives XMODEM-1K blocks and writes each to the SLB
         exchange zone via xmdm_data_callback_default
      5. On EOT it stamps "OTAF" at the zone base and soft-resets; the SLB
         bootloader (slboot) applies the new image on the next boot.

    Data-phase baud / radio policy:
      - USER_XMODEM_DATA_BAUD   default 500000. At 500000 the shallow UART1
        RX FIFO (16 B) overruns if the BLE radio (adv/scan/links) preempts
        the RX ISR, so USER_XMODEM_PAUSE_RADIO must be 1 (multiRole_PauseRadio
        keeps the RF quiet for the whole session).
      - 115200 is the legacy fallback and works even with the radio running.

    Failure/cancel: UART1 stays owned by xmodem and BLE stays paused, so the
    only clean exit is a soft reset (which also brings BLE/AT back up).

    Design: everything lives in user_define; no SDK source is modified.
**************************************************************************************************/

#include "user_xmodem.h"
/* NOTE: user_serial.h must precede xmodem_service.h — the latter's
   xmodem_service_xmit() prototype uses UART_INDEX_e / gpio_pin_e, which are
   only declared once uart.h / gpio.h have been pulled in. */
#include "user_serial.h"        /* UART1 pin/baud/index constants */
#include "xmodem_service.h"     /* xmodem_service_xmit / default cb */
#include "OSAL.h"               /* osal_set_event / osal_start_timerEx */
#include "error.h"              /* PPlus_SUCCESS / PPlus_ERR_* */
#include "clock.h"              /* hal_system_soft_reset */
#include "multi_role.h"         /* multiRole_PauseRadio */
#include <string.h>

/* ------------------------------------------------------------------
 * Upgrade data-phase baud + radio policy.
 *   500000 : fast path; requires USER_XMODEM_PAUSE_RADIO=1 so the BLE
 *            radio cannot preempt the shallow UART1 RX FIFO.
 *   115200 : legacy fallback (reference behavior), radio may stay on.
 * ------------------------------------------------------------------*/
#ifndef USER_XMODEM_DATA_BAUD
#define USER_XMODEM_DATA_BAUD         500000
#endif
#ifndef USER_XMODEM_PAUSE_RADIO
#define USER_XMODEM_PAUSE_RADIO       1      /* 1 = pause BLE radio on entry */
#endif
#ifndef USER_XMODEM_RADIO_QUIET_MS
#define USER_XMODEM_RADIO_QUIET_MS    150    /* settle while links tear down */
#endif

/*==========================================================================
 * Local State
 *==========================================================================*/

static uint8_t   m_user_xmodem_task_id;
static uint8_t   m_started;       /* 1 = an upgrade session is running       */
static uint32_t  m_pending_len;   /* upgrade image length bound, set by cmd   */

/*==========================================================================
 * Local — Data Callback (wraps the SDK default, resets on cancel/error)
 *==========================================================================*/

/* rsp codes match the enum in xmodem_service.c:
   xmdm_cb_write=0, xmdm_cb_rsp_finished=1, xmdm_cb_rsp_cancel=2,
   errors < 0 (xmdm_cb_err_retry/io/busy/bus). */
static bool user_xmodem_data_cb(int rsp_val, xmdm_cb_param_t* param)
{
    bool ret = xmdm_data_callback_default(rsp_val, param);

    /* rsp_finished(1) already soft-resets inside the default callback and
       never returns. On cancel(2) or any error(<0) the UART is owned by
       xmodem and the radio is paused — soft reset is the only clean exit
       and it restores BLE/AT. */
    if (rsp_val == 2 || rsp_val < 0)
    {
        hal_system_soft_reset();
    }

    return ret;
}

/*==========================================================================
 * Public API — OSAL Task
 *==========================================================================*/

void user_xmodem_init(uint8_t task_id)
{
    m_user_xmodem_task_id = task_id;
    m_started             = 0;
    m_pending_len         = 0;
}

uint16_t user_xmodem_processevent(uint8_t task_id, uint16_t events)
{
    (void)task_id;

    if (events & USER_XMODEM_START_EVT)
    {
        if (m_started == 0)
        {
            m_started = 1;

            #if (USER_XMODEM_PAUSE_RADIO)
            /* Radio off now; the async teardown events (+EVENT:... / HCI)
               drain during the settle window. Must run in task context —
               do NOT busy-wait here or the LL task never gets to finish
               tearing the links down. */
            multiRole_PauseRadio();
            osal_start_timerEx(m_user_xmodem_task_id,
                               USER_XMODEM_GO_EVT,
                               USER_XMODEM_RADIO_QUIET_MS);
            #else
            osal_set_event(m_user_xmodem_task_id, USER_XMODEM_GO_EVT);
            #endif
        }

        return (events ^ USER_XMODEM_START_EVT);
    }

    if (events & USER_XMODEM_GO_EVT)
    {
        /* Deferred to task context: re-configures UART1 (deinit/init) and
           begins the XMODEM-CRC handshake ('C'). */
        int ret = xmodem_service_xmit(USER_AT_UART_INDEX,
                                      (int)USER_XMODEM_DATA_BAUD,
                                      USER_AT_UART_TX_PIN,
                                      USER_AT_UART_RX_PIN,
                                      m_pending_len,
                                      user_xmodem_data_cb);

        /* Only an immediate refusal (e.g. library already busy) should
           allow a retry; later protocol failures soft-reset in the cb. */
        if (ret != PPlus_SUCCESS)
        {
            m_started = 0;
        }

        return (events ^ USER_XMODEM_GO_EVT);
    }

    return 0;
}

/*==========================================================================
 * Public API — Request / Helpers
 *==========================================================================*/

void user_xmodem_start_request(uint32_t xmodem_len)
{
    if (m_started)
    {
        return;         /* an upgrade is already in progress */
    }

    m_pending_len = xmodem_len;
    osal_set_event(m_user_xmodem_task_id, USER_XMODEM_START_EVT);
}

uint32_t user_xmodem_parse_hex(const char* s)
{
    uint32_t value = 0;
    char     c;

    if (s == NULL)
    {
        return 0;
    }

    while (*s)
    {
        c = *s++;

        if (c >= '0' && c <= '9')
        {
            value = (value << 4) | (uint32_t)(c - '0');
        }
        else if (c >= 'a' && c <= 'f')
        {
            value = (value << 4) | (uint32_t)(c - 'a' + 10);
        }
        else if (c >= 'A' && c <= 'F')
        {
            value = (value << 4) | (uint32_t)(c - 'A' + 10);
        }
        else
        {
            break;      /* stop at first non-hex character */
        }
    }

    return value;
}
