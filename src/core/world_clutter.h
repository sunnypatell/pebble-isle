// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_WORLD_CLUTTER_H
#define PI_WORLD_CLUTTER_H

#include "world.h"

// ground detail: pebbles, stone families, shells, driftwood, the wrack line, coconuts and fronds,
// grass, wildflowers, ferns and reeds. placed once from terrain density fields, baked into static
// per-cell display lists, relit when the time of day changes.
// building and drawing it are in world.h
bool world_clutter_relight_step(void);   // the last slice of a time change; true once every cell shows it

// what the last world_draw_clutter call submitted (budgets, lab logs)
void world_clutter_stats(u32* tris, u32* draws);

#endif
