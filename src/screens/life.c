// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// the friends on the beach behind the title and the main menu, staged like a snapshot for both cameras
#include "flow.h"

#include <stddef.h>

#define OWNER (-1)
enum { TO_CAM = -1, TO_SEA = -2 };
enum { ACT_TALK, ACT_DRINK, ACT_SUN, ACT_BALL, ACT_GAZE };

typedef struct {
    s8    sample;         // sample cast index, or OWNER
    float u, v;           // metres right of and seaward from the beach centre, seen from the title camera
    s8    to;             // the member they are turned to, or TO_CAM / TO_SEA
    float open;           // 0 faces that fully, 1 faces the camera: how far the pose is cheated out to us
    u8    act;
    bool  sit;
    u8    group;          // people of one group take turns talking
} Member;

static const Member CAST[] = {
    // a towel at the front left: two sitting, a third who stopped by with a drink
    {4,     -2.75f, -0.70f,  1,       0.42f, ACT_TALK,  true,  0},
    {38,    -1.72f, -0.98f,  0,       0.48f, ACT_TALK,  true,  0},
    {47,    -2.12f,  0.42f,  1,       0.30f, ACT_DRINK, false, 0},
    // the middle: a story being told
    {OWNER,  0.02f,  0.38f,  4,       0.55f, ACT_TALK,  false, 1},
    {16,     0.92f,  0.62f,  3,       0.30f, ACT_TALK,  false, 1},
    {41,     0.52f,  1.55f,  3,       0.25f, ACT_TALK,  false, 1},
    {36,    -0.62f,  1.22f,  3,       0.18f, ACT_DRINK, false, 1},
    // two with a beach ball on the right
    {11,     2.18f,  0.95f,  8,       0.28f, ACT_BALL,  false, 2},
    {14,     3.70f,  1.50f,  7,       0.34f, ACT_BALL,  false, 2},
    // under the umbrella behind them
    {23,     3.26f,  3.35f,  TO_CAM,  0.0f,  ACT_SUN,   true,  3},
    // down by the water, a couple watching the bay
    {2,     -3.05f,  5.45f,  TO_SEA,  0.0f,  ACT_GAZE,  false, 4},
    {12,    -2.52f,  5.70f,  TO_SEA,  0.0f,  ACT_GAZE,  false, 4},
};
#define NCAST ARRAY_LEN(CAST)
#define NGROUP 5
#define BALL_A 7
#define BALL_B 8

typedef struct {
    const Peb* peb;
    Peb   own;            // a copy when the cast member wears something for the beach
    V3    pos;
    float yaw, hip;
    float now_yaw;
    PebPose pose;
    int   shadow;
} Person;

static Person s_p[NCAST];
static int s_gfirst[NGROUP], s_gcount[NGROUP];
static bool s_ready;
static Mesh *s_umbrella, *s_towel, *s_ball, *s_cup;
static V3 s_beach, s_sea, s_side;
static V3 s_umb_pos, s_towel_pos;
static int s_umb_shadow;
static float s_cheer_t = -100;
static float s_ball_clock, s_ball_last = -1, s_ball_spin;
static V3 s_ball_pos;

// ---------------------------------------------------------------- props

static void ptri(V3 a, V3 b, V3 c, V3 na, V3 nb, V3 nc, GXColor col, V3 want) {
    V3 n = v3_cross(v3_sub(b, a), v3_sub(c, a));
    if (v3_dot(n, want) < 0) { V3 t = b; b = c; c = t; t = nb; nb = nc; nc = t; }
    u16 i0 = mb_vert(a, na, col), i1 = mb_vert(b, nb, col), i2 = mb_vert(c, nc, col);
    mb_tri(i0, i1, i2);
}

