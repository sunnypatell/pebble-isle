// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_WORLD_INTERNAL_H
#define PI_WORLD_INTERNAL_H

// shared between the world_*.c modules; not part of the public world api
#include "world.h"

// ---- layout ----
#define WT_CELL   1.75f                 // terrain grid spacing
#define WT_N      96                    // cells per side
#define WT_X0     (-84.0f)              // grid covers [WT_X0, WT_X0 + WT_N * WT_CELL]

#define PLAZA_R   14.0f
#define PLAZA_PAVE_R 15.2f              // paving disc incl. curb
#define LH_TERRACE_R 6.5f
#define LH_TOWER_R 2.0f
#define PIER_Y    1.45f                 // deck top
#define PIER_W    2.6f                  // walkway width
#define PIER_END_X 14.0f                // end deck size along the pier
#define PIER_END_Z 12.0f                // end deck size across the pier

extern const V3 g_spot[SPOT_COUNT];
extern const float g_spot_r[SPOT_COUNT];
extern const V3 g_pier_start;           // landward end of the walkway (deck height)
extern const float g_pier_yaw;          // walkway direction (mtx_trs yaw: local +x -> world)

// ---- time of day palette ----
typedef struct {
    V3 sun_dir;                         // direction light travels
    GXColor sun_col, amb;               // gfx_sun (toon reads the red channel)
    GXColor ramp_shadow, ramp_lit;
    float ramp_soft;
    GXColor sky_top, sky_mid, sky_horizon, sky_glow;   // glow = horizon toward the sun
    GXColor fog;
    float fog_start, fog_end;
    GXColor terr_lit, terr_shadow;      // terrain bake multipliers (255 = 1.0)
    GXColor sea_shallow, sea_deep, sea_spec, sea_foam;
    GXColor cloud_lit, cloud_shadow;
    GXColor sun_disc, sun_halo;
    float sun_size, halo_size;
    float stars, moon, lamps;           // 0..1 visibility
    float shadow_k;                     // how dark baked cast shadows get (0..1)
    GXColor lamp_col;
    GXColor window_col;
} WorldPalette;

extern WorldPalette g_wp;
const WorldPalette* world_palette(int t);
void  world_time_set_raw(int t);        // switch the palette index only (bake helpers)
float world_debug_update_ms(void);      // average world_update cost, for the showcase log
extern float g_wt;                      // world animation clock (s)

// ---- render helpers (world_render.c) ----
void  wr_begin_view(void);              // caches camera basis + frustum for culling
bool  wr_visible(V3 c, float r);        // sphere vs frustum (conservative horizontally)
float wr_dist(V3 p);                    // distance from the camera eye
V3    wr_eye(void);
void  wr_load_model(Mtx model);
void  wr_bind(const Mesh* m, const f32* pos, const u8* clr);
// world draws that bypass gfx_draw* report their triangles here (gfx can't see them)
void  wr_count_tris(u32 n);
u32   wr_tris_last(void);
u32   wr_draws_last(void);
// per-category triangle stats for the showcase log (cleared with wr_stats_reset)
enum { WS_TERRAIN, WS_SEA, WS_FOAM, WS_SKY, WS_CLOUDS, WS_GULLS, WS_PROPS, WS_PROPS_FAR, WS_SMALL, WS_LANDMARKS,
       WS_CROWNS, WS_EMISSIVE, WS_MISC, WS_COUNT };
void  wr_stat(int cat, const Mesh* m);
void  wr_stats_reset(void);
const u32* wr_stats(void);
// unlit vertex-color draw with alternate color/position arrays (dynamic meshes)
void  wr_draw_unlit_arrays(const Mesh* m, Mtx model, const f32* pos, const u8* clr, GXColor tint);
void  wr_additive_begin(void);          // additive blend, no depth write, black fog
void  wr_additive_end(void);
void  wr_fog_restore(void);             // re-applies the world fog for the current camera
void  wr_fog_apply(GXColor c, float start, float end);
void  wr_ground_glow(V3 p, float r, GXColor c);   // flat additive pool on the ground
void  wr_ground_tex(V3 p, float r, GXColor c, const Texture* t);
void  wr_tex_mip_i8(Texture* t, int w, int h, const u8* inten, int levels);
void  wr_tex_mip_ia8(Texture* t, int w, int h, const u8* rgba, int levels);

