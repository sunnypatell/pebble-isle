// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// pier puck art: the lacquered deck table, its brass, the reflections in its surface and
// the pucks and mallets. lighting is baked per vertex against the fixed play camera, which
// gives lacquer and brass a real sheen until the engine's gloss lands
#include "puck.h"
#include "../../core/mem.h"
#include "../../core/test.h"

Mtx g_tbl;
V3 tbl_w(V3 p) { return mtx_apply(g_tbl, p); }

// ---------------------------------------------------------------- light (time of day: day)

typedef struct { float r, g, b; } C3;
static C3 c3(float r, float g, float b) { C3 c = {r, g, b}; return c; }
static C3 c3_add(C3 a, C3 b) { return c3(a.r + b.r, a.g + b.g, a.b + b.b); }
static C3 c3_mul(C3 a, C3 b) { return c3(a.r * b.r, a.g * b.g, a.b * b.b); }
static C3 c3_s(C3 a, float s) { return c3(a.r * s, a.g * s, a.b * s); }
static C3 c3_lerp(C3 a, C3 b, float t) { return c3(lerpf(a.r, b.r, t), lerpf(a.g, b.g, t), lerpf(a.b, b.b, t)); }
static float c3_lum(C3 a) { return a.r * 0.3f + a.g * 0.59f + a.b * 0.11f; }

// matches the day palette in world.c so the table sits in the island's light
#define SUN_C   c3(1.0f, 0.98f, 0.94f)
#define AMB_C   c3(0.157f, 0.173f, 0.227f)
#define SKY_TOP c3(0.18f, 0.447f, 0.816f)
#define SKY_MID c3(0.384f, 0.627f, 0.894f)
#define SKY_HOR c3(0.80f, 0.88f, 0.95f)
#define DECK_C  c3(0.72f, 0.61f, 0.47f)

static V3 s_sun;   // toward the sun, table-local
static V3 s_eye;

static V3 w2l_dir(V3 w) {
    return v3(g_tbl[0][0] * w.x + g_tbl[1][0] * w.y + g_tbl[2][0] * w.z, g_tbl[0][1] * w.x + g_tbl[1][1] * w.y + g_tbl[2][1] * w.z,
              g_tbl[0][2] * w.x + g_tbl[1][2] * w.y + g_tbl[2][2] * w.z);
}
V3 tbl_l(V3 w) { return w2l_dir(v3_sub(w, v3(g_tbl[0][3], g_tbl[1][3], g_tbl[2][3]))); }

static C3 env(V3 r) {
    if (r.y < 0) return c3_lerp(c3_s(SKY_HOR, 0.8f), c3_s(DECK_C, 0.45f), saturate(-r.y * 3));
    C3 c = c3_lerp(SKY_HOR, SKY_MID, smoothstep(0, 0.3f, r.y));
    return c3_lerp(c, SKY_TOP, smoothstep(0.3f, 1.0f, r.y));
}


static C3 shade(V3 p, V3 n, C3 alb, int mat) {
    float ndl = maxf(0, v3_dot(n, s_sun));
    C3 ld = c3_add(c3_add(c3_s(AMB_C, 1.3f), c3_s(SUN_C, ndl * 0.82f)), c3_s(SKY_MID, (0.5f + 0.5f * n.y) * 0.22f));
    V3 v = v3_norm(v3_sub(s_eye, p));
    float ndv = maxf(v3_dot(n, v), 0);
    V3 r = v3_sub(v3_scale(n, 2 * ndv), v);
    float rs = maxf(0, v3_dot(r, s_sun));
    float f5 = powf(1 - ndv, 5);
    switch (mat) {
        case MAT_LACQ: {
            float F = minf(1, (0.05f + 0.95f * f5) * 1.5f + 0.03f);
            C3 c = c3_add(c3_s(c3_mul(alb, ld), 1 - F), c3_s(env(r), F));
            return c;
        }
        case MAT_BRASS: {
            float lum = c3_lum(env(r));
            C3 c = c3_s(alb, (0.20f + 1.05f * lum) * (0.6f + 0.4f * ndl));
            return c3_add(c, c3_s(c3(1.0f, 0.95f, 0.8f), powf(rs, 30) * 0.35f));
        }
        case MAT_WOOD: {
            float F = minf(1, (0.04f + 0.96f * f5) * 1.2f);
            return c3_add(c3_s(c3_mul(alb, ld), 1 - F * 0.5f), c3_s(env(r), F * 0.35f));
        }
        case MAT_DARK: return c3_mul(alb, c3_add(c3_s(AMB_C, 1.6f), c3_s(SUN_C, ndl * 0.25f)));
        default: return c3_mul(alb, ld);
    }
}

// rewrite a finished mesh's vertex colours with baked light; xf places it in table space
void art_bake(Mesh* m, int mat, Mtx xf) {
    if (!m || !m->clr) return;
    for (int i = 0; i < m->nverts; i++) {
        V3 p = v3(m->pos[i * 3], m->pos[i * 3 + 1], m->pos[i * 3 + 2]);
        V3 n = v3(m->nrm[i * 3], m->nrm[i * 3 + 1], m->nrm[i * 3 + 2]);
        if (xf) {
            p = mtx_apply(xf, p);
            n = mtx_apply_dir(xf, n);
        }
        n = v3_norm(n);
        u8* c = m->clr + i * 4;
        C3 o = shade(p, n, c3(c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f), mat);
        c[0] = (u8)clampf(o.r * 255, 0, 255);
        c[1] = (u8)clampf(o.g * 255, 0, 255);
        c[2] = (u8)clampf(o.b * 255, 0, 255);
    }
    DCFlushRange(m->clr, m->nverts * 4);
}

// ---------------------------------------------------------------- textures

static float hash2(int x, int y) {
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xffffff) / 16777216.0f;
}
static float vnoise(float x, float y, int px, int py) {
    int x0 = (int)floorf(x), y0 = (int)floorf(y);
    float fx = x - x0, fy = y - y0;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    int xa = ((x0 % px) + px) % px, xb = (xa + 1) % px, ya = ((y0 % py) + py) % py, yb = (ya + 1) % py;
    return lerpf(lerpf(hash2(xa, ya), hash2(xb, ya), fx), lerpf(hash2(xa, yb), hash2(xb, yb), fx), fy);
}

static Texture s_tx_deck, s_tx_walnut, s_tx_detail, s_tx_line;
#define DECK_TX 256
#define DECK_BOARDS 4

// four wide lacquered mahogany boards laid along the table. each board is its own tree (tone,
// hue, figure scale); the seams are fine dark joints that vary a little along their length
static void make_deck_tex(u8* px) {
    int n = DECK_TX, bh = n / DECK_BOARDS;
    for (int y = 0; y < n; y++) {
        int b = y / bh;
        float fy = (float)(y % bh) + 0.5f, vb = fy / bh;
        float tone = 0.84f + 0.24f * hash2(b, 3), red = 0.92f + 0.14f * hash2(b, 5), ph = hash2(b, 11) * 10;
        float fs = 1.6f + 1.6f * hash2(b, 13), slope = (hash2(b, 17) - 0.5f) * 0.8f;
        for (int x = 0; x < n; x++) {
            float u = (float)x / n;
            float warp = vnoise(u * 3 + ph, vb * 2 + b, 3, 2 + DECK_BOARDS) * 1.4f + vnoise(u * 9 + ph, vb * 4, 9, 4) * 0.22f;
            float ring = 0.5f + 0.5f * sinf((vb * fs + u * slope + warp + ph) * TAU_F);
            float figure = smoothstep(0.72f, 0.98f, ring);
            float fiber = vnoise(u * 8 + ph, vb * 36, 8, 36);
            float ribbon = 0.5f + 0.5f * sinf((u * 4 + vnoise(u * 2, vb + b, 2, 1 + DECK_BOARDS) * 0.9f + ph) * TAU_F);
            float l = tone * (0.95f - 0.15f * figure - 0.07f * fiber + 0.07f * ribbon);
            float r = 0.58f * red * l, g = 0.27f * l, bl = 0.155f * l / red;
            // a fine dark joint between boards, tighter in places
            float d = minf(fy, bh - fy);
            float tight = 0.55f + 0.45f * vnoise(u * 7, (float)b, 7, DECK_BOARDS + 1);
            float seam = (1 - smoothstep(0.25f, 0.9f, d)) * tight;
            r = lerpf(r, 0.13f, seam * 0.8f), g = lerpf(g, 0.07f, seam * 0.8f), bl = lerpf(bl, 0.05f, seam * 0.8f);
            u8* p = px + (y * n + x) * 4;
            p[0] = (u8)clampf(r * 255, 0, 255);
            p[1] = (u8)clampf(g * 255, 0, 255);
            p[2] = (u8)clampf(bl * 255, 0, 255);
            p[3] = 255;
        }
    }
}

static void make_walnut_tex(u8* px, int n) {
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            float u = (float)x / n, v = (float)y / n;
            float warp = vnoise(u * 2, v * 3, 2, 3) * 1.5f + vnoise(u * 6, v * 5, 6, 5) * 0.3f;
            float ring = 0.5f + 0.5f * sinf((v * 9 + warp) * TAU_F);
            float l = 0.92f - 0.12f * smoothstep(0.7f, 0.97f, ring) - 0.07f * vnoise(u * 4, v * 48, 4, 48);
            u8* p = px + (y * n + x) * 4;
            p[0] = (u8)clampf(l * 0.34f * 255, 0, 255);
            p[1] = (u8)clampf(l * 0.215f * 255, 0, 255);
            p[2] = (u8)clampf(l * 0.15f * 255, 0, 255);
            p[3] = 255;
        }
}

