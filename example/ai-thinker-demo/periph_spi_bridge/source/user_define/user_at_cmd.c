/**************************************************************************************************
    @file     user_at_cmd.c
    @brief    AT commands for the SPI <-> BLE bridge demo.

              The AT UART is control/log only; bulk data goes over SPI0 slave.
              Commands:
                AT+SPI             show SPI/BLE bridge counters
                AT+SPI=1|0         enable/disable bridging
                AT+SPI=R           reset counters
                AT+STAT[=0]        same counters / reset
                AT+PHY=1|2         request LE 1M / 2M
                AT+DLEN=<27..251>  request data length
                AT+CONNINT=<units> request connection interval (1.25 ms units)
                AT+RST             software reset
**************************************************************************************************/

#include "user_at_cmd.h"
#include <string.h>
#include "OSAL.h"
#include "error.h"
#include "app_event.h"
#include "spi_bridge.h"
#include "spi_slave.h"
#include "uart_service.h"
#include "clock.h"          /* hal_system_soft_reset, WaitMs (AT+RST) */
#include "att.h"            /* ATT_GetCurrentMTUSize */
#include "hci.h"            /* HCI_LE_SetPhyMode / HCI_LE_SetDataLengthCmd */
#include "ll.h"             /* LE_1M_PHY / LE_2M_PHY */
#include "peripheral.h"     /* GAPRole_Get/SetParameter */

/*==========================================================================
 * Internal helpers
 *==========================================================================*/

static char nibble_to_hex(uint8_t nibble)
{
    nibble &= 0x0F;
    return (char)(nibble < 10 ? '0' + nibble : 'A' + (nibble - 10));
}

static void u16_to_hex4(char* dst, uint16_t val)
{
    dst[0] = nibble_to_hex((uint8_t)((val >> 12) & 0x0F));
    dst[1] = nibble_to_hex((uint8_t)((val >>  8) & 0x0F));
    dst[2] = nibble_to_hex((uint8_t)((val >>  4) & 0x0F));
    dst[3] = nibble_to_hex((uint8_t)( val        & 0x0F));
}

static void u8_to_hex2(char* dst, uint8_t val)
{
    dst[0] = nibble_to_hex((uint8_t)((val >> 4) & 0x0F));
    dst[1] = nibble_to_hex((uint8_t)( val       & 0x0F));
}

static uint16_t u32_to_dec(char* dst, uint32_t val)
{
    char tmp[10];
    uint8_t n = 0;
    uint16_t pos = 0;

    if (val == 0)
    {
        tmp[n++] = '0';
    }
    else
    {
        while (val > 0)
        {
            tmp[n++] = (char)('0' + (val % 10));
            val /= 10;
        }
    }

    while (n > 0)
    {
        dst[pos++] = tmp[--n];
    }

    return pos;
}

static uint16_t u16_to_dec(char* dst, uint16_t val)
{
    return u32_to_dec(dst, val);
}

static uint32_t parse_u32(const uint8_t* s)
{
    uint32_t v = 0;

    if (s == NULL)
    {
        return 0;
    }

    while (*s >= '0' && *s <= '9')
    {
        v = (v * 10u) + (uint32_t)(*s - '0');
        s++;
    }

    return v;
}

#define AT_INVALID_CONN     0xFFFF

static bool at_get_conn(uint16_t* conn)
{
    *conn = AT_INVALID_CONN;

    if (GAPRole_GetParameter(GAPROLE_CONNHANDLE, conn) != SUCCESS)
    {
        return FALSE;
    }

    return (*conn != AT_INVALID_CONN);
}

/*==========================================================================
 * BLE event -> AT unsolicited report
 *==========================================================================*/

static void write_ble_conn_info(char* buf, uint16_t pos,
                                uint16_t connHandle, uint8_t role, uint8_t perIdx)
{
    u16_to_hex4(&buf[pos], connHandle);  pos += 4;
    buf[pos++] = ',';
    buf[pos++] = (char)('0' + role);
    buf[pos++] = ',';
    buf[pos++] = (char)('0' + perIdx);
}

