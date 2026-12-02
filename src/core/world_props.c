// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// props: reusable standalone pieces (palm, rock, bush, flower, crate, buoy) and the island
// dressing (vegetation, street furniture, beach kit) merged into a few region meshes
#include "world_internal.h"
#include "test.h"

#include <stdlib.h>

static float h01(u32 h) { return (h & 0xffff) / 65535.0f; }

// ---------------------------------------------------------------- builder helpers

void wb_flat_tri(V3 a, V3 b, V3 c, GXColor col) {
    V3 n = v3_norm(v3_cross(v3_sub(b, a), v3_sub(c, a)));
    u16 i = mb_vert(a, n, col), j = mb_vert(b, n, col), k = mb_vert(c, n, col);
    mb_tri(i, j, k);
}

void wb_flat_quad(V3 a, V3 b, V3 c, V3 d, GXColor col) {
    wb_flat_tri(a, b, c, col);
    wb_flat_tri(a, c, d, col);
}

// tapered cylinder, radius r0 at y=0 to r1 at y=1 (local), smooth sides
void wb_frustum(Mtx xf, float r0, float r1, int seg, GXColor c0, GXColor c1, bool cap) {
    Mtx inv, it;
    guMtxInverse(xf, inv);
    guMtxTranspose(inv, it);
    u16 base = mb_count();
    for (int i = 0; i <= seg; i++) {
        float a = TAU_F * i / seg, s = sinf(a), c = cosf(a);
        V3 n = v3_norm(mtx_apply_dir(it, v3_norm(v3(s, r0 - r1, c))));
        mb_vert(mtx_apply(xf, v3(s * r0, 0, c * r0)), n, c0);
        mb_vert(mtx_apply(xf, v3(s * r1, 1, c * r1)), n, c1);
    }
    for (int i = 0; i < seg; i++) {
        u16 a = base + i * 2;
        mb_quad(a, a + 2, a + 3, a + 1);
    }
    if (cap) {
        V3 n = v3_norm(mtx_apply_dir(it, v3(0, 1, 0)));
        u16 ctr = mb_vert(mtx_apply(xf, v3(0, 1, 0)), n, c1);
        u16 rim = mb_count();
        for (int i = 0; i <= seg; i++) {
            float a = TAU_F * i / seg;
            mb_vert(mtx_apply(xf, v3(sinf(a) * r1, 1, cosf(a) * r1)), n, c1);
        }
        for (int i = 0; i < seg; i++) mb_tri(ctr, rim + i, rim + i + 1);
    }
}

// faceted boulder: jittered lattice sphere with a flattened base and per-face color
static bool s_rock_lod;

void wb_rock(Mtx xf, int variant, u32 seed, GXColor base) {
    enum { MSU = 7, MSV = 5 };
    const int SU = s_rock_lod ? 5 : MSU, SV = s_rock_lod ? 3 : MSV;
    V3 p[MSV + 1][MSU];
    for (int j = 0; j <= SV; j++)
        for (int i = 0; i < SU; i++) {
            float th = PI_F * j / SV, ph = TAU_F * (i + (j & 1) * 0.5f) / SU;
            u32 h = wt_hash(j == 0 ? 0 : j == SV ? 99 : i + j * 17, (int)seed + variant * 31);
            float r = 0.8f + 0.36f * h01(h);
            V3 d = v3(sinf(th) * sinf(ph) * r, cosf(th) * r * (0.92f + 0.14f * (variant & 1)), sinf(th) * cosf(ph) * r);
            if (d.y < -0.45f) d.y = -0.45f - (d.y + 0.45f) * 0.15f;
            p[j][i] = mtx_apply(xf, d);
        }
    bool mossy = variant == 1 || variant == 3;
    for (int j = 0; j < SV; j++)
        for (int i = 0; i < SU; i++) {
            int i1 = (i + 1) % SU;
            V3 a = p[j][i], b = p[j + 1][i], c = p[j + 1][i1], d = p[j][i1];
            GXColor col = wb_vary(base, wt_hash(i * 7 + j, (int)seed), 0.06f);
            V3 n = v3_norm(v3_cross(v3_sub(b, a), v3_sub(c, a)));
            if (mossy && n.y > 0.6f) col = color_lerp(col, rgb(120, 146, 92), 0.4f);
            if (j != 0) wb_flat_tri(a, b, c, col);
            if (j != SV - 1) wb_flat_tri(a, c, d, col);
        }
}

// ---------------------------------------------------------------- registries

#define MAX_LAMPS 48
static V3 s_lamps[MAX_LAMPS];
static float s_lamp_ground[MAX_LAMPS];
static int s_nlamps;
typedef struct { V3 c, size; float yaw; } Box;
#define MAX_EMIT 96
static Box s_glass_q[MAX_EMIT], s_core_q[MAX_EMIT];
static int s_nglass, s_ncore;
typedef struct { V3 top; float yaw, s, ph; int v; } Crown;
#define MAX_CROWNS 64
static Crown s_crowns[MAX_CROWNS];
static int s_ncrowns;
typedef struct { V3 top; float yaw, w, h, ph; GXColor c; } Flag;
#define MAX_FLAGS 8
static Flag s_flags[MAX_FLAGS];
static int s_nflags;

void wp_add_lamp(V3 p, float ground) {
    if (s_nlamps < MAX_LAMPS) { s_lamps[s_nlamps] = p; s_lamp_ground[s_nlamps++] = ground; }
}
void wp_add_glass(V3 c, V3 size, float yaw) { if (s_nglass < MAX_EMIT) s_glass_q[s_nglass++] = (Box){c, size, yaw}; }
void wp_add_core(V3 c, V3 size, float yaw) { if (s_ncore < MAX_EMIT) s_core_q[s_ncore++] = (Box){c, size, yaw}; }
static void add_crown(V3 top, float yaw, float s, int v, float ph) {
    if (s_ncrowns < MAX_CROWNS) s_crowns[s_ncrowns++] = (Crown){top, yaw, s, ph, v};
}
static void add_flag(V3 top, float yaw, float w, float h, GXColor c) {
    if (s_nflags < MAX_FLAGS) { s_flags[s_nflags] = (Flag){top, yaw, w, h, s_nflags * 1.7f, c}; s_nflags++; }
}

// ---------------------------------------------------------------- vegetation

static const GXColor BARK_A = {138, 118, 96, 255}, BARK_B = {164, 144, 118, 255};
static const GXColor FROND_A = {58, 104, 56, 255}, FROND_B = {104, 144, 70, 255};

// slender ringed trunk curving along local +x; returns the top point
static V3 palm_trunk(Mtx xf, float height, float bend, bool lod) {
    const int segs = lod ? 4 : 8;
    V3 prev = mtx_apply(xf, v3(0, 0, 0));
    for (int k = 0; k < segs; k++) {
        float t1 = (float)(k + 1) / segs;
        V3 nxt = mtx_apply(xf, v3(bend * height * t1 * t1, height * t1, 0));
        float ra = 0.25f * (1.0f - 0.36f * k / segs), rb = ra * 0.9f;
        GXColor c0 = (k & 1) ? BARK_A : color_scale(BARK_A, 0.94f);
        wb_pole(v3_lerp(prev, nxt, -0.03f), nxt, ra * 1.06f, rb, lod ? 5 : 6, c0, BARK_B, k == segs - 1);
        prev = nxt;
    }
    return prev;
}

// fronds arch out and droop; serrated edges suggest leaflets
static void palm_crown(int fronds, int st, float len_k, u32 seed, bool nuts) {
    for (int f = 0; f < fronds; f++) {
        u32 h = wt_hash(f, (int)seed);
        float yaw = TAU_F * (f + 0.3f * h01(h)) / fronds;
        float lift = 0.35f + 0.5f * h01(h >> 5), len = (2.6f + 0.9f * h01(h >> 9)) * len_k;
        V3 dir = v3(sinf(yaw), 0, cosf(yaw)), side = v3(cosf(yaw), 0, -sinf(yaw));
        V3 mid[8], l[8], r[8];
        for (int k = 0; k <= st; k++) {
            float s = (float)k / st;
            float w = (0.5f * sinf(PI_F * powf(s, 0.7f)) + 0.03f) * (st > 3 && (k & 1) ? 1.18f : 0.86f);
            float y = lift * s - (1.3f + lift) * s * s;
            V3 c = v3_add(v3_scale(dir, len * s), v3(0, y, 0));
            mid[k] = c;
            l[k] = v3_add(v3_add(c, v3_scale(side, w)), v3(0, -0.42f * w, 0));
            r[k] = v3_add(v3_add(c, v3_scale(side, -w)), v3(0, -0.42f * w, 0));
        }
        for (int k = 0; k < st; k++) {
            GXColor c = color_lerp(FROND_A, FROND_B, (k + 0.5f) / st);
            wb_flat_quad(mid[k], l[k], l[k + 1], mid[k + 1], c);
            wb_flat_quad(r[k], mid[k], mid[k + 1], r[k + 1], color_scale(c, 0.9f));
        }
    }
    if (!nuts) return;
    Mtx m;
    for (int c = 0; c < 3; c++) {
        float a = c * 2.1f + 0.4f;
        mtx_trs(m, v3(sinf(a) * 0.2f, -0.24f, cosf(a) * 0.2f), 0, v3(0.15f, 0.17f, 0.15f));
        mb_sphere(m, 5, 3, c == 1 ? rgb(118, 128, 62) : rgb(110, 86, 58));
    }
}