// mid-grey fibre noise for the detail layer: neutral on average, stretched along the grain
static void make_detail_tex(u8* px, int n) {
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            float u = (float)x / n, v = (float)y / n;
            float l = 0.5f + 0.09f * (vnoise(u * 4, v * 32, 4, 32) - 0.5f) + 0.05f * (vnoise(u * 16, v * 64, 16, 64) - 0.5f) +
                      0.025f * (hash2(x, y) - 0.5f);
            u8* p = px + (y * n + x) * 4;
            // the engine's i8 encoder takes the intensity from the alpha byte
            p[0] = p[1] = p[2] = p[3] = (u8)clampf(l * 255, 0, 255);
        }
}

#define C_WALNUT  rgb(255, 255, 255)
#define C_BRASS   rgb(222, 172, 84)
#define C_MAHOG   rgb(120, 52, 32)
#define C_EBONY   rgb(34, 26, 24)
#define C_IVORY   rgb(236, 226, 204)
#define C_CHUTE   rgb(46, 34, 28)

// brass lines are the opaque middle of a wider strip: below a pixel they fade instead of breaking into dots
#define LINE_PAD 4.0f
#define LINE_TX 128
#define LINE_V 0.25f    // one strip across, of the four the texture holds
static void make_line_tex(u8* px) {
    int per = (int)(LINE_TX * LINE_V), half = (int)(per / LINE_PAD) / 2;
    for (int y = 0; y < LINE_TX; y++)
        for (int x = 0; x < LINE_TX; x++) {
            u8* p = px + (y * LINE_TX + x) * 4;
            int d = y % per - per / 2;
            p[0] = p[1] = p[2] = 255;
            p[3] = d >= -half && d < half ? 255 : 0;
        }
}

// ---------------------------------------------------------------- geometry helpers

typedef struct { V3 p, n; GXColor c; float u, v; } Vx;
static Vx vx(V3 p, V3 n, GXColor c, float u, float v) { Vx r = {p, n, c, u, v}; return r; }

// emits a quad facing the side its normals point to, whatever order the corners came in
static void oquad(Vx a, Vx b, Vx c, Vx d) {
    V3 f = v3_cross(v3_sub(b.p, a.p), v3_sub(c.p, a.p));
    if (v3_dot(f, f) < 1e-14f) f = v3_cross(v3_sub(c.p, a.p), v3_sub(d.p, a.p));
    V3 want = v3_add(v3_add(a.n, b.n), v3_add(c.n, d.n));
    u16 ia = mb_vert_uv(a.p, a.n, a.c, a.u, a.v), ib = mb_vert_uv(b.p, b.n, b.c, b.u, b.v);
    u16 ic = mb_vert_uv(c.p, c.n, c.c, c.u, c.v), id = mb_vert_uv(d.p, d.n, d.c, d.u, d.v);
    if (v3_dot(f, want) >= 0) mb_quad(ia, ib, ic, id);
    else mb_quad(ia, id, ic, ib);
}

static void otri(Vx a, Vx b, Vx c) {
    V3 f = v3_cross(v3_sub(b.p, a.p), v3_sub(c.p, a.p));
    V3 want = v3_add(v3_add(a.n, b.n), c.n);
    u16 ia = mb_vert_uv(a.p, a.n, a.c, a.u, a.v), ib = mb_vert_uv(b.p, b.n, b.c, b.u, b.v), ic = mb_vert_uv(c.p, c.n, c.c, c.u, c.v);
    if (v3_dot(f, want) >= 0) mb_tri(ia, ib, ic);
    else mb_tri(ia, ic, ib);
}

// axis-aligned box with planar uvs (uv_scale texture repeats per unit), all six faces
static void box_uv(V3 lo, V3 hi, GXColor c, float s, bool bottom) {
    V3 q[8];
    for (int i = 0; i < 8; i++) q[i] = v3((i & 1) ? hi.x : lo.x, (i & 2) ? hi.y : lo.y, (i & 4) ? hi.z : lo.z);
    V3 ny = v3(0, 1, 0), nd = v3(0, -1, 0), px = v3(1, 0, 0), nx = v3(-1, 0, 0), pz = v3(0, 0, 1), nz = v3(0, 0, -1);
    oquad(vx(q[2], ny, c, lo.x * s, lo.z * s), vx(q[3], ny, c, hi.x * s, lo.z * s), vx(q[7], ny, c, hi.x * s, hi.z * s), vx(q[6], ny, c, lo.x * s, hi.z * s));
    if (bottom)
        oquad(vx(q[0], nd, c, lo.x * s, lo.z * s), vx(q[1], nd, c, hi.x * s, lo.z * s), vx(q[5], nd, c, hi.x * s, hi.z * s), vx(q[4], nd, c, lo.x * s, hi.z * s));
    oquad(vx(q[1], px, c, lo.z * s, lo.y * s), vx(q[3], px, c, lo.z * s, hi.y * s), vx(q[7], px, c, hi.z * s, hi.y * s), vx(q[5], px, c, hi.z * s, lo.y * s));
    oquad(vx(q[0], nx, c, lo.z * s, lo.y * s), vx(q[2], nx, c, lo.z * s, hi.y * s), vx(q[6], nx, c, hi.z * s, hi.y * s), vx(q[4], nx, c, hi.z * s, lo.y * s));
    oquad(vx(q[4], pz, c, lo.x * s, lo.y * s), vx(q[5], pz, c, hi.x * s, lo.y * s), vx(q[7], pz, c, hi.x * s, hi.y * s), vx(q[6], pz, c, lo.x * s, hi.y * s));
    oquad(vx(q[0], nz, c, lo.x * s, lo.y * s), vx(q[1], nz, c, hi.x * s, lo.y * s), vx(q[3], nz, c, hi.x * s, hi.y * s), vx(q[2], nz, c, lo.x * s, hi.y * s));
}

// surface of revolution around +y at base: profile (r[i], y[i]) from bottom to top, band i
// coloured col[i]; profile corners sharper than ~35 degrees stay crisp
void art_lathe(V3 base, const float* r, const float* y, const GXColor* col, int n, int seg) {
    V2 sn[24], pn[24];
    for (int i = 0; i + 1 < n; i++) {
        V2 t = v2_norm(v2(r[i + 1] - r[i], y[i + 1] - y[i]));
        sn[i] = v2(t.z, -t.x);
    }
    for (int i = 0; i < n; i++) {
        V2 a = sn[i > 0 ? i - 1 : 0], b = sn[i < n - 1 ? i : n - 2];
        pn[i] = v2_norm(v2_add(a, b));
    }
    for (int i = 0; i + 1 < n; i++) {
        V2 na = v2_dot(sn[i], pn[i]) > 0.82f ? pn[i] : sn[i];
        V2 nb = v2_dot(sn[i], pn[i + 1]) > 0.82f ? pn[i + 1] : sn[i];
        for (int j = 0; j < seg; j++) {
            float a0 = j * TAU_F / seg, a1 = (j + 1) * TAU_F / seg;
            float c0 = cosf(a0), s0 = -sinf(a0), c1 = cosf(a1), s1 = -sinf(a1);
            V3 p00 = v3(base.x + r[i] * c0, base.y + y[i], base.z + r[i] * s0), p01 = v3(base.x + r[i] * c1, base.y + y[i], base.z + r[i] * s1);
            V3 p10 = v3(base.x + r[i + 1] * c0, base.y + y[i + 1], base.z + r[i + 1] * s0);
            V3 p11 = v3(base.x + r[i + 1] * c1, base.y + y[i + 1], base.z + r[i + 1] * s1);
            V3 n00 = v3(na.x * c0, na.z, na.x * s0), n01 = v3(na.x * c1, na.z, na.x * s1);
            V3 n10 = v3(nb.x * c0, nb.z, nb.x * s0), n11 = v3(nb.x * c1, nb.z, nb.x * s1);
            float u0 = (float)j / seg, u1 = (float)(j + 1) / seg;
            oquad(vx(p00, n00, col[i], u0, y[i] * 8), vx(p01, n01, col[i], u1, y[i] * 8), vx(p11, n11, col[i], u1, y[i + 1] * 8),
                  vx(p10, n10, col[i], u0, y[i + 1] * 8));
        }
    }
}

static void ring_flat(V3 c, float r0, float r1, float y, int seg, GXColor col) {
    V3 up = v3(0, 1, 0);
    const float v = LINE_V * 0.5f;
    for (int j = 0; j < seg; j++) {
        float a0 = j * TAU_F / seg, a1 = (j + 1) * TAU_F / seg;
        V3 p0 = v3(c.x + cosf(a0) * r0, y, c.z + sinf(a0) * r0), p1 = v3(c.x + cosf(a1) * r0, y, c.z + sinf(a1) * r0);
        V3 p2 = v3(c.x + cosf(a1) * r1, y, c.z + sinf(a1) * r1), p3 = v3(c.x + cosf(a0) * r1, y, c.z + sinf(a0) * r1);
        oquad(vx(p0, up, col, 0, v), vx(p1, up, col, 0, v), vx(p2, up, col, 0, v), vx(p3, up, col, 0, v));
    }
}

