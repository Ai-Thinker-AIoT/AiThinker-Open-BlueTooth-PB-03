/**************************************************************************************************
    @file     ping_app.c
    @brief    BLE ping (application-level round-trip latency) demo.

    Protocol
    --------
      pinger                                                responder
        t0 -- WriteNoRsp/WriteReq {magic,seq,flags,...} --->
                                        write callback: Notify(same bytes)
        t1 <-------------------------------------------------
        RTT = t1 - t0

    The responder echoes in the GATT write callback, i.e. with no OSAL event
    hop beyond the one the stack already performs.  The pinger timestamps with
    rtc_get_counter() (32768 Hz, ~30.5 us) on both sides of the same device, so
    no clock synchronisation is needed.

    RTT is quantised by the connection interval: depending on where the write
    lands relative to the next connection event, the result is normally in
    [CI, 2*CI].  Report min/avg/max and percentiles, not just the mean.

    Design: all logic lives in user_define; no SDK source is modified.
**************************************************************************************************/

#include "ping_app.h"
#include "ping_link.h"

#include <string.h>

#include "bcomdef.h"
#include "mcu.h"                /* __disable_irq / __get_PRIMASK */
#include "OSAL.h"
#include "gatt.h"
#include "gap.h"
#include "ll.h"                 /* LL_ReadRssi, LE_*_PHY */
#include "multi.h"              /* Master_Role / Slave_Role */
#include "multi_schedule.h"     /* muliSchedule_config */
#include "uart_service.h"
#include "user_at.h"
#include "clock.h"              /* rtc_get_counter */
#include "log.h"

/*==========================================================================
 * Constants
 *==========================================================================*/

#define PING_INVALID_CONN           0xFFFF
#define PING_DUMP_LINES_PER_EVT     4
#define PING_DUMP_RETRY_MS          10

/* rtc_get_counter() is 32768 Hz: us = delta * 1e6 / 32768 = delta*15625/512 */
#define RTC_TICKS_TO_US(delta)      ((uint32_t)(((uint64_t)(delta) * 15625u) >> 9))

/*==========================================================================
 * Types
 *==========================================================================*/

typedef struct
{
    uint32_t tx;
    uint32_t rx;
    uint32_t lost;
    uint32_t dup;
    uint32_t err;

    uint32_t min_us;
    uint32_t max_us;
    uint64_t sum_us;
    uint64_t jitter_sum_us;
    uint32_t jitter_cnt;
    uint32_t last_us;

    uint16_t hist[PING_HIST_BINS];     /* saturates at 65535 samples/bin */

    int8_t   rssi;
} ping_stats_internal_t;

typedef struct
{
    uint16_t seq;
    int8_t   rssi;
    uint8_t  pad;
    uint32_t rtt_us;
} ping_sample_t;

typedef enum
{
    PING_CMD_NONE = 0,
    PING_CMD_SET_CI,
    PING_CMD_SET_PHY,
    PING_CMD_SET_DLE
} ping_cmd_t;

/*==========================================================================
 * Local state
 *==========================================================================*/

static uint8_t  m_task_id;
static uint8_t  m_inited;

static uint8_t  m_role;
static uint8_t  m_conn_valid;
static uint16_t m_conn = PING_INVALID_CONN;
static uint8_t  m_ready;
static uint8_t  m_peer_settle;       /* CCCD/MTU settle window after SDP */
static uint16_t m_char1;

static uint8_t  m_running;
static uint8_t  m_start_pending;
static uint32_t m_target;           /* 0 = run until AT+PINGSTOP */
static uint32_t m_sent;
static uint32_t m_interval_ms;
static uint16_t m_len;
static uint8_t  m_mode;

/* Latest start request, written by the AT UART callback and copied into the
   run variables atomically when the task starts the run. */
static volatile uint32_t m_req_target;
static volatile uint32_t m_req_interval_ms;
static volatile uint16_t m_req_len;
static volatile uint8_t  m_req_mode;

static uint16_t m_seq;
static uint8_t  m_outstanding;
static uint16_t m_out_seq;
static uint32_t m_t0_rtc;

/* Requests from the AT UART callback (deferred to the task). */
static volatile uint8_t  m_role_req_valid;
static volatile uint8_t  m_role_req;
static volatile uint8_t  m_cmd;
static volatile uint16_t m_cmd_value;
static volatile uint8_t  m_stop_req;

