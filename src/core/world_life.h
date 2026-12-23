// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_WORLD_LIFE_H
#define PI_WORLD_LIFE_H

#include "world.h"
#include "pebs.h"

// island life's contract (init, update, draw, focus, react) is in world.h; these are for logs and
// budget checks. it runs on its own rng and never reads or writes gameplay state

// like world_life_focus but with no onlookers: for a game whose own crowd must not be confused with
// passers-by. radius <= 0 clears it
void world_life_clear(V3 center, float radius);

// whoever plays does not stand among the onlookers too. it holds until the next call
void world_life_players(const Peb* p, int n);

// people out and about right now
int  world_life_population(void);

#endif