// brass line in the surface plane along radius r, w to each side, angles a0..a1 around c
static void arc_line(V2 c, float r, float w, float a0, float a1, float y, int seg) {
    V3 up = v3(0, 1, 0);
    float r0 = r - w * LINE_PAD, r1 = r + w * LINE_PAD;
    for (int j = 0; j < seg; j++) {
        float b0 = lerpf(a0, a1, (float)j / seg), b1 = lerpf(a0, a1, (float)(j + 1) / seg);
        V3 p0 = v3(c.x + cosf(b0) * r0, y, c.z + sinf(b0) * r0), p1 = v3(c.x + cosf(b1) * r0, y, c.z + sinf(b1) * r0);
        V3 p2 = v3(c.x + cosf(b1) * r1, y, c.z + sinf(b1) * r1), p3 = v3(c.x + cosf(b0) * r1, y, c.z + sinf(b0) * r1);
        oquad(vx(p0, up, C_BRASS, 0, 0), vx(p1, up, C_BRASS, 0, 0), vx(p2, up, C_BRASS, 0, LINE_V), vx(p3, up, C_BRASS, 0, LINE_V));
    }
}

static void line_flat(V2 a, V2 b, float w, float y) {
    V2 n = v2_scale(v2_norm(v2_perp(v2_sub(b, a))), w * LINE_PAD);
    V3 up = v3(0, 1, 0);
    oquad(vx(v3(a.x - n.x, y, a.z - n.z), up, C_BRASS, 0, 0), vx(v3(b.x - n.x, y, b.z - n.z), up, C_BRASS, 0, 0),
          vx(v3(b.x + n.x, y, b.z + n.z), up, C_BRASS, 0, LINE_V), vx(v3(a.x + n.x, y, a.z + n.z), up, C_BRASS, 0, LINE_V));
}

// ---------------------------------------------------------------- rails

// outward unit normal of polyline segment i (away from the table centre)
static V2 seg_out(const V2* p, int i) {
    V2 n = v2_norm(v2_perp(v2_sub(p[i + 1], p[i])));
    V2 mid = v2_lerp(p[i], p[i + 1], 0.5f);
    if (v2_dot(n, mid) < 0) n = v2_scale(n, -1);
    return n;
}

// sweeps a cross-section (o = outward offset from the wall line, y = height) along a rail
// polyline with mitred joints. smooth = per-point profile normals (round sections)
static void extrude(const V2* pts, int np, const float* po, const float* py, int npr, bool smooth, GXColor col, float us, float vs) {
    V2 out[MAX_RAIL_PTS], mit[MAX_RAIL_PTS];
    for (int i = 0; i < np; i++) {
        V2 a = seg_out(pts, i > 0 ? i - 1 : 0), b = seg_out(pts, i < np - 1 ? i : np - 2);
        V2 m = v2_norm(v2_add(a, b));
        out[i] = m;
        mit[i] = v2_scale(m, 1.0f / maxf(v2_dot(m, b), 0.3f));
    }
    int nc = (npr > 2 && po[0] == po[npr - 1] && py[0] == py[npr - 1]) ? npr - 1 : npr;
    float co = 0, cy = 0;
    for (int k = 0; k < nc; k++) co += po[k], cy += py[k];
    co /= nc, cy /= nc;
    float len = 0;
    for (int i = 0; i + 1 < np; i++) {
        float seg = v2_len(v2_sub(pts[i + 1], pts[i]));
        float vacc = 0;
        for (int k = 0; k + 1 < npr; k++) {
            V2 e = v2(po[k + 1] - po[k], py[k + 1] - py[k]);
            V2 en = v2_norm(v2(e.z, -e.x));
            V2 mid = v2((po[k] + po[k + 1]) * 0.5f - co, (py[k] + py[k + 1]) * 0.5f - cy);
            if (v2_dot(en, mid) < 0) en = v2_scale(en, -1);
            V2 na = en, nb = en;
            if (smooth) {
                na = v2_norm(v2(po[k] - co, py[k] - cy));
                nb = v2_norm(v2(po[k + 1] - co, py[k + 1] - cy));
            }
            float el = v2_len(e);
            Vx q[4];
            for (int c = 0; c < 4; c++) {
                int pi = i + ((c == 1 || c == 2) ? 1 : 0), kk = k + (c >= 2 ? 1 : 0);
                V2 nn = c >= 2 ? nb : na;
                V2 p = v2_add(pts[pi], v2_scale(mit[pi], po[kk]));
                V3 n = v3(out[pi].x * nn.x, nn.z, out[pi].z * nn.x);
                q[c] = vx(v3(p.x, py[kk], p.z), v3_norm(n), col, (len + (pi > i ? seg : 0)) * us, (vacc + (c >= 2 ? el : 0)) * vs);
            }
            oquad(q[0], q[1], q[2], q[3]);
            vacc += el;
        }
        len += seg;
    }
}

// end cap of a convex profile at polyline point i, facing dir
static void extrude_cap(V2 at, V2 outv, V2 dir, const float* po, const float* py, int npr, GXColor col) {
    V3 n = v3(dir.x, 0, dir.z);
    float co = 0, cy = 0;
    for (int k = 0; k < npr; k++) co += po[k], cy += py[k];
    co /= npr, cy /= npr;
    V2 c2 = v2_add(at, v2_scale(outv, co));
    Vx c = vx(v3(c2.x, cy, c2.z), n, col, 0, 0);
    for (int k = 0; k < npr; k++) {
        int k2 = (k + 1) % npr;
        V2 a = v2_add(at, v2_scale(outv, po[k])), b = v2_add(at, v2_scale(outv, po[k2]));
        otri(c, vx(v3(a.x, py[k], a.z), n, col, po[k] * 4, py[k] * 4), vx(v3(b.x, py[k2], b.z), n, col, po[k2] * 4, py[k2] * 4));
    }
}

// ---------------------------------------------------------------- meshes

static Mesh *s_m_surface, *s_m_cavity, *s_m_frame, *s_m_lip, *s_m_rod, *s_m_brass, *s_m_trim, *s_m_inlay, *s_m_shade, *s_m_chute, *s_m_legs;
static Mesh *s_m_bumper, *s_m_mirror, *s_m_glint, *s_m_puck, *s_m_puck_inlay, *s_m_collar, *s_m_mallet[MAX_MALLETS], *s_m_deckshade, *s_m_stick;
static int s_nmal_mesh;
static GXColor s_mal_col[MAX_MALLETS];
static V3 s_cue[MAX_MALLETS][2];
static V2 s_shadow_dir;   // surface offset of a shadow per unit of height

#define XO (g_ph.t.xo)
#define ZO (g_ph.t.zo)
#define APRON 0.20f
#define LIP 0.045f
#define LEG_X (XO - 0.2f)
#define LEG_Z (ZO - 0.16f)

static const float LIP_O[] = {0.018f, 0.018f, 0.026f, 0.038f, LIP};
static const float LIP_Y[] = {0.0f, RAIL_H - 0.016f, RAIL_H - 0.004f, RAIL_H, RAIL_H};

static void build_surface(void) {
    int nx = 32, nz = 20;
    mb_begin(0);
    for (int j = 0; j < nz; j++)
        for (int i = 0; i < nx; i++) {
            Vx q[4];
            for (int c = 0; c < 4; c++) {
                int ii = i + ((c == 1 || c == 2) ? 1 : 0), jj = j + (c >= 2 ? 1 : 0);
                float x = lerpf(-HL, HL, (float)ii / nx), z = lerpf(-HW, HW, (float)jj / nz);
                V3 p = v3(x, 0, z), up = v3(0, 1, 0);
                V3 v = v3_norm(v3_sub(s_eye, p));
                // more of the reflection shows where the view grazes the lacquer
                float refl = 0.1f + 1.1f * (1 - v.y) * (1 - v.y);
                C3 l = shade(p, up, c3(1, 1, 1), MAT_MATTE);
                GXColor col = rgba((u8)clampf(l.r * 255, 0, 255), (u8)clampf(l.g * 255, 0, 255), (u8)clampf(l.b * 255, 0, 255),
                                   (u8)clampf((1 - refl) * 255, 0, 255));
                q[c] = vx(p, up, col, (x + HL) / (2 * HL), (z + HW) / (2 * HW));
            }
            oquad(q[0], q[1], q[2], q[3]);
        }
    s_m_surface = mb_end(0);
}

// soft fair-weather clouds on a plane overhead, seen along direction r
static float cloud(V3 r) {
    if (r.y < 0.03f) return 0;
    float k = 0.3f / r.y, cx = r.x * k + 3.1f, cz = r.z * k + 7.3f;
    float n = vnoise(cx, cz, 64, 64) * 0.6f + vnoise(cx * 2.3f, cz * 2.3f, 64, 64) * 0.28f + vnoise(cx * 5.1f, cz * 5.1f, 64, 64) * 0.12f;
    return smoothstep(0.5f, 0.76f, n) * smoothstep(0.03f, 0.2f, r.y);
}

// the reflected world under the lacquer: what the surface mirrors at point q below it
static C3 mirror_rgb(V3 q) {
    V3 d = v3_norm(v3_sub(q, s_eye));
    V3 r = v3(d.x, -d.y, d.z);
    C3 c = env(r);
    float cl = cloud(r);
    c = c3_lerp(c, c3_lerp(c3(0.98f, 0.98f, 0.99f), c3(0.82f, 0.86f, 0.92f), smoothstep(0.6f, 1.0f, cl)), cl * 0.9f);
    return c3_add(c, c3_s(SUN_C, powf(maxf(0, v3_dot(r, s_sun)), 60)));
}
static GXColor mirror_col(V3 q) {
    C3 c = mirror_rgb(q);
    return rgb((u8)clampf(c.r * 255, 0, 255), (u8)clampf(c.g * 255, 0, 255), (u8)clampf(c.b * 255, 0, 255));
}