/* Auto-DLE retry state (responder only). */
static uint8_t  m_dle_tries;

/* Statistics.  The writer is task context and disables interrupts around an
   update; the AT UART ISR reads the whole snapshot without tearing. */
static volatile ping_stats_internal_t m_stats;

/* Raw RTT samples (ring, newest overwrites oldest). */
static ping_sample_t m_samples[PING_SAMPLE_MAX];
static uint16_t m_sample_head;
static uint16_t m_sample_stored;
static uint32_t m_sample_total;

/* Dump state (task context). */
static uint8_t  m_dump_active;
static uint16_t m_dump_idx;

/* Reused GATT write request (244-byte value array). */
static attWriteReq_t m_req;

/*==========================================================================
 * Small formatting helpers (avoid pulling in printf)
 *==========================================================================*/

static void fmt_str(char* buf, uint16_t* pos, const char* s)
{
    while (*s)
        buf[(*pos)++] = *s++;
}

static void fmt_u32(char* buf, uint16_t* pos, uint32_t v)
{
    char rev[10];
    uint8_t n = 0;

    if (v == 0)
    {
        buf[(*pos)++] = '0';
        return;
    }

    while (v && n < sizeof(rev))
    {
        rev[n++] = (char)('0' + (v % 10));
        v /= 10;
    }

    while (n)
        buf[(*pos)++] = rev[--n];
}

static void fmt_i32(char* buf, uint16_t* pos, int32_t v)
{
    if (v < 0)
    {
        buf[(*pos)++] = '-';
        v = -v;
    }
    fmt_u32(buf, pos, (uint32_t)v);
}

/*==========================================================================
 * Interrupt guard for the statistics snapshot
 *==========================================================================*/

static uint32_t irq_save(void)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    return primask;
}

static void irq_restore(uint32_t primask)
{
    if ((primask & 1u) == 0)
        __enable_irq();
}

/*==========================================================================
 * Statistics
 *==========================================================================*/

static void stats_clear_locked(void)
{
    uint16_t i;

    m_stats.tx = 0;
    m_stats.rx = 0;
    m_stats.lost = 0;
    m_stats.dup = 0;
    m_stats.err = 0;
    m_stats.min_us = 0;
    m_stats.max_us = 0;
    m_stats.sum_us = 0;
    m_stats.jitter_sum_us = 0;
    m_stats.jitter_cnt = 0;
    m_stats.last_us = 0;
    m_stats.rssi = 127;

    for (i = 0; i < PING_HIST_BINS; i++)
        m_stats.hist[i] = 0;

    m_sample_head = 0;
    m_sample_stored = 0;
    m_sample_total = 0;
}

static uint16_t hist_bin(uint32_t rtt_us)
{
    uint32_t bin = rtt_us / PING_HIST_BIN_US;

    if (bin >= PING_HIST_BINS)
        bin = PING_HIST_BINS - 1;

    return (uint16_t)bin;
}

static uint32_t hist_percentile(const volatile uint16_t* hist,
                                uint32_t total, uint8_t pct)
{
    uint32_t target;
    uint32_t acc = 0;
    uint16_t i;

    if (total == 0)
        return 0;

    target = (total * pct + 99u) / 100u;
    if (target == 0)
        target = 1;

    for (i = 0; i < PING_HIST_BINS; i++)
    {
        acc += hist[i];
        if (acc >= target)
            return (uint32_t)i * PING_HIST_BIN_US + (PING_HIST_BIN_US / 2);
    }

    return (uint32_t)(PING_HIST_BINS - 1) * PING_HIST_BIN_US
           + (PING_HIST_BIN_US / 2);
}

