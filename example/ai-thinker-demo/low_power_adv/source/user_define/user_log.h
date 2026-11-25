/**************************************************************************************************
    @file     user_log.h
    @brief    Local LOG UART initialization for the low_power_adv demo.

              The SDK's dbg_printf_init() hard-codes 115200 baud.  This demo
              uses 1000000 baud on UART0 (P9 = TX, P10 = RX) and initializes it
              here so components/driver/log/my_printf.c stays untouched.
**************************************************************************************************/

#ifndef __USER_LOG_H__
#define __USER_LOG_H__

#ifdef __cplusplus
extern "C" {
#endif

void user_log_uart_init(void);

#ifdef __cplusplus
}
#endif

#endif /* __USER_LOG_H__ */
