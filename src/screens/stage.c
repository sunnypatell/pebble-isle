// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// the beach stage used by the results podium and the party ceremony
#include "stage.h"

static Mesh *s_platform, *s_block, *s_slab, *s_trophy, *s_trim;
static bool s_built;

static void build(void) {
    if (s_built) return;
    s_built = true;
    Mtx m;
    // round stage: slate plinth, light deck, cyan light ring
    mb_begin(0);
    mtx_trs(m, v3(0, 0, 0), 0, v3(3.7f, 0.17f, 3.7f));
    mb_cylinder(m, 48, true, rgb(52, 62, 80));
    mtx_trs(m, v3(0, 0.172f, 0), 0, v3(3.45f, 1, 3.45f));
    mb_disc(m, 48, rgb(238, 240, 244));
    s_platform = mb_end(0);
    mb_begin(0);
    mtx_trs(m, v3(0, 0.13f, 0), 0, v3(1, 1, 1));
    mb_torus(m, 3.71f, 0.025f, 64, 4, rgb(41, 182, 236));
    s_trim = mb_end(0);
    // podium block (y 0..1) and its cream top slab
    mb_begin(0);
    mtx_trs(m, v3(0, 0.5f, 0), 0, v3(1, 1, 1));
    mb_rounded_box(m, v3(1.3f, 1.0f, 1.3f), 0.07f, 3, WHITE);
    s_block = mb_end(0);
    mb_begin(0);
    mb_rounded_box(NULL, v3(1.42f, 0.1f, 1.42f), 0.04f, 3, rgb(255, 250, 238));
    s_slab = mb_end(0);
    // trophy: base, plinth, stem, cup, rim and handles (gold parts are white, tinted at draw)
    mb_begin(0);
    mtx_trs(m, v3(0, 0.07f, 0), 0, v3(1, 1, 1));
    mb_rounded_box(m, v3(0.5f, 0.14f, 0.5f), 0.03f, 2, rgb(120, 76, 52));
    mtx_trs(m, v3(0, 0.19f, 0), 0, v3(1, 1, 1));
    mb_rounded_box(m, v3(0.34f, 0.1f, 0.34f), 0.03f, 2, rgb(255, 208, 70));
    mtx_trs(m, v3(0, 0.24f, 0), 0, v3(0.05f, 0.24f, 0.05f));
    mb_cylinder(m, 10, false, rgb(240, 180, 40));
    mtx_trs(m, v3(0, 0.46f, 0), 0, v3(0.09f, 0.07f, 0.09f));
    mb_sphere(m, 10, 6, rgb(255, 208, 70));
    mtx_trs(m, v3(0, 0.66f, 0), 0, v3(0.3f, 0.25f, 0.3f));
    mb_sphere(m, 18, 10, rgb(255, 212, 76));
    mtx_trs(m, v3(0, 0.8f, 0), 0, v3(1, 1, 1));
    mb_torus(m, 0.24f, 0.04f, 20, 8, rgb(255, 226, 120));
    mtx_trs(m, v3(0, 0.84f, 0), 0, v3(0.22f, 0.02f, 0.22f));
    mb_disc(m, 18, rgb(210, 150, 30));
    for (int s = -1; s <= 1; s += 2) {
        mtx_trs_euler(m, v3(s * 0.31f, 0.68f, 0), v3(PI_F * 0.5f, 0, 0), v3(1, 1, 1));
        mb_torus(m, 0.1f, 0.03f, 14, 6, rgb(255, 208, 70));
    }
    mtx_trs(m, v3(0, 0.66f, 0.29f), 0, v3(0.06f, 0.06f, 0.02f));
    mb_sphere(m, 8, 6, rgb(255, 250, 220));
    s_trophy = mb_end(0);
}

void stage_prebuild(void) { build(); }

V3 stage_origin(void) { return life_beach_center(); }
V3 stage_fwd(void) { return v3_scale(life_sea_dir(), -1); }
V3 stage_side(void) { V3 d = life_sea_dir(); return v3(-d.z, 0, d.x); }
float stage_floor(void) { return stage_origin().y + 0.18f; }

V3 stage_point(float side, float up, float fwd) {
    V3 o = stage_origin();
    return v3_add(o, v3_add(v3_scale(stage_side(), side), v3_add(v3(0, up, 0), v3_scale(stage_fwd(), fwd))));
}

float stage_yaw_to_camera(V3 pos) {
    const Camera* c = gfx_current_camera();
    return atan2f(c->eye.x - pos.x, c->eye.z - pos.z);
}

void stage_camera(Camera* c, V3 target, float dist, float height, float yaw_off, float fov) {
    V3 f = stage_fwd(), s = stage_side();
    V3 dir = v3_add(v3_scale(f, cosf(yaw_off)), v3_scale(s, sinf(yaw_off)));
    c->eye = v3_add(target, v3_add(v3_scale(dir, dist), v3(0, height, 0)));
    c->target = target;
    c->up = v3(0, 1, 0);
    c->fovy = fov;
    c->znear = 0.2f;
    c->zfar = 500;
}

void stage_draw_world(void) {
    build();
    world_draw_sky();
    world_draw_island();
    Mtx m;
    V3 o = stage_origin();
    mtx_trs(m, o, 0, v3(1, 1, 1));
    gfx_draw(s_platform, m, WHITE);
    gfx_draw_unlit(s_trim, m, WHITE);
}

GXColor stage_place_color(int place) {
    switch (place) {
        case 1: return rgb(240, 196, 80);
        case 2: return rgb(200, 208, 220);
        case 3: return rgb(214, 152, 104);
        default: return rgb(210, 214, 222);
    }
}

void stage_draw_block(float side, float height, int place) {
    if (height <= 0.01f) return;
    build();
    V3 p = stage_point(side, 0.18f, 0);
    Mtx m;
    mtx_trs(m, p, atan2f(stage_fwd().x, stage_fwd().z), v3(1, height - 0.05f, 1));
    gfx_draw(s_block, m, rgb(242, 244, 247));
    mtx_trs(m, v3(p.x, p.y + height - 0.02f, p.z), atan2f(stage_fwd().x, stage_fwd().z), v3(1, 1, 1));
    gfx_draw(s_slab, m, stage_place_color(place));
}

void stage_draw_trophy(V3 pos, float scale, float yaw) {
    build();
    Mtx m;
    mtx_trs(m, pos, yaw, v3(scale, scale, scale));
    gfx_draw(s_trophy, m, WHITE);
}