static void build_props(void) {
    Mtx m;
    // beach umbrella: ten panels that curve from the crown to a rim dipping between the ribs
    mb_begin(0);
    mtx_trs(m, v3(0, -0.3f, 0), 0, v3(0.022f, 2.16f, 0.022f));
    mb_cylinder(m, 8, true, rgb(238, 236, 230));
    enum { SEG = 10 };
    V3 apex = v3(0, 1.9f, 0);
    for (int i = 0; i < SEG; i++) {
        GXColor c = (i & 1) ? rgb(246, 243, 236) : rgb(46, 104, 156), in = color_scale(c, 0.72f);
        V3 ring[2][3];
        for (int k = 0; k < 3; k++) {
            float a = TAU_F * (i + k * 0.5f) / SEG, dip = k == 1 ? 0.96f : 1.0f;
            ring[0][k] = v3(sinf(a) * 0.62f, 1.76f, cosf(a) * 0.62f);
            ring[1][k] = v3(sinf(a) * 1.12f * dip, 1.44f + (k == 1 ? 0.03f : 0), cosf(a) * 1.12f * dip);
        }
        for (int k = 0; k < 2; k++) {
            V3 up = v3(ring[0][k].x * 0.6f, 1, ring[0][k].z * 0.6f), dn = v3(0, -1, 0);
            V3 n0 = v3_norm(up), n1 = v3_norm(v3(ring[1][k].x * 0.8f, 1, ring[1][k].z * 0.8f)), top = v3(0, 1, 0);
            ptri(apex, ring[0][k], ring[0][k + 1], top, n0, n0, c, up);
            ptri(ring[0][k], ring[1][k], ring[1][k + 1], n0, n1, n1, c, up);
            ptri(ring[0][k], ring[1][k + 1], ring[0][k + 1], n0, n1, n0, c, up);
            ptri(apex, ring[1][k], ring[1][k + 1], dn, dn, dn, in, dn);
        }
    }
    s_umbrella = mb_end();

    // a woven towel, two broad stripes near its ends
    mb_begin(0);
    mb_rounded_box(NULL, v3(1.75f, 0.022f, 0.92f), 0.01f, 2, rgb(206, 92, 72));
    for (int s = -1; s <= 1; s += 2) {
        mtx_trs(m, v3(s * 0.6f, 0.003f, 0), 0, v3(1, 1, 1));
        mb_rounded_box(m, v3(0.16f, 0.022f, 0.921f), 0.01f, 2, rgb(248, 243, 232));
        mtx_trs(m, v3(s * 0.42f, 0.003f, 0), 0, v3(1, 1, 1));
        mb_rounded_box(m, v3(0.05f, 0.022f, 0.921f), 0.01f, 2, rgb(248, 243, 232));
    }
    s_towel = mb_end();

    // beach ball with colored gores
    mb_begin(0);
    static const u32 gores[6] = {0xf7f6f2, 0x2f7fc4, 0xf7f6f2, 0xefbf3c, 0xf7f6f2, 0xd9574a};
    enum { LON = 24, LAT = 14 };
    for (int j = 0; j < LAT; j++)
        for (int i = 0; i < LON; i++) {
            float t0 = PI_F * j / LAT, t1 = PI_F * (j + 1) / LAT, p0 = TAU_F * i / LON, p1 = TAU_F * (i + 1) / LON;
            V3 a = v3(sinf(t0) * cosf(p0), cosf(t0), sinf(t0) * sinf(p0)), b = v3(sinf(t1) * cosf(p0), cosf(t1), sinf(t1) * sinf(p0));
            V3 c = v3(sinf(t1) * cosf(p1), cosf(t1), sinf(t1) * sinf(p1)), d = v3(sinf(t0) * cosf(p1), cosf(t0), sinf(t0) * sinf(p1));
            GXColor col = j == 0 || j == LAT - 1 ? hexc(gores[0]) : hexc(gores[(i / 4) % 6]);
            V3 mid = v3_norm(v3_add(v3_add(a, b), v3_add(c, d)));
            if (j < LAT - 1) ptri(a, b, c, a, b, c, col, mid);
            if (j > 0) ptri(a, c, d, a, c, d, col, mid);
        }
    s_ball = mb_end();

    // a tall drink with a straw
    mb_begin(0);
    mtx_trs(m, v3(0, -0.045f, 0), 0, v3(0.026f, 0.085f, 0.026f));
    mb_cylinder(m, 12, true, rgb(236, 142, 62));
    mtx_trs(m, v3(0, 0.03f, 0), 0, v3(0.0275f, 0.018f, 0.0275f));
    mb_cylinder(m, 12, true, rgb(250, 246, 238));
    mtx_trs_local(m, v3(0.004f, 0.03f, 0.006f), v3(0.2f, 0.6f, 0), v3(0.0042f, 0.075f, 0.0042f));
    mb_cylinder(m, 6, true, rgb(206, 72, 66));
    s_cup = mb_end();
}

