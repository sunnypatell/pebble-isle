// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// skiffs on the water: hull physics with momentum and sideslip, the swivel cannon, banking
// cannonballs, drifting mines, splinters and sinking
#include "skiff.h"
#include "../../core/audio.h"
#include "../../core/crowd.h"
#include "../../core/fx.h"
#include "../../core/input.h"
#include "../../core/test.h"

Boat g_boat[MAX_BOATS];
int g_nboats;
int g_flag_right = -1;
Ball g_ball[MAX_BALLS];
Mine g_mine[MAX_MINES];

// a seat's enamel a little weathered, quieter than the hud colors
static GXColor hull_paint(int slot) { return color_lerp(PAINT_COLORS[slot & 3], rgb(120, 110, 100), 0.16f); }

Shell g_shell[MAX_SHELLS];

// per hull type: thrust and turn multipliers, size, hits to sink, paint, reload, turret rate, pivot
typedef struct { float thrust, turn, scl; int hp; GXColor paint; float reload, turret, pivot, shot; } KindDef;
static const KindDef KIND[BK_COUNT] = {
    [BK_SKIFF] = {1.0f, 1.0f, 1.0f, 1, {255, 255, 255, 255}, 0.34f, 13.0f, 0.78f, 1.0f},
    [BK_GUNBUOY] = {0.0f, 0.0f, 0.95f, 1, {178, 52, 44, 255}, 3.4f, 1.4f, 0.0f, 0.62f},
    [BK_DINGHY] = {0.5f, 0.75f, 0.86f, 1, {108, 126, 136, 255}, 3.8f, 2.6f, 0.78f, 0.6f},
    [BK_HUNTER] = {1.0f, 1.05f, 1.0f, 1, {92, 30, 36, 255}, 2.4f, 6.0f, 0.78f, 0.78f},
    [BK_MORTAR] = {0.32f, 0.55f, 1.05f, 1, {122, 98, 64, 255}, 3.0f, 3.0f, 0.2f, 1.0f},
    [BK_SCOUT] = {1.35f, 1.25f, 0.88f, 1, {226, 214, 176, 255}, 2.2f, 8.0f, 0.78f, 0.75f},
    [BK_IRONCLAD] = {0.7f, 0.75f, 1.12f, 2, {72, 76, 82, 255}, 2.0f, 4.0f, 0.78f, 0.8f},
};

float boat_radius(const Boat* b) { return BOAT_R * b->scl; }

// ---- handling
#define SWIM_END 5.6f                 // when a sunk skipper has dived out of the round
#define THRUST    7.4f
#define DRAG_F    1.05f
#define DRAG_Q    0.05f
#define DRAG_L    4.0f
#define TURN      2.8f
#define WAKE_K    9.0f
#define SHOT_HOT  rgb(255, 118, 44)   // iron from the furnace: it lights itself, so it reads at dusk
#define DECK_Y    0.24f
#define PIVOT_Z   0.78f
#define PIVOT_Y   0.40f

typedef struct {
    bool used, floating;
    const Mesh* m;
    const Texture* tx;
    V3 pos, vel, rot, spin;
    float t, life, scale;
    GXColor tint;
} Debris;
static Debris s_deb[MAX_DEBRIS];

#define TRAIL_N 8
static V3 s_trail[MAX_BALLS][TRAIL_N];   // where each ball has just been, newest first

static Mesh *s_m_low, *s_m_paint, *s_m_deck, *s_m_fit, *s_m_lights, *s_m_turret, *s_m_motor, *s_m_flag, *s_m_staff;
static Mesh *s_m_ball, *s_m_mine, *s_m_splinter, *s_m_plank, *s_m_ring, *s_m_buoy, *s_m_barge, *s_m_mortar, *s_m_armor;

float boat_max_speed(void) { return 5.0f; }

static float pan_of(float x) { return clampf(x / (ARENA_HX + 2), -1, 1); }
static float rr(float a, float b) { return rng_range(&g_srng, a, b); }

// ---------------------------------------------------------------- hull geometry

static void hull_profile(float z, float* b, float* sheer, float* keel) {
    float bow = smoothstep(0.15f, 1.32f, z);
    *b = 0.57f * sqrtf(saturate(1 - bow * bow)) * (z < -0.95f ? 0.96f : 1.0f);
    *sheer = 0.44f + 0.16f * powf(bow, 1.6f);
    *keel = -0.24f + 0.18f * smoothstep(0.55f, 1.32f, z);
}

#define HN 16
#define HZ0 (-1.18f)
#define HZ1 1.32f
static float sec_z(int i) { return lerpf(HZ0, HZ1, (float)i / HN); }

// cross-section point j (0 keel .. 6 sheer) on the starboard side
static V3 hull_pt(int i, int j) {
    float z = sec_z(clampi(i, 0, HN)), b, s, k;
    hull_profile(z, &b, &s, &k);
    switch (j) {
        case 0: return v3(0, k, z);
        case 1: return v3(0.48f * b, k * 0.5f - 0.02f, z);
        case 2: return v3(0.86f * b, -0.04f, z);
        case 3: return v3(0.9f * b, 0.0f, z);
        case 4: return v3(0.93f * b, 0.075f, z);
        case 5: return v3(0.985f * b, 0.5f * (0.075f + s), z);
        default: return v3(b, s, z);
    }
}

static V3 hull_nrm(int i, int j) {
    V3 tj = v3_sub(hull_pt(i, clampi(j + 1, 0, 6)), hull_pt(i, clampi(j - 1, 0, 6)));
    V3 ti = v3_sub(hull_pt(i + 1, j), hull_pt(i - 1, j));
    V3 n = v3_norm(v3_cross(ti, tj));
    if (v3_dot(n, v3(1, -0.3f, 0)) < 0) n = v3_scale(n, -1);
    return n;
}

// one colour band of the hull skin between profile points j0..j1, both sides
static void hull_band(int j0, int j1, GXColor col, bool uv) {
    for (int side = -1; side <= 1; side += 2) {
        u16 base = mb_count();
        for (int i = 0; i <= HN; i++)
            for (int j = j0; j <= j1; j++) {
                V3 p = hull_pt(i, j), n = hull_nrm(i, j);
                p.x *= side;
                n.x *= side;
                mb_vert_uv(p, n, col, uv ? p.z * 1.2f : 0, uv ? p.y * 3.0f : 0);
            }
        int nj = j1 - j0 + 1;
        for (int i = 0; i < HN; i++)
            for (int j = 0; j < nj - 1; j++) {
                u16 a = base + i * nj + j, b = a + nj, c = b + 1, d = a + 1;
                V3 pa = hull_pt(i, j0 + j), pb = hull_pt(i + 1, j0 + j), pc = hull_pt(i + 1, j0 + j + 1);
                pa.x *= side;
                pb.x *= side;
                pc.x *= side;
                V3 mid = v3_scale(v3_add(pa, pc), 0.5f);
                sk_quad_out(a, b, c, d, pa, pb, pc, v3(mid.x, mid.y - 0.1f, 0));
            }
    }
}

static void transom_band(int j0, int j1, GXColor col) {
    for (int j = j0; j < j1; j++) {
        V3 r0 = hull_pt(0, j), r1 = hull_pt(0, j + 1);
        V3 l0 = v3(-r0.x, r0.y, r0.z), l1 = v3(-r1.x, r1.y, r1.z);
        V3 n = v3(0, 0, -1);
        u16 a = mb_vert(l0, n, col), b = mb_vert(r0, n, col), c = mb_vert(r1, n, col), d = mb_vert(l1, n, col);
        sk_quad_out(a, b, c, d, l0, r0, r1, n);
    }
}