static void stats_record(uint32_t rtt_us, int8_t rssi)
{
    uint32_t primask;
    uint16_t bin;
    uint32_t diff;

    primask = irq_save();

    m_stats.rx++;

    if (m_stats.min_us == 0 || rtt_us < m_stats.min_us)
        m_stats.min_us = rtt_us;
    if (rtt_us > m_stats.max_us)
        m_stats.max_us = rtt_us;

    m_stats.sum_us += rtt_us;

    if (m_stats.last_us != 0)
    {
        diff = (rtt_us > m_stats.last_us)
             ? (rtt_us - m_stats.last_us)
             : (m_stats.last_us - rtt_us);
        m_stats.jitter_sum_us += diff;
        m_stats.jitter_cnt++;
    }
    m_stats.last_us = rtt_us;
    m_stats.rssi = rssi;

    bin = hist_bin(rtt_us);
    m_stats.hist[bin]++;

    /* Raw ring */
    m_samples[m_sample_head].seq    = m_out_seq;
    m_samples[m_sample_head].rssi   = rssi;
    m_samples[m_sample_head].pad    = 0;
    m_samples[m_sample_head].rtt_us = rtt_us;

    m_sample_head = (uint16_t)((m_sample_head + 1) % PING_SAMPLE_MAX);
    if (m_sample_stored < PING_SAMPLE_MAX)
        m_sample_stored++;
    m_sample_total++;

    irq_restore(primask);
}

/*==========================================================================
 * Run control
 *==========================================================================*/

static void timers_stop(void)
{
    (void)osal_stop_timerEx(m_task_id, PING_EVT_TX);
    (void)osal_stop_timerEx(m_task_id, PING_EVT_TIMEOUT);
    (void)osal_stop_timerEx(m_task_id, PING_EVT_START);
    (void)osal_stop_timerEx(m_task_id, PING_EVT_SETTLE);
    (void)osal_stop_timerEx(m_task_id, PING_EVT_DLE);
}

static void ping_finish(void)
{
    char buf[110];
    uint16_t pos = 0;

    m_running = 0;
    m_outstanding = 0;
    timers_stop();

    fmt_str(buf, &pos, "+PING:DONE,TX=");
    fmt_u32(buf, &pos, m_stats.tx);
    fmt_str(buf, &pos, ",RX=");
    fmt_u32(buf, &pos, m_stats.rx);
    fmt_str(buf, &pos, ",LOST=");
    fmt_u32(buf, &pos, m_stats.lost);
    fmt_str(buf, &pos, ",DUP=");
    fmt_u32(buf, &pos, m_stats.dup);
    fmt_str(buf, &pos, ",ERR=");
    fmt_u32(buf, &pos, m_stats.err);
    buf[pos] = '\0';

    user_at_response(buf);
}

static void ping_schedule_next(void)
{
    if (m_target != 0 && m_sent >= m_target)
    {
        ping_finish();
        return;
    }

    (void)osal_start_timerEx(m_task_id, PING_EVT_TX, m_interval_ms);
}

static void ping_send_one(void)
{
    bStatus_t status;
    uint16_t i;

    if (!m_running || !m_conn_valid || !m_ready ||
        m_role != PING_ROLE_PINGER || m_outstanding)
        return;

    /* Build the request.  The fill pattern makes larger payload sizes
       representative of real traffic. */
    m_req.sig    = 0;
    m_req.cmd    = (m_mode == PING_MODE_NOTIFY) ? 1 : 0;
    m_req.handle = m_char1;
    m_req.len    = m_len;

    m_req.value[0] = PING_MAGIC0;
    m_req.value[1] = PING_MAGIC1;
    m_req.value[2] = (uint8_t)(m_seq & 0xFF);
    m_req.value[3] = (uint8_t)(m_seq >> 8);
    m_req.value[4] = (m_mode == PING_MODE_NOTIFY) ? PING_FLAG_ECHO : 0;

    for (i = PING_HDR_LEN; i < m_len; i++)
        m_req.value[i] = (uint8_t)(m_seq + i);

    /* Timestamp immediately before the stack call. */
    m_t0_rtc = rtc_get_counter();

    if (m_mode == PING_MODE_NOTIFY)
        status = GATT_WriteNoRsp(m_conn, &m_req);
    else
        status = GATT_WriteCharValue(m_conn, &m_req, m_task_id);

    if (status != SUCCESS)
    {
        m_stats.err++;
        (void)osal_start_timerEx(m_task_id, PING_EVT_TX, m_interval_ms);
        return;
    }

    m_out_seq = m_seq++;
    m_sent++;
    m_stats.tx++;
    m_outstanding = 1;

    (void)osal_start_timerEx(m_task_id, PING_EVT_TIMEOUT, PING_DEF_TIMEOUT_MS);
}