static void bush_geo(Mtx xf, int variant, u32 seed, bool lod) {
    static const GXColor G[4] = {{72, 118, 62, 255}, {90, 134, 70, 255}, {64, 108, 72, 255}, {104, 140, 74, 255}};
    int n = lod ? 2 : 2 + (variant == 1);
    for (int i = 0; i < n; i++) {
        u32 h = wt_hash(i, (int)seed + variant * 7);
        float a = TAU_F * i / n + h01(h) * 0.8f, d = i == 0 ? 0 : 0.36f + 0.12f * h01(h >> 8);
        float s = i == 0 ? 0.56f : 0.38f + 0.12f * h01(h >> 16);
        Mtx l, m;
        mtx_trs(l, v3(sinf(a) * d, s * 0.72f, cosf(a) * d), a, v3(s, s * 0.82f, s));
        mtx_mul(m, xf, l);
        if (lod) mb_sphere(m, 5, 3, G[(i + variant) & 3]);
        else mb_sphere(m, 6, 4, G[(i + variant) & 3]);
    }
    if (variant == 2 && !lod) {
        // flowering shrub: bougainvillea-like clusters on the crown
        for (int i = 0; i < 7; i++) {
            u32 h = wt_hash(i, (int)seed + 55);
            float a = TAU_F * i / 7 + h01(h), d = 0.25f + 0.25f * h01(h >> 4);
            Mtx l, m;
            mtx_trs(l, v3(sinf(a) * d, 0.62f + 0.25f * h01(h >> 8), cosf(a) * d), a, v3(0.17f, 0.12f, 0.17f));
            mtx_mul(m, xf, l);
            mb_sphere(m, 5, 3, (i % 3) ? rgb(204, 82, 130) : rgb(232, 120, 160));
        }
    }
}

// cheap flower for scatter: a stem blade and a five-point head
static void flower_small(V3 p, float s, GXColor petal, u32 h) {
    float a = TAU_F * h01(h), lean = 0.05f * s;
    V3 top = v3(p.x + sinf(a) * lean, p.y + 0.3f * s, p.z + cosf(a) * lean);
    V3 side = v3(cosf(a) * 0.015f * s, 0, -sinf(a) * 0.015f * s);
    GXColor g = rgb(92, 140, 70);
    wb_flat_tri(v3_sub(p, side), v3_add(p, side), top, g);
    u16 ctr = mb_vert(v3_add(top, v3(0, 0.01f, 0)), v3(0, 1, 0), rgb(236, 200, 90));
    u16 rim = mb_count();
    for (int i = 0; i <= 5; i++) {
        float b = a + TAU_F * i / 5;
        mb_vert(v3(top.x + sinf(b) * 0.075f * s, top.y - 0.012f, top.z + cosf(b) * 0.075f * s), v3(0, 1, 0), petal);
    }
    for (int i = 0; i < 5; i++) mb_tri(ctr, rim + i, rim + i + 1);
}

static void tuft_geo(V3 p, float yaw, float s, u32 seed, bool dune) {
    GXColor g0 = dune ? rgb(150, 150, 96) : rgb(82, 124, 64), g1 = dune ? rgb(190, 184, 126) : rgb(128, 160, 84);
    for (int i = 0; i < 3; i++) {
        float a = yaw + TAU_F * i / 3 + h01(wt_hash(i, (int)seed)) * 0.7f;
        float lean = 0.1f + 0.12f * h01(wt_hash(i + 9, (int)seed));
        float hh = s * (0.3f + 0.2f * h01(wt_hash(i + 3, (int)seed))) * (dune ? 1.5f : 1.0f);
        V3 dir = v3(sinf(a), 0, cosf(a)), side = v3(cosf(a) * 0.05f * s, 0, -sinf(a) * 0.05f * s);
        V3 tip = v3_add(p, v3_add(v3_scale(dir, lean * s * 2), v3(0, hh, 0)));
        GXColor c = color_lerp(g0, g1, h01(wt_hash(i, (int)seed + 1)));
        wb_flat_tri(v3_sub(p, side), v3_add(p, side), tip, c);
    }
}

// ---------------------------------------------------------------- street furniture

static const GXColor IRON = {52, 58, 64, 255};

static bool s_emit_lod;

static void lamp_post(V3 base, float yaw) {
    wb_pole(v3_add(base, v3(0, -0.2f, 0)), v3_add(base, v3(0, 0.34f, 0)), 0.15f, 0.11f, 8, IRON, IRON, true);
    wb_pole(v3_add(base, v3(0, 0.3f, 0)), v3_add(base, v3(0, 2.5f, 0)), 0.05f, 0.042f, 6, IRON, IRON, false);
    V3 hc = v3_add(base, v3(0, 2.76f, 0));
    wb_box(v3_add(hc, v3(0, -0.22f, 0)), v3(0.26f, 0.05f, 0.26f), yaw, IRON);
    for (int k = 0; k < 4; k++) {
        float a = yaw + PI_F * 0.25f + k * PI_F * 0.5f;
        wb_box(v3_add(hc, v3(sinf(a) * 0.15f, 0, cosf(a) * 0.15f)), v3(0.03f, 0.42f, 0.03f), a, IRON);
    }
    Mtx m;
    mtx_trs(m, v3_add(hc, v3(0, 0.2f, 0)), yaw + PI_F * 0.25f, v3(0.27f, 0.2f, 0.27f));
    mb_cone(m, 4, true, IRON);
    mtx_trs(m, v3_add(hc, v3(0, 0.43f, 0)), 0, v3(0.04f, 0.04f, 0.04f));
    mb_sphere(m, 5, 3, IRON);
    if (s_emit_lod) return;
    wp_add_core(hc, v3(0.21f, 0.36f, 0.21f), yaw);
    wp_add_lamp(hc, base.y);
}

static void bench_geo(V3 p, float yaw) {
    Mtx xf;
    mtx_trs(xf, p, yaw, v3(1, 1, 1));
    GXColor wood = rgb(170, 128, 90);
    for (int i = 0; i < 3; i++) wb_box_xf(xf, v3(0, 0.44f, -0.12f + i * 0.13f), v3(1.6f, 0.045f, 0.11f), 0, wb_vary(wood, i * 31, 0.05f));
    for (int i = 0; i < 2; i++) wb_box_xf(xf, v3(0, 0.66f + i * 0.15f, -0.26f), v3(1.6f, 0.1f, 0.04f), 0, wood);
    for (int s = -1; s <= 1; s += 2) {
        wb_box_xf(xf, v3(s * 0.66f, 0.21f, 0.0f), v3(0.06f, 0.44f, 0.38f), 0, IRON);
        wb_box_xf(xf, v3(s * 0.66f, 0.56f, -0.27f), v3(0.06f, 0.5f, 0.05f), 0, IRON);
    }
}

static void palapa(V3 p, float yaw) {
    GXColor wood = rgb(150, 116, 84), straw = rgb(196, 170, 120), straw2 = rgb(176, 150, 102);
    wb_pole(v3_add(p, v3(0, -0.3f, 0)), v3_add(p, v3(0, 2.4f, 0)), 0.09f, 0.08f, 6, wood, wood, false);
    Mtx m;
    mtx_trs(m, v3_add(p, v3(0, 1.92f, 0)), yaw, v3(1.75f, 0.28f, 1.75f));
    wb_frustum(m, 1.0f, 0.86f, 12, straw2, straw, false);
    mtx_trs(m, v3_add(p, v3(0, 2.18f, 0)), yaw, v3(1.55f, 0.85f, 1.55f));
    mb_cone(m, 12, true, straw);
}

static void lounger(V3 p, float yaw, GXColor cushion) {
    Mtx xf;
    mtx_trs(xf, p, yaw, v3(1, 1, 1));
    GXColor frame = rgb(236, 234, 228);
    wb_box_xf(xf, v3(0, 0.28f, 0.2f), v3(0.62f, 0.07f, 1.3f), 0, frame);
    wb_box_xf(xf, v3(0, 0.35f, 0.2f), v3(0.56f, 0.07f, 1.24f), 0, cushion);
    Mtx l, m;
    mtx_trs_euler(l, v3(0, 0.55f, -0.62f), v3(-0.75f, 0, 0), v3(0.56f, 0.07f, 0.62f));
    mtx_mul(m, xf, l);
    mb_box(m, cushion);
    for (int s = -1; s <= 1; s += 2)
        for (int e = -1; e <= 1; e += 2) wb_box_xf(xf, v3(s * 0.26f, 0.12f, 0.2f + e * 0.55f), v3(0.05f, 0.26f, 0.05f), 0, frame);
}

static void viewer_geo(V3 p, float yaw) {
    Mtx xf;
    mtx_trs(xf, p, yaw, v3(1, 1, 1));
    GXColor green = rgb(70, 112, 96);
    Mtx l, m;
    mtx_trs(l, v3(0, 0, 0), 0, v3(0.07f, 1.0f, 0.07f)); mtx_mul(m, xf, l);
    mb_cylinder(m, 6, false, IRON);
    wb_box_xf(xf, v3(0, 1.12f, 0), v3(0.34f, 0.3f, 0.4f), 0, green);
    for (int s = -1; s <= 1; s += 2) {
        mtx_trs_euler(l, v3(s * 0.09f, 1.18f, 0.18f), v3(PI_F * 0.5f, 0, 0), v3(0.07f, 0.16f, 0.07f)); mtx_mul(m, xf, l);
        mb_cylinder(m, 8, true, IRON);
    }
    wb_box_xf(xf, v3(0, 0.02f, 0), v3(0.4f, 0.06f, 0.4f), 0, IRON);
}

static void windsock_geo(V3 p) {
    wb_pole(p, v3_add(p, v3(0, 4.2f, 0)), 0.06f, 0.045f, 6, rgb(236, 234, 228), rgb(236, 234, 228), true);
    V3 a = v3_add(p, v3(0.05f, 4.0f, 0));
    for (int i = 0; i < 4; i++) {
        V3 b0 = v3_add(a, v3(i * 0.42f, -i * 0.12f, 0)), b1 = v3_add(a, v3((i + 1) * 0.42f, -(i + 1) * 0.12f, 0));
        float r0 = 0.24f - i * 0.035f, r1 = 0.24f - (i + 1) * 0.035f;
        GXColor c = (i & 1) ? rgb(240, 238, 232) : rgb(226, 112, 60);
        wb_pole(b0, b1, r0, r1, 8, c, c, false);
    }
}