static Texture s_tx_mirror;
static V3 s_glint;          // where the sun's reflection sits on the lacquer
static bool s_has_glint;
#define MIR_W 128
#define MIR_H 64

#define CAV_D (-0.19f)
static void build_cavity(u8* px) {
    const Table* T = &g_ph.t;
    float d = CAV_D;
    float x0 = -HL - (T->side_goal[0] < 0 ? 0.05f : 0), x1 = HL + (T->side_goal[1] < 0 ? 0.05f : 0);
    float z0 = -HW - (T->side_goal[2] < 0 ? 0.05f : 0), z1 = HW + (T->side_goal[3] < 0 ? 0.05f : 0);
    int nx = 16, nz = 10;
    // the floor carries a baked picture of the mirrored sky and clouds
    for (int y = 0; y < MIR_H; y++)
        for (int x = 0; x < MIR_W; x++) {
            V3 q = v3(lerpf(x0, x1, (x + 0.5f) / MIR_W), d, lerpf(z0, z1, (y + 0.5f) / MIR_H));
            GXColor c = mirror_col(q);
            u8* p = px + (y * MIR_W + x) * 4;
            p[0] = c.r, p[1] = c.g, p[2] = c.b, p[3] = 255;
        }
    tex_create(&s_tx_mirror, MIR_W, MIR_H, px, GX_TF_RGB565, false, true);
    mb_begin(0);
    V3 up = v3(0, 1, 0);
    oquad(vx(v3(x0, d, z0), up, WHITE, 0, 0), vx(v3(x1, d, z0), up, WHITE, 1, 0), vx(v3(x1, d, z1), up, WHITE, 1, 1), vx(v3(x0, d, z1), up, WHITE, 0, 1));
    s_m_mirror = mb_end(0);
    mb_begin(0);
    oquad(vx(v3(-1, 0, -1), up, WHITE, 0, 0), vx(v3(1, 0, -1), up, WHITE, 1, 0), vx(v3(1, 0, 1), up, WHITE, 1, 1), vx(v3(-1, 0, 1), up, WHITE, 0, 1));
    s_m_glint = mb_end(0);
    mb_begin(0);
    // walls face inward
    for (int s = 0; s < 4; s++) {
        int n = s < 2 ? nx : nz;
        for (int i = 0; i < n; i++) {
            float a0 = (float)i / n, a1 = (float)(i + 1) / n;
            V3 p0, p1, nn;
            if (s < 2) {
                float z = s == 0 ? z0 : z1;
                p0 = v3(lerpf(x0, x1, a0), 0, z);
                p1 = v3(lerpf(x0, x1, a1), 0, z);
                nn = v3(0, 0, s == 0 ? 1.0f : -1.0f);
            } else {
                float x = s == 2 ? x0 : x1;
                p0 = v3(x, 0, lerpf(z0, z1, a0));
                p1 = v3(x, 0, lerpf(z0, z1, a1));
                nn = v3(s == 2 ? 1.0f : -1.0f, 0, 0);
            }
            V3 b0 = v3(p0.x, d, p0.z), b1 = v3(p1.x, d, p1.z);
            oquad(vx(p0, nn, mirror_col(p0), 0, 0), vx(p1, nn, mirror_col(p1), 0, 0), vx(b1, nn, mirror_col(b1), 0, 0), vx(b0, nn, mirror_col(b0), 0, 0));
        }
    }
    s_m_cavity = mb_end(0);
}

static V2 sp(V2 t, V2 o, float a, float b) { return v2_add(v2_scale(t, a), v2_scale(o, b)); }

static void frame_strip(V2 i0, V2 i1, V2 o0, V2 o1, float us) {
    V3 up = v3(0, 1, 0);
    GXColor c = C_WALNUT;
    oquad(vx(v3(i0.x, RAIL_H, i0.z), up, c, i0.x * us, i0.z * us), vx(v3(i1.x, RAIL_H, i1.z), up, c, i1.x * us, i1.z * us),
          vx(v3(o1.x, RAIL_H, o1.z), up, c, o1.x * us, o1.z * us), vx(v3(o0.x, RAIL_H, o0.z), up, c, o0.x * us, o0.z * us));
}

// distance from c along d to the outer frame rectangle
static float to_rect(V2 c, V2 d) {
    float tx = fabsf(d.x) > 1e-5f ? ((d.x > 0 ? XO : -XO) - c.x) / d.x : 1e9f;
    float tz = fabsf(d.z) > 1e-5f ? ((d.z > 0 ? ZO : -ZO) - c.z) / d.z : 1e9f;
    return minf(tx, tz);
}

// the lip turns a corner in chords, so the frame has to follow the chords or light shows between them
static float lip_r(float a) {
    const float step = PI_F * 0.5f / CORNER_SEG;
    float mid = (clampi((int)(a / step), 0, CORNER_SEG - 1) + 0.5f) * step;
    return (CORNER_R + LIP) * cosf(step * 0.5f) / cosf(a - mid) - 0.0015f;
}

static void build_frame(void) {
    float us = 1.6f;
    mb_begin(0);
    // flat top between the rail lip and the outer rectangle
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sz = -1; sz <= 1; sz += 2) {
            V2 c = v2(sx * (HL - CORNER_R), sz * (HW - CORNER_R));
            float a0 = sx > 0 ? 0 : PI_F, a1 = sz > 0 ? PI_F * 0.5f : PI_F * 1.5f;
            if (sx < 0 && sz < 0) a0 = PI_F, a1 = PI_F * 1.5f;
            if (sx > 0 && sz < 0) a0 = PI_F * 1.5f, a1 = TAU_F;
            if (sx < 0 && sz > 0) a0 = PI_F * 0.5f, a1 = PI_F;
            // insert the angle that points at the rectangle corner so the strip never cuts it
            float ac = atan2f(sz * ZO - c.z, sx * XO - c.x);
            while (ac < a0) ac += TAU_F;
            float ang[16];
            int na = 0;
            for (int k = 0; k <= 12; k++) {
                float a = lerpf(a0, a1, k / 12.0f);
                if (na > 0 && ang[na - 1] < ac && a > ac) ang[na++] = ac;
                ang[na++] = a;
            }
            for (int k = 0; k + 1 < na; k++) {
                V2 d0 = v2(cosf(ang[k]), sinf(ang[k])), d1 = v2(cosf(ang[k + 1]), sinf(ang[k + 1]));
                V2 i0 = v2_add(c, v2_scale(d0, lip_r(ang[k] - a0))), i1 = v2_add(c, v2_scale(d1, lip_r(ang[k + 1] - a0)));
                V2 o0 = v2_add(c, v2_scale(d0, to_rect(c, d0))), o1 = v2_add(c, v2_scale(d1, to_rect(c, d1)));
                frame_strip(i0, i1, o0, o1, us);
            }
        }
    for (int side = 0; side < 4; side++) {
        V2 t, o;
        float H, L;
        table_side(side, &t, &o, &H, &L);
        float O = side < 2 ? XO : ZO, a = L - CORNER_R;
        if (g_ph.t.side_goal[side] < 0) {
            frame_strip(sp(t, o, -a, H + LIP), sp(t, o, a, H + LIP), sp(t, o, -a, O), sp(t, o, a, O), us);
            continue;
        }
        frame_strip(sp(t, o, -a, H + LIP), sp(t, o, -GOAL_HW, H + LIP), sp(t, o, -a, O), sp(t, o, -GOAL_HW, O), us);
        frame_strip(sp(t, o, GOAL_HW, H + LIP), sp(t, o, a, H + LIP), sp(t, o, GOAL_HW, O), sp(t, o, a, O), us);
        frame_strip(sp(t, o, -GOAL_HW, H + POCKET_D), sp(t, o, GOAL_HW, H + POCKET_D), sp(t, o, -GOAL_HW, O), sp(t, o, GOAL_HW, O), us);
    }
    // outer apron, rail height down to the skirt
    V3 lo = v3(-XO, -APRON, -ZO), hi = v3(XO, RAIL_H, ZO);
    V3 nrm[4] = {{0, 0, -1}, {1, 0, 0}, {0, 0, 1}, {-1, 0, 0}};
    V3 cs[5] = {{-XO, 0, -ZO}, {XO, 0, -ZO}, {XO, 0, ZO}, {-XO, 0, ZO}, {-XO, 0, -ZO}};
    for (int s = 0; s < 4; s++) {
        V3 a = cs[s], b = cs[s + 1];
        float ua = (s & 1) ? a.z : a.x, ub = (s & 1) ? b.z : b.x;
        oquad(vx(v3(a.x, lo.y, a.z), nrm[s], C_WALNUT, ua * us, lo.y * us), vx(v3(b.x, lo.y, b.z), nrm[s], C_WALNUT, ub * us, lo.y * us),
              vx(v3(b.x, hi.y, b.z), nrm[s], C_WALNUT, ub * us, hi.y * us), vx(v3(a.x, hi.y, a.z), nrm[s], C_WALNUT, ua * us, hi.y * us));
    }
    s_m_frame = mb_end(0);

    // the rounded lip that rises from the brass rod
    mb_begin(0);
    const Table* t = &g_ph.t;
    int np = ARRAY_LEN(LIP_O);
    for (int r = 0; r < t->nrail; r++) {
        extrude(t->rail[r], t->rail_n[r], LIP_O, LIP_Y, np, false, C_WALNUT, 2.2f, 6.0f);
        int n = t->rail_n[r];
        float co[8], cy[8];
        for (int k = 0; k < np; k++) co[k] = LIP_O[k], cy[k] = LIP_Y[k];
        co[np] = LIP, cy[np] = 0;
        extrude_cap(t->rail[r][0], seg_out(t->rail[r], 0), v2_norm(v2_sub(t->rail[r][0], t->rail[r][1])), co, cy, np + 1, C_WALNUT);
        extrude_cap(t->rail[r][n - 1], seg_out(t->rail[r], n - 2), v2_norm(v2_sub(t->rail[r][n - 1], t->rail[r][n - 2])), co, cy, np + 1, C_WALNUT);
    }
    s_m_lip = mb_end(0);

    // brass bumper rod
    mb_begin(0);
    float ro[11], ry[11];
    for (int k = 0; k <= 10; k++) {
        float a = PI_F * 0.5f + k * TAU_F / 10;
        ro[k] = ROD_R + cosf(a) * ROD_R;
        ry[k] = ROD_R + 0.004f + sinf(a) * ROD_R;
    }
    for (int r = 0; r < t->nrail; r++) extrude(t->rail[r], t->rail_n[r], ro, ry, 11, true, C_BRASS, 1, 1);
    s_m_rod = mb_end(0);
}

