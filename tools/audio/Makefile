# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
# audio test dol: the shipping audio sources + tools/audio/wii_test.c. runs inside the
# devkitpro/devkitppc image; use tools/audio/build_wii.sh from the host.
ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC not set. build through tools/audio/build_wii.sh)
endif

include $(DEVKITPPC)/wii_rules

OUT      := build/audio/wii
OBJ      := $(OUT)/obj
TARGET   := audiotest
# mem.c is the game's checked allocator (pi_alloc) with exact heap accounting
CFILES   := $(wildcard src/core/audio*.c) src/core/mem.c tools/audio/wii_test.c
OFILES   := $(patsubst %.c,$(OBJ)/%.o,$(CFILES))

# same flags as the game build so the measured cost is the shipped cost
CFLAGS   := -O2 -g -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
            -ffast-math -fno-strict-aliasing $(MACHDEP) -I$(LIBOGC_INC) -Isrc -Isrc/core
LD       := $(CC)
LDFLAGS  := -g $(MACHDEP) -Wl,-Map,$(OUT)/$(TARGET).map -Wl,--wrap=_malloc_r,--wrap=_memalign_r,--wrap=_free_r,--wrap=_realloc_r
LIBPATHS := -L$(LIBOGC_LIB)
LIBS     := -lfat -lasnd -logc -lm

.PHONY: all clean
all: $(OUT)/$(TARGET).dol

$(OUT)/$(TARGET).dol: $(OUT)/$(TARGET).elf
$(OUT)/$(TARGET).elf: $(OFILES)

$(OBJ)/%.o: %.c
	@mkdir -p $(dir $@)
	@echo $<
	@$(CC) -MMD -MP $(CFLAGS) -c $< -o $@

clean:
	rm -rf $(OUT)

-include $(OFILES:.o=.d)
