/**************************************************************************************************
 * @file    board_config.h
 * @brief   Centralized hardware / board configuration for PB-03 (PHY6222 / PHY6252).
 *
 * All pin assignments, UART baud rates, clock selections, RF TX power, and
 * watchdog settings are isolated here so no driver or business module hardcodes
 * board-specific values.
 **************************************************************************************************/

#ifndef LINUX_BUILD_BOARD_CONFIG_H
#define LINUX_BUILD_BOARD_CONFIG_H

#include "gpio.h"
#include "clock.h"
#include "uart.h"
#include "watchdog.h"
#include "rf_phy_driver.h"

/*===========================================================================
 * System Clocks & Watchdog
 *===========================================================================*/
#define BOARD_SYS_CLK               SYS_CLK_XTAL_16M
#define BOARD_CLK_32K               CLK_32K_RCOSC
#define BOARD_WDT_TIMEOUT           WDG_2S

/*===========================================================================
 * RF Configuration
 *===========================================================================*/
#define BOARD_RF_TX_POWER           RF_PHY_TX_POWER_N2DBM
#define BOARD_RF_TX_POWER_DBM       (-2)
#define BOARD_RF_PKT_FMT            PKT_FMT_BLE1M
#define BOARD_RF_FREQ_OFFSET        RF_PHY_FREQ_FOFF_00KHZ
#define BOARD_XTAL16M_CAP           0x09
#define BOARD_XTAL16M_CURRENT       0x03

/*===========================================================================
 * Debug Log UART (UART0)
 *===========================================================================*/
#define BOARD_LOG_UART_INDEX        UART0
#define BOARD_LOG_UART_TX_PIN       P9
#define BOARD_LOG_UART_RX_PIN       P10
#define BOARD_LOG_UART_BAUD         115200

/*===========================================================================
 * Direct Test Mode (DTM) Entry Pin
 * Pull P20 HIGH at power-on to enter RF direct test mode (matches SDK default).
 *===========================================================================*/
#define BOARD_DTM_DETECT_PIN        P20

#endif /* LINUX_BUILD_BOARD_CONFIG_H */
