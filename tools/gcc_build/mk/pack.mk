# =============================================================================
# tools/gcc_build/mk/pack.mk
# Keil-compatible .hex, PhyPlus OTA .hex16, merged .hexf, disassembly, raw bins.
# =============================================================================

PACK_TOOL   := $(GCC_BUILD_DIR)/tools/pack_phyplus_ota.py
FLASH_TOOL  := $(GCC_BUILD_DIR)/tools/flash_phy6222.py
BOOT_HEX    ?= $(GCC_BUILD_DIR)/bootloader/PB-03_v315_otaboot.hex

# Decouple PHY_OTA_ENABLE macro from automatic PhyPlus PB-03_v315_otaboot.hex
# packaging: demos using slboot + PPSP (e.g. slb_ota) set PACK_PHY_OTA := 0.
ifeq ($(OTA_MODE),phy_ota)
PACK_PHY_OTA ?= 1
else
PACK_PHY_OTA ?= 0
endif

ELF_OUT     := $(BUILD_DIR)/$(TARGET).elf
RAW_HEX_OUT := $(BUILD_DIR)/$(TARGET)_raw.hex
HEX_OUT     := $(BUILD_DIR)/$(TARGET).hex
HEX16_OUT   := $(BUILD_DIR)/$(TARGET).hex16
HEXF_OUT    := $(BUILD_DIR)/$(TARGET)_merged.hexf
ASM_OUT     := $(BUILD_DIR)/$(TARGET).asm

ALL_TARGETS := $(HEX_OUT)
ifeq ($(PACK_PHY_OTA),1)
ALL_TARGETS += $(HEX16_OUT)
ifneq ($(wildcard $(BOOT_HEX)),)
ALL_TARGETS += $(HEXF_OUT)
endif
endif

# Linux UART ISP flashing / monitor defaults
PORT        ?=
BAUD        ?= 115200
MON_BAUD    ?= 115200
ERASE_ALL   ?= 0
FLASH_BOOT  ?=
FLASH_FLAGS ?=

ifeq ($(PACK_PHY_OTA),1)
ifneq ($(wildcard $(BOOT_HEX)),)
FLASH_IMAGE ?= $(HEXF_OUT)
else
FLASH_IMAGE ?= $(HEX_OUT)
endif
else
FLASH_IMAGE ?= $(HEX_OUT)
endif

.PHONY: hex16 hexf asm bins memreport flash erase chipinfo monitor

hex16: $(HEX16_OUT)

hexf: $(HEXF_OUT)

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

HAS_ER_ROM_XIP ?= 1

# Optional per-region raw binary exports (avoids 240 MB sparse gap)
bins: $(ELF_OUT)
	@echo "[BIN] exporting per-region binaries to $(BUILD_DIR)/bin/"
	$(Q)mkdir -p $(BUILD_DIR)/bin
	$(Q)$(OBJCOPY) -O binary -j .jump_table $< $(BUILD_DIR)/bin/JUMP_TABLE
ifeq ($(HAS_ER_ROM_XIP),1)
	$(Q)$(OBJCOPY) -O binary -j .er_irom1   $< $(BUILD_DIR)/bin/ER_IROM1
ifeq ($(HAS_ER_IROM2),1)
	$(Q)$(OBJCOPY) -O binary -j .er_irom2   $< $(BUILD_DIR)/bin/ER_IROM2
endif
	$(Q)$(OBJCOPY) -O binary -j .er_rom_xip $< $(BUILD_DIR)/bin/ER_ROM_XIP
else
	$(Q)$(OBJCOPY) -O binary -j .er_rom_code    $< $(BUILD_DIR)/bin/ER_ROM_CODE
	$(Q)$(OBJCOPY) -O binary -j .ota_app_loader $< $(BUILD_DIR)/bin/OTA_APP_LOADER
endif

memreport: $(ELF_OUT)
	@echo "=== Memory Sections ($(ELF_OUT)) ==="
	$(Q)$(SIZE) --format=sysv --radix=16 $< | awk 'NR<=2 || /^\.(jump_table|global_config|er_rom_xip|er_irom1|er_irom2|er_rom_code|ota_sector|ota_app_loader|bss|stack)/ { print }'
	$(Q)$(SIZE) --format=berkeley $<

# Linux UART ISP flashing (smart 4 KB sector erase preserves 0x11004000 MAC/RF trim)
flash: all
	@if [ -n "$(FLASH_BOOT)" ] && [ ! -f "$(FLASH_BOOT)" ] && [ "$(FLASH_BOOT)" = "../slboot/build/slboot.hex" ]; then \
		echo "[BOOT] Building companion slboot first..."; \
		$(MAKE) -C ../slboot; \
	fi
	@if [ -z "$(PORT)" ] && [ -z "$(findstring --dry-run,$(FLASH_FLAGS))" ]; then \
		echo "Error: PORT is required (e.g. make flash PORT=/dev/ttyUSB0)" >&2; \
		exit 1; \
	fi
	$(Q)$(PYTHON) $(FLASH_TOOL) flash $(FLASH_IMAGE) \
		$(if $(PORT),-p $(PORT),) \
		-b $(BAUD) \
		$(if $(FLASH_BOOT),--boot $(FLASH_BOOT),) \
		$(if $(filter 1,$(ERASE_ALL)),--erase-all,) \
		$(FLASH_FLAGS)

chipinfo:
	@if [ -z "$(PORT)" ]; then \
		echo "Error: PORT is required (e.g. make chipinfo PORT=/dev/ttyUSB0)" >&2; \
		exit 1; \
	fi
	$(Q)$(PYTHON) $(FLASH_TOOL) info -p $(PORT) $(FLASH_FLAGS)

erase:
	@if [ -z "$(PORT)" ]; then \
		echo "Error: PORT is required (e.g. make erase PORT=/dev/ttyUSB0)" >&2; \
		exit 1; \
	fi
	$(Q)$(PYTHON) $(FLASH_TOOL) erase -p $(PORT) \
		$(if $(filter 1,$(ERASE_ALL)),--all,) \
		$(FLASH_FLAGS)

monitor:
	@if [ -z "$(PORT)" ]; then \
		echo "Error: PORT is required (e.g. make monitor PORT=/dev/ttyUSB0)" >&2; \
		exit 1; \
	fi
	$(Q)$(PYTHON) $(FLASH_TOOL) monitor -p $(PORT) -b $(MON_BAUD)
