/**************************************************************************************************
    @file     user_at_cmd.c
    @brief    AT command implementations — all custom AT commands live here.

    How to add a new AT command:
    ─────────────────────────────
    1. Write a handler function:

        static int my_cmd_handler(uint8_t argc, uint8_t* argv[])
        {
            // argv[0] = first parameter, argv[1] = second parameter...
            // argc = parameter count

            user_at_response("+MYCMD:<result>");   // send intermediate response
            return 0;   // 0 → framework sends \r\nOK\r\n
                        // non-zero → framework sends \r\nERROR\r\n
        }

    2. Add an entry to g_user_at_cmd_table[]:

        {"+MYCMD", "Description of my command", my_cmd_handler},

    3. Rebuild.

    Notes:
      - Command names are case-insensitive (AT+mycmd = AT+MYCMD = at+MyCmd).
      - Use user_at_response() for multi-line or intermediate responses.
      - Use user_at_uart_send_string() directly for raw binary data responses.
      - The framework automatically appends \r\nOK\r\n or \r\nERROR\r\n.
      - Return 0 from handler = success, non-zero = error.

    Architecture:
      - Framework (user_at.c) knows nothing about these commands.
      - Add/remove/modify commands here without touching the framework.
**************************************************************************************************/

#include "user_at_cmd.h"
#include <string.h>
#include "error.h"
#include "app_event.h"
#include "uart_service.h"
#include "uart_bridge.h"
#include "timer.h"          /* hal_timer (TIM5) — +++ post-guard countdown */
#include "clock.h"          /* hal_system_soft_reset, WaitMs (AT+RST) */
#include "user_uart_dma.h"  /* TX DMA engine for transparent mode */
#include "hci.h"            /* HCI_LE_SetPhyMode / HCI_LE_SetDataLengthCmd */
#include "ll.h"             /* LE_1M_PHY / LE_2M_PHY / LE_CODED_PHY */
#include "user_ble_phy.h"   /* Coded PHY enable flag + phyOptions */
#include "peripheral.h"     /* GAPRole_Get/SetParameter */

/*==========================================================================
 * Internal Helpers
 *==========================================================================*/

/**
 * @brief Convert a nibble (0-15) to its uppercase hex ASCII character.
 */
static char nibble_to_hex(uint8_t nibble)
{
    nibble &= 0x0F;
    return (char)(nibble < 10 ? '0' + nibble : 'A' + (nibble - 10));
}

/**
 * @brief Convert a uint16_t to a 4-digit uppercase hex string.
 *        Writes exactly 4 characters to dst (no null terminator).
 */
static void u16_to_hex4(char* dst, uint16_t val)
{
    dst[0] = nibble_to_hex((uint8_t)((val >> 12) & 0x0F));
    dst[1] = nibble_to_hex((uint8_t)((val >>  8) & 0x0F));
    dst[2] = nibble_to_hex((uint8_t)((val >>  4) & 0x0F));
    dst[3] = nibble_to_hex((uint8_t)( val        & 0x0F));
}

/**
 * @brief Convert a single byte to a 2-digit uppercase hex string.
 *        Writes exactly 2 characters to dst (no null terminator).
 */
static void u8_to_hex2(char* dst, uint8_t val)
{
    dst[0] = nibble_to_hex((uint8_t)((val >> 4) & 0x0F));
    dst[1] = nibble_to_hex((uint8_t)( val       & 0x0F));
}

/**
 * @brief Convert a uint32_t to its decimal string.
 *        Writes the digits (no leading zeros, no null terminator).
 *        Returns the number of characters written.
 */
static uint16_t u32_to_dec(char* dst, uint32_t val)
{
    char tmp[10];
    uint8_t n = 0;
    uint16_t pos = 0;

    if (val == 0)
    {
        tmp[n++] = '0';
    }
    else
    {
        while (val > 0)
        {
            tmp[n++] = (char)('0' + (val % 10));
            val /= 10;
        }
    }

    while (n > 0)
    {
        dst[pos++] = tmp[--n];
    }

    return pos;
}

/**
 * @brief Convert a uint16_t to its decimal string.
 *        Writes the digits (no leading zeros, no null terminator).
 *        Returns the number of characters written.
 */
static uint16_t u16_to_dec(char* dst, uint16_t val)
{
    char tmp[5];
    uint8_t n = 0;
    uint16_t pos = 0;

    if (val == 0)
    {
        tmp[n++] = '0';
    }
    else
    {
        while (val > 0)
        {
            tmp[n++] = (char)('0' + (val % 10));
            val /= 10;
        }
    }

    while (n > 0)
    {
        dst[pos++] = tmp[--n];
    }

    return pos;
}

/*==========================================================================
 * Transparent Transmission Mode
 *==========================================================================*/

#define RAW_GUARD_MS            1000    /* +++ guard time (1 s quiet) */