static void build_hull(void) {
    // below the boot stripe: antifouling and a white boot top, fixed colours
    mb_begin(0);
    hull_band(0, 3, rgb(84, 36, 34), false);
    hull_band(3, 4, rgb(236, 232, 222), false);
    transom_band(0, 3, rgb(84, 36, 34));
    transom_band(3, 4, rgb(236, 232, 222));
    s_m_low = mb_end();

    // topsides and the gunwale cap take the slot paint (white here, tinted at draw)
    mb_begin(0);
    hull_band(4, 6, WHITE, true);
    transom_band(4, 6, WHITE);
    for (int side = -1; side <= 1; side += 2)
        for (int i = 0; i < HN; i++) {
            V3 a = hull_pt(i, 6), b = hull_pt(i + 1, 6);
            V3 p0 = v3(side * (a.x + 0.015f), a.y + 0.035f, a.z), p1 = v3(side * (b.x + 0.015f), b.y + 0.035f, b.z);
            V3 p2 = v3(side * maxf(b.x - 0.085f, 0), b.y + 0.035f, b.z), p3 = v3(side * maxf(a.x - 0.085f, 0), a.y + 0.035f, a.z);
            V3 up = v3(0, 1, 0);
            u16 q0 = mb_vert_uv(p0, up, WHITE, a.z, 0), q1 = mb_vert_uv(p1, up, WHITE, b.z, 0), q2 = mb_vert_uv(p2, up, WHITE, b.z, 0.1f),
                q3 = mb_vert_uv(p3, up, WHITE, a.z, 0.1f);
            sk_quad_out(q0, q1, q2, q3, p0, p1, p2, up);
            // the cap's outer lip
            V3 l0 = v3(p0.x, a.y - 0.01f, a.z), l1 = v3(p1.x, b.y - 0.01f, b.z), on = v3((float)side, 0, 0);
            u16 r0 = mb_vert_uv(l0, on, WHITE, a.z, 0.2f), r1 = mb_vert_uv(l1, on, WHITE, b.z, 0.2f), r2 = mb_vert_uv(p1, on, WHITE, b.z, 0.25f),
                r3 = mb_vert_uv(p0, on, WHITE, a.z, 0.25f);
            sk_quad_out(r0, r1, r2, r3, l0, l1, p1, on);
        }
    {
        V3 st = hull_pt(0, 6);
        sk_box_uv(v3(0, st.y + 0.02f, st.z + 0.03f), v3(st.x * 2 + 0.03f, 0.04f, 0.1f), v3(0, 0, 0), WHITE, 0.6f);
    }
    s_m_paint = mb_end();

    // teak sole, inner bulwarks and the gunwale cap
    mb_begin(0);
    for (int side = -1; side <= 1; side += 2) {
        u16 base = mb_count();
        for (int i = 0; i <= HN; i++) {
            V3 s = hull_pt(i, 6);
            float bi = maxf(s.x - 0.075f, 0);
            V3 top_out = v3(side * (s.x + 0.012f), s.y + 0.03f, s.z), top_in = v3(side * bi, s.y + 0.03f, s.z);
            V3 low_in = v3(side * bi, DECK_Y, s.z);
            mb_vert_uv(top_out, v3(0, 1, 0), WHITE, s.z * 1.4f, 0.1f);
            mb_vert_uv(top_in, v3(0, 1, 0), WHITE, s.z * 1.4f, 0.2f);
            mb_vert_uv(top_in, v3(-side, 0, 0), rgb(226, 222, 212), s.z * 1.4f, 0.3f);
            mb_vert_uv(low_in, v3(-side, 0, 0), rgb(196, 192, 182), s.z * 1.4f, 0.5f);
            mb_vert_uv(v3(side * bi, DECK_Y, s.z), v3(0, 1, 0), rgb(196, 174, 142), s.z * 1.3f, bi * side * 2.2f);
            mb_vert_uv(v3(0, DECK_Y, s.z), v3(0, 1, 0), rgb(196, 174, 142), s.z * 1.3f, 0);
        }
        for (int i = 0; i < HN; i++) {
            u16 a = base + i * 6, b = a + 6;
            V3 pa = hull_pt(i, 6), pb = hull_pt(i + 1, 6);
            V3 up = v3(0, 1, 0);
            sk_quad_out(a + 2, b + 2, b + 3, a + 3, v3(side * (pa.x - 0.075f), pa.y, pa.z), v3(side * (pb.x - 0.075f), pb.y, pb.z),
                     v3(side * (pb.x - 0.075f), DECK_Y, pb.z), v3(-side, 0, 0));
            sk_quad_out(a + 4, b + 4, b + 5, a + 5, v3(side * (pa.x - 0.075f), DECK_Y, pa.z), v3(side * (pb.x - 0.075f), DECK_Y, pb.z),
                     v3(0, DECK_Y, pb.z), up);
        }
    }
    s_m_deck = mb_end();

    // fittings: helm console with screen and wheel, cannon pedestal, cleats, ensign staff
    mb_begin(0);
    Mtx m;
    sk_trs(m, v3(0, DECK_Y + 0.22f, -0.12f), v3(0, 0, 0), v3(1, 1, 1));
    mb_rounded_box(m, v3(0.5f, 0.44f, 0.3f), 0.06f, 1, rgb(226, 226, 222));
    sk_trs(m, v3(0, DECK_Y + 0.5f, -0.03f), v3(-0.5f, 0, 0), v3(1, 1, 1));
    mb_rounded_box(m, v3(0.48f, 0.2f, 0.03f), 0.012f, 1, rgb(38, 52, 62));
    sk_trs(m, v3(0, DECK_Y + 0.36f, -0.29f), v3(PI_F * 0.5f - 0.5f, 0, 0), v3(1, 1, 1));
    mb_torus(m, 0.1f, 0.018f, 10, 3, rgb(34, 34, 36));
    sk_cyl(v3(0, DECK_Y, PIVOT_Z), 0.15f, PIVOT_Y - DECK_Y - 0.02f, 12, rgb(150, 112, 56), true);
    sk_cyl(v3(0, DECK_Y, PIVOT_Z), 0.2f, 0.04f, 12, rgb(120, 90, 48), true);
    for (int s = -1; s <= 1; s += 2) {
        sk_trs(m, v3(s * 0.535f, 0.49f, 0.25f), v3(0, 0, 0), v3(0.04f, 0.035f, 0.14f));
        mb_box(m, rgb(190, 190, 186));
        sk_trs(m, v3(s * 0.535f, 0.49f, -0.85f), v3(0, 0, 0), v3(0.04f, 0.035f, 0.14f));
        mb_box(m, rgb(190, 190, 186));
    }
    // fenders hung over the side
    for (int s = -1; s <= 1; s += 2) {
        sk_trs(m, v3(s * 0.6f, 0.26f, -0.4f), v3(0, 0, 0), v3(0.07f, 0.12f, 0.07f));
        mb_sphere(m, 6, 4, rgb(232, 232, 228));
    }
    s_m_fit = mb_end();
    mb_begin(0);
    sk_cyl(v3(0, 0.48f, 0), 0.015f, 0.72f, 6, rgb(170, 170, 168), true);
    s_m_staff = mb_end();

    // navigation lights: port red, starboard green, a white stern light
    mb_begin(0);
    sk_trs(m, v3(-0.495f, 0.53f, 0.62f), v3(0, 0, 0), v3(0.035f, 0.035f, 0.035f));
    mb_sphere(m, 6, 4, rgb(255, 70, 60));
    sk_trs(m, v3(0.495f, 0.53f, 0.62f), v3(0, 0, 0), v3(0.035f, 0.035f, 0.035f));
    mb_sphere(m, 6, 4, rgb(90, 255, 140));
    s_m_lights = mb_end();

    // the pennant: a swallow-tail flag in the slot colour
    mb_begin(0);
    {
        V3 n = v3(1, 0, 0);
        u16 a = mb_vert(v3(0, 0, 0), n, WHITE), b = mb_vert(v3(0, -0.16f, 0), n, WHITE), c = mb_vert(v3(0, -0.12f, -0.3f), n, WHITE),
            d = mb_vert(v3(0, -0.06f, -0.2f), n, WHITE), e = mb_vert(v3(0, -0.02f, -0.3f), n, WHITE);
        mb_tri(a, b, d);
        mb_tri(b, c, d);
        mb_tri(a, d, e);
    }
    s_m_flag = mb_end();
}

static void build_turret(void) {
    // yoke cheeks and a cast-iron barrel turned from a profile, local origin at the pivot, bore along +z
    mb_begin(0);
    for (int s = -1; s <= 1; s += 2) sk_box(v3(s * 0.12f, 0.06f, 0.0f), v3(0.04f, 0.16f, 0.16f), v3(0, 0, 0), rgb(160, 120, 60));
    sk_box(v3(0, -0.02f, 0), v3(0.28f, 0.04f, 0.18f), v3(0, 0, 0), rgb(150, 112, 56));
    static const float PZ[] = {-0.24f, -0.2f, -0.15f, -0.08f, -0.02f, 0.0f, 0.04f, 0.3f, 0.32f, 0.35f, 0.48f, 0.52f, 0.56f, 0.6f};
    static const float PR[] = {0.0f, 0.05f, 0.08f, 0.105f, 0.11f, 0.122f, 0.108f, 0.094f, 0.104f, 0.09f, 0.082f, 0.096f, 0.1f, 0.07f};
    int np = ARRAY_LEN(PZ), seg = 10;
    Mtx tilt;
    sk_trs(tilt, v3(0, 0.08f, 0), v3(-0.07f, 0, 0), v3(1, 1, 1));
    u16 base = mb_count();
    for (int k = 0; k < np; k++)
        for (int s = 0; s <= seg; s++) {
            float a = (float)s / seg * TAU_F;
            float dr = (k + 1 < np ? PR[k + 1] : PR[k]) - (k > 0 ? PR[k - 1] : PR[k]);
            float dz = (k + 1 < np ? PZ[k + 1] : PZ[k]) - (k > 0 ? PZ[k - 1] : PZ[k]);
            V3 n = v3_norm(v3(cosf(a) * dz, sinf(a) * dz, -dr));
            V3 p = v3(cosf(a) * PR[k], sinf(a) * PR[k], PZ[k]);
            mb_vert(mtx_apply(tilt, p), mtx_apply_dir(tilt, n), rgb(54, 56, 60));
        }
    for (int k = 0; k < np - 1; k++)
        for (int s = 0; s < seg; s++) {
            u16 a = base + k * (seg + 1) + s, b = a + 1, c = a + seg + 1, d = c + 1;
            mb_quad(a, b, d, c);
        }
    // the bore
    Mtx m, w;
    sk_trs(m, v3(0, 0, 0.602f), v3(PI_F * 0.5f, 0, 0), v3(0.05f, 1, 0.05f));
    mtx_mul(w, tilt, m);
    mb_disc(w, 12, rgb(8, 8, 10));
    sk_trs(m, v3(0, 0, -0.27f), v3(0, 0, 0), v3(0.045f, 0.045f, 0.045f));
    mtx_mul(w, tilt, m);
    mb_sphere(w, 8, 6, rgb(54, 56, 60));
    s_m_turret = mb_end();
}

static void build_motor(void) {
    // outboard: cowl, stripe, leg into the water and a cavitation plate; origin at the transom top
    mb_begin(0);
    Mtx m;
    sk_trs(m, v3(0, 0.22f, -0.2f), v3(0, 0, 0), v3(1, 1, 1));
    mb_rounded_box(m, v3(0.3f, 0.32f, 0.38f), 0.09f, 2, rgb(44, 46, 50));
    sk_trs(m, v3(0, 0.2f, -0.2f), v3(0, 0, 0), v3(1, 1, 1));
    mb_rounded_box(m, v3(0.31f, 0.04f, 0.39f), 0.015f, 1, rgb(220, 220, 216));
    sk_box(v3(0, -0.22f, -0.16f), v3(0.08f, 0.62f, 0.14f), v3(0, 0, 0), rgb(52, 54, 58));
    sk_box(v3(0, -0.36f, -0.2f), v3(0.22f, 0.02f, 0.3f), v3(0, 0, 0), rgb(52, 54, 58));
    sk_box(v3(0, 0.02f, -0.06f), v3(0.12f, 0.1f, 0.1f), v3(0, 0, 0), rgb(40, 42, 46));
    s_m_motor = mb_end();
}

