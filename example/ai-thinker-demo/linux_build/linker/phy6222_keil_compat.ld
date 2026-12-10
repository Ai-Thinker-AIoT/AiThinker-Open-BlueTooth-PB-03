/*
 * Keil5 scatter_load.sct 1:1 equivalent GNU ld script for PHY6222 / PHY6252 (PB-03).
 *
 * Memory layout matches Keil MDK5 builds so the resulting multi-region .hex is
 * directly compatible with ROM boot, PhyPlusKit, and PhyPlus original
 * OTA_internal_flash (which jumps to the vector table at 0x1FFF1838).
 */

MEMORY
{
    JUMP_TABLE    (rwx) : ORIGIN = 0x1FFF0000, LENGTH = 0x0400
    GLOBAL_CONFIG (rw)  : ORIGIN = 0x1FFF0400, LENGTH = 0x0400
    ER_IROM1      (rwx) : ORIGIN = 0x1FFF1838, LENGTH = 0xA7C8
    ER_IROM2      (rwx) : ORIGIN = 0x1FFFC000, LENGTH = 0x4000
    ER_ROM_XIP    (rx)  : ORIGIN = 0x11020000, LENGTH = 0x20000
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

    /* 3. Flash XIP code & rodata at 0x11020000 (mirrors Keil ER_ROM_XIP) */
    .er_rom_xip : ALIGN(4)
    {
        /* Prebuilt BLE Host library RO sections */
        *libble_host_gnu.a:gatt*.o(.text .text.* i.* .rodata .rodata.* .constdata .constdata.* .conststring .conststring.*)
        *libble_host_gnu.a:l2cap*.o(.text .text.* i.* .rodata .rodata.* .constdata .constdata.* .conststring .conststring.*)
        *libble_host_gnu.a:att*.o(.text .text.* i.* .rodata .rodata.* .constdata .constdata.* .conststring .conststring.*)
        *libble_host_gnu.a:linkdb.o(.text .text.* i.* .rodata .rodata.* .constdata .constdata.* .conststring .conststring.*)
        *libble_host_gnu.a:sm*.o(.text .text.* i.* .rodata .rodata.* .constdata .constdata.* .conststring .conststring.*)
        *libble_host_gnu.a:gap*.o(.text .text.* i.* .rodata .rodata.* .constdata .constdata.* .conststring .conststring.*)

        /* SDK profile & non-critical driver RO sections */
        *gattservapp.o(.text .text.* .rodata .rodata.*)
        *gap.o(.text .text.* .rodata .rodata.*)
        *gapbondmgr.o(.text .text.* .rodata .rodata.*)
        *gapgattserver.o(.text .text.* .rodata .rodata.*)
        *peripheral.o(.text .text.* .rodata .rodata.*)
        *ota_app_service.o(.text .text.* .rodata .rodata.*)
        *my_printf.o(.text .text.* .rodata .rodata.*)
        *gpio.o(.text .text.* .rodata .rodata.*)

        /* Application BLE / business RO sections (non-ISR, safe in Flash XIP) */
        *ble_gap_mgr.o(.text .text.* .rodata .rodata.*)
        *ble_gatt_user.o(.text .text.* .rodata .rodata.*)
        *ble_devinfo.o(.text .text.* .rodata .rodata.*)
        *ble_ota_adapter.o(.text .text.* .rodata .rodata.*)
        *app_event.o(.text .text.* .rodata .rodata.*)
        *app_logic.o(.text .text.* .rodata .rodata.*)
        *app_bootstrap.o(.text .text.* .rodata .rodata.*)
        *bsp_log.o(.text .text.* .rodata .rodata.*)

        /* Explicit XIP sections */
        *(_section_xip_code_ _func_xip_code_.*)
        . = ALIGN(4);
    } > ER_ROM_XIP

    /* 4. RF DTM / direct test region at 0x1FFFC000 (mirrors Keil ER_IROM2) */
    .er_irom2 : ALIGN(4)
    {
        *rf_phy_driver.o(i.rf_phy_dtm* i.rf_phy_direct_*)
        . = ALIGN(4);
    } > ER_IROM2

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
    } > ER_IROM1

    ASSERT(__Vectors == 0x1FFF1838, "Vector table MUST start at 0x1FFF1838 for ROM/OTA boot!")

    /* 6. Zero-initialized data + stack (all inside RET_SRAM0 | RET_SRAM1 < 0x1FFFC000) */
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
    } > ER_IROM1

    /DISCARD/ :
    {
        *(.ARM.exidx* .ARM.extab*)
    }
}