/* Downlink diagnostics (transparent mode): where did the bytes go?
   RX   = bytes delivered by the BLE stack to the GATT write callback
   UART = bytes accepted by the AT UART TX ring (guaranteed to be sent)
   DROP = bytes rejected because the UART ring was full
   If RX < what the phone sent, loss happens upstream (ATT/host buffers);
   if DROP > 0, the UART cannot drain the BLE stream fast enough. */
static uint32_t m_stat_rx_bytes;             /* BLE -> app payload bytes    */
static uint32_t m_stat_uart_bytes;           /* accepted by UART ring       */
static uint32_t m_stat_drop_bytes;           /* rejected (ring full)        */
static uint32_t m_stat_drop_cnt;             /* rejected write events       */
static uint32_t m_stat_drop_first_rx;        /* RX total when the 1st drop hit */

static bool    m_transparent      = false;   /* true = passthrough active */
static uint8_t m_raw_plus_cnt     = 0;       /* consecutive '+' in current run */
static uint32_t m_raw_quiet_ms    = 0;       /* ms of last non-'+' activity */
static uint32_t m_raw_first_plus_ms = 0;     /* ms of first '+' in current run */
static uint8_t  m_raw_confirm     = FALSE;   /* TRUE = post-guard wait active */

static void transparent_rx(uint8_t* data, uint8_t len);
static void transparent_exit(bool echo_ok);
static void transparent_guard_timer(uint8_t evt);

/**
 * @brief Enter transparent transmission mode.
 *        Suspends AT command parsing (framework passthrough) and switches
 *        the BLE UART data path from hex +DATA to raw output.
 */
static void transparent_enter(void)
{
    m_transparent     = true;
    m_raw_plus_cnt    = 0;
    m_raw_confirm     = FALSE;
    m_raw_quiet_ms    = 0;
    user_at_passthrough_enter(transparent_rx);

    /* Hand the AT UART TX path over to DMA.  The SDK engine may still be
       draining the command echo, so the handover completes from the
       TX_COMPLETED event; anything sent meanwhile is queued in the DMA
       ring and goes out after it, preserving the byte order. */
    user_uart_dma_enable(true);
}

/**
 * @brief Exit transparent transmission mode and resume AT parsing.
 *
 * @param echo_ok  TRUE  = user-initiated exit via "+++", respond "\r\nOK\r\n";
 *                 FALSE = exit due to link drop (caller reports +EVENT).
 *
 *        Safe to call when not in transparent mode (no-op).
 */
static void transparent_exit(bool echo_ok)
{
    if (m_transparent == false)
    {
        return;
    }

    m_transparent  = false;
    m_raw_plus_cnt = 0;
    m_raw_confirm  = FALSE;

    /* Cancel any pending post-guard countdown */
    hal_timer_stop(AP_TIMER_ID_5);

    user_at_passthrough_exit();

    if (echo_ok)
    {
        /* Raw send avoids m_resp_buf, so it is safe from the timer ISR.
           Queued before the handover request below so it still leaves
           through the DMA ring, after any pending downlink data. */
        (void)user_at_response_raw((uint8_t*)"\r\nOK\r\n", 6);
    }

    /* Request the interrupt engine again.  The switch only happens once the
       DMA ring is empty and the UART has completely drained; until then
       sends keep using the DMA path. */
    user_uart_dma_enable(false);
}

/**
 * @brief TIM5 ISR callback — fires RAW_GUARD_MS after "+++" with no serial
 *        data on the line, confirming the exit request.
 */
static void transparent_guard_timer(uint8_t evt)
{
    if (evt != HAL_EVT_TIMER_5)
    {
        return;
    }

    if (m_raw_confirm)
    {
        transparent_exit(TRUE);         /* \r\nOK\r\n */
    }
}

/**
 * @brief Passthrough RX hook — receives every byte from the AT UART while
 *        transparent mode is active.
 *
 *        Implements the standard "+++" exit with 1 s guard time:
 *          - Pre-guard:  the "+++" must follow RAW_GUARD_MS of silence
 *                        (measured via osal_GetSystemClock timestamps).
 *          - Post-guard: after "+++", no byte may arrive for RAW_GUARD_MS
 *                        (TIM5 countdown); any byte cancels the exit.
 *
 *        All other bytes are forwarded to the peer through the UART->BLE
 *        bridge (uart_bridge.c), making the transparent link bidirectional.
 *        The "+++" bytes themselves may already have been forwarded — the
 *        same trade-off every transparent bridge makes.
 *
 *        Runs in the application task (user_at.c moves RX parsing out of the
 *        UART ISR), so the bridge push is safe either way.
 */
