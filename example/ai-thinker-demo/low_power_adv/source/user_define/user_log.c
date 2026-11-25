/**************************************************************************************************
    @file     user_log.c
    @brief    LOG UART0 (P9/P10) at 1000000 baud for the low_power_adv demo.

              LOG() / dbg_printf() still use UART0 internally; only the UART
              hardware configuration (baud rate) is done here.
**************************************************************************************************/

#include "user_log.h"
#include "uart.h"
#include "gpio.h"

#define USER_LOG_UART_INDEX         UART0
#define USER_LOG_UART_TX_PIN        P9
#define USER_LOG_UART_RX_PIN        P10
#define USER_LOG_UART_BAUD          1000000

void user_log_uart_init(void)
{
    uart_Cfg_t cfg =
    {
        .tx_pin = USER_LOG_UART_TX_PIN,
        .rx_pin = USER_LOG_UART_RX_PIN,
        .rts_pin = GPIO_DUMMY,
        .cts_pin = GPIO_DUMMY,
        .baudrate = USER_LOG_UART_BAUD,
        .use_fifo = TRUE,
        .hw_fwctrl = FALSE,
        .use_tx_buf = FALSE,
        .parity     = FALSE,
        .evt_handler = NULL,
    };

    (void)hal_uart_init(cfg, USER_LOG_UART_INDEX);
}
