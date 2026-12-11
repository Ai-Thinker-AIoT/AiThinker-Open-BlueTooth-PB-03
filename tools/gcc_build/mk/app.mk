# =============================================================================
# tools/gcc_build/mk/app.mk
# Main entry point included by each example's Makefile.
#
# Required variables from caller:
#   TARGET      - Output basename (e.g. low_power_adv)
#   ROOT        - Relative path to repository root (e.g. ../../..)
#   APP_C_SRCS  - Application C sources
#
# Common optional variables:
#   BLE_ROLE, OTA_MODE, SLEEP, SDK_MODS, APP_INCS, APP_S_SRCS,
#   EXTRA_DEFS, EXTRA_SDK_INCS, EXTRA_SDK_C_SRCS,
#   XIP_OBJS, HAS_ER_IROM2, ER_IROM1_LEN, ER_IROM2_ORIGIN, ER_IROM2_LEN,
#   ER_ROM_XIP_LEN, STACK_SIZE, APP_STRICT_WARNINGS, HOST_TEST_SRCS, HOST_TEST_INCS
# =============================================================================

ifndef TARGET
$(error TARGET must be defined before including app.mk)
endif

ifndef ROOT
$(error ROOT must be defined before including app.mk)
endif

GCC_BUILD_DIR := $(ROOT)/tools/gcc_build
BUILD_DIR     ?= build
OBJ_DIR       := $(BUILD_DIR)/obj
LIB_DIR       ?= $(BUILD_DIR)/lib

.DEFAULT_GOAL := all

include $(GCC_BUILD_DIR)/mk/toolchain.mk
include $(GCC_BUILD_DIR)/mk/sdk_modules.mk
include $(GCC_BUILD_DIR)/mk/linker.mk
include $(GCC_BUILD_DIR)/mk/pack.mk

INCS := $(APP_INCS) $(SDK_INCS)

# Shared GCC port sources (startup + AEABI shims)
PORT_C_SRCS := $(GCC_BUILD_DIR)/port/aeabi_compat.c
PORT_S_SRCS := $(GCC_BUILD_DIR)/port/startup_phy6222.S

# Object mapping
APP_C_OBJS  := $(patsubst %.c,$(OBJ_DIR)/app/%.o,$(APP_C_SRCS))
APP_S_OBJS  := $(patsubst %.S,$(OBJ_DIR)/app/%.o,$(APP_S_SRCS))
PORT_C_OBJS := $(patsubst %.c,$(OBJ_DIR)/port/%.o,$(notdir $(PORT_C_SRCS)))
PORT_S_OBJS := $(patsubst %.S,$(OBJ_DIR)/port/%.o,$(notdir $(PORT_S_SRCS)))
SDK_C_OBJS  := $(patsubst %.c,$(OBJ_DIR)/sdk/%.o,$(notdir $(SDK_C_SRCS)))

ALL_OBJS := $(APP_C_OBJS) $(APP_S_OBJS) $(PORT_C_OBJS) $(PORT_S_OBJS) $(SDK_C_OBJS)
DEPS     := $(ALL_OBJS:.o=.d)

# VPATH for SDK C files
vpath %.c $(sort $(dir $(SDK_C_SRCS)))

# ARMCC5 .lib -> GNU ld .a normalization
NORM_TOOL     := $(GCC_BUILD_DIR)/tools/normalize_armcc_lib.py
GNU_LIBS_LIST := $(foreach l,$(sort $(SDK_ARMCC_LIBS)),$(LIB_DIR)/lib$(l)_gnu.a)
LIBS          := -Wl,--start-group $(GNU_LIBS_LIST) -lc_nano -lgcc -Wl,--end-group

# =============================================================================
# Build Rules
# =============================================================================
.PHONY: all size clean

all: $(ALL_TARGETS) memreport

size: memreport

$(BUILD_DIR) $(LIB_DIR):
	$(Q)mkdir -p $@

