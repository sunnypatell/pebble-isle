// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// paint panic art: the plaza, its props, bombs, pickups, ground decals and the menu emblem
#include "paint.h"
#include "../../core/draw2d.h"
#include "../../core/mem.h"
#include "../../core/world.h"

#include <stdlib.h>

enum { M_FLOOR, M_CURB, M_RING, M_FOUNTAIN, M_WATER, M_PLANTER, M_SHRUB0, M_SHRUB1, M_SHRUB2, M_SHRUB3,
       M_CRATE, M_BENCH, M_LAMP, M_GLOBE, M_POST, M_BUNTING, M_CAN0, M_CAN1, M_CAN2, M_CAN3, M_PUDDLE0,
       M_PUDDLE1, M_PUDDLE2, M_PUDDLE3, M_BOMB, M_BAND, M_ROLLER_BODY, M_ROLLER_HANDLE, M_PK_ROLLER,
       M_PK_SNEAKER, M_BRUSH, M_COUNT };
static Mesh* s_m[M_COUNT];

#define TERRACOTTA rgb(214, 128, 88)
#define IRON       rgb(52, 88, 96)
#define WOOD       rgb(196, 140, 84)
#define WOOD_DARK  rgb(150, 98, 54)

static const V3 UP = {0, 1, 0};

// rounded-square outline pushed out by off; normals point outward
#define OUT_K 10
#define OUT_N (4 * (OUT_K + 1))
static void outline(float off, V3* p, V3* n) {
    static const float cs[4][2] = {{1, 1}, {-1, 1}, {-1, -1}, {1, -1}};
    float k = ARENA_HALF - ARENA_CORNER, r = ARENA_CORNER + off;
    int i = 0;
    for (int c = 0; c < 4; c++)
        for (int s = 0; s <= OUT_K; s++) {
            float th = (c + (float)s / OUT_K) * 0.5f * PI_F;
            n[i] = v3(cosf(th), 0, sinf(th));
            p[i] = v3(cs[c][0] * k + n[i].x * r, 0, cs[c][1] * k + n[i].z * r);
            i++;
        }
}

// ---- procedural paving: running-bond stone with grout, bevels, mottling and grain ----
static Texture s_pave, s_grain;
#define PAVE_N 256
#define PAVE_UNITS 5.0f      // one texture repeat covers 5 x 5 units (4 x 4 stones)

static u32 hash2(int x, int y) {
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

// tileable value noise with integer period
static float vnoise(float x, float y, int period) {
    int ix = (int)floorf(x), iy = (int)floorf(y);
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    float v[4];
    for (int k = 0; k < 4; k++) {
        int cx = ((ix + (k & 1)) % period + period) % period, cy = ((iy + (k >> 1)) % period + period) % period;
        v[k] = (hash2(cx, cy) & 1023) / 1023.0f;
    }
    return lerpf(lerpf(v[0], v[1], fx), lerpf(v[2], v[3], fx), fy);
}

static void build_textures(void) {
    u8* px = pi_alloc(PAVE_N * PAVE_N * 4, 32, "paving pixels");
    static const u8 tones[5][3] = {{228, 216, 194}, {216, 203, 180}, {234, 224, 204}, {208, 195, 172}, {222, 208, 186}};
    const int T = 64, GR = 2;
    for (int y = 0; y < PAVE_N; y++)
        for (int x = 0; x < PAVE_N; x++) {
            int row = y / T, off = (row & 1) ? T / 2 : 0;
            int xx = (x + off) % PAVE_N, col = xx / T;
            int lx = xx % T, ly = y % T;
            int d = lx < ly ? lx : ly;
            int d2 = (T - 1 - lx) < (T - 1 - ly) ? (T - 1 - lx) : (T - 1 - ly);
            u32 h = hash2(col + row * 7, row * 13 + 3);
            const u8* tc = tones[h % 5];
            float shade = 1.0f;
            float m = vnoise(x / 16.0f, y / 16.0f, PAVE_N / 16) - 0.5f, f = vnoise(x / 4.0f, y / 4.0f, PAVE_N / 4) - 0.5f;
            shade += m * 0.08f + f * 0.05f + ((hash2(x, y) & 255) / 255.0f - 0.5f) * 0.04f;
            // stones are slightly domed: lit on the top-left edges, darker toward the bottom-right
            if (d < 5) shade *= 1.0f + (5 - d) * 0.012f;
            if (d2 < 6) shade *= 1.0f - (6 - d2) * 0.022f;
            u8* o = px + (y * PAVE_N + x) * 4;
            bool grout = lx < GR || ly < GR;
            if (grout) {
                float g = 0.92f + f * 0.1f;
                o[0] = (u8)clampf(150 * g, 0, 255); o[1] = (u8)clampf(138 * g, 0, 255); o[2] = (u8)clampf(120 * g, 0, 255);
            } else {
                o[0] = (u8)clampf(tc[0] * shade, 0, 255); o[1] = (u8)clampf(tc[1] * shade, 0, 255); o[2] = (u8)clampf(tc[2] * shade, 0, 255);
            }
            o[3] = 255;
        }
    tex_create(&s_pave, PAVE_N, PAVE_N, px, GX_TF_RGB565, true, true);
    // grain: mid grey is neutral in the x2 detail stage
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float v = 128 + (vnoise(x / 3.0f, y / 3.0f, 64 / 3 + 1) - 0.5f) * 26 + ((hash2(x + 9, y + 5) & 255) / 255.0f - 0.5f) * 18;
            u8* o = px + (y * 64 + x) * 4;
            o[0] = o[1] = o[2] = o[3] = (u8)clampf(v, 0, 255);
        }
    tex_create(&s_grain, 64, 64, px, GX_TF_I8, true, true);
    pi_free(px);
}

const Texture* art_grain(void) { return &s_grain; }

static u16 vuv(V3 p, V3 n, GXColor c) { return mb_vert_uv(p, n, c, p.x / PAVE_UNITS + 0.5f, p.z / PAVE_UNITS + 0.5f); }

