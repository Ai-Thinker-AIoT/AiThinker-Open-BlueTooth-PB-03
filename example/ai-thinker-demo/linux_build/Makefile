# =============================================================================
# AI-Thinker PB-03 (PHY6222 / PHY6252) Linux GCC Makefile
# Pure BLE Peripheral + PhyPlus Original OTA (Keil5 scatter_load.sct compatible)
#
# Common targets:
#   make -j               Build firmware (.elf, Keil-compat .hex, OTA .hex16, merged .hexf)
#   make DEBUG=1 -j       Build with -Og -g3 for GDB debugging
#   make SLEEP=0 -j       Build with PWR_MODE_NO_SLEEP
#   make asm              Generate disassembly (.asm) like Keil fromelf
#   make bins             Export per-region raw binaries (JUMP_TABLE / ER_IROM1 / ER_ROM_XIP)
#   make test             Run Linux host unit tests (gcc + ASan/UBSan)
#   make clean            Remove build/ directory
# =============================================================================

TARGET      := linux_build
ROOT        := ../../..
BUILD_DIR   := build
OBJ_DIR     := $(BUILD_DIR)/obj
LIB_DIR     := $(BUILD_DIR)/lib

# Locate arm-none-eabi toolchain (override via CROSS_COMPILE=...)
DEFAULT_ARM_BIN := $(shell command -v arm-none-eabi-gcc >/dev/null 2>&1 && echo arm-none-eabi- || echo $(HOME)/.local/bin/arm-none-eabi-)
CROSS_COMPILE   ?= $(DEFAULT_ARM_BIN)

CC          := $(CROSS_COMPILE)gcc
RANLIB      := $(CROSS_COMPILE)ranlib
OBJCOPY     := $(CROSS_COMPILE)objcopy
OBJDUMP     := $(CROSS_COMPILE)objdump
SIZE        := $(CROSS_COMPILE)size
HOST_CC     ?= gcc
PYTHON      ?= python3

# Build switches
DEBUG       ?= 0
SLEEP       ?= 1
OTA         ?= 1
V           ?= 0

ifeq ($(V),1)
Q :=
else
Q := @
endif

ifeq ($(DEBUG),1)
OPT_FLAGS := -Og -g3
else
OPT_FLAGS := -Os -g3
endif

ifeq ($(SLEEP),1)
SLEEP_DEF := -DCFG_SLEEP_MODE=PWR_MODE_SLEEP
else
SLEEP_DEF := -DCFG_SLEEP_MODE=PWR_MODE_NO_SLEEP
endif

ifeq ($(OTA),1)
OTA_DEF := -DPHY_OTA_ENABLE
else
OTA_DEF :=
endif

# =============================================================================
# Preprocessor Defines (1:1 aligned with Keil5 BLE Peripheral + PhyPlus OTA)
# =============================================================================
DEFS := \
	-DCFG_CP \
	-DPHY_MCU_TYPE=MCU_BUMBEE_M0 \
	-DAPP_CFG=0 \
	-DOSAL_CBTIMER_NUM_TASKS=1 \
	-DOSALMEM_METRICS=0 \
	-DHCI_TL_NONE=1 \
	-DHOST_CONFIG=4 \
	-DMTU_SIZE=247 \
	-DMAX_NUM_LL_CONN=1 \
	-DGATT_MAX_NUM_CONN=2 \
	$(SLEEP_DEF) \
	-DCFG_HCLK_DYNAMIC_CHANGE=0 \
	-DDEF_GAPBOND_MGR_ENABLE=0 \
	-DUSE_FS=0 \
	-DDEBUG_INFO=1 \
	-DENABLE_LOG_ROM_=0 \
	-DDBG_ROM_MAIN=0 \
	-D_BUILD_FOR_DTM_=0 \
	$(OTA_DEF) \
	-DADV_NCONN_CFG=0x01 \
	-DADV_CONN_CFG=0x02 \
	-DSCAN_CFG=0x04 \
	-DINIT_CFG=0x08 \
	-DBROADCASTER_CFG=0x01 \
	-DOBSERVER_CFG=0x02 \
	-DPERIPHERAL_CFG=0x04 \
	-DCENTRAL_CFG=0x08