static void user_at_ble_event_handler(app_evt_type_t type, const void* data)
{
    char buf[96];
    uint16_t pos = 0;

    switch (type)
    {
    case APP_EVT_BLE_CONNECTED:
    {
        const ble_conn_evt_t* evt = (const ble_conn_evt_t*)data;
        const char* prefix = "+EVENT:BLE_CONNECTED,";
        uint16_t n = (uint16_t)strlen(prefix);

        memcpy(&buf[pos], prefix, n);
        pos += n;
        write_ble_conn_info(buf, pos, evt->connHandle, evt->role, evt->perIdx);
        pos += 9;       /* XXXX,R,PP */
        buf[pos] = '\0';
        break;
    }

    case APP_EVT_BLE_DISCONNECTED:
    {
        const ble_disconn_evt_t* evt = (const ble_disconn_evt_t*)data;
        const char* prefix = "+EVENT:BLE_DISCONNECTED,";
        uint16_t n = (uint16_t)strlen(prefix);

        memcpy(&buf[pos], prefix, n);
        pos += n;
        write_ble_conn_info(buf, pos, evt->connHandle, evt->role, evt->perIdx);
        pos += 9;
        buf[pos++] = ',';
        u8_to_hex2(&buf[pos], evt->reason);
        pos += 2;
        buf[pos] = '\0';
        break;
    }

    default:
        return;
    }

    user_at_response(buf);
}

void user_at_event_init(void)
{
    app_event_register(user_at_ble_event_handler);
}

/*==========================================================================
 * SPI / BLE counters
 *==========================================================================*/

static uint16_t format_spi_stats(char* buf)
{
    uint16_t pos = 0;

    memcpy(&buf[pos], "+SPI:EN=", 8); pos += 8;
    buf[pos++] = spi_bridge_enabled() ? '1' : '0';

    memcpy(&buf[pos], ",SRX=", 5); pos += 5;
    pos += u32_to_dec(&buf[pos], spi_slave_rx_bytes());

    memcpy(&buf[pos], ",STX=", 5); pos += 5;
    pos += u32_to_dec(&buf[pos], spi_slave_tx_bytes());

    memcpy(&buf[pos], ",FRM=", 5); pos += 5;
    pos += u32_to_dec(&buf[pos], spi_slave_frames());

    memcpy(&buf[pos], ",ERR=", 5); pos += 5;
    pos += u32_to_dec(&buf[pos], spi_slave_errors());

    memcpy(&buf[pos], ",UL=", 4); pos += 4;
    pos += u32_to_dec(&buf[pos], spi_bridge_ul_bytes());

    memcpy(&buf[pos], ",ULDROP=", 8); pos += 8;
    pos += u32_to_dec(&buf[pos], spi_bridge_ul_drops());

    memcpy(&buf[pos], ",RETRY=", 7); pos += 7;
    pos += u32_to_dec(&buf[pos], spi_bridge_retries());

    memcpy(&buf[pos], ",TXDROP=", 8); pos += 8;
    pos += u32_to_dec(&buf[pos], spi_bridge_tx_drops());

    memcpy(&buf[pos], ",RXDROP=", 8); pos += 8;
    pos += u32_to_dec(&buf[pos], spi_bridge_rx_drops());

    memcpy(&buf[pos], ",TXQ=", 5); pos += 5;
    pos += u16_to_dec(&buf[pos], spi_bridge_tx_used());

    memcpy(&buf[pos], ",RXQ=", 5); pos += 5;
    pos += u16_to_dec(&buf[pos], spi_bridge_rx_used());

    memcpy(&buf[pos], ",CONN=", 6); pos += 6;
    buf[pos++] = spi_bridge_is_connected() ? '1' : '0';

    memcpy(&buf[pos], ",ARM=", 5); pos += 5;
    buf[pos++] = spi_slave_is_armed() ? '1' : '0';

    buf[pos] = '\0';
    return pos;
}

/*==========================================================================
 * AT+TPUT: periodic throughput / loss report
 *==========================================================================*/

