// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// the beach stage used by the results podium and the party ceremony: a boarded deck on the
// sand facing the bay, white blocks with metal caps and numbered plates, and the champion's cup
#include "stage.h"
#include "../core/mem.h"
#include "../core/world_life.h"

#include <stdio.h>

#define HALF 0.53f          // blocks: half-width of the square their corner radius is added to
#define CAP_H 0.115f
#define DECK_R 3.5f
#define CUP_COLUMN 0.27f
#define PLATE_W 0.6f

typedef enum { GOLD, SILVER, BRONZE, METALS } Metal;

static Mesh *s_base, *s_deck, *s_ring, *s_body, *s_cap[METALS], *s_plate[METALS], *s_column, *s_column_cap, *s_cup, *s_plinth, *s_figure;
static Texture s_boards;
static bool s_built;
static int s_shadow = -1;

// ---------------------------------------------------------------- shapes

// one ring of a profile; METAL(m) in place of a colour takes the tone of whatever the surface faces
typedef struct { float r, y; GXColor c; } Ring;
#define METAL(m) rgba(m, 0, 0, 0)

// polished metal: dark underneath, warm in the middle, the sky on top
static GXColor metal(int m, float ny) {
    static const float at[5] = {-1, -0.5f, 0, 0.5f, 1};
    static const u8 tone[METALS][5][3] = {
        {{138, 78, 14}, {196, 128, 30}, {248, 194, 66}, {255, 226, 124}, {255, 243, 188}},
        {{88, 98, 120}, {138, 150, 172}, {204, 213, 228}, {234, 239, 247}, {255, 255, 255}},
        {{98, 48, 22}, {150, 84, 44}, {214, 140, 86}, {240, 178, 124}, {255, 216, 178}},
    };
    int i = ny < at[1] ? 0 : ny < at[2] ? 1 : ny < at[3] ? 2 : 3;
    float k = saturate((ny - at[i]) / (at[i + 1] - at[i]));
    const u8 *a = tone[m][i], *b = tone[m][i + 1];
    return rgb((u8)lerpf(a[0], b[0], k), (u8)lerpf(a[1], b[1], k), (u8)lerpf(a[2], b[2], k));
}

static GXColor shade(GXColor c, V3 n) { return c.a ? c : metal(c.r, n.y); }

static void put(Mtx xf, V3 p, V3 n, GXColor c, float u, float v) {
    if (xf) { p = mtx_apply(xf, p); n = v3_norm(mtx_apply_dir(xf, n)); }
    mb_vert_uv(p, n, c, u, v);
}

// column j of an outline: a rectangle hx by hz (half sizes) with k steps round each corner, or a circle when both are 0
static int columns(float hx, float hz, int k) { return hx + hz > 0 ? 4 * (k + 1) : 4 * k; }
static V3 outline(float hx, float hz, int k, int j, V3* corner) {
    static const float sx[4] = {1, 1, -1, -1}, sz[4] = {1, -1, -1, 1};
    int step = hx + hz > 0 ? k + 1 : k, q = j / step;
    float a = 0.5f * PI_F * (q + (float)(j % step) / k);
    *corner = v3(sx[q] * hx, 0, sz[q] * hz);
    return v3(sinf(a), 0, cosf(a));
}

static bool slope(const Ring* p, int n, int i, float* nr, float* ny) {
    if (i < 0 || i + 1 >= n) return false;
    float dr = p[i + 1].r - p[i].r, dy = p[i + 1].y - p[i].y, l = sqrtf(dr * dr + dy * dy);
    if (l < 1e-5f) return false;
    *nr = dy / l; *ny = -dr / l;
    return true;
}