// ---------------------------------------------------------------- staging

static V3 beach_at(float u, float v) {
    V3 p = v3_add(s_beach, v3_add(v3_scale(s_side, u), v3_scale(s_sea, v)));
    p.y = world_island_height(p.x, p.z);
    return p;
}

static float yaw_to(V3 from, V3 to) { return atan2f(to.x - from.x, to.z - from.z); }

static void init(void) {
    if (s_ready) return;
    s_ready = true;
    s_beach = world_spot(SPOT_BEACH);
    // the camera looks across the lagoon: a quarter turn left of the clearing's facing (the bay)
    float yaw = world_spot_yaw(SPOT_BEACH) + 1.3f;
    s_sea = v3(sinf(yaw), 0, cosf(yaw));
    s_side = v3(-s_sea.z, 0, s_sea.x);
    build_props();
    V3 cam = beach_at(0.5f, -6.4f);
    for (int i = 0; i < NCAST; i++) s_p[i].pos = beach_at(CAST[i].u, CAST[i].v);
    for (int i = 0; i < NCAST; i++) {
        const Member* c = &CAST[i];
        Person* p = &s_p[i];
        p->own = c->sample == OWNER ? *peb_owner() : *peb_sample(c->sample);
        if (c->act == ACT_SUN) p->own.glasses = PEB_GLASSES - 1;
        p->peb = &p->own;
        p->hip = peb_hip_height(p->peb);
        float to_cam = yaw_to(p->pos, cam), y = c->to == TO_CAM ? to_cam : c->to == TO_SEA ? yaw : yaw_to(p->pos, s_p[c->to].pos);
        p->yaw = y + wrap_pi(to_cam - y) * c->open;
        if (s_gcount[c->group]++ == 0) s_gfirst[c->group] = i;
    }
    s_umb_pos = beach_at(3.70f, 3.75f);
    s_towel_pos = beach_at(-2.25f, -0.86f);
}

V3 life_beach_center(void) { init(); return s_beach; }
V3 life_sea_dir(void) { init(); return s_sea; }
void life_cheer(void) { s_cheer_t = app_time(); }

static float hash_f(u32 a, u32 b) {
    u32 h = a * 0x9e3779b1u ^ (b * 0x85ebca6bu + 0x7f4a7c15u);
    h ^= h >> 15; h *= 0x2c1b3c6du; h ^= h >> 12;
    return (h & 0xffff) / 65535.0f;
}

// smooth noise in -1..1, so no gesture ever repeats on a beat
static float drift(u32 seed, float t) {
    int k = (int)floorf(t);
    float f = t - k;
    return lerpf(hash_f(seed, k), hash_f(seed, k + 1), f * f * (3 - 2 * f)) * 2 - 1;
}

static void look_at(const Person* p, V3 at, PebPose* o) {
    float a = wrap_pi(yaw_to(p->pos, at) - p->now_yaw), d = v3_dist_xz(p->pos, at);
    o->look_x = clampf(a / 0.9f, -1, 1);
    o->look_y = clampf((at.y - p->pos.y - (p->hip + 0.45f)) / maxf(d, 0.5f), -0.7f, 0.7f);
    if (o->look_x == 0 && o->look_y == 0) o->look_x = 0.01f;
}

static V3 head_of(int i) { return v3_add(s_p[i].pos, v3(0, CAST[i].sit ? 0.55f : s_p[i].hip + 0.45f, 0)); }

static void hands(PebPose* o, int i, V3 at, float w) { o->hand_at[i] = at; o->hand_w[i] = saturate(w); }

