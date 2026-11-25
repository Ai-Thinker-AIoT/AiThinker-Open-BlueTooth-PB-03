/**************************************************************************************************
    @file     ai_devinfo.h
    @brief    AI-Thinker Device Information Service (0x180A).

              This is a local copy of the SDK DevInfo service so that the
              manufacturer / model / revision strings can be set to AI-Thinker
              values without modifying components/profiles/DevInfo/.

              The SDK's DevInfo_SetParameter() only supports DEVINFO_SYSTEM_ID;
              all string characteristics are compile-time constants there.
**************************************************************************************************/

#ifndef __AI_DEVINFO_H__
#define __AI_DEVINFO_H__

#include "bcomdef.h"
#include "types.h"
#include "devinfoservice.h"      /* DEVINFO_* parameter IDs and lengths */

#ifdef __cplusplus
extern "C" {
#endif

bStatus_t AiDevInfo_AddService(void);

/* Only DEVINFO_SYSTEM_ID is writable, same as the SDK implementation. */
bStatus_t AiDevInfo_SetParameter(uint8 param, uint8 len, void* value);
bStatus_t AiDevInfo_GetParameter(uint8 param, void* value);

/* Serial number is a 12-character string (the module MAC, no separators). */
bStatus_t AiDevInfo_SetSerialNumber(const uint8* str, uint8 len);

#ifdef __cplusplus
}
#endif

#endif /* __AI_DEVINFO_H__ */
