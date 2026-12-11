/*
 * Keil5 scatter_load.sct 1:1 equivalent GNU ld script for PB-03 slboot (SLB Bootloader).
 *
 * Memory layout (512 KB Single-Bank SLB Bootloader):
 *   0x1FFF0000 .. 0x1FFF03FF : JUMP_TABLE (1 KB)
 *   0x1FFF0400 .. 0x1FFF07FF : GLOBAL_CONFIG (1 KB, ZI)
 *   0x1FFF1838 .. 0x1FFFB2FF : ER_ROM_CODE (main bootloader SRAM code + RW + ZI + large_heap)
 *   0x1FFFB300 .. 0x1FFFF3FF : OTA_SECTOR (16 KB + 256 B partition staging buffer, ZI)
 *   0x1FFFF400 .. 0x1FFFFFFF : OTA_APP_LOADER (3 KB: run_application/jump2app + stack)
 */

MEMORY
{
    JUMP_TABLE     (rwx) : ORIGIN = 0x1FFF0000, LENGTH = 0x0400
    GLOBAL_CONFIG  (rw)  : ORIGIN = 0x1FFF0400, LENGTH = 0x0400
    ER_ROM_CODE    (rwx) : ORIGIN = 0x1FFF1838, LENGTH = 0x9AC8
    OTA_SECTOR     (rw)  : ORIGIN = 0x1FFFB300, LENGTH = 0x4100
    OTA_APP_LOADER (rwx) : ORIGIN = 0x1FFFF400, LENGTH = 0x0C00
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

    /* 2. Global configuration block at 0x1FFF0400 */
    .global_config (NOLOAD) : ALIGN(4)
    {
        _sgcfg = .;
        KEEP(*(global_config_area))
        . = ALIGN(4);
        _egcfg = .;
    } > GLOBAL_CONFIG

    /* 3. High-SRAM app loader at 0x1FFFF400 (survives loading App into 0x1FFF1838..) */
    .ota_app_loader : ALIGN(4)
    {
        KEEP(*(ota_app_loader_area))
        *(ota_app_loader_area_d)
        *clock.o(.text.hal_system_soft_reset)
        *aeabi_compat.o(_section_sram_code_ .text .text.*)
        . = ALIGN(4);
    } > OTA_APP_LOADER

    .ota_app_loader_bss (NOLOAD) : ALIGN(4)
    {
        _sloader_bss = .;
        *phy_sec_ext.o(.bss .bss.*)
        . = ALIGN(4);
        _eloader_bss = .;
    } > OTA_APP_LOADER

    .stack (NOLOAD) : ALIGN(8)
    {
        KEEP(*(.stack))
    } > OTA_APP_LOADER

    /* 4. 16 KB + 256 B OTA partition staging buffer at 0x1FFFB300 */
    .ota_sector (NOLOAD) : ALIGN(4)
    {
        KEEP(*(ota_partition_buffer_area))
    } > OTA_SECTOR

    /* 5. Main bootloader code & data at 0x1FFF1838 */
    .er_rom_code : ALIGN(4)
    {
        KEEP(*(.isr_vector))
        *(_section_standby_code_)
        *(_section_sram_code_)
        *(.text .text.* i.*)
        *(.rodata .rodata.* .constdata .constdata.* .conststring .conststring.*)
        *(.data .data.* .data_*)
        . = ALIGN(4);
    } > ER_ROM_CODE

    ASSERT(__Vectors == 0x1FFF1838, "Vector table MUST start at 0x1FFF1838 for ROM boot!")

    .bss (NOLOAD) : ALIGN(4)
    {
        _sbss = .;
        *(.bss .bss.*)
        *(COMMON)
        *(large_heap_buffer_area)
        . = ALIGN(4);
        _ebss = .;
        PROVIDE(end = .);
        PROVIDE(_end = .);
    } > ER_ROM_CODE

    /DISCARD/ :
    {
        *(.ARM.exidx* .ARM.extab*)
    }
}