// carries a profile, bottom to top, round an outline: with hx = hz = 0 it is a lathe
static void sweep(Mtx xf, float hx, float hz, const Ring* p, int n, int k) {
    int cols = columns(hx, hz, k);
    for (int i = 0; i + 1 < n; i++) {
        float fr, fy;
        if (!slope(p, n, i, &fr, &fy)) continue;
        u16 base = mb_count();
        for (int e = 0; e < 2; e++) {
            // gentle bends share a normal, sharp ones keep a crisp edge
            float nr = fr, ny = fy, mr, my;
            if (slope(p, n, e ? i + 1 : i - 1, &mr, &my) && fr * mr + fy * my > 0.8f) { nr += mr; ny += my; }
            float l = sqrtf(nr * nr + ny * ny);
            const Ring* g = &p[i + e];
            for (int j = 0; j < cols; j++) {
                V3 c, o = outline(hx, hz, k, j, &c), nn = v3(o.x * nr / l, ny / l, o.z * nr / l);
                put(xf, v3(c.x + o.x * g->r, g->y, c.z + o.z * g->r), nn, shade(g->c, xf ? mtx_apply_dir(xf, nn) : nn), 0, 0);
            }
        }
        for (int j = 0; j < cols; j++) {
            int j1 = (j + 1) % cols;
            mb_quad(base + j, base + j1, base + cols + j1, base + cols + j);
        }
    }
}

// a flat face across an outline, shaded from its back edge (c0) to its front edge (c1)
static void lid(Mtx xf, float hx, float hz, float r, float y, int k, GXColor c0, GXColor c1, float uv) {
    int cols = columns(hx, hz, k);
    u16 mid = mb_count();
    put(xf, v3(0, y, 0), v3(0, 1, 0), color_lerp(c0, c1, 0.5f), 0, 0);
    for (int j = 0; j < cols; j++) {
        V3 c, o = outline(hx, hz, k, j, &c);
        float x = c.x + o.x * r, z = c.z + o.z * r;
        put(xf, v3(x, y, z), v3(0, 1, 0), color_lerp(c0, c1, 0.5f + 0.5f * z / (hz + r)), x * uv, z * uv);
    }
    for (int j = 0; j < cols; j++) mb_tri(mid, mid + 1 + j, mid + 1 + (j + 1) % cols);
}

// ---------------------------------------------------------------- deck

static u32 hash2(int x, int y) {
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
static float rnd(int x, int y) { return (hash2(x, y) & 1023) / 1023.0f; }

// value noise in 0..1 that repeats every px by py cells
static float vnoise(float x, float y, int px, int py) {
    int x0 = (int)floorf(x), y0 = (int)floorf(y), x1 = (x0 + 1) % px, y1 = (y0 + 1) % py;
    float fx = x - x0, fy = y - y0;
    x0 %= px; y0 %= py;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    return lerpf(lerpf(rnd(x0, y0), rnd(x1, y0), fx), lerpf(rnd(x0, y1), rnd(x1, y1), fx), fy);
}

// eight boards running up the picture, each cut once: 2.56 m of deck
static void make_boards(void) {
    enum { N = 256, W = 32 };
    u8* px = pi_alloc(N * N * 4, 32, "stage boards");
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            int b = x / W, cut = (int)(rnd(b, 91) * 200) + ((b & 1) ? 128 : 0);
            float in = x % W + 0.5f, side = minf(in, W - in);
            int along = (y - cut + 2 * N) % N;
            float end = minf(along + 0.5f, N - along - 0.5f);
            float tone = (rnd(b, 17) - 0.5f) * 0.13f, warm = (rnd(b, 53) - 0.5f) * 0.06f;
            float grain = vnoise(x * 0.5f, y / 32.0f + b * 3, N / 2, N / 32) * 0.6f + vnoise(x * 0.25f, y / 64.0f, N / 4, N / 64) * 0.4f;
            float k = 1 + tone + (grain - 0.5f) * 0.12f;
            float gap = 1 - saturate((minf(side, end * 1.3f) - 0.6f) / 1.3f);
            k *= 1 - 0.46f * gap;
            u8* p = px + (y * N + x) * 4;
            p[0] = (u8)clampf(222 * (k + warm), 0, 255);
            p[1] = (u8)clampf(180 * k, 0, 255);
            p[2] = (u8)clampf(132 * (k - warm), 0, 255);
            p[3] = 255;
        }
    tex_create_mip(&s_boards, N, N, px, GX_TF_RGB565, true, 5);
    pi_free(px);
}