static void build_props(void) {
    mb_begin(0);
    Mtx m;
    sk_trs(m, v3(0, 0, 0), v3(0, 0, 0), v3(BALL_R, BALL_R, BALL_R));
    mb_sphere(m, 12, 8, WHITE);
    s_m_ball = mb_end();

    // a squat contact mine: dark sphere, horns, and a lifting eye
    mb_begin(0);
    sk_trs(m, v3(0, 0, 0), v3(0, 0, 0), v3(MINE_R, MINE_R * 0.92f, MINE_R));
    mb_sphere(m, 12, 8, rgb(52, 50, 48));
    sk_trs(m, v3(0, 0.05f, 0), v3(0, 0, 0), v3(MINE_R * 1.03f, 0.07f, MINE_R * 1.03f));
    mb_cylinder(m, 18, false, rgb(240, 96, 48));
    for (int k = 0; k < 7; k++) {
        float a = k * TAU_F / 6, el = k == 6 ? PI_F * 0.5f : 0.45f;
        V3 d = v3(cosf(a) * cosf(el), sinf(el), sinf(a) * cosf(el));
        V3 p = v3_scale(d, MINE_R * 0.86f);
        float yaw = atan2f(d.x, d.z), pitch = -asinf(d.y);
        sk_trs(m, p, v3(pitch + PI_F * 0.5f, yaw, 0), v3(0.04f, 0.13f, 0.04f));
        mb_cylinder(m, 6, true, rgb(160, 126, 64));
    }
    s_m_mine = mb_end();

    // a life ring in quarters of signal orange and white
    mb_begin(0);
    for (int q = 0; q < 4; q++) {
        Mtx r;
        sk_trs(r, v3(0, 0, 0), v3(0, q * PI_F * 0.5f, 0), v3(1, 1, 1));
        int su = 6, sv = 6;
        u16 base = mb_count();
        for (int a = 0; a <= su; a++)
            for (int c = 0; c <= sv; c++) {
                float u = (float)a / su * PI_F * 0.5f, v = (float)c / sv * TAU_F;
                V3 n = v3(cosf(u) * cosf(v), sinf(v), sinf(u) * cosf(v));
                V3 p = v3(cosf(u) * (0.36f + 0.1f * cosf(v)), 0.1f * sinf(v), sinf(u) * (0.36f + 0.1f * cosf(v)));
                mb_vert(mtx_apply(r, p), mtx_apply_dir(r, n), (q & 1) ? rgb(236, 232, 224) : rgb(232, 86, 40));
            }
        for (int a = 0; a < su; a++)
            for (int c = 0; c < sv; c++) {
                u16 i0 = base + a * (sv + 1) + c, i1 = i0 + sv + 1;
                mb_quad(i0, i0 + 1, i1 + 1, i1);
            }
    }
    s_m_ring = mb_end();

    mb_begin(0);
    sk_box(v3(0, 0, 0), v3(0.05f, 0.04f, 0.32f), v3(0, 0, 0), rgb(180, 140, 100));
    s_m_splinter = mb_end();
    mb_begin(0);
    sk_box_uv(v3(0, 0, 0), v3(0.18f, 0.05f, 0.62f), v3(0, 0, 0), rgb(168, 126, 86), 0.6f);
    s_m_plank = mb_end();
}

// the enemy hulls: a moored gun buoy, a mortar barge and an ironclad's plating
static void build_enemies(void) {
    Mtx m;
    mb_begin(0);
    sk_cyl(v3(0, -0.4f, 0), 0.74f, 0.45f, 14, rgb(178, 52, 44), true);
    sk_cyl(v3(0, 0.05f, 0), 0.74f, 0.2f, 14, rgb(230, 226, 214), true);
    sk_cyl(v3(0, 0.25f, 0), 0.68f, 0.05f, 14, rgb(70, 72, 76), true);
    sk_cyl(v3(0, 0.3f, 0), 0.17f, 0.3f, 10, rgb(150, 112, 56), true);
    sk_trs(m, v3(0, 0.66f, 0), v3(0, 0, 0), v3(1, 1, 1));
    mb_torus(m, 0.6f, 0.025f, 16, 3, rgb(60, 62, 66));
    for (int k = 0; k < 6; k++) {
        float a = k * TAU_F / 6;
        sk_beam(v3(cosf(a) * 0.6f, 0.3f, sinf(a) * 0.6f), v3(cosf(a) * 0.6f, 0.66f, sinf(a) * 0.6f), 0.03f, 0.03f, rgb(60, 62, 66));
    }
    s_m_buoy = mb_end();

    mb_begin(0);
    sk_box_uv(v3(0, 0.02f, 0), v3(1.45f, 0.56f, 2.4f), v3(0, 0, 0), rgb(122, 98, 64), 0.8f);
    sk_box_uv(v3(0, -0.2f, 0), v3(1.47f, 0.12f, 2.42f), v3(0, 0, 0), rgb(70, 40, 34), 0.8f);
    sk_box_uv(v3(0, 0.31f, 0), v3(1.3f, 0.03f, 2.25f), v3(0, 0, 0), rgb(150, 124, 96), 0.6f);
    for (int s = -1; s <= 1; s += 2) sk_box_uv(v3(s * 0.69f, 0.4f, 0), v3(0.07f, 0.16f, 2.36f), v3(0, 0, 0), rgb(96, 78, 56), 0.6f);
    sk_box_uv(v3(0.35f, 0.47f, -0.8f), v3(0.4f, 0.32f, 0.4f), v3(0, 0.3f, 0), rgb(140, 118, 90), 0.5f);
    sk_box_uv(v3(-0.32f, 0.44f, -0.85f), v3(0.34f, 0.26f, 0.34f), v3(0, -0.2f, 0), rgb(130, 110, 86), 0.5f);
    sk_cyl(v3(0, 0.32f, 0.35f), 0.3f, 0.08f, 12, rgb(60, 62, 66), true);
    s_m_barge = mb_end();

    mb_begin(0);
    sk_trs(m, v3(0, 0.12f, 0.05f), v3(-0.75f, 0, 0), v3(0.17f, 0.55f, 0.17f));
    mb_cylinder(m, 10, true, rgb(54, 56, 60));
    sk_trs(m, v3(0, 0.06f, 0), v3(0, 0, 0), v3(0.26f, 0.12f, 0.2f));
    mb_box(m, rgb(70, 72, 76));
    s_m_mortar = mb_end();

    mb_begin(0);
    for (int s = -1; s <= 1; s += 2) {
        sk_box(v3(s * 0.52f, 0.36f, -0.15f), v3(0.07f, 0.26f, 1.6f), v3(0, 0, s * 0.12f), rgb(66, 70, 76));
        for (int k = 0; k < 6; k++) {
            sk_trs(m, v3(s * 0.565f, 0.44f, -0.85f + k * 0.3f), v3(0, 0, 0), v3(0.025f, 0.025f, 0.025f));
            mb_sphere(m, 4, 3, rgb(96, 100, 106));
        }
    }
    sk_box(v3(0, 0.42f, 0.78f), v3(0.62f, 0.12f, 0.5f), v3(0, 0, 0), rgb(66, 70, 76));
    s_m_armor = mb_end();
}

void boats_build(void) {
    build_enemies();
    build_hull();
    build_turret();
    build_motor();
    build_props();
    test_log("skiff boat tris: low=%u paint=%u deck=%u fit=%u turret=%u motor=%u ball=%u mine=%u", (unsigned)s_m_low->ntris, (unsigned)s_m_paint->ntris,
             (unsigned)s_m_deck->ntris, (unsigned)s_m_fit->ntris, (unsigned)s_m_turret->ntris, (unsigned)s_m_motor->ntris, (unsigned)s_m_ball->ntris,
             (unsigned)s_m_mine->ntris);
}

void boats_free(void) {
    Mesh** all[] = {&s_m_low, &s_m_paint, &s_m_deck, &s_m_fit, &s_m_lights, &s_m_turret, &s_m_motor, &s_m_flag, &s_m_staff,
                    &s_m_ball, &s_m_mine, &s_m_splinter, &s_m_plank, &s_m_ring, &s_m_buoy, &s_m_barge, &s_m_mortar, &s_m_armor};
    for (int i = 0; i < ARRAY_LEN(all); i++) {
        mesh_free(*all[i]);
        *all[i] = NULL;
    }
}

// ---------------------------------------------------------------- effects

static Debris* deb_spawn(const Mesh* m, const Texture* tx, V3 pos, V3 vel, float scale, GXColor tint, float life) {
    for (int i = 0; i < MAX_DEBRIS; i++) {
        Debris* d = &s_deb[i];
        if (d->used) continue;
        memset(d, 0, sizeof *d);
        d->used = true;
        d->m = m;
        d->tx = tx;
        d->pos = pos;
        d->vel = vel;
        d->rot = v3(rr(0, TAU_F), rr(0, TAU_F), rr(0, TAU_F));
        d->spin = v3(rr(-9, 9), rr(-9, 9), rr(-9, 9));
        d->scale = scale;
        d->tint = tint;
        d->life = life;
        return d;
    }
    return NULL;
}

static void splinters(float x, float z, float y, int n, float speed, GXColor tint) {
    for (int k = 0; k < n; k++) {
        float a = rr(0, TAU_F), up = rr(2.5f, 5.5f) * speed;
        bool plank = k % 3 == 0;
        deb_spawn(plank ? s_m_plank : s_m_splinter, plank ? &g_tx_wood : NULL, v3(x, y, z),
                  v3(cosf(a) * rr(1.2f, 3.4f) * speed, up, sinf(a) * rr(1.2f, 3.4f) * speed), rr(0.6f, 1.1f), tint, rr(4.0f, 6.0f));
    }
}

static void plume(float x, float z, float size) {
    V3 p = to_world(x, 0.05f, z);
    fx_burst(FX_SPLASH, p, (int)(10 * size) + 4, 3.2f * size, rgb(214, 228, 236), 0.16f * size);
    for (int k = 0; k < (int)(5 * size) + 2; k++)
        fx_spawn(FX_PUFF, v3_add(p, v3(rr(-0.15f, 0.15f) * size, 0.1f, rr(-0.15f, 0.15f) * size)), v3(rr(-0.4f, 0.4f), rr(2.5f, 4.8f) * size, rr(-0.4f, 0.4f)),
                 rgba(236, 240, 242, 200), rr(0.35f, 0.6f) * size, rr(0.5f, 0.8f));
    water_ring(x, z, 0.9f * size + 0.4f, 0.14f * size);
}

static void smoke_ring(V3 at, V3 dir) {
    V3 side = v3_norm(v3_cross(dir, v3(0, 1, 0)));
    V3 up = v3_cross(side, dir);
    for (int k = 0; k < 10; k++) {
        float a = k * TAU_F / 10;
        V3 o = v3_add(v3_scale(side, cosf(a)), v3_scale(up, sinf(a)));
        fx_spawn(FX_PUFF, v3_add(at, v3_scale(o, 0.08f)), v3_add(v3_scale(o, 1.5f), v3_scale(dir, 1.6f)), rgba(226, 222, 214, 190), 0.22f, rr(0.45f, 0.7f));
    }
    fx_spawn(FX_PUFF, at, v3_scale(dir, 2.4f), rgba(240, 236, 228, 210), 0.32f, 0.35f);
}

static void kick(float amount, int freeze) {
    g_shake = maxf(g_shake, amount);
    if (freeze > g_freeze) g_freeze = freeze;
}

// ---------------------------------------------------------------- boats

