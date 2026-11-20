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
#include "flash.h"
#include "timer.h"          /* hal_timer (TIM5) — +++ post-guard countdown */
#include "clock.h"          /* hal_system_soft_reset, WaitMs (AT+RST) */
#include "user_xmodem.h"    /* AT+UARTOTA — UART Xmodem firmware upgrade */
#include "user_uart_dma.h"  /* TX DMA engine for transparent mode */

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
 *        All other bytes are ignored: serial input is not forwarded to the
 *        peer in this mode.  Runs in UART RX ISR context — only ISR-safe
 *        calls are allowed here.
 */
static void transparent_rx(uint8_t* data, uint8_t len)
{
    uint8_t i;
    uint32_t now_ms = osal_GetSystemClock();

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
 *        multi_role.c are automatically forwarded to the AT UART as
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
static int cmd_flash_test_handler(uint8_t argc, uint8_t* argv[])
{
    uint32_t id = 0;
    uint32_t size;

    (void)argc;
    (void)argv;

    /*
     * 区分 256KB / 512KB 芯片：
     * spif_read_id() 读 JEDEC ID，首字节 = 容量码，flash 大小 = 1 << 容量码。
     * 0x12 -> 256KB, 0x13 -> 512KB（对照 flash.h 已知 ID 已验证，无需擦写）。
     */
    spif_read_id(&id);
    size = (uint32_t)1 << ((id >> 16) & 0xFF);

    if (size == 256 * 1024)
        user_at_response("+FLASHTEST:256K");
    else if (size == 512 * 1024)
        user_at_response("+FLASHTEST:512K");
    else
        user_at_response("+FLASHTEST:UNKNOWN");

    return 0;
}

/**
 * AT+RAW — Enter transparent transmission mode.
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
 * AT+STAT — Downlink byte counters for transparent-mode diagnostics.
 *     AT+STAT      -> +STAT:RX=<n>,UART=<n>,DROP=<n>,DCNT=<n>
 *     AT+STAT=0    -> reset all counters
 *
 *     RX   = bytes delivered by the BLE stack (GATT write callback)
 *     UART = bytes accepted by the AT UART TX ring (will be sent)
 *     DROP = bytes rejected because the ring was full (silent loss)
 *     DCNT = number of rejected write events
 *
 *     Exit transparent mode (+++) before querying.
 */
static int cmd_stat_handler(uint8_t argc, uint8_t* argv[])
{
    char buf[128];
    uint16_t pos = 0;

    if (argc >= 1 && argv[0] != NULL && argv[0][0] == '0')
    {
        m_stat_rx_bytes        = 0;
        m_stat_uart_bytes      = 0;
        m_stat_drop_bytes      = 0;
        m_stat_drop_cnt        = 0;
        m_stat_drop_first_rx   = 0;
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

/**
 * AT+UARTOTA [=<hex-len>] — Enter UART Xmodem firmware upgrade.
 *     Plain "AT+UARTOTA" starts the upgrade (image length is bounded by
 *     USER_XMODEM_MAX_IMAGE_SIZE); an optional "= <hex-len>" may be given to
 *     bound the session to an explicit length. Host: ota.py.
 *
 *     Handles the request by handing UART1 over to the SDK Xmodem receiver
 *     (xmodem_service), which answers the host handshake 'C' and writes the
 *     received image into the SLB exchange zone. On EOT the device stamps
 *     "OTAF" and soft-resets so slboot applies the new firmware.
 *
 *     The framework appends "\r\nOK\r\n" after this returns 0.
 */
static int cmd_uartota_handler(uint8_t argc, uint8_t* argv[])
{
    uint32_t len;

    if (argc >= 1 && argv[0] != NULL && argv[0][0] != '\0')
    {
        len = user_xmodem_parse_hex((const char*)argv[0]);

        if (len == 0)
        {
            user_at_response("+UARTOTA:ERR:bad length");
            return 1;
        }
    }
    else
    {
        len = USER_XMODEM_MAX_IMAGE_SIZE;
    }

    user_at_response("+UARTOTA:START");
    user_xmodem_start_request(len);

    return 0;   /* framework sends \r\nOK\r\n */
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
    { "+RAW",        "AT+RAW - enter transparent mode (exit: +++/disconnect)", cmd_raw_handler },
    { "+FLASHTEST",  "AT+FLASHTEST - detect flash size (256K/512K)", cmd_flash_test_handler },
    { "+STAT",       "AT+STAT - transparent downlink byte counters", cmd_stat_handler },
    { "+RST",        "AT+RST - software reset",        cmd_reset_handler },
    { "+UARTOTA",    "AT+UARTOTA - UART Xmodem firmware upgrade", cmd_uartota_handler },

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
