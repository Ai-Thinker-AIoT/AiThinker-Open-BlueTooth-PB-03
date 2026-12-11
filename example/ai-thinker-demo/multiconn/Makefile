# =============================================================================
# AI-Thinker PB-03 (PHY6222 / PHY6252) - multiconn Linux GCC Makefile
# Built on top of modular tools/gcc_build/ (1:1 aligned with multiconn.uvprojx)
# =============================================================================

TARGET          := multiconn
ROOT            := ../../..

BLE_ROLE        := multi
OTA_MODE        := slb_ota
FLASH_BOOT      ?= ../slboot/build/slboot.hex
MON_BAUD        ?= 1000000
SLEEP           ?= 0
USE_FS          := 1
DEBUG_INFO      ?= 3
MAX_NUM_LL_CONN := 2

SDK_MODS        := \
	clock gpio uart timer watchdog pwrmgr log pwm flash dma \
	osal_snv fs crc16 xmodem \
	devinfo ota_app ota_hdr simple_profile

EXTRA_DEFS      := -DMULTI_DEBUG

APP_INCS        := \
	-Isource/multi_role \
	-Isource/user_define \
	-Isource/user_define/log

APP_C_SRCS      := \
	main.c \
	source/multi_role/multi_role.c \
	source/multi_role/multi_role_Main.c \
	source/multi_role/OSAL_multi_role.c \
	source/multi_role/multi_timer.c \
	source/multi_role/multi_schedule.c \
	source/user_define/user_at.c \
	source/user_define/user_serial.c \
	source/user_define/user_uart_dma.c \
	source/user_define/user_at_cmd.c \
	source/user_define/app_event.c \
	source/user_define/uart_service.c \
	source/user_define/user_xmodem.c \
	source/user_define/user_ble_phy.c \
	source/user_define/log/dbg_probe.c

# 1:1 aligned with scatter_load.sct
HAS_ER_IROM2    := 0
ER_IROM1_LEN    := 0x0E7C8
ER_ROM_XIP_LEN  := 0x1C000
XIP_CONSTDATA   := 1

XIP_OBJS        := \
	gattservapp.o \
	gap.o \
	gapbondmgr.o \
	gapgattserver.o \
	my_printf.o \
	osal_snv.o \
	multi*.o \
	ppsp_serv.o \
	ppsp_impl.o \
	fs.o \
	uart.o \
	gpio.o \
	timer.o \
	user_serial.o \
	user_at.o \
	dma.o \
	user_uart_dma.o \
	main.o \
	user_at_cmd.o \
	uart_service.o \
	app_event.o \
	user_ble_phy.o

include $(ROOT)/tools/gcc_build/mk/app.mk
