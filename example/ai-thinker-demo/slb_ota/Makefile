# =============================================================================
# AI-Thinker PB-03 (PHY6222 / PHY6252) - slb_ota Linux GCC Makefile
# Built on top of modular tools/gcc_build/ (1:1 aligned with slb_ota.uvprojx)
# =============================================================================

TARGET      := slb_ota
ROOT        := ../../..

BLE_ROLE    := peripheral
OTA_MODE    := phy_ota
# slb_ota defines PHY_OTA_ENABLE to register PPSP (0xFEB3), NOT PhyPlus internal-flash OTA;
# skip PB-03_v315_otaboot.hex bundling and pair with slboot when flashing via `make flash`.
PACK_PHY_OTA := 0
FLASH_BOOT  ?= ../slboot/build/slboot.hex
MON_BAUD    ?= 115200
SLEEP       ?= 1
USE_FS      := 0
DEBUG_INFO  ?= 1

SDK_MODS    := \
	clock gpio uart timer watchdog pwrmgr log flash \
	key pwm led_light osal_snv ppsp \
	devinfo_hdr simple_profile

EXTRA_DEFS  := \
	-DAPP_CFG=0 \
	-DCFG_HCLK_DYNAMIC_CHANGE=0 \
	-DDEF_GAPBOND_MGR_ENABLE=0

APP_INCS    := -Isource

APP_C_SRCS  := \
	main.c \
	source/OSAL_SimpleBLEPeripheral.c \
	source/simpleBLEPeripheral.c \
	source/SimpleBLEPeripheral_Main.c \
	source/sbpProfile_ota.c

# 1:1 aligned with scatter_load.sct ER_ROM_XIP
XIP_OBJS    := \
	gattservapp.o \
	gap.o \
	gapbondmgr.o \
	gapgattserver.o \
	peripheral.o \
	simpleBLEPeripheral.o \
	sbpProfile_ota.o \
	my_printf.o \
	gpio.o \
	ppsp_impl.o

include $(ROOT)/tools/gcc_build/mk/app.mk