static void fence_arc(V3 c, float r, float a0, float a1, float spacing) {
    GXColor post = rgb(150, 124, 98), rail = rgb(186, 160, 126);
    int n = (int)(fabsf(a1 - a0) * r / spacing) + 1;
    V3 prev = v3(0, 0, 0);
    for (int i = 0; i <= n; i++) {
        float a = lerpf(a0, a1, (float)i / n);
        V3 p = v3(c.x + sinf(a) * r, 0, c.z + cosf(a) * r);
        p.y = world_island_height(p.x, p.z);
        wb_box(v3_add(p, v3(0, 0.4f, 0)), v3(0.11f, 0.9f, 0.11f), a, post);
        if (i > 0) {
            wb_beam(v3_add(prev, v3(0, 0.74f, 0)), v3_add(p, v3(0, 0.74f, 0)), 0.06f, 0.09f, rail);
            wb_beam(v3_add(prev, v3(0, 0.42f, 0)), v3_add(p, v3(0, 0.42f, 0)), 0.06f, 0.09f, rail);
        }
        prev = p;
    }
}

// ---------------------------------------------------------------- standalone props

static Mesh *s_palm_trunk, *s_palm_crown[2], *s_palm_crown_far, *s_rock[4], *s_bush[3], *s_flower_base, *s_flower_petals;
static Mesh *s_crate, *s_buoy;
static const float PALM_H = 6.2f, PALM_BEND = 0.12f;
static V3 s_palm_top;

static void flower_base_geo(Mtx xf) {
    Mtx l, m;
    mtx_trs(l, v3(0, 0, 0), 0, v3(0.02f, 0.36f, 0.02f)); mtx_mul(m, xf, l);
    mb_cylinder(m, 5, false, rgb(86, 136, 66));
    mtx_trs_euler(l, v3(0.06f, 0.12f, 0), v3(0, 0, -0.9f), v3(0.06f, 0.01f, 0.03f)); mtx_mul(m, xf, l);
    mb_sphere(m, 5, 3, rgb(96, 148, 72));
    mtx_trs(l, v3(0, 0.37f, 0), 0, v3(0.04f, 0.03f, 0.04f)); mtx_mul(m, xf, l);
    mb_sphere(m, 6, 4, rgb(236, 196, 80));
}

static void flower_petal_geo(Mtx xf) {
    for (int i = 0; i < 5; i++) {
        float a = TAU_F * i / 5;
        Mtx l, m;
        mtx_trs_euler(l, v3(sinf(a) * 0.065f, 0.36f, cosf(a) * 0.065f), v3(0.25f, a, 0), v3(0.05f, 0.014f, 0.065f));
        mtx_mul(m, xf, l);
        mb_sphere(m, 6, 3, WHITE);
    }
}

static void crate_geo(Mtx xf) {
    GXColor wood = rgb(184, 148, 104), dark = rgb(142, 110, 78);
    Mtx l, m;
    mtx_trs(l, v3(0, 0.4f, 0), 0, v3(1, 1, 1)); mtx_mul(m, xf, l);
    mb_rounded_box(m, v3(0.76f, 0.76f, 0.76f), 0.03f, 1, wood);
    for (int a = 0; a < 3; a++)
        for (int s = 0; s < 4; s++) {
            float u = (s & 1) ? 0.37f : -0.37f, v = (s & 2) ? 0.37f : -0.37f;
            V3 c = a == 0 ? v3(0, 0.4f + u, v) : a == 1 ? v3(u, 0.4f, v) : v3(u, 0.4f + v, 0);
            V3 sz = a == 0 ? v3(0.8f, 0.08f, 0.08f) : a == 1 ? v3(0.08f, 0.8f, 0.08f) : v3(0.08f, 0.08f, 0.8f);
            wb_box_xf(xf, c, sz, 0, dark);
        }
}

static void buoy_geo(Mtx xf) {
    GXColor red = rgb(206, 70, 58), white = rgb(240, 238, 232), dark = rgb(58, 62, 72);
    Mtx l, m;
    mtx_trs(l, v3(0, -0.25f, 0), 0, v3(0.55f, 0.5f, 0.55f)); mtx_mul(m, xf, l);
    mb_sphere(m, 12, 7, red);
    mtx_trs(l, v3(0, 0.1f, 0), 0, v3(0.47f, 0.16f, 0.47f)); mtx_mul(m, xf, l);
    mb_cylinder(m, 12, true, white);
    mtx_trs(l, v3(0, 0.26f, 0), 0, v3(0.34f, 0.5f, 0.34f)); mtx_mul(m, xf, l);
    wb_frustum(m, 1.0f, 0.5f, 10, red, red, true);
    mtx_trs(l, v3(0, 0.76f, 0), 0, v3(0.035f, 0.42f, 0.035f)); mtx_mul(m, xf, l);
    mb_cylinder(m, 6, false, dark);
    mtx_trs(l, v3(0, 1.22f, 0), 0, v3(0.1f, 0.1f, 0.1f)); mtx_mul(m, xf, l);
    mb_sphere(m, 8, 6, rgb(236, 206, 96));
}

static void build_standalone(void) {
    Mtx id;
    mtx_identity(id);
    mb_begin(0); s_palm_top = palm_trunk(id, PALM_H, PALM_BEND, false); s_palm_trunk = mb_end(0);
    for (int v = 0; v < 2; v++) { mb_begin(0); palm_crown(9 + v, 5, 1.0f, 11 + v * 7, true); s_palm_crown[v] = mb_end(0); }
    mb_begin(0); palm_crown(7, 2, 1.0f, 11, false); s_palm_crown_far = mb_end(0);
    static const GXColor ROCKC[4] = {{164, 156, 146, 255}, {150, 144, 136, 255}, {174, 160, 142, 255}, {142, 140, 140, 255}};
    for (int v = 0; v < 4; v++) {
        Mtx m;
        mtx_trs(m, v3(0, 0.3f, 0), 0, v3(0.55f + 0.08f * (v & 1), 0.55f, 0.5f));
        mb_begin(0); wb_rock(m, v, 7 + v * 13, ROCKC[v]); s_rock[v] = mb_end(0);
    }
    for (int v = 0; v < 3; v++) { mb_begin(0); bush_geo(id, v, 3 + v, false); s_bush[v] = mb_end(0); }
    mb_begin(0); flower_base_geo(id); s_flower_base = mb_end(0);
    mb_begin(0); flower_petal_geo(id); s_flower_petals = mb_end(0);
    mb_begin(0); crate_geo(id); s_crate = mb_end(0);
    mb_begin(0); buoy_geo(id); s_buoy = mb_end(0);
}

void world_draw_palm(Mtx xf, float sway) {
    gfx_draw(s_palm_trunk, xf, WHITE);
    Mtx l, m;
    mtx_trs_euler(l, s_palm_top, v3(sway, 0, sway * 0.6f - 0.06f), v3(1, 1, 1));
    mtx_mul(m, xf, l);
    gfx_cull(GX_CULL_NONE);
    gfx_draw(s_palm_crown[0], m, WHITE);
    gfx_cull(GX_CULL_BACK);
}

void world_draw_rock(Mtx xf, int variant) { gfx_draw(s_rock[variant & 3], xf, WHITE); }
void world_draw_bush(Mtx xf, int variant) { gfx_draw(s_bush[((variant % 3) + 3) % 3], xf, WHITE); }
void world_draw_cloud(Mtx xf) { wk_cloud_draw(xf, 0); }
void world_draw_flower(Mtx xf, GXColor petals) {
    gfx_draw(s_flower_base, xf, WHITE);
    gfx_draw(s_flower_petals, xf, petals);
}
void world_draw_crate(Mtx xf) { gfx_draw(s_crate, xf, WHITE); }
void world_draw_buoy(Mtx xf, float bob) {
    Mtx l, m;
    mtx_trs_euler(l, v3(0, bob * 0.15f, 0), v3(bob * 0.08f, 0, bob * 0.05f), v3(1, 1, 1));
    mtx_mul(m, xf, l);
    gfx_draw(s_buoy, m, WHITE);
}

// ---------------------------------------------------------------- placement

#define REG 6
#define REG_SIZE (-2.0f * WT_X0 / REG)
typedef struct { Mesh* big; Mesh* far; Mesh* small; Mesh* grass; } Region;
static Texture s_tex_grass_card;
static Region s_reg[REG * REG];

typedef enum { P_PALM, P_ROCK, P_BUSH, P_FLOWERS, P_TUFT, P_LAMP, P_BENCH, P_PALAPA, P_LOUNGER, P_CRATE, P_BARREL,
               P_VIEWER, P_WINDSOCK, P_STACK, P_FLAGPOLE, P_PINE, P_TREE, P_CAFE } PropKind;
typedef struct { u8 kind, small; float x, y, z, yaw, s; u32 seed; float p0; } Prop;
#define MAX_PROPS 1400
static Prop* s_props;
static int s_nprops, s_npalms, s_nveg, s_nrocks;
static Rng s_prng = {0x15ad};

static Mesh *s_town_far, *s_lighthouse_far, *s_pier_far, *s_hotel, *s_hotel_far, *s_court, *s_roads, *s_marina, *s_marina_far;
static Mesh *s_town, *s_lighthouse, *s_pier, *s_glass, *s_lampcore, *s_lh_lamp, *s_beam, *s_sailboat, *s_rowboat;
static Mesh *s_flag_mesh, *s_arch, *s_motorboat;
static V3 s_lh_lamp_pos;

