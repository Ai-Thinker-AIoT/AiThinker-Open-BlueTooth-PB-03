/**************************************************************************************************
 * @file    bsp_pwr.h
 * @brief   Low-power sleep control wrapper around PHY6222 pwrmgr (MOD_USR1).
 **************************************************************************************************/

#ifndef LINUX_BUILD_BSP_PWR_H
#define LINUX_BUILD_BSP_PWR_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Register MOD_USR1 sleep/wakeup hooks and apply initial sleep policy. */
void bsp_pwr_init(bool allow_sleep_by_default);

/** Allow (true) or block (false) deep sleep between BLE events. */
int bsp_pwr_set_sleep(bool enable);

/** Return true if MOD_USR1 currently allows deep sleep. */
bool bsp_pwr_is_sleep_enabled(void);

#ifdef __cplusplus
}
#endif

#endif /* LINUX_BUILD_BSP_PWR_H */
