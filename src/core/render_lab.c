// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// mode=render: the same beach scene with real shadows, gloss and glow switched on one at a
// time, at three times of day, so each effect can be judged against the frame without it
#include "app.h"
#include "crowd.h"
#include "draw2d.h"
#include "test.h"
#include "world.h"

#include <stdio.h>

#define HOLD 24   // frames a step is held before its shot

enum { F_SHADOW = 1, F_GLOSS = 2, F_BLOOM = 4, F_JUMP = 8, F_CLOSE = 16 };
typedef struct { const char* name; TimeOfDay time; int flags; } Step;

static const Step STEPS[] = {
    {"day_plain", TIME_DAY, 0},
    {"day_shadows", TIME_DAY, F_SHADOW},
    {"day_gloss", TIME_DAY, F_SHADOW | F_GLOSS},
    {"day_all", TIME_DAY, F_SHADOW | F_GLOSS | F_BLOOM},
    {"day_jump", TIME_DAY, F_SHADOW | F_GLOSS | F_BLOOM | F_JUMP},
    {"day_close", TIME_DAY, F_SHADOW | F_GLOSS | F_BLOOM | F_CLOSE},
    {"golden_plain", TIME_GOLDEN, 0},
    {"golden_all", TIME_GOLDEN, F_SHADOW | F_GLOSS | F_BLOOM},
    {"golden_close", TIME_GOLDEN, F_SHADOW | F_GLOSS | F_BLOOM | F_CLOSE},
    {"night_plain", TIME_NIGHT, 0},
    {"night_all", TIME_NIGHT, F_SHADOW | F_GLOSS | F_BLOOM},
};
#define NSTEPS ARRAY_LEN(STEPS)

#define NPEB 4
static Mesh *s_ball, *s_box, *s_ring;
static int s_step, s_frame;
static V3 s_base;
static float s_yaw;

static void enter(void) {
    mb_begin(0);
    mb_sphere(NULL, 28, 18, WHITE);
    s_ball = mb_end(0);
    mb_begin(0);
    mb_rounded_box(NULL, v3(1.0f, 0.5f, 0.7f), 0.08f, 4, WHITE);
    s_box = mb_end(0);
    mb_begin(0);
    mb_torus(NULL, 0.34f, 0.11f, 28, 14, WHITE);
    s_ring = mb_end(0);
    s_base = world_spot(SPOT_BEACH);
    s_yaw = world_spot_yaw(SPOT_BEACH);
    s_step = 0;
    s_frame = 0;
    world_set_time(STEPS[0].time);
}

static void leave(void) {
    mesh_free(s_ball);
    mesh_free(s_box);
    mesh_free(s_ring);
    gfx_bloom(0);
}

static void update(void) {
    if (++s_frame < HOLD) return;
    if (s_frame == HOLD) { test_shot(STEPS[s_step].name); return; }
    s_frame = 0;
    if (++s_step >= (int)NSTEPS) { s_step = NSTEPS - 1; test_finish(true, NULL); return; }
    if (STEPS[s_step].time != STEPS[s_step - 1].time) {
        test_exempt_frame();
        world_set_time(STEPS[s_step].time);
    }
}

// the cast stands in a shallow arc across the clearing, facing the camera
static V3 peb_pos(int i, int flags) {
    float side = (i - (NPEB - 1) * 0.5f) * 1.15f;
    V3 p = v3(s_base.x + cosf(s_yaw) * side, 0, s_base.z - sinf(s_yaw) * side);
    p.y = world_island_height(p.x, p.z);
    if ((flags & F_JUMP) && i == 1) p.y += 0.7f;
    return p;
}

static void draw_peb_at(int i, int flags, float t) {
    PebPose pose;
    pose_reset(&pose);
    static const PebAnim anims[NPEB] = {PEB_IDLE, PEB_CHEER, PEB_RUN, PEB_WAVE};
    pose.anim = (flags & F_JUMP) && i == 1 ? PEB_JUMP : anims[i];
    pose.t = 0.4f + t;
    pose.speed = 3.0f;
    Mtx m;
    mtx_trs(m, peb_pos(i, flags), s_yaw, v3(1, 1, 1));
    peb_draw(peb_sample(i * 5 + 1), &pose, m);
}

