// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// pebble isle: the shared world. terrain, sea, sky and props live in world_*.c;
// this file owns the time-of-day palettes and the public api.
#include "world_clutter.h"
#include "world_internal.h"
#include "audio.h"
#include "test.h"

#include <ogc/lwp_watchdog.h>

WorldPalette g_wp;
float g_wt;
static u32 s_steps;
static TimeOfDay s_time = TIME_DAY;
static bool s_ready;
static int s_detail;

#define C(r, g, b) {r, g, b, 255}
#define CA(r, g, b, a) {r, g, b, a}

static const WorldPalette PALETTES[TIME_COUNT] = {
    [TIME_MORNING] = {
        .sun_dir = {-0.84f, -0.36f, 0.16f}, .sun_col = C(255, 236, 216), .amb = C(42, 46, 62),
        .ramp_shadow = C(150, 156, 196), .ramp_lit = C(255, 240, 224), .ramp_soft = 0.36f,
        .sky_top = C(80, 132, 206), .sky_mid = C(156, 184, 224), .sky_horizon = C(236, 216, 206), .sky_glow = C(255, 206, 166),
        .fog = C(222, 212, 214), .fog_start = 110, .fog_end = 520,
        .terr_lit = C(255, 240, 224), .terr_shadow = C(150, 154, 196),
        .sea_shallow = CA(48, 192, 200, 70), .sea_deep = CA(22, 82, 156, 255), .sea_spec = C(255, 226, 192), .sea_foam = CA(250, 246, 240, 225),
        .cloud_lit = C(255, 244, 234), .cloud_shadow = C(170, 176, 204),
        .sun_disc = C(255, 246, 226), .sun_halo = CA(255, 200, 150, 110), .sun_size = 24, .halo_size = 160,
        .shadow_k = 0.6f, .stars = 0, .moon = 0, .lamps = 0, .lamp_col = C(255, 196, 120), .window_col = C(74, 90, 108),
    },
    [TIME_DAY] = {
        .sun_dir = {0.30f, -0.80f, -0.52f}, .sun_col = C(255, 250, 240), .amb = C(40, 44, 58),
        .ramp_shadow = C(150, 160, 194), .ramp_lit = C(255, 251, 242), .ramp_soft = 0.34f,
        .sky_top = C(46, 114, 208), .sky_mid = C(98, 160, 228), .sky_horizon = C(190, 218, 240), .sky_glow = C(228, 238, 248),
        .fog = C(186, 212, 236), .fog_start = 140, .fog_end = 560,
        .terr_lit = C(255, 252, 244), .terr_shadow = C(150, 160, 194),
        .sea_shallow = CA(36, 200, 208, 62), .sea_deep = CA(10, 76, 156, 255), .sea_spec = C(255, 252, 238), .sea_foam = CA(252, 252, 250, 235),
        .cloud_lit = C(255, 255, 255), .cloud_shadow = C(176, 190, 214),
        .sun_disc = C(255, 252, 240), .sun_halo = CA(255, 248, 226, 80), .sun_size = 20, .halo_size = 120,
        .shadow_k = 0.62f, .stars = 0, .moon = 0, .lamps = 0, .lamp_col = C(255, 200, 130), .window_col = C(66, 84, 104),
    },
    [TIME_GOLDEN] = {
        .sun_dir = {0.80f, -0.30f, -0.52f}, .sun_col = C(255, 220, 166), .amb = C(46, 40, 58),
        .ramp_shadow = C(140, 128, 172), .ramp_lit = C(255, 230, 190), .ramp_soft = 0.36f,
        .sky_top = C(70, 110, 186), .sky_mid = C(160, 160, 190), .sky_horizon = C(246, 200, 152), .sky_glow = C(255, 178, 100),
        .fog = C(228, 196, 166), .fog_start = 110, .fog_end = 520,
        .terr_lit = C(255, 218, 160), .terr_shadow = C(140, 138, 158),
        .sea_shallow = CA(52, 178, 186, 70), .sea_deep = CA(24, 70, 136, 255), .sea_spec = C(255, 212, 146), .sea_foam = CA(255, 240, 222, 225),
        .cloud_lit = C(255, 236, 206), .cloud_shadow = C(150, 148, 172),
        .sun_disc = C(255, 236, 196), .sun_halo = CA(255, 180, 100, 130), .sun_size = 28, .halo_size = 200,
        .shadow_k = 0.7f, .stars = 0, .moon = 0, .lamps = 0, .lamp_col = C(255, 190, 112), .window_col = C(150, 128, 104),
    },
    [TIME_SUNSET] = {
        .sun_dir = {0.92f, -0.09f, -0.38f}, .sun_col = C(255, 176, 128), .amb = C(42, 36, 62),
        .ramp_shadow = C(112, 96, 150), .ramp_lit = C(255, 196, 156), .ramp_soft = 0.36f,
        .sky_top = C(44, 54, 120), .sky_mid = C(138, 104, 146), .sky_horizon = C(240, 150, 112), .sky_glow = C(255, 140, 76),
        .fog = C(186, 128, 130), .fog_start = 100, .fog_end = 480,
        .terr_lit = C(255, 192, 150), .terr_shadow = C(118, 106, 138),
        .sea_shallow = CA(60, 130, 156, 80), .sea_deep = CA(26, 44, 98, 255), .sea_spec = C(255, 176, 108), .sea_foam = CA(255, 220, 206, 215),
        .cloud_lit = C(255, 192, 158), .cloud_shadow = C(112, 100, 140),
        .sun_disc = C(255, 214, 150), .sun_halo = CA(255, 140, 70, 160), .sun_size = 32, .halo_size = 240,
        .shadow_k = 0.55f, .stars = 0.12f, .moon = 0, .lamps = 0.7f, .lamp_col = C(255, 176, 96), .window_col = C(250, 184, 106),
    },
    [TIME_NIGHT] = {
        .sun_dir = {0.45f, -0.50f, 0.74f}, .sun_col = C(146, 164, 220), .amb = C(28, 34, 62),
        .ramp_shadow = C(48, 58, 104), .ramp_lit = C(140, 160, 214), .ramp_soft = 0.36f,
        .sky_top = C(6, 12, 34), .sky_mid = C(16, 28, 62), .sky_horizon = C(40, 56, 96), .sky_glow = C(62, 80, 126),
        .fog = C(30, 44, 80), .fog_start = 90, .fog_end = 440,
        .terr_lit = C(126, 146, 204), .terr_shadow = C(58, 70, 120),
        .sea_shallow = CA(24, 76, 110, 90), .sea_deep = CA(8, 22, 54, 255), .sea_spec = C(190, 206, 250), .sea_foam = CA(150, 172, 214, 180),
        .cloud_lit = C(92, 104, 142), .cloud_shadow = C(40, 48, 82),
        .sun_disc = C(236, 240, 252), .sun_halo = CA(150, 170, 240, 60), .sun_size = 16, .halo_size = 90,
        .shadow_k = 0.45f, .stars = 1, .moon = 1, .lamps = 1, .lamp_col = C(255, 184, 100), .window_col = C(255, 194, 116),
    },
};