static void transparent_rx(uint8_t* data, uint8_t len)
{
    uint8_t i;
    uint32_t now_ms = osal_GetSystemClock();

    /* UART -> BLE direction */
    uart_bridge_feed(data, len);

    for (i = 0; i < len; i++)
    {
        uint8_t ch = data[i];

        /* Any byte during the post-guard window cancels the pending exit */
        if (m_raw_confirm)
        {
            m_raw_confirm = FALSE;
            hal_timer_stop(AP_TIMER_ID_5);
            m_raw_plus_cnt = 0;
            /* fall through: process this byte as normal activity */
        }

        if (ch == '+')
        {
            if (m_raw_plus_cnt == 0)
            {
                m_raw_first_plus_ms = now_ms;   /* first '+' of this run */
            }

            m_raw_plus_cnt++;

            if (m_raw_plus_cnt >= 3)
            {
                m_raw_plus_cnt = 0;

                /* Pre-guard: the + run must start after RAW_GUARD_MS silence */
                if ((m_raw_first_plus_ms - m_raw_quiet_ms) >= RAW_GUARD_MS)
                {
                    /* "+++" recognized → start post-guard countdown */
                    m_raw_confirm = TRUE;
                    hal_timer_set(AP_TIMER_ID_5, (uint32_t)RAW_GUARD_MS * 1000);
                }
                else
                {
                    m_raw_quiet_ms = now_ms;    /* restart the quiet window */
                }
            }
            /* do NOT advance m_raw_quiet_ms during a '+' run */
        }
        else
        {
            m_raw_plus_cnt = 0;
            m_raw_quiet_ms = now_ms;
        }
    }
}

/*==========================================================================
 * BLE Event → AT Unsolicited Response
 *==========================================================================*/

/**
 * @brief Write the common connection-info fields to the response buffer:
 *        XXXX,R,PP   (connHandle hex4, role digit, perIdx digit)
 *
 *        Note: does NOT include a trailing comma — caller adds one if
 *        more fields follow, or null-terminates directly.
 *
 *        Returns the new buffer position. Does NOT null-terminate.
 */
static uint16_t write_ble_conn_info(char* buf, uint16_t pos,
                                     uint16_t connHandle,
                                     uint8_t  role,
                                     uint8_t  perIdx)
{
    u16_to_hex4(&buf[pos], connHandle);  pos += 4;
    buf[pos++] = ',';
    buf[pos++] = (char)('0' + role);
    buf[pos++] = ',';
    buf[pos++] = (char)('0' + perIdx);
    return pos;
}

/**
 * @brief Handle BLE events from the application event layer.
 *        Formats and sends unsolicited +EVENT: reports over the AT UART.
 *
 *        This is NOT a command handler — it is registered as an
 *        app_evt_handler_t callback and called by app_event_notify()
 *        from the BLE callback context (OSAL task context).
 */
static void user_at_ble_event_handler(app_evt_type_t type, const void* data)
{
    char buf[96];
    uint16_t pos = 0;

    switch (type)
    {
    case APP_EVT_BLE_CONNECTED:
        {
            const ble_conn_evt_t* evt = (const ble_conn_evt_t*)data;

            /*
             * Format: +EVENT:BLE_CONNECTED,XXXX,R,PP
             *         |                      |______|
             *         |-- prefix              common
             */
            {
                uint16_t n = sizeof("+EVENT:BLE_CONNECTED,") - 1;
                memcpy(&buf[pos], "+EVENT:BLE_CONNECTED,", n);
                pos += n;
            }
            pos = write_ble_conn_info(buf, pos, evt->connHandle, evt->role, evt->perIdx);
            buf[pos] = '\0';
        }
        break;

    case APP_EVT_BLE_DISCONNECTED:
        {
            const ble_disconn_evt_t* evt = (const ble_disconn_evt_t*)data;

            /* Link dropped → leave transparent mode if active */
            transparent_exit(FALSE);

            /*
             * Format: +EVENT:BLE_DISCONNECTED,XXXX,R,PP,RR
             *         |                         |______|  |-- reason (hex)
             *         |-- prefix                 common
             */
            {
                uint16_t n = sizeof("+EVENT:BLE_DISCONNECTED,") - 1;
                memcpy(&buf[pos], "+EVENT:BLE_DISCONNECTED,", n);
                pos += n;
            }
            pos = write_ble_conn_info(buf, pos, evt->connHandle, evt->role, evt->perIdx);
            buf[pos++] = ',';
            u8_to_hex2(&buf[pos], evt->reason);
            pos += 2;
            buf[pos] = '\0';
        }
        break;

    default:
        /* Unknown event — ignore silently */
        return;
    }

    /*
     * Send via the AT framework's response API.
     * user_at_response() wraps with \r\n...\r\n automatically,
     * producing: \r\n+EVENT:BLE_CONNECTED,...\r\n on the wire.
     */
    user_at_response(buf);
}

/*==========================================================================
 * Public API — Event Init
 *==========================================================================*/

/**
 * @brief Register the AT module's BLE event handler with the application
 *        event layer. Called once at boot.
 *
 *        After registration, BLE connection/disconnection events from
 *        simpleBLEPeripheral.c are automatically forwarded to the AT UART as
 *        unsolicited +EVENT:... responses.
 */