// ---- terrain (world_terrain.c) ----
float wt_shape(float x, float z);       // analytic height before grid sampling
float wt_height(float x, float z);      // exact rendered terrain (grid triangles)
float wt_grid(int i, int j);            // grid vertex height (clamped indices)
float wt_land(float x, float z);        // signed distance to coast (+ inside)
void  wt_build(void);
void  wt_bake(void);                    // relights terrain colors for g_wp
void  wt_draw(void);
// rows of x, y, z, r, y0, y1, kind (0 sphere, 1 vertical cylinder); bakes every time of day
void  wt_bake_shadows(const float* occ, int n, int stride);
u32   wt_hash(int x, int z);
float wt_noise(float x, float z);       // smooth value noise, ~[-1, 1]
float wt_path_dist(float x, float z);   // distance to the nearest trail or road centerline
float wt_trail_dist(float x, float z);
float wt_road_dist(float x, float z);
const float* wt_road_pts(int* n);       // x,z pairs; x > 1e8 separates polylines
#define WT_RIVER_N 5
typedef struct { float x, z; } WtP2;
extern const WtP2 g_river[WT_RIVER_N];
float wt_river_level(float t);          // water surface height along the river (t 0..1)
float wt_river_half(float t);
bool  wt_in_clearing(float x, float z, float margin);
const Texture* wt_detail_tex(void);
// baked sun visibility (0 shadowed .. 1 lit) for the current time at a terrain grid vertex
float wt_shadow_ref(int ref);
int   wt_grid_ref(float x, float z);

// ---- sea (world_sea.c) ----
void  ws_build(void);
void  ws_update(void);
void  ws_draw(float level);
void  ws_bake(void);
float ws_wave(float x, float z);        // displacement at sea level 0 (no level)

// ---- sky (world_sky.c) ----
void  wk_build(void);
void  wk_bake(void);
void  wk_update(void);
void  wk_draw(void);
void  wk_cloud_draw(Mtx xf, int variant);

// ---- props (world_props.c) ----
void  wp_build(void);
void  wp_bake(void);
void  wp_update(void);
void  wp_draw(void);
void  wp_draw_night(void);              // additive glows; called after the sea
void  wp_draw_wake(void);               // boat wake overlay; called after the sea
void  wp_add_lamp(V3 p, float ground);  // night glow + light pool
void  wp_add_lamp_small(V3 p, float ground);
void  wp_add_glass(V3 c, V3 size, float yaw);   // window glass, lit at night
void  wp_add_core(V3 c, V3 size, float yaw);    // lantern glass
int   wp_props_in_circle(float x, float z, float r);
int   wp_occluders(float* out, int max);  // 7 floats per row, see wt_bake_shadows
V3    wp_wake_boat(void);                 // where the circling runabout is now

// ---- builder helpers (world_props.c, world_build.c) ----
void  wb_frustum(Mtx xf, float r0, float r1, int seg, GXColor c0, GXColor c1, bool cap);
void  wb_rock(Mtx xf, int variant, u32 seed, GXColor base);
void  wb_flat_tri(V3 a, V3 b, V3 c, GXColor col);
void  wb_flat_quad(V3 a, V3 b, V3 c, V3 d, GXColor col);
GXColor wb_vary(GXColor c, u32 h, float amount);
void  wb_box(V3 c, V3 size, float yaw, GXColor col);
void  wb_box_xf(Mtx parent, V3 c, V3 size, float yaw, GXColor col);
void  wb_beam(V3 a, V3 b, float w, float d, GXColor col);
void  wb_pole(V3 a, V3 b, float r0, float r1, int seg, GXColor c0, GXColor c1, bool cap);

// ---- landmarks (world_build.c), appended to the current builder ----
extern bool g_wb_lod;                   // build the cheap far stand-in instead
void  wb_build_town(void);
int   wb_town_count(void);
void  wb_build_town_one(int i);
void  wb_build_roofs(void);             // textured tile roofs recorded by the near town build
int   wb_town_occluders(float* out, int max);
void  wb_build_lighthouse(V3* lamp_pos);
void  wb_build_pier(void);
void  wb_build_bridge(void);
void  wb_build_hotel(void);
void  wb_build_court(void);
void  wb_build_roads(void);
void  wb_build_marina(void);
void  wb_build_motorboat(void);
void  wb_build_sailboat(void);
void  wb_build_rowboat(void);

#endif
