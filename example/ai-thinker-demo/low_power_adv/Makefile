# =============================================================================
# AI-Thinker PB-03 (PHY6222 / PHY6252) - low_power_adv Linux GCC Makefile
# Built on top of modular tools/gcc_build/ (1:1 aligned with low_power_adv.uvprojx)
#
# Common targets:
#   make -j               Build .elf, Keil-compat .hex, OTA .hex16, merged .hexf
#   make DEBUG=1 -j       Build with -Og -g3
#   make SLEEP=0 -j       Build with PWR_MODE_NO_SLEEP
#   make asm / bins       Export disassembly / per-region raw binaries
#   make clean            Remove build/
# =============================================================================

TARGET      := low_power_adv
ROOT        := ../../..

BLE_ROLE    := peripheral
OTA_MODE    := phy_ota
MON_BAUD    ?= 1000000
SLEEP       ?= 1
USE_FS      := 0
DEBUG_INFO  ?= 1

SDK_MODS    := \
	clock gpio uart timer watchdog pwrmgr log flash \
	key pwm led_light osal_snv \
	devinfo_hdr simple_profile

EXTRA_DEFS  := \
	-DAPP_CFG=0 \
	-DCFG_HCLK_DYNAMIC_CHANGE=0 \
	-DDEF_GAPBOND_MGR_ENABLE=0

APP_INCS    := \
	-Isource \
	-Isource/user_define

APP_C_SRCS  := \
	main.c \
	source/OSAL_SimpleBLEPeripheral.c \
	source/simpleBLEPeripheral.c \
	source/SimpleBLEPeripheral_Main.c \
	source/sbpProfile_ota.c \
	source/user_define/low_power.c \
	source/user_define/ai_devinfo.c \
	source/user_define/user_log.c

# 1:1 aligned with scatter_load.sct ER_ROM_XIP
XIP_OBJS    := \
	gattservapp.o \
	gap.o \
	gapbondmgr.o \
	gapgattserver.o \
	peripheral.o \
	ota_app_service.o \
	my_printf.o \
	gpio.o \
	simpleBLEPeripheral.o \
	sbpProfile_ota.o

include $(ROOT)/tools/gcc_build/mk/app.mk