// a brass bead round the apron at height y, w to each side; its normal leans up as a round one's would
static void band(float y, float w) {
    float x = XO + 0.002f, z = ZO + 0.002f, y0 = y - w * LINE_PAD, y1 = y + w * LINE_PAD;
    V3 cs[5] = {{-x, 0, -z}, {x, 0, -z}, {x, 0, z}, {-x, 0, z}, {-x, 0, -z}};
    V3 nrm[4] = {{0, 1, -1}, {1, 1, 0}, {0, 1, 1}, {-1, 1, 0}};
    for (int s = 0; s < 4; s++) {
        V3 a = cs[s], b = cs[s + 1], n = nrm[s];
        oquad(vx(v3(a.x, y0, a.z), n, C_BRASS, 0, 0), vx(v3(b.x, y0, b.z), n, C_BRASS, 0, 0), vx(v3(b.x, y1, b.z), n, C_BRASS, 0, LINE_V),
              vx(v3(a.x, y1, a.z), n, C_BRASS, 0, LINE_V));
    }
}

static void build_brass(void) {
    mb_begin(0);
    const Table* t = &g_ph.t;
    // goal posts with domed caps
    static const float pr[] = {0.0f, 0.026f, 0.026f, 0.022f, 0.012f, 0.0f};
    static const float py[] = {0.0f, 0.0f, RAIL_H + 0.004f, RAIL_H + 0.014f, RAIL_H + 0.02f, RAIL_H + 0.021f};
    GXColor bc[5] = {C_BRASS, C_BRASS, C_BRASS, C_BRASS, C_BRASS};
    for (int i = 0; i < t->npost; i++) art_lathe(v3(t->post[i].x, 0, t->post[i].z), pr, py, bc, 6, 14);
    s_m_brass = mb_end(0);

    // the lines let into the wood: round the top, round the apron and round each goal slot
    mb_begin(0);
    float x = XO - 0.03f, z = ZO - 0.03f, y = RAIL_H + 0.0012f, wx = 0.006f, wz = 0.008f;
    for (int s = -1; s <= 1; s += 2) {
        line_flat(v2(-x - wx, s * z), v2(x + wx, s * z), wz, y);
        line_flat(v2(s * x, -z), v2(s * x, z), wx, y);
    }
    band(-0.0375f, 0.0075f);
    band(-APRON + 0.007f, 0.007f);
    for (int g = 0; g < t->ngoal; g++) {
        V2 tt, o;
        float H, L, w = 0.006f, a = GOAL_HW + w;
        table_side(t->goal[g].side, &tt, &o, &H, &L);
        float b = H + POCKET_D + w;
        for (int s = -1; s <= 1; s += 2) line_flat(sp(tt, o, s * a, H + 0.03f), sp(tt, o, s * a, b), w, y);
        line_flat(sp(tt, o, -a - w, b), sp(tt, o, a + w, b), w, y);
    }
    s_m_trim = mb_end(0);
}

static void dashed(V2 a, V2 b, float w, float y) {
    float len = v2_len(v2_sub(b, a)), dash = 0.05f, gap = 0.04f;
    for (float s = 0; s < len; s += dash + gap) line_flat(v2_lerp(a, b, s / len), v2_lerp(a, b, minf(s + dash, len) / len), w, y);
}

static void build_inlay(void) {
    mb_begin(0);
    const Table* T = &g_ph.t;
    float y = 0.0012f, w = 0.0045f, rr = 0.2645f;
    arc_line(v2(0, 0), rr, w, 0, TAU_F, y, 96);
    ring_flat(v3(0, 0, 0), 0.0f, 0.022f, y, 24, C_BRASS);
    if (g_mode != MODE_FFA) {
        line_flat(v2(0, -HW), v2(0, -rr), w, y);
        line_flat(v2(0, rr), v2(0, HW), w, y);
    }
    // partners' zones and free-for-all quarters are marked so everyone can read their ground
    if (g_mode == MODE_TEAMS)
        for (int s = -1; s <= 1; s += 2) dashed(v2(s * HL * TEAM_SPLIT, -HW), v2(s * HL * TEAM_SPLIT, HW), w * 0.7f, y);
    if (g_mode == MODE_FFA)
        for (int sx = -1; sx <= 1; sx += 2)
            for (int sz = -1; sz <= 1; sz += 2) {
                V2 d = v2_norm(v2((float)sx, (float)sz));
                dashed(v2_scale(d, rr + 0.04f), v2(sx * (HL - CORNER_R * 0.6f), sz * (HW - CORNER_R * 0.6f)), w * 0.7f, y);
            }
    for (int g = 0; g < T->ngoal; g++) {
        const Goal* G = &T->goal[g];
        float ain = atan2f(-G->out.z, -G->out.x);
        arc_line(G->c, 0.4f + w, w, ain - PI_F * 0.5f, ain + PI_F * 0.5f, y, 56);
        V2 dot = v2_scale(G->c, 0.5f);
        ring_flat(v3(dot.x, 0, dot.z), 0.0f, 0.015f, y, 18, C_BRASS);
    }
    s_m_inlay = mb_end(0);
}

// inward step at polyline point i that lands on the bisector between its two segments
static V2 shade_mitre(const V2* p, int n, int i, V2 in) {
    V2 m = v2_norm(v2_add(seg_out(p, i > 0 ? i - 1 : 0), seg_out(p, i < n - 1 ? i : n - 2)));
    return v2_scale(m, -1.0f / maxf(-v2_dot(m, in), 0.3f));
}

static void strip_flat(V2 a, V2 b, V2 ma, V2 mb, float r0, float r1, float y, GXColor c0, GXColor c1) {
    V3 up = v3(0, 1, 0);
    V2 q[4] = {v2_add(a, v2_scale(ma, r0)), v2_add(b, v2_scale(mb, r0)), v2_add(b, v2_scale(mb, r1)), v2_add(a, v2_scale(ma, r1))};
    oquad(vx(v2_to3(q[0], y), up, c0, 0, 0), vx(v2_to3(q[1], y), up, c0, 0, 0), vx(v2_to3(q[2], y), up, c1, 0, 0), vx(v2_to3(q[3], y), up, c1, 0, 0));
}

// contact darkening along every rail and the sun's shadow of the rails on the lacquer
static void build_shade(void) {
    mb_begin(0);
    const Table* t = &g_ph.t;
    GXColor dk = rgba(22, 14, 18, 0);
    V3 up = v3(0, 1, 0);
    float y = 0.0008f;
    for (int r = 0; r < t->nrail; r++) {
        const V2* p = t->rail[r];
        int n = t->rail_n[r];
        for (int i = 0; i + 1 < n; i++) {
            V2 in = v2_scale(seg_out(p, i), -1);
            V2 ma = shade_mitre(p, n, i, in), mb = shade_mitre(p, n, i + 1, in);
            strip_flat(p[i], p[i + 1], ma, mb, 0, 0.035f, y, with_alpha(dk, 0.5f), dk);
            // cast shadow: the rail top's edge thrown along the sun
            float reach = v2_dot(v2_scale(s_shadow_dir, RAIL_H), in) - 0.03f;
            if (reach < 0.005f) continue;
            strip_flat(p[i], p[i + 1], ma, mb, 0, reach, y, with_alpha(dk, 0.32f), with_alpha(dk, 0.26f));
            strip_flat(p[i], p[i + 1], ma, mb, reach, reach + 0.025f, y, with_alpha(dk, 0.26f), dk);
        }
    }
    s_m_shade = mb_end(0);

    // the table's shadow on the deck: a soft rounded rectangle thrown along the sun
    mb_begin(0);
    V2 off = v2_scale(s_shadow_dir, TABLE_H * 0.85f);
    float yd = -TABLE_H + 0.012f, hx = XO * 0.98f, hz = ZO * 0.96f, soft = 0.35f;
    GXColor core = rgba(16, 14, 26, 120), clear = rgba(16, 14, 26, 0);
    V2 in4[4] = {{-hx, -hz}, {hx, -hz}, {hx, hz}, {-hx, hz}};
    V2 ou4[4] = {{-hx - soft, -hz - soft}, {hx + soft, -hz - soft}, {hx + soft, hz + soft}, {-hx - soft, hz + soft}};
    for (int k = 0; k < 4; k++) in4[k] = v2_add(in4[k], off), ou4[k] = v2_add(ou4[k], off);
    oquad(vx(v3(in4[0].x, yd, in4[0].z), up, core, 0, 0), vx(v3(in4[1].x, yd, in4[1].z), up, core, 0, 0),
          vx(v3(in4[2].x, yd, in4[2].z), up, core, 0, 0), vx(v3(in4[3].x, yd, in4[3].z), up, core, 0, 0));
    for (int k = 0; k < 4; k++) {
        int k2 = (k + 1) % 4;
        oquad(vx(v3(in4[k].x, yd, in4[k].z), up, core, 0, 0), vx(v3(in4[k2].x, yd, in4[k2].z), up, core, 0, 0),
              vx(v3(ou4[k2].x, yd, ou4[k2].z), up, clear, 0, 0), vx(v3(ou4[k].x, yd, ou4[k].z), up, clear, 0, 0));
    }
    s_m_deckshade = mb_end(0);
}

