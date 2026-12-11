# =============================================================================
# tools/gcc_build/mk/sdk_modules.mk
# Declarative SDK component, BLE role, and OTA mode assembly (SDK read-only).
# =============================================================================

BLE_ROLE        ?= peripheral
OTA_MODE        ?= none
SLEEP           ?= 1
USE_FS          ?= 0
DEBUG_INFO      ?= 1
MTU_SIZE        ?= 247
MAX_NUM_LL_CONN ?= 1

# Sleep macro
ifeq ($(SLEEP),1)
SLEEP_DEF := -DCFG_SLEEP_MODE=PWR_MODE_SLEEP
else
SLEEP_DEF := -DCFG_SLEEP_MODE=PWR_MODE_NO_SLEEP
endif

# Base SDK include paths (always present)
SDK_INCS := \
	-isystem $(ROOT)/components/gcc/CMSIS/include \
	-isystem $(ROOT)/components/inc \
	-isystem $(ROOT)/components/common \
	-isystem $(ROOT)/components/arch/cm0 \
	-isystem $(ROOT)/components/osal/include \
	-isystem $(ROOT)/components/ble/controller \
	-isystem $(ROOT)/misc

# Base SDK sources (always present)
SDK_C_SRCS := \
	$(ROOT)/misc/jump_table.c

# Static libraries to normalize from $(ROOT)/lib/*.lib
SDK_ARMCC_LIBS := rf $(EXTRA_ARMCC_LIBS)

# Base preprocessor defines common to all PHY6222/PHY6252 apps
BASE_DEFS := \
	-DCFG_CP \
	-DPHY_MCU_TYPE=MCU_BUMBEE_M0 \
	$(SLEEP_DEF) \
	-DDEBUG_INFO=$(DEBUG_INFO) \
	-DENABLE_LOG_ROM_=0 \
	-DDBG_ROM_MAIN=0 \
	-D_BUILD_FOR_DTM_=0 \
	-DOSALMEM_METRICS=0

# -----------------------------------------------------------------------------
# BLE Role assembly (none | peripheral | central | multi)
# -----------------------------------------------------------------------------
ifeq ($(BLE_ROLE),none)
USE_BLE_HOST := 0
else
USE_BLE_HOST := 1
SDK_ARMCC_LIBS += ble_host
SDK_INCS += \
	-isystem $(ROOT)/components/ble/include \
	-isystem $(ROOT)/components/ble/hci \
	-isystem $(ROOT)/components/ble/host \
	-isystem $(ROOT)/components/profiles/Roles \
	-isystem $(ROOT)/components/profiles/GATT

BLE_ROLE_DEFS := \
	-DADV_NCONN_CFG=0x01 \
	-DADV_CONN_CFG=0x02 \
	-DSCAN_CFG=0x04 \
	-DINIT_CFG=0x08 \
	-DBROADCASTER_CFG=0x01 \
	-DOBSERVER_CFG=0x02 \
	-DPERIPHERAL_CFG=0x04 \
	-DCENTRAL_CFG=0x08 \
	-DOSAL_CBTIMER_NUM_TASKS=1 \
	-DHCI_TL_NONE=1 \
	-DMTU_SIZE=$(MTU_SIZE) \
	-DMAX_NUM_LL_CONN=$(MAX_NUM_LL_CONN) \
	-DGATT_MAX_NUM_CONN='($(MAX_NUM_LL_CONN)+1)' \
	-DUSE_FS=$(USE_FS)

SDK_C_SRCS += \
	$(ROOT)/components/profiles/Roles/gap.c \
	$(ROOT)/components/profiles/Roles/gapbondmgr.c \
	$(ROOT)/components/profiles/Roles/gapgattserver.c \
	$(ROOT)/components/profiles/GATT/gattservapp.c