static void add_prop(PropKind k, float x, float z, float yaw, float s, u32 seed, float p0) {
    if (s_nprops >= MAX_PROPS) return;
    Prop* p = &s_props[s_nprops++];
    p->kind = k; p->x = x; p->z = z; p->y = world_island_height(x, z); p->yaw = yaw; p->s = s; p->seed = seed; p->p0 = p0;
    p->small = (k == P_FLOWERS || k == P_TUFT);
    if (k == P_PALM) s_npalms++;
    if (k == P_BUSH) s_nveg++;
    if (k == P_ROCK) s_nrocks++;
}

// conifer: three stacked cones on a short trunk; the far stand-in is a single cone
static void pine_geo(V3 p, float yaw, float s, u32 seed, bool lod) {
    GXColor g = wb_vary(rgb(46, 84, 52), seed, 0.1f), g2 = color_scale(g, 1.12f);
    Mtx m;
    if (lod) {
        mtx_trs(m, v3_add(p, v3(0, 0.6f * s, 0)), yaw, v3(1.4f * s, 4.2f * s, 1.4f * s));
        mb_cone(m, 5, false, g);
        return;
    }
    wb_pole(v3_add(p, v3(0, -0.2f, 0)), v3_add(p, v3(0, 1.4f * s, 0)), 0.17f * s, 0.11f * s, 5, rgb(104, 80, 60), rgb(104, 80, 60), false);
    static const float T[3][3] = {{0.9f, 1.55f, 2.2f}, {2.05f, 1.15f, 1.9f}, {3.1f, 0.78f, 1.6f}};
    for (int k = 0; k < 3; k++) {
        mtx_trs(m, v3_add(p, v3(0, T[k][0] * s, 0)), yaw + k * 0.5f, v3(T[k][1] * s, T[k][2] * s, T[k][1] * s));
        mb_cone(m, 8, true, k & 1 ? g2 : g);
    }
}

// broadleaf: a trunk with two or three leafy masses
static void tree_geo(V3 p, float yaw, float s, u32 seed, bool lod) {
    GXColor g = wb_vary(rgb(80, 120, 56), seed, 0.1f);
    Mtx m;
    if (lod) {
        mtx_trs(m, v3_add(p, v3(0, 2.7f * s, 0)), yaw, v3(1.7f * s, 1.4f * s, 1.7f * s));
        mb_sphere(m, 5, 3, g);
        return;
    }
    wb_pole(v3_add(p, v3(0, -0.2f, 0)), v3_add(p, v3(0.1f, 2.3f * s, 0)), 0.2f * s, 0.13f * s, 6, rgb(110, 88, 66), rgb(118, 96, 72), false);
    int n = 2 + (seed & 1);
    for (int k = 0; k < n; k++) {
        u32 h = wt_hash(k, (int)seed);
        float a = yaw + TAU_F * k / n, d = k ? 0.6f * s : 0;
        mtx_trs(m, v3_add(p, v3(sinf(a) * d, (2.6f + 0.5f * h01(h)) * s, cosf(a) * d)), a, v3(1.25f * s, 1.05f * s, 1.25f * s));
        mb_sphere(m, 7, 5, k ? color_scale(g, 1.1f) : g);
    }
}

static void cafe_table(V3 p, float yaw, u32 seed) {
    GXColor metal = rgb(70, 74, 80), top = rgb(232, 230, 224), canvas = (seed & 1) ? rgb(58, 96, 140) : rgb(236, 232, 222);
    wb_pole(p, v3_add(p, v3(0, 0.72f, 0)), 0.04f, 0.04f, 5, metal, metal, false);
    Mtx m;
    mtx_trs(m, v3_add(p, v3(0, 0.72f, 0)), 0, v3(0.45f, 0.04f, 0.45f));
    mb_cylinder(m, 10, true, top);
    wb_pole(v3_add(p, v3(0, 0.72f, 0)), v3_add(p, v3(0, 2.4f, 0)), 0.035f, 0.03f, 5, metal, metal, false);
    for (int i = 0; i < 8; i++) {
        float a0 = yaw + TAU_F * i / 8, a1 = yaw + TAU_F * (i + 1) / 8;
        V3 apex = v3_add(p, v3(0, 2.45f, 0));
        V3 r0 = v3_add(p, v3(sinf(a0) * 1.15f, 1.98f, cosf(a0) * 1.15f)), r1 = v3_add(p, v3(sinf(a1) * 1.15f, 1.98f, cosf(a1) * 1.15f));
        GXColor c = (i & 1) ? canvas : rgb(240, 238, 232);
        wb_flat_tri(apex, r0, r1, c);
        wb_flat_tri(apex, r1, r0, color_scale(c, 0.8f));
    }
    for (int k = 0; k < 2; k++) {
        float a = yaw + k * PI_F + 0.5f;
        V3 cp = v3_add(p, v3(sinf(a) * 0.75f, 0, cosf(a) * 0.75f));
        wb_box(v3_add(cp, v3(0, 0.42f, 0)), v3(0.4f, 0.05f, 0.4f), a, metal);
        wb_box(v3_add(cp, v3(sinf(a) * 0.18f, 0.66f, cosf(a) * 0.18f)), v3(0.4f, 0.45f, 0.04f), a, metal);
        wb_box(v3_add(cp, v3(0, 0.21f, 0)), v3(0.05f, 0.42f, 0.05f), a, metal);
    }
}

static void barrel_geo(V3 p, float yaw) {
    Mtx xf, l, m;
    mtx_trs(xf, p, yaw, v3(0.36f, 0.86f, 0.36f));
    wb_frustum(xf, 0.9f, 1.0f, 10, rgb(150, 112, 80), rgb(164, 124, 88), false);
    mtx_trs(l, v3(0, 0.5f, 0), 0, v3(1, 0.5f, 1)); mtx_mul(m, xf, l);
    wb_frustum(m, 1.0f, 0.9f, 10, rgb(164, 124, 88), rgb(150, 112, 80), true);
    for (int k = 0; k < 2; k++) {
        mtx_trs(l, v3(0, 0.2f + k * 0.55f, 0), 0, v3(1.02f, 0.06f, 1.02f)); mtx_mul(m, xf, l);
        mb_cylinder(m, 10, false, rgb(78, 80, 88));
    }
}

static void emit_prop(const Prop* p, bool lod) {
    Mtx xf;
    V3 pos = v3(p->x, p->y, p->z);
    s_emit_lod = lod;
    if (lod && p->kind != P_PALM && p->kind != P_ROCK && p->kind != P_STACK && p->kind != P_BUSH && p->kind != P_PALAPA &&
        p->kind != P_PINE && p->kind != P_TREE) return;
    switch (p->kind) {
        case P_PALM: {
            mtx_trs(xf, v3_add(pos, v3(0, -0.2f, 0)), p->yaw, v3(p->s, p->s, p->s));
            V3 top = palm_trunk(xf, 5.2f + 2.4f * p->p0, 0.08f + 0.14f * h01(p->seed), lod);
            if (!lod) add_crown(top, p->yaw + p->p0 * 5, p->s, p->seed & 1, p->p0 * 9);
            break;
        }
        case P_ROCK: case P_STACK:
            s_rock_lod = lod;
            mtx_trs(xf, v3_add(pos, v3(0, p->s * (p->kind == P_STACK ? 0.2f : 0.05f), 0)), p->yaw,
                    v3(p->s * (1 + 0.3f * p->p0), p->s * (p->kind == P_STACK ? 1.8f : 0.95f), p->s));
            wb_rock(xf, p->seed & 3, p->seed, p->p0 > 0.6f ? rgb(158, 150, 142) : rgb(172, 162, 146));
            s_rock_lod = false;
            break;
        case P_BUSH:
            mtx_trs(xf, v3_add(pos, v3(0, -0.12f, 0)), p->yaw, v3(p->s, p->s, p->s));
            bush_geo(xf, (int)(p->seed % 3), p->seed, lod);
            break;
        case P_FLOWERS: {
            static const GXColor PET[5] = {{236, 118, 136, 255}, {246, 244, 236, 255}, {240, 196, 80, 255}, {170, 128, 214, 255}, {236, 144, 96, 255}};
            for (int i = 0; i < 6; i++) {
                u32 h = wt_hash(i, (int)p->seed);
                float a = TAU_F * h01(h), d = 0.15f + 0.8f * h01(h >> 7);
                float x = p->x + sinf(a) * d, z = p->z + cosf(a) * d;
                flower_small(v3(x, world_island_height(x, z) - 0.02f, z), 0.9f + 0.4f * h01(h >> 3), PET[(p->seed + (i & 1)) % 5], h);
            }
            break;
        }
        case P_TUFT: tuft_geo(pos, p->yaw, p->s, p->seed, p->p0 > 0.5f); break;
        case P_LAMP: lamp_post(pos, p->yaw); break;
        case P_BENCH: bench_geo(pos, p->yaw); break;
        case P_PALAPA: palapa(pos, p->yaw); break;
        case P_LOUNGER: {
            static const GXColor CU[3] = {{96, 150, 172, 255}, {236, 232, 220, 255}, {214, 150, 116, 255}};
            lounger(pos, p->yaw, CU[p->seed % 3]);
            break;
        }
        case P_CRATE:
            mtx_trs(xf, pos, p->yaw, v3(p->s, p->s, p->s));
            crate_geo(xf);
            break;
        case P_BARREL: barrel_geo(pos, p->yaw); break;
        case P_VIEWER: viewer_geo(pos, p->yaw); break;
        case P_WINDSOCK: windsock_geo(pos); break;
        case P_PINE: pine_geo(pos, p->yaw, p->s, p->seed, lod); break;
        case P_CAFE: cafe_table(pos, p->yaw, p->seed); break;
        case P_TREE: tree_geo(pos, p->yaw, p->s, p->seed, lod); break;
        case P_FLAGPOLE: {
            GXColor w = rgb(236, 234, 228);
            wb_pole(v3_add(pos, v3(0, -0.2f, 0)), v3_add(pos, v3(0, p->p0 + 0.2f, 0)), 0.07f, 0.05f, 6, w, w, true);
            Mtx m;
            mtx_trs(m, v3_add(pos, v3(0, p->p0 + 0.25f, 0)), 0, v3(0.08f, 0.08f, 0.08f));
            mb_sphere(m, 6, 4, rgb(214, 186, 96));
            wb_pole(v3_add(pos, v3(0, -0.1f, 0)), v3_add(pos, v3(0, 0.25f, 0)), 0.22f, 0.18f, 8, rgb(176, 168, 156), rgb(176, 168, 156), true);
            break;
        }
    }
}

