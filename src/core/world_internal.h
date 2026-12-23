// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_WORLD_INTERNAL_H
#define PI_WORLD_INTERNAL_H

// shared between the world_*.c modules; not part of the public world api
#include "world.h"
#include "mem.h"

// ---- layout ----
#define WT_CELL   1.75f                 // terrain grid spacing
#define WT_N      96                    // cells per side
#define WT_X0     (-84.0f)              // grid covers [WT_X0, WT_X0 + WT_N * WT_CELL]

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
float world_debug_update_ms(void);      // average world_update cost, for the showcase log
extern float g_wt;                      // world animation clock (s)
// how far a repeating texture has scrolled; kept under one repeat, large coordinates lose their texels
static inline float wr_scroll(float speed) { return fmodf(g_wt * speed, 1.0f); }

// ---- init slicing ----
float wr_ms_since(u64 t);               // milliseconds since a gettime() stamp
// calls fn(i) for i = *next .. n-1 until about 2 ms pass; true (and *next reset) once all ran
bool  wr_rows(int* next, int n, void (*fn)(int));
bool  wt_build_step(void);              // each returns true once its builder is finished
bool  ws_build_step(void);
bool  wk_build_step(void);
bool  wp_build_step(void);
bool  wsm_bake_step(void);
bool  wp_bake_step(void);
bool  wt_bake_step(void);
void  wsm_bake_reset(void);             // drop a bake in progress (a newer time change replaces it)
void  wt_bake_reset(void);
void  wp_bake_reset(void);
extern float g_slice_ms;                // how long one *_step slice may run before yielding

// ---- render helpers (world_render.c) ----
void  wr_begin_view(void);              // caches camera basis + frustum for culling
// split-screen detail: 0 full, 1 two views, 2 three or four views (world_detail() from main)
int   wr_detail(void);
float wr_lod(void);                     // distance multiplier for every lod switch: 1, 0.6, 0.4
bool  wr_visible(V3 c, float r);        // sphere vs frustum (conservative horizontally)
float wr_dist(V3 p);                    // distance from the camera eye
// boxes hold wide, flat pieces of island far tighter than spheres do
typedef struct { V3 lo, hi; } WBox;
#define WBOX_EMPTY ((WBox){{1e9f, 1e9f, 1e9f}, {-1e9f, -1e9f, -1e9f}})
void  wr_box_add(WBox* b, const Mesh* m, float pad);   // grows b to hold m; NULL and empty meshes are skipped
bool  wr_box_visible(const WBox* b);
float wr_box_dist(const WBox* b);       // from the eye to the nearest point of the box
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
void  wr_additive_begin(void);          // additive blend, no depth write, black fog
void  wr_additive_end(void);
void  wr_gull_light(bool on);           // around gull draws: at night their shaded side catches the light of the sky and the town
void  wr_fog_restore(void);             // re-applies the world fog for the current camera
#define GLOW_SEG 16
#define GLOW_PTS (1 + 2 * GLOW_SEG)
void  wr_ground_glow(const V3* pt, float r, GXColor c);   // additive pool over the ground: the middle, then two rings of points
void  wr_ground_tex(V3 p, float r, GXColor c, const Texture* t);
void  wr_tex_mip_i8(Texture* t, int w, int h, const u8* inten, int levels);
// each level keeps this much of the last one's contrast around mid grey
void  wr_tex_mip_i8_fade(Texture* t, int w, int h, const u8* inten, int levels, float keep);
void  wr_tex_mip_ia8(Texture* t, int w, int h, const u8* rgba, int levels);

// ---- terrain (world_terrain.c) ----
float wt_shape(float x, float z);       // analytic height before grid sampling
float wt_height(float x, float z);      // exact rendered terrain (grid triangles)
float wt_grid(int i, int j);            // grid vertex height (clamped indices)
float wt_land(float x, float z);        // signed distance to coast (+ inside)
void  wt_draw(void);
static inline int floor_i(float x) { int i = (int)x; return i - (x < i); }
u32   wt_hash(int x, int z);
float wt_noise(float x, float z);       // smooth value noise, ~[-1, 1]
float wt_path_dist(float x, float z);   // distance to the nearest trail or road centerline
float wt_trail_dist(float x, float z);
float wt_road_dist(float x, float z);
V3    wt_trail_dir(float x, float z);     // which way the nearest trail runs (unit, level)
const float* wt_road_pts(int* n);       // x,z pairs; x > 1e8 separates polylines
#define WT_RIVER_N 5
typedef struct { float x, z; } WtP2;
extern const WtP2 g_river[WT_RIVER_N];
float wt_river_level(float t);          // water surface height along the river (t 0..1)
float wt_river_half(float t);
bool  wt_in_clearing(float x, float z, float margin);
const Texture* wt_boulder_tex(void);
GXColor wt_floor_color(float y);        // flat sand at this height as it looks through the water
int   wt_grid_ref(float x, float z);

V3    wt_grid_normal(int i, int j);
void  wt_material(float x, float z, float* sand, float* rock);
GXColor wt_ground_color(float x, float z);   // before light

