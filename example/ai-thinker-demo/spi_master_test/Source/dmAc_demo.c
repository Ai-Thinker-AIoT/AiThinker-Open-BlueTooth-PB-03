/**************************************************************************************************
    @file     dmac_demo.c
    @brief    SPI0 master test firmware for the periph_spi_bridge slave demo.

              Wiring to the slave PB-03F-Kit (PB-03F-Ku module):
                P23 SCK  -> slave P23
                P24 SSN  -> slave P24
                P31 MOSI -> slave P31
                P20 MISO <- slave P20
                GND      --  GND

              No READY/BUSY GPIOs: P15/P16/P17 are the crystal area
              (P16=XTALI, P17=XTALO) and must not carry signals.  The master
              uses a fixed 10 ms frame period and reads the in-band flags:
              bit0 RX_BUSY, bit1 TX_DATA, bit3 BLE_UP.

              Avoided pins: P7/P11/P18 RGB LED, P34 white LED, P0 yellow LED,
              P15 Restore, P2/P3 SWD, P9/P10 USB-UART, P16/P17 crystal,
              P32 LOG, P33 (near crystal area).

              Every 10 ms this master clocks one 248-byte full-duplex frame
              using the frame format defined in periph_spi_bridge/README.md.
              It sends a small payload every MASTER_SEND_EVERY frames and
              prints anything the slave returns (phone -> slave data).

              Log: UART0 P9/P10 @115200 (LOG_INIT in main.c).
**************************************************************************************************/

#include "string.h"
#include "OSAL.h"
#include "dmac_demo.h"
#include "log.h"

#include "gpio.h"
#include "spi.h"
#include "dma.h"
#include "bus_dev.h"
#include "error.h"

#define MASTER_FRAME_SIZE       248
#define MASTER_PAYLOAD_MAX      244
#define MASTER_MAGIC            0xA5
#define MASTER_FLAG_HOST_VALID  0x04

#define MASTER_DMA_TX_CH        DMA_CH_1
#define MASTER_DMA_RX_CH        DMA_CH_2
#define MASTER_XFER_TIMEOUT_MS  50

#define MASTER_FRAME_PERIOD_MS  1       /* 1000 frames/s (stress default) */
#define MASTER_SEND_EVERY       1       /* send a payload every frame */
#define MASTER_PAYLOAD_LEN      244     /* full ATT payload */

/* 0 = downlink-only test: the master clocks poll frames (len=0) and only
   reads phone -> slave data.  1 = also send host -> phone payload. */
#ifndef MASTER_TX_ENABLE
#define MASTER_TX_ENABLE        0
#endif

/* P32 READY handshake: the slave pulls it low while it processes/re-arms a
   frame, so the master never clocks during the re-arm window. */
#ifndef MASTER_USE_READY
#define MASTER_USE_READY        1
#endif
#define MASTER_READY_PIN        GPIO_P32

/* 4 MHz: 8 x 248 B = 3.97 ms, which fits the 7.5 ms 8/8 connection event.
   The 2 MHz profile (short/grounded wiring fallback) has more margin but
   cannot feed 8 packets per event. */
#ifndef MASTER_SPI_BAUD
#define MASTER_SPI_BAUD         4000000
#endif

/* One short status line per second.  The 115200 LOG is not the data path;
   keep it minimal during stress tests. */
#ifndef MASTER_STAT_PERIOD_MS
#define MASTER_STAT_PERIOD_MS   1000
#endif

/* Default OFF: per-frame data lines flood the 115200 log and steal task
   time.  Set to 1 only for bring-up/debug. */
#ifndef MASTER_LOG_DATA
#define MASTER_LOG_DATA         0
#endif

static uint8_t  m_task_id;

static hal_spi_t m_spi =
{
    .spi_index = SPI0,
};

static uint8_t  m_tx[MASTER_FRAME_SIZE];
static uint8_t  m_rx[MASTER_FRAME_SIZE];

static uint8_t  m_seq;
static uint32_t m_frames;
static uint32_t m_errors;
static uint8_t  m_ble_up;
static uint8_t  m_slave_busy;
static uint8_t  m_last_flags;

static uint32_t m_tx_bytes;         /* payload sent to the slave   */
static uint32_t m_rx_bytes;         /* payload received from slave */
static uint32_t m_last_stat_ms;
static uint32_t m_last_tx_bytes;
static uint32_t m_last_rx_bytes;

static volatile bool m_rx_done;

/*==========================================================================
 * DMA transfer (CH1 TX / CH2 RX), continuous CS for the whole frame
 *==========================================================================*/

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

static void master_dma_tx_done(DMA_CH_t ch)
{
    (void)ch;
}

static void master_dma_rx_done(DMA_CH_t ch)
{
    (void)ch;
    m_rx_done = true;
}