// whoever has the word talks with their hands, the others watch, and every few turns ends in a laugh
static void converse(int i, float t, PebPose* o) {
    int g = CAST[i].group, n = s_gcount[g];
    float len = 3.4f + 0.45f * g, x = t / len + g * 0.37f;
    int turn = (int)floorf(x);
    float ph = x - turn;
    int who = s_gfirst[g] + (int)(hash_f(turn, 7 + g) * 0.999f * n);
    float laugh = hash_f(turn, 31 + g) < 0.45f ? window(ph, 0.70f + 0.05f * hash_f(i, turn), 0.76f + 0.05f * hash_f(i, turn), 0.94f, 1.0f) : 0;
    if (who == i) {
        float w = window(ph, 0.04f, 0.14f, 0.66f, 0.8f), b = t * (1.7f + 0.3f * hash_f(i, 3));
        float style = hash_f(turn, 57 + g);
        // sitting people keep one hand down and talk with the other
        float up = CAST[i].sit ? 0.1f : 0.0f;
        V3 r = v3(-0.15f + 0.05f * drift(i * 7 + 1, b), 0.15f + up + 0.05f * drift(i * 7 + 2, b * 1.3f), 0.2f + 0.03f * drift(i * 7 + 3, b));
        V3 l = v3(0.15f + 0.05f * drift(i * 7 + 4, b), 0.14f + up + 0.05f * drift(i * 7 + 5, b * 1.2f), 0.2f + 0.03f * drift(i * 7 + 6, b));
        bool cup = CAST[i].act == ACT_DRINK;
        if (!cup && (style < 0.7f || CAST[i].sit)) hands(o, 0, r, w);
        if (!CAST[i].sit && (style > 0.35f || cup)) hands(o, 1, l, w);
        o->face = ph > 0.16f && ph < 0.42f ? FACE_HAPPY : FACE_AUTO;
        int near = s_gfirst[g] + (who - s_gfirst[g] + 1 + (int)(ph * 1.99f)) % n;
        look_at(&s_p[i], head_of(near), o);
    } else {
        look_at(&s_p[i], head_of(who), o);
        o->face = ph > 0.3f + 0.3f * hash_f(i, 11) ? FACE_HAPPY : FACE_AUTO;
    }
    if (laugh > 0.05f) {
        o->face = FACE_GRIN;
        o->lean = -0.07f * laugh;
        o->squash = 0.012f * laugh * sinf(t * (17 + 3 * hash_f(i, 5)));
    }
}

// one toss: caught at 0, held, thrown at HOLD, in the air for FLY; the partner runs half a cycle later
#define HOLD 1.7f
#define FLY 1.05f
#define CYCLE (2 * (HOLD + FLY))

static V3 toss_hands(float s) {
    const V3 reach = v3(0, 0.25f, 0.25f), chest = v3(0, 0.12f, 0.19f), low = v3(0, -0.02f, 0.17f), give = v3(0, 0.33f, 0.23f), idle = v3(0, 0.0f, 0.1f);
    if (s < 0.28f) return v3_lerp(reach, v3(0, 0.05f, 0.17f), ease_out_cubic(s / 0.28f));
    if (s < 0.8f) return v3_lerp(v3(0, 0.05f, 0.17f), chest, ease_in_out((s - 0.28f) / 0.52f));
    if (s < HOLD - 0.4f) return chest;
    if (s < HOLD - 0.12f) return v3_lerp(chest, low, ease_in_out((s - HOLD + 0.4f) / 0.28f));
    if (s < HOLD) return v3_lerp(low, give, ease_in_cubic((s - HOLD + 0.12f) / 0.12f));
    if (s < HOLD + 0.6f) return v3_lerp(give, idle, ease_in_out((s - HOLD) / 0.6f));
    if (s < CYCLE - 0.55f) return idle;
    return v3_lerp(idle, reach, ease_in_out((s - CYCLE + 0.55f) / 0.4f));
}

static V3 body_point(const Person* p, V3 l) {
    float c = cosf(p->now_yaw), s = sinf(p->now_yaw);
    return v3(p->pos.x + l.x * c + l.z * s, p->pos.y + p->hip + l.y, p->pos.z - l.x * s + l.z * c);
}

