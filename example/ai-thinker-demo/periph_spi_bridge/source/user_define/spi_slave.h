/**************************************************************************************************
    @file     spi_slave.h
    @brief    SPI0 slave, fixed-frame streaming for the BLE <-> SPI bridge.

    Wiring for the AI-Thinker PB-03F-Kit (PB-03F-Ku module).

    Crystal area: P15/P16/P17 (P16=XTALI, P17=XTALO) must not carry any
    signal.  P25/P26/P27 are not brought out; P7/P11/P18 are the RGB LED,
    P34 the white LED, P0 the yellow LED, P15 the Restore key, P2/P3 SWD,
    P9/P10 the USB-UART.

        P23  SCK   <- master
        P24  SSN   <- master (must go high between frames)
        P31  MOSI  <- master -> device
        P20  MISO  -> device -> master
        P32  READY -> device has armed the next frame (master waits)

    READY is on P32 (away from the P15/P16/P17 crystal area).  The slave LOG
    UART is disabled (DEBUG_INFO=0), so P32 is free.  There is no DATA/BUSY
    pin; the MISO header still carries RX_BUSY/TX_DATA/BLE_UP.

    NOTE: spi_Cfg_t.MOSI/.MISO are named from the MASTER point of view.  In
    slave mode the driver maps .MOSI to the physical MISO pin and .MISO to the
    physical MOSI pin, so spi_slave.c swaps the two values on purpose.

        bit0 RX busy       -> master sends a len=0 poll frame next time
        bit1 TX data       -> device has payload in this frame
        bit3 BLE up        -> BLE link is connected

    Frame format, identical in both directions, 248 bytes fixed:

        byte 0   magic 0xA5
        byte 1   flags  (MISO: bit0 RX busy, bit1 TX data, bit3 BLE up;
                         MOSI: bit2 host frame valid)
        byte 2   sequence number (increments per frame)
        byte 3   payload length 0..244
        byte 4.. payload (244 max, zero padded)

    Every SSN-low cycle must clock exactly 248 bytes.  The device arms a
    frame (READY high), the master waits for READY, clocks one frame, then
    READY drops while the device processes it and re-arms.  This eliminates
    RX FIFO overrun / TX underrun without a handshake inside the frame.

    DMA: CH1 = memory -> SPI TX FIFO, CH2 = SPI RX FIFO -> memory.
    CH1/CH2 support 255 bytes per transfer, so 248 fits exactly.

    Design: no SDK source modification; uses the public spi/dma/gpio APIs.
**************************************************************************************************/

#ifndef __SPI_SLAVE_H__
#define __SPI_SLAVE_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "types.h"
#include "gpio.h"

/* Task event raised after the DMA RX ISR has serviced a frame.  The app
   uses it only to drain SPI->BLE notifications / retry blePending. */
#define SPI_SLAVE_EVT               0x2000

/* Fixed frame geometry. */
#define SPI_SLAVE_FRAME_SIZE        248
#define SPI_SLAVE_PAYLOAD_SIZE      (SPI_SLAVE_FRAME_SIZE - 4)   /* 244 */
#define SPI_SLAVE_MAGIC             0xA5

/* Flags in the 4-byte header. */
#define SPI_SLAVE_FLAG_RX_BUSY      0x01    /* MISO: device RX ring high   */
#define SPI_SLAVE_FLAG_TX_DATA      0x02    /* MISO: device has TX data    */
#define SPI_SLAVE_FLAG_HOST_VALID   0x04    /* MOSI: host payload is valid */
#define SPI_SLAVE_FLAG_BLE_UP       0x08    /* MISO: BLE link is connected */

/* Status pin: high when the next frame is armed. */
#define SPI_SLAVE_READY_PIN         GPIO_P32

/*==========================================================================
 * Data-plane callbacks provided by spi_bridge.c
 *==========================================================================*/

typedef struct
{
    /* Copy up to max bytes from the BLE->SPI ring without consuming them.
       Returns the number of bytes copied (<= max). */
    uint16_t (*tx_peek)(uint8_t* dst, uint16_t max);

    /* Consume n bytes previously peeked; called after the frame carrying
       them has been clocked out by the master. */
    void     (*tx_consume)(uint16_t n);

    /* Push an SPI->BLE payload (valid only during the call). */
    void     (*rx_push)(const uint8_t* data, uint16_t len);

    /* TRUE when the SPI->BLE ring is above the high watermark. */
    bool     (*rx_busy)(void);
} spi_slave_ops_t;

/*==========================================================================
 * Public API
 *==========================================================================*/

/**
 * @brief Initialise SPI0 slave mode, DMA CH1/CH2 and the status GPIOs,
 *        then arm the first frame.  Call once after hal_gpio_init().
 *
 * @return 0 on success, non-zero if the SPI/DMA setup failed.
 */
int  spi_slave_init(uint8_t task_id, const spi_slave_ops_t* ops);

/**
 * @brief Re-arm the next SPI frame (DMA config/start + READY high).
 *        P1 split: the DMA RX ISR parses/pushes/peeks, then the app task
 *        calls this from spi_bridge_process_event().  Keeping the re-arm
 *        outside hal_DMA_IRQHandler() avoids racing the DMA driver's own
 *        channel stop before the callback.
 */
void spi_slave_rearm(void);

/**
 * @brief TRUE while a frame is waiting to be serviced.
 */
bool spi_slave_frame_pending(void);

void spi_slave_set_data_ready(bool ready);
void spi_slave_set_busy(bool busy);
void spi_slave_set_ble_up(bool up);

/* Diagnostics. */
uint32_t spi_slave_frames(void);
uint32_t spi_slave_errors(void);
uint32_t spi_slave_rx_bytes(void);       /* host -> device payload bytes */
uint32_t spi_slave_tx_bytes(void);       /* device -> host payload bytes */
bool     spi_slave_is_armed(void);
void     spi_slave_reset_stats(void);

#ifdef __cplusplus
}
#endif

#endif /* __SPI_SLAVE_H__ */