static void ping_start_now(void)
{
    if (!m_inited || m_role != PING_ROLE_PINGER)
        return;

    if (!m_conn_valid || !m_ready || m_peer_settle)
    {
        /* Wait for +PING:READY and the settle window (CCCD/MTU/DLE). */
        m_start_pending = 1;
        return;
    }

    {
        uint32_t primask = irq_save();

        /* Copy the request as one consistent set; the AT UART ISR may be
           updating it while the task is here. */
        m_target      = m_req_target;
        m_interval_ms = m_req_interval_ms;
        m_len         = m_req_len;
        m_mode        = m_req_mode;

        stats_clear_locked();
        irq_restore(primask);
    }

    m_running      = 1;
    m_start_pending = 0;
    m_sent         = 0;
    m_seq          = 0;
    m_outstanding  = 0;
    m_dump_active  = 0;

    timers_stop();
    (void)osal_start_timerEx(m_task_id, PING_EVT_TX, 1);
}

static void ping_stop_run(uint8_t announce)
{
    /* A stop must also cancel a start that is waiting for the peer. */
    m_start_pending = 0;

    if (!m_running)
        return;

    m_running = 0;
    m_outstanding = 0;
    timers_stop();

    if (announce)
        user_at_response("+PING:STOP");
}

/*==========================================================================
 * Role / radio control
 *==========================================================================*/

static void ping_apply_role(void)
{
    /* Stop anything in flight first. */
    ping_stop_run(0);
    timers_stop();
    m_start_pending = 0;
    m_dump_active = 0;
    m_conn_valid = 0;
    m_ready = 0;
    m_peer_settle = 0;
    m_conn = PING_INVALID_CONN;
    m_outstanding = 0;

    (void)GAPMultiRole_CancelDiscovery();
    (void)muliSchedule_config(MULTI_SCH_SCAN_MODE, 0x00);
    (void)muliSchedule_config(MULTI_SCH_INITIATOR_MODE, 0x00);
    (void)GAPMultiRole_TerminateConnection(GAP_CONNHANDLE_ALL);

    if (m_role == PING_ROLE_PINGER)
    {
        /* bit0 = 0 -> disable advertising; bit4 = advertising slot 0 */
        (void)muliSchedule_config(MULTI_SCH_ADV_MODE, (1UL << 4));
        (void)muliSchedule_config(MULTI_SCH_SCAN_MODE, 0x01);
        LOG("[PING] role = pinger (scanning)\n");
    }
    else
    {
        (void)muliSchedule_config(MULTI_SCH_SCAN_MODE, 0x00);
        (void)muliSchedule_config(MULTI_SCH_ADV_MODE, (1UL << 4) | 0x01);
        LOG("[PING] role = responder (advertising)\n");
    }
}

void ping_app_start_radio(void)
{
    if (!m_inited)
        return;

    if (m_role == PING_ROLE_PINGER)
    {
        (void)muliSchedule_config(MULTI_SCH_ADV_MODE, (1UL << 4));
        (void)muliSchedule_config(MULTI_SCH_SCAN_MODE, 0x01);
        LOG("[PING] boot role = pinger\n");
    }
    else
    {
        (void)muliSchedule_config(MULTI_SCH_SCAN_MODE, 0x00);
        (void)muliSchedule_config(MULTI_SCH_ADV_MODE, (1UL << 4) | 0x01);
        LOG("[PING] boot role = responder\n");
    }
}

/*==========================================================================
 * Public — lifecycle
 *==========================================================================*/

void ping_app_init(uint8_t task_id)
{
    uint32_t primask;

    m_task_id = task_id;
    m_role    = BLE_PING_BOOT_ROLE;

    m_conn_valid = 0;
    m_conn        = PING_INVALID_CONN;
    m_ready       = 0;
    m_peer_settle = 0;
    m_char1       = 0;

    m_running       = 0;
    m_start_pending = 0;
    m_target        = 0;
    m_sent          = 0;
    m_interval_ms   = PING_DEF_INTERVAL_MS;
    m_len           = PING_DEFAULT_LEN;
    m_mode          = PING_MODE_NOTIFY;
    m_req_target      = PING_DEF_COUNT;
    m_req_interval_ms = PING_DEF_INTERVAL_MS;
    m_req_len         = PING_DEFAULT_LEN;
    m_req_mode        = PING_MODE_NOTIFY;
    m_seq           = 0;
    m_outstanding   = 0;

    m_role_req_valid = 0;
    m_cmd            = PING_CMD_NONE;
    m_stop_req       = 0;
    m_dle_tries      = 0;
    m_dump_active    = 0;
    m_dump_idx       = 0;

    primask = irq_save();
    stats_clear_locked();
    irq_restore(primask);

    m_inited = 1;
}