// the slot a scored puck drops through: dark walls darkening with depth
static void build_chute(void) {
    mb_begin(0);
    float d = -0.19f;
    const Table* T = &g_ph.t;
    GXColor top = rgb(70, 50, 38), bot = rgb(14, 10, 10), front = rgb(40, 30, 24);
    for (int g = 0; g < T->ngoal; g++) {
        V2 t, o;
        float H, L;
        table_side(T->goal[g].side, &t, &o, &H, &L);
        float b0 = H, b1 = H + POCKET_D, a = GOAL_HW;
        GXColor mid = color_lerp(top, bot, RAIL_H / (RAIL_H - d));
        for (int k = -1; k <= 1; k += 2) {
            // above the surface the rail's end cap already closes the first stretch
            V2 p0 = sp(t, o, k * a, b0), p1 = sp(t, o, k * a, b1), pl = sp(t, o, k * a, b0 + LIP);
            V3 n = v3(-k * t.x, 0, -k * t.z);
            oquad(vx(v3(pl.x, RAIL_H, pl.z), n, top, 0, 0), vx(v3(p1.x, RAIL_H, p1.z), n, top, 0, 0), vx(v3(p1.x, 0, p1.z), n, mid, 0, 0),
                  vx(v3(pl.x, 0, pl.z), n, mid, 0, 0));
            oquad(vx(v3(p0.x, 0, p0.z), n, mid, 0, 0), vx(v3(p1.x, 0, p1.z), n, mid, 0, 0), vx(v3(p1.x, d, p1.z), n, bot, 0, 0),
                  vx(v3(p0.x, d, p0.z), n, bot, 0, 0));
        }
        V2 q0 = sp(t, o, -a, b1), q1 = sp(t, o, a, b1), f0 = sp(t, o, -a, b0), f1 = sp(t, o, a, b0);
        V3 nb = v3(-o.x, 0, -o.z), nf = v3(o.x, 0, o.z), up = v3(0, 1, 0);
        oquad(vx(v3(q0.x, RAIL_H, q0.z), nb, top, 0, 0), vx(v3(q1.x, RAIL_H, q1.z), nb, top, 0, 0), vx(v3(q1.x, d, q1.z), nb, bot, 0, 0),
              vx(v3(q0.x, d, q0.z), nb, bot, 0, 0));
        oquad(vx(v3(f0.x, 0, f0.z), nf, front, 0, 0), vx(v3(f1.x, 0, f1.z), nf, front, 0, 0), vx(v3(f1.x, d, f1.z), nf, bot, 0, 0),
              vx(v3(f0.x, d, f0.z), nf, bot, 0, 0));
        oquad(vx(v3(f0.x, d, f0.z), up, bot, 0, 0), vx(v3(q0.x, d, q0.z), up, bot, 0, 0), vx(v3(q1.x, d, q1.z), up, bot, 0, 0),
              vx(v3(f1.x, d, f1.z), up, bot, 0, 0));
    }
    // the stretchers between the legs never see the sun, so they go with the unlit parts
    for (int sx = -1; sx <= 1; sx += 2) box_uv(v3(sx * LEG_X - 0.022f, -TABLE_H + 0.1f, -LEG_Z), v3(sx * LEG_X + 0.022f, -TABLE_H + 0.14f, LEG_Z), C_CHUTE, 1, true);
    box_uv(v3(-LEG_X, -TABLE_H + 0.1f, -0.022f), v3(LEG_X, -TABLE_H + 0.14f, 0.022f), C_CHUTE, 1, true);
    s_m_chute = mb_end(0);
}

static void build_legs(void) {
    mb_begin(0);
    static const float lr[] = {0.0f, 0.05f, 0.05f, 0.04f, 0.032f, 0.026f, 0.03f, 0.042f, 0.034f, 0.05f, 0.05f, 0.0f};
    static const float ly[] = {0.0f, 0.0f, 0.03f, 0.06f, 0.12f, 0.2f, 0.25f, 0.28f, 0.31f, 0.33f, 0.31f + 0.0f, 0.31f};
    GXColor wc[11];
    for (int k = 0; k < 11; k++) wc[k] = rgb(92, 62, 44);
    wc[0] = wc[1] = C_BRASS;
    float lx = LEG_X, lz = LEG_Z, h = TABLE_H - APRON;
    float yy[12];
    for (int k = 0; k < 12; k++) yy[k] = ly[k] * h / 0.33f;
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sz = -1; sz <= 1; sz += 2) art_lathe(v3(sx * lx, -TABLE_H, sz * lz), lr, yy, wc, 10, 12);
    s_m_legs = mb_end(0);
}

static float s_mk = 1;   // mallet scale against the 0.1-radius design

static void build_bodies(const GXColor* cols, int nmal) {
    // ivory face inside a dark ebony rim so the puck reads on light and dark ground alike
    float pk = PUCK_R / 0.065f;
    const float pr[] = {0.0f, PUCK_R - 0.005f, PUCK_R, PUCK_R, PUCK_R - 0.004f, PUCK_R - 0.011f, PUCK_R - 0.011f, 0.0f};
    const float py[] = {0.0f, 0.0f, 0.005f, PUCK_H - 0.005f, PUCK_H, PUCK_H, PUCK_H + 0.0005f, PUCK_H + 0.0005f};
    GXColor pc[7] = {C_EBONY, C_EBONY, C_EBONY, C_EBONY, C_EBONY, C_EBONY, C_IVORY};
    mb_begin(0);
    art_lathe(v3(0, 0, 0), pr, py, pc, 8, 22);
    s_m_puck = mb_end(0);
    art_bake(s_m_puck, MAT_LACQ, NULL);
    mb_begin(0);
    float yi = PUCK_H + 0.0013f;
    ring_flat(v3(0, 0, 0), 0.036f * pk, 0.043f * pk, yi, 32, C_BRASS);
    ring_flat(v3(0.05f * pk, 0, 0), 0.0f, 0.0065f * pk, yi, 12, C_MAHOG);
    ring_flat(v3(-0.05f * pk, 0, 0), 0.0f, 0.0065f * pk, yi, 12, C_MAHOG);
    s_m_puck_inlay = mb_end(0);
    art_bake(s_m_puck_inlay, MAT_BRASS, NULL);

    // turned mallets: walnut skirt, a lacquered dome in the player's colour, brass collar
    static const float mr0[] = {0.0f, 0.094f, 0.1f, 0.1f, 0.092f, 0.086f, 0.072f, 0.052f, 0.033f, 0.024f, 0.022f, 0.034f, 0.041f, 0.037f, 0.024f, 0.0f};
    static const float my0[] = {0.0f, 0.0f, 0.006f, 0.024f, 0.032f, 0.038f, 0.05f, 0.061f, 0.068f, 0.075f, 0.09f, 0.1f, 0.112f, 0.124f, 0.132f, 0.135f};
    float mr[16], my[16];
    s_mk = MALLET_R / 0.1f;
    for (int k = 0; k < 16; k++) mr[k] = mr0[k] * s_mk, my[k] = my0[k] * s_mk * 0.92f;
    s_nmal_mesh = nmal;
    for (int i = 0; i < nmal; i++) {
        GXColor c = s_mal_col[i] = cols[i], wal = rgb(78, 52, 38);
        GXColor mc[15] = {wal, wal, wal, wal, c, c, c, c, c, c, c, c, c, c, c};
        mb_begin(0);
        art_lathe(v3(0, 0, 0), mr, my, mc, 16, 18);
        s_m_mallet[i] = mb_end(0);
        art_bake(s_m_mallet[i], MAT_LACQ, NULL);
    }
    {
        static const float br[] = {0.0f, 1.0f, 1.0f, 0.86f, 0.86f, 0.6f, 0.0f};
        static const float by[] = {0.0f, 0.0f, 0.03f, 0.035f, 0.07f, 0.085f, 0.09f};
        GXColor rub = rgb(38, 30, 28), bc[6] = {rub, rub, C_BRASS, C_BRASS, C_BRASS, C_BRASS};
        mb_begin(0);
        art_lathe(v3(0, 0, 0), br, by, bc, 7, 18);
        s_m_bumper = mb_end(0);
        art_bake(s_m_bumper, MAT_BRASS, NULL);
    }
    mb_begin(0);
    mb_cylinder(NULL, 10, true, WHITE);
    s_m_stick = mb_end(0);
    mb_begin(0);
    mb_torus(NULL, 0.026f * s_mk, 0.0075f * s_mk, 14, 5, C_BRASS);
    s_m_collar = mb_end(0);
    Mtx at;
    mtx_trs(at, v3(0, 0.08f * s_mk * 0.92f, 0), 0, v3(1, 1, 1));
    art_bake(s_m_collar, MAT_BRASS, at);
}