void user_at_event_init(void)
{
    app_event_register(user_at_ble_event_handler);
}

/*==========================================================================
 * BLE UART Data Handler (Service 5 — Char 1 RX)
 *==========================================================================*/

/* Payload bytes converted per hex chunk (hex output = 2× this). Kept small so
 * the GATT-write callback context only uses a bounded stack amount even when
 * the ATT MTU is negotiated up to 247 (payload up to 244 bytes). */
#define USER_AT_DATA_HEX_CHUNK      32

/**
 * @brief Handle data received from the BLE UART service (Service 5, Char 1).
 *        Registered with UartService_RegisterRxCB().
 *
 *        This callback is invoked when the peer writes to the RX
 *        characteristic.  It is the BLE equivalent of receiving data
 *        on the AT UART (UART1).
 *
 *        Behavior: reports the received payload as an unsolicited event
 *        on the AT UART:
 *
 *            \r\n+DATA,XXXX,<len>,AABBCC...\r\n
 *            |        |    |      |______|
 *            |        |    |         hex string of payload (2 chars/byte)
 *            |        |    |-- payload length in bytes
 *            |        |-- connection handle (4-digit hex)
 *            |-- prefix
 *
 *        The <len> field reports the payload byte count as delivered by
 *        the BLE stack, so the host can verify the received length against
 *        the hex string.
 *
 *        The ATT MTU can be negotiated up to 247 → payload up to 244 bytes →
 *        a ~500-byte frame, which presses against the AT UART's 512-byte TX
 *        buffer.  The frame is therefore streamed in USER_AT_DATA_HEX_CHUNK
 *        sized pieces instead of being assembled in one large stack buffer:
 *          - stack usage stays bounded and small;
 *          - each piece's send result is checked — if the AT TX buffer is
 *            congested the remaining frame is dropped rather than emitted
 *            as a corrupted partial frame.
 *
 * @param connHandle  Connection the data came from.
 * @param data        Received data buffer (temporary — copy if needed).
 * @param len         Length of received data.
 */
static void user_at_ble_uart_rx_handler(uint16 connHandle, uint8_t* data, uint16_t len)
{
    char hdr[24];                       /* \r\n +DATA,XXXX,<len>, */
    char chunk[USER_AT_DATA_HEX_CHUNK * 2];
    uint16_t idx = 0;
    uint16_t pos = 0;

    /* Guard against empty/null payloads */
    if (data == NULL || len == 0)
    {
        return;
    }

    /* Transparent mode: print APP data as raw bytes, no framing */
    if (m_transparent)
    {
        m_stat_rx_bytes += len;

        if (user_at_response_raw(data, len) != PPlus_SUCCESS)
        {
            /* Rejected by the UART TX path (ring full or handover busy). */
            if (m_stat_drop_cnt == 0)
            {
                m_stat_drop_first_rx = m_stat_rx_bytes;
            }

            m_stat_drop_bytes += len;
            m_stat_drop_cnt++;
        }
        else
        {
            m_stat_uart_bytes += len;
        }

        return;
    }

    /* Frame header — leading CRLF + prefix + handle + len + comma, one send */
    hdr[pos++] = '\r';
    hdr[pos++] = '\n';
    memcpy(&hdr[pos], "+DATA,", 6);  pos += 6;
    u16_to_hex4(&hdr[pos], connHandle);  pos += 4;
    hdr[pos++] = ',';
    pos += u16_to_dec(&hdr[pos], len);      /* payload byte count */
    hdr[pos++] = ',';

    if (user_at_response_raw((uint8_t*)hdr, pos) != PPlus_SUCCESS)
    {
        return;                         /* TX busy — drop whole event */
    }

    /* Payload hex, streamed chunk by chunk */
    while (idx < len)
    {
        uint16_t n = len - idx;
        uint16_t c;
        pos = 0;

        if (n > USER_AT_DATA_HEX_CHUNK)
        {
            n = USER_AT_DATA_HEX_CHUNK;
        }

        for (c = 0; c < n; c++)
        {
            chunk[pos++] = nibble_to_hex((uint8_t)(data[idx + c] >> 4));
            chunk[pos++] = nibble_to_hex((uint8_t)(data[idx + c] & 0x0F));
        }

        if (user_at_response_raw((uint8_t*)chunk, pos) != PPlus_SUCCESS)
        {
            return;                     /* TX congested — abort, drop tail */
        }

        idx += n;
    }

    /* Trailing CRLF terminates the frame */
    user_at_response_raw((uint8_t*)"\r\n", 2);
}

/**
 * @brief Register the AT module as a consumer of BLE UART service data.
 *        Call once at boot, after UartService_AddService() has run
 *        (i.e. after OSAL starts and multiRoleApp_Init completes).
 *
 *        This is separate from user_at_event_init() because the UART
 *        service GATT attributes must be registered before the RX
 *        callback is set.
 */
