// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_WORLD_LIFE_H
#define PI_WORLD_LIFE_H

#include "world.h"

// island life's contract (init, update, draw, focus, react) is in world.h; these are for logs and
// budget checks. it runs on its own rng and never reads or writes gameplay state

// like world_life_focus but with no onlookers: for a game whose own crowd must not be confused with
// passers-by. radius <= 0 clears it
void world_life_clear(V3 center, float radius);

// what the last world_draw_life call submitted, and the frame's cpu cost (update + every view) in ms
void world_life_stats(u32* tris, u32* draws, float* ms);
// bytes kept after init
u32  world_life_bytes(void);
// people out and about right now
int  world_life_population(void);

#endif