static void apply_palette(TimeOfDay t);

static int s_ncasters;
static bool st_begin(void) {
    g_wp = PALETTES[TIME_DAY];
    wsm_init();
    return true;
}
static bool st_casters(void) {
    static WCaster casters[1400];
    s_ncasters = wp_casters(casters, 1400);
    wsm_casters(casters, s_ncasters);
    return true;
}
static bool st_solids(void) {
    wp_solids();
    wo_index();
    return true;
}
static bool st_palette(void) {
    apply_palette(TIME_DAY);
    return true;
}
static bool st_relight(void) {
    ws_bake();
    wk_bake();
    return true;
}

static struct {
    int job;
    u64 t_start;
    float worst, job_worst[16];
    int worst_job;
    int calls;
} s_init;

bool world_init_step(void) {
    static bool (*const JOBS[])(void) = {st_begin,       wt_build_step, ws_build_step, wk_build_step, wp_build_step,
                                         st_casters,     st_solids,     wsm_terrain_step, st_palette, wsm_bake_step, wt_bake_step,
                                         st_relight,     wp_bake_step};
    static const char* const NAMES[] = {"begin", "terrain", "sea", "sky", "props", "casters", "solids", "terrain sun", "palette",
                                        "shadow map", "terrain light", "sea and sky light", "props light"};
    if (s_ready) return true;
    if (!s_init.calls++) s_init.t_start = gettime();
    u64 t0 = gettime();
    // start another slice only while there is room for one in this call
    while (s_init.job < (int)ARRAY_LEN(JOBS) && wr_ms_since(t0) < 3.0f) {
        u64 tj = gettime();
        bool done = JOBS[s_init.job]();
        float ms = wr_ms_since(tj);
        if (ms > s_init.worst) { s_init.worst = ms; s_init.worst_job = s_init.job; }
        if (ms > s_init.job_worst[s_init.job]) s_init.job_worst[s_init.job] = ms;
        if (done) s_init.job++;
    }
    if (s_init.job < (int)ARRAY_LEN(JOBS)) return false;
    s_ready = true;
    test_log("world: %d shadow casters", s_ncasters);
    test_log("world: init %.0fms in %d steps, longest slice %.1fms (%s)", wr_ms_since(s_init.t_start), s_init.calls, s_init.worst,
             NAMES[s_init.worst_job]);
    for (int i = 0; i < (int)ARRAY_LEN(JOBS); i++)
        if (s_init.job_worst[i] > 8) test_log("world: init slice over 8ms: %s %.1fms", NAMES[i], s_init.job_worst[i]);
    return true;
}