static void build_deck(void) {
    const GXColor slate = rgb(58, 70, 92), slate_lit = rgb(84, 98, 124), glow = rgb(96, 178, 206), rim = rgb(250, 250, 252), rim_lo = rgb(206, 214, 228);
    const Ring step[] = {
        {4.2f, -0.4f, slate}, {4.2f, 0.05f, slate}, {4.16f, 0.085f, slate_lit}, {4.0f, 0.085f, slate_lit}, {3.8f, 0.085f, glow},
        {3.8f, 0.085f, rim_lo}, {3.8f, 0.145f, rim}, {3.765f, STAGE_FLOOR, rim}, {DECK_R, STAGE_FLOOR, rim},
    };
    mb_begin(0);
    sweep(NULL, 0, 0, step, ARRAY_LEN(step), 16);
    s_base = mb_end();
    mb_begin(0);
    lid(NULL, 0, 0, DECK_R, STAGE_FLOOR, 16, WHITE, WHITE, 1 / 2.56f);
    s_deck = mb_end();
    mb_begin(0);
    Mtx m;
    mtx_trs(m, v3(0, 0.105f, 0), 0, v3(1, 1, 1));
    mb_torus(m, 3.815f, 0.022f, 64, 6, WHITE);
    s_ring = mb_end();
}

// ---------------------------------------------------------------- blocks

static const float PLATE_H[METALS] = {0.56f, 0.44f, 0.28f};

static void build_blocks(void) {
    const GXColor foot = rgb(196, 204, 222), low = rgb(236, 239, 247);
    const Ring body[] = {{0.12f, 0, foot}, {0.12f, 0.22f, low}, {0.12f, 1, WHITE}};
    mb_begin(0);
    sweep(NULL, HALF, HALF, body, ARRAY_LEN(body), 5);
    s_body = mb_end();
    mb_begin(0);
    const Ring column[] = {{CUP_COLUMN - 0.03f, 0, foot}, {CUP_COLUMN - 0.03f, 0.22f, low}, {CUP_COLUMN - 0.03f, 1, WHITE}};
    sweep(NULL, 0, 0, column, ARRAY_LEN(column), 8);
    s_column = mb_end();
    for (int i = 0; i <= METALS; i++) {
        // the last one tops the cup's round column
        bool round = i == METALS;
        GXColor c = METAL(round ? GOLD : i);
        float half = round ? 0 : HALF, r = round ? CUP_COLUMN - 0.15f : 0;
        const Ring cap[] = {
            {r + 0.115f, -CAP_H, c}, {r + 0.145f, -CAP_H, c}, {r + 0.16f, -CAP_H + 0.018f, c}, {r + 0.16f, -0.024f, c},
            {r + 0.136f, 0, c}, {r + 0.075f, 0, c}, {r + 0.068f, -0.006f, c},
        };
        mb_begin(0);
        sweep(NULL, half, half, cap, ARRAY_LEN(cap), round ? 8 : 5);
        lid(NULL, half, half, r + 0.068f, -0.006f, round ? 8 : 5, rgb(226, 230, 240), rgb(248, 249, 252), 0);
        *(round ? &s_column_cap : &s_cap[i]) = mb_end();
    }
    // number plates: a bevelled metal frame round a dark face, turned to look out of the block
    for (int i = 0; i < METALS; i++) {
        GXColor c = METAL(i);
        float r = 0.05f, hx = PLATE_W * 0.5f - r, hz = PLATE_H[i] * 0.5f - r;
        const Ring frame[] = {{r, 0, c}, {r, 0.014f, c}, {r - 0.01f, 0.024f, c}, {r - 0.026f, 0.024f, c}, {r - 0.036f, 0.012f, c}};
        Mtx m;
        mtx_trs_local(m, v3(0, 0, 0), v3(PI_F * 0.5f, 0, 0), v3(1, 1, 1));
        mb_begin(0);
        sweep(m, hx, hz, frame, ARRAY_LEN(frame), 4);
        lid(m, hx, hz, r - 0.036f, 0.012f, 4, rgb(48, 62, 88), rgb(17, 23, 37), 0);
        s_plate[i] = mb_end();
    }
    // stands in for a peb in the stage's one soft shadow
    mb_begin(0);
    Mtx m;
    mb_capsule(NULL, 0.24f, 0.3f, 8, WHITE);
    mtx_trs(m, v3(0, 0.98f, 0), 0, v3(0.34f, 0.32f, 0.34f));
    mb_sphere(m, 8, 6, WHITE);
    s_figure = mb_end();
}

