# =============================================================================
# AI-Thinker PB-03 (PHY6222 / PHY6252) - spi_master_test Linux GCC Makefile
# Built on top of modular tools/gcc_build/ (1:1 aligned with spi_master_test.uvprojx)
# =============================================================================

TARGET       := spi_master_test
ROOT         := ../../..

BLE_ROLE     := none
OTA_MODE     := none
SLEEP        ?= 0
DEBUG_INFO   ?= 1
STACK_SIZE   := 0xC00

SDK_MODS     := \
	clock gpio uart pwrmgr log flash dma spi \
	ble_hdrs devinfo_hdr simple_profile

EXTRA_SDK_INCS := \
	-isystem $(ROOT)/components/driver/timer \
	-isystem $(ROOT)/components/driver/watchdog

EXTRA_DEFS   := \
	-DDMAC_USE=1 \
	-DADV_NCONN_CFG=0x01 \
	-DADV_CONN_CFG=0x02 \
	-DSCAN_CFG=0x04 \
	-DINIT_CFG=0x08 \
	-DBROADCASTER_CFG=0x01 \
	-DOBSERVER_CFG=0x02 \
	-DPERIPHERAL_CFG=0x04 \
	-DCENTRAL_CFG=0x08 \
	-DHOST_CONFIG=0x4

APP_INCS     := -ISource

APP_C_SRCS   := \
	Source/main.c \
	Source/dmAc_demo.c \
	Source/dmac_Main.c \
	Source/OSAL_dmac.c

# 1:1 aligned with scatter_load.sct
HAS_ER_IROM2 := 0
ER_IROM1_LEN := 0x0E7C8
XIP_OBJS     := \
	gpio.o \
	pwrmgr.o \
	uart.o \
	dma.o \
	dmAc_demo.o \
	my_printf.o

include $(ROOT)/tools/gcc_build/mk/app.mk
