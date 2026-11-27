/**************************************************************************************************
    @file     low_power.c
    @brief    Software-controlled low-power switch (MOD_USR1).

              This file intentionally keeps all power-manager details here so the
              application code only calls low_power_set() / low_power_is_enabled().
**************************************************************************************************/

#include "low_power.h"
#include "pwrmgr.h"
#include "error.h"
#include "log.h"

#define LOW_POWER_PWRMGR_MOD        MOD_USR1

#if !defined(CFG_SLEEP_MODE) || (CFG_SLEEP_MODE != PWR_MODE_SLEEP)
    #warning "low_power_adv: CFG_SLEEP_MODE must be PWR_MODE_SLEEP, otherwise MOD_USR1 has no effect"
#endif

static bool s_registered = FALSE;
static volatile bool s_in_sleep = FALSE;

/*
 * Sleep hook: called by hal_pwrmgr_sleep_process() just before the Link Layer
 * sleeps.  Keep it short.  Put user peripherals into a safe state here, but do
 * NOT enable a new peripheral and do not block.
 */
static void low_power_sleep_handler(void)
{
    s_in_sleep = TRUE;

    /* USER HOOK: save/disable your peripherals here. */
}

/*
 * Wakeup hook: called after the clocks and IRQ priorities are restored.
 * Restore user peripherals here if required.
 */
static void low_power_wakeup_handler(void)
{
    s_in_sleep = FALSE;

    /* USER HOOK: restore your peripherals here. */
}

void low_power_init(void)
{
    int ret;

    ret = hal_pwrmgr_register(LOW_POWER_PWRMGR_MOD,
                              low_power_sleep_handler,
                              low_power_wakeup_handler);

    if ((ret == PPlus_SUCCESS) || (ret == PPlus_ERR_INVALID_STATE))
    {
        s_registered = TRUE;
    }
    else
    {
        LOG("[LP] register MOD_USR1 failed: %d\r\n", ret);
    }

#if (LOW_POWER_DEFAULT_ON)
    (void)low_power_set(TRUE);
#else
    (void)low_power_set(FALSE);
#endif
}

int low_power_set(bool enable)
{
    int ret;

    if (!s_registered)
    {
        return PPlus_ERR_NOT_REGISTED;
    }

    if (enable)
    {
        ret = hal_pwrmgr_unlock(LOW_POWER_PWRMGR_MOD);   /* sleep allowed */
    }
    else
    {
        ret = hal_pwrmgr_lock(LOW_POWER_PWRMGR_MOD);     /* sleep blocked */
    }

    LOG("[LP] %s, sleep %s\r\n",
        enable ? "ON" : "OFF",
        enable ? "allowed" : "blocked");

    return ret;
}

int low_power_toggle(void)
{
    return low_power_set(!low_power_is_enabled());
}

bool low_power_is_enabled(void)
{
    if (!s_registered)
    {
        return FALSE;
    }

    return !hal_pwrmgr_is_lock(LOW_POWER_PWRMGR_MOD);
}

bool low_power_is_sleeping(void)
{
    return s_in_sleep;
}

bool low_power_acquire_peripheral(void)
{
    bool was_enabled = low_power_is_enabled();

    if (was_enabled)
    {
        /* Block sleep before touching another hardware peripheral. */
        (void)low_power_set(FALSE);
    }

    return was_enabled;
}

void low_power_release_peripheral(bool restore_low_power)
{
    if (restore_low_power)
    {
        (void)low_power_set(TRUE);
    }
}
