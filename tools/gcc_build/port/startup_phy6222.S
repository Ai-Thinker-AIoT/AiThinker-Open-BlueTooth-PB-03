/**************************************************************************************************
 * @file    startup_phy6222.S
 * @brief   Keil5-compatible Cortex-M0 startup assembly for PHY6222 / PHY6252 (PB-03).
 *
 * - Places the vector table at 0x1FFF1838 (matches scatter_load.sct and
 *   PhyPlus original OTA_internal_flash otaProtocol_RunApp() jump target).
 * - Explicitly sets MSP before entering C so both ROM boot and OTA bootloader
 *   jump paths start with an identical stack pointer.
 * - Zero-initializes .bss and global_config_area (0x1FFF0400).
 * - Stack size can be overridden per-app via -DSTACK_SIZE=... (default 0x800).
 **************************************************************************************************/

#ifndef STACK_SIZE
#define STACK_SIZE 0x800
#endif

    .syntax unified
    .cpu cortex-m0
    .thumb

    .section .stack, "aw", %nobits
    .align 3
    .global __stack_bottom
    .global __initial_sp
__stack_bottom:
    .space STACK_SIZE
__initial_sp:

    .section .isr_vector, "a", %progbits
    .align 2
    .global __Vectors
__Vectors:
    .word __initial_sp
    .word Reset_Handler

    .section .text.Reset_Handler, "ax", %progbits
    .align 2
    .thumb_func
    .global Reset_Handler
    .type Reset_Handler, %function
Reset_Handler:
    /* Explicitly set MSP (otaProtocol_RunApp does BX without reloading MSP) */
    ldr r0, =__initial_sp
    msr msp, r0

    /* Zero .bss */
    ldr r0, =_sbss
    ldr r1, =_ebss
    movs r2, #0
.L_zero_bss:
    cmp r0, r1
    bhs .L_zero_gcfg
    stmia r0!, {r2}
    b .L_zero_bss

    /* Zero global_config_area (0x1FFF0400) */
.L_zero_gcfg:
    ldr r0, =_sgcfg
    ldr r1, =_egcfg
.L_zero_gcfg_loop:
    cmp r0, r1
    bhs .L_call_main
    stmia r0!, {r2}
    b .L_zero_gcfg_loop

.L_call_main:
    bl main

.L_halt:
    b .L_halt
    .size Reset_Handler, . - Reset_Handler
