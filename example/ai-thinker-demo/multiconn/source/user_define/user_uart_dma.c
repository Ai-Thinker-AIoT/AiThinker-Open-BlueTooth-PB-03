/**************************************************************************************************
    @file     user_uart_dma.c
    @brief    AT UART (UART1) TX DMA engine — see user_uart_dma.h for the
              handover rules.

    TX path in DMA mode:
              user_at_uart_send()
                -> ring buffer (copy, ISR/task safe)
                -> uart_dma_kick(): program GPDMA CH0 (mem -> UART1.THR)
                -> DMA terminal count event: advance tail, kick next chunk,
                   or release the port when the ring drains.

              No SDK source file is modified; the SDK's tx_buf engine is left
              untouched and keeps working in AT mode.
**************************************************************************************************/

#include <string.h>

#include "user_uart_dma.h"
#include "user_serial.h"
#include "error.h"
#include "mcu.h"
#include "bus_dev.h"
#include "uart.h"
#include "dma.h"
#include "pwrmgr.h"
#include "OSAL_Timers.h"

/*==========================================================================
 * Local macros / state
 *==========================================================================*/

#define RING_MASK                   (USER_UART_DMA_RING_SIZE - 1)

/* Safety net: if a DMA transfer never completes, drop the queued data and
 * restart the engine instead of stalling the UART forever.  One chunk takes
 * at most USER_UART_DMA_MAX_XFER * 10 bits / baud; allow a healthy margin. */
#define USER_UART_DMA_TIMEOUT_MS    \
    ((uint32_t)(USER_UART_DMA_MAX_XFER * 10u * 1000u / USER_AT_UART_BAUD) + 200u)

/* Channel-enable bit as seen in AP_DMA_MISC->ChEnReg (same test as dma.c). */
#define USER_UART_DMA_CH_BIT        (1UL << USER_UART_DMA_CH)

/* After this many wedged transfers the DMA path is considered unusable on
 * this device and the module permanently falls back to the SDK interrupt
 * engine (i.e. the pre-DMA behaviour), instead of producing silent data
 * loss in transparent mode. */
#define USER_UART_DMA_MAX_FAULTS    3

typedef enum
{
    UART_TX_OWNER_ISR = 0,      /* SDK hal_uart tx_buf engine      */
    UART_TX_OWNER_DMA,          /* this module's ring + DMA        */
} uart_tx_owner_t;

static uint8_t  s_ring[USER_UART_DMA_RING_SIZE];

static uint16_t s_head;         /* task/ISR write index              */
static uint16_t s_tail;         /* next byte handed to the DMA       */
static uint16_t s_used;         /* queued bytes, including in-flight */
static uint16_t s_inflight;     /* bytes covered by the running DMA  */

static volatile uart_tx_owner_t s_owner      = UART_TX_OWNER_ISR;
static volatile bool            s_want_dma   = false;   /* desired engine    */
static volatile bool            s_dma_busy   = false;
static volatile bool            s_uart_locked = false;  /* MOD_UART1 held    */
static volatile uint32_t        s_kick_ms;              /* last DMA start    */
static bool                     s_ready      = false;   /* DMA initialized   */
static bool                     s_fault      = false;   /* DMA unusable here */
static uint8_t                  s_fault_count;

/* Diagnostics: number of sends rejected because the ring was full. */
static uint32_t                 s_ring_full_cnt;

/*==========================================================================
 * Forward declarations
 *==========================================================================*/

static void uart_dma_evt(DMA_CH_t ch);
static void uart_dma_kick(void);
static void uart_dma_abort(void);
static void uart_dma_try_take_ownership(void);
static void uart_dma_try_release_ownership(void);

/*==========================================================================
 * Helpers
 *==========================================================================*/

static AP_UART_TypeDef* at_uart_regs(void)
{
    return (USER_AT_UART_INDEX == UART0) ? AP_UART0 : AP_UART1;
}

/*==========================================================================
 * Initialization
 *==========================================================================*/