static bool     m_tput_on;
static uint32_t m_tput_period_ms = 1000;
static uint32_t m_tput_last_ms;
static uint32_t m_tput_last_srx, m_tput_last_stx, m_tput_last_ul;
static uint32_t m_tput_last_uld, m_tput_last_rxd, m_tput_last_txd;
static uint32_t m_tput_last_retry, m_tput_last_frm, m_tput_last_err;

static uint32_t tput_rate(uint32_t delta, uint32_t dt)
{
    return (uint32_t)(((unsigned long long)delta * 1000u) / dt);
}

static uint16_t tput_append_loss(char* buf, uint16_t pos,
                                 uint32_t drops, uint32_t offered)
{
    uint32_t pm = offered
                  ? (uint32_t)(((unsigned long long)drops * 1000u) / offered)
                  : 0u;

    if (pm > 1000u)
    {
        pm = 1000u;
    }

    pos += u32_to_dec(&buf[pos], pm / 10u);
    buf[pos++] = '.';
    buf[pos++] = (char)('0' + (pm % 10u));
    return pos;
}

static void tput_snapshot(void)
{
    m_tput_last_ms    = osal_GetSystemClock();
    m_tput_last_srx   = spi_slave_rx_bytes();
    m_tput_last_stx   = spi_slave_tx_bytes();
    m_tput_last_ul    = spi_bridge_ul_bytes();
    m_tput_last_uld   = spi_bridge_ul_drops();
    m_tput_last_rxd   = spi_bridge_rx_drops();
    m_tput_last_txd   = spi_bridge_tx_drops();
    m_tput_last_retry = spi_bridge_retries();
    m_tput_last_frm   = spi_slave_frames();
    m_tput_last_err   = spi_slave_errors();
}

static void tput_report(void)
{
    char buf[256];
    uint16_t pos = 0;
    uint32_t now = osal_GetSystemClock();
    uint32_t dt = now - m_tput_last_ms;
    uint32_t srx, stx, ul, uld, rxd, txd, retry, frm, err;
    uint32_t offered_u;

    if (dt == 0)
    {
        dt = 1;
    }

    srx   = spi_slave_rx_bytes()   - m_tput_last_srx;
    stx   = spi_slave_tx_bytes()   - m_tput_last_stx;
    ul    = spi_bridge_ul_bytes()  - m_tput_last_ul;
    uld   = spi_bridge_ul_drops()  - m_tput_last_uld;
    rxd   = spi_bridge_rx_drops()  - m_tput_last_rxd;
    txd   = spi_bridge_tx_drops()  - m_tput_last_txd;
    retry = spi_bridge_retries()   - m_tput_last_retry;
    frm   = spi_slave_frames()     - m_tput_last_frm;
    err   = spi_slave_errors()     - m_tput_last_err;

    offered_u = stx + txd;

    memcpy(&buf[pos], "+TPUT:dt=", 9); pos += 9;
    pos += u32_to_dec(&buf[pos], dt);

    memcpy(&buf[pos], ",SRX=", 5); pos += 5;
    pos += u32_to_dec(&buf[pos], tput_rate(srx, dt));

    memcpy(&buf[pos], ",STX=", 5); pos += 5;
    pos += u32_to_dec(&buf[pos], tput_rate(stx, dt));

    memcpy(&buf[pos], ",UL=", 4); pos += 4;
    pos += u32_to_dec(&buf[pos], tput_rate(ul, dt));

    memcpy(&buf[pos], ",LDROP=", 7); pos += 7;
    pos += u32_to_dec(&buf[pos], tput_rate(uld, dt));

    memcpy(&buf[pos], ",RXDROP=", 8); pos += 8;
    pos += u32_to_dec(&buf[pos], tput_rate(rxd, dt));

    memcpy(&buf[pos], ",TXDROP=", 8); pos += 8;
    pos += u32_to_dec(&buf[pos], tput_rate(txd, dt));

    memcpy(&buf[pos], ",RETRY=", 7); pos += 7;
    pos += u32_to_dec(&buf[pos], retry);

    memcpy(&buf[pos], ",FRM=", 5); pos += 5;
    pos += u32_to_dec(&buf[pos], tput_rate(frm, dt));

    memcpy(&buf[pos], ",ERR=", 5); pos += 5;
    pos += u32_to_dec(&buf[pos], tput_rate(err, dt));

    memcpy(&buf[pos], ",LOSSD=", 7); pos += 7;
    pos = tput_append_loss(&buf[0], pos, uld + rxd, srx);

    memcpy(&buf[pos], ",LOSSU=", 7); pos += 7;
    pos = tput_append_loss(&buf[0], pos, txd, offered_u);

    memcpy(&buf[pos], ",TXQ=", 5); pos += 5;
    pos += u16_to_dec(&buf[pos], spi_bridge_tx_used());

    memcpy(&buf[pos], ",RXQ=", 5); pos += 5;
    pos += u16_to_dec(&buf[pos], spi_bridge_rx_used());

    memcpy(&buf[pos], ",C=", 3); pos += 3;
    buf[pos++] = spi_bridge_is_connected() ? '1' : '0';

    memcpy(&buf[pos], ",A=", 3); pos += 3;
    buf[pos++] = spi_slave_is_armed() ? '1' : '0';

    memcpy(&buf[pos], ",N=", 3); pos += 3;
    {
        uint16_t conn = AT_INVALID_CONN;
        uint16_t mtu = 0;
        bool     notify_on = false;

        if (at_get_conn(&conn))
        {
            notify_on = UartService_IsNotifyEnabled(conn);
            mtu = ATT_GetCurrentMTUSize(conn);
        }

        buf[pos++] = notify_on ? '1' : '0';

        memcpy(&buf[pos], ",M=", 3); pos += 3;
        pos += u16_to_dec(&buf[pos], mtu);
    }

    buf[pos] = '\0';
    user_at_response(buf);

    tput_snapshot();
}

