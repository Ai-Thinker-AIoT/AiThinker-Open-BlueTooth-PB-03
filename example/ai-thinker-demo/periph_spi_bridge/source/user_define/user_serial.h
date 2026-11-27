/**************************************************************************************************
    @file     user_serial.h
    @brief    User-defined serial port configuration and initialization
              - LOG UART:  DISABLED in this demo (DEBUG_INFO=0; P32 is SPI READY)
              - AT  UART:  UART1, P9(TX)  / P10(RX), 1000000 baud

    Design principle: Low coupling, high cohesion.
    All serial port pin/baud definitions are centralized here.
    No SDK core files are modified — only hal_uart_init() API is used.
**************************************************************************************************/

#ifndef __USER_SERIAL_H__
#define __USER_SERIAL_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "uart.h"
#include "gpio.h"

/*==========================================================================
 * LOG UART Configuration (UART0)
 *==========================================================================*/
#define USER_LOG_UART_INDEX         UART0
/* LOG is disabled (DEBUG_INFO=0) and P32 is the SPI READY output.  Both pins
   are dummy so an accidental user_log_uart_init() cannot steal P32. */
#define USER_LOG_UART_TX_PIN        GPIO_DUMMY
/* P33 is used as SPI MISO on this demo; LOG is TX-only. */
#define USER_LOG_UART_RX_PIN        GPIO_DUMMY
#define USER_LOG_UART_BAUD          1000000     /* 1M baud */

/*==========================================================================
 * AT UART Configuration (UART1)
 *
 * Baud 1000000: the UART clock is pclk/16 = 3 MHz with an integer divider,
 * so 921600 is not representable (would be ~7% off → bit errors).  1000000
 * divides the 3 MHz clock exactly (dll=3).  Host terminal must match.
 *==========================================================================*/
#define USER_AT_UART_INDEX          UART1
#define USER_AT_UART_TX_PIN         P9
#define USER_AT_UART_RX_PIN         P10
#define USER_AT_UART_BAUD           1000000
    
/*==========================================================================
 * AT UART Interrupt TX Buffer
 *
 * The AT UART is control/log only in this demo (bulk data goes over SPI),
 * so the SDK interrupt-driven tx_buf engine is always used.
 *==========================================================================*/
#define USER_AT_TX_BUF_SIZE         512

/*==========================================================================
 * Function Declarations
 *==========================================================================*/

/**
 * @brief Initialize the LOG UART (UART0) with configured pins and baud rate.
 *        NOT called in periph_spi_bridge: LOG is disabled and P32 is READY.
 */
void user_log_uart_init(void);

/**
 * @brief Initialize the AT UART (UART1) with configured pins and baud rate.
 *        Control/log only; the SDK interrupt-driven tx_buf engine is used.
 * @param rx_handler  Callback for received AT command data.
 */
void user_at_uart_init(uart_Hdl_t rx_handler);

/**
 * @brief Send data over the AT UART. Non-blocking: copies data into the
 *        SDK tx_buf and returns immediately.
 *
 * @param data  Data buffer to send (can be reused immediately after return).
 * @param len   Length of data in bytes.
 * @return PPlus_SUCCESS on success, PPlus_ERR_BUSY if the TX buffer is full.
 */
int user_at_uart_send(uint8_t* data, uint16_t len);

/**
 * @brief Send a null-terminated string over the AT UART. Non-blocking.
 */
int user_at_uart_send_string(const char* str);

#ifdef __cplusplus
}
#endif

#endif /* __USER_SERIAL_H__ */
