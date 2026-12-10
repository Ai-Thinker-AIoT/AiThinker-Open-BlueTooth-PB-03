/**************************************************************************************************
 * @file    app_config.h
 * @brief   Application-level BLE, OTA, and low-power configuration parameters.
 **************************************************************************************************/

#ifndef LINUX_BUILD_APP_CONFIG_H
#define LINUX_BUILD_APP_CONFIG_H

/*===========================================================================
 * Device Identity & Version Strings (Device Information Service 0x180A)
 *===========================================================================*/
#define APP_DEVICE_NAME             "AI-Linux-PB03"
#define APP_MODEL_NUMBER            "PB-03F"
#define APP_MANUFACTURER_NAME       "AI-Thinker"
#define APP_FIRMWARE_REV            "V1.0.0"
#define APP_HARDWARE_REV            "V1.0"
#define APP_SOFTWARE_REV            "SDK-V3.1.5"

/*===========================================================================
 * BLE Peripheral Advertising & Connection Parameters
 *===========================================================================*/
/* Advertising interval in 625 us units: 800 * 0.625 ms = 500 ms */
#define APP_ADV_INTERVAL_UNITS      800u

/* Connection interval in 1.25 ms units (24 = 30 ms, 800 = 1000 ms) */
#define APP_CONN_MIN_INTERVAL       24u
#define APP_CONN_MAX_INTERVAL       800u
#define APP_CONN_SLAVE_LATENCY      0u
/* Supervision timeout in 10 ms units (500 = 5000 ms) */
#define APP_CONN_SUPERVISION_TO     500u
#define APP_CONN_PARAM_UPDATE_EN    1u
#define APP_CONN_PAUSE_PERIPHERAL_S 6u

/* ATT MTU & PHY features */
#define APP_ATT_MTU_SIZE            247u
#define APP_ENABLE_2M_PHY           1u
#define APP_ENABLE_DLE              1u

/*===========================================================================
 * Custom User GATT Service (0xFFF0)
 *===========================================================================*/
#define APP_USER_SERV_UUID          0xFFF0u
#define APP_USER_RX_CHAR_UUID       0xFFF1u  /* Write / Write No Response */
#define APP_USER_TX_CHAR_UUID       0xFFF2u  /* Notify / Read */
#define APP_USER_CHAR_MAX_LEN       244u     /* Max payload within MTU 247 */

/*===========================================================================
 * Low-Power Default Policy
 * 1 = allow sleep by default (MOD_USR1 unlocked), 0 = keep awake
 *===========================================================================*/
#define APP_LOW_POWER_DEFAULT_ON    1u

/*===========================================================================
 * Event Bus Capacity
 *===========================================================================*/
#define APP_EVENT_MAX_HANDLERS      6u

#endif /* LINUX_BUILD_APP_CONFIG_H */