static void build_floor(void) {
    mb_begin(0);
    V3 p[OUT_N], n[OUT_N];
    outline(0.02f, p, n);
    u16 ctr = vuv(v3(0, 0.004f, 0), UP, WHITE);
    u16 first = mb_count();
    for (int i = 0; i < OUT_N; i++) vuv(v3(p[i].x, 0.004f, p[i].z), UP, WHITE);
    for (int i = 0; i < OUT_N; i++) mb_tri(ctr, first + (i + 1) % OUT_N, first + i);
    s_m[M_FLOOR] = mb_end(0);

    // inlaid terracotta bands around the fountain
    mb_begin(0);
    const int S = 48;
    for (int k = 0; k < 2; k++) {
        float r0 = k ? 2.35f : 1.7f, r1 = k ? 2.6f : 2.2f;
        GXColor c = k ? rgb(236, 206, 166) : rgb(198, 104, 70);
        u16 base = mb_count();
        for (int s = 0; s <= S; s++) {
            float a = TAU_F * s / S;
            vuv(v3(cosf(a) * r0, 0.008f, sinf(a) * r0), UP, c);
            vuv(v3(cosf(a) * r1, 0.008f, sinf(a) * r1), UP, c);
        }
        for (int s = 0; s < S; s++) {
            u16 a = base + s * 2;
            mb_quad(a, a + 2, a + 3, a + 1);
        }
    }
    s_m[M_RING] = mb_end(0);
}

// upright stone: the texture runs along the wall and up it
static u16 side_uv(V3 p, V3 n, GXColor c, float along) { return mb_vert_uv(p, n, c, along / PAVE_UNITS, p.y / PAVE_UNITS); }

// a slate court border with a crisp white line on its inner lip
static void build_curb(void) {
    V3 pi[OUT_N], ni[OUT_N], pl[OUT_N], nl[OUT_N], po[OUT_N], no[OUT_N];
    outline(-0.02f, pi, ni);
    outline(0.1f, pl, nl);
    outline(0.55f, po, no);
    float h = 0.26f, bottom = -1.6f, along = 0;
    GXColor top = rgb(176, 168, 154), side = rgb(138, 130, 118), line = rgb(198, 190, 176), in = rgb(232, 220, 200);
    mb_begin(0);
    for (int i = 0; i < OUT_N; i++) {
        int j = (i + 1) % OUT_N;
        // normals lean up to the sky, or this face shades to a black outline round the floor
        V3 up = v3(0, 0.9f, 0), nin = v3_norm(v3_sub(up, ni[i])), njn = v3_norm(v3_sub(up, ni[j])), noi = v3_norm(v3_add(up, no[i])), noj = v3_norm(v3_add(up, no[j]));
        float next = along + v3_dist(pi[i], pi[j]);
        V3 im = v3(pi[i].x, h, pi[i].z), jm = v3(pi[j].x, h, pi[j].z);
        mb_quad(side_uv(pi[i], nin, in, along), side_uv(pi[j], njn, in, next), side_uv(jm, njn, in, next), side_uv(im, nin, in, along));
        V3 il = v3(pl[i].x, h, pl[i].z), jl = v3(pl[j].x, h, pl[j].z);
        V3 io = v3(po[i].x, h, po[i].z), jo = v3(po[j].x, h, po[j].z);
        mb_quad(vuv(im, UP, line), vuv(jm, UP, line), vuv(jl, UP, line), vuv(il, UP, line));
        mb_quad(vuv(il, UP, top), vuv(jl, UP, top), vuv(jo, UP, top), vuv(io, UP, top));
        mb_quad(side_uv(v3(po[i].x, bottom, po[i].z), noi, side, along), side_uv(io, noi, side, along), side_uv(jo, noj, side, next),
                side_uv(v3(po[j].x, bottom, po[j].z), noj, side, next));
        along = next;
    }
    s_m[M_CURB] = mb_end(0);
}

// a thin wire along an arc from angle a0 to a1 round c, in the plane of u and v
static void wire(V3 c, V3 u, V3 v, float R, float a0, float a1, float r, GXColor col) {
    const int N = 10, K = 5;
    V3 w = v3_norm(v3_cross(u, v));
    u16 first = mb_count();
    for (int i = 0; i <= N; i++) {
        float a = lerpf(a0, a1, (float)i / N);
        V3 out = v3_add(v3_scale(u, cosf(a)), v3_scale(v, sinf(a))), p = v3_add(c, v3_scale(out, R));
        for (int k = 0; k <= K; k++) {
            float b = TAU_F * k / K;
            V3 n = v3_add(v3_scale(out, cosf(b)), v3_scale(w, sinf(b)));
            mb_vert(v3_add(p, v3_scale(n, r)), n, col);
        }
    }
    for (int i = 0; i < N; i++)
        for (int k = 0; k < K; k++) {
            u16 q = first + i * (K + 1) + k;
            mb_quad(q, q + K + 1, q + K + 2, q + 1);
        }
}

static void build_fountain(void) {
    Mtx m;
    GXColor st = rgb(222, 214, 200), lt = rgb(244, 239, 230), dk = rgb(198, 188, 172);
    mb_begin(0);
    mtx_trs(m, v3(0, 0, 0), 0, v3(1.68f, 0.12f, 1.68f)); mb_cylinder(m, 36, true, dk);
    mtx_trs(m, v3(0, 0, 0), 0, v3(1.55f, 0.55f, 1.55f)); mb_cylinder(m, 36, false, st);
    mtx_trs(m, v3(0, 0.55f, 0), 0, v3(1, 1, 1)); mb_torus(m, 1.46f, 0.12f, 36, 8, lt);
    mtx_trs(m, v3(0, 0.3f, 0), 0, v3(0.24f, 0.85f, 0.24f)); mb_cylinder(m, 16, false, st);
    mtx_trs(m, v3(0, 1.08f, 0), 0, v3(0.72f, 0.16f, 0.72f)); mb_cylinder(m, 24, true, st);
    mtx_trs(m, v3(0, 1.24f, 0), 0, v3(1, 1, 1)); mb_torus(m, 0.68f, 0.07f, 24, 6, lt);
    mtx_trs(m, v3(0, 1.0f, 0), 0, v3(0.4f, 0.1f, 0.4f)); mb_sphere(m, 16, 6, dk);
    mtx_trs(m, v3(0, 1.2f, 0), 0, v3(0.13f, 0.38f, 0.13f)); mb_cylinder(m, 12, false, lt);
    mtx_trs(m, v3(0, 1.6f, 0), 0, v3(0.17f, 0.17f, 0.17f)); mb_sphere(m, 12, 8, lt);
    s_m[M_FOUNTAIN] = mb_end(0);
    // each pool darkens toward its rim, where it is deepest in shade
    mb_begin(0);
    static const float POOL[2][3] = {{0.45f, 0.2f, 1.42f}, {1.26f, 0.12f, 0.64f}};
    for (int k = 0; k < 2; k++) {
        const int S = 36;
        static const float RK[3] = {0, 0.72f, 1};
        static const u8 LUM[3] = {255, 236, 168};
        u16 first = mb_count();
        for (int r = 0; r < 3; r++)
            for (int i = 0; i <= S; i++) {
                float a = TAU_F * i / S, d = lerpf(POOL[k][1], POOL[k][2], RK[r]);
                mb_vert(v3(cosf(a) * d, POOL[k][0], sinf(a) * d), UP, rgb(LUM[r], LUM[r], LUM[r]));
            }
        for (int r = 0; r < 2; r++)
            for (int i = 0; i < S; i++) {
                u16 q = first + r * (S + 1) + i;
                mb_quad(q, q + 1, q + S + 2, q + S + 1);
            }
    }
    s_m[M_WATER] = mb_end(0);
}

