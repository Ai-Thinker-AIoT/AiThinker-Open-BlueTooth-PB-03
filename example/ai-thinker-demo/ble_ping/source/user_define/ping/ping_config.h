/**************************************************************************************************
    @file     ping_config.h
    @brief    BLE ping latency demo — build-time configuration.

    Two PB-03 boards run the same firmware.  One board is the responder
    (peripheral, advertises), the other is the pinger (central, scans).  The
    role can be selected at run time with "AT+ROLE=0|1"; the default at boot
    is BLE_PING_BOOT_ROLE below.

    Design: all build-time knobs live here; no SDK source is modified.
**************************************************************************************************/

#ifndef __PING_CONFIG_H__
#define __PING_CONFIG_H__

#ifdef __cplusplus
extern "C" {
#endif

/*==========================================================================
 * Demo identity
 *==========================================================================*/

/* Advertising name used by the pinger to find the responder.  Keep both
   boards running the same firmware so this string is identical. */
#define PING_DEVICE_NAME                "AI-PING"
#define PING_DEVICE_NAME_LEN            7

/*==========================================================================
 * Ping packet
 *
 *   byte 0..1 : magic 0xA5 0x5A
 *   byte 2..3 : sequence number (little endian)
 *   byte 4    : flags (bit0 = responder should echo)
 *   byte 5..N : optional fill pattern (realistic payload size)
 *==========================================================================*/

#define PING_MAGIC0                     0xA5
#define PING_MAGIC1                     0x5A
#define PING_HDR_LEN                    5
#define PING_MIN_LEN                    PING_HDR_LEN
#define PING_MAX_LEN                    244         /* ATT MTU 247 - 3 */
#define PING_DEFAULT_LEN                8
#define PING_FLAG_ECHO                  0x01

/*==========================================================================
 * Roles
 *==========================================================================*/

#define PING_ROLE_RESPONDER             0           /* peripheral, advertises */
#define PING_ROLE_PINGER                1           /* central, scans/connects */

/* Boot role.  A single hex image works for both boards: leave the responder
   at the default and send "AT+ROLE=1" to the pinger after boot. */
#ifndef BLE_PING_BOOT_ROLE
#define BLE_PING_BOOT_ROLE              PING_ROLE_RESPONDER
#endif

/*==========================================================================
 * Run defaults
 *==========================================================================*/

#define PING_DEF_COUNT                  100
#define PING_DEF_INTERVAL_MS            200
#define PING_DEF_TIMEOUT_MS             1000        /* reply timeout */
#define PING_START_DELAY_MS             1200        /* after +PING:READY (CCCD/DLE) */

/* Modes */
#define PING_MODE_NOTIFY                0           /* WriteNoRsp + Notify */
#define PING_MODE_ATT_ACK               1           /* WriteReq + ATT response */

/*==========================================================================
 * Statistics
 *==========================================================================*/

/* Raw RTT ring entries.  128 entries (1 KB) cover the default 100-ping run;
   a longer run keeps only the newest samples.  The histogram below keeps the
   full-run statistics. */
#define PING_SAMPLE_MAX                 128
#define PING_HIST_BIN_US                500         /* 0.5 ms per bin */
#define PING_HIST_BINS                  400         /* 0..200 ms */

/*==========================================================================
 * Link tuning
 *==========================================================================*/

#ifndef PING_AUTO_DLE
#define PING_AUTO_DLE                   1           /* responder requests 251 */
#endif
#define PING_AUTO_DLE_DELAY_MS          300
#define PING_AUTO_DLE_RETRY_MS          20
#define PING_AUTO_DLE_MAX_RETRY         25

/*==========================================================================
 * OSAL event bits (multiRole application task)
 *
 * multi_role.h uses 0x0001/0x0002/0x0004/0x0020/0x1000/0x2000/0x4000;
 * these bits are free.
 *==========================================================================*/

#define PING_EVT_CMD                    0x0010
#define PING_EVT_TX                     0x0040
#define PING_EVT_TIMEOUT                0x0080
#define PING_EVT_DUMP                   0x0100
#define PING_EVT_SETTLE                 0x0200
#define PING_EVT_START                  0x0400
#define PING_EVT_DLE                    0x0800

#ifdef __cplusplus
}
#endif

#endif /* __PING_CONFIG_H__ */