uint8_t ping_app_role(void)
{
    return m_role;
}

uint8_t ping_app_is_connected(void)
{
    return m_conn_valid;
}

uint8_t ping_app_is_ready(void)
{
    /* "Ready" for the AT layer means the handles are known AND the CCCD/DLE
       settle window has elapsed, so a start can begin immediately. */
    return (m_conn_valid && m_ready && !m_peer_settle) ? 1 : 0;
}

uint8_t ping_app_is_running(void)
{
    return m_running;
}

/*==========================================================================
 * Public — requests from the AT UART callback
 *==========================================================================*/

int ping_app_request_role(uint8_t role)
{
    if (!m_inited || role > PING_ROLE_PINGER)
        return -1;

    if (role == m_role)
        return 0;

    m_role_req       = role;
    m_role_req_valid = 1;
    (void)osal_set_event(m_task_id, PING_EVT_CMD);
    return 0;
}

int ping_app_request_start(uint32_t count, uint32_t interval_ms,
                           uint16_t len, uint8_t mode)
{
    if (!m_inited || !m_conn_valid || m_role != PING_ROLE_PINGER)
        return -1;

    if (len < PING_MIN_LEN || len > PING_MAX_LEN)
        return -1;
    if (mode != PING_MODE_NOTIFY && mode != PING_MODE_ATT_ACK)
        return -1;
    if (interval_ms < 1)
        interval_ms = 1;

    m_req_target      = count;
    m_req_interval_ms = interval_ms;
    m_req_len         = len;
    m_req_mode        = mode;

    if (m_ready && !m_peer_settle)
        (void)osal_set_event(m_task_id, PING_EVT_START);
    else
        m_start_pending = 1;

    return 0;
}

void ping_app_request_stop(void)
{
    if (!m_inited)
        return;

    m_stop_req = 1;
    (void)osal_set_event(m_task_id, PING_EVT_CMD);
}

int ping_app_request_ci(uint16_t units)
{
    if (!m_inited || units < 6 || units > 3200)
        return -1;

    m_cmd_value = units;
    m_cmd       = PING_CMD_SET_CI;
    (void)osal_set_event(m_task_id, PING_EVT_CMD);
    return 0;
}

int ping_app_request_phy(uint8_t at_phy)
{
    if (!m_inited || !m_conn_valid)
        return -1;
    if (at_phy != PING_ATPHY_1M && at_phy != PING_ATPHY_2M &&
        at_phy != PING_ATPHY_CODED_S8 && at_phy != PING_ATPHY_CODED_S2)
        return -1;

    m_cmd_value = at_phy;
    m_cmd       = PING_CMD_SET_PHY;
    (void)osal_set_event(m_task_id, PING_EVT_CMD);
    return 0;
}

int ping_app_request_dle(uint16_t octets)
{
    if (!m_inited || !m_conn_valid || octets < 27 || octets > 251)
        return -1;

    m_cmd_value = octets;
    m_cmd       = PING_CMD_SET_DLE;
    (void)osal_set_event(m_task_id, PING_EVT_CMD);
    return 0;
}

/*==========================================================================
 * Public — statistics
 *==========================================================================*/

void ping_app_get_stats(ping_stats_t* out)
{
    ping_link_state_t st;
    uint32_t samples;

    if (out == NULL)
        return;

    memset(out, 0, sizeof(*out));

    out->role    = m_role;
    out->running = m_running;
    out->ready   = m_ready;
    out->mode    = m_mode;
    out->len     = (uint8_t)m_len;

    if (ping_link_get_state(&st))
    {
        out->ci_units = st.conn_interval;
        out->latency  = st.slave_latency;
        out->phy_tx   = st.tx_phy;
        out->phy_rx   = st.rx_phy;
        out->pkt_fmt  = st.pkt_fmt;
    }

    /* The writer disables interrupts, so this snapshot is consistent even
       when called from the AT UART ISR. */
    out->tx   = m_stats.tx;
    out->rx   = m_stats.rx;
    out->lost = m_stats.lost;
    out->dup  = m_stats.dup;
    out->err  = m_stats.err;

    out->samples = out->rx;
    out->min_us  = m_stats.min_us;
    out->max_us  = m_stats.max_us;
    out->rssi    = m_stats.rssi;

    samples = out->rx;
    if (samples != 0)
        out->avg_us = (uint32_t)(m_stats.sum_us / samples);

    if (m_stats.jitter_cnt != 0)
        out->jitter_us = (uint32_t)(m_stats.jitter_sum_us / m_stats.jitter_cnt);

    out->p50_us = hist_percentile(m_stats.hist, samples, 50);
    out->p95_us = hist_percentile(m_stats.hist, samples, 95);
    out->p99_us = hist_percentile(m_stats.hist, samples, 99);
}