void user_at_ble_uart_init(void)
{
    /* Boot-time init of the guard timer (TIM5).  Done here (main context)
       because transparent_rx runs in the UART ISR, where OSAL/pwrmgr
       calls are unsafe. */
    hal_timer_init(transparent_guard_timer);

    UartService_RegisterRxCB(user_at_ble_uart_rx_handler);
}

/*==========================================================================
 * Example / Built-in Command Handlers
 *==========================================================================*/

/**
 * AT+HELP — List all available commands.
 */
static int cmd_help_handler(uint8_t argc, uint8_t* argv[])
{
    uint8_t i;

    (void)argc;
    (void)argv;

    for (i = 0; i < g_user_at_cmd_count; i++)
    {
        if (g_user_at_cmd_table[i].name == NULL)
            break;

        user_at_response(g_user_at_cmd_table[i].desc);
    }

    return 0;
}

/**
 * AT+VERSION — Report firmware version.
 */
static int cmd_version_handler(uint8_t argc, uint8_t* argv[])
{
    (void)argc;
    (void)argv;

    user_at_response("+VERSION:PB-03-SDK-V3.1.5,AT-v1.0");

    return 0;
}

/**
 * AT+ECHO=<on|off> — Enable or disable character echo.
 */
static int cmd_echo_handler(uint8_t argc, uint8_t* argv[])
{
    /* TODO: implement echo on/off toggle.
       Example: store a global flag and check it in user_at_process_rx(). */

    if (argc == 0)
    {
        user_at_response("+ECHO:on");
        return 0;
    }

    (void)argv;
    user_at_response("+ECHO:ok");
    return 0;
}

/**
 * AT+SET=<key>,<value> — Set a key-value pair (two-parameter example).
 *     Demonstrates: argc validation, parameter access, value formatting.
 *     Usage:
 *       AT+SET              → reports current values
 *       AT+SET=name,abc     → sets key="name" to value="abc"
 *       AT+SET=baud,500000  → sets key="baud" to value="500000"
 */
static int cmd_set_handler(uint8_t argc, uint8_t* argv[])
{
    /* No parameters → query current values */
    if (argc == 0)
    {
        user_at_response("+SET:name=default,baud=500000");
        return 0;
    }

    /* Expect exactly 2 parameters */
    if (argc != 2)
    {
        user_at_response("+SET:usage: AT+SET=<key>,<value>");
        return 1;   /* non-zero → framework sends ERROR */
    }

    /* Validate: reject empty key or value */
    if (argv[0] == NULL || argv[0][0] == '\0' ||
        argv[1] == NULL || argv[1][0] == '\0')
    {
        user_at_response("+SET:key or value is empty");
        return 1;
    }

    /*
     * Build composite response: user_at_response() wraps with \r\n.
     */
    {
        char buf[64];
        uint16_t pos = 0;

        memcpy(&buf[pos], "+SET:", 5);  pos += 5;

        {
            uint16_t klen = strlen((const char*)argv[0]);
            memcpy(&buf[pos], argv[0], klen);  pos += klen;
        }

        buf[pos++] = '=';

        {
            uint16_t vlen = strlen((const char*)argv[1]);
            memcpy(&buf[pos], argv[1], vlen);  pos += vlen;
        }

        buf[pos] = '\0';
        user_at_response(buf);
    }

    return 0;
}

/**
 * AT+RAW — Enter bidirectional transparent transmission mode.
 *     After entering, AT commands are disabled and APP downlink data is
 *     printed raw.  Exit by sending "+++" on the AT UART (with 1 s guard
 *     time, replies \r\nOK\r\n) or on BLE disconnect.
 *     The framework sends \r\nOK\r\n on entry.
 */
static int cmd_raw_handler(uint8_t argc, uint8_t* argv[])
{
    (void)argc;
    (void)argv;

    transparent_enter();
    return 0;   /* 0 → framework sends \r\nOK\r\n */
}

/**
 * AT+STAT — Transparent-mode byte counters.
 *     AT+STAT      -> +STAT:RX=..,UART=..,DROP=..,DCNT=..,DRX=..,RFULL=..,
 *                           UL=..,ULDROP=..,RETRY=..,RINGDROP=..,ATDROP=..,CONN=x
 *     AT+STAT=0    -> reset all counters
 *
 *     Downlink (BLE -> UART):
 *       RX    = bytes delivered by the GATT write callback
 *       UART  = bytes accepted by the UART TX path
 *       DROP  = bytes rejected (UART TX ring full)
 *       RFULL = DMA ring full rejections
 *     Uplink (UART -> BLE):
 *       UL    = bytes notified to the peer
 *       ULDROP= bytes discarded (no link / CCCD disabled / error)
 *       RETRY = blePending backpressure retries
 *       RINGDROP = UART RX ring overflow
 *     ATDROP = AT parser ring overflow
 *
 *     Exit transparent mode (+++) before querying.
 */
