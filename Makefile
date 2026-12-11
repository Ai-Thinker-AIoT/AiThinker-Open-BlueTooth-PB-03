# =============================================================================
# AI-Thinker PB-03 (PHY6222 / PHY6252) Top-Level Linux GCC Build Orchestrator
#
# Common usage:
#   make list-demos               List all Linux-GCC-enabled demos
#   make DEMO=low_power_adv -j    Build a single demo
#   make DEMO=ble_ping DEBUG=1 -j Build a single demo with debug flags
#   make all-demos -j             Build all 8 ai-thinker-demo projects
#   make clean DEMO=low_power_adv Clean a single demo
#   make clean-all                Clean all demos
# =============================================================================

DEMO_ROOT := example/ai-thinker-demo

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

.PHONY: help list-demos build all-demos clean clean-all $(DEMOS)

help:
	@echo "AI-Thinker PB-03 Linux GCC Build System (tools/gcc_build/)"
	@echo ""
	@echo "Targets:"
	@echo "  make all-demos -j             Build all $(words $(DEMOS)) demos"
	@echo "  make DEMO=<name> -j           Build one demo (or: make <name> -j)"
	@echo "  make clean DEMO=<name>        Clean one demo"
	@echo "  make clean-all                Clean all demos"
	@echo "  make list-demos               List available demos"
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