void boats_reset(void) {
    memset(g_boat, 0, sizeof g_boat);
    memset(g_ball, 0, sizeof g_ball);
    memset(g_mine, 0, sizeof g_mine);
    memset(s_deb, 0, sizeof s_deb);
    memset(g_shell, 0, sizeof g_shell);
    g_nboats = 0;
    g_flag_right = -1;
}

void boat_spawn(int i, int slot, int kind, float x, float z, float h) {
    Boat* b = &g_boat[i];
    memset(b, 0, sizeof *b);
    b->used = b->alive = true;
    b->slot = slot;
    b->kind = kind;
    b->hp = KIND[kind].hp;
    b->scl = KIND[kind].scl;
    b->team = slot;
    b->visible = true;
    b->x = x;
    b->z = z;
    b->h = h;
    b->turret = h;
    b->peb_yaw = h;
    b->aim_x = x + sinf(h) * 4;
    b->aim_z = z + cosf(h) * 4;
    pose_reset(&b->pose);
    if (i >= g_nboats) g_nboats = i + 1;
}

static void hull_ends(const Boat* b, float bow, float stern, float* cx, float* cz) {
    float s = sinf(b->h), c = cosf(b->h), k = b->kind == BK_GUNBUOY ? 0.0f : b->scl;
    cx[0] = b->x + s * bow * k;
    cz[0] = b->z + c * bow * k;
    cx[1] = b->x - s * stern * k;
    cz[1] = b->z - c * stern * k;
}

// what a shot can hit
static void hull_circles(const Boat* b, float* cx, float* cz) { hull_ends(b, BOAT_OFS, BOAT_OFS, cx, cz); }

// what touches stone and other hulls: out to the stem, and past the transom to the outboard
static void hull_bumpers(const Boat* b, float* cx, float* cz) { hull_ends(b, 0.94f, b->kind == BK_MORTAR ? 0.86f : 1.16f, cx, cz); }

static float hull_dist(const Boat* b, float x, float z) {
    float cx[2], cz[2];
    hull_circles(b, cx, cz);
    float d0 = sqrtf((x - cx[0]) * (x - cx[0]) + (z - cz[0]) * (z - cz[0]));
    float d1 = sqrtf((x - cx[1]) * (x - cx[1]) + (z - cz[1]) * (z - cz[1]));
    return minf(d0, d1);
}

void boat_muzzle(const Boat* b, float* x, float* z) {
    float k = BOAT_SCALE * b->scl, pv = KIND[b->kind].pivot;
    float px = b->x + sinf(b->h) * pv * k, pz = b->z + cosf(b->h) * pv * k;
    *x = px + sinf(b->turret) * 0.62f * k;
    *z = pz + cosf(b->turret) * 0.62f * k;
}

int balls_of(int owner) {
    int n = 0;
    for (int i = 0; i < MAX_BALLS; i++) n += g_ball[i].used && g_ball[i].owner == owner;
    return n;
}

static void sink(int i, int killer, int cause) {
    Boat* b = &g_boat[i];
    if (!b->alive) return;
    b->alive = false;
    b->sinking = true;
    b->sink_t = 0;
    b->swim_x = b->x;
    b->swim_z = b->z;
    b->thr = 0;
    splinters(b->x, b->z, 0.6f, 12, 1.0f, rgb(200, 190, 180));
    splinters(b->x, b->z, 0.5f, 5, 0.8f, hull_paint(b->slot));
    V3 p = to_world(b->x, 0.7f, b->z);
    for (int k = 0; k < 8; k++)
        fx_spawn(FX_PUFF, v3_add(p, v3(rr(-0.3f, 0.3f), rr(0, 0.3f), rr(-0.3f, 0.3f))), v3(rr(-0.8f, 0.8f), rr(0.8f, 2.0f), rr(-0.8f, 0.8f)),
                 rgba(70, 66, 64, 200), rr(0.4f, 0.7f), rr(0.9f, 1.4f));
    plume(b->x, b->z, 1.3f);
    water_foam(b->x, b->z, 1.4f, 0.8f);
    sfx_play(SFX_SPLINTER, 1.0f, 0.85f, pan_of(b->x));
    kick(1.0f, 5);
    game_on_sink(i, killer, cause);
}

static void damage(int i, int by, int cause) {
    Boat* b = &g_boat[i];
    if (!b->alive || g_truce) return;
    b->hp--;
    b->hit_t = 0.6f;
    b->roll_v += rr(-5, 5);
    b->pitch_v += rr(-3, 3);
    game_on_hit(i, by);
    if (b->hp <= 0) {
        sink(i, by, cause);
    } else {
        splinters(b->x, b->z, 0.6f, 7, 0.9f, rgb(200, 190, 180));
        sfx_play(SFX_SPLINTER, 0.85f, 1.15f, pan_of(b->x));
        kick(0.6f, 3);
    }
}

static void fire(int i) {
    Boat* b = &g_boat[i];
    int slot = -1;
    for (int k = 0; k < MAX_BALLS; k++)
        if (!g_ball[k].used) {
            slot = k;
            break;
        }
    if (slot < 0) return;
    float mx, mz;
    boat_muzzle(b, &mx, &mz);
    float dx = sinf(b->turret), dz = cosf(b->turret);
    b->fire_cd = KIND[b->kind].reload;
    b->recoil = 1;
    b->flash = 1;
    b->shots++;
    b->vx -= dx * 0.7f;
    b->vz -= dz * 0.7f;
    // the shot heels the hull away from the barrel
    float rel = wrap_pi(b->turret - b->h);
    b->roll_v += sinf(rel) * 2.2f;
    b->pitch_v += cosf(rel) * 1.4f;
    V3 dir = v3(dx, 0.04f, dz);
    smoke_ring(to_world(mx, BALL_Y, mz), dir);
    sfx_play(SFX_CANNON, 0.9f, 1.0f, pan_of(b->x));
    if (arena_point_solid(mx, mz, BALL_R)) {
        // muzzle against the masonry: the ball shatters on the stone
        fx_burst(FX_PUFF, to_world(mx, BALL_Y, mz), 6, 1.5f, rgba(200, 196, 190, 200), 0.3f);
        return;
    }
    Ball* B = &g_ball[slot];
    memset(B, 0, sizeof *B);
    B->used = true;
    B->owner = i;
    B->x = mx;
    B->z = mz;
    // mission craft throw slower, more readable shot than a skipper's cannon
    B->vx = dx * BALL_SPEED * KIND[b->kind].shot;
    B->vz = dz * BALL_SPEED * KIND[b->kind].shot;
    B->y = BALL_Y;
    B->life = BALL_LIFE / KIND[b->kind].shot;
    // fired astern, it has to clear its own helm and crew
    B->hop = fabsf(rel) > 2.2f && b->kind != BK_GUNBUOY ? 1.0f : 0.0f;
    for (int k = 0; k < TRAIL_N; k++) s_trail[slot][k] = to_world(mx, BALL_Y, mz);
}

// the mortar barge lobs a shell high over everything at the aim point; a marker shows where
static void lob(int i) {
    Boat* b = &g_boat[i];
    for (int k = 0; k < MAX_SHELLS; k++) {
        Shell* S = &g_shell[k];
        if (S->used) continue;
        memset(S, 0, sizeof *S);
        S->used = true;
        S->owner = i;
        S->x0 = b->x;
        S->z0 = b->z;
        S->x1 = clampf(b->aim_x, -ARENA_HX + 0.5f, ARENA_HX - 0.5f);
        S->z1 = clampf(b->aim_z, -ARENA_HZ + 0.5f, ARENA_HZ - 0.5f);
        S->dur = 1.9f;
        b->fire_cd = KIND[b->kind].reload;
        b->recoil = 1;
        b->flash = 1;
        b->shots++;
        b->pitch_v += 1.6f;
        smoke_ring(to_world(b->x, 0.9f, b->z), v3(0, 1, 0));
        sfx_play(SFX_CANNON, 0.9f, 0.75f, pan_of(b->x));
        return;
    }
}

static void shells_step(void) {
    for (int k = 0; k < MAX_SHELLS; k++) {
        Shell* S = &g_shell[k];
        if (!S->used || (S->t += DT) < S->dur) continue;
        S->used = false;
        plume(S->x1, S->z1, 1.5f);
        sfx_play(SFX_SPLASH, 0.9f, 0.8f, pan_of(S->x1));
        kick(0.5f, 2);
        for (int i = 0; i < g_nboats; i++) {
            Boat* b = &g_boat[i];
            if (b->used && b->alive && hull_dist(b, S->x1, S->z1) < 1.3f) damage(i, S->owner, i == S->owner ? CAUSE_OWN : CAUSE_BALL);
        }
    }
}

static void drop_mine(int i) {
    Boat* b = &g_boat[i];
    for (int k = 0; k < MAX_MINES; k++) {
        Mine* m = &g_mine[k];
        if (m->used) continue;
        memset(m, 0, sizeof *m);
        m->used = true;
        m->owner = i;
        m->x = b->x - sinf(b->h) * 1.75f;
        m->z = b->z - cosf(b->h) * 1.75f;
        m->vx = b->vx * 0.3f;
        m->vz = b->vz * 0.3f;
        m->life = MINE_LIFE;
        float nx, nz;
        arena_push_circle(&m->x, &m->z, MINE_R, &nx, &nz, NULL);
        b->mine_cd = 0.6f;
        b->mines_laid++;
        water_ring(m->x, m->z, 0.7f, 0.05f);
        sfx_play(SFX_SPLASH_SMALL, 0.7f, 1.2f, pan_of(m->x));
        return;
    }
}