static int cmd_stat_handler(uint8_t argc, uint8_t* argv[])
{
    char buf[256];
    uint16_t pos = 0;

    if (argc >= 1 && argv[0] != NULL && argv[0][0] == '0')
    {
        m_stat_rx_bytes        = 0;
        m_stat_uart_bytes      = 0;
        m_stat_drop_bytes      = 0;
        m_stat_drop_cnt        = 0;
        m_stat_drop_first_rx   = 0;
        uart_bridge_reset_stats();
        user_at_reset_rx_drop_count();
        user_at_response("+STAT:RESET");
        return 0;
    }

    memcpy(&buf[pos], "+STAT:RX=", sizeof("+STAT:RX=") - 1);
    pos += sizeof("+STAT:RX=") - 1;
    pos += u32_to_dec(&buf[pos], m_stat_rx_bytes);

    memcpy(&buf[pos], ",UART=", sizeof(",UART=") - 1);
    pos += sizeof(",UART=") - 1;
    pos += u32_to_dec(&buf[pos], m_stat_uart_bytes);

    memcpy(&buf[pos], ",DROP=", sizeof(",DROP=") - 1);
    pos += sizeof(",DROP=") - 1;
    pos += u32_to_dec(&buf[pos], m_stat_drop_bytes);

    memcpy(&buf[pos], ",DCNT=", sizeof(",DCNT=") - 1);
    pos += sizeof(",DCNT=") - 1;
    pos += u32_to_dec(&buf[pos], m_stat_drop_cnt);

    memcpy(&buf[pos], ",DRX=", sizeof(",DRX=") - 1);
    pos += sizeof(",DRX=") - 1;
    pos += u32_to_dec(&buf[pos], m_stat_drop_first_rx);

    memcpy(&buf[pos], ",RFULL=", sizeof(",RFULL=") - 1);
    pos += sizeof(",RFULL=") - 1;
    pos += u32_to_dec(&buf[pos], user_uart_dma_ring_full_count());

    /* UART -> BLE direction (uart_bridge.c) */
    memcpy(&buf[pos], ",UL=", sizeof(",UL=") - 1);
    pos += sizeof(",UL=") - 1;
    pos += u32_to_dec(&buf[pos], uart_bridge_ul_bytes());

    memcpy(&buf[pos], ",ULDROP=", sizeof(",ULDROP=") - 1);
    pos += sizeof(",ULDROP=") - 1;
    pos += u32_to_dec(&buf[pos], uart_bridge_ul_drops());

    memcpy(&buf[pos], ",RETRY=", sizeof(",RETRY=") - 1);
    pos += sizeof(",RETRY=") - 1;
    pos += u32_to_dec(&buf[pos], uart_bridge_retries());

    memcpy(&buf[pos], ",RINGDROP=", sizeof(",RINGDROP=") - 1);
    pos += sizeof(",RINGDROP=") - 1;
    pos += u32_to_dec(&buf[pos], uart_bridge_ring_drops());

    memcpy(&buf[pos], ",ATDROP=", sizeof(",ATDROP=") - 1);
    pos += sizeof(",ATDROP=") - 1;
    pos += u32_to_dec(&buf[pos], user_at_rx_drop_count());

    memcpy(&buf[pos], ",CONN=", sizeof(",CONN=") - 1);
    pos += sizeof(",CONN=") - 1;
    buf[pos++] = uart_bridge_is_connected() ? '1' : '0';

    buf[pos] = '\0';
    user_at_response(buf);

    return 0;
}

/**
 * AT+RST — Software reset.
 *     Replies "+RST:OK" then resets the chip. The short delay lets the UART
 *     TX flush the response before the reset takes effect.
 */
static int cmd_reset_handler(uint8_t argc, uint8_t* argv[])
{
    (void)argc;
    (void)argv;

    user_at_response("+RST:OK");

    /* Give the UART a moment to flush the response before resetting */
    WaitMs(20);
    hal_system_soft_reset();

    return 0;   /* never reached */
}

/*==========================================================================
 * Link-tuning commands (serial side equivalent of the 0xFFF7 control chars)
 *==========================================================================*/

#define AT_INVALID_CONN     0xFFFF

/** Decimal parse; stops at the first non-digit. */
static uint32_t parse_u32(const uint8_t* s)
{
    uint32_t v = 0;

    if (s == NULL)
    {
        return 0;
    }

    while (*s >= '0' && *s <= '9')
    {
        v = (v * 10u) + (uint32_t)(*s - '0');
        s++;
    }

    return v;
}

/** Read the active connection handle; returns FALSE when not connected. */
static bool at_get_conn(uint16_t* conn)
{
    *conn = AT_INVALID_CONN;

    if (GAPRole_GetParameter(GAPROLE_CONNHANDLE, conn) != SUCCESS)
    {
        return FALSE;
    }

    return (*conn != AT_INVALID_CONN);
}

