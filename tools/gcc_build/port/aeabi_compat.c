/**************************************************************************************************
 * @file    aeabi_compat.c
 * @brief   SRAM-resident ARM AEABI runtime shims required when linking Keil ARMCC
 *          prebuilt archives (lib/rf.lib, lib/ble_host.lib) with arm-none-eabi-gcc.
 **************************************************************************************************/

#include <stddef.h>
#include <stdint.h>

#define PORT_SRAM_CODE __attribute__((section("_section_sram_code_"), used))

PORT_SRAM_CODE void __aeabi_memcpy(void *dest, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dest;
    const uint8_t *s = (const uint8_t *)src;

    while (n > 0u)
    {
        *d++ = *s++;
        n--;
    }
}

PORT_SRAM_CODE void __aeabi_memcpy4(void *dest, const void *src, size_t n)
{
    uint32_t *d32 = (uint32_t *)dest;
    const uint32_t *s32 = (const uint32_t *)src;

    while (n >= 4u)
    {
        *d32++ = *s32++;
        n -= 4u;
    }

    uint8_t *d8 = (uint8_t *)d32;
    const uint8_t *s8 = (const uint8_t *)s32;
    while (n > 0u)
    {
        *d8++ = *s8++;
        n--;
    }
}

PORT_SRAM_CODE void __aeabi_memclr(void *dest, size_t n)
{
    uint8_t *d = (uint8_t *)dest;

    while (n > 0u)
    {
        *d++ = 0u;
        n--;
    }
}

PORT_SRAM_CODE void __aeabi_memclr4(void *dest, size_t n)
{
    uint32_t *d32 = (uint32_t *)dest;

    while (n >= 4u)
    {
        *d32++ = 0u;
        n -= 4u;
    }

    uint8_t *d8 = (uint8_t *)d32;
    while (n > 0u)
    {
        *d8++ = 0u;
        n--;
    }
}

PORT_SRAM_CODE uint32_t __aeabi_uread4(const void *src)
{
    const uint8_t *p = (const uint8_t *)src;

    return ((uint32_t)p[0])       |
           ((uint32_t)p[1] << 8)  |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}