// ---------------------------------------------------------------- the cup

// a point on the curve through p[1] and p[2], the way bent by p[0] and p[3]
static V3 bend(const V3* p, float t) {
    float t2 = t * t, t3 = t2 * t;
    return v3_add(v3_add(v3_scale(p[0], 0.5f * (2 * t2 - t3 - t)), v3_scale(p[1], 0.5f * (3 * t3 - 5 * t2 + 2))),
                  v3_add(v3_scale(p[2], 0.5f * (4 * t2 - 3 * t3 + t)), v3_scale(p[3], 0.5f * (t3 - t2))));
}

static void handle(float side) {
    static const V3 way[7] = {{0.12f, 0.8f, 0}, {0.236f, 0.815f, 0}, {0.362f, 0.835f, 0}, {0.412f, 0.735f, 0}, {0.342f, 0.63f, 0}, {0.196f, 0.565f, 0}, {0.06f, 0.55f, 0}};
    enum { STEPS = 16, SIDES = 8 };
    V3 mid[STEPS + 1];
    for (int i = 0; i <= STEPS; i++) {
        int s = i < STEPS ? i / (STEPS / 4) : 3;
        mid[i] = bend(&way[s], (float)(i - s * (STEPS / 4)) / (STEPS / 4));
        mid[i].x *= side;
    }
    u16 base = mb_count();
    for (int i = 0; i <= STEPS; i++) {
        V3 along = v3_norm(v3_sub(mid[clampi(i + 1, 0, STEPS)], mid[clampi(i - 1, 0, STEPS)])), out = v3(along.y, -along.x, 0);
        float r = 0.019f + 0.008f * sinf(PI_F * i / STEPS);
        for (int j = 0; j < SIDES; j++) {
            float q = TAU_F * j / SIDES;
            V3 n = v3_add(v3_scale(out, cosf(q)), v3(0, 0, sinf(q)));
            mb_vert(v3_add(mid[i], v3_scale(n, r)), n, metal(GOLD, n.y));
        }
    }
    for (int i = 0; i < STEPS; i++)
        for (int j = 0; j < SIDES; j++) {
            u16 a = base + i * SIDES + j, b = base + i * SIDES + (j + 1) % SIDES;
            mb_quad(a, b, b + SIDES, a + SIDES);
        }
}

// a raised five-point star, one tone per facet
static void star(Mtx xf, float r, float depth) {
    for (int i = 0; i < 10; i++) {
        float a0 = PI_F * 0.5f + i * PI_F / 5, a1 = a0 + PI_F / 5, r0 = i & 1 ? r * 0.44f : r, r1 = i & 1 ? r : r * 0.44f;
        V3 p0 = v3(cosf(a0) * r0, sinf(a0) * r0, 0), p1 = v3(cosf(a1) * r1, sinf(a1) * r1, 0), c = v3(0, 0, depth);
        V3 n = v3_norm(v3_cross(v3_sub(p0, c), v3_sub(p1, c)));
        GXColor col = i & 1 ? rgb(255, 250, 222) : rgb(255, 224, 128);
        u16 b = mb_count();
        put(xf, c, n, col, 0, 0);
        put(xf, p0, n, col, 0, 0);
        put(xf, p1, n, col, 0, 0);
        mb_tri(b, b + 1, b + 2);
    }
}

