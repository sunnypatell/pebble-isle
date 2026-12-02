// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_WORLD_H
#define PI_WORLD_H

#include "gfx.h"

// pebble isle: the shared environment. every game plays somewhere on or around
// the island, so sky, sea, lighting and props come from here for a cohesive look.

typedef enum { TIME_MORNING, TIME_DAY, TIME_GOLDEN, TIME_SUNSET, TIME_NIGHT, TIME_COUNT } TimeOfDay;

void world_init(void);
void world_update(void);                     // advances water/cloud/foliage animation (called by the app loop)

// sets sun, ambient, toon ramp, fog and clear color for a time of day
void world_set_time(TimeOfDay t);
TimeOfDay world_time(void);
GXColor world_sky_top(void);
GXColor world_sky_horizon(void);

// draw order for a typical frame: gfx_camera -> world_draw_sky -> opaque stuff
// (world_draw_island / your arena / characters) -> world_draw_sea -> particles -> 2d
void world_draw_sky(void);                   // sky dome, sun/moon, clouds; uses the current camera
void world_draw_sea(float level);            // ocean to the horizon with waves and shore foam
void world_draw_island(void);                // the hub island: terrain, palms, huts, pier, lighthouse
float world_island_height(float x, float z); // terrain height (sea level = 0), for placing things

// landmarks games can use (world coordinates, y = ground/deck/water height there).
// each spot guarantees a flat area kept clear of props, so a minigame can build its
// arena there and still have the island around it as scenery:
//   SPOT_BEACH      sand, flat radius 12          SPOT_PLAZA   paved, flat radius 14
//   SPOT_PIER_END   wooden deck at least 12 x 10  SPOT_LIGHTHOUSE  base of the lighthouse
//   SPOT_HILLTOP    grass, flat radius 6          SPOT_BAY     open sea (y = 0), clear radius 24
// the island spans roughly 150 x 150 units; an average peb is 1 unit tall.
V3 world_spot(int which);
enum { SPOT_BEACH, SPOT_PLAZA, SPOT_PIER_END, SPOT_LIGHTHOUSE, SPOT_HILLTOP, SPOT_BAY, SPOT_COUNT };

// standalone props, unit-ish size, standing on the origin of xf
void world_draw_palm(Mtx xf, float sway);
void world_draw_rock(Mtx xf, int variant);
void world_draw_bush(Mtx xf, int variant);
void world_draw_cloud(Mtx xf);
void world_draw_flower(Mtx xf, GXColor petals);
void world_draw_crate(Mtx xf);
void world_draw_buoy(Mtx xf, float bob);

// simple camera helper: smoothly orbiting showcase camera around a target
void world_orbit_camera(Camera* c, V3 target, float dist, float height, float angle);

#endif