#define BALL_R 0.14f
static float toss_s(int who) { return fmodf(s_ball_clock + (who == BALL_B ? HOLD + FLY : 0), CYCLE); }
static V3 ball_in(int who, float s) { return body_point(&s_p[who], v3_add(toss_hands(s), v3(0, 0.0f, BALL_R * 0.55f))); }
static bool has_ball(int who) { return toss_s(who) < HOLD; }

static void ball_player(int i, float cheer, PebPose* o) {
    float s = toss_s(i), spread = has_ball(i) ? BALL_R * 0.82f : lerpf(0.21f, 0.15f, smoothstep(CYCLE - 0.55f, CYCLE - 0.1f, s));
    V3 h = toss_hands(s);
    if (has_ball(i)) h = v3_lerp(h, v3(0, 0.4f, 0.09f), cheer);
    for (int k = 0; k < 2; k++) hands(o, k, v3((k ? spread : -spread), h.y, h.z), 1);
    o->squash = -0.05f * window(s, HOLD - 0.4f, HOLD - 0.15f, HOLD - 0.08f, HOLD) - 0.05f * window(s, 0.0f, 0.1f, 0.14f, 0.4f);
    o->face = window(s, 0, 0.1f, 0.9f, 1.0f) > 0.5f || s > CYCLE - 0.4f ? FACE_HAPPY : FACE_AUTO;
    look_at(&s_p[i], has_ball(i) ? head_of(i == BALL_A ? BALL_B : BALL_A) : s_ball_pos, o);
}

static void move_ball(float t) {
    float dt = s_ball_last < 0 ? 0 : clampf(t - s_ball_last, 0, 0.1f);
    s_ball_last = t;
    // whoever holds it while everyone cheers keeps it over their head
    float since = t - s_cheer_t;
    bool held = has_ball(BALL_A) || has_ball(BALL_B);
    if (!(since > 0 && since < 1.9f && held)) s_ball_clock += dt;
    int from = has_ball(BALL_A) || (!has_ball(BALL_B) && toss_s(BALL_A) < HOLD + FLY) ? BALL_A : BALL_B;
    float s = toss_s(from);
    if (s < HOLD) {
        V3 p = ball_in(from, s), up = body_point(&s_p[from], v3(0, 0.4f, 0.09f + BALL_R * 0.3f));
        s_ball_pos = v3_lerp(p, up, window(since, 0.05f, 0.25f, 1.55f, 1.85f));
        return;
    }
    float k = (s - HOLD) / FLY, arc = 0.5f + 0.4f * hash_f((u32)(s_ball_clock / (HOLD + FLY)), 91);
    V3 a = ball_in(from, HOLD), b = ball_in(from == BALL_A ? BALL_B : BALL_A, 0);
    s_ball_pos = v3_lerp(a, b, k);
    s_ball_pos.y += arc * 4 * k * (1 - k);
    s_ball_spin += dt * 4.0f;
}

