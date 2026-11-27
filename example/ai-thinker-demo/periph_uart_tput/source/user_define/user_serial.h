/**************************************************************************************************
    @file     user_serial.h
    @brief    User-defined serial port configuration and initialization
              - LOG UART:  UART0, P32(TX) / P33(RX), 1M baud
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
#define USER_LOG_UART_TX_PIN        P32
#define USER_LOG_UART_RX_PIN        P33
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
 * Only used by the SDK interrupt engine in AT mode (short responses and
 * 64-byte +DATA hex chunks); transparent-mode downlink uses the DMA ring
 * (user_uart_dma.h).  512 bytes is ample and leaves RAM for the 4 KB ring.
 *==========================================================================*/
#define USER_AT_TX_BUF_SIZE         512

/*==========================================================================
 * Function Declarations
 *==========================================================================*/

/**
 * @brief Initialize the LOG UART (UART0) with configured pins and baud rate.
 *        After calling this, LOG() / dbg_printf() output goes to P32/P33.
 */
void user_log_uart_init(void);

/**
 * @brief Initialize the AT UART (UART1) with configured pins and baud rate.
 *        AT mode uses the interrupt-driven SDK tx_buf engine; the DMA engine
 *        (user_uart_dma.c) is prepared for transparent mode.
 * @param rx_handler  Callback for received AT command data.
 */
void user_at_uart_init(uart_Hdl_t rx_handler);

/**
 * @brief Send data over the AT UART. Non-blocking: copies data into the
 *        active TX buffer (SDK tx_buf in AT mode, DMA ring in transparent
 *        mode) and returns immediately.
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
