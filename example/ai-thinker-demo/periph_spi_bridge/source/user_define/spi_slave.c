/**************************************************************************************************
    @file     spi_slave.c
    @brief    SPI0 slave fixed-frame streaming with DMA CH1 (TX) / CH2 (RX).
              See spi_slave.h for the wiring and frame format.
**************************************************************************************************/

#include "spi_slave.h"
#include "spi.h"
#include "dma.h"
#include "gpio.h"
#include "OSAL.h"
#include "bus_dev.h"
#include "error.h"
#include "log.h"
#include <string.h>

/*==========================================================================
 * Local definitions
 *==========================================================================*/

#define SPI_DMA_TX_CH           DMA_CH_1
#define SPI_DMA_RX_CH           DMA_CH_2

#define SPI_SLAVE_MAX_XFER      255     /* CH1/CH2 hardware limit */

static hal_spi_t m_spi =
{
    .spi_index = SPI0,
};

static const spi_slave_ops_t* m_ops;
static uint8_t  m_task_id = 0xFF;

static uint8_t  m_tx_frame[SPI_SLAVE_FRAME_SIZE];
static uint8_t  m_rx_frame[SPI_SLAVE_FRAME_SIZE];

static volatile bool m_frame_pending;
static volatile bool m_rearm_pending;
static volatile bool m_armed;
static volatile bool m_rx_busy_flag;
static volatile bool m_ble_up;
static uint16_t m_pending_tx_len;       /* bytes in the frame being clocked */
static uint8_t  m_seq;

static volatile uint32_t m_frames;
static volatile uint32_t m_errors;
static volatile uint32_t m_rx_bytes;
static volatile uint32_t m_tx_bytes;

/*==========================================================================
 * Forward declarations
 *==========================================================================*/

static void spi_dma_tx_done(DMA_CH_t ch);
static void spi_dma_rx_done(DMA_CH_t ch);
static void spi_slave_process_isr(void);
static void spi_arm_frame(void);

/* The channel-disable write is not always visible to the next config read on
   the same bus cycle; retry a few times if the driver reports BUSY. */
static int dma_config_retry(DMA_CH_t ch, DMA_CH_CFG_t* cfg)
{
    int ret = PPlus_ERR_BUSY;
    uint8_t i;

    for (i = 0; i < 4; i++)
    {
        ret = hal_dma_config_channel(ch, cfg);

        if (ret != PPlus_ERR_BUSY)
        {
            break;
        }
    }

    return ret;
}

/*==========================================================================
 * DMA callbacks (ISR context)
 *==========================================================================*/

static void spi_dma_tx_done(DMA_CH_t ch)
{
    (void)ch;
    /* The RX completion is the authoritative end-of-frame signal. */
}

static void spi_dma_rx_done(DMA_CH_t ch)
{
    (void)ch;

    /* Gate the master immediately. */
    AP_SPI0->DMACR = 0;
    hal_gpio_write(SPI_SLAVE_READY_PIN, 0);
    m_armed = false;

    m_frame_pending = true;

    /* P1 split: parse/push/peek in the DMA RX ISR, but DO NOT re-arm here.
       hal_DMA_IRQHandler() already stopped this channel before the callback;
       re-configuring it inside the callback races with the handler.  The
       app task calls spi_slave_rearm() right after this event. */
    spi_slave_process_isr();

    if (m_task_id != 0xFF)
    {
        osal_set_event(m_task_id, SPI_SLAVE_EVT);
    }
}

/*==========================================================================
 * Frame arming
 *==========================================================================*/