static void pose_all(void) {
    float t = app_time();
    V3 cam = beach_at(0.5f, -6.4f);
    for (int i = 0; i < NCAST; i++) {
        const Member* c = &CAST[i];
        Person* p = &s_p[i];
        PebPose* o = &p->pose;
        pose_reset(o);
        o->anim = c->sit ? PEB_SIT : PEB_IDLE;
        o->t = t * (0.92f + 0.16f * hash_f(i, 1)) + i * 1.73f;
        // the same moment for everyone, each a breath apart
        float since = t - s_cheer_t - 0.16f * hash_f(i, 2), dur = 1.55f + 0.5f * hash_f(i, 4);
        float cheer = window(since, 0, 0.18f, dur - 0.3f, dur);
        p->now_yaw = p->yaw + 0.05f * drift(i * 13 + 5, t * 0.3f);
        if (!c->sit) p->now_yaw += wrap_pi(yaw_to(p->pos, cam) - p->yaw) * cheer * (c->act == ACT_BALL ? 0.4f : 0.9f);
        switch (c->act) {
            case ACT_TALK: converse(i, t, o); break;
            case ACT_DRINK: {
                converse(i, t, o);
                float sip = fmodf(t + i * 3.1f, 8.3f + i * 0.4f), w = window(sip, 0.0f, 0.45f, 1.15f, 1.6f);
                hands(o, 0, v3_lerp(v3(-0.12f, 0.11f + 0.008f * drift(i, t), 0.17f), v3(-0.045f, 0.33f, 0.165f), w), 1);
                if (w > 0.5f) o->face = FACE_AUTO;
                break;
            }
            case ACT_SUN:
                // leaning back on both hands, face to the sun
                o->lean = -0.52f + 0.012f * sinf(t * 1.1f);
                hands(o, 0, v3(-0.2f, 0.06f, -0.235f), 1);
                hands(o, 1, v3(0.2f, 0.06f, -0.235f), 1);
                o->face = FACE_HAPPY;
                break;
            case ACT_BALL: ball_player(i, cheer, o); break;
            case ACT_GAZE:
                if (i == NCAST - 2) {
                    // points something out to her now and then
                    float w = window(fmodf(t, 11.7f), 2.0f, 2.6f, 4.9f, 5.5f);
                    hands(o, 0, v3(-0.17f + 0.01f * drift(3, t * 2), 0.27f, 0.25f), w);
                }
                break;
        }
        if (cheer <= 0.02f) continue;
        o->face = FACE_GRIN;
        if (c->act == ACT_BALL && has_ball(i)) { o->squash = 0.05f * cheer * fabsf(sinf(since * 6)); continue; }
        o->look_x = o->look_y = 0;
        bool cup = c->act == ACT_DRINK;
        if (c->sit || cup) {
            // arms up from where they are; a drink goes up like a toast
            float bob = 0.03f * sinf(since * 11 + i);
            o->lean *= 1 - cheer;
            hands(o, 0, v3_lerp(o->hand_w[0] > 0 ? o->hand_at[0] : v3(-0.16f, 0.12f, 0.16f), v3(-0.25f, 0.46f + bob, 0.04f), cheer), maxf(o->hand_w[0], cheer));
            hands(o, 1, v3_lerp(o->hand_w[1] > 0 ? o->hand_at[1] : v3(0.16f, 0.12f, 0.16f), v3(0.26f, 0.45f - bob, 0.03f), cheer), maxf(o->hand_w[1], cheer));
            o->squash = 0.04f * cheer * fabsf(sinf(since * 6 + i));
        } else {
            // hopping with both arms thrown up in a wide v, each at their own beat
            o->anim = PEB_CHEER;
            o->t = since * (0.92f + 0.2f * hash_f(i, 6)) + hash_f(i, 8) * 0.3f;
            float pump = 0.025f * sinf(since * 12 + i * 1.9f);
            for (int k = 0; k < 2; k++) hands(o, k, v3((k ? 0.26f : -0.26f) + pump, 0.46f + (k ? pump : -pump), 0.02f), cheer);
            o->lean = 0;
        }
    }
    move_ball(t);
}

static void place(const Person* p, Mtx m) { mtx_trs(m, p->pos, p->now_yaw, v3(1, 1, 1)); }

// true shadows for the people nearest the camera and the umbrella. call before the scene's camera is set
void life_cast_shadows(void) {
    init();
    pose_all();
    for (int i = 0; i < NCAST; i++) s_p[i].shadow = -1;
    Mtx m;
    for (int i = 0; i < NCAST && i < GFX_SHADOW_SLOTS - 1; i++) {
        Person* p = &s_p[i];
        place(p, m);
        p->shadow = gfx_shadow_begin(v3_add(p->pos, v3(0, CAST[i].sit ? 0.36f : 0.6f, 0)), CAST[i].sit ? 0.62f : 0.8f);
        if (p->shadow < 0) break;
        peb_draw_lod(p->peb, &p->pose, m, 2);   // an outline needs no faces or fingers
        gfx_shadow_end();
    }
    s_umb_shadow = gfx_shadow_begin(v3_add(s_umb_pos, v3(0, 1.1f, 0)), 1.65f);
    if (s_umb_shadow >= 0) {
        mtx_trs_local(m, s_umb_pos, v3(0.1f, 0.4f, 0.12f), v3(1, 1, 1));
        gfx_draw(s_umbrella, m, WHITE);
        gfx_shadow_end();
    }
}