static void build_planter(void) {
    Mtx m;
    mb_begin(0);
    mtx_trs(m, v3(0, 0.3f, 0), 0, v3(1, 1, 1)); mb_rounded_box(m, v3(1.46f, 0.6f, 1.46f), 0.1f, 3, TERRACOTTA);
    mtx_trs(m, v3(0, 0.62f, 0), 0, v3(1, 1, 1)); mb_rounded_box(m, v3(1.58f, 0.14f, 1.58f), 0.06f, 3, rgb(236, 158, 112));
    mtx_trs(m, v3(0, 0.66f, 0), 0, v3(1.32f, 0.1f, 1.32f)); mb_box(m, rgb(112, 78, 56));
    s_m[M_PLANTER] = mb_end(0);
    // shrub clusters with flowers, one flower palette per planter
    static const u32 petals[4][2] = {{0xff8fb8, 0xffffff}, {0xffd84a, 0xff7a5c}, {0xb98cff, 0xffffff}, {0xff6b6b, 0xffe0a0}};
    for (int v = 0; v < 4; v++) {
        Rng r = {0x51ab + v * 977};
        mb_begin(0);
        // leaves in clumps over a dome, darker low down and toward the soil
        for (int k = 0; k < 24; k++) {
            float t = (k + 0.5f) / 24, a = k * 2.39996f + 0.4f * rng_f(&r), ring = sqrtf(t) * 0.56f, y = 0.72f + 0.6f * (1 - t * t) + rng_range(&r, -0.04f, 0.04f);
            float sz = rng_range(&r, 0.19f, 0.27f) * (1.15f - 0.35f * t), l = 0.72f + 0.42f * (y - 0.72f) / 0.6f + rng_range(&r, -0.06f, 0.06f);
            mtx_trs(m, v3(cosf(a) * ring, y, sinf(a) * ring), a, v3(sz, sz * 0.85f, sz * 0.9f));
            mb_sphere(m, 8, 5, color_scale(k % 3 ? rgb(84, 158, 66) : rgb(112, 180, 78), l));
        }
        for (int k = 0; k < 9; k++) {
            float a = k * 2.39996f + rng_f(&r), t = (k + 0.7f) / 9.4f, rad = sqrtf(t) * 0.62f, y = 0.86f + 0.62f * (1 - t * t);
            GXColor c = hexc(petals[v][k % 2]);
            mtx_trs(m, v3(cosf(a) * rad, y, sinf(a) * rad), 0, v3(0.08f, 0.08f, 0.08f));
            mb_sphere(m, 6, 4, c);
            mtx_trs(m, v3(cosf(a) * (rad + 0.03f), y + 0.02f, sinf(a) * (rad + 0.03f)), 0, v3(0.035f, 0.035f, 0.035f));
            mb_sphere(m, 5, 3, rgb(255, 226, 90));
        }
        s_m[M_SHRUB0 + v] = mb_end(0);
    }
}

static void build_crate(void) {
    Mtx m;
    mb_begin(0);
    float s = 1.12f;
    mtx_trs(m, v3(0, s * 0.5f, 0), 0, v3(1, 1, 1)); mb_rounded_box(m, v3(s, s, s), 0.04f, 2, WOOD);
    // frame: corner posts plus top and bottom rims
    float e = s * 0.5f, w = 0.13f;
    for (int k = 0; k < 4; k++) {
        float x = (k & 1) ? e : -e, z = (k & 2) ? e : -e;
        mtx_trs(m, v3(x * 0.97f, s * 0.5f, z * 0.97f), 0, v3(w, s + 0.02f, w)); mb_box(m, WOOD_DARK);
    }
    for (int k = 0; k < 2; k++) {
        float y = k ? s - w * 0.5f : w * 0.5f;
        mtx_trs(m, v3(0, y, e * 0.97f), 0, v3(s, w, w)); mb_box(m, WOOD_DARK);
        mtx_trs(m, v3(0, y, -e * 0.97f), 0, v3(s, w, w)); mb_box(m, WOOD_DARK);
        mtx_trs(m, v3(e * 0.97f, y, 0), 0, v3(w, w, s)); mb_box(m, WOOD_DARK);
        mtx_trs(m, v3(-e * 0.97f, y, 0), 0, v3(w, w, s)); mb_box(m, WOOD_DARK);
    }
    // diagonal braces on the two faces the camera sees most
    mtx_trs_local(m, v3(0, s * 0.5f, e), v3(0, 0, 0.785f), v3(s * 1.12f, w * 0.8f, 0.05f)); mb_box(m, WOOD_DARK);
    mtx_trs_local(m, v3(e, s * 0.5f, 0), v3(0, 1.5708f, -0.785f), v3(s * 1.12f, w * 0.8f, 0.05f)); mb_box(m, WOOD_DARK);
    s_m[M_CRATE] = mb_end(0);
}