void user_uart_dma_init(void)
{
    HAL_DMA_t cfg;

    if (s_ready)
        return;

    if (hal_dma_init() != PPlus_SUCCESS)
    {
        /* DMA unavailable — stay on the SDK interrupt engine permanently. */
        return;
    }

    cfg.dma_channel = USER_UART_DMA_CH;
    cfg.evt_handler = uart_dma_evt;

    if (hal_dma_init_channel(cfg) != PPlus_SUCCESS)
        return;

    s_head      = 0;
    s_tail      = 0;
    s_used      = 0;
    s_inflight  = 0;
    s_owner     = UART_TX_OWNER_ISR;
    s_want_dma  = false;
    s_dma_busy  = false;
    s_uart_locked = false;
    s_ready     = true;
}

/*==========================================================================
 * Public API
 *==========================================================================*/

bool user_uart_dma_handles_tx(void)
{
    if (!s_ready || s_fault)
        return false;

    return (s_owner == UART_TX_OWNER_DMA) || s_want_dma;
}

void user_uart_dma_enable(bool enable)
{
    if (!s_ready || s_fault)
        return;

    if (enable)
    {
        s_want_dma = true;
        uart_dma_try_take_ownership();
    }
    else
    {
        s_want_dma = false;
        uart_dma_try_release_ownership();
    }
}

void user_uart_dma_on_tx_complete(void)
{
    if (s_ready && s_want_dma)
        uart_dma_try_take_ownership();
}

uint16_t user_uart_dma_pending(void)
{
    return s_used;
}

uint32_t user_uart_dma_ring_full_count(void)
{
    return s_ring_full_cnt;
}

bool user_uart_dma_is_faulted(void)
{
    return s_fault;
}

int user_uart_dma_send(const uint8_t* data, uint16_t len)
{
    uint16_t first;
    uint16_t space;

    if (data == NULL || len == 0)
        return PPlus_ERR_INVALID_PARAM;

    if (!s_ready)
        return PPlus_ERR_NOT_SUPPORTED;

    if (s_fault)
        return PPlus_ERR_INVALID_STATE;     /* caller uses SDK engine */

    /* Recover a wedged transfer.
     *
     * Two cases are covered:
     *   - the channel is no longer enabled although we believe a transfer is
     *     running (stuck state, someone else stopped it).
     *   - a genuine DMA hang: no terminal count within one chunk time.
     * DMA errors are not reported by the SDK driver, so without this the
     * UART would stay stalled forever. */
    if (s_dma_busy &&
        (!(AP_DMA_MISC->ChEnReg & USER_UART_DMA_CH_BIT) ||
         ((osal_GetSystemClock() - s_kick_ms) > USER_UART_DMA_TIMEOUT_MS)))
    {
        uart_dma_abort();

        /* The abort may have declared the DMA path unusable; let the caller
         * fall back to the SDK engine for this send. */
        if (s_fault)
            return PPlus_ERR_INVALID_STATE;
    }

    if (s_want_dma)
    {
        /* Handover may still be pending if the TX-complete event was missed;
         * retry here so queued data cannot get stuck in the ring. */
        uart_dma_try_take_ownership();
    }
    else
    {
        /* AT mode but the port is still ours: hand it back if the UART has
         * completely drained, otherwise keep using DMA for this send. */
        uart_dma_try_release_ownership();

        if (s_owner == UART_TX_OWNER_ISR)
            return PPlus_ERR_INVALID_STATE;     /* caller uses SDK engine */
    }

    HAL_ENTER_CRITICAL_SECTION();

    if (s_owner == UART_TX_OWNER_ISR)
    {
        /* Ownership went back between the check above and here. */
        HAL_EXIT_CRITICAL_SECTION();
        return PPlus_ERR_INVALID_STATE;
    }

    space = (uint16_t)(USER_UART_DMA_RING_SIZE - s_used);

    if (len > space)
    {
        s_ring_full_cnt++;
        HAL_EXIT_CRITICAL_SECTION();
        return PPlus_ERR_NO_MEM;                /* caller reports BUSY */
    }

    /* Copy with wrap-around.  The ring is only written ahead of s_head, so
     * the region currently being read by the DMA is never touched. */
    first = (uint16_t)(USER_UART_DMA_RING_SIZE - s_head);
    if (first > len)
        first = len;

    memcpy(&s_ring[s_head], data, first);

    if (first < len)
        memcpy(&s_ring[0], &data[first], (uint16_t)(len - first));

    s_head = (uint16_t)((s_head + len) & RING_MASK);
    s_used = (uint16_t)(s_used + len);

    HAL_EXIT_CRITICAL_SECTION();

    uart_dma_kick();

    return PPlus_SUCCESS;
}