ifeq ($(BLE_ROLE),peripheral)
HOST_CONFIG ?= 4
BLE_ROLE_DEFS += -DHOST_CONFIG=$(HOST_CONFIG)
SDK_C_SRCS += $(ROOT)/components/profiles/Roles/peripheral.c
else ifeq ($(BLE_ROLE),central)
HOST_CONFIG ?= 8
BLE_ROLE_DEFS += -DHOST_CONFIG=$(HOST_CONFIG)
SDK_C_SRCS += $(ROOT)/components/profiles/Roles/central.c
else ifeq ($(BLE_ROLE),multi)
HOST_CONFIG ?= 0xC
BLE_ROLE_DEFS += -DHOST_CONFIG=$(HOST_CONFIG)
SDK_INCS += -isystem $(ROOT)/components/profiles/multiRole
SDK_C_SRCS += \
	$(ROOT)/components/profiles/multiRole/multi.c \
	$(ROOT)/components/profiles/multiRole/multiRoleProfile.c
else
$(error Unsupported BLE_ROLE='$(BLE_ROLE)'. Expected: none | peripheral | central | multi)
endif
endif

# -----------------------------------------------------------------------------
# OTA Mode assembly (none | phy_ota | slb_ota)
# -----------------------------------------------------------------------------
OTA_DEFS :=
ifeq ($(OTA_MODE),phy_ota)
OTA_DEFS += -DPHY_OTA_ENABLE
SDK_MODS += ota_app
else ifeq ($(OTA_MODE),slb_ota)
OTA_DEFS += -DPHY_SLB_OTA_ENABLE
SDK_MODS += ppsp slb_app
else ifneq ($(OTA_MODE),none)
$(error Unsupported OTA_MODE='$(OTA_MODE)'. Expected: none | phy_ota | slb_ota)
endif

# -----------------------------------------------------------------------------
# Declarative SDK_MODS catalog (deduplicated)
# -----------------------------------------------------------------------------
SDK_MOD_INC.clock          := $(ROOT)/components/driver/clock
SDK_MOD_SRC.clock          := $(ROOT)/components/driver/clock/clock.c

SDK_MOD_INC.gpio           := $(ROOT)/components/driver/gpio
SDK_MOD_SRC.gpio           := $(ROOT)/components/driver/gpio/gpio.c

SDK_MOD_INC.uart           := $(ROOT)/components/driver/uart
SDK_MOD_SRC.uart           := $(ROOT)/components/driver/uart/uart.c

SDK_MOD_INC.timer          := $(ROOT)/components/driver/timer
SDK_MOD_SRC.timer          := $(ROOT)/components/driver/timer/timer.c

SDK_MOD_INC.watchdog       := $(ROOT)/components/driver/watchdog
SDK_MOD_SRC.watchdog       := $(ROOT)/components/driver/watchdog/watchdog.c

SDK_MOD_INC.pwrmgr         := $(ROOT)/components/driver/pwrmgr
SDK_MOD_SRC.pwrmgr         := $(ROOT)/components/driver/pwrmgr/pwrmgr.c

SDK_MOD_INC.log            := $(ROOT)/components/driver/log
SDK_MOD_SRC.log            := $(ROOT)/components/driver/log/my_printf.c

# flash.c wrapped via port/flash_gcc_wrap.c to keep components/ pristine
SDK_MOD_INC.flash          := $(ROOT)/components/driver/flash
SDK_MOD_SRC.flash          := $(GCC_BUILD_DIR)/port/flash_gcc_wrap.c

SDK_MOD_INC.dma            := $(ROOT)/components/driver/dma
SDK_MOD_SRC.dma            := $(ROOT)/components/driver/dma/dma.c

SDK_MOD_INC.spi            := $(ROOT)/components/driver/spi
SDK_MOD_SRC.spi            := $(ROOT)/components/driver/spi/spi.c

SDK_MOD_INC.pwm            := $(ROOT)/components/driver/pwm
SDK_MOD_SRC.pwm            := $(ROOT)/components/driver/pwm/pwm.c

SDK_MOD_INC.key            := $(ROOT)/components/driver/key
SDK_MOD_SRC.key            := $(ROOT)/components/driver/key/key.c

SDK_MOD_INC.led_light      := $(ROOT)/components/driver/led_light
SDK_MOD_SRC.led_light      := $(ROOT)/components/driver/led_light/led_light.c

SDK_MOD_INC.adc            := $(ROOT)/components/driver/adc
SDK_MOD_SRC.adc            := $(ROOT)/components/driver/adc/adc.c