/**
 * AT+PHY         — Report the PHY actually in use on the active link.
 * AT+PHY=1|2|4|5 — Request a PHY:
 *     1 = LE 1M, 2 = LE 2M,
 *     4 = LE Coded S=8 (125 kbps), 5 = LE Coded S=2 (500 kbps).
 *     The peer's decision arrives later; the controller keeps the current
 *     PHY if the central rejects the request.  Coded PHY additionally
 *     requires USER_BLE_PHY_ENABLE_CODED in user_ble_phy.h.
 *
 *     The query reads the controller's connection state, so it shows the
 *     real PHY rather than the last request.  FMT is the controller RF packet
 *     format: 1=1M, 2=2M, 3=500K, 4=125K (PKT_FMT_* in rf_phy_driver.h).
 */
static int cmd_phy_handler(uint8_t argc, uint8_t* argv[])
{
    uint16_t conn;
    uint8_t  phy;
    uint16_t options = 0x0000;

    if (argc < 1 || argv[0] == NULL || argv[0][0] == '\0')
    {
        uint8_t  tx, rx, fmt;
        char     buf[48];
        uint16_t pos = 0;

        if (!user_ble_phy_get_current(&tx, &rx, &fmt))
        {
            user_at_response("+PHY:CUR:none");
            return 0;       /* a query with no link is not a command error */
        }

        memcpy(&buf[pos], "+PHY:CUR:", sizeof("+PHY:CUR:") - 1);
        pos += sizeof("+PHY:CUR:") - 1;

        if (tx != rx)
        {
            memcpy(&buf[pos], "MIXED", 5);
            pos += 5;
        }
        else if (tx == LE_2M_PHY)
        {
            memcpy(&buf[pos], "2M", 2);
            pos += 2;
        }
        else if (tx == LE_1M_PHY)
        {
            memcpy(&buf[pos], "1M", 2);
            pos += 2;
        }
        else if (tx == LE_CODED_PHY)
        {
            memcpy(&buf[pos], "CODED", 5);
            pos += 5;
        }
        else
        {
            buf[pos++] = '?';
        }

        memcpy(&buf[pos], ",TX=", sizeof(",TX=") - 1);
        pos += sizeof(",TX=") - 1;
        pos += u32_to_dec(&buf[pos], tx);

        memcpy(&buf[pos], ",RX=", sizeof(",RX=") - 1);
        pos += sizeof(",RX=") - 1;
        pos += u32_to_dec(&buf[pos], rx);

        memcpy(&buf[pos], ",FMT=", sizeof(",FMT=") - 1);
        pos += sizeof(",FMT=") - 1;
        pos += u32_to_dec(&buf[pos], fmt);

        buf[pos] = '\0';
        user_at_response(buf);
        return 0;
    }

    if (!at_get_conn(&conn))
    {
        user_at_response("+PHY:ERR:no link");
        return 1;
    }

    if (argv[0][0] == '2')
    {
        phy = LE_2M_PHY;
    }
    else if (argv[0][0] == '1')
    {
        phy = LE_1M_PHY;
    }
#if (USER_BLE_PHY_ENABLE_CODED)
    else if (argv[0][0] == '4')
    {
        phy     = LE_CODED_PHY;
        options = USER_BLE_PHY_CODED_S8_OPTION;     /* 125 kbps */
    }
    else if (argv[0][0] == '5')
    {
        phy     = LE_CODED_PHY;
        options = USER_BLE_PHY_CODED_S2_OPTION;     /* 500 kbps */
    }
#endif
    else
    {
        user_at_response("+PHY:ERR:use 1|2|4|5");
        return 1;
    }

    if (HCI_LE_SetPhyMode(conn, 0x00, phy, phy, options) != SUCCESS)
    {
        user_at_response("+PHY:ERR:busy");
        return 1;
    }

    if (phy == LE_2M_PHY)
        user_at_response("+PHY:2M");
    else if (phy == LE_1M_PHY)
        user_at_response("+PHY:1M");
    else if (options == USER_BLE_PHY_CODED_S8_OPTION)
        user_at_response("+PHY:CODED-S8");
    else
        user_at_response("+PHY:CODED-S2");

    return 0;
}

/**
 * AT+DLEN=<27..251> — Request data length (DLE) on the active link.
 *     MaxTxTime is derived from the PHY actually in use (user_ble_phy_tx_time):
 *     1M   -> 2120 us for 251,
 *     2M   -> 1060 us, Coded S=2 -> 4240 us, Coded S=8 -> 16960 us.
 *     Send it again after switching to Coded PHY so the larger time budget
 *     is renegotiated; the controller may reject a time above its supported
 *     maximum (2120 us in this SDK), which shows up as +DLEN:ERR:busy.
 */
