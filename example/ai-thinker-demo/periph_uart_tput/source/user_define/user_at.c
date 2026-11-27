/**************************************************************************************************
    @file     user_at.c
    @brief    AT command protocol framework implementation.
              Parses AT commands from the AT UART (UART1: P9/P10 @ 1000000) and
              dispatches to registered handlers.

    AT Command Format:
      AT[+xxx][=param1,param2,...]

    Responses:
      \r\nOK\r\n            — Command executed successfully
      \r\nERROR\r\n         — Command failed or unknown
      \r\n+XXX:data\r\n     — Intermediate/solicited response

    Design: No SDK source modifications. Uses user_serial.h for transport.
**************************************************************************************************/

#include "user_at.h"
#include "user_serial.h"
#include "user_uart_dma.h"
#include "OSAL.h"
#include <string.h>

/*==========================================================================
 * Constants
 *==========================================================================*/

#define USER_AT_RX_LINE_MAX         256
#define USER_AT_RESP_BUF_SIZE       256     /* Max AT response buffer size */

/* ISR -> task RX ring.  Power of two so the index masking is cheap. */
#define USER_AT_RX_RING_SIZE        512
#define USER_AT_RX_RING_MASK        (USER_AT_RX_RING_SIZE - 1)

/*==========================================================================
 * Local Variables
 *==========================================================================*/

static const user_at_cmd_t* m_cmd_table   = NULL;
static uint8_t              m_cmd_count   = 0;
static uint8_t              m_rx_line[USER_AT_RX_LINE_MAX];
static uint16_t             m_rx_pos       = 0;
static uint8_t              m_resp_buf[USER_AT_RESP_BUF_SIZE];  /* response assembly buffer */
static user_at_passthrough_rx_t m_passthrough_rx = NULL;       /* NULL = normal AT mode */

/* UART RX ISR -> task hand-off */
static uint8_t              m_task_id      = 0xFF;
static uint8_t              m_rx_ring[USER_AT_RX_RING_SIZE];
static volatile uint16_t    m_rx_head;      /* ISR writes */
static volatile uint16_t    m_rx_tail;      /* task reads */
static uint32_t             m_rx_drop_cnt;  /* bytes dropped (ring full) */

/*==========================================================================
 * Forward Declarations
 *==========================================================================*/

static void user_at_parse_and_dispatch(void);
static int  user_at_strcasecmp(const char* a, const char* b);
static void user_at_rx_callback(uart_Evt_t* pev);

/*==========================================================================
 * AT UART RX Callback (ISR context)
 *==========================================================================*/

static void user_at_rx_callback(uart_Evt_t* pev)
{
    if (pev->type == UART_EVT_TYPE_TX_COMPLETED)
    {
        /* The SDK TX engine has drained.  If transparent mode is waiting
           for it, this is the point where the UART is handed over to the
           DMA engine (see user_uart_dma.c). */
        user_uart_dma_on_tx_complete();
        return;
    }

    if (pev->type != UART_EVT_TYPE_RX_DATA &&
        pev->type != UART_EVT_TYPE_RX_DATA_TO)
    {
        return;
    }

    /* ISR must stay short: only copy into the ring and wake the task.
       Parsing in task context keeps GATT/GAP/flash calls legal as well. */
    for (uint8_t i = 0; i < pev->len; i++)
    {
        uint16_t next = (uint16_t)((m_rx_head + 1u) & USER_AT_RX_RING_MASK);

        if (next == m_rx_tail)
        {
            m_rx_drop_cnt++;
            continue;
        }

        m_rx_ring[m_rx_head] = pev->data[i];
        m_rx_head = next;
    }

    if (m_task_id != 0xFF)
    {
        osal_set_event(m_task_id, USER_AT_RX_EVT);
    }
}

/*==========================================================================
 * Public API — Initialization
 *==========================================================================*/

void user_at_init(const user_at_cmd_t* cmd_table, uint8_t cmd_count)
{
    m_cmd_table = cmd_table;
    m_cmd_count = cmd_count;
    m_rx_pos    = 0;
    m_rx_head   = 0;
    m_rx_tail   = 0;
    m_rx_drop_cnt = 0;

    /* Initialize AT UART hardware with our RX callback */
    user_at_uart_init(user_at_rx_callback);
}