// ---- island shadows (world_shadow.c) ----
enum { WC_ELLIPSOID, WC_CYLINDER, WC_BOX };
// ellipsoid: c, r (horizontal), ry. cylinder: c.xz, r, y0..y1. box: c.xz, hx, hz, yaw, y0..y1.
// op is how much sun it blocks; site is the owner, whose own shading ignores it
typedef struct { V3 c; float r, ry, y0, y1, hx, hz, yaw, op; u8 kind; u16 site; } WCaster;
void  wsm_init(void);
int   wsm_site(float x, float z, float base, float h);    // a prop or building to shade; 0xffff when full
void  wsm_casters(const WCaster* c, int n);
bool  wsm_terrain_step(void);           // slice of the per-time terrain visibility bake; true when done
float wsm_ground(float x, float z);     // 0 shadow .. 1 sun, on the ground
float wsm_sun(float x, float z);        // the same for things standing there
float wsm_site_shade(int site, float y);
float wsm_face(float x, float z);       // 0 ground turned from the sun .. 1 facing it
float wsm_site_face(int site);
void  wsm_bind(u8 texmap, u8 texcoord, u32 texmtx);
GXColor wsm_tint(void);                 // tev konst for full shadow
float wsm_strength(void);               // how far a cast shadow pulls lit toward the shadow tint
void  wsm_shade_rgb(float sh, float* out);   // per-channel multiplier for sun visibility sh
// light on props and ground detail: k 0 away from the sun .. 1 facing it, sh the sun that gets through, face the ground's own k
typedef struct { V3 to_sun; float lit[3], away[3], shade[3]; } WLight;
WLight wsm_light(void);
static inline void wsm_lit_k(const WLight* w, float k, float sky, float sh, float face, float* out) {
    for (int c = 0; c < 3; c++) {
        float sun = lerpf(w->away[c], w->lit[c], k) * (0.96f + 0.06f * k);
        // out of the sun every face sees the same sky, in the tone the shaded ground has there
        out[c] = lerpf(minf(lerpf(w->away[c], w->shade[c], face) * sky, sun), sun, sh);
    }
}
static inline void wsm_lit(const WLight* w, V3 n, float sh, float face, float* out) {
    wsm_lit_k(w, smoothstep(-0.3f, 0.6f, v3_dot(n, w->to_sun)), 0.84f + 0.16f * n.y, sh, face, out);
}

// ---- solid things (world_solid.c), added by the builders of the full-detail meshes ----
void  wo_house(V3 eaves, float w, float d, float yaw, float roof);   // from the ground up to the eaves, then a hip roof this high
void  wo_tube(V3 a, V3 b, float ra, float rb, float wide);           // round from a to b, wide times as thick along world x
void  wo_index(void);                   // once everything is in

// ---- sea (world_sea.c) ----
void  ws_update(void);
void  ws_draw(float level);
void  ws_bake(void);
float ws_wave(float x, float z);        // height of the drawn surface over sea level

// ---- sky (world_sky.c) ----
void  wk_bake(void);
void  wk_update(void);
void  wk_draw(void);
GXColor wk_sky_color(V3 d);             // the dome's colour in a direction

// ---- props (world_props.c) ----
void  wp_update(void);
void  wp_draw(void);
void  wp_draw_night(void);              // additive glows; called after the sea
void  wp_draw_wake(void);               // boat wake overlay; called after the sea
void  wp_add_lamp(V3 p);  // night glow + light pool
void  wp_add_lamp_small(V3 p);
void  wp_add_glass(V3 c, V3 size, float yaw);   // window glass, lit at night
void  wp_add_core(V3 c, V3 size, float yaw);    // lantern glass
int   wp_props_in_circle(float x, float z, float r);
int   wp_props_near(float x, float z, float r, V3* out, int max);   // where those stand
int   wp_casters(WCaster* out, int max);
void  wp_solids(void);                  // the big rocks among the props
V3    wp_wake_boat(void);                 // where the circling runabout is now

// ---- the beach set of the title and menu views (world_beach.c) ----
void  wx_build(void);
void  wx_draw(void);

// ---- builder helpers (world_props.c, world_build.c) ----
void  wb_frustum(Mtx xf, float r0, float r1, int seg, GXColor c0, GXColor c1, bool cap);
void  wb_flat_tri(V3 a, V3 b, V3 c, GXColor col);
void  wb_flat_quad(V3 a, V3 b, V3 c, V3 d, GXColor col);
GXColor wb_vary(GXColor c, u32 h, float amount);
void  wb_box(V3 c, V3 size, float yaw, GXColor col);
void  wb_box_xf(Mtx parent, V3 c, V3 size, float yaw, GXColor col);
void  wb_beam(V3 a, V3 b, float w, float d, GXColor col);
void  wb_pole(V3 a, V3 b, float r0, float r1, int seg, GXColor c0, GXColor c1, bool cap);

// ---- landmarks (world_build.c), appended to the current builder ----
void  wb_top_quad(float x0, float z0, float x1, float z1, float y, GXColor c);
extern int g_wb_lod;                    // 1 far stand-in, 2 very far silhouette
int   wb_town_count(void);
void  wb_build_town_one(int i);
void  wb_build_roofs(void);             // textured tile roofs recorded by the near town build
int   wb_town_casters(WCaster* o, int max, const u16* site);
void  wb_build_lighthouse(V3* lamp_pos);
void  wb_build_pier(void);
void  wb_build_bridge(void);
bool  wb_bridge_span(V3* e0, V3* e1, float* rise);
V3    wb_bridge_at(V3 e0, V3 e1, float rise, float s);
void  wb_build_hotel(void);
void  wb_build_court(void);
void  wb_build_roads(void);
void  wb_build_marina(void);
void  wb_build_motorboat(void);
void  wb_build_sailboat(void);
void  wb_build_rowboat(void);

#endif
