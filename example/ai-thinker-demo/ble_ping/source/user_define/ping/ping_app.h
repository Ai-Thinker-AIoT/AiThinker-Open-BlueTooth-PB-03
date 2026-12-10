/**************************************************************************************************
    @file     ping_app.h
    @brief    BLE ping (application-level RTT) demo — protocol and role logic.

    Roles:
      responder (peripheral) : advertises; echoes a ping write back as a
                               notification in the GATT write callback.
      pinger    (central)    : scans for PING_DEVICE_NAME, connects, discovers
                               the AI-Thinker BLE UART service, then sends
                               sequence-numbered writes and measures the RTT.

    The AT command layer lives in ping_at.c.  The radio/stack hooks are called
    from multi_role.c.  Timing uses rtc_get_counter() (32768 Hz, ~30.5 us).

    Design: all logic lives in user_define; no SDK source is modified.
**************************************************************************************************/

#ifndef __PING_APP_H__
#define __PING_APP_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "types.h"
#include "ping_config.h"

/*==========================================================================
 * Statistics snapshot
 *==========================================================================*/

typedef struct
{
    uint32_t tx;            /* pings successfully queued                  */
    uint32_t rx;            /* replies received                            */
    uint32_t lost;          /* timeouts                                    */
    uint32_t dup;           /* late / duplicate / mismatched replies       */
    uint32_t err;           /* local queue/API failures                    */

    uint32_t samples;       /* == rx, but kept as "RTT samples"           */
    uint32_t min_us;
    uint32_t max_us;
    uint32_t avg_us;
    uint32_t p50_us;
    uint32_t p95_us;
    uint32_t p99_us;
    uint32_t jitter_us;     /* mean |RTT[n] - RTT[n-1]|                   */

    uint16_t ci_units;      /* current connection interval               */
    uint16_t latency;       /* current slave latency                     */
    uint8_t  phy_tx;
    uint8_t  phy_rx;
    uint8_t  pkt_fmt;

    uint8_t  role;          /* PING_ROLE_*                                */
    uint8_t  running;
    uint8_t  ready;         /* peer handles discovered                    */
    uint8_t  mode;          /* PING_MODE_*                                */
    uint8_t  len;           /* configured ping payload length             */
    int8_t   rssi;          /* last reply RSSI                            */
} ping_stats_t;

/*==========================================================================
 * Lifecycle
 *==========================================================================*/

/** Initialise the module.  Call once from multiRoleApp_Init(task_id). */
void ping_app_init(uint8_t task_id);

/** OSAL event handler.  Call at the top of multiRoleApp_ProcessEvent().
 *  Returns the events that were not consumed. */
uint16_t ping_app_process_event(uint16_t events);

/*==========================================================================
 * State queries (safe from the AT UART callback)
 *==========================================================================*/

uint8_t ping_app_role(void);
uint8_t ping_app_is_connected(void);
uint8_t ping_app_is_ready(void);
uint8_t ping_app_is_running(void);

/*==========================================================================
 * Requests (called from the AT UART callback; work is deferred to the task)
 *==========================================================================*/

int  ping_app_request_role(uint8_t role);
int  ping_app_request_start(uint32_t count, uint32_t interval_ms,
                            uint16_t len, uint8_t mode);
void ping_app_request_stop(void);
int  ping_app_request_ci(uint16_t units);
int  ping_app_request_phy(uint8_t at_phy);
int  ping_app_request_dle(uint16_t octets);

/*==========================================================================
 * Statistics / dump
 *==========================================================================*/

void ping_app_get_stats(ping_stats_t* out);
int  ping_app_reset_stats(void);
int  ping_app_dump_start(void);

/* Number of raw samples currently stored and accessor used by the dump
   event (task context only). */
uint16_t ping_app_sample_count(void);
uint8_t  ping_app_sample_at(uint16_t idx, uint16_t* seq,
                            uint32_t* rtt_us, int8_t* rssi);

/*==========================================================================
 * Stack hooks (called from multi_role.c)
 *==========================================================================*/

/** Enable the scheduler node for the boot role.  Called after
 *  GAPMultiRole_StartDevice() in START_DEVICE_EVT. */
void ping_app_start_radio(void);

void ping_app_on_connect(uint16_t conn, uint8_t role);
void ping_app_on_disconnect(uint16_t conn);
void ping_app_on_peer_ready(uint16_t conn, uint16_t char1_handle,
                            uint16_t char2_handle);
void ping_app_on_notify(uint16_t conn, uint8_t* data, uint16_t len);
void ping_app_on_att_write_rsp(uint16_t conn);

/** BLE UART write callback hook.  Returns 1 when the payload was a ping and
 *  was consumed (echoed or deliberately ignored), 0 otherwise. */
uint8_t ping_app_on_ble_rx(uint16_t conn, uint8_t* data, uint16_t len);

#ifdef __cplusplus
}
#endif

#endif /* __PING_APP_H__ */