void user_at_bind_task(uint8_t task_id)
{
    m_task_id = task_id;

    /* Bytes that arrived during boot are still in the ring. */
    if (m_rx_tail != m_rx_head)
    {
        osal_set_event(m_task_id, USER_AT_RX_EVT);
    }
}

uint16_t user_at_process_event(uint16_t events)
{
    uint8_t  chunk[32];
    uint8_t  n;
    uint8_t  budget = 32;       /* bounded drain per OSAL pass */

    if ((events & USER_AT_RX_EVT) == 0)
    {
        return events;
    }

    while (m_rx_tail != m_rx_head && budget > 0)
    {
        n = 0;
        budget--;

        while (n < sizeof(chunk) && m_rx_tail != m_rx_head)
        {
            chunk[n++] = m_rx_ring[m_rx_tail];
            m_rx_tail = (uint16_t)((m_rx_tail + 1u) & USER_AT_RX_RING_MASK);
        }

        user_at_process_rx(chunk, n);
    }

    /* Data arrived faster than one pass could drain: come back next round. */
    if (m_rx_tail != m_rx_head && m_task_id != 0xFF)
    {
        osal_set_event(m_task_id, USER_AT_RX_EVT);
    }

    return (events ^ USER_AT_RX_EVT);
}

uint32_t user_at_rx_drop_count(void)
{
    return m_rx_drop_cnt;
}

void user_at_reset_rx_drop_count(void)
{
    m_rx_drop_cnt = 0;
}

/*==========================================================================
 * Public API — Responses
 *==========================================================================*/

void user_at_response(const char* response)
{
    /*
     * Consolidate "\r\n" + response + "\r\n" into a single send.
     * This avoids multiple TEMT waits between fragments, keeping the
     * UART TX line busy and eliminating inter-packet gaps.
     */
    uint16_t total = 2;  /* leading \r\n */

    if (response != NULL)
    {
        total += strlen(response);
    }

    total += 2;  /* trailing \r\n */

    if (total <= USER_AT_RESP_BUF_SIZE)
    {
        /* Build in buffer → single send, zero gap on wire */
        uint16_t pos = 0;
        memcpy(&m_resp_buf[pos], "\r\n", 2);
        pos += 2;

        if (response != NULL)
        {
            uint16_t len = strlen(response);
            memcpy(&m_resp_buf[pos], response, len);
            pos += len;
        }

        memcpy(&m_resp_buf[pos], "\r\n", 2);
        pos += 2;

        user_at_uart_send(m_resp_buf, pos);
    }
    else
    {
        /* Response too large for buffer: fall back to 3 separate sends */
        user_at_uart_send_string("\r\n");

        if (response != NULL)
        {
            user_at_uart_send_string(response);
        }

        user_at_uart_send_string("\r\n");
    }

    /*
     * Data has been sent by user_at_uart_send() (blocking).
     * m_resp_buf can be safely reused on the next call.
     */
}

void user_at_response_ok(void)
{
    user_at_uart_send_string("\r\nOK\r\n");
}

void user_at_response_error(void)
{
    user_at_uart_send_string("\r\nERROR\r\n");
}

int user_at_response_raw(uint8_t* data, uint16_t len)
{
    return user_at_uart_send(data, len);
}

/*==========================================================================
 * Public API — RX Processing
 *==========================================================================*/

void user_at_process_rx(uint8_t* data, uint8_t len)
{
    uint8_t i;

    /* Passthrough mode: AT parsing suspended, raw bytes go to the hook */
    if (m_passthrough_rx != NULL)
    {
        m_passthrough_rx(data, len);
        return;
    }

    for (i = 0; i < len; i++)
    {
        uint8_t ch = data[i];

        /* Backspace handling */
        if (ch == 0x08 || ch == 0x7F)
        {
            if (m_rx_pos > 0)
            {
                m_rx_pos--;
            }
            continue;
        }

        /* CR or LF — end of command line */
        if (ch == '\r' || ch == '\n')
        {
            if (m_rx_pos > 0)
            {
                m_rx_line[m_rx_pos] = '\0';
                user_at_uart_send_string((const char*)m_rx_line);
                user_at_parse_and_dispatch();
                m_rx_pos = 0;
            }
            continue;
        }

        /* Buffer the character */
        if (m_rx_pos < USER_AT_RX_LINE_MAX - 1)
        {
            m_rx_line[m_rx_pos++] = ch;
        }
    }
}

