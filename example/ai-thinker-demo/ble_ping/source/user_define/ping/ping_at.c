/**************************************************************************************************
    @file     ping_at.c
    @brief    AT command handlers for the BLE ping latency demo.

    Commands (AT UART: P9=TX, P10=RX, 1 Mbaud, CR/LF terminated):

      AT+ROLE                     query role (0 responder / 1 pinger)
      AT+ROLE=0|1                 switch role at run time (radio is restarted)
      AT+PING[=<count>[,<intv_ms>[,<len>[,<mode>]]]]
                                  start a run; count=0 means until AT+PINGSTOP
                                  mode 0 = WriteNoRsp+Notify (default)
                                  mode 1 = Write Request + ATT response
      AT+PINGSTOP                 stop the current run
      AT+PINGSTAT                 show counters and RTT statistics
      AT+PINGSTAT=0               clear counters/samples (not while running)
      AT+PINGDUMP                 stream raw samples: +PINGRTT,idx,seq,us,rssi
      AT+CONNINT                  query current connection interval
      AT+CONNINT=<units>          request CI (1.25 ms units; 6 = 7.5 ms)
      AT+PHY                      query PHY in use
      AT+PHY=1|2|4|5              1M / 2M / Coded S8 (125K) / Coded S2 (500K)
      AT+DLEN                     query DLE state
      AT+DLEN=<27..251>           request data length
      AT+RSSI                     last reply RSSI

    Handlers run in the AT UART RX callback; radio/LL operations are deferred
    to the application task by ping_app_request_*().
**************************************************************************************************/

#include "ping_at.h"
#include "ping_app.h"
#include "ping_link.h"

#include <string.h>

#include "user_at.h"

/* Controller RF packet formats (rf_phy_driver.h values). */
#define PING_PKT_FMT_500K               3
#define PING_PKT_FMT_125K               4

/*==========================================================================
 * Small formatting helpers
 *==========================================================================*/

static void put_str(char* buf, uint16_t* pos, const char* s)
{
    while (*s)
        buf[(*pos)++] = *s++;
}

static void put_u32(char* buf, uint16_t* pos, uint32_t v)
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

static void put_i32(char* buf, uint16_t* pos, int32_t v)
{
    if (v < 0)
    {
        buf[(*pos)++] = '-';
        v = -v;
    }
    put_u32(buf, pos, (uint32_t)v);
}

static uint8_t parse_u32(const char* s, uint32_t* out)
{
    uint32_t v = 0;

    if (s == NULL || *s == '\0')
        return 0;

    while (*s)
    {
        if (*s < '0' || *s > '9')
            return 0;

        v = v * 10u + (uint32_t)(*s - '0');
        if (v > 1000000000UL)
            return 0;
        s++;
    }

    *out = v;
    return 1;
}

/*==========================================================================
 * AT+ROLE
 *==========================================================================*/

int ping_at_role(uint8_t argc, uint8_t* argv[])
{
    char buf[32];
    uint16_t pos = 0;
    uint32_t v;

    if (argc == 0)
    {
        put_str(buf, &pos, "+ROLE:");
        put_u32(buf, &pos, ping_app_role());
        buf[pos] = '\0';
        user_at_response(buf);
        return 0;
    }

    if (!parse_u32((const char*)argv[0], &v) || v > 1)
    {
        user_at_response("+ROLE:ERR:usage");
        return 1;
    }

    if (ping_app_request_role((uint8_t)v) != 0)
    {
        user_at_response("+ROLE:ERR");
        return 1;
    }

    pos = 0;
    put_str(buf, &pos, "+ROLE:SET,");
    put_u32(buf, &pos, v);
    buf[pos] = '\0';
    user_at_response(buf);

    return 0;
}

/*==========================================================================
 * AT+PING / AT+PINGSTOP
 *==========================================================================*/