static void reset_stats(void)
{
    spi_bridge_reset_stats();
    spi_slave_reset_stats();
    tput_snapshot();        /* avoid an unsigned underflow after a reset */
}

/*==========================================================================
 * Command handlers
 *==========================================================================*/

static int cmd_help_handler(uint8_t argc, uint8_t* argv[])
{
    uint8_t i;

    (void)argc;
    (void)argv;

    for (i = 0; i < g_user_at_cmd_count; i++)
    {
        if (g_user_at_cmd_table[i].name == NULL)
        {
            break;
        }

        user_at_response(g_user_at_cmd_table[i].desc);
    }

    return 0;
}

static int cmd_version_handler(uint8_t argc, uint8_t* argv[])
{
    (void)argc;
    (void)argv;
    user_at_response("+VERSION:PB-03-SDK-V3.1.5,SPI-BRIDGE-v0.1");
    return 0;
}

static int cmd_echo_handler(uint8_t argc, uint8_t* argv[])
{
    (void)argc;
    (void)argv;
    user_at_response("+ECHO:on");
    return 0;
}

static int cmd_set_handler(uint8_t argc, uint8_t* argv[])
{
    (void)argc;
    (void)argv;
    user_at_response("+SET:not used in SPI bridge demo");
    return 0;
}

/**
 * AT+SPI             -> counters
 * AT+SPI=1|0         -> enable/disable
 * AT+SPI=R           -> reset counters
 */
static int cmd_spi_handler(uint8_t argc, uint8_t* argv[])
{
    char buf[256];

    if (argc >= 1 && argv[0] != NULL)
    {
        if (argv[0][0] == '0')
        {
            spi_bridge_set_enabled(FALSE);
            user_at_response("+SPI:OFF");
            return 0;
        }

        if (argv[0][0] == '1')
        {
            spi_bridge_set_enabled(TRUE);
            user_at_response("+SPI:ON");
            return 0;
        }

        if (argv[0][0] == 'R' || argv[0][0] == 'r')
        {
            reset_stats();
            user_at_response("+SPI:RESET");
            return 0;
        }

        return 1;
    }

    (void)format_spi_stats(buf);
    user_at_response(buf);
    return 0;
}