/*==========================================================================
 * Transparent (Passthrough) Mode
 *==========================================================================*/

void user_at_passthrough_enter(user_at_passthrough_rx_t rx_cb)
{
    m_passthrough_rx = rx_cb;
    m_rx_pos = 0;   /* discard any partial AT line */
}

void user_at_passthrough_exit(void)
{
    m_passthrough_rx = NULL;
    m_rx_pos = 0;
}

/*==========================================================================
 * Internal Helpers
 *==========================================================================*/

static int user_at_to_lower(int c)
{
    if (c >= 'A' && c <= 'Z')
        return c + ('a' - 'A');
    return c;
}

static int user_at_strcasecmp(const char* a, const char* b)
{
    while (*a && *b)
    {
        int diff = user_at_to_lower(*a) - user_at_to_lower(*b);
        if (diff != 0)
            return diff;
        a++;
        b++;
    }
    return user_at_to_lower(*a) - user_at_to_lower(*b);
}

/*==========================================================================
 * Internal — Command Parsing & Dispatch
 *==========================================================================*/

static void user_at_parse_and_dispatch(void)
{
    uint8_t* line = m_rx_line;
    uint8_t* argv[USER_AT_PARAM_MAX];
    uint8_t  argc = 0;
    uint8_t  i;
    uint8_t* p;
    uint8_t  cmd_name[USER_AT_CMD_NAME_MAX];
    uint8_t  name_len;

    /* Validate "AT" prefix (case-insensitive) */
    if (line[0] != 'A' && line[0] != 'a')
        goto error;
    if (line[1] != 'T' && line[1] != 't')
        goto error;

    /* Empty AT command → OK (test presence) */
    if (line[2] == '\0')
    {
        user_at_response_ok();
        return;
    }

    /* Extract command name (skip "AT" prefix, collect until '=', ' ' or '\0')
       Note: ' ' is accepted as an additional separator (besides '=') for
       space-delimited arguments. */
    p = &line[2];
    name_len = 0;

    while (*p != '\0' && *p != '=' && *p != ' ' && name_len < USER_AT_CMD_NAME_MAX - 1)
    {
        cmd_name[name_len++] = *p++;
    }
    cmd_name[name_len] = '\0';

    /* Parse parameters after '=' or a space */
    if (*p == '=' || *p == ' ')
    {
        p++; /* skip the separator ('=' or ' ') */

        while (*p != '\0' && argc < USER_AT_PARAM_MAX)
        {
            /* Skip leading spaces/commas */
            while (*p == ' ' || *p == ',')
                p++;

            if (*p == '\0')
                break;

            argv[argc] = p;
            argc++;

            /* Find end of this parameter */
            while (*p != '\0' && *p != ',' && *p != ' ')
                p++;

            if (*p != '\0')
            {
                *p = '\0'; /* terminate this param */
                p++;
            }
        }
    }

    /* Dispatch to matching handler */
    for (i = 0; i < m_cmd_count; i++)
    {
        if (m_cmd_table[i].name == NULL)
            break;

        /* Case-insensitive comparison */
        if (user_at_strcasecmp((const char*)cmd_name,
                               (const char*)m_cmd_table[i].name) == 0)
        {
            if (m_cmd_table[i].handler != NULL)
            {
                int result = m_cmd_table[i].handler(argc, argv);

                if (result == 0)
                {
                    user_at_response_ok();
                }
                else
                {
                    user_at_response_error();
                }
            }
            else
            {
                user_at_response_ok();
            }

            return;
        }
    }

    /* No matching command found */
error:
    user_at_response_error();
}