# Track compile flags so switching DEBUG=1 / SLEEP=0 triggers clean recompilation
CC_CFG_STAMP := $(BUILD_DIR)/.cc_cfg
ifneq ($(MAKECMDGOALS),clean)
_CC_SIG_NEW := $(strip $(OPT_FLAGS) | $(DEFS) | STACK_SIZE=$(STACK_SIZE))
_CC_SIG_OLD := $(strip $(if $(wildcard $(CC_CFG_STAMP)),$(file <$(CC_CFG_STAMP)),))
ifneq ($(_CC_SIG_NEW),$(_CC_SIG_OLD))
$(shell mkdir -p $(BUILD_DIR))
$(file >$(CC_CFG_STAMP),$(_CC_SIG_NEW))
endif
endif

# Application C objects
$(OBJ_DIR)/app/%.o: %.c $(CC_CFG_STAMP)
	$(Q)mkdir -p $(dir $@)
	@echo "[CC]  $<"
	$(Q)$(CC) -c $(APP_CFLAGS) $(DEFS) $(INCS) $< -o $@

# Application assembly objects
$(OBJ_DIR)/app/%.o: %.S $(CC_CFG_STAMP)
	$(Q)mkdir -p $(dir $@)
	@echo "[AS]  $<"
	$(Q)$(CC) -c $(COMMON_ASFLAGS) -DSTACK_SIZE=$(STACK_SIZE) $< -o $@

# Shared port C objects
$(OBJ_DIR)/port/%.o: $(GCC_BUILD_DIR)/port/%.c $(CC_CFG_STAMP)
	$(Q)mkdir -p $(dir $@)
	@echo "[PRT] $<"
	$(Q)$(CC) -c $(PORT_CFLAGS) $(DEFS) $(INCS) $< -o $@

# Shared port assembly objects
$(OBJ_DIR)/port/%.o: $(GCC_BUILD_DIR)/port/%.S $(CC_CFG_STAMP)
	$(Q)mkdir -p $(dir $@)
	@echo "[AS]  $<"
	$(Q)$(CC) -c $(COMMON_ASFLAGS) -DSTACK_SIZE=$(STACK_SIZE) $< -o $@

# Read-only SDK C objects
$(OBJ_DIR)/sdk/%.o: %.c $(CC_CFG_STAMP)
	$(Q)mkdir -p $(dir $@)
	@echo "[SDK] $<"
	$(Q)$(CC) -c $(SDK_CFLAGS) $(DEFS) $(INCS) $< -o $@

# Generic rule: normalize any $(ROOT)/lib/<name>.lib into $(LIB_DIR)/lib<name>_gnu.a
$(LIB_DIR)/lib%_gnu.a: $(ROOT)/lib/%.lib $(NORM_TOOL) | $(LIB_DIR)
	$(Q)$(PYTHON) $(NORM_TOOL) $< $@
	$(Q)$(RANLIB) $@

# Link ELF
$(ELF_OUT): $(ALL_OBJS) $(LINKER_SCRIPT) $(XIP_OBJS_LD) $(ROM_SYM_LD) $(GNU_LIBS_LIST)
	@echo "[LD]  $@"
	$(Q)$(CC) $(LDFLAGS) $(ALL_OBJS) $(LIBS) -o $@

clean:
	$(Q)rm -rf $(BUILD_DIR)

# Optional Linux host unit tests (when HOST_TEST_SRCS is provided)
ifdef HOST_TEST_SRCS
.PHONY: test
HOST_TEST_BIN := $(BUILD_DIR)/test_host
test: | $(BUILD_DIR)
	@echo "[HOST TEST] compiling & running $(HOST_TEST_BIN)"
	$(Q)$(HOST_CC) -std=c11 -Wall -Wextra -Werror -g -O1 \
		-fsanitize=address,undefined \
		$(HOST_TEST_INCS) \
		$(HOST_TEST_SRCS) -o $(HOST_TEST_BIN)
	$(Q)./$(HOST_TEST_BIN)
endif

-include $(DEPS)
