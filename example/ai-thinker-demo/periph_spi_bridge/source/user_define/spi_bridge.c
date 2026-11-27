/**************************************************************************************************
    @file     spi_bridge.c
    @brief    BLE UART service <-> SPI slave bridge.  See spi_bridge.h.
**************************************************************************************************/

#include "spi_bridge.h"
#include "spi_slave.h"
#include "uart_service.h"
#include "app_event.h"
#include "bcomdef.h"
#include "att.h"
#include "OSAL.h"
#include <string.h>

/*==========================================================================
 * Local state
 *==========================================================================*/

#define INVALID_CONN            0xFFFF

#define TX_RING_SIZE            SPI_BRIDGE_TX_RING_SIZE
#define RX_RING_SIZE            SPI_BRIDGE_RX_RING_SIZE
#define TX_RING_MASK            (TX_RING_SIZE - 1)
#define RX_RING_MASK            (RX_RING_SIZE - 1)

static uint8_t  m_tx_ring[TX_RING_SIZE];    /* phone -> SPI host */
static uint8_t  m_rx_ring[RX_RING_SIZE];    /* SPI host -> phone */
static volatile uint16_t m_tx_head, m_tx_tail;
static volatile uint16_t m_rx_head, m_rx_tail;

static uint8_t  m_chunk[SPI_SLAVE_PAYLOAD_SIZE];

static uint8_t  m_task_id = 0xFF;
static uint16_t m_conn_handle = INVALID_CONN;
static volatile bool m_enabled = TRUE;

static uint32_t m_ul_bytes;
static uint32_t m_ul_drops;
static uint32_t m_retries;
static volatile uint32_t m_tx_drops;   /* GATT callback / app */
static volatile uint32_t m_rx_drops;   /* DMA RX ISR (spi_slave_process_isr) */

/*==========================================================================
 * Ring helpers
 *==========================================================================*/

static uint16_t tx_used(void)
{
    return (uint16_t)((m_tx_head - m_tx_tail) & TX_RING_MASK);
}

static uint16_t rx_used(void)
{
    return (uint16_t)((m_rx_head - m_rx_tail) & RX_RING_MASK);
}

static void rx_flush(void)
{
    m_rx_tail = m_rx_head;
}

/* Producer: GATT RX callback (app/BLE task). */
static bool tx_push(const uint8_t* data, uint16_t len)
{
    uint16_t space = (uint16_t)(TX_RING_SIZE - 1 - tx_used());

    if (len > space)
    {
        return false;
    }

    for (uint16_t i = 0; i < len; i++)
    {
        m_tx_ring[m_tx_head] = data[i];
        m_tx_head = (uint16_t)((m_tx_head + 1u) & TX_RING_MASK);
    }

    return true;
}

/* Consumer: SPI slave tx_peek / tx_consume (DMA RX ISR). */
static uint16_t tx_peek(uint8_t* dst, uint16_t max)
{
    uint16_t n;
    uint16_t i;

    if (!m_enabled)
    {
        return 0;
    }

    n = tx_used();

    if (n > max)
    {
        n = max;
    }

    for (i = 0; i < n; i++)
    {
        dst[i] = m_tx_ring[(uint16_t)((m_tx_tail + i) & TX_RING_MASK)];
    }

    return n;
}

static void tx_consume(uint16_t n)
{
    m_tx_tail = (uint16_t)((m_tx_tail + n) & TX_RING_MASK);
}

/* Producer: SPI slave service (DMA RX ISR). */
static void rx_push(const uint8_t* data, uint16_t len)
{
    uint16_t space = (uint16_t)(RX_RING_SIZE - 1 - rx_used());

    if (!m_enabled)
    {
        m_rx_drops += len;
        return;
    }

    if (len > space)
    {
        m_rx_drops += len;
        return;
    }

    for (uint16_t i = 0; i < len; i++)
    {
        m_rx_ring[m_rx_head] = data[i];
        m_rx_head = (uint16_t)((m_rx_head + 1u) & RX_RING_MASK);
    }

    if (rx_used() > SPI_BRIDGE_RX_HIGH_WM)
    {
        spi_slave_set_busy(TRUE);
    }
}

/* Consumer: BLE notify drain (app task). */
static uint16_t rx_peek(uint8_t* dst, uint16_t max)
{
    uint16_t n = rx_used();
    uint16_t i;

    if (n > max)
    {
        n = max;
    }

    for (i = 0; i < n; i++)
    {
        dst[i] = m_rx_ring[(uint16_t)((m_rx_tail + i) & RX_RING_MASK)];
    }

    return n;
}

static void rx_consume(uint16_t n)
{
    m_rx_tail = (uint16_t)((m_rx_tail + n) & RX_RING_MASK);

    if (rx_used() < SPI_BRIDGE_RX_LOW_WM)
    {
        spi_slave_set_busy(FALSE);
    }
}

static bool rx_busy(void)
{
    return (rx_used() > SPI_BRIDGE_RX_HIGH_WM);
}

/*==========================================================================
 * SPI slave data-plane ops
 *==========================================================================*/

static const spi_slave_ops_t m_ops =
{
    .tx_peek    = tx_peek,
    .tx_consume = tx_consume,
    .rx_push    = rx_push,
    .rx_busy    = rx_busy,
};

/*==========================================================================
 * BLE side
 *==========================================================================*/