int ping_at_ping(uint8_t argc, uint8_t* argv[])
{
    char buf[96];
    uint16_t pos = 0;
    uint32_t count    = PING_DEF_COUNT;
    uint32_t interval = PING_DEF_INTERVAL_MS;
    uint32_t len      = PING_DEFAULT_LEN;
    uint32_t mode     = PING_MODE_NOTIFY;

    if (argc > 4)
        goto bad;

    if (argc >= 1 && !parse_u32((const char*)argv[0], &count))
        goto bad;
    if (argc >= 2 && !parse_u32((const char*)argv[1], &interval))
        goto bad;
    if (argc >= 3 && !parse_u32((const char*)argv[2], &len))
        goto bad;
    if (argc >= 4 && !parse_u32((const char*)argv[3], &mode))
        goto bad;

    if (interval == 0 || len < PING_MIN_LEN || len > PING_MAX_LEN ||
        mode > PING_MODE_ATT_ACK)
        goto bad;

    if (!ping_app_is_connected())
    {
        user_at_response("+PING:ERR:not_connected");
        return 1;
    }

    if (ping_app_request_start(count, interval, (uint16_t)len,
                               (uint8_t)mode) != 0)
    {
        user_at_response("+PING:ERR:start");
        return 1;
    }

    if (ping_app_is_ready())
        put_str(buf, &pos, "+PING:START");
    else
        put_str(buf, &pos, "+PING:WAIT,peer_ready");

    put_str(buf, &pos, ",COUNT=");
    put_u32(buf, &pos, count);
    put_str(buf, &pos, ",INT=");
    put_u32(buf, &pos, interval);
    put_str(buf, &pos, ",LEN=");
    put_u32(buf, &pos, len);
    put_str(buf, &pos, ",MODE=");
    put_u32(buf, &pos, mode);
    buf[pos] = '\0';
    user_at_response(buf);

    return 0;

bad:
    user_at_response("+PING:ERR:usage");
    return 1;
}

int ping_at_pingstop(uint8_t argc, uint8_t* argv[])
{
    (void)argc;
    (void)argv;

    ping_app_request_stop();
    return 0;       /* the task emits +PING:STOP when it actually stops */
}

/*==========================================================================
 * AT+PINGSTAT / AT+PINGDUMP
 *==========================================================================*/

int ping_at_pingstat(uint8_t argc, uint8_t* argv[])
{
    char buf[220];
    uint16_t pos;
    ping_stats_t st;

    if (argc >= 1 && argv[0] != NULL && argv[0][0] == '0')
    {
        if (ping_app_reset_stats() != 0)
        {
            user_at_response("+PING:ERR:running");
            return 1;
        }

        user_at_response("+PING:STAT:RESET");
        return 0;
    }

    ping_app_get_stats(&st);

    /* Line 1 — state and link configuration */
    pos = 0;
    put_str(buf, &pos, "+PING:ROLE=");
    put_u32(buf, &pos, st.role);
    put_str(buf, &pos, ",RUN=");
    put_u32(buf, &pos, st.running);
    put_str(buf, &pos, ",RDY=");
    put_u32(buf, &pos, st.ready);
    put_str(buf, &pos, ",CI=");
    put_u32(buf, &pos, st.ci_units);
    put_str(buf, &pos, ",LAT=");
    put_u32(buf, &pos, st.latency);
    put_str(buf, &pos, ",PHY=");
    put_u32(buf, &pos, st.phy_tx);
    buf[pos++] = '/';
    put_u32(buf, &pos, st.phy_rx);
    put_str(buf, &pos, ",FMT=");
    put_u32(buf, &pos, st.pkt_fmt);
    put_str(buf, &pos, ",LEN=");
    put_u32(buf, &pos, st.len);
    put_str(buf, &pos, ",MODE=");
    put_u32(buf, &pos, st.mode);
    buf[pos] = '\0';
    user_at_response(buf);

    /* Line 2 — counters */
    pos = 0;
    put_str(buf, &pos, "+PING:TX=");
    put_u32(buf, &pos, st.tx);
    put_str(buf, &pos, ",RX=");
    put_u32(buf, &pos, st.rx);
    put_str(buf, &pos, ",LOST=");
    put_u32(buf, &pos, st.lost);
    put_str(buf, &pos, ",DUP=");
    put_u32(buf, &pos, st.dup);
    put_str(buf, &pos, ",ERR=");
    put_u32(buf, &pos, st.err);
    put_str(buf, &pos, ",RSSI=");
    put_i32(buf, &pos, st.rssi);
    buf[pos] = '\0';
    user_at_response(buf);

    /* Line 3 — RTT values in microseconds */
    pos = 0;
    put_str(buf, &pos, "+PING:RTT:MIN=");
    put_u32(buf, &pos, st.min_us);
    put_str(buf, &pos, ",AVG=");
    put_u32(buf, &pos, st.avg_us);
    put_str(buf, &pos, ",MAX=");
    put_u32(buf, &pos, st.max_us);
    put_str(buf, &pos, ",P50=");
    put_u32(buf, &pos, st.p50_us);
    put_str(buf, &pos, ",P95=");
    put_u32(buf, &pos, st.p95_us);
    put_str(buf, &pos, ",P99=");
    put_u32(buf, &pos, st.p99_us);
    put_str(buf, &pos, ",JIT=");
    put_u32(buf, &pos, st.jitter_us);
    buf[pos] = '\0';
    user_at_response(buf);

    return 0;
}