static int cmd_dlen_handler(uint8_t argc, uint8_t* argv[])
{
    uint16_t conn;
    uint16_t len;
    uint16_t tx_time;
    char     buf[64];
    uint16_t pos = 0;

    if (argc < 1 || argv[0] == NULL)
    {
        user_at_response("+DLEN:usage AT+DLEN=251");
        return 1;
    }

    if (!at_get_conn(&conn))
    {
        user_at_response("+DLEN:ERR:no link");
        return 1;
    }

    len = (uint16_t)parse_u32(argv[0]);

    if (len < 27)
    {
        len = 27;
    }
    else if (len > 251)
    {
        len = 251;
    }

    /* PHY-aware MaxTxTime: using the 1M value on a Coded link would cap the
       payload, and using a Coded value on 2M wastes the time budget. */
    tx_time = user_ble_phy_tx_time(len);

    if (HCI_LE_SetDataLengthCmd(conn, len, tx_time) != SUCCESS)
    {
        user_at_response("+DLEN:ERR:busy");
        return 1;
    }

    {
        memcpy(&buf[pos], "+DLEN:REQ,LEN=", sizeof("+DLEN:REQ,LEN=") - 1);
        pos += sizeof("+DLEN:REQ,LEN=") - 1;
        pos += u32_to_dec(&buf[pos], len);

        memcpy(&buf[pos], ",TIME=", sizeof(",TIME=") - 1);
        pos += sizeof(",TIME=") - 1;
        pos += u32_to_dec(&buf[pos], tx_time);

        buf[pos] = '\0';
        user_at_response(buf);
    }

    return 0;
}

/**
 * AT+CONNINT=<units> — Request a connection interval in 1.25 ms units.
 *     Examples: 6 = 7.5 ms, 8 = 10 ms, 12 = 15 ms, 24 = 30 ms.
 *     The central may reject or clamp the request.
 */
static int cmd_connint_handler(uint8_t argc, uint8_t* argv[])
{
    uint16_t units;
    uint16_t latency = 0;
    uint16_t timeout = 500;       /* 5 s */
    uint8_t  req = TRUE;

    if (argc < 1 || argv[0] == NULL)
    {
        user_at_response("+CONNINT:usage AT+CONNINT=6|8|12");
        return 1;
    }

    units = (uint16_t)parse_u32(argv[0]);

    if (units < 6)
    {
        units = 6;
    }
    else if (units > 3200)
    {
        units = 3200;
    }

    (void)GAPRole_SetParameter(GAPROLE_MIN_CONN_INTERVAL, sizeof(uint16), &units);
    (void)GAPRole_SetParameter(GAPROLE_MAX_CONN_INTERVAL, sizeof(uint16), &units);
    (void)GAPRole_SetParameter(GAPROLE_SLAVE_LATENCY, sizeof(uint16), &latency);
    (void)GAPRole_SetParameter(GAPROLE_TIMEOUT_MULTIPLIER, sizeof(uint16), &timeout);
    (void)GAPRole_SetParameter(GAPROLE_PARAM_UPDATE_REQ, sizeof(uint8), &req);

    user_at_response("+CONNINT:REQ");
    return 0;
}

/*==========================================================================
 * Command Table
 *==========================================================================
 * Add new commands here. The table is terminated by {NULL, NULL, NULL}.
 * Order does not matter — commands are looked up by name.
 */

const user_at_cmd_t g_user_at_cmd_table[] =
{
    /* { name,       description,                    handler } */
    { "+HELP",       "AT+HELP - list all commands",  cmd_help_handler        },
    { "+VERSION",    "AT+VERSION - firmware version",cmd_version_handler     },
    { "+ECHO",       "AT+ECHO[=on|off] - toggle echo",cmd_echo_handler      },
    { "+SET",        "AT+SET=<key>,<value> - set key-value",cmd_set_handler },
    { "+RAW",        "AT+RAW - enter bidirectional transparent mode (exit: +++/disconnect)", cmd_raw_handler },
    { "+STAT",       "AT+STAT - bridge byte counters (AT+STAT=0 resets)", cmd_stat_handler },
    { "+PHY",        "AT+PHY[=1|2|4|5] - query current PHY / request 1M/2M/Coded(125K/500K)", cmd_phy_handler },
    { "+DLEN",       "AT+DLEN=<27..251> - request data length (MaxTxTime follows current PHY)", cmd_dlen_handler },
    { "+CONNINT",    "AT+CONNINT=<1.25ms units> - request connection interval", cmd_connint_handler },
    { "+RST",        "AT+RST - software reset",        cmd_reset_handler },

    /*
     * ADD YOUR COMMANDS BELOW:
     *
     * { "+YOURCMD",   "AT+YOURCMD - description",   your_handler        },
     */

    /* Terminator — must be last, do NOT remove */
    { NULL,          NULL,                           NULL                },
};

const uint8_t g_user_at_cmd_count =
    (uint8_t)(sizeof(g_user_at_cmd_table) / sizeof(g_user_at_cmd_table[0]) - 1);