# =============================================================================
# Include Paths
# =============================================================================
APP_INCS := \
	-Isource/config \
	-Isource/osal \
	-Isource/bsp \
	-Isource/ble \
	-Isource/user_define

SDK_INCS := \
	-isystem $(ROOT)/components/gcc/CMSIS/include \
	-isystem $(ROOT)/components/inc \
	-isystem $(ROOT)/components/common \
	-isystem $(ROOT)/components/arch/cm0 \
	-isystem $(ROOT)/components/osal/include \
	-isystem $(ROOT)/components/ble/include \
	-isystem $(ROOT)/components/ble/controller \
	-isystem $(ROOT)/components/ble/hci \
	-isystem $(ROOT)/components/ble/host \
	-isystem $(ROOT)/components/profiles/Roles \
	-isystem $(ROOT)/components/profiles/GATT \
	-isystem $(ROOT)/components/profiles/DevInfo \
	-isystem $(ROOT)/components/profiles/ota_app \
	-isystem $(ROOT)/components/driver/clock \
	-isystem $(ROOT)/components/driver/flash \
	-isystem $(ROOT)/components/driver/gpio \
	-isystem $(ROOT)/components/driver/log \
	-isystem $(ROOT)/components/driver/pwrmgr \
	-isystem $(ROOT)/components/driver/timer \
	-isystem $(ROOT)/components/driver/uart \
	-isystem $(ROOT)/components/driver/watchdog \
	-isystem $(ROOT)/components/libraries/crc16 \
	-isystem $(ROOT)/components/libraries/fs \
	-isystem $(ROOT)/misc

INCS := $(APP_INCS) $(SDK_INCS)

# =============================================================================
# Modular Source Lists
# =============================================================================

# Application & port sources (compiled with strict warnings)
APP_C_SRCS := \
	main.c \
	source/port/aeabi_compat.c \
	source/osal/osal_app.c \
	source/osal/app_bootstrap.c \
	source/bsp/bsp_log.c \
	source/bsp/bsp_pwr.c \
	source/ble/ble_gap_mgr.c \
	source/ble/ble_gatt_user.c \
	source/ble/ble_devinfo.c \
	source/ble/ble_ota_adapter.c \
	source/user_define/app_event.c \
	source/user_define/app_logic.c

APP_S_SRCS := \
	source/port/startup_phy6222.S

# Read-only SDK sources (compiled with SDK-compatible warning flags)
SDK_C_SRCS := \
	source/port/flash_gcc_wrap.c \
	$(ROOT)/misc/jump_table.c \
	$(ROOT)/components/driver/clock/clock.c \
	$(ROOT)/components/driver/gpio/gpio.c \
	$(ROOT)/components/driver/log/my_printf.c \
	$(ROOT)/components/driver/pwrmgr/pwrmgr.c \
	$(ROOT)/components/driver/timer/timer.c \
	$(ROOT)/components/driver/uart/uart.c \
	$(ROOT)/components/driver/watchdog/watchdog.c \
	$(ROOT)/components/osal/snv/osal_snv.c \
	$(ROOT)/components/profiles/Roles/gap.c \
	$(ROOT)/components/profiles/Roles/gapbondmgr.c \
	$(ROOT)/components/profiles/Roles/gapgattserver.c \
	$(ROOT)/components/profiles/Roles/peripheral.c \
	$(ROOT)/components/profiles/GATT/gattservapp.c \
	$(ROOT)/components/profiles/ota_app/ota_app_service.c

# Object mapping (preserve unique paths under build/obj/)
APP_C_OBJS := $(patsubst %.c,$(OBJ_DIR)/app/%.o,$(APP_C_SRCS))
APP_S_OBJS := $(patsubst %.S,$(OBJ_DIR)/app/%.o,$(APP_S_SRCS))
SDK_C_OBJS := $(patsubst %.c,$(OBJ_DIR)/sdk/%.o,$(notdir $(SDK_C_SRCS)))
ALL_OBJS   := $(APP_C_OBJS) $(APP_S_OBJS) $(SDK_C_OBJS)
DEPS       := $(ALL_OBJS:.o=.d)

