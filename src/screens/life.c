// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// island life: sample-cast pebs hanging out in little groups around the island,
// plus a few beach props. the title and main menu frame the beach group; the wide
// backdrop of the other screens sees the island. they cheer when the player picks something.
#include "flow.h"

typedef struct {
    int     sample;
    V3      pos;
    float   yaw;
    PebAnim anim;
    float   phase;
    int     face_to;     // -1 = toward the camera, -2 = keep yaw, else another member
    bool    cheery;      // cheers every few seconds on its own
} Hang;

#define MAX_HANG 24
static Hang s_h[MAX_HANG];
static int s_n;
static bool s_ready;
static Mesh *s_umbrella, *s_towel, *s_ball;
static V3 s_beach, s_sea, s_side;
static V3 s_umb_pos, s_towel_pos, s_ball_pos;
static float s_cheer_t = -100;

static void ptri(V3 a, V3 b, V3 c, V3 na, V3 nb, V3 nc, GXColor col, V3 want) {
    V3 n = v3_cross(v3_sub(b, a), v3_sub(c, a));
    if (v3_dot(n, want) < 0) { V3 t = b; b = c; c = t; t = nb; nb = nc; nc = t; }
    u16 i0 = mb_vert(a, na, col), i1 = mb_vert(b, nb, col), i2 = mb_vert(c, nc, col);
    mb_tri(i0, i1, i2);
}

static void build_props(void) {
    // striped beach umbrella
    mb_begin(0);
    Mtx m;
    mtx_trs(m, v3(0, 0, 0), 0, v3(0.035f, 2.0f, 0.035f));
    mb_cylinder(m, 8, true, rgb(250, 250, 246));
    int seg = 12;
    V3 apex = v3(0, 2.28f, 0);
    for (int i = 0; i < seg; i++) {
        float a0 = TAU_F * i / seg, a1 = TAU_F * (i + 1) / seg;
        V3 r0 = v3(sinf(a0) * 1.3f, 1.86f, cosf(a0) * 1.3f), r1 = v3(sinf(a1) * 1.3f, 1.86f, cosf(a1) * 1.3f);
        GXColor c = (i & 1) ? rgb(250, 250, 246) : rgb(26, 120, 196);
        V3 n = v3_norm(v3_cross(v3_sub(r0, apex), v3_sub(r1, apex)));
        if (n.y < 0) n = v3_scale(n, -1);
        ptri(apex, r0, r1, n, n, n, c, n);
        V3 nd = v3_scale(n, -1);
        ptri(apex, r0, r1, nd, nd, nd, color_scale(c, 0.8f), nd);
    }
    s_umbrella = mb_end(0);

    // towel with a stripe
    mb_begin(0);
    mb_rounded_box(NULL, v3(1.0f, 0.04f, 1.7f), 0.02f, 2, rgb(232, 96, 70));
    mtx_trs(m, v3(0, 0.012f, 0.45f), 0, v3(1, 1, 1));
    mb_rounded_box(m, v3(1.01f, 0.04f, 0.22f), 0.02f, 2, rgb(255, 255, 255));
    mtx_trs(m, v3(0, 0.012f, -0.45f), 0, v3(1, 1, 1));
    mb_rounded_box(m, v3(1.01f, 0.04f, 0.22f), 0.02f, 2, rgb(250, 250, 246));
    s_towel = mb_end(0);

    // beach ball with colored gores
    mb_begin(0);
    static const u32 gores[6] = {0xffffff, 0x1f7fd0, 0xffffff, 0xf5c22e, 0xffffff, 0x1f7fd0};
    int lon = 18, lat = 10;
    for (int j = 0; j < lat; j++)
        for (int i = 0; i < lon; i++) {
            float t0 = PI_F * j / lat, t1 = PI_F * (j + 1) / lat;
            float p0 = TAU_F * i / lon, p1 = TAU_F * (i + 1) / lon;
            V3 a = v3(sinf(t0) * cosf(p0), cosf(t0), sinf(t0) * sinf(p0));
            V3 b = v3(sinf(t1) * cosf(p0), cosf(t1), sinf(t1) * sinf(p0));
            V3 c = v3(sinf(t1) * cosf(p1), cosf(t1), sinf(t1) * sinf(p1));
            V3 d = v3(sinf(t0) * cosf(p1), cosf(t0), sinf(t0) * sinf(p1));
            GXColor col = hexc(gores[(i / 3) % 6]);
            if (j == 0 || j == lat - 1) col = rgb(255, 255, 255);
            V3 mid = v3_norm(v3_add(v3_add(a, b), v3_add(c, d)));
            if (j > 0) ptri(a, b, c, a, b, c, col, mid);
            if (j < lat - 1) ptri(a, c, d, a, c, d, col, mid);
        }
    s_ball = mb_end(0);
}