static bool ok_ground(float x, float z, float hmin, float hmax, float slope_max, float clear) {
    if (wt_in_clearing(x, z, clear)) return false;
    float h = world_island_height(x, z);
    if (h < hmin || h > hmax) return false;
    float e = 0.8f;
    float dx = wt_height(x + e, z) - wt_height(x - e, z), dz = wt_height(x, z + e) - wt_height(x, z - e);
    return sqrtf(dx * dx + dz * dz) / (2 * e) <= slope_max;
}

// keeps scatter off the buildings around the plaza and the lighthouse footing
static bool off_buildings(float x, float z) {
    float hr = v3_dist_xz(v3(x, 0, z), g_spot[SPOT_PLAZA]);
    if (hr > 15.5f && hr < 25.0f) return false;
    if (v3_dist_xz(v3(x, 0, z), g_spot[SPOT_HILLTOP]) < 8.9f) return false;
    if (v3_dist_xz(v3(x, 0, z), v3(-62, 0, 8)) < 10.5f || v3_dist_xz(v3(x, 0, z), v3(-46, 0, 30)) < 9.5f) return false;
    if (v3_dist_xz(v3(x, 0, z), v3(-28, 0, 40)) < 12.0f) return false;
    return v3_dist_xz(v3(x, 0, z), g_spot[SPOT_LIGHTHOUSE]) > 9.5f;
}

static bool spaced(float x, float z, float d, u32 kind_mask) {
    for (int i = 0; i < s_nprops; i++) {
        if (!((1u << s_props[i].kind) & kind_mask)) continue;
        float dx = s_props[i].x - x, dz = s_props[i].z - z;
        if (dx * dx + dz * dz < d * d) return false;
    }
    return true;
}

static void place_landmark_props(void) {
    V3 c = g_spot[SPOT_PLAZA];
    // plaza: lamp posts at each path gate, benches facing in, flags by the beach gate
    static const float GATES[] = {0.22f, 1.21f, -2.66f};
    for (int i = 0; i < 3; i++)
        for (int s = -1; s <= 1; s += 2) {
            float a = GATES[i] + s * 0.17f;
            add_prop(P_LAMP, c.x + sinf(a) * 16.0f, c.z + cosf(a) * 16.0f, a, 1, i, 0);
        }
    static const float BENCH_A[] = {-0.1f, -0.9f, -1.75f, 1.62f, 2.25f, 2.7f};
    for (int i = 0; i < ARRAY_LEN(BENCH_A); i++) {
        float a = BENCH_A[i];
        add_prop(P_BENCH, c.x + sinf(a) * 16.1f, c.z + cosf(a) * 16.1f, a + PI_F, 1, i, 0);
    }
    for (int i = 0; i < 3; i++) {
        float a = 3.0f + i * 0.1f;
        float x = c.x + sinf(a) * 17.2f, z = c.z + cosf(a) * 17.2f, y = world_island_height(x, z);
        add_prop(P_FLAGPOLE, x, z, 0, 1, 0, 5.4f);
        add_flag(v3(x + 0.07f, y + 5.4f, z), 0, 1.5f, 0.95f, i == 0 ? rgb(58, 96, 140) : i == 1 ? rgb(238, 236, 230) : rgb(196, 86, 70));
    }
    // cafe tables under parasols in front of the cafe
    for (int i = 0; i < 3; i++) {
        float a = 1.73f + i * 0.13f;
        add_prop(P_CAFE, c.x + sinf(a) * 18.0f, c.z + cosf(a) * 18.0f, a, 1, i, 0);
    }
    // hilltop lookout: lamps, bench and viewer facing the west cliffs, fence on the edge, windsock
    V3 h = g_spot[SPOT_HILLTOP];
    for (int i = 0; i < 3; i++) {
        float a = 0.5f + i * 2.0f;
        add_prop(P_LAMP, h.x + sinf(a) * 7.3f, h.z + cosf(a) * 7.3f, a, 1, i, 0);
    }
    add_prop(P_BENCH, h.x - 7.2f, h.z + 2.2f, -PI_F * 0.5f, 1, 0, 0);
    add_prop(P_VIEWER, h.x - 7.4f, h.z - 2.0f, -PI_F * 0.5f, 1, 0, 0);
    add_prop(P_WINDSOCK, h.x + 3.0f, h.z - 7.6f, 0, 1, 0, 0);
    // lighthouse terrace gate
    V3 l = g_spot[SPOT_LIGHTHOUSE];
    for (int s = -1; s <= 1; s += 2) {
        float a = -1.25f + s * 0.26f;
        add_prop(P_LAMP, l.x + sinf(a) * 7.7f, l.z + cosf(a) * 7.7f, a, 1, 0, 0);
    }
    add_prop(P_BENCH, l.x + sinf(0.7f) * 7.8f, l.z + cosf(0.7f) * 7.8f, 0.7f, 1, 0, 0);
    // pier: lamps on the deck corners, crates and a barrel in the margins, lamps at the steps
    V3 e = g_spot[SPOT_PIER_END];
    for (int k = 0; k < 4; k++) {
        float sx = (k & 1) ? 1 : -1, sz = (k & 2) ? 1 : -1;
        add_prop(P_LAMP, e.x + sx * 6.45f, e.z + sz * 5.45f, sx > 0 ? PI_F * 0.5f : -PI_F * 0.5f, 1, k, 0);
    }
    add_prop(P_CRATE, e.x + 6.3f, e.z - 3.5f, 0.2f, 0.8f, 0, 0);
    add_prop(P_CRATE, e.x + 6.35f, e.z - 2.7f, -0.1f, 0.62f, 0, 0);
    add_prop(P_BARREL, e.x - 6.3f, e.z + 3.6f, 0, 1, 0, 0);
    add_prop(P_LAMP, g_pier_start.x + 0.6f, g_pier_start.z - PIER_W * 0.5f - 0.5f, 0, 1, 0, 0);
    add_prop(P_LAMP, g_pier_start.x + 0.6f, g_pier_start.z + PIER_W * 0.5f + 0.5f, 0, 1, 0, 0);
    add_prop(P_FLAGPOLE, e.x + 6.45f, e.z, 0, 1, 0, 5.2f);
    add_flag(v3(e.x + 6.52f, PIER_Y + 5.2f, e.z), 0, 1.3f, 0.85f, rgb(58, 96, 140));
    // beach: palapas with loungers along the sand around the clearing
    V3 b = g_spot[SPOT_BEACH];
    int placed = 0;
    for (int i = 0; i < 400 && placed < 6; i++) {
        float a = rng_range(&s_prng, -PI_F, PI_F), d = rng_range(&s_prng, 14.5f, 19.0f);
        float x = b.x + sinf(a) * d, z = b.z + cosf(a) * d;
        float hh = world_island_height(x, z);
        if (hh < 0.45f || hh > 1.4f || wt_in_clearing(x, z, 2.5f) || !spaced(x, z, 5.0f, 1u << P_PALAPA)) continue;
        float face = PI_F * 0.5f + rng_range(&s_prng, -0.3f, 0.3f);
        add_prop(P_PALAPA, x, z, face, 1, placed, 0);
        add_prop(P_LOUNGER, x + 0.9f, z + 0.75f, face, 1, placed, 0);
        add_prop(P_LOUNGER, x + 0.9f, z - 0.8f, face, 1, placed + 1, 0);
        placed++;
    }
}

