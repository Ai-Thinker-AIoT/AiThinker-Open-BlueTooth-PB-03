/**************************************************************************************************
 * @file    app_bootstrap.h
 * @brief   OSAL application task entry and module composition root.
 **************************************************************************************************/

#ifndef LINUX_BUILD_APP_BOOTSTRAP_H
#define LINUX_BUILD_APP_BOOTSTRAP_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Initialize all application modules and wire their interfaces. */
void app_bootstrap_init(uint8 task_id);

/** OSAL event processor for the application task. */
uint16 app_bootstrap_process_event(uint8 task_id, uint16 events);

/** Start OSAL system (called from main.c, never returns). */
int app_main(void);

#ifdef __cplusplus
}
#endif

#endif /* LINUX_BUILD_APP_BOOTSTRAP_H */
