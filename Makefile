# =============================================================================
# AI-Thinker PB-03 (PHY6222 / PHY6252) Top-Level Linux GCC Build Orchestrator
#
# Common usage:
#   make list-demos                                 List all Linux-GCC demos
#   make DEMO=low_power_adv -j                      Build a single demo
#   make DEMO=ble_ping DEBUG=1 -j                   Build with debug flags
#   make all-demos -j                               Build all 8 demos
#   make flash DEMO=low_power_adv PORT=/dev/ttyUSB0 Build & flash via UART ISP
#   make monitor DEMO=low_power_adv PORT=/dev/ttyUSB0 Open serial log monitor
#   make chipinfo PORT=/dev/ttyUSB0                 Probe chip rev & Flash ID
#   make check-env                                  Check Linux GCC build/flash environment
#   make clean DEMO=low_power_adv                   Clean a single demo
#   make clean-all                                  Clean all demos
# =============================================================================

DEMO_ROOT  := example/ai-thinker-demo
FLASH_TOOL := tools/gcc_build/tools/flash_phy6222.py
PYTHON     ?= python3
PORT       ?=
MON_BAUD   ?= 115200

DEMOS := \
	low_power_adv \
	spi_master_test \
	periph_uart_tput \
	periph_spi_bridge \
	slb_ota \
	ble_ping \
	multiconn \
	slboot

ifdef DEMO
.DEFAULT_GOAL := build
else
.DEFAULT_GOAL := help
endif

.PHONY: help list-demos build all-demos clean clean-all flash monitor chipinfo erase check-env test-tools $(DEMOS)

help:
	@echo "AI-Thinker PB-03 Linux GCC Build & Flash System (tools/gcc_build/)"
	@echo ""
	@echo "Build targets:"
	@echo "  make all-demos -j                               Build all $(words $(DEMOS)) demos"
	@echo "  make DEMO=<name> -j                             Build one demo (or: make <name> -j)"
	@echo "  make clean DEMO=<name>                          Clean one demo"
	@echo "  make clean-all                                  Clean all demos"
	@echo "  make list-demos                                 List available demos"
	@echo ""
	@echo "Flash & Monitor targets (Linux UART ISP, requires pyserial):"
	@echo "  make flash DEMO=<name> PORT=/dev/ttyUSB0        Build & flash a demo (auto-bundles slboot for SLB demos)"
	@echo "  make monitor DEMO=<name> PORT=/dev/ttyUSB0      Open UART monitor with demo's default baud rate"
	@echo "  make chipinfo PORT=/dev/ttyUSB0                 Connect to ROM bootloader and print chip/Flash info"
	@echo "  make erase PORT=/dev/ttyUSB0 [ERASE_ALL=1]      Erase Flash via UART ISP"
	@echo "  make check-env                                  Verify Linux GCC toolchain & host dependencies"
	@echo "  make test-tools                                 Run unit tests for build/flash host tools"
	@echo ""
	@echo "Demos: $(DEMOS)"

list-demos:
	@printf '%s\n' $(DEMOS)

ifdef DEMO
build:
	@if [ ! -f "$(DEMO_ROOT)/$(DEMO)/Makefile" ]; then \
		echo "Error: unknown demo '$(DEMO)'. Available: $(DEMOS)" >&2; \
		exit 1; \
	fi
	@$(MAKE) -C $(DEMO_ROOT)/$(DEMO)

clean:
	@if [ ! -f "$(DEMO_ROOT)/$(DEMO)/Makefile" ]; then \
		echo "Error: unknown demo '$(DEMO)'. Available: $(DEMOS)" >&2; \
		exit 1; \
	fi
	@$(MAKE) -C $(DEMO_ROOT)/$(DEMO) clean
else
build: help
clean: clean-all
endif

$(DEMOS):
	@echo "==================================================================="
	@echo "[DEMO] Building $@"
	@echo "==================================================================="
	@$(MAKE) -C $(DEMO_ROOT)/$@

all-demos:
	@for d in $(DEMOS); do \
		echo "==================================================================="; \
		echo "[DEMO] Building $$d"; \
		echo "==================================================================="; \
		$(MAKE) -C $(DEMO_ROOT)/$$d || exit 1; \
	done
	@echo "==================================================================="
	@echo "[OK] All $(words $(DEMOS)) demos built successfully!"
	@echo "==================================================================="

clean-all:
	@for d in $(DEMOS); do \
		$(MAKE) -C $(DEMO_ROOT)/$$d clean || exit 1; \
	done

flash:
	@if [ -z "$(DEMO)" ]; then \
		echo "Error: DEMO is required (e.g. make flash DEMO=low_power_adv PORT=/dev/ttyUSB0)" >&2; \
		exit 1; \
	fi
	@if [ ! -f "$(DEMO_ROOT)/$(DEMO)/Makefile" ]; then \
		echo "Error: unknown demo '$(DEMO)'. Available: $(DEMOS)" >&2; \
		exit 1; \
	fi
	@$(MAKE) -C $(DEMO_ROOT)/$(DEMO) flash

monitor:
ifdef DEMO
	@if [ ! -f "$(DEMO_ROOT)/$(DEMO)/Makefile" ]; then \
		echo "Error: unknown demo '$(DEMO)'. Available: $(DEMOS)" >&2; \
		exit 1; \
	fi
	@$(MAKE) -C $(DEMO_ROOT)/$(DEMO) monitor
else
	@if [ -z "$(PORT)" ]; then \
		echo "Error: PORT is required (e.g. make monitor PORT=/dev/ttyUSB0 [MON_BAUD=115200])" >&2; \
		exit 1; \
	fi
	@$(PYTHON) $(FLASH_TOOL) monitor -p $(PORT) -b $(MON_BAUD)
endif

chipinfo:
	@if [ -z "$(PORT)" ]; then \
		echo "Error: PORT is required (e.g. make chipinfo PORT=/dev/ttyUSB0)" >&2; \
		exit 1; \
	fi
	@$(PYTHON) $(FLASH_TOOL) info -p $(PORT) $(FLASH_FLAGS)

erase:
	@if [ -z "$(PORT)" ]; then \
		echo "Error: PORT is required (e.g. make erase PORT=/dev/ttyUSB0 [ERASE_ALL=1])" >&2; \
		exit 1; \
	fi
	@$(PYTHON) $(FLASH_TOOL) erase -p $(PORT) \
		$(if $(filter 1,$(ERASE_ALL)),--all,) \
		$(FLASH_FLAGS)

check-env:
	@./scripts/setup-linux-env.sh --check

test-tools:
	@$(PYTHON) tools/gcc_build/tools/test_flash_phy6222.py