static void place_scatter(void) {
    Rng* r = &s_prng;
    // palms frame the beaches, the bay shore and the plaza
    for (int i = 0; i < 6000 && s_npalms < 34; i++) {
        float x = rng_range(r, -80, 80), z = rng_range(r, -80, 80);
        float h = world_island_height(x, z);
        float shore = smoothstep(4.0f, 1.0f, h);
        if (rng_f(r) > 0.12f + shore * 0.6f) continue;
        if (!ok_ground(x, z, 0.45f, 9, 0.5f, 1.8f) || !off_buildings(x, z)) continue;
        if (!spaced(x, z, h < 2 ? 4.5f : 9.0f, 1u << P_PALM)) continue;
        add_prop(P_PALM, x, z, rng_range(r, 0, TAU_F), rng_range(r, 0.9f, 1.1f), rng_u32(r), rng_f(r));
    }
    // shrubs in loose clumps, rocks between them
    for (int i = 0; i < 4000 && s_nveg < 85; i++) {
        float x = rng_range(r, -80, 80), z = rng_range(r, -80, 80);
        float cl = wt_noise(x * 0.05f + 20, z * 0.05f);
        if (cl < 0.0f && rng_f(r) < 0.8f) continue;
        if (!ok_ground(x, z, 1.3f, 20, 0.55f, 1.6f) || !off_buildings(x, z)) continue;
        if (!spaced(x, z, 2.6f, (1u << P_BUSH) | (1u << P_PALM) | (1u << P_ROCK))) continue;
        if (rng_f(r) < 0.8f) add_prop(P_BUSH, x, z, rng_range(r, 0, TAU_F), rng_range(r, 0.85f, 1.5f), rng_u32(r), 0);
        else add_prop(P_ROCK, x, z, rng_range(r, 0, TAU_F), rng_range(r, 0.5f, 1.0f), rng_u32(r), rng_f(r));
    }
    // boulders on cliffs and along the waterline
    for (int i = 0; i < 4000 && s_nrocks < 120; i++) {
        float x = rng_range(r, -84, 84), z = rng_range(r, -84, 84);
        float h = wt_height(x, z);
        if (h < -2.0f || h > 7 || wt_in_clearing(x, z, 3)) continue;
        if (v3_dist_xz(v3(x, 0, z), g_spot[SPOT_BAY]) < 27) continue;
        float e = 1.0f;
        float dx = wt_height(x + e, z) - wt_height(x - e, z), dz = wt_height(x, z + e) - wt_height(x, z - e);
        float sl = sqrtf(dx * dx + dz * dz) / (2 * e);
        if (sl < 0.85f) continue;
        if (!spaced(x, z, 3.2f, 1u << P_ROCK)) continue;
        add_prop(P_ROCK, x, z, rng_range(r, 0, TAU_F), rng_range(r, 1.0f, 2.3f), rng_u32(r), rng_f(r));
    }
    // forests: conifers up the mountain, broadleaf on the lower slopes, loosely clumped
    int ntrees = 0;
    for (int i = 0; i < 14000 && ntrees < 260; i++) {
        float x = rng_range(r, -62, 42), z = rng_range(r, -62, 22);
        float h = world_island_height(x, z);
        if (h < 4.0f || h > 34) continue;
        float cl = wt_noise(x * 0.06f - 13, z * 0.06f + 5);
        if (cl < -0.25f && rng_f(r) < 0.8f) continue;
        if (!ok_ground(x, z, 4.0f, 34, 1.25f, 2.0f) || !off_buildings(x, z)) continue;
        if (!spaced(x, z, 2.7f, (1u << P_PINE) | (1u << P_TREE) | (1u << P_PALM) | (1u << P_BUSH))) continue;
        bool pine = h > 11 || rng_f(r) < 0.3f;
        add_prop(pine ? P_PINE : P_TREE, x, z, rng_range(r, 0, TAU_F), rng_range(r, 0.85f, 1.35f), rng_u32(r), 0);
        ntrees++;
    }
    for (int i = 0; i < 3000 && ntrees < 200; i++) {
        float x = rng_range(r, -75, 10), z = rng_range(r, -40, 45);
        if (!ok_ground(x, z, 2.0f, 8, 0.4f, 2.5f) || !off_buildings(x, z)) continue;
        if (!spaced(x, z, 6.0f, (1u << P_PINE) | (1u << P_TREE) | (1u << P_PALM))) continue;
        add_prop(P_TREE, x, z, rng_range(r, 0, TAU_F), rng_range(r, 0.9f, 1.3f), rng_u32(r), 0);
        ntrees++;
    }
    // sea stacks off the north and west cliffs
    static const float STACKS[][3] = {{-14, -66, 3.2f}, {-6, -70, 2.2f}, {-82, -32, 2.8f}, {-81, -16, 1.8f}, {52, -56, 2.6f}, {-48, -62, 2.0f}};
    for (int i = 0; i < ARRAY_LEN(STACKS); i++)
        add_prop(P_STACK, STACKS[i][0], STACKS[i][1], rng_range(r, 0, TAU_F), STACKS[i][2], rng_u32(r), rng_f(r));
    // ground cover: flowers and grass tufts near paths and edges, dune grass on dry sand
    for (int i = 0; i < 9000 && s_nprops < MAX_PROPS - 4; i++) {
        float x = rng_range(r, -82, 82), z = rng_range(r, -82, 82);
        float h = world_island_height(x, z);
        if (h > 0.75f && h < 1.6f && rng_f(r) < 0.12f && ok_ground(x, z, 0.75f, 1.6f, 0.4f, 1.0f)) {
            add_prop(P_TUFT, x, z, rng_range(r, 0, TAU_F), rng_range(r, 0.9f, 1.3f), rng_u32(r), 1.0f);
            continue;
        }
        if (!ok_ground(x, z, 1.5f, 20, 0.5f, 0.5f) || !off_buildings(x, z)) continue;
        float n = wt_noise(x * 0.08f + 40, z * 0.08f), pd = wt_path_dist(x, z);
        if (n > 0.3f && rng_f(r) < 0.3f) add_prop(P_FLOWERS, x, z, 0, 1, rng_u32(r), 0);
        else if ((pd < 4.0f || n < -0.4f) && rng_f(r) < 0.35f) add_prop(P_TUFT, x, z, rng_range(r, 0, TAU_F), rng_range(r, 0.9f, 1.4f), rng_u32(r), 0);
    }
}

// grass card texture: tapered blades in alpha, darker toward the roots
static void build_grass_card_tex(void) {
    enum { S = 64 };
    static u8 px[S * S * 4];
    memset(px, 0, sizeof px);
    for (int b = 0; b < 22; b++) {
        u32 h = wt_hash(b, 4242);
        float x0 = 2 + h01(h) * (S - 4), hgt = (0.45f + 0.55f * h01(h >> 7)) * S, lean = (h01(h >> 13) - 0.5f) * 10;
        float w = 1.6f + 1.4f * h01(h >> 3);
        for (int y = 0; y < (int)hgt; y++) {
            float t = (float)y / hgt;
            float cx = x0 + lean * t * t, hw = w * (1 - t);
            for (int x = (int)(cx - hw - 1); x <= (int)(cx + hw + 1); x++) {
                if (x < 0 || x >= S) continue;
                if (fabsf(x + 0.5f - cx) > hw + 0.2f) continue;
                int yy = S - 1 - y;
                u8* p = px + (yy * S + x) * 4;
                u8 v = (u8)(150 + 105 * t);
                p[0] = p[1] = p[2] = v;
                p[3] = 255;
            }
        }
    }
    tex_create(&s_tex_grass_card, S, S, px, GX_TF_IA8, false, true);
}

static void grass_card(V3 p, float yaw, float s, GXColor base) {
    for (int k = 0; k < 3; k++) {
        float a = yaw + k * PI_F / 3;
        V3 d = v3(sinf(a) * 0.5f * s, 0, cosf(a) * 0.5f * s);
        GXColor lo = color_scale(base, 0.75f), hi = color_scale(base, 1.15f);
        u16 i0 = mb_vert_uv(v3_sub(p, d), v3(0, 1, 0), lo, 0.01f, 0.99f);
        u16 i1 = mb_vert_uv(v3_add(p, d), v3(0, 1, 0), lo, 0.99f, 0.99f);
        u16 i2 = mb_vert_uv(v3_add(v3_add(p, d), v3(0, 0.62f * s, 0)), v3(0, 1, 0), hi, 0.99f, 0.01f);
        u16 i3 = mb_vert_uv(v3_add(v3_sub(p, d), v3(0, 0.62f * s, 0)), v3(0, 1, 0), hi, 0.01f, 0.01f);
        mb_quad(i0, i1, i2, i3);
    }
}

static void build_grass_cards(void) {
    build_grass_card_tex();
    Rng r = {0x9a55};
    u32 total = 0;
    for (int rj = 0; rj < REG; rj++)
        for (int ri = 0; ri < REG; ri++) {
            float x0 = WT_X0 + ri * REG_SIZE, z0 = WT_X0 + rj * REG_SIZE;
            mb_begin(0);
            int n = 0;
            for (int i = 0; i < 900 && n < 150; i++) {
                float x = x0 + rng_f(&r) * REG_SIZE, z = z0 + rng_f(&r) * REG_SIZE;
                float h = world_island_height(x, z);
                if (h < 1.4f || h > 26) continue;
                float cl = wt_noise(x * 0.12f + 3, z * 0.12f - 9), pd = wt_path_dist(x, z);
                if (cl < 0.05f && pd > 3.5f) continue;
                if (!ok_ground(x, z, 1.4f, 26, 0.6f, 0.8f) || !off_buildings(x, z)) continue;
                GXColor base = color_lerp(rgb(84, 124, 58), rgb(124, 150, 70), rng_f(&r));
                grass_card(v3(x, h - 0.03f, z), rng_range(&r, 0, TAU_F), rng_range(&r, 0.8f, 1.3f), base);
                n++;
            }
            s_reg[rj * REG + ri].grass = mb_end(0);
            total += s_reg[rj * REG + ri].grass->ntris;
        }
    test_log("world: grass cards %u tris", (unsigned)total);
}

static u32 far_tris(void) {
    u32 t = 0;
    for (int i = 0; i < REG * REG; i++) t += s_reg[i].far ? s_reg[i].far->ntris : 0;
    return t;
}

static void build_regions(void) {
    u32 big_tris = 0, small_tris = 0;
    for (int rj = 0; rj < REG; rj++)
        for (int ri = 0; ri < REG; ri++) {
            Region* rg = &s_reg[rj * REG + ri];
            float x0 = WT_X0 + ri * REG_SIZE, z0 = WT_X0 + rj * REG_SIZE;
            // layer 0 = near big props, 1 = small ground cover, 2 = far stand-in for layer 0
            for (int layer = 0; layer < 3; layer++) {
                mb_begin(0);
                V3 h = g_spot[SPOT_HILLTOP];
                if (layer == 0 && h.x >= x0 && h.x < x0 + REG_SIZE && h.z >= z0 && h.z < z0 + REG_SIZE) fence_arc(h, 9.6f, -2.5f, -0.75f, 1.7f);
                for (int i = 0; i < s_nprops; i++) {
                    Prop* p = &s_props[i];
                    if (p->small != (layer == 1)) continue;
                    float px = clampf(p->x, WT_X0, -WT_X0 - 0.01f), pz = clampf(p->z, WT_X0, -WT_X0 - 0.01f);
                    if (px < x0 || px >= x0 + REG_SIZE || pz < z0 || pz >= z0 + REG_SIZE) continue;
                    if (mb_count() > 60000) break;
                    emit_prop(p, layer == 2);
                }
                s_emit_lod = false;
                Mesh* m = mb_end(0);
                if (layer == 1) { rg->small = m; small_tris += m->ntris; }
                else if (layer == 0) { rg->big = m; big_tris += m->ntris; }
                else rg->far = m;
            }
        }
    test_log("world: props %d placed, big %u tris (far stand-ins %u), small %u tris, %d palms, %d lamps", s_nprops, (unsigned)big_tris,
             (unsigned)far_tris(),
             (unsigned)small_tris, s_ncrowns, s_nlamps);
}

