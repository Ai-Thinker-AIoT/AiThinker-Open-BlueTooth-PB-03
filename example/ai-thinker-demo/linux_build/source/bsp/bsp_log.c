/**************************************************************************************************
 * @file    bsp_log.c
 * @brief   Debug UART log initialization wrapper.
 **************************************************************************************************/

#include "bsp_log.h"
#include "board_config.h"
#include "log.h"

void bsp_log_init(void)
{
    uart_Cfg_t cfg = {
        .tx_pin         = BOARD_LOG_UART_TX_PIN,
        .rx_pin         = BOARD_LOG_UART_RX_PIN,
        .rts_pin        = GPIO_DUMMY,
        .cts_pin        = GPIO_DUMMY,
        .baudrate       = BOARD_LOG_UART_BAUD,
        .use_fifo       = TRUE,
        .hw_fwctrl      = FALSE,
        .use_tx_buf     = FALSE,
        .parity         = FALSE,
        .evt_handler    = NULL,
    };

    hal_uart_init(cfg, BOARD_LOG_UART_INDEX);
}
