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

GAMEIDS  := $(if $(GAME),$(GAME),$(notdir $(patsubst %/,%,$(sort $(dir $(wildcard src/games/*/*.c))))))
COREDIRS := src src/core src/screens src/gen
CORE_O   := $(patsubst %.c,$(OBJ)/%.o,$(foreach d,$(COREDIRS),$(wildcard $(d)/*.c)))
GAME_O   := $(patsubst %.c,$(OBJ)/%.o,$(foreach g,$(GAMEIDS),$(wildcard src/games/$(g)/*.c)))
# each game is linked into one object that exports only game_<id>, so two games can use the same
# internal names (ai_init, art_free, g) without ever clashing at link time
GAME_PACKS := $(foreach g,$(GAMEIDS),$(OBJ)/games/$(g).pack.o)
OFILES   := $(CORE_O) $(GAME_PACKS)

GAMEDEF  := $(if $(GAME),-DONLY_GAME=game_$(GAME),)
# short commit hash baked into the about screen; tools/build.sh and ci pass it in
PI_GIT   ?= dev

CFLAGS   := -O2 -g -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
            -ffast-math -fno-strict-aliasing -fno-asynchronous-unwind-tables $(MACHDEP) -I$(LIBOGC_INC) -Isrc $(GAMEDEF) -DPI_GIT='"$(PI_GIT)"' $(EXTRA_CFLAGS)
# ci builds with WERROR=1 so a warning can never land on main
ifeq ($(WERROR),1)
CFLAGS   += -Werror
endif
LD       := $(CC)
# the allocator entry points are wrapped for exact heap accounting (src/core/mem.c)
LDFLAGS  := -g $(MACHDEP) -Wl,-Map,$(OUT)/$(TARGET).map -Wl,--wrap=_malloc_r,--wrap=_memalign_r,--wrap=_free_r,--wrap=_realloc_r
LIBPATHS := -L$(LIBOGC_LIB)
LIBS     := -lfat -lwiiuse -lbte -lasnd -logc -lm

# every header must compile on its own: catches missing includes between modules
HEADERS  := $(wildcard src/core/*.h src/screens/*.h src/games/*/*.h)

.PHONY: all clean headers
all: $(OUT)/$(TARGET).dol

headers:
	@for h in $(HEADERS); do \
		echo "#include \"$${h#src/}\"" | $(CC) $(CFLAGS) -Werror -fsyntax-only -x c - || exit 1; \
	done
	@echo "$(words $(HEADERS)) headers compile on their own"

$(OUT)/$(TARGET).dol: $(OUT)/$(TARGET).elf
$(OUT)/$(TARGET).elf: $(OFILES)

# the about screen is rebuilt whenever the commit changes, so it never names an older one
STAMP := $(OUT)/commit
$(shell mkdir -p $(OUT); echo '$(PI_GIT)' | cmp -s - $(STAMP) || echo '$(PI_GIT)' > $(STAMP))
$(OBJ)/src/screens/about.o: $(STAMP)

$(OBJ)/%.o: %.c
	@mkdir -p $(dir $@)
	@echo $<
	@$(CC) -MMD -MP $(CFLAGS) -c $< -o $@

define GAME_PACK
$(OBJ)/games/$(1).pack.o: $$(patsubst %.c,$(OBJ)/%.o,$$(wildcard src/games/$(1)/*.c))
	@mkdir -p $$(dir $$@)
	@echo pack $(1)
	@$(PREFIX)ld -r -o $$@.all $$^
	@$(OBJCOPY) --keep-global-symbol=game_$(1) $$@.all $$@
endef
$(foreach g,$(GAMEIDS),$(eval $(call GAME_PACK,$(g))))

clean:
	rm -rf $(OUT)

-include $(CORE_O:.o=.d) $(GAME_O:.o=.d)