static void build_emissive(void) {
    mb_begin(0);
    for (int i = 0; i < s_nglass; i++) wb_box(s_glass_q[i].c, s_glass_q[i].size, s_glass_q[i].yaw, WHITE);
    s_glass = mb_end(0);
    mb_begin(0);
    for (int i = 0; i < s_ncore; i++) {
        Mtx m;
        mtx_trs(m, s_core_q[i].c, s_core_q[i].yaw, s_core_q[i].size);
        mb_box(m, WHITE);
    }
    s_lampcore = mb_end(0);
}

static void build_landmarks(void) {
    mb_begin(0); wb_build_town(); s_town = mb_end(0);
    mb_begin(0); wb_build_hotel(); s_hotel = mb_end(0);
    mb_begin(0); wb_build_court(); s_court = mb_end(0);
    mb_begin(0); wb_build_roads(); s_roads = mb_end(0);
    mb_begin(0); wb_build_marina(); s_marina = mb_end(0);
    mb_begin(0); wb_build_lighthouse(&s_lh_lamp_pos); s_lighthouse = mb_end(0);
    g_wb_lod = true;
    V3 dummy;
    mb_begin(0); wb_build_town(); s_town_far = mb_end(0);
    mb_begin(0); wb_build_hotel(); s_hotel_far = mb_end(0);
    mb_begin(0); wb_build_marina(); s_marina_far = mb_end(0);
    mb_begin(0); wb_build_lighthouse(&dummy); s_lighthouse_far = mb_end(0);
    mb_begin(0); wb_build_pier(); s_pier_far = mb_end(0);
    g_wb_lod = false;
    mb_begin(0);
    Mtx m;
    mtx_trs(m, v3_add(s_lh_lamp_pos, v3(0, -0.72f, 0)), 0, v3(0.92f, 1.42f, 0.92f));
    mb_cylinder(m, 12, false, WHITE);
    s_lh_lamp = mb_end(0);
    // the sweeping beam: two long cones fading out along their length
    mb_begin(0);
    for (int s = -1; s <= 1; s += 2) {
        const int seg = 10;
        u16 apex = mb_count();
        for (int i = 0; i <= seg; i++) {
            float a = TAU_F * i / seg;
            mb_vert(v3(0, 0, 0), v3(0, 1, 0), rgba(255, 255, 255, 70));
            mb_vert(v3(cosf(a) * 2.6f, sinf(a) * 2.6f - 3.0f, s * 55.0f), v3(0, 1, 0), rgba(255, 255, 255, 0));
        }
        for (int i = 0; i < seg; i++) mb_tri(apex + i * 2, apex + i * 2 + 1, apex + i * 2 + 3);
    }
    s_beam = mb_end(0);
    mb_begin(0); wb_build_pier(); wb_build_bridge(); s_pier = mb_end(0);
    mb_begin(0); wb_build_sailboat(); s_sailboat = mb_end(0);
    mb_begin(0); wb_build_rowboat(); s_rowboat = mb_end(0);
    mb_begin(0); wb_build_motorboat(); s_motorboat = mb_end(0);
    // a natural arch off the north-east tip, big enough to glide through: a noisy rock tube
    // swept along a half ellipse, flat-shaded so its facets catch the light
    mb_begin(0);
    enum { RINGS = 16, SIDES = 9 };
    V3 ring[RINGS + 1][SIDES];
    for (int k = 0; k <= RINGS; k++) {
        float t = (float)k / RINGS, th = PI_F * t;
        V3 c = v3(80 + 0.9f * sinf(th * 3), -2.5f + 12.5f * sinf(th), -35.5f - 9.5f * cosf(th));
        V3 tg = v3_norm(v3(0.9f * 3 * cosf(th * 3) * 0.2f, 12.5f * cosf(th), 9.5f * sinf(th)));
        V3 nx = v3(1, 0, 0), ny = v3_norm(v3_cross(tg, nx));
        float r = lerpf(3.6f, 2.3f, powf(sinf(th), 0.7f));
        for (int i = 0; i < SIDES; i++) {
            float a2 = TAU_F * i / SIDES;
            float jit = 1 + 0.22f * ((wt_hash(i, k * 7 + 3) & 1023) / 1023.0f - 0.5f) * 2;
            ring[k][i] = v3_add(c, v3_add(v3_scale(nx, cosf(a2) * r * 1.35f * jit), v3_scale(ny, sinf(a2) * r * jit)));
        }
    }
    for (int k = 0; k < RINGS; k++)
        for (int i = 0; i < SIDES; i++) {
            int i1 = (i + 1) % SIDES;
            u32 h = wt_hash(i * 31 + k, 515);
            GXColor col = wb_vary((k + i) & 1 ? rgb(166, 154, 140) : rgb(152, 144, 134), h, 0.07f);
            V3 n = v3_cross(v3_sub(ring[k + 1][i], ring[k][i]), v3_sub(ring[k][i1], ring[k][i]));
            if (n.y > 0.5f * v3_len(n)) col = color_lerp(col, rgb(118, 140, 88), 0.35f);
            wb_flat_quad(ring[k][i], ring[k + 1][i], ring[k + 1][i1], ring[k][i1], col);
        }
    s_arch = mb_end(0);
}

static void build_flags(void) {
    mb_begin(0);
    for (int f = 0; f < s_nflags; f++) {
        u16 b = mb_count();
        for (int j = 0; j < 3; j++)
            for (int i = 0; i < 5; i++) mb_vert(v3_add(s_flags[f].top, v3(i * 0.3f, -j * 0.4f, 0)), v3(0, 0, 1), s_flags[f].c);
        for (int j = 0; j < 2; j++)
            for (int i = 0; i < 4; i++) {
                u16 a = b + j * 5 + i;
                mb_quad(a, a + 5, a + 6, a + 1);
            }
    }
    s_flag_mesh = mb_end(0);
}

void wp_build(void) {
    build_standalone();
    s_props = malloc(sizeof(Prop) * MAX_PROPS);
    build_landmarks();
    place_landmark_props();
    place_scatter();
    build_regions();
    build_grass_cards();
    build_emissive();
    build_flags();
    test_log("world: town %u tris, lighthouse %u, pier %u, %d flags", (unsigned)s_town->ntris, (unsigned)s_lighthouse->ntris,
             (unsigned)s_pier->ntris, s_nflags);
}

void wp_bake(void) {}

void wp_update(void) {
    Mesh* m = s_flag_mesh;
    if (!m || !m->nverts) return;
    for (int f = 0; f < s_nflags; f++) {
        Flag* fl = &s_flags[f];
        float cy = cosf(fl->yaw), sy = sinf(fl->yaw);
        for (int j = 0; j < 3; j++)
            for (int i = 0; i < 5; i++) {
                int v = f * 15 + j * 5 + i;
                float u = i / 4.0f, w = j / 2.0f;
                float ph = u * 4.2f - g_wt * 5.5f + fl->ph;
                float wave = sinf(ph) * 0.13f * u + sinf(u * 7 - g_wt * 8.3f) * 0.03f * u;
                float lx = u * fl->w, ly = -w * fl->h - u * u * 0.1f, lz = wave;
                m->pos[v * 3] = fl->top.x + lx * cy + lz * sy;
                m->pos[v * 3 + 1] = fl->top.y + ly;
                m->pos[v * 3 + 2] = fl->top.z - lx * sy + lz * cy;
                float d = cosf(ph) * 0.13f * 4.2f * u / fl->w;
                V3 n = v3_norm(v3(-d, 0, 1));
                m->nrm[v * 3] = n.x * cy + n.z * sy;
                m->nrm[v * 3 + 1] = 0;
                m->nrm[v * 3 + 2] = -n.x * sy + n.z * cy;
            }
    }
    DCFlushRange(m->pos, m->nverts * 12);
    DCFlushRange(m->nrm, m->nverts * 12);
}

// ---------------------------------------------------------------- draw

static void draw_static(Mesh* m, Mtx id) {
    if (m && m->ntris && wr_visible(m->center, m->radius)) { gfx_draw(m, id, WHITE); wr_stat(WS_LANDMARKS, m); }
}

#define TOWN_NEAR 45.0f

static void draw_lod(Mesh* near, Mesh* far, float d, Mtx id) {
    if (!near || !near->ntris || !wr_visible(near->center, near->radius)) return;
    Mesh* m = wr_dist(near->center) - near->radius > d ? far : near;
    gfx_draw(m, id, WHITE);
    wr_stat(WS_LANDMARKS, m);
}

