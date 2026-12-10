/**************************************************************************************************
    @file     ping_at.h
    @brief    AT command handlers for the BLE ping latency demo.

    The handlers are entered from the AT UART RX callback (interrupt context),
    so they only parse arguments and post work to the application task.
    Statistics queries read a stable snapshot and format it directly.
**************************************************************************************************/

#ifndef __PING_AT_H__
#define __PING_AT_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "types.h"
#include "user_at.h"

int ping_at_role(uint8_t argc, uint8_t* argv[]);
int ping_at_ping(uint8_t argc, uint8_t* argv[]);
int ping_at_pingstop(uint8_t argc, uint8_t* argv[]);
int ping_at_pingstat(uint8_t argc, uint8_t* argv[]);
int ping_at_pingdump(uint8_t argc, uint8_t* argv[]);
int ping_at_connint(uint8_t argc, uint8_t* argv[]);
int ping_at_phy(uint8_t argc, uint8_t* argv[]);
int ping_at_dlen(uint8_t argc, uint8_t* argv[]);
int ping_at_rssi(uint8_t argc, uint8_t* argv[]);

#ifdef __cplusplus
}
#endif

#endif /* __PING_AT_H__ */
