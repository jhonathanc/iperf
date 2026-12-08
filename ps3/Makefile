.DEFAULT_GOAL := all

PS3DEV ?= /usr/local/ps3dev
PSL1GHT ?= $(PS3DEV)
include $(PSL1GHT)/ppu_rules

TITLE := iperf3
APPID := IPERF0003
BUILD ?= build
BUILDDIR := $(abspath $(BUILD))/package
TARGET := $(BUILD)/iperf3
CORE := cjson dscp iperf_api iperf_client_api iperf_error iperf_locale \
        iperf_server_api iperf_tcp iperf_time iperf_udp iperf_util net tcp_info timer units
OBJECTS := $(addprefix $(BUILD)/,$(addsuffix .o,$(CORE) platform main screen))
CPPFLAGS += $(LIBPSL1GHT_INC) -I. -I$(BUILD) -I../src
CFLAGS += $(MACHDEP) -std=gnu11 -O2 -g -Wall -Wextra -Wno-unused-parameter -MMD -MP
PS3_LIBS := -lrsx -lgcm_sys -lio -lsysutil -lnetctl -lnet -lsysmodule -lrt -llv2 -lm
RUNTIME ?=
RUNTIME_OBJS := $(if $(RUNTIME),$(RUNTIME)/lv2-crt0.o $(RUNTIME)/librt.a)
RUNTIME_FLAGS := $(if $(RUNTIME),-B$(RUNTIME)/ -L$(RUNTIME))

# The 2020 startup runtime is an option for consoles affected by the
# pre-main black screen reported with newer PSL1GHT releases on PS3HEN.
HEN_REV := 6e565a70e927f55813babe86dc6f64149535f908
HEN_SHA256 := ffa969a4f91bffdb9211340ea5010ade40b6b50fef10c62735514ac7b7c58929
HEN_ARCHIVE := $(CURDIR)/build/psl1ght-$(HEN_REV).tar.gz
HEN_RUNTIME := $(CURDIR)/build/hen-runtime
HEN_PS3DEV ?= $(if $(wildcard /usr/local/ps3dev/ppu/bin/ppu-gcc),/usr/local/ps3dev,$(PS3DEV))

.PHONY: all hen clean
all: $(TARGET).pkg

hen: $(HEN_RUNTIME)/.revision
	$(MAKE) BUILD=build/hen RUNTIME="$(HEN_RUNTIME)" all

$(HEN_ARCHIVE):
	mkdir -p "$(dir $@)"
	curl -fLsS --retry 2 "https://codeload.github.com/ps3dev/PSL1GHT/tar.gz/$(HEN_REV)" -o "$@.tmp"
	printf '%s  %s\n' "$(HEN_SHA256)" "$@.tmp" | sha256sum -c
	mv "$@.tmp" "$@"

$(HEN_RUNTIME)/.revision: $(HEN_ARCHIVE)
	+set -eu; \
		printf '%s  %s\n' "$(HEN_SHA256)" "$<" | sha256sum -c; \
		src=$$(mktemp -d); trap 'rm -rf -- "$$src"' EXIT; \
		tar -xzf "$<" --strip-components=1 -C "$$src"; \
		$(MAKE) -C "$$src/ppu/crt" PS3DEV="$(HEN_PS3DEV)" PSL1GHT="$$src"; \
		$(MAKE) -C "$$src/ppu/librt" PS3DEV="$(HEN_PS3DEV)" PSL1GHT="$$src"; \
		mkdir -p "$(HEN_RUNTIME)"; \
		cp "$$src/ppu/crt/ppu/"lv2-*.o "$$src/ppu/crt/lv2.ld" \
			"$$src/ppu/librt/lib/ppu/librt.a" "$(HEN_RUNTIME)/"; \
		printf '%s\n' "$(HEN_REV)" > "$@"

$(BUILD):
	mkdir -p $@

$(BUILD)/version.h: ../src/version.h.in ../configure Makefile | $(BUILD)
	sed "s/@PACKAGE_VERSION@/$$(sed -n "s/^PACKAGE_VERSION='\([^']*\)'.*/\1/p" ../configure)/" $< | tr -d '\r' > $@

$(BUILD)/%.o: ../src/%.c $(BUILD)/version.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD)/main.o: main.c $(BUILD)/version.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: %.c $(BUILD)/version.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(TARGET).elf: $(OBJECTS) $(RUNTIME_OBJS)
	$(CC) $(RUNTIME_FLAGS) $(MACHDEP) $(LDFLAGS) -Wl,--gc-sections $(OBJECTS) $(LIBPSL1GHT_LIB) $(PS3_LIBS) -o $@

clean:
	$(RM) -r build

-include $(OBJECTS:.o=.d)