// ---------------------------------------------------------------- light streaks: sparks and trails

#define N_SPARK 56
typedef struct { V3 p, v; GXColor c; float age, life; } Spark;
static Spark s_spark[N_SPARK];
static int s_spark_at;
static Rng s_spark_rng;

void art_init(const GXColor* cols, int nmal) {
    memset(s_spark, 0, sizeof s_spark);
    s_spark_at = 0;
    s_spark_rng.s = 0x5a17u;
    s_sun = v3_scale(w2l_dir(v3_norm(v3(0.30f, -0.80f, -0.52f))), -1);
    s_eye = cam_eye();
    // where a shadow lands per unit of height above the surface
    s_shadow_dir = v2(-s_sun.x / s_sun.y, -s_sun.z / s_sun.y);
    // the mirrored eye looks straight at the sun through the glint point
    float tg = s_eye.y / maxf(s_sun.y, 0.05f);
    s_glint = v3(s_eye.x + s_sun.x * tg, 0.0015f, s_eye.z + s_sun.z * tg);
    s_has_glint = fabsf(s_glint.x) < HL + 0.2f && fabsf(s_glint.z) < HW + 0.2f;
    test_log("puck art: glint at %.2f %.2f (%s)", s_glint.x, s_glint.z, s_has_glint ? "on the table" : "off the table");

    u8* px = pi_alloc(DECK_TX * DECK_TX * 4, 32, "puck tex scratch");
    make_deck_tex(px);
    tex_create_mip(&s_tx_deck, DECK_TX, DECK_TX, px, GX_TF_RGBA8, true, 6);
    make_walnut_tex(px, 128);
    tex_create_mip(&s_tx_walnut, 128, 128, px, GX_TF_RGB565, true, 5);
    make_detail_tex(px, 64);
    tex_create_mip(&s_tx_detail, 64, 64, px, GX_TF_I8, true, 4);
    make_line_tex(px);
    tex_create_mip(&s_tx_line, LINE_TX, LINE_TX, px, GX_TF_IA8, true, 5);
    GX_InitTexObjLOD(&s_tx_line.obj, GX_LIN_MIP_LIN, GX_LINEAR, 0, 4, -0.6f, GX_FALSE, GX_TRUE, GX_ANISO_1);
    build_cavity(px);
    pi_free(px);

    build_surface();
    build_frame();
    art_bake(s_m_frame, MAT_WOOD, NULL);
    art_bake(s_m_lip, MAT_WOOD, NULL);
    art_bake(s_m_rod, MAT_BRASS, NULL);
    build_brass();
    art_bake(s_m_brass, MAT_BRASS, NULL);
    art_bake(s_m_trim, MAT_BRASS, NULL);
    build_inlay();
    art_bake(s_m_inlay, MAT_BRASS, NULL);
    build_shade();
    build_chute();
    build_legs();
    art_bake(s_m_legs, MAT_LACQ, NULL);
    build_bodies(cols, nmal);
}

void art_free(void) {
    Mesh** all[] = {&s_m_surface, &s_m_cavity, &s_m_mirror, &s_m_glint, &s_m_bumper, &s_m_frame, &s_m_lip, &s_m_rod, &s_m_brass, &s_m_trim, &s_m_inlay, &s_m_shade, &s_m_chute,
                    &s_m_legs, &s_m_puck, &s_m_puck_inlay, &s_m_collar, &s_m_deckshade, &s_m_stick};
    for (int i = 0; i < ARRAY_LEN(all); i++) {
        mesh_free(*all[i]);
        *all[i] = NULL;
    }
    for (int i = 0; i < s_nmal_mesh; i++) {
        mesh_free(s_m_mallet[i]);
        s_m_mallet[i] = NULL;
    }
    s_nmal_mesh = 0;
    tex_free(&s_tx_deck);
    tex_free(&s_tx_walnut);
    tex_free(&s_tx_detail);
    tex_free(&s_tx_line);
    tex_free(&s_tx_mirror);
}

// ---------------------------------------------------------------- drawing

static bool s_mirror;

static void local_mtx(Mtx out, V3 pos, float yaw, V3 scl) {
    Mtx l, m;
    mtx_trs(l, pos, yaw, scl);
    if (s_mirror) {
        Mtx mir;
        mtx_identity(mir);
        mir[1][1] = -1;
        mtx_mul(m, mir, l);
        mtx_mul(out, g_tbl, m);
    } else {
        mtx_mul(out, g_tbl, l);
    }
}

void tbl_draw(const Mesh* m, V3 pos, float yaw, V3 scl, GXColor tint) {
    Mtx w;
    local_mtx(w, pos, yaw, scl);
    gfx_draw_unlit(m, w, tint);
}

static void tbl_tex(const Mesh* m, const Texture* t, float detail) {
    Mtx w;
    local_mtx(w, v3(0, 0, 0), 0, v3(1, 1, 1));
    gfx_draw_tex2(m, w, t, &s_tx_detail, detail, WHITE, false);
}

static void tbl_line(const Mesh* m) {
    Mtx w;
    local_mtx(w, v3(0, 0, 0), 0, v3(1, 1, 1));
    gfx_draw_tex(m, w, &s_tx_line, WHITE, false);
}

int g_shadow_body[MAX_PUCKS + MAX_MALLETS];

static void draw_puck(int i) {
    Puck* P = &g_ph.puck[i];
    V3 at = v3(P->p.x, P->y, P->p.z);
    gfx_gloss(s_mirror ? 0 : 0.5f);
    tbl_draw(s_m_puck, at, P->ang, v3(1, 1, 1), WHITE);
    gfx_gloss(0.85f);
    if (!s_mirror) tbl_draw(s_m_puck_inlay, at, P->ang, v3(1, 1, 1), WHITE);
    gfx_gloss(0);
}

static void draw_mallet(int i) {
    Mallet* m = &g_ph.mal[i];
    float k = m->r / MALLET_R;
    V3 at = v3(m->p.x, m->heavy ? -0.004f : 0.0f, m->p.z);
    gfx_gloss(s_mirror ? 0 : 0.6f);
    tbl_draw(s_m_mallet[i], at, 0, v3(k, k, k), WHITE);
    if (!s_mirror) {
        gfx_gloss(0.9f);
        tbl_draw(s_m_collar, v3(at.x, at.y + 0.08f * s_mk * 0.92f * k, at.z), 0, v3(k, k, k), WHITE);
    }
    gfx_gloss(0);
}

void art_cue(int i, V3 knob, V3 butt) { s_cue[i][0] = knob, s_cue[i][1] = butt; }

// how far something above the surface at a runs along d before it leaves the lacquer
static float over_table(V3 a, V3 d) {
    float tx = fabsf(d.x) > 1e-4f ? (HL - (d.x > 0 ? a.x : -a.x)) / fabsf(d.x) : 9;
    float tz = fabsf(d.z) > 1e-4f ? (HW - (d.z > 0 ? a.z : -a.z)) / fabsf(d.z) : 9;
    return minf(tx, tz);
}

static void stick(V3 a, V3 b, float r, GXColor col) {
    V3 y = v3_sub(b, a), x = v3_norm(v3_cross(y, v3(0, 1, 0))), z = v3_norm(v3_cross(x, y));
    Mtx l = {{x.x * r, y.x, z.x * r, a.x}, {x.y * r, y.y, z.y * r, a.y}, {x.z * r, y.z, z.z * r, a.z}}, mir, w;
    if (s_mirror) {
        guMtxScale(mir, 1, -1, 1);
        mtx_mul(l, mir, l);
    }
    mtx_mul(w, g_tbl, l);
    gfx_draw_soft(s_m_stick, w, col);
}

// maple shaft, brass ferrule at the mallet, a wrap in the player's colour under the hands
static void draw_cue(int i) {
    V3 a = s_cue[i][0], d = v3_sub(s_cue[i][1], a);
    float len = v3_len(d);
    if (len < 0.3f) return;
    d = v3_scale(d, 1 / len);
    // the lacquer mirrors only what hangs over it
    if (s_mirror) len = minf(len, over_table(a, d));
    float wrap = maxf(len - 0.42f, 0.1f);
    gfx_gloss(s_mirror ? 0 : 0.4f);
    stick(a, v3_add(a, v3_scale(d, 0.085f)), 0.017f, C_BRASS);
    stick(v3_add(a, v3_scale(d, 0.08f)), v3_add(a, v3_scale(d, s_mirror ? len : wrap)), 0.012f, rgb(206, 160, 108));
    if (!s_mirror) stick(v3_add(a, v3_scale(d, wrap)), v3_add(a, v3_scale(d, len)), 0.0145f, s_mal_col[i]);
    gfx_gloss(0);
}

static void draw_bodies(void) {
    for (int i = 0; i < MAX_PUCKS; i++) {
        Puck* P = &g_ph.puck[i];
        if (!P->live && !P->sinking) continue;
        if (s_mirror && P->sinking) continue;
        draw_puck(i);
    }
    for (int i = 0; i < g_ph.nmal && i < s_nmal_mesh; i++) draw_mallet(i), draw_cue(i);
    gfx_gloss(s_mirror ? 0 : 0.85f);
    for (int i = 0; i < g_ph.t.nbump; i++) {
        float r = g_ph.t.bump[i].r;
        tbl_draw(s_m_bumper, v3(g_ph.t.bump[i].c.x, 0, g_ph.t.bump[i].c.z), 0, v3(r, 1, r), WHITE);
    }
    gfx_gloss(0);
}