/*==========================================================================
 * Engine handover
 *==========================================================================*/

/**
 * @brief Take the port away from the SDK engine, if it is idle.
 *
 *        hal_uart_get_tx_ready() reports idle only after the last byte has
 *        been loaded into the THR FIFO, i.e. the software buffer is empty.
 *        Bytes still in the FIFO are sent before the DMA ones, so the order
 *        on the wire is preserved.
 */
static void uart_dma_try_take_ownership(void)
{
    if (!s_ready || s_fault || !s_want_dma)
        return;

    if (s_owner != UART_TX_OWNER_ISR)
        return;

    if (hal_uart_get_tx_ready(USER_AT_UART_INDEX) != PPlus_SUCCESS)
        return;

    /* Keep the SDK's THR-empty ISR away from THR while the DMA owns the
     * FIFO.  hal_uart_send_buff() re-enables ETBEI on the next AT-mode
     * send, so nothing has to be restored here. */
    at_uart_regs()->IER &= ~IER_ETBEI;

    s_owner = UART_TX_OWNER_DMA;

    uart_dma_kick();    /* flush whatever was queued during the handover */
}

/**
 * @brief Hand the port back to the SDK engine.
 *
 *        Only possible when nothing is queued, no DMA runs and the UART has
 *        shifted out everything: hal_uart_send_buff() fills up to 16 bytes
 *        into THR without checking the FIFO level and would drop bytes if
 *        the FIFO were still busy.
 */
static void uart_dma_try_release_ownership(void)
{
    if (!s_ready || s_want_dma)
        return;

    if (s_fault)
    {
        /* DMA is out of the picture: give the port back whenever the UART
         * has drained. */
        if ((at_uart_regs()->LSR & LSR_TEMT) && !s_dma_busy)
            s_owner = UART_TX_OWNER_ISR;

        return;
    }

    if (s_owner != UART_TX_OWNER_DMA)
        return;

    HAL_ENTER_CRITICAL_SECTION();

    if (s_dma_busy || (s_used != 0) || !(at_uart_regs()->LSR & LSR_TEMT))
    {
        HAL_EXIT_CRITICAL_SECTION();
        return;
    }

    /* ETBEI stays off while idle; the next hal_uart_send_buff() call
     * enables it again after prefilling the FIFO. */
    s_owner = UART_TX_OWNER_ISR;

    HAL_EXIT_CRITICAL_SECTION();
}

/*==========================================================================
 * DMA engine
 *==========================================================================*/

/**
 * @brief Start the next DMA chunk if the port is ours and the DMA is idle.
 *        Safe to call from task and ISR context.
 */
