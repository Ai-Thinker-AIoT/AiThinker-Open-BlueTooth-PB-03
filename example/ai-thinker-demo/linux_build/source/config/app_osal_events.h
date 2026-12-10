/**************************************************************************************************
 * @file    app_osal_events.h
 * @brief   Single source of truth for all OSAL event bitmasks of the application task.
 *
 * Centralizing event bit assignments prevents accidental bit collisions across
 * modules (bit 15 = 0x8000 is reserved by OSAL for SYS_EVENT_MSG).
 **************************************************************************************************/

#ifndef LINUX_BUILD_APP_OSAL_EVENTS_H
#define LINUX_BUILD_APP_OSAL_EVENTS_H

#define APP_EVT_START_DEVICE        0x0001u  /* Kick off GAPRole_StartDevice() */
#define APP_EVT_START_ADV           0x0002u  /* Enable advertising after GAPROLE_STARTED */
#define APP_EVT_OTA_REBOOT          0x0004u  /* Delayed entry into PhyPlus OTA bootloader */

#endif /* LINUX_BUILD_APP_OSAL_EVENTS_H */