static void boat_physics(int i) {
    Boat* b = &g_boat[i];
    float fx = sinf(b->h), fz = cosf(b->h), rx = cosf(b->h), rz = -sinf(b->h);
    // controls: the stick or d-pad points where to go on screen; the hull swings toward it
    float thr_t = 0, steer_t = 0;
    float mag = sqrtf(b->in_x * b->in_x + b->in_z * b->in_z);
    if (b->alive && mag > 0.12f) {
        float want = atan2f(b->in_x, b->in_z), err = wrap_pi(want - b->h);
        steer_t = clampf(err * 2.4f, -1, 1);
        float c = cosf(err);
        thr_t = minf(mag, 1) * (c > 0 ? lerpf(0.3f, 1.0f, c * c) : 0.3f);
    }
    b->thr = approach(b->thr, thr_t, 5.0f);
    b->steer = approach(b->steer, steer_t, 9.0f);
    // drag works against the water, which may itself be moving; the sandbar grabs at the hull
    float cvx, cvz;
    arena_current(b->x, b->z, &cvx, &cvz);
    float rvx = b->vx - cvx, rvz = b->vz - cvz;
    float sh = arena_shallow(b->x, b->z), drag_k = 1 + 2.2f * sh;
    float vf = rvx * fx + rvz * fz, vl = rvx * rx + rvz * rz;
    float af = b->thr * THRUST * KIND[b->kind].thrust * (1 - 0.35f * sh) - vf * (DRAG_F + DRAG_Q * fabsf(vf)) * drag_k;
    float al = -vl * DRAG_L * (1 + sh);
    if (sh > 0.3f && b->speed > 1.5f) water_foam(b->x - fx * 1.2f, b->z - fz * 1.2f, 0.5f, 0.02f * sh * b->speed);
    float gx, gz;
    water_gradient(b->x, b->z, &gx, &gz);
    b->vx += (fx * af + rx * al - gx * WAKE_K) * DT;
    b->vz += (fz * af + rz * al - gz * WAKE_K) * DT;
    float sp = clampf(fabsf(vf) / boat_max_speed(), 0, 1);
    float wt = b->steer * TURN * KIND[b->kind].turn * (0.38f + 0.62f * sp);
    b->w = approach(b->w, wt, 6.0f);
    b->h = wrap_pi(b->h + b->w * DT);
    // a gun buoy rides its mooring: it bobs and rolls but never travels
    if (b->kind == BK_GUNBUOY) b->vx = b->vz = b->w = 0;
    b->x += b->vx * DT;
    b->z += b->vz * DT;
    b->speed = sqrtf(b->vx * b->vx + b->vz * b->vz);

    // masonry, pontoons and moored things
    float cx[2], cz[2];
    hull_bumpers(b, cx, cz);
    for (int k = 0; k < 2; k++) {
        float px = cx[k], pz = cz[k], nx = 0, nz = 0;
        int ob = -1;
        if (!arena_push_circle(&px, &pz, boat_radius(b), &nx, &nz, &ob)) continue;
        float dx = px - cx[k], dz = pz - cz[k];
        b->x += dx;
        b->z += dz;
        float vn = b->vx * nx + b->vz * nz;
        if (vn < 0) {
            b->vx -= vn * nx * 1.3f;
            b->vz -= vn * nz * 1.3f;
            // glancing blows spin the hull off the wall
            float lever = (k == 0 ? 1.0f : -1.0f) * (fz * nx - fx * nz);
            b->w += lever * -vn * 0.9f;
            b->roll_v += (rx * nx + rz * nz) * vn * 1.4f;
            if (-vn > 1.2f && b->scrape_t <= 0) {
                sfx_play(SFX_HULL_SCRAPE, clampf(-vn * 0.2f, 0.25f, 0.9f), 1.0f, pan_of(b->x));
                b->scrape_t = 0.25f;
                water_foam(cx[k] - nx * boat_radius(b), cz[k] - nz * boat_radius(b), 0.6f, 0.5f);
                game_rumble(b->slot, 4);
            }
        }
        hull_bumpers(b, cx, cz);
    }
    b->scrape_t -= DT;

    // the hull pushes water: a bow wave and a churned wake behind the prop
    if (b->alive || b->sink_t < 1.0f) {
        float bx = b->x + fx * 1.1f, bz = b->z + fz * 1.1f;
        water_push(bx, bz, 0.7f, 0.0016f * b->speed);
        water_push(b->x, b->z, 0.8f, 0.0006f * b->speed);
        float sx = b->x - fx * 1.5f, sz = b->z - fz * 1.5f;
        water_foam(sx, sz, 0.55f, 0.05f * b->thr + 0.026f * b->speed);
        if (b->speed > 1.8f)
            for (int s = -1; s <= 1; s += 2) water_foam(b->x + fx * 0.5f + rx * s * 0.72f, b->z + fz * 0.5f + rz * s * 0.72f, 0.5f, 0.021f * b->speed);
    }

    // hull motion: pitch with acceleration, heel into turns, bob on the swell
    float hgt = water_level(b->x, b->z);
    float pitch_t = -0.05f * b->thr - 0.01f * sp, roll_t = -b->w * 0.05f * sp;
    b->pitch_v += ((pitch_t - b->pitch) * 30.0f - b->pitch_v * 5.0f) * DT;
    b->roll_v += ((roll_t - b->roll) * 26.0f - b->roll_v * 3.6f) * DT;
    b->heave_v += ((hgt - b->heave) * 40.0f - b->heave_v * 7.0f) * DT;
    b->pitch += b->pitch_v * DT;
    b->roll += b->roll_v * DT;
    b->heave += b->heave_v * DT;
    b->pitch = clampf(b->pitch, -0.5f, 0.5f);
    b->roll = clampf(b->roll, -0.6f, 0.6f);
    b->motor_yaw = approach(b->motor_yaw, -b->steer * 0.45f, 10.0f);
}

static void boats_collide(void) {
    for (int i = 0; i < g_nboats; i++)
        for (int j = i + 1; j < g_nboats; j++) {
            Boat *a = &g_boat[i], *b = &g_boat[j];
            if (!a->used || !b->used || !a->alive || !b->alive) continue;
            if ((a->x - b->x) * (a->x - b->x) + (a->z - b->z) * (a->z - b->z) > 9) continue;
            float ax[2], az[2], bx[2], bz[2];
            hull_bumpers(a, ax, az);
            hull_bumpers(b, bx, bz);
            for (int p = 0; p < 2; p++)
                for (int q = 0; q < 2; q++) {
                    float dx = bx[q] - ax[p], dz = bz[q] - az[p], d = sqrtf(dx * dx + dz * dz);
                    float rsum = boat_radius(a) + boat_radius(b);
                    if (d >= rsum || d < 1e-4f) continue;
                    float nx = dx / d, nz = dz / d, push = (rsum - d) * 0.5f;
                    a->x -= nx * push;
                    a->z -= nz * push;
                    b->x += nx * push;
                    b->z += nz * push;
                    float rv = (b->vx - a->vx) * nx + (b->vz - a->vz) * nz;
                    if (rv < 0) {
                        float jm = -rv * 0.65f;
                        a->vx -= nx * jm;
                        a->vz -= nz * jm;
                        b->vx += nx * jm;
                        b->vz += nz * jm;
                        a->roll_v += rr(-1, 1) * jm;
                        b->roll_v += rr(-1, 1) * jm;
                        if (jm > 0.8f) {
                            sfx_play(SFX_BUMP, clampf(jm * 0.25f, 0.2f, 0.8f), 1.0f, pan_of(a->x));
                            water_foam((a->x + b->x) * 0.5f, (a->z + b->z) * 0.5f, 0.6f, 0.5f);
                        }
                    }
                    hull_bumpers(a, ax, az);
                    hull_bumpers(b, bx, bz);
                }
        }
}

static void destroy_obstacle(int k) {
    Obstacle* o = &g_arena.obs[k];
    if (!o->alive) return;
    o->alive = false;
    splinters(o->x, o->z, 0.5f, 12, 1.0f, rgb(186, 144, 100));
    plume(o->x, o->z, 0.9f);
    sfx_play(SFX_SPLINTER, 0.8f, 1.25f, pan_of(o->x));
    kick(0.35f, 2);
}

static void explode_mine(int k) {
    Mine* m = &g_mine[k];
    if (!m->used) return;
    m->used = false;
    float x = m->x, z = m->z;
    plume(x, z, 2.0f);
    V3 p = to_world(x, 0.3f, z);
    for (int n = 0; n < 6; n++)
        fx_spawn(FX_PUFF, v3_add(p, v3(rr(-0.4f, 0.4f), rr(0, 0.5f), rr(-0.4f, 0.4f))), v3(rr(-1, 1), rr(1.5f, 3.5f), rr(-1, 1)),
                 rgba(90, 84, 80, 190), rr(0.6f, 0.9f), rr(0.8f, 1.2f));
    fx_spawn(FX_RING, to_world(x, 0.08f, z), v3(0, 0, 0), rgba(255, 246, 230, 200), MINE_BLAST * 1.6f, 0.5f);
    water_ring(x, z, MINE_BLAST + 0.8f, 0.32f);
    sfx_play(SFX_MINE_BLAST, 1.0f, 1.0f, pan_of(x));
    kick(1.0f, 4);
    for (int i = 0; i < g_nboats; i++) {
        Boat* b = &g_boat[i];
        if (!b->used || !b->alive) continue;
        float d = hull_dist(b, x, z);
        if (d < MINE_BLAST) damage(i, m->owner, m->owner == i ? CAUSE_OWN : CAUSE_MINE);
        else if (d < MINE_BLAST + 2.0f) {
            // the shock still shoves anyone close
            float dx = b->x - x, dz = b->z - z, l = sqrtf(dx * dx + dz * dz) + 1e-4f;
            b->vx += dx / l * 3.0f;
            b->vz += dz / l * 3.0f;
            b->roll_v += 3.0f;
        }
    }
    for (int o = 0; o < g_arena.nobs; o++) {
        Obstacle* ob = &g_arena.obs[o];
        if (ob->alive && (ob->kind == OB_CRATES || ob->kind == OB_BARRELS) && sqrtf((ob->x - x) * (ob->x - x) + (ob->z - z) * (ob->z - z)) < MINE_BLAST + 0.6f)
            destroy_obstacle(o);
    }
    // chain reaction
    for (int j = 0; j < MAX_MINES; j++)
        if (g_mine[j].used && (g_mine[j].x - x) * (g_mine[j].x - x) + (g_mine[j].z - z) * (g_mine[j].z - z) < MINE_BLAST * MINE_BLAST) {
            g_mine[j].t = maxf(g_mine[j].t, MINE_ARM);
            g_mine[j].life = minf(g_mine[j].life, g_mine[j].t + 0.15f);
        }
}

static void end_ball(Ball* B, bool splash) {
    B->used = false;
    if (splash) {
        plume(B->x, B->z, 0.8f);
        sfx_play(SFX_SKIP, 0.75f, 1.0f, pan_of(B->x));
    }
}

void balls_spend(void) {
    for (int k = 0; k < MAX_BALLS; k++) g_ball[k].life = minf(g_ball[k].life, g_ball[k].t + 0.3f);
}