static void uart_dma_kick(void)
{
    DMA_CH_CFG_t cfg;
    uint16_t contig;
    bool need_lock   = false;
    bool need_unlock = false;

    if (!s_ready || s_dma_busy)
        return;

    if (s_owner != UART_TX_OWNER_DMA)
        return;

    HAL_ENTER_CRITICAL_SECTION();

    if (s_used == 0)
    {
        HAL_EXIT_CRITICAL_SECTION();
        return;
    }

    /* One contiguous run, capped by the channel limit and the ring end. */
    contig = (uint16_t)(USER_UART_DMA_RING_SIZE - s_tail);

    if (contig > s_used)
        contig = s_used;

    if (contig > USER_UART_DMA_MAX_XFER)
        contig = USER_UART_DMA_MAX_XFER;

    s_inflight  = contig;
    s_dma_busy  = true;
    s_kick_ms   = osal_GetSystemClock();

    /* Hold MOD_UART1 for the whole transfer: entering sleep re-initializes
     * the UART (uart_wakeup_process_1) and would clear the FIFO mid-stream. */
    if (!s_uart_locked)
    {
        s_uart_locked = true;
        need_lock     = true;
    }

    HAL_EXIT_CRITICAL_SECTION();

    if (need_lock)
        hal_pwrmgr_lock(MOD_UART1);

    /* Re-assert DMA ownership in case the UART was re-initialized by the
     * wakeup path (uart_wakeup_process_1 re-enables ETBEI). */
    at_uart_regs()->IER &= ~IER_ETBEI;

    memset(&cfg, 0, sizeof(cfg));

    cfg.transf_size  = contig;
    cfg.sinc         = DMA_INC_INC;         /* memory: advance           */
    cfg.src_tr_width = DMA_WIDTH_BYTE;
    cfg.src_msize    = DMA_BSIZE_1;
    cfg.src_addr     = (uint32_t)&s_ring[s_tail];
    cfg.dinc         = DMA_INC_NCHG;        /* UART THR: fixed address   */
    cfg.dst_tr_width = DMA_WIDTH_BYTE;
    cfg.dst_msize    = DMA_BSIZE_1;
    cfg.dst_addr     = (uint32_t)&(at_uart_regs()->THR);
    cfg.enable_int   = TRUE;

    if ((hal_dma_config_channel(USER_UART_DMA_CH, &cfg) != PPlus_SUCCESS) ||
        (hal_dma_start_channel(USER_UART_DMA_CH) != PPlus_SUCCESS))
    {
        HAL_ENTER_CRITICAL_SECTION();
        s_dma_busy = false;
        s_inflight = 0;

        /* Nothing is in flight; release the UART wake lock if the ring is
         * empty so the system can sleep. */
        if ((s_used == 0) && s_uart_locked)
        {
            s_uart_locked = false;
            need_unlock   = true;
        }

        HAL_EXIT_CRITICAL_SECTION();

        if (need_unlock)
            hal_pwrmgr_unlock(MOD_UART1);
    }
}

/**
 * @brief Drop everything that could not be sent and restart the engine.
 *        Last resort for a DMA/channel fault; the wire may show a truncated
 *        frame, the alternative would be a permanently stalled UART.
 */
static void uart_dma_abort(void)
{
    HAL_ENTER_CRITICAL_SECTION();

    s_dma_busy    = false;
    s_inflight    = 0;
    s_tail        = s_head;     /* discard the unsent tail */
    s_used        = 0;
    s_uart_locked = false;

    HAL_EXIT_CRITICAL_SECTION();

    hal_dma_stop_channel(USER_UART_DMA_CH);
    hal_pwrmgr_unlock(MOD_UART1);

    /* Repeated wedges mean the DMA cannot feed this UART on this device.
     * Degrade permanently to the SDK interrupt engine: transparent mode then
     * behaves exactly like it did before TX DMA existed, instead of losing
     * data silently. */
    if (s_fault_count < USER_UART_DMA_MAX_FAULTS)
        s_fault_count++;

    if (s_fault_count >= USER_UART_DMA_MAX_FAULTS)
    {
        s_fault = true;

        /* Only hand the port back once the FIFO has drained, so the SDK
         * engine does not overrun it (see the release rules). */
        if (at_uart_regs()->LSR & LSR_TEMT)
            s_owner = UART_TX_OWNER_ISR;
    }
}

/**
 * @brief DMA terminal-count callback (runs in the DMAC interrupt handler).
 */
static void uart_dma_evt(DMA_CH_t ch)
{
    bool need_unlock = false;

    if (ch != USER_UART_DMA_CH)
        return;

    HAL_ENTER_CRITICAL_SECTION();

    s_tail = (uint16_t)((s_tail + s_inflight) & RING_MASK);
    s_used = (uint16_t)(s_used - s_inflight);
    s_inflight = 0;
    s_dma_busy = false;

    /* Ring drained: the UART no longer needs to be kept awake. */
    if ((s_used == 0) && s_uart_locked)
    {
        s_uart_locked = false;
        need_unlock   = true;
    }

    HAL_EXIT_CRITICAL_SECTION();

    if (need_unlock)
        hal_pwrmgr_unlock(MOD_UART1);

    if (s_used != 0)
    {
        uart_dma_kick();
    }
    else if (!s_want_dma)
    {
        /* Usually still fails LSR.TEMT (last bytes are in the FIFO); the
         * handover then completes lazily on the next AT-mode send. */
        uart_dma_try_release_ownership();
    }
}