int ping_at_pingdump(uint8_t argc, uint8_t* argv[])
{
    char buf[48];
    uint16_t pos = 0;

    (void)argc;
    (void)argv;

    if (ping_app_dump_start() != 0)
    {
        user_at_response("+PING:ERR:running");
        return 1;
    }

    put_str(buf, &pos, "+PING:DUMP,START,");
    put_u32(buf, &pos, ping_app_sample_count());
    buf[pos] = '\0';
    user_at_response(buf);

    return 0;
}

/*==========================================================================
 * AT+CONNINT
 *==========================================================================*/

int ping_at_connint(uint8_t argc, uint8_t* argv[])
{
    char buf[80];
    uint16_t pos = 0;
    ping_link_state_t st;
    uint32_t v;

    if (argc == 0)
    {
        if (!ping_link_get_state(&st))
        {
            user_at_response("+CONNINT:NOLINK");
            return 0;
        }

        put_str(buf, &pos, "+CONNINT:CUR=");
        put_u32(buf, &pos, st.conn_interval);
        put_str(buf, &pos, ",US=");
        put_u32(buf, &pos, (uint32_t)st.conn_interval * 1250u);
        put_str(buf, &pos, ",LAT=");
        put_u32(buf, &pos, st.slave_latency);
        buf[pos] = '\0';
        user_at_response(buf);
        return 0;
    }

    if (!parse_u32((const char*)argv[0], &v) || v < 6 || v > 3200)
    {
        user_at_response("+CONNINT:ERR:usage");
        return 1;
    }

    if (ping_app_is_connected() && ping_app_role() != PING_ROLE_PINGER)
    {
        user_at_response("+CONNINT:ERR:central_only");
        return 1;
    }

    if (ping_app_request_ci((uint16_t)v) != 0)
    {
        user_at_response("+CONNINT:ERR");
        return 1;
    }

    put_str(buf, &pos, "+CONNINT:REQ,");
    put_u32(buf, &pos, v);
    buf[pos] = '\0';
    user_at_response(buf);

    return 0;
}

/*==========================================================================
 * AT+PHY
 *==========================================================================*/

static uint32_t phy_to_atphy(const ping_link_state_t* st)
{
    if (st->tx_phy == PING_PHY_1M)
        return PING_ATPHY_1M;
    if (st->tx_phy == PING_PHY_2M)
        return PING_ATPHY_2M;
    if (st->tx_phy == PING_PHY_CODED)
        return (st->pkt_fmt == PING_PKT_FMT_125K)
             ? PING_ATPHY_CODED_S8 : PING_ATPHY_CODED_S2;

    return 0;
}