int ping_app_reset_stats(void)
{
    uint32_t primask;

    if (!m_inited)
        return -1;
    if (m_running)
        return -1;

    primask = irq_save();
    stats_clear_locked();
    irq_restore(primask);
    return 0;
}

uint16_t ping_app_sample_count(void)
{
    return m_sample_stored;
}

uint8_t ping_app_sample_at(uint16_t idx, uint16_t* seq,
                           uint32_t* rtt_us, int8_t* rssi)
{
    uint16_t slot;

    if (idx >= m_sample_stored)
        return 0;

    if (m_sample_stored < PING_SAMPLE_MAX)
        slot = idx;
    else
        slot = (uint16_t)((m_sample_head + idx) % PING_SAMPLE_MAX);

    if (seq != NULL)
        *seq = m_samples[slot].seq;
    if (rtt_us != NULL)
        *rtt_us = m_samples[slot].rtt_us;
    if (rssi != NULL)
        *rssi = m_samples[slot].rssi;

    return 1;
}

int ping_app_dump_start(void)
{
    if (!m_inited || m_running)
        return -1;

    m_dump_idx    = 0;
    m_dump_active = 1;
    (void)osal_set_event(m_task_id, PING_EVT_DUMP);
    return 0;
}

/*==========================================================================
 * Public — stack hooks
 *==========================================================================*/

void ping_app_on_connect(uint16_t conn, uint8_t role)
{
    if (role == Master_Role && m_role != PING_ROLE_PINGER)
    {
        (void)GAPMultiRole_TerminateConnection(conn);
        return;
    }

    if (role == Slave_Role && m_role != PING_ROLE_RESPONDER)
    {
        (void)GAPMultiRole_TerminateConnection(conn);
        return;
    }

    /* A new link starts from a clean run state. */
    ping_stop_run(0);

    m_conn        = conn;
    m_conn_valid  = 1;
    m_ready       = 0;
    m_peer_settle = 0;
    m_char1       = 0;
    m_outstanding = 0;
    m_dle_tries   = 0;
    (void)osal_stop_timerEx(m_task_id, PING_EVT_SETTLE);

    if (role == Master_Role)
    {
        /* One peer is enough: stop scanning while the link is alive. */
        (void)muliSchedule_config(MULTI_SCH_SCAN_MODE, 0x00);
        (void)muliSchedule_config(MULTI_SCH_INITIATOR_MODE, 0x00);
    }
    else
    {
#if PING_AUTO_DLE
        /* The central already requests DLE through GAPMULTI_CENTRAL_DLE_EXCHANGE;
           ask for 251 on the peripheral side too so notifications up to 244 B
           are not fragmented. */
        (void)osal_start_timerEx(m_task_id, PING_EVT_DLE,
                                 PING_AUTO_DLE_DELAY_MS);
#endif
    }
}

void ping_app_on_disconnect(uint16_t conn)
{
    if (conn != m_conn)
        return;

    ping_stop_run(0);
    m_dump_active = 0;
    m_conn_valid  = 0;
    m_ready       = 0;
    m_peer_settle = 0;
    m_conn        = PING_INVALID_CONN;
    m_outstanding = 0;
    m_start_pending = 0;
    timers_stop();
}