// shadow-pass entry: each caster in its own slot, drawn exactly as in the scene
void art_draw_bodies(void) {
    for (int i = 0; i < MAX_PUCKS + MAX_MALLETS; i++) g_shadow_body[i] = -1;
    for (int i = 0; i < MAX_PUCKS; i++) {
        Puck* P = &g_ph.puck[i];
        if (!P->live) continue;
        int s = gfx_shadow_begin(tbl_w(v3(P->p.x, PUCK_H * 0.5f, P->p.z)), PUCK_R * 1.2f);
        if (s < 0) continue;
        draw_puck(i);
        gfx_shadow_end();
        g_shadow_body[i] = s;
    }
    for (int i = 0; i < g_ph.nmal && i < s_nmal_mesh; i++) {
        Mallet* m = &g_ph.mal[i];
        int s = gfx_shadow_begin(tbl_w(v3(m->p.x, 0.075f * s_mk, m->p.z)), 0.135f * s_mk * m->r / MALLET_R);
        if (s < 0) continue;
        draw_mallet(i);
        gfx_shadow_end();
        g_shadow_body[MAX_PUCKS + i] = s;
    }
}

void art_draw_table_body(void) {
    gfx_blend(BLEND_OFF);
    gfx_depth(true, true);
    gfx_cull(GX_CULL_BACK);
    tbl_tex(s_m_frame, &s_tx_walnut, 6);
    tbl_tex(s_m_lip, &s_tx_walnut, 6);
    // the rod's highlight sits on its rim, under a pixel wide: any stronger and it crawls
    gfx_gloss(0.25f);
    tbl_draw(s_m_rod, v3(0, 0, 0), 0, v3(1, 1, 1), WHITE);
    gfx_gloss(0.9f);
    tbl_draw(s_m_brass, v3(0, 0, 0), 0, v3(1, 1, 1), WHITE);
    gfx_gloss(0);
    tbl_draw(s_m_chute, v3(0, 0, 0), 0, v3(1, 1, 1), WHITE);
    tbl_draw(s_m_cavity, v3(0, 0, 0), 0, v3(1, 1, 1), WHITE);
}

void art_draw_table(void) {
    gfx_cull(GX_CULL_BACK);
    // deck shadow first so the legs stand in it
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    tbl_draw(s_m_deckshade, v3(0, 0, 0), 0, v3(1, 1, 1), WHITE);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
    gfx_gloss(0.45f);
    tbl_draw(s_m_legs, v3(0, 0, 0), 0, v3(1, 1, 1), WHITE);
    gfx_gloss(0);

    // the mirror world under the lacquer: sky, rails and every body, flipped through the surface
    {
        Mtx w;
        local_mtx(w, v3(0, 0, 0), 0, v3(1, 1, 1));
        gfx_draw_tex(s_m_mirror, w, &s_tx_mirror, WHITE, false);
    }
    s_mirror = true;
    gfx_cull(GX_CULL_FRONT);
    tbl_draw(s_m_rod, v3(0, 0, 0), 0, v3(1, 1, 1), WHITE);
    tbl_tex(s_m_lip, &s_tx_walnut, 6);
    draw_bodies();
    gfx_cull(GX_CULL_BACK);
    s_mirror = false;

    gfx_blend(BLEND_ALPHA);
    // no engine gloss here: on a flat plane it lifts every pixel alike; the glint below is placed
    tbl_tex(s_m_surface, &s_tx_deck, 9);
    gfx_depth(true, false);
    tbl_line(s_m_inlay);
    gfx_gloss(0.9f);
    tbl_line(s_m_trim);
    gfx_gloss(0);
    tbl_draw(s_m_shade, v3(0, 0, 0), 0, v3(1, 1, 1), WHITE);
    for (int i = 0; i < s_nmal_mesh; i++) {
        // a cue's shadow: a soft line on the lacquer from the mallet to the rail
        V3 a = s_cue[i][0], d = v3_sub(s_cue[i][1], a);
        d.y = 0;
        d = v3_norm(d);
        V2 o = v2_scale(s_shadow_dir, a.y);
        float half = over_table(a, d) * 0.5f;
        Mtx w;
        local_mtx(w, v3(a.x + o.x + d.x * half, 0.001f, a.z + o.z + d.z * half), atan2f(d.x, d.z), v3(0.022f, 1, half));
        gfx_draw_tex(s_m_glint, w, &g_tex_dot, rgba(20, 12, 16, 120), false);
    }
    if (s_has_glint) {
        // the sun in the lacquer: a broad warm sheen round a hot core, stretched toward the eye
        gfx_blend(BLEND_ADD);
        Mtx w;
        local_mtx(w, s_glint, 0, v3(0.3f, 1, 0.42f));
        gfx_draw_tex(s_m_glint, w, &g_tex_dot, rgba(255, 232, 196, 40), false);
        local_mtx(w, s_glint, 0, v3(0.1f, 1, 0.16f));
        gfx_draw_tex(s_m_glint, w, &g_tex_dot, rgba(255, 246, 226, 110), false);
        local_mtx(w, s_glint, 0, v3(0.035f, 1, 0.06f));
        gfx_draw_tex(s_m_glint, w, &g_tex_dot, rgba(255, 255, 250, 200), false);
    }
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
    float sy = tbl_w(v3(0, 0, 0)).y + 0.001f;
    for (int i = 0; i < MAX_PUCKS + MAX_MALLETS; i++)
        if (g_shadow_body[i] >= 0) gfx_shadow_cast(g_shadow_body[i], sy, 0.5f);
    draw_bodies();
}

void art_sparks(V2 at, int n, float speed, GXColor c) {
    for (int k = 0; k < n; k++) {
        Spark* q = &s_spark[s_spark_at++ % N_SPARK];
        float a = rng_range(&s_spark_rng, 0, TAU_F), up = rng_range(&s_spark_rng, 0.25f, 0.9f), sp = speed * rng_range(&s_spark_rng, 0.5f, 1.2f);
        *q = (Spark){v3(at.x, 0.03f, at.z), v3(cosf(a) * sp, up * sp * 0.8f, sinf(a) * sp), c, 0, rng_range(&s_spark_rng, 0.18f, 0.4f)};
    }
}

void art_sparks_step(void) {
    for (int k = 0; k < N_SPARK; k++) {
        Spark* q = &s_spark[k];
        if (q->age >= q->life) continue;
        q->age += DT;
        q->v = v3_scale(q->v, expf(-2.5f * DT));
        q->v.y -= 7.0f * DT;
        q->p = v3_add(q->p, v3_scale(q->v, DT));
        if (q->p.y < 0.005f && fabsf(q->p.x) < XO && fabsf(q->p.z) < ZO) q->p.y = 0.005f, q->v.y = fabsf(q->v.y) * 0.4f;
    }
}

// a soft line from a to b that always shows its broad side
static void streak(Mtx view, V3 a, V3 b, float width, GXColor c) {
    a = tbl_w(a), b = tbl_w(b);
    V3 d = mtx_apply_dir(view, v3_sub(b, a));
    gfx_quad(v3_lerp(a, b, 0.5f), sqrtf(d.x * d.x + d.y * d.y) * 1.25f + width, width, atan2f(d.y, d.x), c);
}

void art_draw_streaks(const Trail* trail, int ntrail) {
    int n = 0;
    for (int k = 0; k < N_SPARK; k++) n += s_spark[k].age < s_spark[k].life;
    for (int i = 0; i < ntrail; i++) n += trail[i].n > 1 ? trail[i].n - 1 : 0;
    if (!n) return;
    Mtx view;
    gfx_view_mtx(view);
    gfx_blend(BLEND_ADD);
    gfx_depth(true, false);
    gfx_quads_begin(NULL, n);
    for (int i = 0; i < ntrail; i++)
        for (int k = 0; k + 1 < trail[i].n; k++) {
            float f = 1 - (float)k / trail[i].n;
            streak(view, v2_to3(trail[i].p[k], PUCK_H * 0.5f), v2_to3(trail[i].p[k + 1], PUCK_H * 0.5f), PUCK_R * (0.7f + 1.1f * f), with_alpha(trail[i].col, trail[i].alpha * f * f));
        }
    for (int k = 0; k < N_SPARK; k++) {
        const Spark* q = &s_spark[k];
        if (q->age >= q->life) continue;
        float t = q->age / q->life;
        streak(view, q->p, v3_sub(q->p, v3_scale(q->v, 0.028f)), 0.014f, with_alpha(q->c, 1 - t * t));
    }
    gfx_quads_end();
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

void art_draw_bodies_shadow(void) {
    // the blob sits 0.03 above the y it is given; drop it so it lies on the lacquer
    for (int i = 0; i < MAX_PUCKS; i++) {
        Puck* P = &g_ph.puck[i];
        if (!P->live || g_shadow_body[i] >= 0) continue;
        V2 o = v2_scale(s_shadow_dir, PUCK_H * 0.5f);
        gfx_shadow_blob(tbl_w(v3(P->p.x + o.x, -0.028f, P->p.z + o.z)), PUCK_R * 1.15f, 0.55f);
    }
    for (int i = 0; i < g_ph.nmal; i++) {
        Mallet* m = &g_ph.mal[i];
        if (g_shadow_body[MAX_PUCKS + i] >= 0) continue;
        V2 o = v2_scale(s_shadow_dir, 0.05f);
        gfx_shadow_blob(tbl_w(v3(m->p.x + o.x, -0.028f, m->p.z + o.z)), MALLET_R * 1.25f, 0.6f);
    }
}