static int master_start_dma(void)
{
    DMA_CH_CFG_t cfg;
    AP_SSI_TypeDef* S = AP_SPI0;

    m_rx_done = false;

    (void)hal_dma_stop_channel(MASTER_DMA_TX_CH);
    (void)hal_dma_stop_channel(MASTER_DMA_RX_CH);
    S->DMACR = 0;

    /* TX: memory -> SPI TX FIFO */
    cfg.transf_size  = MASTER_FRAME_SIZE;
    cfg.sinc         = DMA_INC_INC;
    cfg.src_tr_width = DMA_WIDTH_BYTE;
    cfg.src_msize    = DMA_BSIZE_1;
    cfg.src_addr     = (uint32_t)m_tx;
    cfg.dinc         = DMA_INC_NCHG;
    cfg.dst_tr_width = DMA_WIDTH_BYTE;
    cfg.dst_msize    = DMA_BSIZE_1;
    cfg.dst_addr     = (uint32_t)&(S->DataReg);
    cfg.enable_int   = TRUE;

    if (dma_config_retry(MASTER_DMA_TX_CH, &cfg) != PPlus_SUCCESS ||
        hal_dma_start_channel(MASTER_DMA_TX_CH) != PPlus_SUCCESS)
    {
        return PPlus_ERR_FATAL;
    }

    /* RX: SPI RX FIFO -> memory */
    cfg.sinc         = DMA_INC_NCHG;
    cfg.src_tr_width = DMA_WIDTH_BYTE;
    cfg.src_msize    = DMA_BSIZE_1;
    cfg.src_addr     = (uint32_t)&(S->DataReg);
    cfg.dinc         = DMA_INC_INC;
    cfg.dst_tr_width = DMA_WIDTH_BYTE;
    cfg.dst_msize    = DMA_BSIZE_1;
    cfg.dst_addr     = (uint32_t)m_rx;
    cfg.enable_int   = TRUE;

    if (dma_config_retry(MASTER_DMA_RX_CH, &cfg) != PPlus_SUCCESS ||
        hal_dma_start_channel(MASTER_DMA_RX_CH) != PPlus_SUCCESS)
    {
        (void)hal_dma_stop_channel(MASTER_DMA_TX_CH);
        return PPlus_ERR_FATAL;
    }

    S->DMATDLR = 0;
    S->DMARDLR = 0;
    S->DMACR   = 0x03;

    return PPlus_SUCCESS;
}

/*==========================================================================
 * Frame builder
 *==========================================================================*/

static void master_build_frame(uint8_t with_payload)
{
    uint16_t len = 0;

    memset(m_tx, 0, sizeof(m_tx));

    m_tx[0] = MASTER_MAGIC;
    m_tx[2] = m_seq++;

    if (with_payload)
    {
        len = MASTER_PAYLOAD_LEN;

        if (len > MASTER_PAYLOAD_MAX)
        {
            len = MASTER_PAYLOAD_MAX;
        }

        m_tx[1] = MASTER_FLAG_HOST_VALID;
        m_tx[3] = (uint8_t)len;

        memcpy(&m_tx[4], "MASTER", 6);
        m_tx[10] = (uint8_t)('0' + (m_seq % 10));
        m_tx[11] = '\n';

        for (uint16_t i = 8; i < len; i++)
        {
            m_tx[4 + i] = (uint8_t)(m_seq + i);
        }
    }
}

/*==========================================================================
 * One SPI transaction
 *==========================================================================*/

static void master_maybe_report(void)
{
    uint32_t now = osal_GetSystemClock();
    uint32_t dt;
    uint32_t txd;
    uint32_t rxd;

    if ((now - m_last_stat_ms) < MASTER_STAT_PERIOD_MS)
    {
        return;
    }

    dt  = now - m_last_stat_ms;
    txd = m_tx_bytes - m_last_tx_bytes;
    rxd = m_rx_bytes - m_last_rx_bytes;

    LOG("[SPI] frm=%d err=%d tx=%dB/s rx=%dB/s ble=%d busy=%d\n",
        (int)m_frames, (int)m_errors,
        (int)(dt ? (uint32_t)(((unsigned long long)txd * 1000u) / dt) : 0u),
        (int)(dt ? (uint32_t)(((unsigned long long)rxd * 1000u) / dt) : 0u),
        m_ble_up, m_slave_busy);

    m_last_stat_ms  = now;
    m_last_tx_bytes = m_tx_bytes;
    m_last_rx_bytes = m_rx_bytes;
}