void world_init(void) {
    while (!world_init_step()) {}
}

void world_set_detail(int level) { s_detail = clampi(level, 0, 2); }
int  world_detail(void) { return s_detail; }

static double s_upd_ms;
static u32 s_upd_n;

// rebake state for a time change in progress: 0 idle, then map, terrain, sea, sky, props, ground detail
static int s_rebake;
static void rebake_step(float budget_ms);

void world_update(void) {
    g_wt = ++s_steps * DT;   // counted: a float sum runs slow after hours and stops after days
    if (!s_ready) return;
    // a time change in progress finishes a little at a time
    if (s_rebake) rebake_step(1.5f);
    u64 t0 = gettime();
    ws_update();
    wk_update();
    wp_update();
    s_upd_ms += ticks_to_microsecs(gettime() - t0) / 1000.0;
    s_upd_n++;
}

float world_debug_update_ms(void) { return s_upd_n ? (float)(s_upd_ms / s_upd_n) : 0; }

static void apply_palette(TimeOfDay t) {
    if (t < 0 || t >= TIME_COUNT) t = TIME_DAY;
    s_time = t;
    g_wp = PALETTES[t];
    g_wp.sun_dir = v3_norm(g_wp.sun_dir);
    gfx_clear_color(g_wp.sky_horizon);
    gfx_sun(g_wp.sun_dir, g_wp.sun_col, g_wp.amb);
    gfx_toon_ramp(g_wp.ramp_shadow, g_wp.ramp_lit, g_wp.ramp_soft);
    gfx_fog(g_wp.fog, g_wp.fog_start, g_wp.fog_end);
    static const float BLOOM[TIME_COUNT] = {0.5f, 0.35f, 0.5f, 0.6f, 0.45f};
    gfx_bloom(BLOOM[t]);
}


static int s_rebake_frames;
static float s_rebake_worst;