static void draw(void) {
    const Step* st = &STEPS[s_step];
    float t = app_scene_time();
    int flags = st->flags;
    gfx_bloom((flags & F_BLOOM) ? 0.55f : 0);

    int slot[NPEB + 3];
    for (int i = 0; i < NPEB + 3; i++) slot[i] = -1;
    V3 prop[3];
    for (int k = 0; k < 3; k++) {
        float side = (k - 1) * 1.5f;
        prop[k] = v3(s_base.x + cosf(s_yaw) * side + sinf(s_yaw) * 1.9f, 0, s_base.z - sinf(s_yaw) * side + cosf(s_yaw) * 1.9f);
        prop[k].y = world_island_height(prop[k].x, prop[k].z);
    }
    Mtx m;
    if (flags & F_SHADOW) {
        for (int i = 0; i < NPEB; i++) {
            V3 p = peb_pos(i, flags);
            slot[i] = gfx_shadow_begin(v3(p.x, p.y + 0.55f, p.z), 0.8f);
            if (slot[i] >= 0) { draw_peb_at(i, flags, t); gfx_shadow_end(); }
        }
        for (int k = 0; k < 3; k++) {
            slot[NPEB + k] = gfx_shadow_begin(v3(prop[k].x, prop[k].y + 0.4f, prop[k].z), 0.75f);
            if (slot[NPEB + k] < 0) continue;
            if (k == 0) { mtx_trs(m, v3(prop[k].x, prop[k].y + 0.4f, prop[k].z), 0, v3(0.4f, 0.4f, 0.4f)); gfx_draw_soft(s_ball, m, WHITE); }
            if (k == 1) { mtx_trs(m, v3(prop[k].x, prop[k].y + 0.25f, prop[k].z), s_yaw + 0.5f, v3(1, 1, 1)); gfx_draw_soft(s_box, m, WHITE); }
            if (k == 2) { mtx_trs_local(m, v3(prop[k].x, prop[k].y + 0.45f, prop[k].z), v3(1.2f, s_yaw, 0), v3(1, 1, 1)); gfx_draw_soft(s_ring, m, WHITE); }
            gfx_shadow_end();
        }
    }

    Camera c = {{0, 0, 0}, {0, 0, 0}, {0, 1, 0}, 44, 0.2f, 500};
    V3 look = v3(s_base.x, s_base.y + 0.6f, s_base.z);
    float dist = (flags & F_CLOSE) ? 2.3f : 6.2f, height = (flags & F_CLOSE) ? 0.75f : 2.1f;
    if (flags & F_CLOSE) look = v3_add(peb_pos(1, flags), v3(0, 0.8f, 0));
    c.eye = v3(look.x + sinf(s_yaw + 0.25f) * dist, look.y + height, look.z + cosf(s_yaw + 0.25f) * dist);
    c.target = look;
    gfx_camera(&c);
    world_draw_sky();
    world_draw_island();

    for (int i = 0; i < NPEB + 3; i++) {
        V3 p = i < NPEB ? peb_pos(i, 0) : prop[i - NPEB];
        float gy = world_island_height(p.x, p.z);
        if (slot[i] >= 0) gfx_shadow_cast(slot[i], gy, 0.5f);
        else gfx_shadow_blob(v3(p.x, gy, p.z), 0.42f, 0.7f);
    }

    gfx_gloss((flags & F_GLOSS) ? 0.28f : 0);
    for (int i = 0; i < NPEB; i++) draw_peb_at(i, flags, t);
    // three materials: polished ball, lacquered chest, wet ring
    gfx_gloss((flags & F_GLOSS) ? 0.9f : 0);
    mtx_trs(m, v3(prop[0].x, prop[0].y + 0.4f, prop[0].z), 0, v3(0.4f, 0.4f, 0.4f));
    gfx_draw_soft(s_ball, m, rgb(200, 40, 48));
    gfx_gloss((flags & F_GLOSS) ? 0.5f : 0);
    mtx_trs(m, v3(prop[1].x, prop[1].y + 0.25f, prop[1].z), s_yaw + 0.5f, v3(1, 1, 1));
    gfx_draw_soft(s_box, m, rgb(150, 96, 52));
    gfx_gloss((flags & F_GLOSS) ? 0.7f : 0);
    mtx_trs_local(m, v3(prop[2].x, prop[2].y + 0.45f, prop[2].z), v3(1.2f, s_yaw, 0), v3(1, 1, 1));
    gfx_draw(s_ring, m, rgb(250, 190, 40));
    gfx_gloss(0);

    world_draw_sea(0);

    d2_begin();
    char line[96];
    snprintf(line, sizeof line, "%s   shadows %s   gloss %s   glow %s", st->name, (flags & F_SHADOW) ? "on" : "off",
             (flags & F_GLOSS) ? "on" : "off", (flags & F_BLOOM) ? "on" : "off");
    d2_rect(0, UI_H - UI_SAFE_Y - 30, UI_W, 30, rgba(16, 22, 40, 200));
    text_draw(line, UI_SAFE_X, UI_H - UI_SAFE_Y - 15, 16, ALIGN_LEFT, WHITE, NO_OUTLINE);
}

const Scene scene_render_lab = {"render_lab", enter, update, draw, leave};
