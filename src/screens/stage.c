// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// the beach stage used by the results podium and the party ceremony: a textured deck on
// the sand facing the bay, marble blocks with metal caps, lit trim and soft contact shadows
#include "stage.h"

#include <stdlib.h>

static Mesh *s_base, *s_deck, *s_ring, *s_block, *s_cap, *s_edge, *s_panel, *s_trophy;
static Texture s_marble, s_metal, s_deck_tex, s_detail;
static bool s_built;

// ---------------------------------------------------------------- procedural materials

static u32 hash2(int x, int y) {
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

// tileable value noise in 0..1
static float vnoise(float x, float y, int period) {
    int x0 = (int)floorf(x), y0 = (int)floorf(y);
    float fx = x - x0, fy = y - y0;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    int p = period;
    float a = (hash2(((x0 % p) + p) % p, ((y0 % p) + p) % p) & 1023) / 1023.0f;
    float b = (hash2(((x0 + 1) % p + p) % p, ((y0 % p) + p) % p) & 1023) / 1023.0f;
    float c = (hash2(((x0 % p) + p) % p, ((y0 + 1) % p + p) % p) & 1023) / 1023.0f;
    float d = (hash2(((x0 + 1) % p + p) % p, ((y0 + 1) % p + p) % p) & 1023) / 1023.0f;
    return lerpf(lerpf(a, b, fx), lerpf(c, d, fx), fy);
}

static void make_textures(void) {
    enum { N = 64, D = 128 };
    u8* px = malloc(D * D * 4);
    // marble: warm white with soft clouds and a few faint veins
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            float n = 0.6f * vnoise(x / 16.0f, y / 16.0f, 4) + 0.4f * vnoise(x / 8.0f, y / 8.0f, 8);
            float vein = fabsf(sinf((x + y * 0.6f) / N * TAU_F * 2 + n * 5));
            float v = 236 + (n - 0.5f) * 16 - (vein < 0.06f ? (0.06f - vein) * 160 : 0);
            u8* p = px + (y * N + x) * 4;
            p[0] = (u8)clampf(v + 2, 0, 255); p[1] = (u8)clampf(v + 2, 0, 255); p[2] = (u8)clampf(v + 6, 0, 255); p[3] = 255;
        }
    tex_create(&s_marble, N, N, px, GX_TF_RGBA8, true, true);
    // brushed metal: horizontal streaks, tinted gold/silver/bronze at draw time
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            float n = vnoise(x / 32.0f, y * 1.0f, 2) * 0.5f + vnoise(x / 4.0f, y * 1.0f, 16) * 0.5f;
            float v = 210 + n * 45;
            u8* p = px + (y * N + x) * 4;
            p[0] = p[1] = p[2] = (u8)v; p[3] = 255;
        }
    tex_create(&s_metal, N, N, px, GX_TF_RGBA8, true, true);
    // stage deck: light stone rings with seams, read through the disc's radial uv
    for (int y = 0; y < D; y++)
        for (int x = 0; x < D; x++) {
            float u = (x + 0.5f) / D - 0.5f, v = (y + 0.5f) / D - 0.5f;
            float r = sqrtf(u * u + v * v) * 2, a = atan2f(v, u);
            float ring = fmodf(r * 7, 1.0f), segs = 6 + floorf(r * 7) * 4;
            float seam = minf(ring, 1 - ring) * 7 < 0.18f ? 1 : 0;
            float rad = fabsf(fmodf((a / TAU_F + 0.5f) * segs, 1.0f) - 0.5f) > 0.47f && r > 0.16f ? 1 : 0;
            float n = vnoise(x / 8.0f, y / 8.0f, 16);
            float base = 226 + (n - 0.5f) * 14 + (((int)(r * 7)) & 1 ? 5 : 0);
            float c = base - (seam || rad ? 34 : 0);
            u8* p = px + (y * D + x) * 4;
            p[0] = (u8)clampf(c, 0, 255); p[1] = (u8)clampf(c + 1, 0, 255); p[2] = (u8)clampf(c + 4, 0, 255); p[3] = 255;
        }
    tex_create(&s_deck_tex, D, D, px, GX_TF_RGBA8, false, true);
    // fine grain, neutral at mid grey
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) {
            float n = vnoise(x / 2.0f, y / 2.0f, 16) * 0.6f + vnoise(x / 1.0f, y / 1.0f, 32) * 0.4f;
            u8* p = px + (y * 32 + x) * 4;
            p[0] = p[1] = p[2] = (u8)(128 + (n - 0.5f) * 30); p[3] = 255;
        }
    tex_create(&s_detail, 32, 32, px, GX_TF_RGBA8, true, true);
    free(px);
}