static void master_do_frame(void)
{
    int      ret;
    uint16_t dlen;
    uint8_t  flags;
    uint32_t start_ms;

    master_maybe_report();

#if MASTER_USE_READY
    /* Do not start a frame while the slave is processing/re-arming. */
    if (hal_gpio_read(MASTER_READY_PIN) == 0)
    {
        return;
    }
#endif

    /* No READY/BUSY GPIOs: use the previous MISO header's RX_BUSY flag and
       a fixed frame period that is much longer than the slave re-arm time. */
    m_slave_busy = (m_last_flags & 0x01) ? 1 : 0;

    master_build_frame(MASTER_TX_ENABLE &&
                       (m_frames % MASTER_SEND_EVERY) == 0 &&
                       !m_slave_busy);

    ret = master_start_dma();

    if (ret != PPlus_SUCCESS)
    {
        m_errors++;

        if ((m_errors % 10) == 1)
        {
            LOG("[SPI] dma start error %d\n", ret);
        }
        return;
    }

    /* Wait for the RX DMA terminal count.  At 4 MHz a frame takes ~0.5 ms. */
    start_ms = osal_GetSystemClock();

    while (!m_rx_done &&
           (osal_GetSystemClock() - start_ms) < MASTER_XFER_TIMEOUT_MS)
    {
    }

    AP_SPI0->DMACR = 0;
    (void)hal_dma_stop_channel(MASTER_DMA_TX_CH);
    (void)hal_dma_stop_channel(MASTER_DMA_RX_CH);

    if (!m_rx_done)
    {
        m_errors++;

        if ((m_errors % 10) == 1)
        {
            LOG("[SPI] dma timeout\n");
        }
        return;
    }

    m_frames++;
    m_tx_bytes += m_tx[3];

    if (m_rx[0] != MASTER_MAGIC)
    {
        m_errors++;
        return;
    }

    flags    = m_rx[1];
    dlen     = m_rx[3];
    m_ble_up = (flags & 0x08) ? 1 : 0;
    m_last_flags = flags;

    if (dlen > MASTER_PAYLOAD_MAX)
    {
        m_errors++;
        dlen = 0;
    }

    m_rx_bytes += dlen;

    /* Print only when the slave actually has data for us (phone -> slave),
       plus a periodic status line.  Avoid flooding the 115200 log. */
#if MASTER_LOG_DATA
    if (dlen > 0)
    {
        uint16_t n = dlen;

        if (n > 16)
        {
            n = 16;
        }

        LOG("[SPI] dev seq=%d fl=%02X len=%d data=", m_rx[2], flags, dlen);

        for (uint16_t i = 0; i < n; i++)
        {
            LOG("%02X", m_rx[4 + i]);
        }

        LOG("%s\n", (dlen > n) ? "..." : "");
    }
#else
    (void)flags;
#endif
}

/*==========================================================================
 * OSAL task
 *==========================================================================*/

void DMA_Demo_Init(uint8 task_id)
{
    spi_Cfg_t cfg =
    {
        .sclk_pin    = GPIO_P23,
        .ssn_pin     = GPIO_P24,
        .MOSI        = GPIO_P31,
        .MISO        = GPIO_P20,
        .baudrate    = MASTER_SPI_BAUD,  /* 2 MHz default, mode 0, 8 bit */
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

    int ret;
    HAL_DMA_t hd;

    m_task_id = task_id;

#if MASTER_USE_READY
    /* P32 READY input from the slave. */
    (void)hal_gpio_pin_init(MASTER_READY_PIN, GPIO_INPUT);
#endif

    (void)hal_spi_init(SPI0);
    ret = hal_spi_bus_init(&m_spi, cfg);

    if (ret == PPlus_SUCCESS)
    {
        if (hal_dma_init() != PPlus_SUCCESS)
        {
            ret = PPlus_ERR_FATAL;
        }
        else
        {
            hd.dma_channel = MASTER_DMA_TX_CH;
            hd.evt_handler = master_dma_tx_done;
            (void)hal_dma_init_channel(hd);

            hd.dma_channel = MASTER_DMA_RX_CH;
            hd.evt_handler = master_dma_rx_done;
            (void)hal_dma_init_channel(hd);
        }
    }

    LOG("\n[SPI-M] master test start, init=%d, %d MHz mode0, frame %d B\n",
        ret, MASTER_SPI_BAUD / 1000000, MASTER_FRAME_SIZE);
    LOG("[SPI-M] P23=SCK P24=SSN P31=MOSI P20=MISO P32=READY(in); "
        "%d ms period, TX=%d\n", MASTER_FRAME_PERIOD_MS, MASTER_TX_ENABLE);

    if (ret != PPlus_SUCCESS)
    {
        return;
    }

    m_last_stat_ms  = osal_GetSystemClock();
    m_last_tx_bytes = 0;
    m_last_rx_bytes = 0;

    osal_start_timerEx(m_task_id, MASTER_FRAME_EVT, 200);
}

uint16 DMA_ProcessEvent(uint8 task_id, uint16 events)
{
    (void)task_id;

    if (events & MASTER_FRAME_EVT)
    {
        master_do_frame();
        osal_start_timerEx(m_task_id, MASTER_FRAME_EVT,
                           MASTER_FRAME_PERIOD_MS);
        return (events ^ MASTER_FRAME_EVT);
    }

    return 0;
}

/*********************************************************************
*********************************************************************/