static void build_bench(void) {
    Mtx m;
    mb_begin(0);
    GXColor wood = rgb(206, 150, 92);
    for (int k = 0; k < 3; k++) {
        mtx_trs(m, v3(0, 0.46f, -0.18f + k * 0.17f), 0, v3(2.1f, 0.06f, 0.14f)); mb_box(m, wood);
    }
    for (int k = 0; k < 2; k++) {
        mtx_trs_local(m, v3(0, 0.66f + k * 0.2f, -0.29f - k * 0.036f), v3(-0.18f, 0, 0), v3(2.1f, 0.13f, 0.05f)); mb_box(m, wood);
    }
    for (int k = -1; k <= 1; k += 2) {
        mtx_trs(m, v3(k * 0.88f, 0.22f, 0), 0, v3(0.08f, 0.44f, 0.5f)); mb_box(m, IRON);
        mtx_trs(m, v3(k * 0.88f, 0.48f, -0.02f), 0, v3(0.09f, 0.06f, 0.6f)); mb_box(m, IRON);
        mtx_trs_local(m, v3(k * 0.88f, 0.7f, -0.33f), v3(-0.18f, 0, 0), v3(0.08f, 0.52f, 0.05f)); mb_box(m, IRON);
    }
    s_m[M_BENCH] = mb_end(0);
}

static void build_lamp(void) {
    Mtx m;
    mb_begin(0);
    mtx_trs(m, v3(0, 0, 0), 0, v3(0.2f, 0.22f, 0.2f)); mb_cylinder(m, 12, true, IRON);
    mtx_trs(m, v3(0, 0.22f, 0), 0, v3(0.14f, 0.12f, 0.14f)); mb_cone(m, 12, false, IRON);
    mtx_trs(m, v3(0, 0.2f, 0), 0, v3(0.065f, 2.6f, 0.065f)); mb_cylinder(m, 10, false, IRON);
    mtx_trs(m, v3(0, 2.78f, 0), 0, v3(1, 1, 1)); mb_torus(m, 0.13f, 0.035f, 12, 5, IRON);
    mtx_trs(m, v3(0, 3.18f, 0), 0, v3(0.2f, 0.16f, 0.2f)); mb_cone(m, 12, true, IRON);
    s_m[M_LAMP] = mb_end(0);
    mb_begin(0);
    mtx_trs(m, v3(0, 3.0f, 0), 0, v3(0.21f, 0.24f, 0.21f)); mb_sphere(m, 14, 10, rgb(255, 246, 214));
    s_m[M_GLOBE] = mb_end(0);
    mb_begin(0);
    mtx_trs(m, v3(0, 0, 0), 0, v3(0.14f, 0.16f, 0.14f)); mb_cylinder(m, 10, true, IRON);
    mtx_trs(m, v3(0, 0.1f, 0), 0, v3(0.055f, 2.55f, 0.055f)); mb_cylinder(m, 8, false, IRON);
    mtx_trs(m, v3(0, 2.68f, 0), 0, v3(0.1f, 0.1f, 0.1f)); mb_sphere(m, 10, 6, rgb(255, 214, 90));
    s_m[M_POST] = mb_end(0);
}

// one bunting span along +x, string at y = 0, sagging between two posts
#define SPAN_L 9.8f
static void build_bunting(void) {
    mb_begin(0);
    float sag = 0.55f;
    int nf = 17;
    for (int k = 0; k < nf; k++) {
        float x = SPAN_L * (k + 0.5f) / nf, u = x / SPAN_L;
        float y = -sag * 4 * u * (1 - u);
        static const u32 pal[3] = {0xf4f6f8, 0x29b6ec, 0x2b4a6f};
        GXColor c = hexc(pal[k % 3]);
        V3 a = v3(x - 0.2f, y, 0), b = v3(x + 0.2f, y, 0), t = v3(x, y - 0.46f, 0.02f);
        V3 nf3 = v3(0, 0.05f, 1), nb = v3(0, 0.05f, -1);
        mb_tri(mb_vert(a, nf3, c), mb_vert(t, nf3, c), mb_vert(b, nf3, c));
        mb_tri(mb_vert(a, nb, c), mb_vert(b, nb, c), mb_vert(t, nb, c));
    }
    // the string: thin two-sided ribbon
    int ns = 24;
    GXColor sc = rgb(250, 248, 240);
    u16 prev_a = 0, prev_b = 0;
    for (int k = 0; k <= ns; k++) {
        float x = SPAN_L * k / ns, u = x / SPAN_L, y = -sag * 4 * u * (1 - u);
        u16 a = mb_vert(v3(x, y + 0.025f, 0), v3(0, 0, 1), sc), b = mb_vert(v3(x, y - 0.015f, 0), v3(0, 0, 1), sc);
        if (k) { mb_quad(prev_b, b, a, prev_a); mb_quad(prev_a, a, b, prev_b); }
        prev_a = a; prev_b = b;
    }
    s_m[M_BUNTING] = mb_end(0);
}

static void build_cans(void) {
    Mtx m;
    for (int c = 0; c < MAX_PLAYERS; c++) {
        mb_begin(0);
        GXColor metal = rgb(214, 220, 228), paint = PLAYER_COLORS[c];
        mtx_trs(m, v3(0, 0, 0), 0, v3(0.24f, 0.38f, 0.24f)); mb_cylinder(m, 16, true, metal);
        mtx_trs(m, v3(0, 0.08f, 0), 0, v3(0.245f, 0.2f, 0.245f)); mb_cylinder(m, 16, false, paint);
        mtx_trs(m, v3(0, 0.38f, 0), 0, v3(1, 1, 1)); mb_torus(m, 0.22f, 0.025f, 16, 4, metal);
        mtx_trs(m, v3(0, 0.385f, 0), 0, v3(0.2f, 1, 0.2f)); mb_disc(m, 16, paint);
        // a drip running down the side
        mtx_trs(m, v3(0.2f, 0.3f, 0.12f), 0, v3(0.06f, 0.1f, 0.06f)); mb_capsule(m, 0.5f, 0.6f, 8, paint);
        wire(v3(0, 0.33f, 0), v3(1, 0, 0), v3_norm(v3(0, -0.62f, 0.78f)), 0.262f, 0, PI_F, 0.012f, rgb(120, 128, 140));
        s_m[M_CAN0 + c] = mb_end(0);
        // spilled puddle on the ground: an irregular blob
        mb_begin(0);
        Rng r = {0x77 + c * 31};
        GXColor tone = paint_color(c);
        const int S = 36;
        float ph = rng_range(&r, 0, TAU_F);
        static const float RK[4] = {0, 0.72f, 0.9f, 1}, LK[4] = {1.0f, 1.0f, 1.12f, 0.62f};
        for (int k = 0; k < 4; k++)
            for (int s = 0; s <= S; s++) {
                float a = TAU_F * s / S, rr = 0.42f * RK[k] * (1 + 0.18f * sinf(3 * a + ph) + 0.1f * sinf(5 * a + ph * 2));
                // light comes from the upper left, as on the painted floor
                float lit = k == 2 ? 0.34f * maxf(0, -cosf(a - 0.8f)) : 0;
                mb_vert(v3(cosf(a) * rr * 1.3f, 0.012f, sinf(a) * rr), UP, color_lerp(color_scale(tone, LK[k]), WHITE, lit));
            }
        for (int k = 0; k < 3; k++)
            for (int s = 0; s < S; s++) {
                u16 q = k * (S + 1) + s;
                mb_quad(q, q + 1, q + S + 2, q + S + 1);
            }
        s_m[M_PUDDLE0 + c] = mb_end(0);
    }
}

