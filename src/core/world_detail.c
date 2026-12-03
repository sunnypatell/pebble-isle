// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "world.h"

static int s_detail;

void world_set_detail(int level) { s_detail = clampi(level, 0, 2); }
int  world_detail(void) { return s_detail; }

// placeholders for the ground-detail and island-life modules: weak, so the real files replace them
__attribute__((weak)) void world_clutter_init(void) {}
// modules without a sliced loader yet do all their work in the first slice
__attribute__((weak)) bool world_init_step(void) { world_init(); return true; }
__attribute__((weak)) bool world_clutter_init_step(void) { world_clutter_init(); return true; }
__attribute__((weak)) void world_draw_clutter(void) {}
__attribute__((weak)) void world_life_init(void) {}
__attribute__((weak)) void world_life_update(void) {}
__attribute__((weak)) void world_draw_life(void) {}
__attribute__((weak)) void world_life_focus(V3 center, float radius) { (void)center; (void)radius; }
__attribute__((weak)) void world_life_react(int kind) { (void)kind; }