static void spi_bridge_ble_rx_cb(uint16 connHandle, uint8* data, uint16 len)
{
    (void)connHandle;

    if (!m_enabled || data == NULL || len == 0)
    {
        m_tx_drops += len;
        return;
    }

    if (!tx_push(data, len))
    {
        m_tx_drops += len;
        return;
    }

    /* Wake the external SPI master. */
    spi_slave_set_data_ready(TRUE);
}

static void spi_bridge_drain_ul(void)
{
    uint8_t  budget = 8;
    bool     retry = FALSE;

    while (rx_used() > 0 && budget > 0)
    {
        uint16_t max;
        uint16_t n;
        bStatus_t ret;

        if (m_conn_handle == INVALID_CONN)
        {
            n = rx_used();
            m_ul_drops += n;
            rx_consume(n);
            break;
        }

        max = (uint16_t)(ATT_GetCurrentMTUSize(m_conn_handle) - 3);

        if (max == 0 || max > sizeof(m_chunk))
        {
            max = sizeof(m_chunk);
        }

        n = rx_peek(m_chunk, max);
        ret = UartService_SendNotify(m_conn_handle, m_chunk, n);

        if (ret == SUCCESS)
        {
            rx_consume(n);
            m_ul_bytes += n;
            budget--;
        }
        else if (ret == blePending)
        {
            m_retries++;
            retry = TRUE;

            if (m_task_id != 0xFF)
            {
                osal_start_timerEx(m_task_id, SPI_SLAVE_EVT,
                                   SPI_BRIDGE_RETRY_MS);
            }
            break;
        }
        else
        {
            m_ul_drops += n;
            rx_consume(n);
            budget--;
        }
    }

    /* More data than one pass could drain: come back next OSAL round. */
    if (!retry && rx_used() > 0 && m_task_id != 0xFF)
    {
        osal_set_event(m_task_id, SPI_SLAVE_EVT);
    }
}

/*==========================================================================
 * app_event subscriber
 *==========================================================================*/

static void spi_bridge_event_handler(app_evt_type_t type, const void* data)
{
    switch (type)
    {
    case APP_EVT_BLE_CONNECTED:
    {
        const ble_conn_evt_t* evt = (const ble_conn_evt_t*)data;
        m_conn_handle = evt->connHandle;
        spi_slave_set_ble_up(TRUE);
        break;
    }

    case APP_EVT_BLE_DISCONNECTED:
    {
        const ble_disconn_evt_t* evt = (const ble_disconn_evt_t*)data;

        if (evt->connHandle == m_conn_handle)
        {
            m_conn_handle = INVALID_CONN;
            spi_slave_set_ble_up(FALSE);

            /* SPI -> phone data has nowhere to go. */
            m_ul_drops += rx_used();
            rx_flush();
            spi_slave_set_busy(FALSE);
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

int spi_bridge_init(uint8_t task_id)
{
    m_task_id     = task_id;
    m_conn_handle = INVALID_CONN;
    m_enabled     = TRUE;
    m_tx_head = m_tx_tail = 0;
    m_rx_head = m_rx_tail = 0;
    spi_bridge_reset_stats();

    app_event_register(spi_bridge_event_handler);

    /* Register the consumer callback after UartService_AddService(). */
    (void)UartService_RegisterRxCB(spi_bridge_ble_rx_cb);

    return spi_slave_init(task_id, &m_ops);
}

uint16_t spi_bridge_process_event(uint16_t events)
{
    if ((events & SPI_SLAVE_EVT) == 0)
    {
        return events;
    }

    /* P1 split: the DMA RX ISR parsed the frame and built the next MISO
       payload; re-arm the DMA here (outside hal_DMA_IRQHandler), then drain
       SPI->BLE notifications. */
    spi_slave_rearm();
    spi_bridge_drain_ul();

    return (events ^ SPI_SLAVE_EVT);
}

void spi_bridge_set_enabled(bool enable)
{
    if (!enable)
    {
        /* Do NOT flush the TX ring: a frame may already be armed with bytes
           peeked from it, and the slave will consume them when it completes.
           tx_peek() returns 0 while disabled, so no new data goes out. */
        m_ul_drops += rx_used();
        rx_flush();
        spi_slave_set_busy(FALSE);
        spi_slave_set_data_ready(FALSE);
    }

    m_enabled = enable;
}

bool spi_bridge_enabled(void)
{
    return m_enabled;
}

/*==========================================================================
 * Diagnostics
 *==========================================================================*/

uint32_t spi_bridge_ul_bytes(void)
{
    return m_ul_bytes;
}

uint32_t spi_bridge_ul_drops(void)
{
    return m_ul_drops;
}

uint32_t spi_bridge_retries(void)
{
    return m_retries;
}

uint32_t spi_bridge_tx_drops(void)
{
    return m_tx_drops;
}

uint32_t spi_bridge_rx_drops(void)
{
    return m_rx_drops;
}

uint16_t spi_bridge_tx_used(void)
{
    return tx_used();
}

uint16_t spi_bridge_rx_used(void)
{
    return rx_used();
}

bool spi_bridge_is_connected(void)
{
    return (m_conn_handle != INVALID_CONN);
}

void spi_bridge_reset_stats(void)
{
    m_ul_bytes  = 0;
    m_ul_drops  = 0;
    m_retries   = 0;
    m_tx_drops  = 0;
    m_rx_drops  = 0;
}
