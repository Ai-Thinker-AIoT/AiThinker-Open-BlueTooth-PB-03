/**************************************************************************************************
    @file     low_power.h
    @brief    Software-controlled low-power switch for the low_power_adv demo.

              The switch maps directly to the SDK power manager:

                low power ON  -> hal_pwrmgr_unlock(MOD_USR1)  -> sleep allowed
                low power OFF -> hal_pwrmgr_lock(MOD_USR1)    -> sleep blocked

              MOD_USR1 is free in this demo because the SDK key driver
              (components/driver/key/key.c) is compiled but key_init() is never
              called.  Do not call key_init() here: the key driver also uses
              MOD_USR1 and its unlock-on-release would override "low power OFF".
**************************************************************************************************/

#ifndef __LOW_POWER_H__
#define __LOW_POWER_H__

#include "types.h"

/* Power-on default: 1 = low power ON (sleep allowed), 0 = stay awake */
#ifndef LOW_POWER_DEFAULT_ON
#define LOW_POWER_DEFAULT_ON        1
#endif

void low_power_init(void);

/* enable = TRUE  -> allow sleep (low power ON)
   enable = FALSE -> block sleep (low power OFF) */
int  low_power_set(bool enable);

int  low_power_toggle(void);
bool low_power_is_enabled(void);

#endif /* __LOW_POWER_H__ */
