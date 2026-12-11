# =============================================================================
# tools/gcc_build/mk/linker.mk
# Parameterized GNU ld script preprocessing, XIP list generation, and ROM syms.
# =============================================================================

HAS_ER_IROM2       ?= 1
ER_IROM2_ORIGIN    ?= 0x1FFFC000
ER_IROM2_LEN       ?= 0x4000
ER_ROM_XIP_ORIGIN  ?= 0x11020000
ER_ROM_XIP_LEN     ?= 0x20000
XIP_CONSTDATA      ?= 0
XIP_SOFTFLOAT      ?= 1

# Auto-derive ER_IROM1_LEN if not explicitly set by the app
ifndef ER_IROM1_LEN
ifeq ($(HAS_ER_IROM2),1)
ER_IROM1_LEN := ($(ER_IROM2_ORIGIN) - 0x1FFF1838)
else
ER_IROM1_LEN := 0x0E7C8
endif
endif

# Enforce retention SRAM boundary (< 0x1FFFC000) automatically when SLEEP=1
CHECK_SLEEP_SRAM ?= $(SLEEP)

LINKER_TEMPLATE ?= $(GCC_BUILD_DIR)/linker/phy6222_app.ld.S
LINKER_SCRIPT   := $(BUILD_DIR)/app.ld
XIP_OBJS_LD     := $(BUILD_DIR)/xip_objs.ld
ROM_SYM_LD      := $(BUILD_DIR)/rom_sym.ld
LD_CFG_STAMP    := $(BUILD_DIR)/.ld_cfg

LD_PP_FLAGS := \
	-DLD_ER_IROM1_LEN="$(ER_IROM1_LEN)" \
	-DLD_HAS_ER_IROM2=$(HAS_ER_IROM2) \
	-DLD_ER_IROM2_ORIGIN=$(ER_IROM2_ORIGIN) \
	-DLD_ER_IROM2_LEN=$(ER_IROM2_LEN) \
	-DLD_ER_ROM_XIP_ORIGIN=$(ER_ROM_XIP_ORIGIN) \
	-DLD_ER_ROM_XIP_LEN=$(ER_ROM_XIP_LEN) \
	-DLD_USE_BLE_HOST=$(USE_BLE_HOST) \
	-DLD_XIP_CONSTDATA=$(XIP_CONSTDATA) \
	-DLD_XIP_SOFTFLOAT=$(XIP_SOFTFLOAT) \
	-DLD_CHECK_SLEEP_SRAM=$(CHECK_SLEEP_SRAM)

# Persist linker config signature so changing Makefile params/XIP_OBJS triggers relink
# without causing spurious rebuilds on unchanged incremental `make`.
ifneq ($(MAKECMDGOALS),clean)
_LD_SIG_NEW := $(strip $(LD_PP_FLAGS) | XIP_OBJS=$(XIP_OBJS))
_LD_SIG_OLD := $(strip $(if $(wildcard $(LD_CFG_STAMP)),$(file <$(LD_CFG_STAMP)),))
ifneq ($(_LD_SIG_NEW),$(_LD_SIG_OLD))
$(shell mkdir -p $(BUILD_DIR))
$(file >$(LD_CFG_STAMP),$(_LD_SIG_NEW))
endif
endif

$(XIP_OBJS_LD): $(LD_CFG_STAMP) | $(BUILD_DIR)
	@echo "[XIP] $@"
	$(Q){ \
		echo "/* Auto-generated from XIP_OBJS */"; \
		for obj in $(XIP_OBJS); do \
			printf "        *%s(.text .text.* .rodata .rodata.*)\n" "$$obj"; \
		done; \
	} > $@

$(LINKER_SCRIPT): $(LINKER_TEMPLATE) $(LD_CFG_STAMP) | $(BUILD_DIR)
	@echo "[LD ] $@ (preprocessed)"
	$(Q)$(CC) -E -P -x c -undef $(LD_PP_FLAGS) $< -o $@

# Auto-generate GNU ld ROM symbol script from Keil bb_rom_sym_m0.txt
$(ROM_SYM_LD): $(ROOT)/misc/bb_rom_sym_m0.txt | $(BUILD_DIR)
	@echo "[SYM] $@"
	$(Q)awk '{ sub(/\r$$/, "") } /^0x[0-9a-fA-F]+[ \t]+[TD][ \t]+/ { printf "PROVIDE(%s = %s);\n", $$3, $$1 }' $< > $@

LDFLAGS := \
	-mcpu=cortex-m0 -mthumb --specs=nano.specs --specs=nosys.specs -nostartfiles \
	-Wl,--gc-sections -Wl,--no-warn-rwx-segments \
	-Wl,-Map=$(BUILD_DIR)/$(TARGET).map \
	-L$(BUILD_DIR) \
	-T$(LINKER_SCRIPT) -T$(ROM_SYM_LD)
