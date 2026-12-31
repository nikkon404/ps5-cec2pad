# ps5-cec2pad
# SPDX-License-Identifier: GPL-3.0-or-later
#
#   scripts/fetch-sdk.sh          build the pinned SDK into ./.sdk
#   export PS5_PAYLOAD_SDK=$PWD/.sdk
#   make                          build/cec2pad_v<version>.elf
#   make test                     host unit tests, no SDK needed

BUILD := build
WARN  := -std=c11 -Wall -Wextra -Wshadow -Wstrict-prototypes -Wmissing-prototypes -Werror

COMMON := src/common/controllers.c src/common/klog_reader.c src/common/log.c \
          src/common/pads.c src/common/platform.c src/mapping.c
BRIDGE := src/bridge/main.c src/bridge/front.c src/bridge/vpad.c src/bridge/web.c src/panel.c $(COMMON)
# Payload managers read the title and version from the file name (pldmgr).
VERSION := $(shell sed -n 's/^.define C2P_VERSION "\(.*\)"/\1/p' src/version.h)
BRIDGE_ELF := $(BUILD)/cec2pad_v$(VERSION).elf
HEADERS := $(wildcard src/*.h src/*/*.h)

.DEFAULT_GOAL := all
.PHONY: all bridge test clean sdk-check

all: bridge
bridge: $(BRIDGE_ELF)

# Only the ELF target needs the SDK.
ifneq ($(filter-out test clean,$(or $(MAKECMDGOALS),all)),)
ifndef PS5_PAYLOAD_SDK
$(error PS5_PAYLOAD_SDK is undefined: run scripts/fetch-sdk.sh, then export PS5_PAYLOAD_SDK=$(CURDIR)/.sdk)
endif
include $(PS5_PAYLOAD_SDK)/toolchain/prospero.mk
endif

# The v0.50 SDK release does not support firmware 14.40. SDK_CHECK=0 overrides.
SDK_PIN := $(shell sed -n 's/^SDK_COMMIT="\(.*\)"/\1/p' scripts/fetch-sdk.sh)
SDK_CHECK ?= 1
sdk-check:
	@if [ "$(SDK_CHECK)" != 0 ] && \
	    [ "$$(cat '$(PS5_PAYLOAD_SDK)/cec2pad-sdk-commit' 2>/dev/null)" != "$(SDK_PIN)" ]; then \
	    echo "This is not the pinned SDK ($(SDK_PIN)): run scripts/fetch-sdk.sh"; exit 1; fi

PS5_CFLAGS := $(WARN) -O2 -I$(BUILD)
PS5_LIBS   := -lScePad -lSceUserService

# Embed the web panel as a C string literal.
$(BUILD)/panel_html.h: src/bridge/panel.html Makefile | $(BUILD)
	sed -e 's/\\/\\\\/g' -e 's/"/\\"/g' -e 's/^/"/' -e 's/$$/\\n"/' $< > $@

$(BRIDGE_ELF): $(BRIDGE) $(HEADERS) $(BUILD)/panel_html.h Makefile | sdk-check $(BUILD)
	$(CC) $(PS5_CFLAGS) -o $@ $(BRIDGE) $(PS5_LIBS)

HOST_CC ?= cc
HOST_CFLAGS := $(WARN) -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all

test: $(BUILD)/test_mapping $(BUILD)/test_controllers $(BUILD)/test_panel
	$(BUILD)/test_mapping
	$(BUILD)/test_controllers
	$(BUILD)/test_panel

$(BUILD)/test_mapping: tests/test_mapping.c src/mapping.c src/mapping.h tests/check.h | $(BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -o $@ tests/test_mapping.c src/mapping.c

$(BUILD)/test_controllers: tests/test_controllers.c src/common/controllers.c \
                           src/common/controllers.h tests/check.h | $(BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -o $@ tests/test_controllers.c src/common/controllers.c

$(BUILD)/test_panel: tests/test_panel.c src/panel.c src/panel.h src/version.h src/mapping.c src/mapping.h \
                     tests/check.h | $(BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -o $@ tests/test_panel.c src/panel.c src/mapping.c

$(BUILD):
	mkdir -p $@

clean:
	rm -rf $(BUILD)