static int s_rebake_worst_at;
static void rebake_step(float budget_ms) {
    u64 t0 = gettime();
    int stage0 = s_rebake;
    float saved = g_slice_ms;
    while (s_rebake) {
        // each slice gets what is left of the frame's budget
        g_slice_ms = budget_ms - wr_ms_since(t0) - 0.5f;
        if (g_slice_ms < 0.1f) break;
        if (s_rebake == 1) { if (wsm_bake_step()) s_rebake = 2; }
        else if (s_rebake == 2) { if (wt_bake_step()) s_rebake = 3; }
        // sea and sky are single sub-millisecond passes: start one only with room left for it
        else if (s_rebake == 3) { if (g_slice_ms < 0.8f) break; ws_bake(); s_rebake = 4; }
        else if (s_rebake == 4) { if (g_slice_ms < 0.8f) break; wk_bake(); s_rebake = 5; }
        else if (s_rebake == 5) { if (wp_bake_step()) s_rebake = 6; }
        else if (world_clutter_relight_step()) s_rebake = 0;
    }
    g_slice_ms = saved;
    float ms = wr_ms_since(t0);
    if (budget_ms < 1e8f) {
        s_rebake_frames++;
        if (ms > s_rebake_worst) { s_rebake_worst = ms; s_rebake_worst_at = stage0; }
        if (!s_rebake) test_log("world: time change settled over %d frames, at most %.2fms a frame (stage %d)", s_rebake_frames, s_rebake_worst, s_rebake_worst_at);
    }
}

static void rebake_restart(void) {
    if (s_rebake) test_log("world: time change replaced after %d frames, at most %.2fms a frame (stage %d)", s_rebake_frames, s_rebake_worst, s_rebake_worst_at);
    wsm_bake_reset();
    wt_bake_reset();
    wp_bake_reset();
    s_rebake = 1;
    s_rebake_frames = 0;
    s_rebake_worst = 0;
}

void world_set_time(TimeOfDay t) {
    if (t < 0 || t >= TIME_COUNT) t = TIME_DAY;
    bool there = t == s_time && !s_rebake;
    apply_palette(t);          // always: a game may have moved the fog, the ramp or the glow
    if (!s_ready || there) return;
    // a change still in progress starts over for the new time
    rebake_restart();
}

bool world_time_settled(void) { return !s_rebake; }

void world_time_settle(void) {
    if (!s_rebake) return;
    u64 t0 = gettime();
    while (s_rebake) rebake_step(1e9f);
    test_log("world: relit for time %d in %.0fms", (int)s_time, wr_ms_since(t0));
}

void world_set_time_now(TimeOfDay t) {
    world_set_time(t);
    world_time_settle();
}

TimeOfDay world_time(void) { return s_time; }
const WorldPalette* world_palette(int t) { return &PALETTES[clampi(t, 0, TIME_COUNT - 1)]; }
GXColor world_sky_top(void) { return g_wp.sky_top; }
GXColor world_sky_horizon(void) { return g_wp.sky_horizon; }

static bool s_sky_due;

void world_draw_sky(void) {
    wr_begin_view();
    // re-assert lighting each frame: games and insets may have changed it
    gfx_sun(g_wp.sun_dir, g_wp.sun_col, g_wp.amb);
    wr_fog_restore();
    s_sky_due = true;
}

// after the ground: the chip never fills the sky it covers
void world_sky_flush(void) {
    if (!s_sky_due) return;
    s_sky_due = false;
    V3 dir;
    GXColor col, amb;
    gfx_sun_get(&dir, &col, &amb);
    gfx_sun(g_wp.sun_dir, g_wp.sun_col, g_wp.amb);
    wr_begin_view();
    wk_draw();
    wr_fog_restore();
    gfx_sun(dir, col, amb);
}

void world_draw_island(void) {
    wr_begin_view();
    wr_fog_restore();
    wt_draw();
    world_sky_flush();
    wp_draw();
    world_draw_clutter();
    world_draw_life();
}

void world_draw_sea(float level) {
    world_sky_flush();
    wr_begin_view();
    wr_fog_restore();
    ws_draw(level);
    wp_draw_wake();
    wp_draw_night();
    wr_fog_restore();
}

