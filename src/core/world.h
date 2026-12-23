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
void world_draw_sky(void);                   // sky dome, sun/moon, clouds; filled in once the ground is drawn
void world_sky_flush(void);                  // fills it in now, for scenes that draw no island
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
void world_draw_flower(Mtx xf, GXColor petals);
void world_draw_crate(Mtx xf);
void world_draw_buoy(Mtx xf, float bob);

// simple camera helper: smoothly orbiting showcase camera around a target
void world_orbit_camera(Camera* c, V3 target, float dist, float height, float angle);

// ---- extras ----
// guaranteed clear radius around world_spot (pier end: the deck is 14 along x by 12 along z,
// centered on the spot, so a radius of 5 is always on planks)
float world_spot_radius(int which);
// natural facing of a clearing as an mtx_trs yaw (local +z points this way): beach toward the
// surf, plaza toward the beach, pier end out along the pier (+x), hilltop over the west cliffs
float world_spot_yaw(int which);

// split-screen cost control: 0 = full detail (one view), 1 = two views, 2 = three or four views.
// sticky until changed; world_draw_island, the sea and the sky scale their lod distances, foliage
// and foam to it so every view of a split screen fits the frame budget. set it back to 0 on exit
void world_set_detail(int level);
int  world_detail(void);

// ---- ground detail and island life (each lives in its own file; no-ops until it lands) ----
// small things on the ground: stones, shells, driftwood, grass, flowers. drawn by world_draw_island
void world_clutter_init(void);
bool world_clutter_init_step(void);          // slices of a few ms; true when finished
void world_draw_clutter(void);
// people, boats and animals going about their day. drawn by world_draw_island
void world_life_init(void);
void world_life_update(void);                    // every frame, by the app loop
void world_draw_life(void);
void world_life_settle(void);                    // a new scene: size the crowd to what it costs
// a game is being played here: keep the circle clear and let onlookers gather at its edge.
// radius <= 0 clears the focus (do that in the game's shutdown)
void world_life_focus(V3 center, float radius);
enum { LIFE_CHEER, LIFE_GASP, LIFE_APPLAUSE };
void world_life_react(int kind);                 // the onlookers react together

// layout notes: a 46-unit mountain with a waterfall gorge holds the middle; the bay is a
// lagoon between two headlands (lighthouse on the north-east one, the pier off the south-east
// one); the town, hotel and marina sit on the west lowlands; the hilltop is a lookout above
// the west sea cliffs. world_island_height includes the plaza paving, lighthouse terrace and
// pier decks, so characters stand on whatever is drawn there.
// props are built at natural scale next to a 1-unit peb: palm ~6.5 tall, rock ~1.1 wide,
// bush ~1.2, flower ~0.45, crate 0.8, buoy ~1.3 above the waterline, cloud ~5 wide.

// ---- ground queries (scatter, footsteps, shading) ----
// what the ground is made of at (x, z): a Surface from audio.h (SURF_SAND, SURF_WOOD,
// SURF_STONE, SURF_GRASS, SURF_WATER). decks and paving win over the terrain under them
int   world_surface(float x, float z);
// baked sun visibility on the ground at (x, z) for the current time of day: 0 in full shadow,
// 1 in full sun (hills, buildings, trees and props all cast into it)
float world_shade(float x, float z);

// ---- solid things ----
// how far p is from the nearest building or big rock (negative inside), and the way out of it in n (may be
// NULL). looks no further than WORLD_SOLID_REACH and returns that when nothing is nearer. the ground and the
// decks belong to world_island_height; trees, posts and small props are no obstacle
#define WORLD_SOLID_REACH 4.0f
float world_solid_dist(V3 p, V3* n);

// sliced world_init for loading screens: does at most a few ms of work per call and returns
// true once the island is ready. world_init is a loop over it
bool  world_init_step(void);

// world_set_time applies the palette at once and rebakes light and shadows over the next frames
// of world_update (a few ms each). settle finishes the job in one go, which a scene switch does
// anyway while the picture is black; a scene that reads world_shade as it loads needs it now
void  world_time_settle(void);
void  world_set_time_now(TimeOfDay t);
bool  world_time_settled(void);
// put the world's fog back after drawing something with its own fog settings
void  world_fog_restore(void);

#endif