static void build(void) {
    if (s_built) return;
    s_built = true;
    make_textures();
    Mtx m;
    // slate plinth under a textured stone deck, a lit cyan ring at the lip
    mb_begin(0);
    mtx_trs(m, v3(0, 0, 0), 0, v3(3.75f, 0.17f, 3.75f));
    mb_cylinder(m, 48, false, rgb(52, 62, 80));
    s_base = mb_end(0);
    mb_begin(0);
    mtx_trs(m, v3(0, 0.171f, 0), 0, v3(3.75f, 1, 3.75f));
    mb_disc(m, 48, WHITE);
    s_deck = mb_end(0);
    mb_begin(0);
    mtx_trs(m, v3(0, 0.13f, 0), 0, v3(1, 1, 1));
    mb_torus(m, 3.76f, 0.026f, 64, 4, WHITE);
    s_ring = mb_end(0);
    // podium block (y 0..1): marble body, metal cap, a thin bright edge, a dark number plate
    mb_begin(0);
    mtx_trs(m, v3(0, 0.5f, 0), 0, v3(1.3f, 1.0f, 1.3f));
    mb_box(m, WHITE);
    s_block = mb_end(0);
    mb_begin(0);
    mtx_trs(m, v3(0, 0, 0), 0, v3(1.38f, 0.08f, 1.38f));
    mb_box(m, WHITE);
    s_cap = mb_end(0);
    mb_begin(0);
    mtx_trs(m, v3(0, 0, 0.695f), 0, v3(1.38f, 0.014f, 0.012f));
    mb_box(m, WHITE);
    mtx_trs(m, v3(0, -0.075f, 0.69f), 0, v3(1.38f, 0.01f, 0.01f));
    mb_box(m, WHITE);
    s_edge = mb_end(0);
    mb_begin(0);
    mtx_trs(m, v3(0, 0, 0), 0, v3(0.56f, 1, 0.02f));
    mb_box(m, rgb(30, 38, 54));
    s_panel = mb_end(0);
    // trophy: base, plinth, stem, cup, rim and handles
    mb_begin(0);
    mtx_trs(m, v3(0, 0.07f, 0), 0, v3(1, 1, 1));
    mb_rounded_box(m, v3(0.5f, 0.14f, 0.5f), 0.03f, 2, rgb(60, 66, 80));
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
    s_trophy = mb_end(0);
}

void stage_prebuild(void) { build(); }

// the stage sits in the beach clearing, the camera on the land side looking out over the bay
V3 stage_origin(void) {
    V3 b = world_spot(SPOT_BEACH);
    return v3(b.x, world_island_height(b.x, b.z), b.z);
}
static V3 sea_dir(void) { float y = world_spot_yaw(SPOT_BEACH); return v3(sinf(y), 0, cosf(y)); }
V3 stage_fwd(void) { return v3_scale(sea_dir(), -1); }
V3 stage_side(void) { V3 d = sea_dir(); return v3(-d.z, 0, d.x); }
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
    c->eye.y = maxf(c->eye.y, world_island_height(c->eye.x, c->eye.z) + 1.0f);
    c->target = target;
    c->up = v3(0, 1, 0);
    c->fovy = fov;
    c->znear = 0.2f;
    c->zfar = 600;
}

void stage_draw_world(void) {
    build();
    world_draw_sky();
    world_draw_island();
    Mtx m;
    V3 o = stage_origin();
    gfx_shadow_blob(o, 4.6f, 0.35f);
    mtx_trs(m, o, 0, v3(1, 1, 1));
    gfx_draw(s_base, m, WHITE);
    gfx_draw_tex2(s_deck, m, &s_deck_tex, &s_detail, 9, WHITE, true);
    gfx_draw_unlit(s_ring, m, rgb(80, 210, 250));
}

GXColor stage_place_color(int place) {
    switch (place) {
        case 1: return rgb(244, 196, 72);
        case 2: return rgb(206, 214, 228);
        case 3: return rgb(214, 146, 96);
        default: return rgb(210, 214, 222);
    }
}

void stage_draw_block(float side, float height, int place) {
    if (height <= 0.01f) return;
    build();
    V3 p = stage_point(side, 0.18f, 0);
    float yaw = atan2f(stage_fwd().x, stage_fwd().z);
    Mtx m;
    gfx_shadow_blob(v3(p.x, p.y + 0.005f, p.z), 1.05f, 0.45f);
    mtx_trs(m, p, yaw, v3(1, height - 0.04f, 1));
    gfx_draw_tex2(s_block, m, &s_marble, &s_detail, 4, WHITE, true);
    V3 top = v3(p.x, p.y + height - 0.0f, p.z);
    mtx_trs(m, top, yaw, v3(1, 1, 1));
    gfx_draw_tex2(s_cap, m, &s_metal, &s_detail, 3, stage_place_color(place), true);
    gfx_draw_unlit(s_edge, m, place == 1 ? rgb(255, 236, 160) : rgb(255, 255, 255));
    // number plate on the front face
    V3 plate = v3_add(stage_point(side, 0.18f + height * 0.5f, 0.651f), v3(0, 0, 0));
    mtx_trs(m, plate, yaw, v3(1, minf(0.42f, height * 0.62f), 1));
    gfx_draw(s_panel, m, WHITE);
}

void stage_draw_trophy(V3 pos, float scale, float yaw) {
    build();
    Mtx m;
    mtx_trs(m, pos, yaw, v3(scale, scale, scale));
    gfx_draw(s_trophy, m, WHITE);
}
