/**************************************************************************************************
 * @file    bsp_pwr.c
 * @brief   Low-power sleep control wrapper (MOD_USR1).
 *
 * Sleep/wakeup hooks are placed in SRAM (__ATTR_SECTION_SRAM__) so they remain
 * safe across XIP/Flash power-down and wakeup transitions.
 **************************************************************************************************/

#include "bsp_pwr.h"

#include "error.h"
#include "log.h"
#include "pwrmgr.h"
#include "types.h"

#define BSP_PWR_MOD     MOD_USR1

static bool s_registered = false;
static volatile bool s_in_sleep = false;

static void __ATTR_SECTION_SRAM__ bsp_pwr_sleep_hook(void)
{
    s_in_sleep = true;
}

static void __ATTR_SECTION_SRAM__ bsp_pwr_wakeup_hook(void)
{
    s_in_sleep = false;
}

void bsp_pwr_init(bool allow_sleep_by_default)
{
    int ret = hal_pwrmgr_register(BSP_PWR_MOD, bsp_pwr_sleep_hook, bsp_pwr_wakeup_hook);
    if ((ret == PPlus_SUCCESS) || (ret == PPlus_ERR_INVALID_STATE))
    {
        s_registered = true;
    }
    else
    {
        LOG("[PWR] register MOD_USR1 failed: %d\n", ret);
    }

    (void)bsp_pwr_set_sleep(allow_sleep_by_default);
}

int bsp_pwr_set_sleep(bool enable)
{
    int ret;

    if (!s_registered)
    {
        return PPlus_ERR_NOT_REGISTED;
    }

    if (enable)
    {
        ret = hal_pwrmgr_unlock(BSP_PWR_MOD);
    }
    else
    {
        ret = hal_pwrmgr_lock(BSP_PWR_MOD);
    }

    LOG("[PWR] sleep %s\n", enable ? "ON (allowed)" : "OFF (blocked)");
    return ret;
}

bool bsp_pwr_is_sleep_enabled(void)
{
    if (!s_registered)
    {
        return false;
    }
    return !hal_pwrmgr_is_lock(BSP_PWR_MOD);
}