static void balls_step(void) {
    for (int k = 0; k < MAX_BALLS; k++) {
        Ball* B = &g_ball[k];
        if (!B->used) continue;
        B->t += DT;
        // a thin wake of powder smoke so the shot reads against dark water
        if (((int)(B->t * 60) & 3) == 0)
            fx_spawn(FX_PUFF, to_world(B->x, B->y, B->z), v3(rr(-0.15f, 0.15f), 0.25f, rr(-0.15f, 0.15f)), rgba(226, 220, 210, 120), 0.2f, 0.55f);
        // the last moments: it drops out of the air and plunges
        float left = B->life - B->t;
        B->y = BALL_Y * saturate(left / 0.35f);
        if (B->hop > 0 && B->t < 0.45f) B->y += 1.05f * powf(sinf(PI_F * B->t / 0.45f), 0.6f) * saturate(left / 0.35f);
        if (((int)(B->t * 60 + 0.5f) & 1) == 0)
            for (int n = TRAIL_N - 1; n > 0; n--) s_trail[k][n] = s_trail[k][n - 1];
        s_trail[k][0] = to_world(B->x, B->y, B->z);
        if (left <= 0) {
            end_ball(B, true);
            continue;
        }
        for (int sub = 0; sub < 2 && B->used; sub++) {
            B->x += B->vx * DT * 0.5f;
            B->z += B->vz * DT * 0.5f;
            float nx, nz;
            int ob = arena_ball_hit(B->x, B->z, BALL_R, &nx, &nz);
            if (ob >= 0) {
                Obstacle* o = &g_arena.obs[ob];
                if (o->kind == OB_CRATES || o->kind == OB_BARRELS) {
                    destroy_obstacle(ob);
                    end_ball(B, false);
                    break;
                }
                float vn = B->vx * nx + B->vz * nz;
                if (B->bounces >= 1 || vn >= 0) {
                    if (vn < 0) {
                        fx_burst(FX_PUFF, to_world(B->x, B->y, B->z), 6, 1.4f, rgba(206, 200, 190, 210), 0.26f);
                        fx_burst(FX_SPARK, to_world(B->x, B->y, B->z), 6, 3.0f, rgb(255, 210, 150), 0.06f);
                        sfx_play(SFX_STONE_CLANK, 0.6f, 0.8f, pan_of(B->x));
                        end_ball(B, false);
                    }
                    break;
                }
                B->vx -= 2 * vn * nx;
                B->vz -= 2 * vn * nz;
                B->x += nx * 0.05f;
                B->z += nz * 0.05f;
                B->bounces++;
                g_boat[B->owner].banks++;
                game_on_bank(B->owner);
                fx_burst(FX_SPARK, to_world(B->x, B->y, B->z), 5, 2.6f, rgb(255, 214, 160), 0.05f);
                fx_burst(FX_PUFF, to_world(B->x, B->y, B->z), 3, 0.8f, rgba(206, 200, 190, 160), 0.2f);
                sfx_play(SFX_STONE_CLANK, 0.7f, 1.0f, pan_of(B->x));
            }
            // boats
            for (int i = 0; i < g_nboats && B->used && !g_truce; i++) {
                Boat* b = &g_boat[i];
                if (!b->used || !b->alive) continue;
                if (i == B->owner && B->bounces == 0 && B->t < 0.6f) continue;
                if (hull_dist(b, B->x, B->z) < boat_radius(b) + BALL_R) {
                    g_boat[B->owner].hits += i != B->owner;
                    damage(i, B->owner, i == B->owner ? CAUSE_OWN : CAUSE_BALL);
                    end_ball(B, false);
                }
            }
            // mines
            for (int m = 0; m < MAX_MINES && B->used && !g_truce; m++) {
                Mine* M = &g_mine[m];
                if (M->used && (M->x - B->x) * (M->x - B->x) + (M->z - B->z) * (M->z - B->z) < (MINE_R + BALL_R) * (MINE_R + BALL_R)) {
                    end_ball(B, false);
                    explode_mine(m);
                }
            }
        }
    }
    // balls meet in the air and knock each other out
    for (int a = 0; a < MAX_BALLS; a++)
        for (int c = a + 1; c < MAX_BALLS; c++) {
            Ball *A = &g_ball[a], *C = &g_ball[c];
            if (!A->used || !C->used) continue;
            float dx = A->x - C->x, dz = A->z - C->z;
            if (dx * dx + dz * dz < 4 * BALL_R * BALL_R) {
                V3 p = to_world((A->x + C->x) * 0.5f, BALL_Y, (A->z + C->z) * 0.5f);
                fx_burst(FX_SPARK, p, 10, 3.5f, rgb(255, 220, 160), 0.06f);
                fx_burst(FX_PUFF, p, 6, 1.6f, rgba(210, 204, 194, 200), 0.3f);
                sfx_play(SFX_POP, 0.8f, 0.7f, pan_of(p.x - g_org.x));
                A->used = C->used = false;
                kick(0.2f, 2);
            }
        }
}

static void mines_step(void) {
    for (int k = 0; k < MAX_MINES; k++) {
        Mine* m = &g_mine[k];
        if (!m->used) continue;
        m->t += DT;
        float gx, gz;
        water_gradient(m->x, m->z, &gx, &gz);
        m->vx += -gx * WAKE_K * 1.6f * DT;
        m->vz += -gz * WAKE_K * 1.6f * DT;
        float cvx, cvz;
        arena_current(m->x, m->z, &cvx, &cvz);
        m->vx = cvx + (m->vx - cvx) * expf(-0.9f * DT);
        m->vz = cvz + (m->vz - cvz) * expf(-0.9f * DT);
        m->x += m->vx * DT;
        m->z += m->vz * DT;
        float nx, nz;
        if (arena_push_circle(&m->x, &m->z, MINE_R, &nx, &nz, NULL)) {
            float vn = m->vx * nx + m->vz * nz;
            if (vn < 0) {
                m->vx -= 1.5f * vn * nx;
                m->vz -= 1.5f * vn * nz;
            }
        }
        if (!m->armed && m->t >= MINE_ARM && !g_truce) {
            m->armed = true;
            sfx_play(SFX_ARM_BEEP, 0.5f, 1.0f, pan_of(m->x));
        }
        bool boom = m->t >= m->life;
        if (m->armed)
            for (int i = 0; i < g_nboats && !boom; i++) {
                Boat* b = &g_boat[i];
                if (b->used && b->alive && hull_dist(b, m->x, m->z) < boat_radius(b) + MINE_R) boom = true;
            }
        if (boom && !g_truce) explode_mine(k);
    }
}

static void debris_step(void) {
    for (int k = 0; k < MAX_DEBRIS; k++) {
        Debris* d = &s_deb[k];
        if (!d->used) continue;
        d->t += DT;
        if (d->t >= d->life) {
            d->used = false;
            continue;
        }
        float lx = d->pos.x - g_org.x, lz = d->pos.z - g_org.z;
        if (!d->floating) {
            d->vel.y -= 13.0f * DT;
            d->pos = v3_add(d->pos, v3_scale(d->vel, DT));
            d->rot = v3_add(d->rot, v3_scale(d->spin, DT));
            float wy = water_level(lx, lz);
            if (d->pos.y < wy && d->vel.y < 0) {
                d->floating = true;
                d->vel = v3(d->vel.x * 0.25f, 0, d->vel.z * 0.25f);
                fx_spawn(FX_SPLASH, d->pos, v3(0, 1.6f, 0), rgb(214, 228, 236), 0.08f, 0.35f);
            }
        } else {
            float gx, gz;
            water_gradient(lx, lz, &gx, &gz);
            d->vel.x = (d->vel.x - gx * 4.0f * DT) * expf(-1.2f * DT);
            d->vel.z = (d->vel.z - gz * 4.0f * DT) * expf(-1.2f * DT);
            d->pos.x += d->vel.x * DT;
            d->pos.z += d->vel.z * DT;
            d->pos.y = water_level(lx, lz) + 0.015f;
            d->rot.x = approach(d->rot.x, PI_F * 0.5f * (d->rot.x > PI_F * 0.5f ? 1 : 0), 3.0f);
            d->rot.z = approach(d->rot.z, 0, 3.0f);
            d->rot.y += d->spin.y * 0.05f * DT;
        }
    }
}

void boats_step(bool live) {
    for (int i = 0; i < g_nboats; i++) {
        Boat* b = &g_boat[i];
        if (!b->used) continue;
        b->spawn_t += DT;
        b->fire_cd -= DT;
        b->mine_cd -= DT;
        b->recoil = approach(b->recoil, 0, 9.0f);
        b->flash = maxf(0, b->flash - DT * 9.0f);
        b->hit_t = maxf(0, b->hit_t - DT);
        if (b->sinking) {
            b->sink_t += DT;
            // the skipper bobs up in a life ring and strikes out for the nearest wall
            if (b->sink_t > 0.7f) {
                float dw = ARENA_HX - fabsf(b->swim_x), dh = ARENA_HZ - fabsf(b->swim_z);
                float tx = dw < dh ? signf(b->swim_x) : 0, tz = dw < dh ? 0 : signf(b->swim_z);
                if (minf(dw, dh) > 0.9f) {
                    float nx = b->swim_x + tx * 0.75f * DT, nz = b->swim_z + tz * 0.75f * DT;
                    if (!arena_point_solid(nx, nz, 0.5f)) b->swim_x = nx, b->swim_z = nz;
                }
                if (b->sink_t < SWIM_END && ((int)(b->sink_t * 60) % 40) == 0) water_ring(b->swim_x, b->swim_z, 0.6f, 0.02f);
            }
        }
        if (!b->alive && !b->sinking) continue;
        boat_physics(i);
        if (!b->alive) {
            if (b->sink_t < 2.4f && ((int)(b->sink_t * 60) % 5) == 0)
                fx_spawn(FX_PUFF, to_world(b->x + rr(-0.4f, 0.4f), 0.05f, b->z + rr(-0.4f, 0.4f)), v3(0, rr(0.4f, 0.9f), 0), rgba(220, 236, 240, 170),
                         rr(0.12f, 0.22f), 0.6f);
            continue;
        }
        // the barrel swings toward the aim point at a fixed rate
        float pv = KIND[b->kind].pivot * BOAT_SCALE * b->scl, tr = KIND[b->kind].turret;
        float px = b->x + sinf(b->h) * pv, pz = b->z + cosf(b->h) * pv;
        float want = atan2f(b->aim_x - px, b->aim_z - pz);
        float d = wrap_pi(want - b->turret);
        b->turret = wrap_pi(b->turret + clampf(d, -tr * DT, tr * DT));
        if (live) {
            if (b->in_fire && b->fire_cd <= 0 && b->kind == BK_MORTAR) lob(i);
            else if (b->in_fire && b->fire_cd <= 0 && balls_of(i) < BALLS_PER) fire(i);
            if (b->in_mine && b->mine_cd <= 0) {
                int mine_n = 0;
                for (int k = 0; k < MAX_MINES; k++) mine_n += g_mine[k].used && g_mine[k].owner == i;
                if (mine_n < MINES_PER) drop_mine(i);
            }
        }
        b->in_fire = b->in_mine = false;
    }
    boats_collide();
    balls_step();
    mines_step();
    shells_step();
    debris_step();
    for (int o = 0; o < g_arena.nobs; o++) g_arena.obs[o].hit_t = maxf(0, g_arena.obs[o].hit_t - DT);
}

