/**************************************************************************************************
    @file     user_uart_dma.h
    @brief    AT UART (UART1) TX DMA engine — used only while the module is in
              transparent (passthrough) mode.

    Why a separate engine:
              In normal AT mode the SDK's interrupt-driven tx_buf engine is
              perfectly fine (small responses, low CPU at 1000000 baud).  In
              transparent mode the downlink stream is continuous and must be
              pushed with as little CPU / ISR pressure as possible, so the
              UART is handed over to a RAM ring buffer driven by the GPDMA.

    Engine handover rules:
              - ISR -> DMA : only when the SDK engine reports idle
                             (hal_uart_get_tx_ready() == SUCCESS).  At that
                             point the software buffer is empty and the THR
                             FIFO has just gone empty, so the DMA can take
                             over without losing or reordering bytes.
              - DMA -> ISR : only when the ring is empty, no DMA is in flight
                             and the UART is completely idle (LSR.TEMT),
                             because hal_uart_send_buff() writes THR without
                             checking the FIFO level.  This check is lazy
                             (done on the next send), so no timer is needed.

    Data ordering:
              Sends that arrive while the handover is pending are queued in
              the DMA ring; everything already in the SDK buffer is sent
              first, so the byte order on the wire is always preserved.

    Constraints:
              - DMA channel CH0 (up to 2047 bytes per transfer).  CH3 is used
                by the flash write path (hal_flash_write_by_dma), CH1/CH2 by
                the SPI driver.
              - Data is copied into the ring, so callers may reuse their
                buffer as soon as the send function returns.
              - All API functions are safe to call from both task and ISR
                context.
**************************************************************************************************/

#ifndef __USER_UART_DMA_H__
#define __USER_UART_DMA_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "types.h"
#include "dma.h"

/*==========================================================================
 * Configuration
 *==========================================================================*/

/* DMA channel: CH0 supports 2047 bytes/transfer, CH1..CH3 only 255. */
#define USER_UART_DMA_CH            DMA_CH_0
#define USER_UART_DMA_MAX_XFER      2047

/* Must be a power of two (index masking).  The buffer lives in the 64 KB
 * SRAM region (ER_IROM1).  4 KB is ~50 ms of slack at the 81 kB/s produced
 * by 5 packets/event @15 ms, absorbing the transient CPU/DMA stall that
 * otherwise overflows the ring and silently drops a packet. */
#define USER_UART_DMA_RING_SIZE     4096

/*==========================================================================
 * Public API
 *==========================================================================*/

/**
 * @brief Initialize the DMA controller and reserve USER_UART_DMA_CH.
 *        Call once at boot, after hal_pwrmgr_init() and after the AT UART
 *        has been initialized.  On failure the module silently stays on the
 *        SDK interrupt engine.
 */
void user_uart_dma_init(void);

/**
 * @brief TRUE when the next send must go to the DMA ring (either the DMA
 *        already owns the port, or the handover is pending).
 */
bool user_uart_dma_handles_tx(void);

/**
 * @brief Request the TX engine.
 * @param enable  TRUE  = transparent mode, take over with DMA as soon as the
 *                        SDK engine is idle.
 *                FALSE = AT mode, hand back to the interrupt engine as soon
 *                        as the ring and the UART FIFO are empty.
 */
void user_uart_dma_enable(bool enable);

/**
 * @brief Queue data for transmission (copies into the ring buffer).
 * @return PPlus_SUCCESS, PPlus_ERR_NO_MEM if the ring is full,
 *         PPlus_ERR_INVALID_STATE if the caller should use the SDK engine.
 */
int user_uart_dma_send(const uint8_t* data, uint16_t len);

/**
 * @brief TX-complete hook from the UART event handler.  Finishes a pending
 *        handover to DMA.
 */
void user_uart_dma_on_tx_complete(void);

/**
 * @brief Bytes still queued (diagnostics only).
 */
uint16_t user_uart_dma_pending(void);

/**
 * @brief Diagnostics: number of sends rejected because the ring was full.
 *        A non-zero value means the UART could not drain the BLE stream.
 */
uint32_t user_uart_dma_ring_full_count(void);

/**
 * @brief TRUE once the DMA path has been declared unusable (repeated wedged
 *        transfers) and the module has fallen back to the SDK interrupt
 *        engine.  Transparent mode keeps working either way; this is only a
 *        bring-up diagnostic.
 */
bool user_uart_dma_is_faulted(void);

#ifdef __cplusplus
}
#endif

#endif /* __USER_UART_DMA_H__ */