void ping_app_on_peer_ready(uint16_t conn, uint16_t char1_handle,
                            uint16_t char2_handle)
{
    char buf[80];
    uint16_t pos = 0;

    if (m_role != PING_ROLE_PINGER || conn != m_conn)
        return;
    if (char1_handle == 0 || char2_handle == 0)
        return;

    m_char1      = char1_handle;
    m_ready      = 1;
    m_peer_settle = 1;

    /* The SDP callback has just queued the CCCD writes.  Give MTU/DLE/CCCD
       time to complete before the first ping. */
    (void)osal_start_timerEx(m_task_id, PING_EVT_SETTLE, PING_START_DELAY_MS);

    fmt_str(buf, &pos, "+PING:READY,H=");
    fmt_u32(buf, &pos, conn);
    fmt_str(buf, &pos, ",C1=");
    fmt_u32(buf, &pos, char1_handle);
    fmt_str(buf, &pos, ",C2=");
    fmt_u32(buf, &pos, char2_handle);
    buf[pos] = '\0';
    user_at_response(buf);
}

void ping_app_on_notify(uint16_t conn, uint8_t* data, uint16_t len)
{
    uint16_t seq;
    uint32_t rtt;
    uint32_t t1;

    if (!m_running || !m_outstanding || conn != m_conn)
        return;

    /* Timestamp before validation: the checks should not be part of RTT. */
    t1 = rtc_get_counter();

    if (data == NULL || len < PING_HDR_LEN)
        return;
    if (data[0] != PING_MAGIC0 || data[1] != PING_MAGIC1)
        return;

    seq = (uint16_t)(data[2] | ((uint16_t)data[3] << 8));
    if (seq != m_out_seq)
    {
        m_stats.dup++;
        return;
    }

    rtt = RTC_TICKS_TO_US(t1 - m_t0_rtc);

    stats_record(rtt, ping_link_rssi());

    m_outstanding = 0;
    (void)osal_stop_timerEx(m_task_id, PING_EVT_TIMEOUT);
    ping_schedule_next();
}

void ping_app_on_att_write_rsp(uint16_t conn)
{
    uint32_t rtt;
    uint32_t t1;

    if (!m_running || !m_outstanding || m_mode != PING_MODE_ATT_ACK)
        return;
    if (conn != m_conn)
        return;

    t1 = rtc_get_counter();
    rtt = RTC_TICKS_TO_US(t1 - m_t0_rtc);

    stats_record(rtt, ping_link_rssi());

    m_outstanding = 0;
    (void)osal_stop_timerEx(m_task_id, PING_EVT_TIMEOUT);
    ping_schedule_next();
}

uint8_t ping_app_on_ble_rx(uint16_t conn, uint8_t* data, uint16_t len)
{
    if (data == NULL || len < PING_HDR_LEN)
        return 0;
    if (data[0] != PING_MAGIC0 || data[1] != PING_MAGIC1)
        return 0;

    /* Ping payload: never let it fall through to the AT +DATA hex dump. */
    if (m_role != PING_ROLE_RESPONDER)
        return 1;

    if (data[4] & PING_FLAG_ECHO)
    {
        /* Echo immediately in the GATT write callback.  SendNotify copies
           the bytes into the attribute buffer synchronously, so the stack's
           temporary pValue remains valid only for this callback. */
        (void)UartService_SendNotify(conn, data, len);
    }

    return 1;
}

/*==========================================================================
 * Public — OSAL event processing
 *==========================================================================*/

static void ping_handle_cmd(void)
{
    if (m_role_req_valid)
    {
        uint8_t role = m_role_req;
        m_role_req_valid = 0;

        if (role != m_role)
        {
            m_role = role;
            ping_apply_role();
        }
    }

    if (m_stop_req)
    {
        m_stop_req = 0;
        ping_stop_run(1);
    }

    if (m_cmd != PING_CMD_NONE)
    {
        ping_cmd_t cmd = (ping_cmd_t)m_cmd;
        uint16_t   val = m_cmd_value;
        m_cmd = PING_CMD_NONE;

        switch (cmd)
        {
        case PING_CMD_SET_CI:
            ping_link_set_conn_ci(val);
            if (m_conn_valid)
            {
                int rc = ping_link_set_ci(m_conn, val);
                char buf[48];
                uint16_t pos = 0;

                fmt_str(buf, &pos, "+CONNINT:UPDATE,");
                fmt_u32(buf, &pos, val);
                fmt_str(buf, &pos, ",RC=");
                fmt_i32(buf, &pos, rc);
                buf[pos] = '\0';
                user_at_response(buf);
            }
            break;

        case PING_CMD_SET_PHY:
            if (m_conn_valid)
            {
                uint8_t  phy;
                uint16_t option = 0;

                switch (val)
                {
                case PING_ATPHY_2M:
                    phy = LE_2M_PHY;
                    break;
                case PING_ATPHY_CODED_S8:
                    phy = LE_CODED_PHY;
                    option = PING_CODED_OPTION_S8;
                    break;
                case PING_ATPHY_CODED_S2:
                    phy = LE_CODED_PHY;
                    option = PING_CODED_OPTION_S2;
                    break;
                default:
                    phy = LE_1M_PHY;
                    break;
                }

                (void)ping_link_set_phy(m_conn, phy, option);
            }
            break;

        case PING_CMD_SET_DLE:
            if (m_conn_valid)
                (void)ping_link_set_dle(m_conn, val);
            break;

        default:
            break;
        }
    }
}

