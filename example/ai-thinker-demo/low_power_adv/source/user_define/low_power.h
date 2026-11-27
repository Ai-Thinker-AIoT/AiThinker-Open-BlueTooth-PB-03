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

    IMPORTANT - hardware peripherals and sleep:
              Do NOT initialize or use other hardware peripherals (UART, SPI,
              I2C, PWM, ADC, etc.) while low power is ON.  Enabling them while
              the Link Layer is sleeping can prevent the device from
              advertising/accepting a connection (observed as a BLE connection
              failure).

              GPIO interrupts are allowed.  A GPIO ISR may call
              hal_pwrmgr_lock(MOD_USR1) to block sleep directly (do not log
              from the ISR); restore low power later from task context.

              Use the helpers below around peripheral access:

                  bool was_on = low_power_acquire_peripheral(); // blocks sleep
                  ... init / use the peripheral ...
                  low_power_release_peripheral(was_on);          // restore

              The sleep/wakeup hooks (registered with hal_pwrmgr_register) set
              the internal state queried by low_power_is_sleeping().  Keep those
              hooks short: save/restore your peripheral state, never block,
              never enable a new peripheral from the sleep hook.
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

/* TRUE when low power is ON (sleep allowed). */
bool low_power_is_enabled(void);

/* TRUE while the module is inside the sleep hook (about to sleep / not yet
   fully woken).  Mainly for diagnostics and state logging. */
bool low_power_is_sleeping(void);

/* Before using another hardware peripheral, call this to block sleep.
   Returns the previous low-power state (TRUE = was ON), which must be passed
   to low_power_release_peripheral() when the peripheral is no longer used. */
bool low_power_acquire_peripheral(void);

/* Restore the state returned by low_power_acquire_peripheral(). */
void low_power_release_peripheral(bool restore_low_power);

#endif /* __LOW_POWER_H__ */