void life_draw(void) {
    init();
    const Camera* cam = gfx_current_camera();
    Mtx m;
    mtx_trs(m, v3_add(s_towel_pos, v3(0, 0.02f, 0)), atan2f(s_side.x, s_side.z) + PI_F * 0.5f - 0.22f, v3(1, 1, 1));
    gfx_draw(s_towel, m, WHITE);
    mtx_trs_local(m, s_umb_pos, v3(0.1f, 0.4f, 0.12f), v3(1, 1, 1));
    gfx_draw(s_umbrella, m, WHITE);
    gfx_shadow_cast(s_umb_shadow, s_umb_pos.y, 0.42f);

    for (int i = 0; i < NCAST; i++) {
        Person* p = &s_p[i];
        float gy = p->pos.y + (CAST[i].sit && CAST[i].group == 0 ? 0.03f : 0);
        if (p->shadow >= 0) gfx_shadow_cast(p->shadow, gy, 0.46f);
        gfx_shadow_blob(v3(p->pos.x, gy, p->pos.z), CAST[i].sit ? 0.34f : 0.27f, p->shadow >= 0 ? 0.34f : 0.5f);
    }
    for (int i = 0; i < NCAST; i++) {
        Person* p = &s_p[i];
        float sx, sy;
        if (!gfx_project(v3_add(p->pos, v3(0, 0.5f, 0)), &sx, &sy) || sx < -120 || sx > UI_W + 120) continue;
        place(p, m);
        // the picture every player sees first: full detail for everyone standing near
        peb_draw_lod(p->peb, &p->pose, m, v3_dist(p->pos, cam->eye) < (UI_W > 700 ? 7.9f : 10.1f) ? 0 : 1);
        V3 h;
        if (CAST[i].act == ACT_DRINK && peb_hand_world(p->peb, p->pos, 0, &h)) {
            mtx_trs(m, v3(h.x, h.y + 0.02f, h.z), p->now_yaw, v3(1, 1, 1));
            gfx_draw(s_cup, m, WHITE);
        }
    }
    mtx_trs_local(m, s_ball_pos, v3(s_ball_spin, 0.6f, s_ball_spin * 0.7f), v3(BALL_R, BALL_R, BALL_R));
    gfx_draw(s_ball, m, WHITE);
    float up = s_ball_pos.y - s_beach.y;
    gfx_shadow_blob(v3(s_ball_pos.x, s_beach.y, s_ball_pos.z), 0.13f + 0.05f * up, 0.4f * saturate(1.3f - 0.5f * up));
}

// ---------------------------------------------------------------- menu backdrop

// the beach gang from the land side, shifted so they sit in the right half of the frame
void life_menu_camera(Camera* c, float t) {
    init();
    float sway = 0.12f * sinf(t * 0.05f);
    V3 back = v3(-(s_sea.x * cosf(sway) - s_side.x * sinf(sway)), 0, -(s_sea.z * cosf(sway) - s_side.z * sinf(sway)));
    // everyone stays clear of the bars and inside the frame; 4:3 has less room, so it steps back
    V3 focus = v3_add(s_beach, v3_add(v3_scale(s_side, 0.9f), v3_scale(s_sea, 0.9f)));
    c->eye = v3_add(focus, v3_add(v3_scale(back, UI_W > 700 ? 8.8f : 11.5f), v3(0, 2.4f, 0)));
    c->target = v3_add(focus, v3_add(v3_scale(s_side, -2.45f), v3(0, 1.5f, 0)));
    c->eye.y = maxf(c->eye.y, world_island_height(c->eye.x, c->eye.z) + 1.4f);
    c->up = v3(0, 1, 0);
    c->fovy = 42;
    c->znear = 0.2f;
    c->zfar = 500;
}