/**
 * AT+STAT       -> same counters as AT+SPI
 * AT+STAT=0     -> reset counters
 */
static int cmd_stat_handler(uint8_t argc, uint8_t* argv[])
{
    char buf[256];

    if (argc >= 1 && argv[0] != NULL && argv[0][0] == '0')
    {
        reset_stats();
        user_at_response("+STAT:RESET");
        return 0;
    }

    (void)format_spi_stats(buf);
    user_at_response(buf);
    return 0;
}

/**
 * AT+TPUT          -> one-shot throughput/loss report
 * AT+TPUT=1|0      -> start (1 s period) / stop periodic report
 * AT+TPUT=<sec>    -> start with period sec (1..60)
 */
void user_at_cmd_tput_start(uint32_t period_ms)
{
    uint8_t task_id = user_at_task_id();

    if (task_id == 0xFF)
    {
        return;
    }

    if (period_ms < 1000u)
    {
        period_ms = 1000u;
    }
    else if (period_ms > 60000u)
    {
        period_ms = 60000u;
    }

    m_tput_period_ms = period_ms;
    m_tput_on = true;
    tput_snapshot();
    (void)osal_stop_timerEx(task_id, USER_TPUT_EVT);
    (void)osal_start_timerEx(task_id, USER_TPUT_EVT, m_tput_period_ms);
}

static int cmd_tput_handler(uint8_t argc, uint8_t* argv[])
{
    uint8_t  task_id;
    char     b[24];
    uint16_t p = 0;
    uint32_t sec;

    if (argc == 0 || argv[0] == NULL || argv[0][0] == '\0')
    {
        tput_report();
        return 0;
    }

    if (argv[0][0] == '0')
    {
        m_tput_on = false;
        (void)osal_stop_timerEx(user_at_task_id(), USER_TPUT_EVT);
        user_at_response("+TPUT:OFF");
        return 0;
    }

    sec = parse_u32(argv[0]);

    if (sec == 0)
    {
        sec = 1;
    }
    else if (sec > 60)
    {
        sec = 60;
    }

    m_tput_period_ms = sec * 1000u;

    task_id = user_at_task_id();

    if (task_id == 0xFF)
    {
        user_at_response("+TPUT:ERR:no task");
        return 1;
    }

    user_at_cmd_tput_start(m_tput_period_ms);

    memcpy(&b[p], "+TPUT:ON,", 9); p += 9;
    p += u32_to_dec(&b[p], m_tput_period_ms);
    b[p] = '\0';
    user_at_response(b);
    return 0;
}

uint16_t user_at_cmd_process_event(uint16_t events)
{
    if ((events & USER_TPUT_EVT) == 0)
    {
        return events;
    }

    if (m_tput_on)
    {
        uint8_t task_id = user_at_task_id();

        tput_report();

        if (task_id != 0xFF)
        {
            (void)osal_start_timerEx(task_id, USER_TPUT_EVT, m_tput_period_ms);
        }
    }

    return (events ^ USER_TPUT_EVT);
}

static int cmd_phy_handler(uint8_t argc, uint8_t* argv[])
{
    uint16_t conn;
    uint8_t  phy;

    if (argc < 1 || argv[0] == NULL || argv[0][0] == '\0')
    {
        user_at_response("+PHY:usage AT+PHY=1|2");
        return 1;
    }

    if (!at_get_conn(&conn))
    {
        user_at_response("+PHY:ERR:no link");
        return 1;
    }

    if (argv[0][0] == '2')
    {
        phy = LE_2M_PHY;
    }
    else if (argv[0][0] == '1')
    {
        phy = LE_1M_PHY;
    }
    else
    {
        user_at_response("+PHY:ERR:use 1 or 2");
        return 1;
    }

    if (HCI_LE_SetPhyMode(conn, 0x00, phy, phy, 0x0000) != SUCCESS)
    {
        user_at_response("+PHY:ERR:busy");
        return 1;
    }

    user_at_response(phy == LE_2M_PHY ? "+PHY:2M" : "+PHY:1M");
    return 0;
}

