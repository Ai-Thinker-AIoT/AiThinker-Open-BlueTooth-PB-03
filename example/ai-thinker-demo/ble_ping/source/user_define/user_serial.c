/**************************************************************************************************
    @file     user_serial.c
    @brief    User-defined serial port implementation.
              Provides initialization for LOG UART and AT UART using the
              SDK's hal_uart_init() API without modifying any SDK source files.

              AT UART TX has two selectable engines:
                - AT mode (default): SDK interrupt-driven tx_buf mechanism
                    send() → copy into tx_buf → fill FIFO → enable THRE IRQ
                    ISR    → more data?   → feed FIFO → done? → TX_COMPLETED
                - Transparent mode  : DMA ring buffer (user_uart_dma.c)
                    send() → copy into ring → GPDMA CH0 → UART1 THR
              user_uart_dma.c decides which engine owns the port; this file
              only routes the send call.

    Architecture:
      - LOG UART (UART0) → P32(TX) / P33(RX) @ 1M baud
      - AT  UART (UART1) → P9(TX)  / P10(RX) @ 1000000 baud (interrupt TX)
**************************************************************************************************/

#include "user_serial.h"
#include "user_uart_dma.h"
#include "error.h"
#include "mcu.h"
#include <string.h>

/*==========================================================================
 * Local Variables
 *==========================================================================*/

/* AT UART TX — interrupt-driven, SDK manages ISR chaining */
static uint8_t  m_at_tx_buf[USER_AT_TX_BUF_SIZE];

/*==========================================================================
 * LOG UART
 *==========================================================================*/

void user_log_uart_init(void)
{
    uart_Cfg_t cfg =
    {
        .tx_pin     = USER_LOG_UART_TX_PIN,
        .rx_pin     = USER_LOG_UART_RX_PIN,
        .rts_pin    = GPIO_DUMMY,
        .cts_pin    = GPIO_DUMMY,
        .baudrate   = USER_LOG_UART_BAUD,
        .use_fifo   = TRUE,
        .hw_fwctrl  = FALSE,
        .use_tx_buf = FALSE,
        .parity     = FALSE,
        .evt_handler = NULL,
    };

    hal_uart_init(cfg, USER_LOG_UART_INDEX);
}

/*==========================================================================
 * AT UART — Public API
 *==========================================================================*/

void user_at_uart_init(uart_Hdl_t rx_handler)
{
    uart_Cfg_t cfg =
    {
        .tx_pin     = USER_AT_UART_TX_PIN,
        .rx_pin     = USER_AT_UART_RX_PIN,
        .rts_pin    = GPIO_DUMMY,
        .cts_pin    = GPIO_DUMMY,
        .baudrate   = USER_AT_UART_BAUD,
        .use_fifo   = TRUE,
        .hw_fwctrl  = FALSE,
        .use_tx_buf = TRUE,
        .parity     = FALSE,
        .evt_handler = rx_handler,
    };

    hal_uart_init(cfg, USER_AT_UART_INDEX);
    hal_uart_set_tx_buf(USER_AT_UART_INDEX, m_at_tx_buf,
                        sizeof(m_at_tx_buf));

    /* Prepare the DMA engine used while transparent mode is active.  If the
       DMA controller cannot be initialized the module silently keeps using
       the interrupt-driven tx_buf engine above. */
    user_uart_dma_init();
}

int user_at_uart_send(uint8_t* data, uint16_t len)
{
    int ret;

    if (data == NULL || len == 0)
        return PPlus_ERR_INVALID_PARAM;

    if (user_uart_dma_handles_tx())
    {
        /* Transparent mode: DMA ring buffer. */
        ret = user_uart_dma_send(data, len);

        /* Ownership may have been handed back to the interrupt engine
           between the check and the enqueue — fall back instead of
           dropping the data. */
        if (ret == PPlus_ERR_INVALID_STATE)
            ret = hal_uart_send_buff(USER_AT_UART_INDEX, data, len);
    }
    else
    {
        /* AT mode: SDK interrupt-driven tx_buf engine. */
        ret = hal_uart_send_buff(USER_AT_UART_INDEX, data, len);
    }

    /* Map SDK error codes to our API semantics */
    if (ret == PPlus_ERR_NO_MEM)
        return PPlus_ERR_BUSY;

    return ret;
}

int user_at_uart_send_string(const char* str)
{
    if (str == NULL)
        return PPlus_ERR_INVALID_PARAM;

    return user_at_uart_send((uint8_t*)str, (uint16_t)strlen(str));
}