# VPATH for SDK C files
vpath %.c $(sort $(dir $(SDK_C_SRCS)))

# =============================================================================
# Compiler & Linker Flags
# =============================================================================
COMMON_CFLAGS := \
	-mcpu=cortex-m0 -mthumb $(OPT_FLAGS) \
	-ffunction-sections -fdata-sections -fno-common \
	-MMD -MP --specs=nano.specs --specs=nosys.specs

APP_CFLAGS := $(COMMON_CFLAGS) -Wall -Wextra -Werror=implicit-function-declaration
SDK_CFLAGS := $(COMMON_CFLAGS) -Wall \
	-Wno-parentheses -Wno-misleading-indentation -Wno-unused-variable \
	-Wno-unused-function -Wno-unused-but-set-variable -Wno-format-overflow

LINKER_SCRIPT := linker/phy6222_keil_compat.ld
ROM_SYM_LD    := $(BUILD_DIR)/rom_sym.ld
RF_LIB_GNU    := $(LIB_DIR)/librf_gnu.a
HOST_LIB_GNU  := $(LIB_DIR)/libble_host_gnu.a

LDFLAGS := \
	-mcpu=cortex-m0 -mthumb --specs=nano.specs --specs=nosys.specs -nostartfiles \
	-Wl,--gc-sections -Wl,--no-warn-rwx-segments \
	-Wl,-Map=$(BUILD_DIR)/$(TARGET).map \
	-T$(LINKER_SCRIPT) -T$(ROM_SYM_LD)

LIBS := -Wl,--start-group $(RF_LIB_GNU) $(HOST_LIB_GNU) -lc_nano -lgcc -Wl,--end-group

BOOT_HEX    ?= bootloader/PB-03_v315_otaboot.hex
PACK_TOOL   := tools/pack_phyplus_ota.py

ELF_OUT     := $(BUILD_DIR)/$(TARGET).elf
RAW_HEX_OUT := $(BUILD_DIR)/$(TARGET)_raw.hex
HEX_OUT     := $(BUILD_DIR)/$(TARGET).hex
HEX16_OUT   := $(BUILD_DIR)/$(TARGET).hex16
HEXF_OUT    := $(BUILD_DIR)/$(TARGET)_merged.hexf
ASM_OUT     := $(BUILD_DIR)/$(TARGET).asm

ALL_TARGETS := $(HEX_OUT) $(HEX16_OUT)
ifneq ($(wildcard $(BOOT_HEX)),)
ALL_TARGETS += $(HEXF_OUT)
endif

# =============================================================================
# Build Rules
# =============================================================================
.PHONY: all hex16 hexf asm bins size test clean

all: $(ALL_TARGETS) size

hex16: $(HEX16_OUT)

hexf: $(HEXF_OUT)

$(BUILD_DIR) $(LIB_DIR):
	$(Q)mkdir -p $@

# Application C objects
$(OBJ_DIR)/app/%.o: %.c
	$(Q)mkdir -p $(dir $@)
	@echo "[CC]  $<"
	$(Q)$(CC) -c $(APP_CFLAGS) $(DEFS) $(INCS) $< -o $@

# Application assembly objects
$(OBJ_DIR)/app/%.o: %.S
	$(Q)mkdir -p $(dir $@)
	@echo "[AS]  $<"
	$(Q)$(CC) -c $(COMMON_CFLAGS) $< -o $@

# Read-only SDK C objects
$(OBJ_DIR)/sdk/%.o: %.c
	$(Q)mkdir -p $(dir $@)
	@echo "[SDK] $<"
	$(Q)$(CC) -c $(SDK_CFLAGS) $(DEFS) $(INCS) $< -o $@

# Auto-generate GNU ld ROM symbol script from Keil bb_rom_sym_m0.txt
$(ROM_SYM_LD): $(ROOT)/misc/bb_rom_sym_m0.txt | $(BUILD_DIR)
	@echo "[SYM] $@"
	$(Q)awk '{ sub(/\r$$/, "") } /^0x[0-9a-fA-F]+[ \t]+[TD][ \t]+/ { printf "PROVIDE(%s = %s);\n", $$3, $$1 }' $< > $@

