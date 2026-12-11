/**************************************************************************************************
 * @file    flash_gcc_wrap.c
 * @brief   GCC translation-unit wrapper for read-only SDK components/driver/flash/flash.c.
 *
 * SDK flash.h declares `extern int spif_write_dma(...)` while flash.c defines
 * `static int spif_write_dma(...)`. ARMCC accepts this, whereas GCC rejects a
 * static definition following an extern declaration. Renaming the file-local
 * function keeps components/ completely untouched.
 **************************************************************************************************/

#include "rom_sym_def.h"
#include "types.h"
#include "flash.h"

#undef spif_write_dma
#define spif_write_dma _sdk_local_spif_write_dma

#include "flash.c"
