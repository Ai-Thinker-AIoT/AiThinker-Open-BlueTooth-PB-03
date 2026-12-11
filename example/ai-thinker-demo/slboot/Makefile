# =============================================================================
# AI-Thinker PB-03 (PHY6222 / PHY6252) - slboot (SLB Bootloader) Linux GCC Makefile
# Built on top of modular tools/gcc_build/ (1:1 aligned with slboot.uvprojx)
# =============================================================================

TARGET           := slboot
ROOT             := ../../..

BLE_ROLE         := none
OTA_MODE         := none
SLEEP            ?= 0
DEBUG_INFO       ?= 0
STACK_SIZE       := 0x400

EXTRA_ARMCC_LIBS := ble_host

SDK_MODS         := \
	clock gpio uart pwrmgr log flash \
	ota_flash slb ble_hdrs devinfo_hdr simple_profile

EXTRA_SDK_INCS   := \
	-isystem $(ROOT)/components/driver/timer \
	-isystem $(ROOT)/components/driver/watchdog \
	-isystem $(ROOT)/components/libraries/crc16 \
	-isystem $(ROOT)/components/profiles/ota_app

EXTRA_DEFS       := \
	-DCFG_QFN32 \
	-DCFG_FLASH=512 \
	-DMTU_SIZE=247 \
	-DCFG_MTU_23=0 \
	-DCFG_OTA_BANK_MODE=OTA_SINGLE_BANK \
	-DUSE_FCT=0 \
	-DON_SLB_BOOTLOADER=1 \
	-DMAX_NUM_LL_CONN=1 \
	-DADV_NCONN_CFG=0x01 \
	-DADV_CONN_CFG=0x02 \
	-DSCAN_CFG=0x04 \
	-DINIT_CFG=0x08 \
	-DBROADCASTER_CFG=0x01 \
	-DOBSERVER_CFG=0x02 \
	-DPERIPHERAL_CFG=0x04 \
	-DCENTRAL_CFG=0x08 \
	-DHOST_CONFIG=0x4

APP_INCS         := -ISource

APP_C_SRCS       := \
	Source/main.c \
	Source/slboot.c

# Dedicated SLB Bootloader memory layout (no ER_ROM_XIP / ER_IROM2)
LINKER_TEMPLATE  := $(ROOT)/tools/gcc_build/linker/phy6222_slboot.ld
HAS_ER_IROM2     := 0
HAS_ER_ROM_XIP   := 0

include $(ROOT)/tools/gcc_build/mk/app.mk