static V3 ground_at(float x, float z, float floor_y) {
    return v3(x, maxf(floor_y, world_island_height(x, z)), z);
}

static void add(int sample, V3 p, float yaw, PebAnim anim, int face_to, bool cheery) {
    if (s_n >= MAX_HANG) return;
    Hang* h = &s_h[s_n];
    h->sample = sample;
    h->pos = p;
    h->yaw = yaw;
    h->anim = anim;
    h->phase = s_n * 0.73f;
    h->face_to = face_to;
    h->cheery = cheery;
    s_n++;
}

static V3 beach_at(float u, float v) {
    V3 p = v3_add(s_beach, v3_add(v3_scale(s_side, u), v3_scale(s_sea, v)));
    return ground_at(p.x, p.z, s_beach.y);
}

static void group_ring(int first_sample, int count, int spot, float radius, PebAnim anim, float floor_bias) {
    V3 c = world_spot(spot);
    for (int i = 0; i < count; i++) {
        float a = TAU_F * i / count + spot * 0.7f;
        V3 p = ground_at(c.x + sinf(a) * radius, c.z + cosf(a) * radius, c.y + floor_bias);
        // face the middle of the group, like friends chatting
        float yaw = atan2f(c.x - p.x, c.z - p.z);
        add(first_sample + i, p, yaw, i == 0 ? PEB_WAVE : anim, -2, i == count - 1);
    }
}

static void init(void) {
    if (s_ready) return;
    s_ready = true;
    s_beach = world_spot(SPOT_BEACH);
    // the gang faces a camera on the beach looking across the lagoon to the waterfall and
    // the lighthouse headland: a quarter turn left of the clearing's facing (the bay)
    float yaw = world_spot_yaw(SPOT_BEACH) + 1.3f;
    s_sea = v3(sinf(yaw), 0, cosf(yaw));
    s_side = v3(-s_sea.z, 0, s_sea.x);
    build_props();
    // beach gang, framed by the title and menu cameras from the land side
    add(0, beach_at(-2.3f, 0.7f), 0, PEB_SIT, 1, false);
    add(1, beach_at(-1.1f, 1.5f), 0, PEB_IDLE, 0, false);
    add(2, beach_at(0.15f, 0.35f), 0, PEB_WAVE, -1, false);
    add(3, beach_at(1.35f, 1.25f), 0, PEB_IDLE, -1, true);
    add(4, beach_at(2.45f, 0.15f), 0, PEB_SIT, 2, false);
    add(5, beach_at(3.5f, 1.5f), 0, PEB_IDLE, 6, false);
    add(6, beach_at(4.4f, 0.95f), 0, PEB_IDLE, 5, false);
    add(7, beach_at(-3.5f, 1.9f), 0, PEB_IDLE, -1, false);
    // other hangouts seen in the wide menu shots
    group_ring(8, 4, SPOT_PLAZA, 1.6f, PEB_IDLE, 0);
    group_ring(12, 2, SPOT_HILLTOP, 0.9f, PEB_SIT, 0);
    group_ring(14, 3, SPOT_LIGHTHOUSE, 1.3f, PEB_IDLE, 0);
    V3 pier = world_spot(SPOT_PIER_END);
    add(17, v3(pier.x - 0.7f, pier.y, pier.z), atan2f(pier.x, pier.z), PEB_SIT, -2, false);
    add(18, v3(pier.x + 0.7f, pier.y, pier.z), atan2f(pier.x, pier.z), PEB_SIT, -2, false);
}

V3 life_beach_center(void) { init(); return s_beach; }
V3 life_sea_dir(void) { init(); return s_sea; }
void life_cheer(void) { s_cheer_t = app_time(); }