static void build_cup(void) {
    const GXColor dark = rgb(30, 38, 56), edge = rgb(74, 88, 116), g = METAL(GOLD), in0 = rgb(214, 146, 34), in1 = rgb(112, 62, 8);
    const Ring plinth[] = {{0.05f, 0, dark}, {0.055f, 0.012f, dark}, {0.055f, 0.15f, dark}, {0.055f, 0.15f, edge}, {0.036f, 0.17f, edge}};
    mb_begin(0);
    sweep(NULL, 0.16f, 0.16f, plinth, ARRAY_LEN(plinth), 4);
    lid(NULL, 0.16f, 0.16f, 0.036f, 0.17f, 4, dark, dark, 0);
    Mtx m;
    // the name plaque
    const Ring tag[] = {{0.012f, 0, g}, {0.012f, 0.006f, g}, {0.006f, 0.01f, g}};
    for (int s = -1; s <= 1; s += 2) {
        mtx_trs_local(m, v3(0, 0.078f, s * 0.214f), v3(s * PI_F * 0.5f, 0, 0), v3(1, 1, 1));
        sweep(m, 0.148f, 0.038f, tag, ARRAY_LEN(tag), 2);
        lid(m, 0.148f, 0.038f, 0.006f, 0.01f, 2, rgb(255, 232, 150), rgb(240, 184, 62), 0);
    }
    s_plinth = mb_end();
    const Ring cup[] = {
        {0.158f, 0.17f, g}, {0.166f, 0.182f, g}, {0.156f, 0.2f, g}, {0.108f, 0.222f, g}, {0.062f, 0.252f, g}, {0.04f, 0.295f, g}, {0.036f, 0.338f, g},
        {0.036f, 0.338f, g}, {0.058f, 0.35f, g}, {0.071f, 0.374f, g}, {0.058f, 0.398f, g}, {0.038f, 0.41f, g},
        {0.038f, 0.41f, g}, {0.05f, 0.432f, g}, {0.1f, 0.452f, g}, {0.157f, 0.492f, g}, {0.199f, 0.55f, g}, {0.225f, 0.625f, g}, {0.239f, 0.71f, g},
        {0.248f, 0.8f, g}, {0.254f, 0.845f, g}, {0.254f, 0.845f, g}, {0.27f, 0.858f, g}, {0.275f, 0.874f, g}, {0.265f, 0.888f, g}, {0.246f, 0.888f, g},
        {0.246f, 0.888f, in0}, {0.236f, 0.84f, in0}, {0.21f, 0.7f, in1}, {0.12f, 0.58f, in1}, {0, 0.55f, in1},
    };
    mb_begin(0);
    sweep(NULL, 0, 0, cup, ARRAY_LEN(cup), 7);
    handle(1);
    handle(-1);
    for (int s = 0; s < 2; s++) {
        mtx_trs_local(m, v3(0, 0.695f, s ? -0.233f : 0.233f), v3(0.13f, s ? PI_F : 0, 0), v3(1, 1, 1));
        star(m, 0.098f, 0.03f);
    }
    s_cup = mb_end();
}

static void build(void) {
    if (s_built) return;
    s_built = true;
    make_boards();
    build_deck();
    build_blocks();
    build_cup();
}

void stage_prebuild(void) { build(); }

// ---------------------------------------------------------------- place and camera

// the stage sits in the beach clearing, the camera on the land side looking out over the bay
static V3 stage_origin(void) {
    V3 b = world_spot(SPOT_BEACH);
    return v3(b.x, world_island_height(b.x, b.z), b.z);
}
static V3 sea_dir(void) { float y = world_spot_yaw(SPOT_BEACH); return v3(sinf(y), 0, cosf(y)); }
static float stage_yaw(void) { V3 d = sea_dir(); return atan2f(-d.x, -d.z); }
V3 stage_side(void) { V3 d = sea_dir(); return v3(-d.z, 0, d.x); }

V3 stage_point(float side, float up, float fwd) {
    return v3_add(stage_origin(), v3_add(v3_scale(stage_side(), side), v3_add(v3(0, up, 0), v3_scale(sea_dir(), -fwd))));
}

// islanders gather round the deck, the side toward the camera left open
void stage_audience(bool on) {
    world_life_players(g_flow.setup.peb, g_flow.setup.count);
    world_life_focus(stage_origin(), on ? 4.25f : 0);
}

float stage_yaw_to_camera(V3 pos) {
    const Camera* c = gfx_current_camera();
    return atan2f(c->eye.x - pos.x, c->eye.z - pos.z);
}

void stage_camera(Camera* c, V3 target, float dist, float height, float yaw_off, float fov) {
    V3 f = v3_scale(sea_dir(), -1), s = stage_side();
    V3 dir = v3_add(v3_scale(f, cosf(yaw_off)), v3_scale(s, sinf(yaw_off)));
    c->eye = v3_add(target, v3_add(v3_scale(dir, dist), v3(0, height, 0)));
    c->eye.y = maxf(c->eye.y, world_island_height(c->eye.x, c->eye.z) + 1.0f);
    c->target = target;
    c->up = v3(0, 1, 0);
    c->fovy = fov;
    c->znear = 0.2f;
    c->zfar = 600;
}