// ---------------------------------------------------------------- drawing

static void boat_mtx(const Boat* b, Mtx out, float* sink_y) {
    float sy = 0, sp = 0, sr = 0;
    if (b->sinking) {
        float u = ease_in_cubic(saturate(b->sink_t / 2.6f));
        sy = -1.7f * u;
        sp = -0.55f * smoothstep(0.0f, 1.2f, b->sink_t);
        sr = 0.25f * smoothstep(0.2f, 1.6f, b->sink_t);
    }
    if (sink_y) *sink_y = sy;
    sk_trs(out, to_world(b->x, b->heave * 0.8f + sy, b->z), v3(b->pitch + sp, b->h, b->roll + sr), v3(BOAT_SCALE * b->scl, BOAT_SCALE * b->scl, BOAT_SCALE * b->scl));
}

static void draw_peb(const Boat* b, Mtx boat) {
    const Peb* p = skiff_peb_of(b->slot);
    if (!p) return;
    Mtx l, w;
    float rel = clampf(wrap_pi(b->turret - b->h), -0.8f, 0.8f) * 0.55f;
    mtx_trs(l, v3(0, DECK_Y, -0.5f), rel, v3(0.8f, 0.8f, 0.8f));
    mtx_mul(w, boat, l);
    // small on screen from the play camera, and a silhouette needs no face
    int lod = gfx_in_shadow_pass() ? 2 : peb_lod_for(mtx_apply(w, v3(0, 0.5f, 0)));
    peb_draw_lod(p, &b->pose, w, lod);
}

static void draw_boat(int i, float t) {
    const Boat* b = &g_boat[i];
    bool sil = gfx_in_shadow_pass();
    Mtx m, l, w;
    boat_mtx(b, m, NULL);
    GXColor paint = b->kind == BK_SKIFF ? hull_paint(b->slot) : KIND[b->kind].paint;
    float rel = wrap_pi(b->turret - b->h);
    if (b->kind == BK_GUNBUOY || b->kind == BK_MORTAR) {
        gfx_gloss(0.5f);
        gfx_draw(b->kind == BK_GUNBUOY ? s_m_buoy : s_m_barge, m, b->hit_t > 0 ? rgb(255, 230, 210) : WHITE);
        if (sil) {
            gfx_gloss(0.0f);
            return;
        }
        sk_trs(l, v3(0, b->kind == BK_GUNBUOY ? 0.62f : 0.4f, b->kind == BK_GUNBUOY ? 0.0f : 0.35f), v3(0, rel, 0), v3(1, 1, 1));
        mtx_mul(w, m, l);
        gfx_draw(b->kind == BK_GUNBUOY ? s_m_turret : s_m_mortar, w, WHITE);
        gfx_gloss(0.0f);
        if (b->kind == BK_MORTAR && (!b->sinking || b->sink_t < 0.5f)) {
            Mtx pl;
            mtx_trs(l, v3(0, 0.33f - DECK_Y, -0.55f), 0, v3(1, 1, 1));
            mtx_mul(pl, m, l);
            draw_peb(b, pl);
        }
        return;
    }
    if (b->hit_t > 0) paint = color_lerp(paint, rgb(255, 240, 220), b->hit_t * 0.8f);
    // wet antifouling and lacquered topsides catch the low sun
    gfx_gloss(0.85f);
    if (!sil) gfx_draw(s_m_low, m, WHITE);
    gfx_gloss(0.55f);
    gfx_draw(s_m_paint, m, paint);
    gfx_gloss(0.0f);
    // the deck, fittings and motor sit inside the hull's outline: silhouettes skip them
    if (!sil) {
        sk_draw(s_m_deck, m, &g_tx_wood, WHITE);
        gfx_draw(s_m_fit, m, WHITE);
        gfx_draw_unlit(s_m_lights, m, WHITE);
        // outboard swings with the helm
        V3 st = hull_pt(0, 6);
        mtx_trs(l, v3(0, st.y - 0.05f, st.z + 0.02f), b->motor_yaw, v3(1, 1, 1));
        mtx_mul(w, m, l);
        gfx_gloss(0.5f);
        gfx_draw(s_m_motor, w, WHITE);
    }
    if (sil) {
        gfx_gloss(0.0f);
        return;
    }
    gfx_gloss(0.5f);
    if (b->kind == BK_IRONCLAD) gfx_draw(s_m_armor, m, WHITE);
    // cannon on its pedestal, recoiling along the bore
    sk_trs(l, v3(sinf(rel) * -0.1f * b->recoil, PIVOT_Y, PIVOT_Z + cosf(rel) * -0.1f * b->recoil), v3(0, rel, 0), v3(1, 1, 1));
    mtx_mul(w, m, l);
    gfx_draw(s_m_turret, w, WHITE);
    gfx_gloss(0.0f);
    // pennant snapping in the breeze
    float flap = sinf(t * 9 + i) * 0.25f + b->speed * 0.04f;
    float fx = i == g_flag_right ? 0.3f : -0.3f;
    mtx_trs(l, v3(fx, 0, -1.08f), 0, v3(1, 1, 1));
    mtx_mul(w, m, l);
    gfx_draw(s_m_staff, w, WHITE);
    sk_trs(l, v3(fx, 1.2f, -1.08f), v3(0, flap, 0), v3(1, 1, 1));
    mtx_mul(w, m, l);
    gfx_cull(GX_CULL_NONE);
    gfx_draw(s_m_flag, w, b->kind == BK_SKIFF ? PLAYER_COLORS[b->slot & 3] : rgb(40, 40, 46));
    gfx_cull(GX_CULL_BACK);
    if (!b->sinking || b->sink_t < 0.5f) draw_peb(b, m);
    else if (b->sink_t < SWIM_END) {
        const Peb* p = skiff_peb_of(b->slot);
        float lx = b->swim_x, lz = b->swim_z, k = smoothstep(SWIM_END - 0.6f, SWIM_END, b->sink_t);
        // the swim pose keeps its own shoulders at the waterline
        float y = water_level(lx, lz) + 0.05f - k * 0.7f;
        float dw = ARENA_HX - fabsf(lx), dh = ARENA_HZ - fabsf(lz);
        float yaw = dw < dh ? (lx > 0 ? PI_F * 0.5f : -PI_F * 0.5f) : (lz > 0 ? 0 : PI_F);
        Mtx pm;
        mtx_trs(pm, to_world(lx, y, lz), yaw, v3(0.95f, 0.95f, 0.95f));
        if (p) peb_draw_lod(p, &b->pose, pm, peb_lod_for(to_world(lx, 0, lz)));
        sk_trs(pm, to_world(lx, y - 0.02f + k * 0.7f, lz), v3(0.15f * sinf(t * 2.0f), 0, 0.12f * sinf(t * 1.7f)), v3(1, 1, 1));
        gfx_draw(s_m_ring, pm, WHITE);
    }
}

static int s_shadow[MAX_BOATS];

// silhouettes for the real projected shadows; runs before the frame's first camera
void boats_shadow_pass(float t) {
    for (int i = 0; i < MAX_BOATS; i++) s_shadow[i] = -1;
    for (int i = 0; i < g_nboats; i++) {
        const Boat* b = &g_boat[i];
        if (!b->used || (b->sinking && b->sink_t > 1.6f) || !b->visible) continue;
        s_shadow[i] = gfx_shadow_begin(to_world(b->x, 0.7f, b->z), 2.1f * b->scl);
        if (s_shadow[i] < 0) continue;
        draw_boat(i, t);
        gfx_shadow_end();
    }
}

void boats_draw(float t) {
    for (int i = 0; i < g_nboats; i++) {
        const Boat* b = &g_boat[i];
        if (!b->used || (b->sinking && b->sink_t > SWIM_END) || !b->visible) continue;
        draw_boat(i, t);
    }
    for (int k = 0; k < MAX_BALLS; k++) {
        const Ball* B = &g_ball[k];
        if (!B->used) continue;
        Mtx m;
        sk_trs(m, to_world(B->x, B->y, B->z), v3(0, 0, 0), v3(1.1f, 1.1f, 1.1f));
        gfx_draw_unlit(s_m_ball, m, SHOT_HOT);
    }
    for (int k = 0; k < MAX_SHELLS; k++) {
        const Shell* S = &g_shell[k];
        if (!S->used) continue;
        float u = S->t / S->dur;
        Mtx m;
        sk_trs(m, to_world(lerpf(S->x0, S->x1, u), 0.9f + 22.0f * u * (1 - u), lerpf(S->z0, S->z1, u)), v3(0, 0, 0), v3(1.4f, 1.4f, 1.4f));
        gfx_draw_unlit(s_m_ball, m, SHOT_HOT);
    }
    for (int k = 0; k < MAX_MINES; k++) {
        const Mine* M = &g_mine[k];
        if (!M->used) continue;
        Mtx m;
        float bob = water_level(M->x, M->z) + 0.03f * sinf(t * 2.2f + k);
        sk_trs(m, to_world(M->x, bob + 0.02f, M->z), v3(0.08f * sinf(t * 1.7f + k), M->t * 0.3f, 0.08f * cosf(t * 1.3f + k)), v3(1, 1, 1));
        gfx_draw(s_m_mine, m, WHITE);
    }
    for (int k = 0; k < MAX_DEBRIS; k++) {
        Debris* d = &s_deb[k];
        if (!d->used) continue;
        float s = d->scale * (1 - smoothstep(d->life - 0.8f, d->life, d->t));
        if (s < 0.02f) continue;
        Mtx m;
        sk_trs(m, d->pos, d->rot, v3(s, s, s));
        if (d->tx) sk_draw(d->m, m, d->tx, d->tint);
        else gfx_draw(d->m, m, d->tint);
    }
}