void life_draw(void) {
    init();
    float t = app_time();
    const Camera* cam = gfx_current_camera();
    Mtx m;
    // props
    mtx_trs(m, s_umb_pos, 0.3f, v3(1, 1, 1));
    gfx_draw(s_umbrella, m, WHITE);
    mtx_trs(m, v3(s_towel_pos.x, s_towel_pos.y + 0.02f, s_towel_pos.z), atan2f(s_sea.x, s_sea.z) + 0.25f, v3(1, 1, 1));
    gfx_draw(s_towel, m, WHITE);
    mtx_trs(m, v3(s_ball_pos.x, s_ball_pos.y + 0.25f, s_ball_pos.z), 0.6f, v3(0.25f, 0.25f, 0.25f));
    gfx_draw(s_ball, m, WHITE);
    gfx_shadow_blob(s_ball_pos, 0.28f, 0.45f);

    for (int i = 0; i < s_n; i++) {
        Hang* h = &s_h[i];
        // skip pebs that would be specks or off screen: they cost triangles for nothing
        float sx, sy;
        if (v3_dist(h->pos, cam->eye) > 42) continue;
        if (!gfx_project(v3_add(h->pos, v3(0, 0.5f, 0)), &sx, &sy) || sx < -80 || sx > UI_W + 80 || sy < -80 || sy > UI_H + 120) continue;
        const Peb* p = peb_sample(h->sample);
        float yaw = h->yaw;
        if (h->face_to == -1) yaw = atan2f(cam->eye.x - h->pos.x, cam->eye.z - h->pos.z);
        else if (h->face_to >= 0) yaw = atan2f(s_h[h->face_to].pos.x - h->pos.x, s_h[h->face_to].pos.z - h->pos.z);
        PebPose pose;
        pose_reset(&pose);
        pose.anim = h->anim;
        pose.t = t + h->phase;
        float since = t - s_cheer_t - h->phase * 0.15f;
        bool cheer = (since > 0 && since < 1.8f) || (h->cheery && fmodf(t + h->phase, 7.0f) < 1.8f);
        if (cheer && h->anim != PEB_SIT) {
            pose.anim = PEB_CHEER;
            pose.t = since > 0 && since < 1.8f ? since : fmodf(t + h->phase, 7.0f);
            pose.face = FACE_HAPPY;
            if (h->face_to != -2) yaw = atan2f(cam->eye.x - h->pos.x, cam->eye.z - h->pos.z);
        }
        if (h->face_to >= 0 && !cheer) {
            // glance at the camera now and then
            float gl = sinf(t * 0.45f + h->phase * 2.0f);
            pose.look_x = gl > 0.6f ? 0.6f : 0;
        }
        mtx_trs(m, h->pos, yaw, v3(1, 1, 1));
        gfx_shadow_blob(h->pos, 0.42f, 0.5f);
        peb_draw_lod(p, &pose, m, peb_lod_for(h->pos));
    }
}

// ---------------------------------------------------------------- menu backdrop

// the beach gang from the land side, shifted so they sit in the right half of the frame
void life_menu_camera(Camera* c, float t) {
    init();
    float sway = 0.12f * sinf(t * 0.05f);
    V3 back = v3(-(s_sea.x * cosf(sway) - s_side.x * sinf(sway)), 0, -(s_sea.z * cosf(sway) - s_side.z * sinf(sway)));
    V3 focus = v3_add(s_beach, v3_add(v3_scale(s_side, 0.9f), v3_scale(s_sea, 0.9f)));
    c->eye = v3_add(focus, v3_add(v3_scale(back, 8.6f), v3(0, 2.3f, 0)));
    c->target = v3_add(focus, v3_add(v3_scale(s_side, -3.1f), v3(0, 1.45f, 0)));
    c->eye.y = maxf(c->eye.y, world_island_height(c->eye.x, c->eye.z) + 1.4f);
    c->up = v3(0, 1, 0);
    c->fovy = 42;
    c->znear = 0.2f;
    c->zfar = 500;
}

// postcard drifts over real landmarks for the screens whose ui covers most of the frame
static void backdrop_camera(Camera* c, float t) {
    bool pier = !strcmp(app_scene()->name, "players") || !strcmp(app_scene()->name, "standings");
    float sway = sinf(t * 0.035f);
    if (pier) {
        // from the end of the pier back over the beach to the mountain and its waterfall
        V3 p = world_spot(SPOT_PIER_END);
        c->eye = v3(p.x + 10, p.y + 4.5f, p.z + sway * 5);
        c->target = v3(p.x - 40, p.y + 9, p.z - 6 + sway * 8);
    } else {
        // over the lagoon toward the waterfall, the beach on the left
        V3 b = world_spot(SPOT_BAY);
        c->eye = v3(b.x + 21, 8 + sway * 1.5f, b.z + sway * 7);
        c->target = v3(b.x - 30, 11, b.z + 4 + sway * 6);
    }
    c->eye.y = maxf(c->eye.y, world_island_height(c->eye.x, c->eye.z) + 2);
    c->up = v3(0, 1, 0);
    c->fovy = 50;
    c->znear = 0.3f;
    c->zfar = 600;
}

void ui_backdrop(float shade) {
    init();
    Camera c;
    backdrop_camera(&c, app_time());
    gfx_camera(&c);
    world_draw_sky();
    world_draw_island();
    life_draw();
    world_draw_sea(0);
    fx_draw();
    d2_begin();
    if (shade > 0) d2_rect_grad(0, 0, UI_W, UI_H, rgba(8, 18, 36, (u8)(70 * shade)), rgba(8, 18, 36, (u8)(150 * shade)));
}
