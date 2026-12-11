# =============================================================================
# tools/gcc_build/mk/toolchain.mk
# Toolchain detection, common flags, warning tiers, and build switches.
# =============================================================================

DEFAULT_ARM_BIN := $(shell command -v arm-none-eabi-gcc >/dev/null 2>&1 && echo arm-none-eabi- || echo $(HOME)/.local/bin/arm-none-eabi-)
CROSS_COMPILE   ?= $(DEFAULT_ARM_BIN)

CC          := $(CROSS_COMPILE)gcc
RANLIB      := $(CROSS_COMPILE)ranlib
OBJCOPY     := $(CROSS_COMPILE)objcopy
OBJDUMP     := $(CROSS_COMPILE)objdump
READELF     := $(CROSS_COMPILE)readelf
SIZE        := $(CROSS_COMPILE)size
HOST_CC     ?= gcc
PYTHON      ?= python3

# Common user-overridable switches
DEBUG               ?= 0
V                   ?= 0
APP_STRICT_WARNINGS ?= 0
STACK_SIZE          ?= 0x800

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

GCC_COMPAT_H := $(GCC_BUILD_DIR)/port/gcc_compat.h

COMMON_ASFLAGS := \
	-mcpu=cortex-m0 -mthumb $(OPT_FLAGS) \
	-ffunction-sections -fdata-sections -fno-common \
	-MMD -MP --specs=nano.specs --specs=nosys.specs

COMMON_CFLAGS := \
	$(COMMON_ASFLAGS) \
	-include $(GCC_COMPAT_H)

ifeq ($(APP_STRICT_WARNINGS),1)
APP_CFLAGS := $(COMMON_CFLAGS) -Wall -Wextra -Werror=implicit-function-declaration
else
APP_CFLAGS := $(COMMON_CFLAGS) -Wall \
	-Wno-parentheses -Wno-misleading-indentation -Wno-unused-variable \
	-Wno-unused-function -Wno-unused-but-set-variable -Wno-format-overflow
endif

SDK_CFLAGS := $(COMMON_CFLAGS) -Wall \
	-Wno-parentheses -Wno-misleading-indentation -Wno-unused-variable \
	-Wno-unused-function -Wno-unused-but-set-variable -Wno-format-overflow \
	-Wno-error=incompatible-pointer-types

PORT_CFLAGS := $(COMMON_CFLAGS) -Wall -Wextra -Werror=implicit-function-declaration