// ---------------------------------------------------------------- drawing

void stage_shadow_begin(float side, float radius) { build(); s_shadow = gfx_shadow_begin(stage_point(side, 1.1f, 0), radius); }
void stage_shadow_end(void) { if (s_shadow >= 0) gfx_shadow_end(); }

void stage_draw_figure(V3 pos) {
    Mtx m;
    mtx_trs(m, pos, 0, v3(1, 1, 1));
    gfx_draw(s_figure, m, WHITE);
}

void stage_draw_world(void) {
    build();
    world_draw_sky();
    world_draw_island();
    Mtx m;
    V3 o = stage_origin();
    gfx_shadow_blob(o, 5.0f, 0.4f);
    mtx_trs(m, o, stage_yaw(), v3(1, 1, 1));
    gfx_draw(s_base, m, WHITE);
    gfx_draw_tex(s_deck, m, &s_boards, WHITE, true);
    gfx_draw_unlit(s_ring, m, rgb(80, 210, 250));
    if (s_shadow >= 0) gfx_shadow_cast(s_shadow, o.y + STAGE_FLOOR - 0.024f, 0.42f);
    s_shadow = -1;
}

static void column(const Mesh* body, const Mesh* cap, V3 foot, float height) {
    Mtx m;
    mtx_trs(m, foot, stage_yaw(), v3(1, height - CAP_H + 0.004f, 1));
    gfx_gloss(0.2f);
    gfx_draw(body, m, WHITE);
    mtx_trs(m, v3(foot.x, foot.y + height, foot.z), stage_yaw(), v3(1, 1, 1));
    gfx_gloss(0.7f);
    gfx_draw(cap, m, WHITE);
}

void stage_draw_block(float side, float height, int place) {
    if (height <= CAP_H) return;
    build();
    int k = clampi(place, 1, METALS) - 1;
    V3 p = stage_point(side, STAGE_FLOOR, 0);
    gfx_shadow_blob(p, 1.02f, 0.5f);
    column(s_body, s_cap[k], p, height);
    Mtx m;
    mtx_trs(m, stage_point(side, STAGE_FLOOR + (height - CAP_H) * 0.5f, HALF + 0.12f), stage_yaw(), v3(1, 1, 1));
    gfx_gloss(0.35f);
    gfx_draw(s_plate[k], m, WHITE);
    gfx_gloss(0);
    char n[4];
    snprintf(n, sizeof n, "%d", k + 1);
    text_font(FONT_DISPLAY);
    float size = PLATE_H[k] * 1.02f;
    m[0][3] += m[0][2] * 0.014f; m[2][3] += m[2][2] * 0.014f;
    text_in_world(n, m, size, ALIGN_CENTER, metal(k, 0.25f));
    text_font(FONT_UI);
}

void stage_draw_trophy(float side, float fwd, float height, float scale, float yaw, const char* name) {
    build();
    V3 p = stage_point(side, STAGE_FLOOR, fwd);
    gfx_shadow_blob(p, 0.5f, 0.5f);
    column(s_column, s_column_cap, p, height);
    Mtx m;
    p.y += height - 0.006f;
    gfx_shadow_blob(v3(p.x, p.y - 0.02f, p.z), 0.24f * scale, 0.5f);
    mtx_trs(m, p, stage_yaw() + yaw, v3(scale, scale, scale));
    gfx_gloss(0.4f);
    gfx_draw(s_plinth, m, WHITE);
    gfx_gloss(0.9f);
    gfx_draw(s_cup, m, WHITE);
    gfx_gloss(0);
    if (!name) return;
    Mtx at, tag;
    mtx_trs(at, v3(0, 0.078f, 0.2262f), 0, v3(1, 1, 1));
    mtx_mul(tag, m, at);
    text_font(FONT_UI);
    text_in_world(name, tag, minf(0.062f, 0.062f * 0.27f / maxf(0.01f, text_width(name, 0.062f))), ALIGN_CENTER, rgb(92, 52, 8));
}
