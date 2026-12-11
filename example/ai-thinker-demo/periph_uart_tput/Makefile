# =============================================================================
# AI-Thinker PB-03 (PHY6222 / PHY6252) - periph_uart_tput Linux GCC Makefile
# Built on top of modular tools/gcc_build/ (1:1 aligned with periph_uart_tput.uvprojx)
# =============================================================================

TARGET          := periph_uart_tput
ROOT            := ../../..

BLE_ROLE        := peripheral
OTA_MODE        := none
MON_BAUD        ?= 1000000
SLEEP           ?= 0
USE_FS          := 0
DEBUG_INFO      ?= 1

SDK_MODS        := \
	clock gpio uart timer watchdog pwrmgr log flash dma \
	key pwm led_light osal_snv ota_app \
	devinfo_hdr simple_profile

EXTRA_DEFS      := \
	-DAPP_CFG=0 \
	-DCFG_HCLK_DYNAMIC_CHANGE=0 \
	-DDEF_GAPBOND_MGR_ENABLE=0

APP_INCS        := \
	-Isource \
	-Isource/user_define

APP_C_SRCS      := \
	main.c \
	source/OSAL_SimpleBLEPeripheral.c \
	source/simpleBLEPeripheral.c \
	source/SimpleBLEPeripheral_Main.c \
	source/sbpProfile_ota.c \
	source/user_define/app_event.c \
	source/user_define/uart_service.c \
	source/user_define/uart_bridge.c \
	source/user_define/user_at.c \
	source/user_define/user_at_cmd.c \
	source/user_define/user_serial.c \
	source/user_define/user_uart_dma.c \
	source/user_define/user_ble_phy.c

# 1:1 aligned with scatter_load.sct (ER_IROM2 moved to 0x1FFFE000 for extra SRAM headroom)
HAS_ER_IROM2    := 1
ER_IROM2_ORIGIN := 0x1FFFE000
ER_IROM2_LEN    := 0x1000

XIP_OBJS        := \
	gattservapp.o \
	gap.o \
	gapbondmgr.o \
	gapgattserver.o \
	peripheral.o \
	simpleBLEPeripheral.o \
	sbpProfile_ota.o \
	my_printf.o \
	gpio.o \
	uart_service.o \
	uart_bridge.o \
	user_at.o \
	user_at_cmd.o \
	user_serial.o \
	user_uart_dma.o \
	user_ble_phy.o \
	app_event.o

include $(ROOT)/tools/gcc_build/mk/app.mk