static void ping_handle_dle(void)
{
    if (!m_conn_valid || m_role != PING_ROLE_RESPONDER)
        return;

    if (ping_link_ctrl_ready(m_conn) &&
        ping_link_set_dle(m_conn, 251) == 0)
    {
        LOG("[PING] responder DLE 251 requested\n");
        return;
    }

    if (m_dle_tries < PING_AUTO_DLE_MAX_RETRY)
    {
        m_dle_tries++;
        (void)osal_start_timerEx(m_task_id, PING_EVT_DLE,
                                 PING_AUTO_DLE_RETRY_MS);
    }
    else
    {
        LOG("[PING] responder DLE request abandoned\n");
    }
}

static void ping_handle_dump(void)
{
    char buf[96];
    uint16_t pos;
    uint16_t total;
    uint16_t sent = 0;

    if (!m_dump_active)
        return;

    total = ping_app_sample_count();

    while (sent < PING_DUMP_LINES_PER_EVT && m_dump_idx < total)
    {
        uint16_t seq;
        uint32_t rtt;
        int8_t   rssi;

        if (!ping_app_sample_at(m_dump_idx, &seq, &rtt, &rssi))
            break;

        pos = 0;
        fmt_str(buf, &pos, "\r\n+PINGRTT,");
        fmt_u32(buf, &pos, m_dump_idx);
        buf[pos++] = ',';
        fmt_u32(buf, &pos, seq);
        buf[pos++] = ',';
        fmt_u32(buf, &pos, rtt);
        buf[pos++] = ',';
        fmt_i32(buf, &pos, rssi);
        fmt_str(buf, &pos, "\r\n");

        if (user_at_response_raw((uint8_t*)buf, pos) != 0)
            break;      /* UART busy: retry this sample on the next tick */

        m_dump_idx++;
        sent++;
    }

    if (m_dump_idx >= total)
    {
        pos = 0;
        fmt_str(buf, &pos, "+PING:DUMP,END,");
        fmt_u32(buf, &pos, total);
        buf[pos] = '\0';
        user_at_response(buf);
        m_dump_active = 0;
        return;
    }

    (void)osal_start_timerEx(m_task_id, PING_EVT_DUMP, PING_DUMP_RETRY_MS);
}

uint16_t ping_app_process_event(uint16_t events)
{
    uint16_t remaining = events;

    if (events & PING_EVT_CMD)
    {
        remaining &= (uint16_t)~PING_EVT_CMD;
        ping_handle_cmd();
    }

    if (events & PING_EVT_SETTLE)
    {
        remaining &= (uint16_t)~PING_EVT_SETTLE;
        m_peer_settle = 0;

        if (m_start_pending)
        {
            m_start_pending = 0;
            (void)osal_set_event(m_task_id, PING_EVT_START);
        }
    }

    if (events & PING_EVT_START)
    {
        remaining &= (uint16_t)~PING_EVT_START;
        ping_start_now();
    }

    if (events & PING_EVT_TX)
    {
        remaining &= (uint16_t)~PING_EVT_TX;
        ping_send_one();
    }

    if (events & PING_EVT_TIMEOUT)
    {
        remaining &= (uint16_t)~PING_EVT_TIMEOUT;

        if (m_outstanding)
        {
            m_outstanding = 0;
            m_stats.lost++;
            ping_schedule_next();
        }
    }

    if (events & PING_EVT_DLE)
    {
        remaining &= (uint16_t)~PING_EVT_DLE;
        ping_handle_dle();
    }

    if (events & PING_EVT_DUMP)
    {
        remaining &= (uint16_t)~PING_EVT_DUMP;
        ping_handle_dump();
    }

    return remaining;
}
