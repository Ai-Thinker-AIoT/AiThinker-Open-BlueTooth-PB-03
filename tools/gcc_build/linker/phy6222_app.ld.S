/*
 * Parameterized Keil5 scatter_load.sct equivalent GNU ld script for PHY6222 / PHY6252 (PB-03).
 *
 * Preprocessed by tools/gcc_build/mk/linker.mk via `$(CC) -E -P -x c -undef` into $(BUILD_DIR)/app.ld.
 * Memory layout matches Keil MDK5 builds so the resulting multi-region .hex is directly
 * compatible with ROM boot, PhyPlusKit, and PhyPlus original OTA_internal_flash.
 */

#ifndef LD_ER_IROM1_LEN
#define LD_ER_IROM1_LEN        0xA7C8
#endif

#ifndef LD_HAS_ER_IROM2
#define LD_HAS_ER_IROM2        1
#endif

#ifndef LD_ER_IROM2_ORIGIN
#define LD_ER_IROM2_ORIGIN     0x1FFFC000
#endif

#ifndef LD_ER_IROM2_LEN
#define LD_ER_IROM2_LEN        0x4000
#endif

#ifndef LD_ER_ROM_XIP_ORIGIN
#define LD_ER_ROM_XIP_ORIGIN   0x11020000
#endif

#ifndef LD_ER_ROM_XIP_LEN
#define LD_ER_ROM_XIP_LEN      0x20000
#endif

#ifndef LD_USE_BLE_HOST
#define LD_USE_BLE_HOST        1
#endif

#ifndef LD_XIP_CONSTDATA
#define LD_XIP_CONSTDATA       0
#endif

#ifndef LD_XIP_SOFTFLOAT
#define LD_XIP_SOFTFLOAT       1
#endif

#ifndef LD_CHECK_SLEEP_SRAM
#define LD_CHECK_SLEEP_SRAM    0
#endif

MEMORY
{
    JUMP_TABLE    (rwx) : ORIGIN = 0x1FFF0000, LENGTH = 0x0400
    GLOBAL_CONFIG (rw)  : ORIGIN = 0x1FFF0400, LENGTH = 0x0400
    ER_IROM1      (rwx) : ORIGIN = 0x1FFF1838, LENGTH = LD_ER_IROM1_LEN
#if LD_HAS_ER_IROM2
    ER_IROM2      (rwx) : ORIGIN = LD_ER_IROM2_ORIGIN, LENGTH = LD_ER_IROM2_LEN
#endif
    ER_ROM_XIP    (rx)  : ORIGIN = LD_ER_ROM_XIP_ORIGIN, LENGTH = LD_ER_ROM_XIP_LEN
}

OUTPUT_ARCH(arm)
ENTRY(Reset_Handler)

SECTIONS
{
    /* 1. ROM jump table at 0x1FFF0000 */
    .jump_table : ALIGN(4)
    {
        KEEP(*(jump_table_mem_area))
    } > JUMP_TABLE

    /* 2. Global configuration block at 0x1FFF0400 (ZI, zeroed in Reset_Handler) */
    .global_config (NOLOAD) : ALIGN(4)
    {
        _sgcfg = .;
        KEEP(*(global_config_area))
        . = ALIGN(4);
        _egcfg = .;
    } > GLOBAL_CONFIG

    /* 3. Flash XIP code & rodata (mirrors Keil ER_ROM_XIP) */
    .er_rom_xip : ALIGN(4)
    {
#if LD_USE_BLE_HOST
        /* Prebuilt BLE Host library RO sections */
        *libble_host_gnu.a:gatt*.o(.text .text.* i.* .rodata .rodata.* .constdata .constdata.* .conststring .conststring.*)
        *libble_host_gnu.a:l2cap*.o(.text .text.* i.* .rodata .rodata.* .constdata .constdata.* .conststring .conststring.*)
        *libble_host_gnu.a:att*.o(.text .text.* i.* .rodata .rodata.* .constdata .constdata.* .conststring .conststring.*)
        *libble_host_gnu.a:linkdb.o(.text .text.* i.* .rodata .rodata.* .constdata .constdata.* .conststring .conststring.*)
        *libble_host_gnu.a:sm*.o(.text .text.* i.* .rodata .rodata.* .constdata .constdata.* .conststring .conststring.*)
        *libble_host_gnu.a:gap*.o(.text .text.* i.* .rodata .rodata.* .constdata .constdata.* .conststring .conststring.*)
#endif

        /* Per-application XIP object list generated from XIP_OBJS */
        INCLUDE xip_objs.ld

#if LD_XIP_SOFTFLOAT
        /* GCC IEEE-754 soft-float helpers (non-ISR/non-flash, saves ~4.8 KB SRAM when double/float is used) */
        *libgcc.a:*df*.o(.text .text.* .rodata .rodata.*)
        *libgcc.a:*sf*.o(.text .text.* .rodata .rodata.*)
        *libgcc.a:_clz*.o(.text .text.* .rodata .rodata.*)
#endif

        /* Explicit XIP sections */
        *(_section_xip_code_ _func_xip_code_.*)
#if LD_XIP_CONSTDATA
        *(.constdata .constdata.*)
#endif
        . = ALIGN(4);
    } > ER_ROM_XIP

#if LD_HAS_ER_IROM2
    /* 4. RF DTM / direct test region (mirrors Keil ER_IROM2) */
    .er_irom2 : ALIGN(4)
    {
        *rf_phy_driver.o(i.rf_phy_dtm* i.rf_phy_direct_*)
        . = ALIGN(4);
    } > ER_IROM2
#endif

    /* 5. Main SRAM region at 0x1FFF1838 (vector table + SRAM code + rodata + data) */
    .er_irom1 : ALIGN(4)
    {
        KEEP(*(.isr_vector))
        *(_section_standby_code_)
        *(_section_sram_code_)
        *(.text .text.* i.*)
        *(.rodata .rodata.* .constdata .constdata.* .conststring .conststring.*)
        *(.data .data.* .data_*)
        . = ALIGN(4);
        _er_irom1_load_end = .;
    } > ER_IROM1

    ASSERT(__Vectors == 0x1FFF1838, "Vector table MUST start at 0x1FFF1838 for ROM/OTA boot!")

    /* 6. Zero-initialized data + stack */
    .bss (NOLOAD) : ALIGN(4)
    {
        _sbss = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4);
        _ebss = .;
        PROVIDE(end = .);
        PROVIDE(_end = .);
    } > ER_IROM1

    .stack (NOLOAD) : ALIGN(8)
    {
        KEEP(*(.stack))
        _sram_end = .;
    } > ER_IROM1

#if LD_CHECK_SLEEP_SRAM
    ASSERT(_sram_end <= 0x1FFFC000, "SLEEP=1 requires ER_IROM1 + .bss + .stack <= 0x1FFFC000 (RET_SRAM0|RET_SRAM1)!")
#endif

    /DISCARD/ :
    {
        *(.ARM.exidx* .ARM.extab*)
    }
}