static void build_bombs(void) {
    Mtx m;
    mb_begin(0);
    mtx_trs(m, v3(0, 0, 0), 0, v3(0.27f, 0.25f, 0.27f)); mb_sphere(m, 14, 10, WHITE);
    mtx_trs(m, v3(0, 0.22f, 0), 0, v3(0.07f, 0.08f, 0.07f)); mb_cone(m, 8, false, WHITE);
    mtx_trs(m, v3(0, 0.32f, 0), 0, v3(0.06f, 0.05f, 0.06f)); mb_sphere(m, 8, 5, WHITE);
    s_m[M_BOMB] = mb_end(0);
    mb_begin(0);
    mtx_trs(m, v3(0, 0, 0), 0, v3(1, 1, 1)); mb_torus(m, 0.27f, 0.045f, 20, 6, rgb(255, 214, 64));
    mtx_trs_euler(m, v3(0, 0, 0), v3(1.5708f, 0, 0), v3(1, 1, 1)); mb_torus(m, 0.27f, 0.035f, 20, 6, rgb(255, 255, 255));
    s_m[M_BAND] = mb_end(0);
}

// a round bar between two points
static void rod(V3 a, V3 b, float r, GXColor c) {
    V3 d = v3_sub(b, a);
    float len = v3_len(d);
    Mtx m;
    mtx_trs_local(m, a, v3(acosf(clampf(d.y / len, -1, 1)), atan2f(d.x, d.z), 0), v3(r, len, r));
    mb_cylinder(m, 8, true, c);
}

static void build_rollers(void) {
    Mtx m;
    // held roller: body along local x in front of the peb, handle up to its hands
    mb_begin(0);
    mtx_trs_local(m, v3(-0.78f, 0.19f, 0.78f), v3(0, 0, -1.5708f), v3(0.19f, 1.56f, 0.19f)); mb_cylinder(m, 18, true, WHITE);
    s_m[M_ROLLER_BODY] = mb_end(0);
    mb_begin(0);
    GXColor metal = rgb(200, 206, 216);
    // axle through the sleeve, a bent arm round its right end, then the pole up to the hands
    V3 a = v3(0.86f, 0.19f, 0.78f), b = v3(0.86f, 0.42f, 0.66f), c = v3(0, 0.5f, 0.62f), d = v3(0, 0.98f, 0.24f);
    rod(v3(-0.82f, 0.19f, 0.78f), a, 0.045f, metal);
    rod(a, b, 0.04f, metal);
    rod(b, c, 0.04f, metal);
    rod(c, v3_lerp(c, d, 0.45f), 0.045f, metal);
    rod(v3_lerp(c, d, 0.42f), d, 0.065f, rgb(60, 70, 90));
    s_m[M_ROLLER_HANDLE] = mb_end(0);
    // pickup icon: a chunky roller on its handle
    mb_begin(0);
    mtx_trs_local(m, v3(-0.38f, 0.3f, 0), v3(0, 0, -1.5708f), v3(0.19f, 0.76f, 0.19f)); mb_cylinder(m, 18, true, rgb(250, 250, 246));
    mtx_trs_local(m, v3(-0.33f, 0.3f, 0), v3(0, 0, -1.5708f), v3(0.196f, 0.66f, 0.196f)); mb_cylinder(m, 18, false, rgb(255, 106, 150));
    rod(v3(0.36f, 0.3f, 0), v3(0.48f, 0.3f, 0), 0.03f, metal);
    rod(v3(0.48f, 0.3f, 0), v3(0.48f, 0.02f, 0), 0.03f, metal);
    rod(v3(0.48f, 0.02f, 0), v3(0, -0.02f, 0), 0.03f, metal);
    rod(v3(0, 0, 0), v3(0, -0.2f, 0), 0.03f, metal);
    rod(v3(0, -0.16f, 0), v3(0, -0.56f, 0), 0.07f, rgb(54, 104, 224));
    s_m[M_PK_ROLLER] = mb_end(0);
    // pickup icon: a running shoe
    mb_begin(0);
    mtx_trs(m, v3(0, -0.16f, 0), 0, v3(1, 1, 1)); mb_rounded_box(m, v3(0.36f, 0.1f, 0.7f), 0.05f, 3, WHITE);
    mtx_trs(m, v3(0, 0.0f, -0.08f), 0, v3(1, 1, 1)); mb_rounded_box(m, v3(0.34f, 0.26f, 0.5f), 0.12f, 3, rgb(255, 82, 82));
    mtx_trs(m, v3(0, -0.04f, 0.2f), 0, v3(0.17f, 0.12f, 0.2f)); mb_sphere(m, 12, 8, rgb(255, 82, 82));
    mtx_trs(m, v3(0, 0.16f, -0.24f), 0, v3(1, 1, 1)); mb_rounded_box(m, v3(0.3f, 0.12f, 0.16f), 0.05f, 2, rgb(255, 82, 82));
    for (int k = 0; k < 3; k++) {
        mtx_trs(m, v3(0, 0.12f, 0.02f + k * 0.08f), 0, v3(0.2f, 0.025f, 0.03f)); mb_box(m, WHITE);
    }
    s_m[M_PK_SNEAKER] = mb_end(0);
    // a brush for the decorations
    mb_begin(0);
    mtx_trs(m, v3(0, 0, 0), 0, v3(0.05f, 0.7f, 0.05f)); mb_cylinder(m, 8, true, WOOD);
    mtx_trs(m, v3(0, 0.7f, 0), 0, v3(0.07f, 0.1f, 0.07f)); mb_cylinder(m, 8, false, rgb(200, 206, 216));
    mtx_trs(m, v3(0, 0.8f, 0), 0, v3(0.08f, 0.16f, 0.06f)); mb_cone(m, 8, false, rgb(250, 82, 78));
    s_m[M_BRUSH] = mb_end(0);
}