void wp_draw(void) {
    Mtx id;
    mtx_identity(id);
    for (int i = 0; i < REG * REG; i++) {
        Region* rg = &s_reg[i];
        Mesh* b = rg->big;
        if (b->ntris && wr_visible(b->center, b->radius)) {
            bool far = wr_dist(b->center) - b->radius > 30;
            gfx_draw(far ? rg->far : b, id, WHITE);
            wr_stat(far ? WS_PROPS_FAR : WS_PROPS, far ? rg->far : b);
        }
        Mesh* m = rg->small;
        if (m->ntris && wr_visible(m->center, m->radius) && wr_dist(m->center) - m->radius < 50) {
            gfx_cull(GX_CULL_NONE);
            gfx_draw(m, id, WHITE);
            gfx_cull(GX_CULL_BACK);
            wr_stat(WS_SMALL, m);
        }
    }
    draw_lod(s_town, s_town_far, TOWN_NEAR, id);
    draw_lod(s_hotel, s_hotel_far, 50, id);
    draw_lod(s_marina, s_marina_far, 40, id);
    if (wr_visible(s_court->center, s_court->radius) && wr_dist(s_court->center) < 140) draw_static(s_court, id);
    if (wr_visible(s_roads->center, s_roads->radius) && wr_dist(s_roads->center) - s_roads->radius < 60) draw_static(s_roads, id);
    draw_lod(s_lighthouse, s_lighthouse_far, 70, id);
    draw_lod(s_pier, s_pier_far, 45, id);
    draw_static(s_arch, id);
    // grass cards: crisp alpha-tested blades, only close to the camera
    GXColor gt = color_lerp(g_wp.terr_shadow, g_wp.terr_lit, 0.8f);
    gfx_alpha_cutout(true);
    gfx_cull(GX_CULL_NONE);
    for (int i = 0; i < REG * REG; i++) {
        Mesh* m = s_reg[i].grass;
        if (!m || !m->ntris || !wr_visible(m->center, m->radius) || wr_dist(m->center) - m->radius > 26) continue;
        gfx_draw_tex(m, id, &s_tex_grass_card, gt, false);
        wr_stat(WS_SMALL, m);
    }
    gfx_cull(GX_CULL_BACK);
    gfx_alpha_cutout(false);
    gfx_cull(GX_CULL_NONE);
    if (s_nflags) gfx_draw(s_flag_mesh, id, WHITE);
    gfx_cull(GX_CULL_BACK);
    // moored sailboat beside the pier, a rowboat pulled up on the beach
    V3 e = g_spot[SPOT_PIER_END];
    V3 bp = v3(e.x - 3.0f, 0.06f + ws_wave(e.x - 3, e.z - 9) * 0.7f, e.z - 9.0f);
    if (wr_visible(bp, 7)) {
        Mtx m;
        mtx_trs_euler(m, bp, v3(sinf(g_wt * 1.1f) * 0.035f, PI_F * 0.5f + 0.1f, sinf(g_wt * 0.9f + 1) * 0.05f), v3(1, 1, 1));
        gfx_draw(s_sailboat, m, WHITE);
    }
    // marina berths
    static const float BERTHS[][4] = {{-31.6f, 38.0f, 0.12f, 0}, {-24.4f, 39.5f, -0.1f, 1}, {-31.8f, 43.5f, 0.05f, 2}, {-24.2f, 45.0f, 0.1f, 0}};
    for (int i = 0; i < ARRAY_LEN(BERTHS); i++) {
        V3 p = v3(BERTHS[i][0], 0.05f + ws_wave(BERTHS[i][0], BERTHS[i][1]) * 0.5f, BERTHS[i][1]);
        if (!wr_visible(p, 7)) continue;
        Mtx m;
        float yaw = (p.x < -28 ? -PI_F * 0.5f : PI_F * 0.5f) + BERTHS[i][2];
        mtx_trs_euler(m, p, v3(sinf(g_wt * 1.2f + i) * 0.03f, yaw, sinf(g_wt * 0.9f + i * 2) * 0.04f), v3(0.9f, 0.9f, 0.9f));
        Mesh* b = BERTHS[i][3] == 0 ? s_sailboat : BERTHS[i][3] == 1 ? s_motorboat : s_rowboat;
        gfx_draw(b, m, WHITE);
    }
    V3 rb = v3(g_spot[SPOT_BEACH].x - 3.5f, 0, g_spot[SPOT_BEACH].z - 15.2f);
    rb.y = world_island_height(rb.x, rb.z) - 0.05f;
    if (wr_visible(rb, 2)) {
        Mtx m;
        mtx_trs_euler(m, rb, v3(0.03f, 1.2f, 0.1f), v3(1, 1, 1));
        gfx_draw(s_rowboat, m, WHITE);
    }
    // palm crowns sway individually, with a cheaper crown in the distance
    gfx_cull(GX_CULL_NONE);
    for (int i = 0; i < s_ncrowns; i++) {
        Crown* c = &s_crowns[i];
        if (!wr_visible(c->top, 3.6f * c->s)) continue;
        float sw = sinf(g_wt * 1.1f + c->ph) * 0.04f + sinf(g_wt * 2.3f + c->ph * 1.7f) * 0.012f;
        Mtx m;
        mtx_trs_euler(m, c->top, v3(sw, c->yaw, sw * 0.7f - 0.05f), v3(c->s, c->s, c->s));
        Mesh* cm = wr_dist(c->top) < 32 ? s_palm_crown[c->v] : s_palm_crown_far;
        gfx_draw(cm, m, WHITE);
        wr_stat(WS_CROWNS, cm);
    }
    gfx_cull(GX_CULL_BACK);
    // emissive glass and lantern glass
    // window glass belongs to the near town; the far town carries its own dark panes
    bool town_near = wr_visible(s_town->center, s_town->radius) && wr_dist(s_town->center) - s_town->radius <= TOWN_NEAR;
    bool hotel_near = wr_visible(s_hotel->center, s_hotel->radius) && wr_dist(s_hotel->center) - s_hotel->radius <= 50;
    if (town_near || hotel_near) {
        gfx_draw_unlit(s_glass, id, g_wp.window_col);
        wr_stat(WS_EMISSIVE, s_glass);
    }
    wr_stat(WS_EMISSIVE, s_lampcore);
    GXColor core = color_lerp(rgb(236, 232, 214), color_scale(g_wp.lamp_col, 1.1f), g_wp.lamps);
    gfx_draw_unlit(s_lampcore, id, core);
    GXColor lh = color_lerp(rgb(200, 214, 220), rgb(255, 236, 180), saturate(g_wp.lamps * 1.3f));
    if (wr_visible(s_lh_lamp->center, s_lh_lamp->radius)) gfx_draw_unlit(s_lh_lamp, id, lh);
}

void wp_draw_night(void) {
    if (g_wp.lamps <= 0.05f) return;
    wr_additive_begin();
    float k = g_wp.lamps;
    for (int i = 0; i < s_nlamps; i++) {
        V3 p = s_lamps[i];
        if (!wr_visible(p, 6)) continue;
        GXColor c = g_wp.lamp_col;
        gfx_billboard(p, 2.0f, 2.0f, 0, with_alpha(c, 0.5f * k), NULL);
        gfx_billboard(p, 0.6f, 0.6f, 0, with_alpha(rgb(255, 240, 214), 0.75f * k), NULL);
        wr_ground_glow(v3(p.x, s_lamp_ground[i] + 0.05f, p.z), 3.4f, with_alpha(c, 0.3f * k));
    }
    gfx_billboard(s_lh_lamp_pos, 5, 5, 0, with_alpha(rgb(255, 236, 180), 0.55f * k), NULL);
    // the beam only sweeps once it is properly dusk
    float bk = smoothstep(0.6f, 1.0f, k);
    if (bk > 0.01f) {
        Mtx m;
        mtx_trs(m, s_lh_lamp_pos, g_wt * 0.6f, v3(1, 1, 1));
        gfx_cull(GX_CULL_NONE);
        gfx_draw_unlit(s_beam, m, with_alpha(rgb(255, 242, 210), bk * 0.45f));
        gfx_cull(GX_CULL_BACK);
    }
    wr_additive_end();
}

int wp_props_in_circle(float x, float z, float r) {
    int n = 0;
    for (int i = 0; i < s_nprops; i++) {
        float dx = s_props[i].x - x, dz = s_props[i].z - z;
        if (dx * dx + dz * dz < r * r) n++;
    }
    return n;
}

int wp_occluders(float* o, int max) {
    int n = 0;
#define OCC(x_, y_, z_, r_, a_, b_, k_) do { if (n < max) { float* q = o + n * 7; q[0] = x_; q[1] = y_; q[2] = z_; q[3] = r_; q[4] = a_; q[5] = b_; q[6] = k_; n++; } } while (0)
    for (int i = 0; i < s_ncrowns; i++) {
        Crown* c = &s_crowns[i];
        OCC(c->top.x, c->top.y - 0.5f, c->top.z, 2.2f * c->s, 0, 0, 0);
    }
    for (int i = 0; i < s_nprops; i++) {
        Prop* p = &s_props[i];
        if (p->kind == P_BUSH) OCC(p->x, p->y + 0.55f * p->s, p->z, 0.75f * p->s, 0, 0, 0);
        else if (p->kind == P_ROCK && p->s > 0.8f) OCC(p->x, p->y + 0.25f * p->s, p->z, 0.7f * p->s, 0, 0, 0);
        else if (p->kind == P_STACK) OCC(p->x, 0, p->z, p->s * 0.9f, -3, p->s * 1.9f, 1);
        else if (p->kind == P_PALAPA) OCC(p->x, p->y + 2.2f, p->z, 1.6f, 0, 0, 0);
        else if (p->kind == P_PINE) OCC(p->x, 0, p->z, 1.25f * p->s, p->y + 0.8f * p->s, p->y + 4.4f * p->s, 1);
        else if (p->kind == P_TREE) OCC(p->x, p->y + 2.8f * p->s, p->z, 1.5f * p->s, 0, 0, 0);
        else if (p->kind == P_CAFE) OCC(p->x, p->y + 2.1f, p->z, 1.1f, 0, 0, 0);
    }
    V3 l = g_spot[SPOT_LIGHTHOUSE];
    OCC(l.x, l.y, l.z, 2.0f, l.y - 1, l.y + 14.5f, 1);
    // the hotel as a few columns along its length
    for (int k = -2; k <= 2; k++) OCC(-46, 3.1f, 30 + k * 2.6f, 3.2f, 2.0f, 3.1f + 10.4f, 1);
    n += wb_town_occluders(o + n * 7, max - n);
#undef OCC
    return n;
}