// soft elongated contact shadow on the water, pushed away from the key light
static void shadow_quad(float x, float z, float y, float yaw, float len, float wid, float alpha) {
    if (alpha <= 0.01f) return;
    Mtx view;
    gfx_view_mtx(view);
    GX_LoadPosMtxImm(view, GX_PNMTX1);
    GX_SetCurrentMtx(GX_PNMTX1);
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    tex_bind(&g_tex_dot, GX_TEXMAP0);
    GX_SetNumTevStages(1);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_RASC);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    float s = sinf(yaw), c = cosf(yaw);
    V3 ctr = to_world(x - g_key_to.x * 0.35f, y, z - g_key_to.z * 0.35f);
    V3 f = v3(s * len, 0, c * len), r = v3(c * wid, 0, -s * wid);
    V3 q[4] = {v3_sub(v3_sub(ctr, f), r), v3_add(v3_sub(ctr, f), r), v3_add(v3_add(ctr, f), r), v3_sub(v3_add(ctr, f), r)};
    static const float uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    GXColor col = rgba(8, 14, 30, (u8)(saturate(alpha) * 255));
    GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
    for (int k = 0; k < 4; k++) {
        GX_Position3f32(q[k].x, q[k].y, q[k].z);
        GX_Color4u8(col.r, col.g, col.b, col.a);
        GX_TexCoord2f32(uv[k][0], uv[k][1]);
    }
    GX_End();
    gfx_count(2, 1);
}

void boats_draw_after_water(float t) {
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    gfx_cull(GX_CULL_NONE);
    for (int i = 0; i < g_nboats; i++) {
        const Boat* b = &g_boat[i];
        if (!b->used || s_shadow[i] < 0 || (b->sinking && b->sink_t > 1.6f)) continue;
        float a = b->sinking ? 0.42f * (1 - b->sink_t / 1.6f) : 0.42f;
        gfx_shadow_cast(s_shadow[i], g_org.y + water_crest(b->x, b->z, 1.4f * b->scl), a);
    }
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    gfx_cull(GX_CULL_NONE);
    for (int k = 0; k < MAX_BALLS; k++) {
        const Ball* B = &g_ball[k];
        if (!B->used) continue;
        float y = water_crest(B->x, B->z, 0.3f);
        shadow_quad(B->x + g_key_to.x * 0.35f, B->z + g_key_to.z * 0.35f, y, 0, 0.26f, 0.26f, 0.55f * (0.4f + 0.6f * B->y / BALL_Y));
    }
    gfx_cull(GX_CULL_BACK);
    // where a mortar shell will land: a warning ring the size of the blast, another closing on it
    int ns = 0;
    for (int k = 0; k < MAX_SHELLS; k++) ns += g_shell[k].used;
    if (ns) {
        gfx_quads_begin(&g_tx_ring, ns * 2);
        for (int k = 0; k < MAX_SHELLS; k++) {
            const Shell* S = &g_shell[k];
            if (!S->used) continue;
            float u = S->t / S->dur, r = lerpf(3.4f, 0.5f, u);
            V3 p = to_world(S->x1, water_crest(S->x1, S->z1, 1.3f), S->z1);
            gfx_quad_ground(p, 1.5f, 1.5f, rgba(255, 84, 56, (u8)(170 + 70 * sinf(t * 14))));
            gfx_quad_ground(v3_add(p, v3(0, 0.01f, 0)), r, r, rgba(255, 176, 120, (u8)(60 + 170 * u)));
        }
        gfx_quads_end();
    }
    // muzzle flashes and armed mine beacons
    gfx_blend(BLEND_ADD);
    for (int i = 0; i < g_nboats; i++) {
        const Boat* b = &g_boat[i];
        if (!b->used || b->flash <= 0) continue;
        float mx, mz;
        boat_muzzle(b, &mx, &mz);
        V3 p = to_world(mx + sinf(b->turret) * 0.15f, BALL_Y + 0.05f, mz + cosf(b->turret) * 0.15f);
        gfx_billboard(p, 1.1f * b->flash, 1.1f * b->flash, 0, rgba(255, 210, 140, (u8)(220 * b->flash)), NULL);
        gfx_billboard(p, 0.45f, 0.45f, 0, rgba(255, 250, 230, (u8)(255 * b->flash)), NULL);
    }
    // heated shot glows and leaves a streak in its owner's color
    int nq = 0;
    for (int k = 0; k < MAX_BALLS; k++) nq += g_ball[k].used ? TRAIL_N + 2 : 0;
    for (int k = 0; k < MAX_SHELLS; k++) nq += g_shell[k].used ? 2 : 0;
    for (int k = 0; k < MAX_MINES; k++) nq += g_mine[k].used ? 2 : 0;
    if (nq) {
        const V3 eye = gfx_current_camera()->eye;
        gfx_quads_begin(&g_tex_dot, nq);
        for (int k = 0; k < MAX_BALLS; k++) {
            const Ball* B = &g_ball[k];
            if (!B->used) continue;
            GXColor tail = g_boat[B->owner].kind == BK_SKIFF ? color_lerp(PLAYER_COLORS[B->owner & 3], rgb(255, 150, 80), 0.35f) : rgb(255, 104, 60);
            for (int n = 1; n < TRAIL_N; n++) {
                float u = 1 - (float)n / TRAIL_N;
                gfx_quad(s_trail[k][n], 0.22f + 0.4f * u, 0.22f + 0.4f * u, 0, with_alpha(tail, 0.75f * u));
            }
            V3 p = to_world(B->x, B->y, B->z), near = v3_add(p, v3_scale(v3_norm(v3_sub(eye, p)), 0.3f));
            gfx_quad(s_trail[k][0], 0.6f, 0.6f, 0, with_alpha(tail, 0.6f));
            gfx_quad(p, 1.7f, 1.7f, 0, rgba(255, 140, 64, 130));
            gfx_quad(near, 0.42f, 0.42f, 0, rgba(255, 226, 150, 235));
        }
        for (int k = 0; k < MAX_SHELLS; k++) {
            const Shell* S = &g_shell[k];
            if (!S->used) continue;
            float u = S->t / S->dur;
            V3 p = to_world(lerpf(S->x0, S->x1, u), 0.9f + 22.0f * u * (1 - u), lerpf(S->z0, S->z1, u));
            gfx_quad(p, 2.1f, 2.1f, 0, rgba(255, 140, 64, 130));
            gfx_quad(v3_add(p, v3_scale(v3_norm(v3_sub(eye, p)), 0.36f)), 0.56f, 0.56f, 0, rgba(255, 226, 150, 235));
        }
        for (int k = 0; k < MAX_MINES; k++) {
            const Mine* M = &g_mine[k];
            if (!M->used) continue;
            // the beacon lights the water round an armed mine
            float blink = M->armed ? (sinf(t * (M->life - M->t < 2.5f ? 20.0f : 7.0f) + k) > 0.2f ? 1.0f : 0.25f) : 0.25f, y = water_level(M->x, M->z);
            gfx_quad(to_world(M->x, y + MINE_R + 0.08f, M->z), 0.62f, 0.62f, 0, rgba(255, 76, 52, (u8)(235 * blink)));
            gfx_quad_ground(to_world(M->x, water_crest(M->x, M->z, 0.7f), M->z), 1.05f, 1.05f, rgba(255, 60, 40, (u8)(M->armed ? 40 + 70 * blink : 0)));
        }
        gfx_quads_end();
    }
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

// aim guide for a human skipper: dots from the muzzle to the first wall, then a faint ghost of
// the bank, so a first-timer can see the cushion shot before taking it
void boat_draw_aim(int i, float alpha) {
    const Boat* b = &g_boat[i];
    if (!b->used || !b->alive || alpha <= 0.01f) return;
    static V3 pts[64];
    static float al[64];
    int n = 0;
    float x, z;
    boat_muzzle(b, &x, &z);
    float dx = sinf(b->turret), dz = cosf(b->turret), travel = 0, next = 0.35f, nx, nz;
    int bounce = 0;
    float ghost = 0;
    for (int step = 0; step < 220 && n < 64; step++) {
        x += dx * 0.12f;
        z += dz * 0.12f;
        travel += 0.12f;
        if (bounce) ghost += 0.12f;
        int ob = arena_ball_hit(x, z, BALL_R, &nx, &nz);
        if (ob >= 0) {
            if (bounce || g_arena.obs[ob].kind == OB_CRATES || g_arena.obs[ob].kind == OB_BARRELS) break;
            float vn = dx * nx + dz * nz;
            dx -= 2 * vn * nx;
            dz -= 2 * vn * nz;
            x += nx * 0.06f;
            z += nz * 0.06f;
            bounce = 1;
            next = travel + 0.5f;
            continue;
        }
        if (bounce && ghost > 4.2f) break;
        if (travel >= next) {
            pts[n] = to_world(x, BALL_Y, z);
            al[n] = bounce ? 0.42f * (1 - ghost / 4.2f) : 0.85f * (1 - smoothstep(14.0f, 26.0f, travel));
            n++;
            next = travel + 0.5f;
        }
    }
    if (n == 0) return;
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    GXColor c = color_lerp(PLAYER_COLORS[b->slot & 3], WHITE, 0.35f);
    gfx_quads_begin(&g_tex_dot, n);
    for (int k = 0; k < n; k++) gfx_quad(pts[k], 0.26f, 0.26f, 0, with_alpha(c, al[k] * alpha));
    gfx_quads_end();
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

// a fishing skiff riding its mooring: no crew, no gun, faded paint
void boat_draw_moored(float x, float z, float yaw, float t) {
    Mtx m, l, w;
    float bob = 0.03f * sinf(t * 1.4f + x);
    sk_trs(m, to_world(x, water_level(x, z) * 0.8f + bob, z), v3(0.02f * sinf(t * 1.1f + z), yaw, 0.04f * sinf(t * 0.9f + x)),
           v3(BOAT_SCALE * 1.1f, BOAT_SCALE * 1.1f, BOAT_SCALE * 1.1f));
    gfx_draw(s_m_low, m, WHITE);
    gfx_gloss(0.4f);
    gfx_draw(s_m_paint, m, rgb(196, 190, 176));
    gfx_gloss(0.0f);
    sk_draw(s_m_deck, m, &g_tx_wood, WHITE);
    gfx_draw(s_m_fit, m, WHITE);
    V3 st = hull_pt(0, 6);
    mtx_trs(l, v3(0, st.y - 0.05f, st.z + 0.02f), 0.3f, v3(1, 1, 1));
    mtx_mul(w, m, l);
    gfx_draw(s_m_motor, w, WHITE);
}
