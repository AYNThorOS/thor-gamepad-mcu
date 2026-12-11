# SPDX-License-Identifier: BSD-3-Clause
#
# Thor gamepad MCU firmware (GD32E230, Cortex-M23).
#
#   make            firmware: $(BUILD)/thor-gamepad-mcu.bin (+ .elf, .map)
#   make test       host unit tests (gcc)
#   make clean
#
# The image is reproducible: no timestamps or paths end up in the binary;
# the version text is set here and must be bumped for every release (the
# Linux driver reflashes whenever it differs from the running firmware).

FW_MAJOR	:= 90
FW_MINOR	:= 1
FW_PATCH	:= 3
FW_DATE		:= 2026-12-11 00:00:00
FW_VERSION_TEXT	:= $(FW_MAJOR).$(shell printf %03u $(FW_MINOR)).$(shell printf %02u $(FW_PATCH)) $(FW_DATE)

# Toolchain: the AOSP clang of a ThorOS tree (TOP=<tree>), or the LLVM tools
# in LLVM=<dir>, or on PATH. Released images are built with the tree's clang;
# another clang version gives a working but different image.
TOP		?=
ifneq ($(TOP),)
LLVM		?= $(TOP)/prebuilts/clang/host/linux-x86/clang-r584948b/bin
endif
LLVMBIN		:= $(if $(LLVM),$(LLVM)/)
CC		:= $(LLVMBIN)clang
LD		:= $(LLVMBIN)ld.lld
OBJCOPY		:= $(LLVMBIN)llvm-objcopy
NM		:= $(LLVMBIN)llvm-nm
SIZE		:= $(LLVMBIN)llvm-size
PYTHON		?= python3
HOSTCC		?= gcc
# Needs no runtime library; SANITIZE="-fsanitize=address,undefined" where
# libasan is installed.
SANITIZE	?= -fsanitize=undefined -fsanitize-trap=undefined

BUILD		?= build
NAME		:= thor-gamepad-mcu

SRCS := startup.c main.c system.c link.c cmd.c proto.c config.c input.c \
	keys.c analog.c sensors.c swi2c.c stickmath.c libc.c
OBJS := $(addprefix $(BUILD)/,$(SRCS:.c=.o))

TARGET_FLAGS := --target=thumbv8m.base-none-eabi -mcpu=cortex-m23 -mthumb \
		-mfloat-abi=soft
CFLAGS := $(TARGET_FLAGS) -std=c11 -Os -g -ffreestanding -fno-builtin \
	  -fno-common -ffunction-sections -fdata-sections -fno-pic \
	  -Wall -Wextra -Werror -Wshadow -Wstrict-prototypes \
	  -Wmissing-prototypes -Wno-unused-parameter \
	  -ffile-prefix-map=$(CURDIR)=. \
	  -Iinclude -Iinclude/libc -Isrc \
	  -DFW_MAJOR=$(FW_MAJOR) -DFW_MINOR=$(FW_MINOR) -DFW_PATCH=$(FW_PATCH) \
	  -DFW_VERSION_TEXT='"$(FW_VERSION_TEXT)"'
LDFLAGS := --gc-sections --no-undefined -T gd32e230_app.ld \
	   -Map=$(BUILD)/$(NAME).map --build-id=none

all: $(BUILD)/$(NAME).bin

$(BUILD)/%.o: src/%.c $(wildcard src/*.h include/*.h) Makefile
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/$(NAME).elf: $(OBJS) gd32e230_app.ld
	$(LD) $(LDFLAGS) $(OBJS) -o $@

$(BUILD)/$(NAME).bin: $(BUILD)/$(NAME).elf tools/fwimage.py
	$(OBJCOPY) -O binary $< $(BUILD)/$(NAME).raw
	$(PYTHON) tools/fwimage.py --in $(BUILD)/$(NAME).raw --out $@ \
		--image-size $$($(NM) $< | awk '/ __image_size$$/ { print $$1 }') \
		--version "$(FW_VERSION_TEXT)"
	$(SIZE) -A $< | grep -E '^(\.isr_vector|\.fw_desc|\.text|\.data|\.bss|\.stack) '

# Host unit tests: the hardware-independent modules, plus swi2c against a
# simulated bus.
TEST_SRCS := test/test_main.c test/test_proto.c test/test_stickmath.c \
	     test/test_config.c test/test_swi2c.c test/test_input.c \
	     src/proto.c src/stickmath.c src/config.c src/swi2c.c src/input.c
TEST_FLAGS := -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter \
	      -DHOST_TEST -Iinclude -Isrc $(SANITIZE)

test: $(BUILD)/host-tests
	$(BUILD)/host-tests

$(BUILD)/host-tests: $(TEST_SRCS) $(wildcard src/*.h include/*.h test/*.h)
	@mkdir -p $(BUILD)
	$(HOSTCC) $(TEST_FLAGS) $(TEST_SRCS) -lm -o $@

# Only the files this Makefile creates.
clean:
	rm -f $(OBJS) $(BUILD)/$(NAME).elf $(BUILD)/$(NAME).map \
	      $(BUILD)/$(NAME).raw $(BUILD)/$(NAME).bin $(BUILD)/host-tests

.PHONY: all test clean
.DELETE_ON_ERROR:
