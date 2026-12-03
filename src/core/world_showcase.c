// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// mode=world: a camera tour over every time of day with invariant checks.
// keys: times=01234 (subset of TimeOfDay digits), views=<comma list of view names>
#include "world_internal.h"
#include "audio.h"
#include "app.h"
#include "crowd.h"
#include "test.h"

#include <stdio.h>
#include <ogc/lwp_watchdog.h>
#include <stdlib.h>

typedef struct { const char* name; V3 eye, target; float fov; bool crowd; } View;

static const View VIEWS[] = {
    {"aerial", {122, 78, 112}, {-10, 6, -8}, 50, false},
    {"plaza", {-18, 8.5f, 17}, {-46, 3, -2}, 52, true},
    {"beach", {4, 2.2f, 42}, {8, 3, 4}, 52, true},
    {"pier", {81, 3.1f, 43}, {40, 8, 10}, 52, true},
    {"pier_walk", {51, 3.0f, 38.6f}, {79, 2.2f, 41}, 52, false},
    {"hilltop", {-47, 24, -23}, {-66, 18.5f, -34}, 52, true},
    {"lighthouse", {50, 14.6f, -28}, {56, 19, -42}, 55, false},
    {"bay", {12, 8, 26}, {44, 2, -6}, 52, false},
    {"glider", {95, 35, 0}, {-6, 10, -8}, 55, false},
    {"waterfall", {20, 9, 4}, {0, 11, -15}, 52, false},
    {"marina", {-38, 7, 55}, {-24, 0, 38}, 52, false},
    {"shore", {24, 1.6f, 30}, {8, 0.3f, 20}, 50, false},
    {"north", {-6, 34, -112}, {-10, 10, -20}, 50, false},
    {"horizon", {-20, 3.5f, 50}, {-80, 6, 86}, 52, false},
    {"town", {-22, 13, 28}, {-40, 4, 4}, 52, false},
    {"boats", {82, 4.5f, 42}, {100, 1, 14}, 52, false},
    {"tide", {23.5f, 0.55f, 31.0f}, {34, 0.1f, 31.8f}, 52, false},
    {"hotel", {-27, 5.5f, 41}, {-46, 6.5f, 29}, 52, false},
};
#define NVIEWS ARRAY_LEN(VIEWS)

static const char* TIME_NAMES[TIME_COUNT] = {"morning", "day", "golden", "sunset", "night"};

static int s_times[TIME_COUNT], s_ntimes;
static int s_views[NVIEWS], s_nviews;
static int s_ti, s_vi, s_phase;
static int s_frame;
static bool s_checked;
static u32 s_tri_max, s_tri_sum, s_tri_n;

static void parse(void) {
    const char* t = test_get("times", "01234");
    s_ntimes = 0;
    for (const char* c = t; *c && s_ntimes < TIME_COUNT; c++)
        if (*c >= '0' && *c < '0' + TIME_COUNT) s_times[s_ntimes++] = *c - '0';
    const char* v = test_get("views", "");
    s_nviews = 0;
    for (int i = 0; i < (int)NVIEWS; i++) {
        if (!v[0] || strstr(v, VIEWS[i].name)) s_views[s_nviews++] = i;
    }
    if (!s_ntimes) s_times[s_ntimes++] = TIME_DAY;
    if (!s_nviews) s_views[s_nviews++] = 0;
}

int wp_props_in_circle(float x, float z, float r);

static void check_invariants(void) {
    static const int LAND[] = {SPOT_BEACH, SPOT_PLAZA, SPOT_LIGHTHOUSE, SPOT_HILLTOP, SPOT_PIER_END};
    for (int k = 0; k < ARRAY_LEN(LAND); k++) {
        int s = LAND[k];
        V3 p = world_spot(s);
        float h = world_island_height(p.x, p.z);
        test_expect(fabsf(h - p.y) < 1e-3f, "spot %d height %.3f != y %.3f", s, h, p.y);
        float r = world_spot_radius(s);
        int bad = 0;
        float worst = 0;
        if (s == SPOT_PIER_END) {
            for (float dx = -6; dx <= 6.01f; dx += 0.5f)
                for (float dz = -5; dz <= 5.01f; dz += 0.5f) {
                    float d = fabsf(world_island_height(p.x + dx, p.z + dz) - p.y);
                    if (d > 1e-3f) { bad++; worst = maxf(worst, d); }
                }
        } else {
            float r0 = s == SPOT_LIGHTHOUSE ? LH_TOWER_R + 0.2f : 0;
            for (int ring = 0; ring <= 8; ring++)
                for (int a = 0; a < 72; a++) {
                    float rr = lerpf(r0, r, ring / 8.0f), ang = TAU_F * a / 72;
                    float d = fabsf(world_island_height(p.x + sinf(ang) * rr, p.z + cosf(ang) * rr) - p.y);
                    if (d > 1e-3f) { bad++; worst = maxf(worst, d); }
                }
        }
        test_expect(bad == 0, "spot %d not flat: %d samples off, worst %.3f", s, bad, worst);
        int props = wp_props_in_circle(p.x, p.z, s == SPOT_PIER_END ? 5.0f : s == SPOT_LIGHTHOUSE ? r : r);
        test_expect(props == 0, "spot %d has %d props inside its clearing", s, props);
        test_log("spot %d (%.1f, %.2f, %.1f) r=%.1f flat ok=%d props=%d", s, p.x, p.y, p.z, r, bad == 0, props);
    }
    V3 b = world_spot(SPOT_BAY);
    int dry = 0;
    float shallowest = -100;
    for (int ring = 0; ring <= 12; ring++)
        for (int a = 0; a < 96; a++) {
            float rr = 24.0f * ring / 12, ang = TAU_F * a / 96;
            float h = world_island_height(b.x + sinf(ang) * rr, b.z + cosf(ang) * rr);
            shallowest = maxf(shallowest, h);
            if (h > -0.5f) dry++;
        }
    test_expect(dry == 0 && fabsf(b.y) < 1e-4f, "bay not open water: %d samples above -0.5", dry);
    int bp = wp_props_in_circle(b.x, b.z, 24);
    test_expect(bp == 0, "bay has %d props in its clear radius", bp);
    test_log("bay (%.1f, %.1f) shallowest floor %.2f props=%d", b.x, b.z, shallowest, bp);
    // world_island_height agrees with the rendered grid away from overlays
    int mism = 0;
    for (int i = 0; i < 400; i++) {
        float x = -80 + (i % 20) * 8.1f, z = -80 + (i / 20) * 8.1f;
        float a = wt_height(x, z), c = world_island_height(x, z);
        if (c < a - 1e-4f) mism++;
    }
    test_expect(mism == 0, "island height below terrain at %d samples", mism);
    // ground queries: surfaces at the landmarks, shade in range and dark under a palapa
    static const struct { int spot, surf; } SURF[] = {{SPOT_BEACH, SURF_SAND}, {SPOT_PLAZA, SURF_STONE}, {SPOT_PIER_END, SURF_WOOD},
                                                      {SPOT_BAY, SURF_WATER}, {SPOT_LIGHTHOUSE, SURF_STONE}};
    for (int i = 0; i < (int)ARRAY_LEN(SURF); i++) {
        V3 q = world_spot(SURF[i].spot);
        int got = world_surface(q.x, q.z);
        test_expect(got == SURF[i].surf, "surface at spot %d is %d, expected %d", SURF[i].spot, got, SURF[i].surf);
    }
    int counts[5] = {0};
    float smin = 1, smax = 0;
    for (int i = 0; i < 900; i++) {
        float x = -80 + (i % 30) * 5.5f, z = -80 + (i / 30) * 5.5f, sh = world_shade(x, z);
        counts[clampi(world_surface(x, z), 0, 4)]++;
        smin = minf(smin, sh);
        smax = maxf(smax, sh);
    }
    test_expect(smin >= 0 && smax <= 1 && smax > 0.9f && smin < 0.6f, "world_shade range %.2f..%.2f", smin, smax);
    test_log("surfaces sand=%d wood=%d stone=%d grass=%d water=%d, shade %.2f..%.2f", counts[SURF_SAND], counts[SURF_WOOD],
             counts[SURF_STONE], counts[SURF_GRASS], counts[SURF_WATER], smin, smax);
}

static void enter(void) {
    parse();
    world_set_detail(test_get_int("detail", 0));
    s_ti = s_vi = s_phase = s_frame = 0;
    world_set_time_now(s_times[0]);
}

static void crowd_at(V3 c, float r, int n, int seed) {
    for (int i = 0; i < n; i++) {
        u32 h = wt_hash(i, seed);
        float a = TAU_F * ((h & 1023) / 1023.0f), d = r * sqrtf(((h >> 10) & 1023) / 1023.0f);
        V3 p = v3(c.x + sinf(a) * d, 0, c.z + cosf(a) * d);
        p.y = world_island_height(p.x, p.z);
        PebPose pose;
        pose_reset(&pose);
        pose.anim = (i % 3) ? PEB_IDLE : PEB_WAVE;
        pose.t = g_wt + i * 0.37f;
        Mtx m;
        mtx_trs(m, p, a + PI_F + ((h >> 20) & 7) * 0.2f, v3(1, 1, 1));
        gfx_shadow_blob(p, 0.42f, 0.5f);
        peb_draw_lod(peb_sample(i + seed), &pose, m, peb_lod_for(p));
    }
}

static void draw(void) {
    if (!s_checked) { check_invariants(); s_checked = true; }
    u64 t_draw0 = gettime();
    const View* v = &VIEWS[s_views[s_vi]];
    Camera c = {v->eye, v->target, {0, 1, 0}, v->fov, 0.2f, 600};
    if (!strcmp(v->name, "boats")) {
        V3 b = wp_wake_boat();
        c.target = v3(b.x, 0.5f, b.z);
        c.eye = v3_add(c.target, v3_scale(v3_norm(v3(-1, 0, 0.6f)), 24));
        c.eye.y = 7;
    }
    if (!strcmp(v->name, "glider")) {
        float a = s_frame * 0.01f;
        c.eye = v3(95 * cosf(a), 35, 95 * sinf(a));
    }
    wr_stats_reset();
    // split=2/4 renders the tour as glide does: one camera per viewport, world drawn per view
    int split = test_get_int("split", 1);
    if (split > 1) {
        for (int q = 0; q < split; q++) {
            float w = split == 2 ? UI_W : UI_W * 0.5f, h = UI_H * 0.5f;
            gfx_viewport(split == 2 ? 0 : (q & 1) * w, (q >> 1 & 1) * h + (split == 2 ? q * h : 0), w, h);
            const View* vq = &VIEWS[(s_views[s_vi] + q * 3) % NVIEWS];
            Camera cq = {vq->eye, vq->target, {0, 1, 0}, vq->fov, 0.2f, 600};
            gfx_camera(&cq);
            world_draw_sky();
            world_draw_island();
            world_draw_sea(0);
        }
        gfx_viewport_full();
        s_frame++;
        goto shots;
    }
    gfx_camera(&c);
    world_draw_sky();
    world_draw_island();
    // crowd=0 measures the world alone (the crowd is only a scale reference)
    if (v->crowd && test_get_int("crowd", 1)) {
        static const int SP[4] = {SPOT_PLAZA, SPOT_BEACH, SPOT_PIER_END, SPOT_HILLTOP};
        static const float R[4] = {9, 7, 4, 4};
        static const int N[4] = {6, 5, 6, 5};
        for (int k = 0; k < 4; k++)
            if (v3_dist(world_spot(SP[k]), c.eye) < 45) crowd_at(world_spot(SP[k]), R[k], N[k], 3 + k * 37);
    }
    world_draw_sea(0);
    static double draw_ms;
    static u32 draw_n;
    if (!v->crowd) { draw_ms += ticks_to_microsecs(gettime() - t_draw0) / 1000.0; draw_n++; }
    s_frame++;
shots:
    if (!test_active()) return;
    // phase 0..2 settle, 3 shoot, 4 log the tri count of the shot frame
    if (s_phase == 3) {
        const u32* st = wr_stats();
        test_log("  stats terrain=%u sea=%u foam=%u sky=%u clouds=%u gulls=%u props=%u far=%u small=%u landmarks=%u crowns=%u emissive=%u",
                 (unsigned)st[WS_TERRAIN], (unsigned)st[WS_SEA], (unsigned)st[WS_FOAM], (unsigned)st[WS_SKY], (unsigned)st[WS_CLOUDS],
                 (unsigned)st[WS_GULLS], (unsigned)st[WS_PROPS], (unsigned)st[WS_PROPS_FAR], (unsigned)st[WS_SMALL],
                 (unsigned)st[WS_LANDMARKS], (unsigned)st[WS_CROWNS], (unsigned)st[WS_EMISSIVE]);
        char n[64];
        snprintf(n, sizeof n, "%s_%s", TIME_NAMES[s_times[s_ti]], v->name);
        test_shot(n);
    } else if (s_phase == 4) {
        u32 t = gfx_tris_last_frame(), d = gfx_draws_last_frame();
        test_log("view %s/%s tris=%u draws=%u (world custom %u tris / %u draws)", TIME_NAMES[s_times[s_ti]], v->name,
                 (unsigned)t, (unsigned)d, (unsigned)wr_tris_last(), (unsigned)wr_draws_last());
        s_tri_max = t > s_tri_max ? t : s_tri_max;
        s_tri_sum += t;
        s_tri_n++;
        s_phase = -1;
        if (++s_vi >= s_nviews) {
            s_vi = 0;
            if (++s_ti >= s_ntimes) {
                test_log("tris avg=%u max=%u over %u views", (unsigned)(s_tri_sum / maxf(s_tri_n, 1)), (unsigned)s_tri_max, (unsigned)s_tri_n);
                test_log("world_update avg %.3fms, world draw (no crowd views) avg %.3fms", world_debug_update_ms(),
                         draw_n ? draw_ms / draw_n : 0.0);
                test_finish(true, NULL);
                return;
            }
            // a time change rebakes the island: on hardware a fade covers it, like a scene load
            test_exempt_frame();
            if (test_get_int("incr", 0)) world_set_time(s_times[s_ti]);
            else world_set_time_now(s_times[s_ti]);
        }
    }
    s_phase++;
}

static void leave(void) { world_set_detail(0); }

const Scene scene_world_showcase = {"world_showcase", enter, NULL, draw, leave};
