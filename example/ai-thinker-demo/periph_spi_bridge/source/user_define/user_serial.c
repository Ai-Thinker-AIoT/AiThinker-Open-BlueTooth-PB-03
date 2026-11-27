/**************************************************************************************************
    @file     user_serial.c
    @brief    User-defined serial port implementation.
              Provides initialization for LOG UART and AT UART using the
              SDK's hal_uart_init() API without modifying any SDK source files.

              AT UART TX uses the SDK interrupt-driven tx_buf engine only.
              Bulk data does not go through UART in this demo: it uses the
              SPI0 slave bridge (spi_slave.c / spi_bridge.c).

    Architecture:
      - LOG UART (UART0) is DISABLED in this demo (DEBUG_INFO=0); P32 is
        the SPI READY output.  Only the AT UART is used.
      - AT  UART (UART1) → P9(TX)  / P10(RX) @ 1000000 baud (control/log)
**************************************************************************************************/

#include "user_serial.h"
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
}

int user_at_uart_send(uint8_t* data, uint16_t len)
{
    int ret;

    if (data == NULL || len == 0)
        return PPlus_ERR_INVALID_PARAM;

    /* The AT UART is control/log only in this demo; bulk data goes over SPI.
       Use the SDK interrupt-driven tx_buf engine. */
    ret = hal_uart_send_buff(USER_AT_UART_INDEX, data, len);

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