void art_init(void) {
    build_textures();
    build_floor();
    build_curb();
    build_fountain();
    build_planter();
    build_crate();
    build_bench();
    build_lamp();
    build_bunting();
    build_cans();
    build_bombs();
    build_rollers();
}

void art_free(void) {
    for (int i = 0; i < M_COUNT; i++) { mesh_free(s_m[i]); s_m[i] = NULL; }
    pi_free(s_pave.data);
    pi_free(s_grain.data);
    memset(&s_pave, 0, sizeof s_pave);
    memset(&s_grain, 0, sizeof s_grain);
}

static void at(Mtx m, V3 org, float x, float y, float z, float yaw, float s) {
    s *= ARENA_S;
    mtx_trs(m, arena_to_world(org, x, y, z), yaw + g_arena_yaw, v3(s, s, s));
}

// corner lamps, mid posts and bunting on the far and side edges (the near edge stays open for the camera)
static const float CORNER_P = 9.78f, MID_P = 10.78f;

void art_draw_floor(V3 org) {
    Mtx m;
    at(m, org, 0, 0.0f, 0, 0, 1);
    gfx_draw_tex2(s_m[M_FLOOR], m, &s_pave, &s_grain, PAVE_UNITS, WHITE, true);
    gfx_draw_tex2(s_m[M_RING], m, &g_tex_white, &s_grain, PAVE_UNITS, WHITE, true);
    gfx_draw_tex2(s_m[M_CURB], m, &g_tex_white, &s_grain, PAVE_UNITS * 2, WHITE, true);
}

void art_draw_arena(V3 org, float t) {
    Mtx m;
    for (int c = 0; c < 4; c++) {
        float sx = (c & 1) ? 1 : -1, sz = (c & 2) ? 1 : -1;
        at(m, org, sx * CORNER_P, 0, sz * CORNER_P, 0, 1);
        gfx_draw(s_m[M_LAMP], m, WHITE);
        gfx_draw_unlit(s_m[M_GLOBE], m, WHITE);
    }
    static const float mids[3][2] = {{0, -1}, {-1, 0}, {1, 0}};
    for (int k = 0; k < 3; k++) {
        at(m, org, mids[k][0] * MID_P, 0, mids[k][1] * MID_P, 0, 1);
        gfx_draw(s_m[M_POST], m, WHITE);
    }
    // six spans: far-left, far-right, left-far, left-near, right-far, right-near
    static const float spans[6][4] = {
        {-9.78f, -9.78f, 0, -10.78f}, {0, -10.78f, 9.78f, -9.78f},
        {-9.78f, -9.78f, -10.78f, 0}, {-10.78f, 0, -9.78f, 9.78f},
        {9.78f, -9.78f, 10.78f, 0}, {10.78f, 0, 9.78f, 9.78f}};
    gfx_cull(GX_CULL_NONE);
    for (int k = 0; k < 6; k++) {
        float dx = spans[k][2] - spans[k][0], dz = spans[k][3] - spans[k][1];
        float yaw = atan2f(-dz, dx);
        float sway = 0.1f * sinf(t * 1.3f + k * 1.7f);
        mtx_trs_euler(m, arena_to_world(org, spans[k][0], 2.6f, spans[k][1]), v3(sway, yaw + g_arena_yaw, 0),
                      v3(ARENA_S, ARENA_S, ARENA_S));
        gfx_draw(s_m[M_BUNTING], m, WHITE);
    }
    gfx_cull(GX_CULL_BACK);
    // paint cans and spills by each corner lamp in that corner's color
    static const float cans[4][3] = {{-1, 1, 0}, {1, -1, 1}, {1, 1, 2}, {-1, -1, 3}};
    for (int k = 0; k < 4; k++) {
        float sx = cans[k][0], sz = cans[k][1];
        int c = (int)cans[k][2];
        float bx = sx * 10.55f, bz = sz * 9.2f;
        at(m, org, bx, 0, bz + sz * 0.1f, 0.4f, 1.1f);
        gfx_draw(s_m[M_PUDDLE0 + c], m, WHITE);
        at(m, org, bx + sx * 0.05f, 0, bz - sz * 0.35f, 0.3f * k, 1);
        gfx_draw(s_m[M_CAN0 + c], m, WHITE);
        at(m, org, sx * 9.3f, 0, sz * 10.55f, 1.2f * k, 0.9f);
        gfx_draw(s_m[M_CAN0 + (c + 1) % 4], m, WHITE);
    }
}

void art_draw_obstacles(V3 org, const Obstacle* obs, int n, float t, GXColor water) {
    Mtx m;
    for (int i = 0; i < n; i++) {
        const Obstacle* o = &obs[i];
        switch (o->kind) {
            case OB_FOUNTAIN:
                at(m, org, o->x, 0, o->z, 0, 1);
                gfx_draw(s_m[M_FOUNTAIN], m, WHITE);
                gfx_draw_soft(s_m[M_WATER], m, water);
                break;
            case OB_PLANTER:
                at(m, org, o->x, 0, o->z, o->yaw, 1);
                gfx_draw(s_m[M_PLANTER], m, WHITE);
                gfx_draw(s_m[M_SHRUB0 + (o->variant & 3)], m, WHITE);
                break;
            case OB_CRATE:
                at(m, org, o->x, 0, o->z, o->yaw, 1);
                gfx_draw(s_m[M_CRATE], m, WHITE);
                at(m, org, o->x + 0.18f, 1.12f, o->z + 0.1f, o->yaw + 0.5f, 1);
                gfx_draw(s_m[M_CAN0 + (o->variant & 3)], m, WHITE);
                mtx_trs_euler(m, arena_to_world(org, o->x - 0.22f, 1.18f, o->z - 0.15f), v3(1.5f, o->yaw + 0.8f + g_arena_yaw, 0), v3(ARENA_S, ARENA_S, ARENA_S));
                gfx_draw(s_m[M_BRUSH], m, WHITE);
                break;
            case OB_BENCH:
                at(m, org, o->x, 0, o->z, o->yaw, 1);
                gfx_draw(s_m[M_BENCH], m, WHITE);
                break;
        }
    }
}