# Normalize ARMCC 5 .lib archives into build/lib/*.a (leaves root lib/ untouched)
$(RF_LIB_GNU): $(ROOT)/lib/rf.lib tools/normalize_armcc_lib.py | $(LIB_DIR)
	$(Q)$(PYTHON) tools/normalize_armcc_lib.py $< $@
	$(Q)$(RANLIB) $@

$(HOST_LIB_GNU): $(ROOT)/lib/ble_host.lib tools/normalize_armcc_lib.py | $(LIB_DIR)
	$(Q)$(PYTHON) tools/normalize_armcc_lib.py $< $@
	$(Q)$(RANLIB) $@

# Link ELF
$(ELF_OUT): $(ALL_OBJS) $(LINKER_SCRIPT) $(ROM_SYM_LD) $(RF_LIB_GNU) $(HOST_LIB_GNU)
	@echo "[LD]  $@"
	$(Q)$(CC) $(LDFLAGS) $(ALL_OBJS) $(LIBS) -o $@

# Multi-region Intel HEX (re-emits :02000004 per segment to match Keil fromelf --i32combined)
$(RAW_HEX_OUT): $(ELF_OUT)
	$(Q)$(OBJCOPY) -O ihex $< $@

$(HEX_OUT): $(RAW_HEX_OUT) $(PACK_TOOL)
	$(Q)$(PYTHON) $(PACK_TOOL) fixhex $< $@

# PhyPlus original BLE OTA upgrade file (<= 16 KB chunked partitions)
$(HEX16_OUT): $(HEX_OUT) $(PACK_TOOL)
	$(Q)$(PYTHON) $(PACK_TOOL) hex16 $< $@

# Single-file PhyPlusKit merged flashable image (OTA bootloader + App)
$(HEXF_OUT): $(HEX_OUT) $(BOOT_HEX) $(PACK_TOOL)
	$(Q)$(PYTHON) $(PACK_TOOL) hexf --boot $(BOOT_HEX) --app $< --out $@

# Optional disassembly (matches Keil fromelf -c -a -d)
asm: $(ELF_OUT)
	@echo "[ASM] $(ASM_OUT)"
	$(Q)$(OBJDUMP) -d -S $< > $(ASM_OUT)

# Optional per-region raw binary exports (avoids 240 MB sparse gap)
bins: $(ELF_OUT)
	@echo "[BIN] exporting per-region binaries to $(BUILD_DIR)/bin/"
	$(Q)mkdir -p $(BUILD_DIR)/bin
	$(Q)$(OBJCOPY) -O binary -j .jump_table $< $(BUILD_DIR)/bin/JUMP_TABLE
	$(Q)$(OBJCOPY) -O binary -j .er_irom1   $< $(BUILD_DIR)/bin/ER_IROM1
	$(Q)$(OBJCOPY) -O binary -j .er_irom2   $< $(BUILD_DIR)/bin/ER_IROM2
	$(Q)$(OBJCOPY) -O binary -j .er_rom_xip $< $(BUILD_DIR)/bin/ER_ROM_XIP

size: $(ELF_OUT)
	$(Q)$(SIZE) --format=berkeley $<

# =============================================================================
# Linux Host Unit Tests (tests pure-C user_define/ modules natively)
# =============================================================================
HOST_TEST_BIN := $(BUILD_DIR)/test_user_define
HOST_TEST_SRCS := \
	tests/test_user_define.c \
	source/user_define/app_event.c \
	source/user_define/app_logic.c

test: | $(BUILD_DIR)
	@echo "[HOST TEST] compiling & running $(HOST_TEST_BIN)"
	$(Q)$(HOST_CC) -std=c11 -Wall -Wextra -Werror -g -O1 \
		-fsanitize=address,undefined \
		-Isource/user_define \
		$(HOST_TEST_SRCS) -o $(HOST_TEST_BIN)
	$(Q)./$(HOST_TEST_BIN)

clean:
	$(Q)rm -rf $(BUILD_DIR)

-include $(DEPS)
