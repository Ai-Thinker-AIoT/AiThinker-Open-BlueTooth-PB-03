/**************************************************************************************************
    @file     spi_bridge.h
    @brief    BLE UART service <-> SPI slave bridge.

    Data paths:

      phone --(Char1 write)--> uart_service RX cb --> 4 KB TX ring
                                                       |
                                                       v
                                     SPI0 slave MISO frame (244 B max)

      SPI0 slave MOSI frame (244 B max) --> 4 KB RX ring --> UartService_SendNotify()

    The SPI side is always master-driven (external MCU).  The device exposes
    READY/DATA/BUSY GPIOs so the master never clocks while a frame is being
    processed and can pause when the RX ring is high.

    Design: all code in user_define; no SDK source is modified.
**************************************************************************************************/

#ifndef __SPI_BRIDGE_H__
#define __SPI_BRIDGE_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "types.h"

/* Rings.  Power of two, index-masked.
   4 KB: one 8-packet BLE event is 8 x 244 = 1952 B, so 2 KB left no margin. */
#ifndef SPI_BRIDGE_TX_RING_SIZE
#define SPI_BRIDGE_TX_RING_SIZE     4096    /* phone -> SPI host */
#endif
#ifndef SPI_BRIDGE_RX_RING_SIZE
#define SPI_BRIDGE_RX_RING_SIZE     4096    /* SPI host -> phone */
#endif

/* RX ring high watermark: assert BUSY above this, release below LOW. */
#define SPI_BRIDGE_RX_HIGH_WM       (SPI_BRIDGE_RX_RING_SIZE - 512)
#define SPI_BRIDGE_RX_LOW_WM        (SPI_BRIDGE_RX_RING_SIZE / 4)

/* Retry delay when the BLE stack reports blePending. */
#define SPI_BRIDGE_RETRY_MS         5

/*==========================================================================
 * Public API
 *==========================================================================*/

/**
 * @brief Initialise the bridge: rings, BLE service RX callback, app_event
 *        subscription and the SPI slave.  Call once after
 *        UartService_AddService().  Returns 0 on success.
 */
int  spi_bridge_init(uint8_t task_id);

/**
 * @brief Handle SPI_SLAVE_EVT: process the SPI frame and drain SPI->BLE.
 *        Call from the application task.
 */
uint16_t spi_bridge_process_event(uint16_t events);

/** Enable/disable bridging.  Disabled frames are discarded (counted). */
void spi_bridge_set_enabled(bool enable);
bool spi_bridge_enabled(void);

/*==========================================================================
 * Diagnostics
 *==========================================================================*/

uint32_t spi_bridge_ul_bytes(void);      /* notified to the phone          */
uint32_t spi_bridge_ul_drops(void);      /* notify failed / no link        */
uint32_t spi_bridge_retries(void);       /* blePending backpressure        */
uint32_t spi_bridge_tx_drops(void);      /* phone->SPI ring full           */
uint32_t spi_bridge_rx_drops(void);      /* SPI->phone ring full           */
uint16_t spi_bridge_tx_used(void);       /* phone->SPI ring occupancy      */
uint16_t spi_bridge_rx_used(void);       /* SPI->phone ring occupancy      */
bool     spi_bridge_is_connected(void);
void     spi_bridge_reset_stats(void);

#ifdef __cplusplus
}
#endif

#endif /* __SPI_BRIDGE_H__ */