// where on the island a game is played, and in what light. the drums get dusk: night leaves faces black
typedef struct { char id[8]; TimeOfDay time; V3 eye, target; } Venue;
static const Venue VENUES[] = {
    {"paint",  TIME_DAY,     {-15, 9.5f, 14},     {-40, 4.5f, 4}},
    {"bumper", TIME_DAY,     {61, 8, 2},          {10, 11, 6}},
    {"toss",   TIME_GOLDEN,  {60, 5.2f, 46},      {84, 4.2f, 36}},
    {"glide",  TIME_DAY,     {92, 30, 10},        {-6, 14, -8}},
    {"spot",   TIME_DAY,     {-18, 8.5f, 17},     {-46, 5, -2}},
    {"puck",   TIME_DAY,     {79, 6.5f, 45},      {60, 7, 26}},
    {"skiff",  TIME_SUNSET,  {30, 5, 22},         {56, 7, -20}},
    {"bocce",  TIME_GOLDEN,  {-3, 3.6f, 36},      {6, 5, 4}},
    {"reel",   TIME_MORNING, {74, 5, 43.5f},      {92, 4, 22}},
    {"rapids", TIME_DAY,     {20, 9, 4},          {0, 12, -15}},
    {"beat",   TIME_SUNSET,  {-6, 3.6f, 35},      {10, 5, 8}},
};

static const Venue* venue(void) {
    const char* id = flow_game()->id;
    for (int i = 0; i < ARRAY_LEN(VENUES); i++) if (!strcmp(VENUES[i].id, id)) return &VENUES[i];
    return &VENUES[0];
}

TimeOfDay venue_time(void) { return venue()->time; }

static float s_venue_push;
void venue_push(float k) { s_venue_push = k; }

// postcard drifts over real landmarks for the screens whose ui covers most of the frame
static void backdrop_camera(Camera* c, float t) {
    bool pier = !strcmp(app_scene()->name, "players") || !strcmp(app_scene()->name, "standings");
    float sway = sinf(t * 0.035f);
    if (!strcmp(app_scene()->name, "intro")) {
        // the place the next game is played at, a slow step closer
        const Venue* v = venue();
        V3 d = v3_sub(v->target, v->eye), side = v3_norm(v3(-d.z, 0, d.x));
        float in = 0.1f * ease_out_cubic(saturate(app_scene_time() / 2.5f)) + 0.22f * s_venue_push;
        c->eye = v3_add(v3_add(v->eye, v3_scale(d, in - 0.1f)), v3_scale(side, sway * 1.2f));
        c->target = v3_add(v->target, v3_scale(side, sway * 0.6f));
    } else if (pier) {
        // from the end of the pier, past its flagpole and lamps, back over the beach to the mountain and its waterfall
        V3 p = world_spot(SPOT_PIER_END);
        c->eye = v3(p.x + 6, p.y + 4.5f, p.z + sway * 5);
        c->target = v3(p.x - 40, p.y + 9, p.z - 6 + sway * 8);
    } else {
        // over the lagoon toward the waterfall, the beach on the left
        V3 b = world_spot(SPOT_BAY);
        c->eye = v3(b.x + 21, 8 + sway * 1.5f, b.z + sway * 7);
        // the two tall panels leave a strip at the top: aim higher, or the waterfall ends in a stub there
        bool tall = !strcmp(app_scene()->name, "options") || !strcmp(app_scene()->name, "records");
        c->target = v3(b.x - 30, tall ? 15 : 11, b.z + 4 + sway * 6);
    }
    c->eye.y = maxf(c->eye.y, world_island_height(c->eye.x, c->eye.z) + 2);
    c->up = v3(0, 1, 0);
    c->fovy = 50;
    c->znear = 0.3f;
    c->zfar = 600;
}

void ui_backdrop(float shade) {
    Camera c;
    backdrop_camera(&c, app_time());
    gfx_camera(&c);
    world_draw_sky();
    world_draw_island();
    world_draw_sea(0);
    fx_draw();
    d2_begin();
    if (shade > 0) d2_rect_grad(0, 0, UI_W, UI_H, rgba(8, 18, 36, (u8)(70 * shade)), rgba(8, 18, 36, (u8)(150 * shade)));
}