int world_surface(float x, float z) {
    V3 p = v3(x, 0, z), e = g_spot[SPOT_PIER_END];
    // decks first: the pier, its end platform and the marina walkways
    if (fabsf(x - e.x) <= PIER_END_X * 0.5f && fabsf(z - e.z) <= PIER_END_Z * 0.5f) return SURF_WOOD;
    if (x >= g_pier_start.x - 1.8f && x <= e.x && fabsf(z - g_pier_start.z) <= PIER_W * 0.5f) return SURF_WOOD;
    if (fabsf(x + 28) <= 1.0f && z >= 33.4f && z <= 47.6f) return SURF_WOOD;
    if (fabsf(x + 28) <= 6.6f && fabsf(z - 32.2f) <= 1.3f) return SURF_STONE;
    if (v3_dist_xz(p, g_spot[SPOT_PLAZA]) <= PLAZA_PAVE_R) return SURF_STONE;
    if (v3_dist_xz(p, g_spot[SPOT_LIGHTHOUSE]) <= LH_TERRACE_R + 0.6f) return SURF_STONE;
    if (fabsf(x + 62) <= 5.0f && fabsf(z - 8) <= 9.0f) return SURF_STONE;
    float h = wt_height(x, z);
    if (h < -0.05f) return SURF_WATER;
    // the river: below its surface inside the gorge
    for (int i = 0; i + 1 < WT_RIVER_N; i++) {
        V3 a = v3(g_river[i].x, 0, g_river[i].z), b = v3(g_river[i + 1].x, 0, g_river[i + 1].z), ab = v3_sub(b, a);
        float t = saturate(v3_dot(v3_sub(p, a), ab) / maxf(v3_dot(ab, ab), 1e-4f));
        float tt = (i + t) / (WT_RIVER_N - 1);
        if (v3_dist_xz(p, v3_add(a, v3_scale(ab, t))) < wt_river_half(tt) && h < wt_river_level(tt)) return SURF_WATER;
    }
    if (wt_road_dist(x, z) < 2.0f) return SURF_STONE;
    float sand, rock;
    wt_material(x, z, &sand, &rock);
    if (rock > 0.5f) return SURF_STONE;
    if (sand > 0.5f || wt_trail_dist(x, z) < 1.1f) return SURF_SAND;
    return SURF_GRASS;
}

float world_shade(float x, float z) { return wsm_ground(x, z); }

float world_island_height(float x, float z) {
    float h = wt_height(x, z);
    V3 p = v3(x, 0, z);
    if (v3_dist_xz(p, g_spot[SPOT_PLAZA]) <= PLAZA_PAVE_R) h = maxf(h, g_spot[SPOT_PLAZA].y);
    if (v3_dist_xz(p, g_spot[SPOT_LIGHTHOUSE]) <= LH_TERRACE_R + 0.6f) h = maxf(h, g_spot[SPOT_LIGHTHOUSE].y);
    V3 e = g_spot[SPOT_PIER_END];
    if (fabsf(x - e.x) <= PIER_END_X * 0.5f && fabsf(z - e.z) <= PIER_END_Z * 0.5f) h = maxf(h, PIER_Y);
    else if (x >= g_pier_start.x && x <= e.x && fabsf(z - g_pier_start.z) <= PIER_W * 0.5f) h = maxf(h, PIER_Y);
    return h;
}

V3 world_spot(int which) {
    if (which < 0 || which >= SPOT_COUNT) which = SPOT_PLAZA;
    return g_spot[which];
}

float world_spot_radius(int which) {
    if (which < 0 || which >= SPOT_COUNT) return 0;
    return g_spot_r[which];
}

float world_spot_yaw(int which) {
    switch (which) {
        case SPOT_BEACH: return PI_F * 0.5f;    // facing the bay (+x)
        case SPOT_PLAZA: return 1.15f;          // toward the beach path and the bay
        case SPOT_PIER_END: return PI_F * 0.5f; // out along the pier (+x)
        case SPOT_LIGHTHOUSE: return 0.0f;      // the door faces +z
        case SPOT_HILLTOP: return -PI_F * 0.5f; // over the west cliffs (-x)
        case SPOT_BAY: return PI_F * 0.5f;      // toward the bay mouth and open sea (+x)
    }
    return 0;
}

void world_orbit_camera(Camera* c, V3 target, float dist, float height, float angle) {
    c->eye = v3(target.x + sinf(angle) * dist, target.y + height, target.z + cosf(angle) * dist);
    c->target = target;
    c->up = v3(0, 1, 0);
    c->fovy = 50;
    c->znear = 0.2f;
    c->zfar = 600;
}

void world_fog_restore(void) { wr_fog_restore(); }