static void spi_arm_frame(void)
{
    DMA_CH_CFG_t cfg;
    AP_SSI_TypeDef* S = AP_SPI0;

    /* A previous transfer must not still own the channels. */
    (void)hal_dma_stop_channel(SPI_DMA_TX_CH);
    (void)hal_dma_stop_channel(SPI_DMA_RX_CH);
    S->DMACR = 0;

    /* Drop any stale bytes that arrived outside a frame. */
    (void)hal_spis_clear_rx(&m_spi);

    /* TX: memory -> SPI TX FIFO */
    cfg.transf_size  = SPI_SLAVE_FRAME_SIZE;
    cfg.sinc         = DMA_INC_INC;
    cfg.src_tr_width = DMA_WIDTH_BYTE;
    cfg.src_msize    = DMA_BSIZE_1;
    cfg.src_addr     = (uint32_t)m_tx_frame;
    cfg.dinc         = DMA_INC_NCHG;
    cfg.dst_tr_width = DMA_WIDTH_BYTE;
    cfg.dst_msize    = DMA_BSIZE_1;
    cfg.dst_addr     = (uint32_t)&(S->DataReg);
    cfg.enable_int   = TRUE;

    if (dma_config_retry(SPI_DMA_TX_CH, &cfg) != PPlus_SUCCESS ||
        hal_dma_start_channel(SPI_DMA_TX_CH) != PPlus_SUCCESS)
    {
        m_errors++;
        return;
    }

    /* RX: SPI RX FIFO -> memory */
    cfg.transf_size  = SPI_SLAVE_FRAME_SIZE;
    cfg.sinc         = DMA_INC_NCHG;
    cfg.src_tr_width = DMA_WIDTH_BYTE;
    cfg.src_msize    = DMA_BSIZE_1;
    cfg.src_addr     = (uint32_t)&(S->DataReg);
    cfg.dinc         = DMA_INC_INC;
    cfg.dst_tr_width = DMA_WIDTH_BYTE;
    cfg.dst_msize    = DMA_BSIZE_1;
    cfg.dst_addr     = (uint32_t)m_rx_frame;
    cfg.enable_int   = TRUE;

    if (dma_config_retry(SPI_DMA_RX_CH, &cfg) != PPlus_SUCCESS ||
        hal_dma_start_channel(SPI_DMA_RX_CH) != PPlus_SUCCESS)
    {
        (void)hal_dma_stop_channel(SPI_DMA_TX_CH);
        m_errors++;
        return;
    }

    S->DMATDLR = 0;
    S->DMARDLR = 0;
    S->DMACR   = 0x03;      /* bit1 = TX DMA enable, bit0 = RX DMA enable */

    m_armed = true;
    hal_gpio_write(SPI_SLAVE_READY_PIN, 1);
}

/*==========================================================================
 * Public API
 *==========================================================================*/

int spi_slave_init(uint8_t task_id, const spi_slave_ops_t* ops)
{
    spi_Cfg_t cfg =
    {
        .sclk_pin    = GPIO_P23,
        .ssn_pin     = GPIO_P24,
        /* spi_Cfg_t fields are named from the MASTER point of view:
           tx_pin (.MOSI) is driven as MISO in slave mode,
           rx_pin (.MISO) is sampled as MOSI in slave mode.  So the physical
           wiring stays P31=MOSI / P20=MISO, but the fields are swapped. */
        .MOSI        = GPIO_P20,        /* slave TX pin = physical MISO */
        .MISO        = GPIO_P31,        /* slave RX pin = physical MOSI */
        .baudrate    = 2000000,         /* ignored in slave mode: master drives SCK at 2 MHz */
        .spi_tmod    = SPI_TRXD,
        .spi_scmod   = SPI_MODE0,
        .spi_dfsmod  = SPI_1BYTE,
#if DMAC_USE
        .dma_tx_enable = TRUE,
        .dma_rx_enable = TRUE,
#endif
        .int_mode    = FALSE,
        .force_cs    = FALSE,
        .evt_handler = NULL,
    };

    HAL_DMA_t hd;
    int ret;

    if (ops == NULL || ops->tx_peek == NULL || ops->tx_consume == NULL ||
        ops->rx_push == NULL)
    {
        return PPlus_ERR_INVALID_PARAM;
    }

    m_task_id = task_id;
    m_ops     = ops;
    m_ble_up      = false;
    m_rx_busy_flag = false;

    /* No DATA/BUSY pins: READY on P32 is the only status output. */
    (void)hal_gpio_pin_init(SPI_SLAVE_READY_PIN, GPIO_OUTPUT);
    hal_gpio_write(SPI_SLAVE_READY_PIN, 0);

    (void)hal_spi_init(SPI0);
    ret = hal_spis_bus_init(&m_spi, cfg);

    if (ret != PPlus_SUCCESS)
    {
        LOG("[SPI] slave init failed %d\n", ret);
        return ret;
    }

    if (hal_dma_init() != PPlus_SUCCESS)
    {
        LOG("[SPI] dma init failed\n");
        return PPlus_ERR_FATAL;
    }

    hd.dma_channel = SPI_DMA_TX_CH;
    hd.evt_handler = spi_dma_tx_done;
    (void)hal_dma_init_channel(hd);

    hd.dma_channel = SPI_DMA_RX_CH;
    hd.evt_handler = spi_dma_rx_done;
    (void)hal_dma_init_channel(hd);

    /* First MISO frame: empty, sequence 0. */
    memset(m_tx_frame, 0, sizeof(m_tx_frame));
    m_tx_frame[0] = SPI_SLAVE_MAGIC;
    m_tx_frame[2] = m_seq++;
    m_tx_frame[3] = 0;
    m_pending_tx_len = 0;

    spi_arm_frame();

    LOG("[SPI] slave armed, DMA CH1/TX CH2/RX, frame %d B\n",
        SPI_SLAVE_FRAME_SIZE);
    return (m_armed ? PPlus_SUCCESS : PPlus_ERR_FATAL);
}