SDK_MOD_INC.i2c            := $(ROOT)/components/driver/i2c
SDK_MOD_SRC.i2c            := $(ROOT)/components/driver/i2c/i2c.c

SDK_MOD_INC.osal_snv       := $(ROOT)/components/osal/snv $(ROOT)/components/libraries/fs
SDK_MOD_SRC.osal_snv       := $(ROOT)/components/osal/snv/osal_snv.c

SDK_MOD_INC.fs             := $(ROOT)/components/libraries/fs
SDK_MOD_SRC.fs             := $(ROOT)/components/libraries/fs/fs.c

SDK_MOD_INC.crc16          := $(ROOT)/components/libraries/crc16
SDK_MOD_SRC.crc16          := $(ROOT)/components/libraries/crc16/crc16.c

SDK_MOD_INC.xmodem         := $(ROOT)/components/libraries/xmodem
SDK_MOD_SRC.xmodem         := $(ROOT)/components/libraries/xmodem/xmodem_service.c

SDK_MOD_INC.cli            := $(ROOT)/components/libraries/cli
SDK_MOD_SRC.cli            := $(ROOT)/components/libraries/cli/cliface.c

SDK_MOD_INC.devinfo        := $(ROOT)/components/profiles/DevInfo
SDK_MOD_SRC.devinfo        := $(ROOT)/components/profiles/DevInfo/devinfoservice.c

SDK_MOD_INC.ota_app        := $(ROOT)/components/profiles/ota_app
SDK_MOD_SRC.ota_app        := $(ROOT)/components/profiles/ota_app/ota_app_service.c

SDK_MOD_INC.ota_flash      := $(ROOT)/components/profiles/ota
SDK_MOD_SRC.ota_flash      := $(ROOT)/components/profiles/ota/ota_flash.c

SDK_MOD_INC.ota_hdr        := $(ROOT)/components/profiles/ota
SDK_MOD_SRC.ota_hdr        :=

SDK_MOD_INC.ppsp           := $(ROOT)/components/profiles/ppsp
SDK_MOD_SRC.ppsp           := $(ROOT)/components/profiles/ppsp/ppsp_serv.c $(ROOT)/components/profiles/ppsp/ppsp_impl.c

SDK_MOD_INC.slb            := $(ROOT)/components/profiles/slb
SDK_MOD_SRC.slb            := $(ROOT)/components/profiles/slb/slb.c

SDK_MOD_INC.slb_app        := $(ROOT)/components/profiles/slb
SDK_MOD_SRC.slb_app        := $(ROOT)/components/profiles/slb/slb_app.c

SDK_MOD_INC.simple_profile := $(ROOT)/components/profiles/SimpleProfile
SDK_MOD_SRC.simple_profile :=

# Header-only optional include helpers
SDK_MOD_INC.devinfo_hdr    := $(ROOT)/components/profiles/DevInfo
SDK_MOD_SRC.devinfo_hdr    :=

SDK_MOD_INC.ble_hdrs       := \
	$(ROOT)/components/ble/include \
	$(ROOT)/components/ble/hci \
	$(ROOT)/components/ble/host \
	$(ROOT)/components/profiles/Roles \
	$(ROOT)/components/profiles/GATT
SDK_MOD_SRC.ble_hdrs       :=

define _ADD_SDK_MOD
ifeq ($$(origin SDK_MOD_INC.$(1)),undefined)
$$(error Unknown SDK_MODS entry: '$(1)'. Check tools/gcc_build/mk/sdk_modules.mk)
endif
SDK_INCS   += $$(addprefix -isystem ,$$(SDK_MOD_INC.$(1)))
SDK_C_SRCS += $$(SDK_MOD_SRC.$(1))
endef

$(foreach m,$(sort $(SDK_MODS)),$(eval $(call _ADD_SDK_MOD,$(m))))

# Allow apps to append extra SDK sources/includes directly when needed
SDK_INCS   += $(EXTRA_SDK_INCS)
SDK_C_SRCS += $(EXTRA_SDK_C_SRCS)

# Final deduplicated defines
DEFS := $(BASE_DEFS) $(BLE_ROLE_DEFS) $(OTA_DEFS) $(EXTRA_DEFS)