void art_draw_bomb(V3 pos, int slot, float spin, float scale, float stretch, bool mega) {
    Mtx m;
    scale *= ARENA_S;
    float sy = scale * (1 + stretch), sxz = scale / sqrtf(1 + maxf(stretch, -0.5f));
    mtx_trs_euler(m, pos, v3(spin * 0.3f, spin, 0), v3(sxz, sy, sxz));
    gfx_gloss(0.9f);
    gfx_draw(s_m[M_BOMB], m, paint_color(slot));
    if (mega) gfx_draw(s_m[M_BAND], m, WHITE);
    gfx_gloss(0);
}

void art_draw_pickup(V3 pos, int kind, float t, float scale) {
    Mtx m;
    float yaw = t * 2.2f;
    scale *= ARENA_S;
    gfx_gloss(0.5f);
    switch (kind) {
        case PK_ROLLER:
            mtx_trs_euler(m, pos, v3(0, yaw, 0.35f), v3(scale, scale, scale));
            gfx_draw(s_m[M_PK_ROLLER], m, WHITE);
            break;
        case PK_MEGA:
            mtx_trs_euler(m, pos, v3(0.25f, yaw, 0), v3(scale * 1.7f, scale * 1.7f, scale * 1.7f));
            gfx_draw(s_m[M_BOMB], m, rgb(246, 246, 250));
            gfx_draw(s_m[M_BAND], m, WHITE);
            break;
        default:
            mtx_trs_euler(m, pos, v3(0, yaw, 0.15f), v3(scale * 1.1f, scale * 1.1f, scale * 1.1f));
            gfx_draw(s_m[M_PK_SNEAKER], m, WHITE);
            break;
    }
    gfx_gloss(0);
}

// back: how far the sleeve is drawn in toward the feet, so it stops at a wall instead of entering it
void art_draw_roller(V3 pos, float yaw, int slot, float back) {
    Mtx m;
    mtx_trs(m, v3_sub(pos, v3(sinf(yaw) * back * ARENA_S, 0, cosf(yaw) * back * ARENA_S)), yaw, v3(ARENA_S, ARENA_S, ARENA_S));
    gfx_gloss(0.7f);
    gfx_draw(s_m[M_ROLLER_BODY], m, paint_color(slot));
    gfx_gloss(0.4f);
    gfx_draw(s_m[M_ROLLER_HANDLE], m, WHITE);
    gfx_gloss(0);
}

// ---------------------------------------------------------------- ground decals

static Mtx s_view;

void art_decal_begin(void) {
    Mtx id;
    gfx_view_mtx(s_view);
    guMtxIdentity(id);
    GX_LoadPosMtxImm(id, GX_PNMTX1);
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
    tex_bind(&g_tex_white, GX_TEXMAP0);
    GX_SetNumTevStages(1);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_RASC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    gfx_cull(GX_CULL_NONE);
}

void art_decal_end(void) {
    gfx_cull(GX_CULL_BACK);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

static inline void dv(V3 p, GXColor c) {
    guVector v;
    guVecMultiply(s_view, &p, &v);
    GX_Position3f32(v.x, v.y, v.z);
    GX_Color4u8(c.r, c.g, c.b, c.a);
    GX_TexCoord2f32(0.5f, 0.5f);
}

static void band(V3 c, float r0, float r1, float a0, float a1, GXColor c0, GXColor c1, int seg) {
    r0 *= ARENA_S; r1 *= ARENA_S;
    GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, (seg + 1) * 2);
    for (int s = 0; s <= seg; s++) {
        float a = a0 + (a1 - a0) * s / seg - g_arena_yaw, sx = sinf(a), sz = -cosf(a);
        dv(v3(c.x + sx * r0, c.y, c.z + sz * r0), c0);
        dv(v3(c.x + sx * r1, c.y, c.z + sz * r1), c1);
    }
    GX_End();
}

// angle 0 points away from the camera (screen up), increasing clockwise on screen
void art_ground_ring(V3 c, float r0, float r1, float a0, float a1, GXColor col) {
    if (a1 <= a0 || col.a == 0) return;
    int seg = (int)clampf((a1 - a0) / TAU_F * 32, 4, 32);
    float f = 0.035f;
    GXColor clear = with_alpha(col, 0);
    band(c, r0 - f, r0, a0, a1, clear, col, seg);
    band(c, r0, r1, a0, a1, col, col, seg);
    band(c, r1, r1 + f, a0, a1, col, clear, seg);
}

void art_ground_disc(V3 c, float r, GXColor col) {
    int seg = 28;
    r *= ARENA_S;
    GX_Begin(GX_TRIANGLEFAN, GX_VTXFMT1, seg + 2);
    dv(c, col);
    GXColor e = with_alpha(col, 0);
    for (int s = 0; s <= seg; s++) {
        float a = TAU_F * s / seg;
        dv(v3(c.x + sinf(a) * r, c.y, c.z - cosf(a) * r), e);
    }
    GX_End();
}

void art_ground_reticle(V3 c, float r, float spin, GXColor col) {
    art_ground_ring(c, r * 0.82f, r, 0, TAU_F, col);
    for (int k = 0; k < 4; k++) {
        float a = spin + k * 0.5f * PI_F;
        art_ground_ring(c, r * 1.08f, r * 1.32f, a - 0.22f, a + 0.22f, col);
    }
    art_ground_disc(c, r * 0.3f, with_alpha(col, col.a / 255.0f * 0.8f));
}

// soft rounded-rect shadow on the ground: an inner block fading to nothing over `f`
static void soft_box(V3 org, float cx, float cz, float hx, float hz, float f, float y, GXColor col) {
    GXColor e = with_alpha(col, 0);
    float ix[4] = {-1, 1, 1, -1}, iz[4] = {-1, -1, 1, 1};
    GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
    for (int k = 0; k < 4; k++) dv(arena_to_world(org, cx + ix[k] * hx, y, cz + iz[k] * hz), col);
    GX_End();
    GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, 10);
    for (int k = 0; k <= 4; k++) {
        int q = k & 3;
        dv(arena_to_world(org, cx + ix[q] * hx, y, cz + iz[q] * hz), col);
        dv(arena_to_world(org, cx + ix[q] * (hx + f), y, cz + iz[q] * (hz + f)), e);
    }
    GX_End();
}