static void spi_slave_process_isr(void)
{
    uint16_t rx_len = 0;
    uint16_t tx_len = 0;
    uint8_t  flags  = 0;

    /* P1 part 1: runs in the DMA RX ISR.  Only parse the completed MOSI
       frame, move data through the bridge SPSC rings, and prepare the next
       MISO payload.  The DMA re-arm is deferred to spi_slave_rearm(). */

    if (!m_frame_pending)
    {
        return;
    }

    m_frame_pending = false;

    /* The DMA IRQ stopped RX; make sure TX is stopped too. */
    (void)hal_dma_stop_channel(SPI_DMA_TX_CH);
    (void)hal_dma_stop_channel(SPI_DMA_RX_CH);
    AP_SPI0->DMACR = 0;
    (void)hal_spis_clear_rx(&m_spi);

    /* ---- MOSI frame (host -> device) ---- */
    if (m_rx_frame[0] == SPI_SLAVE_MAGIC)
    {
        flags  = m_rx_frame[1];
        rx_len = m_rx_frame[3];
        m_frames++;

        if (rx_len > SPI_SLAVE_PAYLOAD_SIZE)
        {
            m_errors++;
            rx_len = 0;
        }

        if (rx_len > 0 && (flags & SPI_SLAVE_FLAG_HOST_VALID))
        {
            m_ops->rx_push(&m_rx_frame[4], rx_len);
            m_rx_bytes += rx_len;
        }
    }
    else
    {
        m_errors++;
    }

    /* ---- MISO frame just clocked out: release its bytes ---- */
    if (m_pending_tx_len)
    {
        m_ops->tx_consume(m_pending_tx_len);
        m_tx_bytes += m_pending_tx_len;
        m_pending_tx_len = 0;
    }

    /* ---- Prepare the next MISO frame ---- */
    memset(&m_tx_frame[4], 0, SPI_SLAVE_PAYLOAD_SIZE);
    tx_len = m_ops->tx_peek(&m_tx_frame[4], SPI_SLAVE_PAYLOAD_SIZE);

    if (tx_len > SPI_SLAVE_PAYLOAD_SIZE)
    {
        tx_len = SPI_SLAVE_PAYLOAD_SIZE;
    }

    flags = 0;

    if ((m_ops->rx_busy != NULL && m_ops->rx_busy()) || m_rx_busy_flag)
    {
        flags |= SPI_SLAVE_FLAG_RX_BUSY;
    }

    if (tx_len > 0)
    {
        flags |= SPI_SLAVE_FLAG_TX_DATA;
    }

    if (m_ble_up)
    {
        flags |= SPI_SLAVE_FLAG_BLE_UP;
    }

    m_tx_frame[0] = SPI_SLAVE_MAGIC;
    m_tx_frame[1] = flags;
    m_tx_frame[2] = m_seq++;
    m_tx_frame[3] = (uint8_t)tx_len;

    m_pending_tx_len = tx_len;

    /* DATA pin is not wired on PB-03F-Kit; the TX_DATA flag in the MISO
       header tells the master whether the next frame carries payload.
       Re-arm is deferred to the app task (outside hal_DMA_IRQHandler). */
    m_rearm_pending = true;
}

void spi_slave_rearm(void)
{
    if (!m_rearm_pending)
    {
        return;
    }

    m_rearm_pending = false;
    spi_arm_frame();
}

bool spi_slave_frame_pending(void)
{
    return m_frame_pending;
}

void spi_slave_set_data_ready(bool ready)
{
    /* No DATA pin on PB-03F-Kit.  The TX_DATA flag in the MISO header is the
       in-band equivalent; the master polls every frame anyway. */
    (void)ready;
}

void spi_slave_set_busy(bool busy)
{
    /* In-band only: the next MISO header carries RX_BUSY. */
    m_rx_busy_flag = busy;
}

void spi_slave_set_ble_up(bool up)
{
    m_ble_up = up;
}

uint32_t spi_slave_frames(void)
{
    return m_frames;
}

uint32_t spi_slave_errors(void)
{
    return m_errors;
}

uint32_t spi_slave_rx_bytes(void)
{
    return m_rx_bytes;
}

uint32_t spi_slave_tx_bytes(void)
{
    return m_tx_bytes;
}

bool spi_slave_is_armed(void)
{
    return m_armed;
}

void spi_slave_reset_stats(void)
{
    m_frames   = 0;
    m_errors   = 0;
    m_rx_bytes = 0;
    m_tx_bytes = 0;
}