static int cmd_dlen_handler(uint8_t argc, uint8_t* argv[])
{
    uint16_t conn;
    uint16_t len;
    uint16_t tx_time;

    if (argc < 1 || argv[0] == NULL)
    {
        user_at_response("+DLEN:usage AT+DLEN=251");
        return 1;
    }

    if (!at_get_conn(&conn))
    {
        user_at_response("+DLEN:ERR:no link");
        return 1;
    }

    len = (uint16_t)parse_u32(argv[0]);

    if (len < 27)
    {
        len = 27;
    }
    else if (len > 251)
    {
        len = 251;
    }

    tx_time = (uint16_t)((len + 14u) << 3);

    if (HCI_LE_SetDataLengthCmd(conn, len, tx_time) != SUCCESS)
    {
        user_at_response("+DLEN:ERR:busy");
        return 1;
    }

    user_at_response("+DLEN:REQ");
    return 0;
}

static int cmd_connint_handler(uint8_t argc, uint8_t* argv[])
{
    uint16_t units;
    uint16_t latency = 0;
    uint16_t timeout = 500;
    uint8_t  req = TRUE;

    if (argc < 1 || argv[0] == NULL)
    {
        user_at_response("+CONNINT:usage AT+CONNINT=6|8|12");
        return 1;
    }

    units = (uint16_t)parse_u32(argv[0]);

    if (units < 6)
    {
        units = 6;
    }
    else if (units > 3200)
    {
        units = 3200;
    }

    (void)GAPRole_SetParameter(GAPROLE_MIN_CONN_INTERVAL, sizeof(uint16), &units);
    (void)GAPRole_SetParameter(GAPROLE_MAX_CONN_INTERVAL, sizeof(uint16), &units);
    (void)GAPRole_SetParameter(GAPROLE_SLAVE_LATENCY, sizeof(uint16), &latency);
    (void)GAPRole_SetParameter(GAPROLE_TIMEOUT_MULTIPLIER, sizeof(uint16), &timeout);
    (void)GAPRole_SetParameter(GAPROLE_PARAM_UPDATE_REQ, sizeof(uint8), &req);

    user_at_response("+CONNINT:REQ");
    return 0;
}

static int cmd_reset_handler(uint8_t argc, uint8_t* argv[])
{
    (void)argc;
    (void)argv;

    user_at_response("+RST:OK");
    WaitMs(20);
    hal_system_soft_reset();

    return 0;
}

/*==========================================================================
 * Command table
 *==========================================================================*/

const user_at_cmd_t g_user_at_cmd_table[] =
{
    { "+HELP",       "AT+HELP - list all commands",  cmd_help_handler        },
    { "+VERSION",    "AT+VERSION - firmware version",cmd_version_handler     },
    { "+ECHO",       "AT+ECHO - echo (fixed: on)",   cmd_echo_handler        },
    { "+SET",        "AT+SET - reserved",            cmd_set_handler         },
    { "+SPI",        "AT+SPI[=1|0|R] - SPI bridge counters/enable/reset", cmd_spi_handler },
    { "+STAT",       "AT+STAT[=0] - same as AT+SPI / reset", cmd_stat_handler },
    { "+TPUT",       "AT+TPUT[=1|0|<sec>] - throughput/loss report", cmd_tput_handler },
    { "+PHY",        "AT+PHY=1|2 - request LE 1M/2M PHY", cmd_phy_handler },
    { "+DLEN",       "AT+DLEN=<27..251> - request data length", cmd_dlen_handler },
    { "+CONNINT",    "AT+CONNINT=<1.25ms units> - request connection interval", cmd_connint_handler },
    { "+RST",        "AT+RST - software reset",      cmd_reset_handler       },

    { NULL,          NULL,                           NULL                    },
};

const uint8_t g_user_at_cmd_count =
    (uint8_t)(sizeof(g_user_at_cmd_table) / sizeof(g_user_at_cmd_table[0]) - 1);
