# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
# runs inside the devkitpro/devkitppc image; use tools/build.sh from the host
ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC not set. build through tools/build.sh)
endif

include $(DEVKITPPC)/wii_rules

TARGET  ?= pebble-isle
OUT     ?= build
OBJ     ?= $(OUT)/obj
# GAME=<id> builds a dev binary containing only src/games/<id>
GAME    ?=

GAMEDIRS := $(if $(GAME),src/games/$(GAME),$(sort $(dir $(wildcard src/games/*/*.c))))
SRCDIRS  := src src/core src/screens src/gen $(GAMEDIRS)
CFILES   := $(foreach d,$(SRCDIRS),$(wildcard $(d)/*.c))
OFILES   := $(patsubst %.c,$(OBJ)/%.o,$(CFILES))

GAMEDEF  := $(if $(GAME),-DONLY_GAME=game_$(GAME),)
# short commit hash baked into the about screen; tools/build.sh and ci pass it in
PI_GIT   ?= dev

CFLAGS   := -O2 -g -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
            -ffast-math -fno-strict-aliasing $(MACHDEP) -I$(LIBOGC_INC) -Isrc $(GAMEDEF) -DPI_GIT='"$(PI_GIT)"' $(EXTRA_CFLAGS)
LD       := $(CC)
LDFLAGS  := -g $(MACHDEP) -Wl,-Map,$(OUT)/$(TARGET).map
LIBPATHS := -L$(LIBOGC_LIB)
LIBS     := -lfat -lwiiuse -lbte -lasnd -logc -lm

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
