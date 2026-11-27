/**************************************************************************************************
    @file     uart_bridge.c
    @brief    UART -> BLE direction of the bidirectional transparent bridge.
              See uart_bridge.h for the design and backpressure rules.
**************************************************************************************************/

#include "uart_bridge.h"
#include "bcomdef.h"
#include "OSAL.h"
#include "att.h"
#include "app_event.h"
#include "uart_service.h"

/*==========================================================================
 * Local constants / state
 *==========================================================================*/

#define RING_MASK               (UART_BRIDGE_RING_SIZE - 1)
#define INVALID_CONN            0xFFFF

/* Largest notification payload: ATT_MTU(247) - 3.  The service buffer is
   ATT_MTU_SIZE; keeping one byte of margin is cheap and safe. */
#define NOTIFY_PAYLOAD_MAX      (ATT_MTU_SIZE - 3)

static uint8_t   m_ring[UART_BRIDGE_RING_SIZE];
static volatile uint16_t m_head;            /* ISR/task writes */
static volatile uint16_t m_tail;            /* task reads      */
static uint8_t   m_task_id = 0xFF;
static uint16_t  m_conn_handle = INVALID_CONN;

static uint8_t   m_chunk[NOTIFY_PAYLOAD_MAX];

static uint32_t  m_ul_bytes;
static uint32_t  m_ul_drops;
static uint32_t  m_retries;
static uint32_t  m_ring_drops;

/*==========================================================================
 * Local helpers
 *==========================================================================*/

static uint16_t ring_used(void)
{
    return (uint16_t)((m_head - m_tail) & RING_MASK);
}

/* Copy up to max bytes out of the ring without consuming them. */
static uint16_t ring_peek(uint8_t* dst, uint16_t max)
{
    uint16_t n = ring_used();
    uint16_t i;

    if (n > max)
    {
        n = max;
    }

    for (i = 0; i < n; i++)
    {
        dst[i] = m_ring[(uint16_t)((m_tail + i) & RING_MASK)];
    }

    return n;
}

static void ring_consume(uint16_t n)
{
    m_tail = (uint16_t)((m_tail + n) & RING_MASK);
}

static void ring_flush(void)
{
    m_tail = m_head;
}

/*==========================================================================
 * app_event subscriber — track the active connection
 *==========================================================================*/

static void uart_bridge_event_handler(app_evt_type_t type, const void* data)
{
    switch (type)
    {
    case APP_EVT_BLE_CONNECTED:
    {
        const ble_conn_evt_t* evt = (const ble_conn_evt_t*)data;
        m_conn_handle = evt->connHandle;
        break;
    }

    case APP_EVT_BLE_DISCONNECTED:
    {
        const ble_disconn_evt_t* evt = (const ble_disconn_evt_t*)data;

        if (evt->connHandle == m_conn_handle)
        {
            m_conn_handle = INVALID_CONN;
            /* Bytes from the old link have nowhere to go: discard them so
               the next connection starts clean. */
            ring_flush();
        }
        break;
    }

    default:
        break;
    }
}

/*==========================================================================
 * Public API
 *==========================================================================*/

void uart_bridge_init(uint8_t task_id)
{
    m_task_id     = task_id;
    m_conn_handle = INVALID_CONN;
    m_head        = 0;
    m_tail        = 0;
    uart_bridge_reset_stats();

    app_event_register(uart_bridge_event_handler);
}

bool uart_bridge_is_connected(void)
{
    return (m_conn_handle != INVALID_CONN);
}

void uart_bridge_feed(const uint8_t* data, uint16_t len)
{
    uint16_t i;

    if (data == NULL || len == 0)
    {
        return;
    }

    for (i = 0; i < len; i++)
    {
        uint16_t next = (uint16_t)((m_head + 1u) & RING_MASK);

        if (next == m_tail)
        {
            m_ring_drops++;
            continue;
        }

        m_ring[m_head] = data[i];
        m_head = next;
    }

    if (m_task_id != 0xFF)
    {
        osal_set_event(m_task_id, UART_BRIDGE_EVT);
    }
}

uint16_t uart_bridge_process_event(uint16_t events)
{
    uint16_t n;
    uint8_t  budget = 8;         /* notifications per task round (LL = 5/event) */
    bool     retry_pending = FALSE;

    if ((events & UART_BRIDGE_EVT) == 0)
    {
        return events;
    }

    while (ring_used() > 0 && budget > 0)
    {
        bStatus_t ret;
        uint16_t  max;

        if (m_conn_handle == INVALID_CONN)
        {
            /* No link: drop what we have.  Count it once per chunk so the
               statistics stay meaningful without processing byte by byte. */
            n = ring_used();
            m_ul_drops += n;
            ring_consume(n);
            break;
        }

        max = (uint16_t)(ATT_GetCurrentMTUSize(m_conn_handle) - 3);

        if (max == 0 || max > sizeof(m_chunk))
        {
            max = sizeof(m_chunk);
        }

        n = ring_peek(m_chunk, max);
        ret = UartService_SendNotify(m_conn_handle, m_chunk, n);

        if (ret == SUCCESS)
        {
            ring_consume(n);
            m_ul_bytes += n;
            budget--;
        }
        else if (ret == blePending)
        {
            /* The stack is out of buffers.  Keep the bytes queued and retry
               shortly; this is normal backpressure, not a loss. */
            m_retries++;
            retry_pending = TRUE;

            if (m_task_id != 0xFF)
            {
                osal_start_timerEx(m_task_id, UART_BRIDGE_EVT,
                                   UART_BRIDGE_RETRY_MS);
            }
            break;
        }
        else
        {
            /* bleNotReady (CCCD not enabled) or a real error: discarding is
               the only forward progress.  AT+STAT exposes the counter. */
            m_ul_drops += n;
            ring_consume(n);
            budget--;
        }
    }

    /* Budget exhausted while data remains: come back on the next OSAL pass
       instead of monopolising the task.  Backpressure retries use the timer. */
    if (!retry_pending && ring_used() > 0 && m_task_id != 0xFF)
    {
        osal_set_event(m_task_id, UART_BRIDGE_EVT);
    }

    return (events ^ UART_BRIDGE_EVT);
}

/*==========================================================================
 * Diagnostics
 *==========================================================================*/

uint32_t uart_bridge_ul_bytes(void)
{
    return m_ul_bytes;
}

uint32_t uart_bridge_ul_drops(void)
{
    return m_ul_drops;
}

uint32_t uart_bridge_retries(void)
{
    return m_retries;
}

uint32_t uart_bridge_ring_drops(void)
{
    return m_ring_drops;
}

void uart_bridge_reset_stats(void)
{
    m_ul_bytes   = 0;
    m_ul_drops   = 0;
    m_retries    = 0;
    m_ring_drops = 0;
}
