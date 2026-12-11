# =============================================================================
# AI-Thinker PB-03 (PHY6222 / PHY6252) - periph_spi_bridge Linux GCC Makefile
# Built on top of modular tools/gcc_build/ (1:1 aligned with periph_spi_bridge.uvprojx)
# =============================================================================

TARGET       := periph_spi_bridge
ROOT         := ../../..

BLE_ROLE     := peripheral
OTA_MODE     := none
SLEEP        ?= 0
USE_FS       := 0
DEBUG_INFO   ?= 0

SDK_MODS     := \
	clock gpio uart timer watchdog pwrmgr log flash dma spi \
	key pwm led_light osal_snv ota_app \
	devinfo_hdr simple_profile

EXTRA_DEFS   := \
	-DAPP_CFG=0 \
	-DCFG_HCLK_DYNAMIC_CHANGE=0 \
	-DDEF_GAPBOND_MGR_ENABLE=0 \
	-DDMAC_USE=1

APP_INCS     := \
	-Isource \
	-Isource/user_define

APP_C_SRCS   := \
	main.c \
	source/OSAL_SimpleBLEPeripheral.c \
	source/simpleBLEPeripheral.c \
	source/SimpleBLEPeripheral_Main.c \
	source/sbpProfile_ota.c \
	source/user_define/app_event.c \
	source/user_define/uart_service.c \
	source/user_define/spi_slave.c \
	source/user_define/spi_bridge.c \
	source/user_define/user_at.c \
	source/user_define/user_at_cmd.c \
	source/user_define/user_serial.c \
	source/user_define/user_ble_phy.c

# 1:1 aligned with scatter_load.sct (ER_IROM2 omitted; P20 is SPI MISO)
HAS_ER_IROM2 := 0
ER_IROM1_LEN := 0x0E7C8

XIP_OBJS     := \
	gattservapp.o \
	gap.o \
	gapbondmgr.o \
	gapgattserver.o \
	peripheral.o \
	simpleBLEPeripheral.o \
	sbpProfile_ota.o \
	gpio.o \
	uart_service.o \
	spi_slave.o \
	spi_bridge.o \
	user_at.o \
	user_at_cmd.o \
	user_serial.o \
	user_ble_phy.o \
	app_event.o \
	spi.o

include $(ROOT)/tools/gcc_build/mk/app.mk