int ping_at_phy(uint8_t argc, uint8_t* argv[])
{
    char buf[80];
    uint16_t pos = 0;
    ping_link_state_t st;
    uint32_t v;

    if (argc == 0)
    {
        if (!ping_link_get_state(&st))
        {
            user_at_response("+PHY:NOLINK");
            return 0;
        }

        put_str(buf, &pos, "+PHY:CUR=");
        put_u32(buf, &pos, phy_to_atphy(&st));
        put_str(buf, &pos, ",TX=");
        put_u32(buf, &pos, st.tx_phy);
        put_str(buf, &pos, ",RX=");
        put_u32(buf, &pos, st.rx_phy);
        put_str(buf, &pos, ",FMT=");
        put_u32(buf, &pos, st.pkt_fmt);
        buf[pos] = '\0';
        user_at_response(buf);
        return 0;
    }

    if (!parse_u32((const char*)argv[0], &v) ||
        (v != PING_ATPHY_1M && v != PING_ATPHY_2M &&
         v != PING_ATPHY_CODED_S8 && v != PING_ATPHY_CODED_S2))
    {
        user_at_response("+PHY:ERR:usage");
        return 1;
    }

    if (ping_app_request_phy((uint8_t)v) != 0)
    {
        user_at_response("+PHY:ERR:nolink");
        return 1;
    }

    put_str(buf, &pos, "+PHY:REQ,");
    put_u32(buf, &pos, v);
    buf[pos] = '\0';
    user_at_response(buf);

    return 0;
}

/*==========================================================================
 * AT+DLEN
 *==========================================================================*/

int ping_at_dlen(uint8_t argc, uint8_t* argv[])
{
    char buf[110];
    uint16_t pos = 0;
    uint16_t ltx = 0, lrx = 0, ptx = 0, prx = 0;
    uint32_t v;

    if (argc == 0)
    {
        if (!ping_link_get_dle(&ltx, &lrx, &ptx, &prx))
        {
            user_at_response("+DLEN:NOLINK");
            return 0;
        }

        put_str(buf, &pos, "+DLEN:LOCAL_TX=");
        put_u32(buf, &pos, ltx);
        put_str(buf, &pos, ",LOCAL_RX=");
        put_u32(buf, &pos, lrx);
        put_str(buf, &pos, ",PEER_TX=");
        put_u32(buf, &pos, ptx);
        put_str(buf, &pos, ",PEER_RX=");
        put_u32(buf, &pos, prx);
        buf[pos] = '\0';
        user_at_response(buf);
        return 0;
    }

    if (!parse_u32((const char*)argv[0], &v) || v < 27 || v > 251)
    {
        user_at_response("+DLEN:ERR:usage");
        return 1;
    }

    if (ping_app_request_dle((uint16_t)v) != 0)
    {
        user_at_response("+DLEN:ERR:nolink");
        return 1;
    }

    put_str(buf, &pos, "+DLEN:REQ,");
    put_u32(buf, &pos, v);
    buf[pos] = '\0';
    user_at_response(buf);

    return 0;
}

/*==========================================================================
 * AT+RSSI
 *==========================================================================*/

int ping_at_rssi(uint8_t argc, uint8_t* argv[])
{
    char buf[32];
    uint16_t pos = 0;
    ping_stats_t st;

    (void)argc;
    (void)argv;

    ping_app_get_stats(&st);

    if (st.rssi == 127)
    {
        user_at_response("+RSSI:NA");
        return 0;
    }

    put_str(buf, &pos, "+RSSI:");
    put_i32(buf, &pos, st.rssi);
    buf[pos] = '\0';
    user_at_response(buf);

    return 0;
}