void art_prop_shadows(V3 org, const Obstacle* obs, int n) {
    V3 sun;
    gfx_sun_get(&sun, NULL, NULL);
    if (sun.y > -0.1f) sun.y = -0.1f;
    // the sun's ground direction in the arena frame, per unit of prop height
    float wx = sun.x / -sun.y, wz = sun.z / -sun.y;
    float lx = g_arena_c * wx - g_arena_s * wz, lz = g_arena_s * wx + g_arena_c * wz;
    art_decal_begin();
    for (int i = 0; i < n; i++) {
        const Obstacle* o = &obs[i];
        float h = o->kind == OB_FOUNTAIN ? 1.2f : o->kind == OB_PLANTER ? 1.2f : o->kind == OB_CRATE ? 1.1f : 0.8f;
        float sx = lx * h * 0.5f, sz = lz * h * 0.5f;
        GXColor col = rgba(20, 26, 52, 70);
        if (o->kind == OB_FOUNTAIN) {
            art_ground_disc(arena_to_world(org, o->x + sx, 0.02f, o->z + sz), o->r + 0.9f, col);
            art_ground_disc(arena_to_world(org, o->x, 0.02f, o->z), o->r + 0.4f, col);
        } else {
            float hx = o->hx + o->r, hz = o->hz + o->r;
            soft_box(org, o->x + sx, o->z + sz, hx + fabsf(sx) * 0.5f, hz + fabsf(sz) * 0.5f, 0.35f, 0.02f, col);
            soft_box(org, o->x, o->z, hx, hz, 0.18f, 0.021f, rgba(20, 26, 52, 60));
        }
    }
    art_decal_end();
}

// ---------------------------------------------------------------- menu emblem

static void blob(float cx, float cy, float s, float wob, GXColor c) {
    d2_circle(cx, cy, 30 * s, c);
    static const float lobes[9][3] = {{0, 26, 12}, {40, 27, 11}, {85, 24, 13}, {130, 28, 10}, {170, 25, 12},
                                      {215, 27, 11}, {255, 24, 13}, {300, 28, 10}, {335, 25, 11}};
    for (int k = 0; k < 9; k++) {
        float a = lobes[k][0] * PI_F / 180 + wob * 0.2f;
        d2_circle(cx + cosf(a) * lobes[k][1] * s, cy + sinf(a) * lobes[k][1] * s, lobes[k][2] * s * (1 + 0.05f * sinf(wob * 3 + k)), c);
    }
    // drips and loose droplets
    d2_rrect(cx - 14 * s, cy + 22 * s, 9 * s, 22 * s, 4.5f * s, c);
    d2_circle(cx - 9.5f * s, cy + 45 * s, 6 * s, c);
    d2_rrect(cx + 9 * s, cy + 24 * s, 7 * s, 13 * s, 3.5f * s, c);
    d2_circle(cx + 12.5f * s, cy + 38 * s, 4.6f * s, c);
    d2_circle(cx - 44 * s, cy - 14 * s, 5 * s, c);
    d2_circle(cx + 46 * s, cy + 6 * s, 4 * s, c);
    d2_circle(cx - 36 * s, cy + 24 * s, 3.2f * s, c);
}

void art_icon(float cx, float cy, float size, float t) {
    float s = size / 110.0f, wob = sinf(t * 2.0f);
    GXColor coral = rgb(255, 94, 87), dark = rgb(196, 52, 60);
    blob(cx + 2 * s, cy + 5 * s, s, wob, rgba(120, 20, 40, 70));
    blob(cx, cy + 2 * s, s, wob, dark);
    blob(cx, cy, s, wob, coral);
    d2_circle(cx - 12 * s, cy - 13 * s, 9 * s, rgba(255, 255, 255, 120));
    d2_circle(cx - 3 * s, cy - 20 * s, 3.5f * s, rgba(255, 255, 255, 150));
    d2_circle(cx - 41 * s, cy - 15.5f * s, 1.8f * s, rgba(255, 255, 255, 160));
    // brush resting across the splat, bristles dipped in paint
    float bob = sinf(t * 2.4f) * 2 * s;
    float ang = -0.85f + 0.05f * sinf(t * 1.7f);
    float ux = cosf(ang), uy = sinf(ang);
    float bx = cx + 8 * s, by = cy + 6 * s + bob;
    float hx0 = bx + ux * 8 * s, hy0 = by + uy * 8 * s, hx1 = bx + ux * 50 * s, hy1 = by + uy * 50 * s;
    d2_line(hx0 + 2 * s, hy0 + 3 * s, hx1 + 2 * s, hy1 + 3 * s, 10 * s, rgba(60, 20, 20, 60));
    d2_line(hx0, hy0, hx1, hy1, 10 * s, rgb(170, 108, 58));
    d2_line(hx0, hy0 - 2.5f * s * ux, hx1, hy1 - 2.5f * s * ux, 3 * s, rgb(214, 150, 92));
    d2_circle(hx1, hy1, 5 * s, rgb(170, 108, 58));
    d2_circle(hx1 - ux * 5 * s, hy1 - uy * 5 * s, 2.2f * s, rgb(90, 56, 30));
    // ferrule
    float fx = bx + ux * 2 * s, fy = by + uy * 2 * s;
    d2_line(fx - ux * 5 * s, fy - uy * 5 * s, fx + ux * 6 * s, fy + uy * 6 * s, 13 * s, rgb(190, 198, 212));
    d2_line(fx - ux * 5 * s, fy - uy * 5 * s - 3 * s, fx + ux * 6 * s, fy + uy * 6 * s - 3 * s, 3 * s, rgb(240, 244, 250));
    // bristles taper to a coral tip
    float px = -uy, py = ux;
    float tip[8] = {bx - ux * 3 * s + px * 7 * s, by - uy * 3 * s + py * 7 * s, bx - ux * 3 * s - px * 7 * s, by - uy * 3 * s - py * 7 * s,
                    bx - ux * 20 * s - px * 3 * s, by - uy * 20 * s - py * 3 * s, bx - ux * 20 * s + px * 3 * s, by - uy * 20 * s + py * 3 * s};
    d2_poly(tip, 4, rgb(245, 232, 200));
    float tip2[8] = {bx - ux * 11 * s + px * 5.5f * s, by - uy * 11 * s + py * 5.5f * s, bx - ux * 11 * s - px * 5.5f * s, by - uy * 11 * s - py * 5.5f * s,
                     bx - ux * 21 * s - px * 2.5f * s, by - uy * 21 * s - py * 2.5f * s, bx - ux * 21 * s + px * 2.5f * s, by - uy * 21 * s + py * 2.5f * s};
    d2_poly(tip2, 4, coral);
    d2_circle(bx - ux * 21 * s, by - uy * 21 * s, 3 * s, coral);
}
