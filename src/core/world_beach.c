// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// what people left on the beach: a few well-made things round the edges of the title and menu views.
// they lie inside the beach clearing, so they are only out while no game or podium is using it
#include "world_internal.h"
#include "app.h"
#include "test.h"

#include <stdlib.h>

static Mesh *s_set, *s_thin, *s_shade, *s_tracks;   // thin things show both faces
static Texture s_tex_foot;

// beach coordinates: u to the right of the title camera, v away from it, round the clearing's centre
static const V3 S_ = {0.9636f, 0, 0.2675f}, D_ = {0.2675f, 0, -0.9636f};
#define YAW_D 2.8708f

static V3 at(float u, float v, float y) {
    V3 b = g_spot[SPOT_BEACH];
    return v3(b.x + S_.x * u + D_.x * v, b.y + y, b.z + S_.z * u + D_.z * v);
}
// local +z of a part points away from the camera when yaw is 0
static void place(Mtx m, float u, float v, float y, float yaw) { mtx_trs(m, at(u, v, y), YAW_D + yaw, v3(1, 1, 1)); }

static void sub(Mtx out, Mtx parent, V3 pos, V3 rot, V3 scale) {
    Mtx l;
    mtx_trs_local(l, pos, rot, scale);
    mtx_mul(out, parent, l);
}

static float h01(int a, int b) { return (wt_hash(a, b) & 0xffff) / 65535.0f; }

// ---------------------------------------------------------------- the things

// a tapering limb through n points, its rings shared so it bends without a joint. the grain runs along it
static void limb(Mtx m, const V3* p, const float* r, int n, int sides, GXColor c0, GXColor c1, int seed) {
    u16 b = mb_count();
    bool sunk[12][12] = {{false}};
    float low[12][13];
    for (int k = 0; k < n; k++) {
        V3 t = v3_norm(v3_sub(p[k + 1 < n ? k + 1 : k], p[k ? k - 1 : 0])), x = v3_norm(v3_cross(v3(0, 1, 0), t)), y = v3_cross(t, x);
        for (int i = 0; i <= sides; i++) {
            int s = i % sides;
            float a = TAU_F * s / sides + 0.25f * k / n, g = h01(s, seed + 5), q = r[k] * (0.84f + 0.2f * g + 0.12f * h01(s + k * 3, seed));
            V3 d = v3_add(v3_scale(x, sinf(a)), v3_scale(y, cosf(a)));
            GXColor c = color_scale(color_lerp(c0, c1, (float)k / (n - 1)), 0.74f + 0.28f * g + 0.08f * h01(s + k * 5, seed + 9));
            low[k][i] = p[k].y + d.y * q;
            mb_vert(mtx_apply(m, v3_add(p[k], v3_scale(d, q))), v3_norm(mtx_apply_dir(m, d)), c);
        }
    }
    // what lies under the sand needs no faces
    for (int k = 0; k + 1 < n; k++)
        for (int i = 0; i < sides; i++) sunk[k][i] = maxf(maxf(low[k][i], low[k][i + 1]), maxf(low[k + 1][i], low[k + 1][i + 1])) < -0.012f;
    for (int k = 0; k + 1 < n; k++)
        for (int i = 0; i < sides; i++) {
            u16 a = b + k * (sides + 1) + i;
            if (!sunk[k][i]) mb_quad(a, a + sides + 1, a + sides + 2, a + 1);
        }
    // snapped ends
    for (int e = 0; e < 2; e++) {
        u16 ring = b + (e ? (n - 1) * (sides + 1) : 0);
        V3 d = v3_norm(v3_sub(p[e ? n - 1 : 0], p[e ? n - 2 : 1]));
        u16 c = mb_vert(mtx_apply(m, v3_add(p[e ? n - 1 : 0], v3_scale(d, r[e ? n - 1 : 0] * 0.4f))), v3_norm(mtx_apply_dir(m, d)), rgb(150, 130, 104));
        for (int i = 0; i < sides; i++) { if (e) mb_tri(c, ring + i + 1, ring + i); else mb_tri(c, ring + i, ring + i + 1); }
    }
}

// striped terry towel, not quite flat
static void towel(float u, float v, float yaw) {
    enum { NX = 7, NZ = 8 };
    static const u8 BAND[NX] = {0, 1, 0, 2, 0, 1, 0};
    static const float X[NX + 1] = {0, 0.1f, 0.3f, 0.4f, 0.6f, 0.7f, 0.9f, 1}, Z[NZ + 1] = {0, 0.07f, 0.21f, 0.36f, 0.5f, 0.64f, 0.79f, 0.93f, 1};
    static const GXColor C[3] = {{244, 240, 228, 255}, {58, 116, 158, 255}, {226, 120, 92, 255}};
    const float W = 0.98f, H = 1.85f;
    Mtx m;
    place(m, u, v, 0, yaw);
    V3 p[NZ + 1][NX + 1];
    for (int j = 0; j <= NZ; j++)
        for (int i = 0; i <= NX; i++) {
            float x = (X[i] - 0.5f) * W, z = (Z[j] - 0.5f) * H;
            float y = 0.022f + 0.014f * wt_noise(x * 2.6f + 3, z * 2.1f) + 0.01f * sinf(z * 7 + x * 3);
            p[j][i] = mtx_apply(m, v3(x, y, z));
        }
    for (int i = 0; i < NX; i++)
        for (int j = 0; j < NZ; j++) {
            GXColor c = j == 0 || j == NZ - 1 ? C[0] : C[BAND[i]];
            u16 b = mb_count();
            for (int e = 0; e < 4; e++) {
                int x = i + (e == 1 || e == 2), z = j + (e >= 2);
                V3 du = v3_sub(p[z][x < NX ? x + 1 : x], p[z][x ? x - 1 : 0]), dv = v3_sub(p[z < NZ ? z + 1 : z][x], p[z ? z - 1 : 0][x]), n = v3_norm(v3_cross(dv, du));
                mb_vert(p[z][x], n.y < 0 ? v3_scale(n, -1) : n, c);
            }
            mb_quad(b, b + 1, b + 2, b + 3);
        }
    // the hem, down to the sand
    for (int j = 0; j < NZ; j++)
        for (int e = 0; e < 2; e++) {
            V3 a = p[j][e * NX], b = p[j + 1][e * NX], g = g_spot[SPOT_BEACH];
            if (e) { V3 t = a; a = b; b = t; }
            wb_flat_quad(v3(a.x, g.y - 0.01f, a.z), v3(b.x, g.y - 0.01f, b.z), b, a, color_scale(C[0], 0.8f));
        }
}

static void rim_quad(Mtx m, const V3* lo, const V3* hi, int n, GXColor c) {
    for (int k = 0; k < n; k++) {
        int q = (k + 1) % n;
        wb_flat_quad(mtx_apply(m, lo[k]), mtx_apply(m, lo[q]), mtx_apply(m, hi[q]), mtx_apply(m, hi[k]), c);
    }
}

// canvas tote with a leather-brown base, rope handles, a rolled towel and a bottle looking out
static void bag(float u, float v, float yaw) {
    GXColor canvas = rgb(232, 220, 194), base = rgb(142, 98, 66), rope = rgb(206, 180, 136), dark = rgb(92, 82, 70);
    Mtx m, q;
    place(m, u, v, 0, yaw);
    enum { N = 14 };
    V3 r[4][N], n[N];
    static const float Y[4] = {0, 0.1f, 0.34f, 0.35f}, WX[4] = {0.19f, 0.205f, 0.245f, 0.235f}, WZ[4] = {0.085f, 0.095f, 0.1f, 0.09f};
    for (int k = 0; k < 4; k++)
        for (int i = 0; i < N; i++) {
            // a soft rectangle, slumped a little to one side
            float a = TAU_F * i / N, c = cosf(a), s = sinf(a), p = 1.0f / powf(powf(fabsf(c), 3.2f) + powf(fabsf(s), 3.2f), 1 / 3.2f);
            float fold = k == 2 || k == 3 ? 0.006f * sinf(a * 5 + 1) : 0;
            r[k][i] = v3(s * p * WX[k] + Y[k] * 0.1f, Y[k] + (k >= 2 ? 0.02f * sinf(a * 2 + 1) : 0), c * (p * WZ[k] + fold));
            n[i] = v3_norm(v3(powf(fabsf(s * p), 2.2f) * (s < 0 ? -1 : 1) / WX[2], -0.6f, powf(fabsf(c * p), 2.2f) * (c < 0 ? -1 : 1) / WZ[2]));
        }
    for (int k = 0; k < 3; k++) {
        GXColor col = k == 0 ? base : k == 1 ? canvas : color_scale(canvas, 1.05f);
        u16 b = mb_count();
        for (int i = 0; i <= N; i++)
            for (int e = 0; e < 2; e++) mb_vert(mtx_apply(m, r[k + e][i % N]), v3_norm(mtx_apply_dir(m, n[i % N])), col);
        for (int i = 0; i < N; i++) { u16 a = b + i * 2; mb_quad(a, a + 2, a + 3, a + 1); }
    }
    V3 in[N];
    for (int i = 0; i < N; i++) in[i] = v3(r[3][i].x * 0.96f, 0.2f, r[3][i].z * 0.9f);
    for (int i = 0; i < N; i++) {
        int k = (i + 1) % N;
        wb_flat_quad(mtx_apply(m, r[3][i]), mtx_apply(m, r[3][k]), mtx_apply(m, in[k]), mtx_apply(m, in[i]), dark);
        wb_flat_tri(mtx_apply(m, v3(0.02f, 0.2f, 0)), mtx_apply(m, in[i]), mtx_apply(m, in[k]), color_scale(dark, 0.8f));
    }
    // one handle still up, the other flopped over the front
    for (int s = -1; s <= 1; s += 2) {
        V3 p[8];
        float w[8];
        for (int k = 0; k < 8; k++) {
            float a = PI_F * k / 7, h = sinf(a);
            p[k] = v3(0.03f - cosf(a) * 0.105f, s > 0 ? 0.3f + h * 0.2f : 0.33f + 0.05f * minf(h * 3, 1) - 0.2f * h * h, s * (0.1f + (s > 0 ? 0.05f * h : 0.022f * minf(h * 3, 1))));
            w[k] = 0.0115f;
        }
        limb(m, p, w, 8, 3, rope, rope, 60 + s);
    }
    sub(q, m, v3(-0.09f, 0.24f, 0), v3(0.1f, 0, 0.12f), v3(0.062f, 0.24f, 0.062f));
    wb_frustum(q, 1, 1, 10, rgb(226, 120, 92), rgb(226, 120, 92), true);
    sub(q, m, v3(-0.118f, 0.481f, 0.024f), v3(0.1f, 0, 0.12f), v3(0.03f, 1, 0.03f));
    mb_disc(q, 7, rgb(188, 90, 70));
    sub(q, m, v3(0.12f, 0.2f, 0.0f), v3(-0.12f, 0, -0.16f), v3(0.036f, 0.2f, 0.036f));
    wb_frustum(q, 1, 1, 8, rgb(236, 188, 84), rgb(240, 196, 92), true);
    sub(q, m, v3(0.151f, 0.392f, -0.022f), v3(-0.12f, 0, -0.16f), v3(0.022f, 0.045f, 0.022f));
    wb_frustum(q, 1, 0.9f, 7, rgb(246, 246, 242), rgb(246, 246, 242), true);
}

static void hat(float u, float v, float yaw) {
    GXColor straw = rgb(226, 198, 142), shade = rgb(204, 174, 118), band = rgb(52, 70, 96);
    Mtx m;
    place(m, u, v, 0.045f, yaw);
    enum { N = 16 };
    static const float R[7] = {0.235f, 0.17f, 0.112f, 0.11f, 0.106f, 0.086f, 0.0f}, Y[7] = {0.012f, 0.004f, 0.006f, 0.035f, 0.092f, 0.122f, 0.112f};
    for (int k = 0; k < 6; k++) {
        u16 b = mb_count();
        for (int i = 0; i <= N; i++)
            for (int e = 0; e < 2; e++) {
                float a = TAU_F * i / N, r = R[k + e], y = Y[k + e] + (k + e < 2 ? 0.016f * sinf(a * 2 + 0.6f) : 0);
                float dy = Y[k + 1] - Y[k], dr = R[k] - R[k + 1], l = sqrtf(dy * dy + dr * dr) + 1e-5f;
                V3 n = v3(sinf(a) * dy / l, dr / l, cosf(a) * dy / l);
                mb_vert(mtx_apply(m, v3(sinf(a) * r, y, cosf(a) * r)), v3_norm(mtx_apply_dir(m, n)), k == 2 ? band : (i & 1) ? straw : color_lerp(straw, shade, 0.4f));
            }
        for (int i = 0; i < N; i++) {
            u16 a = b + i * 2;
            if (k == 5) mb_tri(a, a + 2, a + 3);
            else mb_quad(a, a + 2, a + 3, a + 1);
        }
    }
}

static void strap(V3 a, V3 b, float w, GXColor c) {
    V3 t = v3_sub(b, a), s = v3_scale(v3_norm(v3(t.z, 0, -t.x)), w * 0.5f);
    wb_flat_quad(v3_sub(a, s), v3_sub(b, s), v3_add(b, s), v3_add(a, s), c);
}

static void flipflop(float u, float v, float yaw, GXColor c, float side) {
    enum { N = 11 };
    Mtx m;
    place(m, u, v, 0, yaw);
    V3 lo[N], hi[N];
    for (int i = 0; i < N; i++) {
        float a = TAU_F * i / N, z = cosf(a), w = 0.045f + 0.012f * z - 0.006f * (1 - z * z);
        lo[i] = v3(sinf(a) * w + side * 0.008f * z * z, 0.004f, z * 0.125f);
        hi[i] = v3(lo[i].x, 0.026f, lo[i].z);
    }
    rim_quad(m, lo, hi, N, color_scale(c, 0.7f));
    for (int i = 0; i < N; i++) wb_flat_tri(mtx_apply(m, v3(0, 0.027f, 0)), mtx_apply(m, hi[i]), mtx_apply(m, hi[(i + 1) % N]), rgb(236, 226, 206));
    V3 toe = mtx_apply(m, v3(side * -0.006f, 0.03f, 0.075f)), up = mtx_apply(m, v3(0, 0.055f, 0.03f));
    strap(toe, up, 0.016f, c);
    for (int s = -1; s <= 1; s += 2) strap(up, mtx_apply(m, v3(s * 0.044f, 0.026f, -0.045f)), 0.02f, c);
}

// a longboard stood in the sand: foil outline, two colour bands and a wooden stringer
static void surfboard(float u, float v, float yaw, float lean) {
    static const GXColor CR = {244, 236, 214, 255}, CO = {222, 104, 76, 255}, NV = {48, 86, 120, 255}, WD = {164, 116, 76, 255};
    enum { NT = 18, NS = 6 };
    static const float T[NT] = {0, 0.03f, 0.1f, 0.22f, 0.22f, 0.27f, 0.27f, 0.29f, 0.29f, 0.36f, 0.36f, 0.54f, 0.7f, 0.82f, 0.91f, 0.96f, 0.99f, 1};
    static const u8 B[NT - 1] = {0, 0, 0, 0, 1, 0, 0, 0, 2};
    const float LEN = 2.15f;
    Mtx m, r, base;
    place(base, u, v, -0.24f, yaw);
    mtx_trs_local(r, v3(0, 0, 0), v3(lean, 0, 0.04f), v3(1, 1, 1));
    mtx_mul(m, base, r);
    static const float SX[NS] = {0, 0.045f, 0.68f, 1.0f, 0.68f, 0};   // half section, stringer edge first
    static const float SY[NS] = {1, 1, 0.86f, 0, -0.9f, -1};
    for (int side = -1; side <= 1; side += 2)
        for (int k = 0; k + 1 < NT; k++) {
            if (T[k + 1] - T[k] < 1e-4f) continue;
            for (int e = 0; e + 1 < NS; e++) {
                V3 q[4], n[4];
                for (int c = 0; c < 4; c++) {
                    float t = T[k + (c == 1 || c == 2)];
                    int s = e + (c >= 2);
                    float w = 0.285f * powf(maxf(sinf(PI_F * powf(t * 0.985f + 0.012f, 0.86f)), 0), 0.5f), th = 0.034f * powf(maxf(sinf(PI_F * (t * 0.96f + 0.02f)), 0), 0.45f);
                    float bow = 0.09f * (t - 0.42f) * (t - 0.42f) * 2.2f;
                    q[c] = mtx_apply(m, v3(side * SX[s] * w, t * LEN, SY[s] * th - bow));
                    n[c] = v3_norm(mtx_apply_dir(m, v3(side * SX[s] * SX[s] * SX[s] * 1.2f, 0, SY[s] + 0.001f)));
                }
                GXColor col = e == 0 ? WD : B[k] == 1 ? CO : B[k] == 2 ? NV : CR;
                u16 b = mb_count();
                for (int c = 0; c < 4; c++) mb_vert(q[c], n[c], col);
                V3 f = v3_cross(v3_sub(q[1], q[0]), v3_sub(q[2], q[0]));
                if (v3_dot(f, v3_add(n[0], n[2])) >= 0) mb_quad(b, b + 1, b + 2, b + 3);
                else mb_quad(b, b + 3, b + 2, b + 1);
            }
        }
}

// a hand-stitched ball: panels in three colours, seams between them
static void ball(float u, float v, float r) {
    enum { SU = 18, SV = 8 };
    static const GXColor C[3] = {{246, 242, 230, 255}, {52, 104, 148, 255}, {238, 186, 76, 255}};
    Mtx m, t;
    place(t, u, v, r * 0.97f, 0);
    mtx_trs_local(m, v3(0, 0, 0), v3(0.5f, 0.6f, 0.9f), v3(r, r, r));
    mtx_mul(m, t, m);
    for (int j = 0; j < SV; j++)
        for (int i = 0; i < SU; i++) {
            V3 q[4];
            for (int c = 0; c < 4; c++) {
                float a = TAU_F * (i + (c == 1 || c == 2)) / SU, th = PI_F * (j + (c >= 2)) / SV;
                q[c] = v3(sinf(th) * sinf(a), cosf(th), sinf(th) * cosf(a));
            }
            // three curved gores to a pole, swapped over at the equator
            GXColor col = C[((i / 3) + (j >= SV / 2 ? 1 : 0)) % 3];
            if (j == 0 || j == SV - 1) col = C[0];
            u16 b = mb_count();
            for (int c = 0; c < 4; c++) mb_vert(mtx_apply(m, q[c]), v3_norm(mtx_apply_dir(m, q[c])), col);
            if (j < SV - 1) mb_tri(b, b + 3, b + 2);
            if (j) mb_tri(b, b + 2, b + 1);
        }
}

static void tower(Mtx m, float x, float z, float r, float h, bool cone, GXColor c) {
    Mtx q;
    GXColor hi = color_scale(c, 1.05f);
    sub(q, m, v3(x, 0, z), v3(0, 0, 0), v3(r, h, r));
    wb_frustum(q, 1.0f, 0.84f, 11, color_scale(c, 0.9f), c, false);
    sub(q, m, v3(x, h - 0.004f, z), v3(0, 0, 0), v3(r, r * 0.4f, r));
    wb_frustum(q, 0.84f, 0.98f, 11, c, hi, true);
    if (cone) {
        sub(q, m, v3(x, h + r * 0.4f, z), v3(0, 0, 0), v3(r * 0.86f, r * 1.7f, r * 0.86f));
        wb_frustum(q, 1.0f, 0.04f, 11, c, hi, false);
        return;
    }
    for (int k = 0; k < 5; k++) {
        float a = TAU_F * k / 5;
        sub(q, m, v3(x + sinf(a) * r * 0.82f, h + r * 0.4f, z + cosf(a) * r * 0.82f), v3(0, a, 0), v3(r * 0.27f, r * 0.33f, r * 0.13f));
        V3 b[4], t[4];
        for (int e = 0; e < 4; e++) {
            float ex = e == 1 || e == 2 ? 1 : -1, ez = e >= 2 ? -1 : 1;
            b[e] = mtx_apply(q, v3(ex, -0.1f, ez));
            t[e] = mtx_apply(q, v3(ex, 1, ez));
        }
        for (int e = 0; e < 4; e++) wb_flat_quad(b[e], b[(e + 1) & 3], t[(e + 1) & 3], t[e], c);
        wb_flat_quad(t[0], t[1], t[2], t[3], hi);
    }
}

// a keep and four turrets joined by low walls, on a patted mound with its moat
static void castle(float u, float v, float yaw) {
    GXColor sand = rgb(214, 188, 142), damp = rgb(178, 150, 110);
    Mtx m, q;
    place(m, u, v, 0, yaw);
    sub(q, m, v3(0, -0.02f, 0), v3(0, 0, 0), v3(0.62f, 0.07f, 0.62f));
    wb_frustum(q, 1.0f, 0.76f, 18, damp, sand, true);
    static const float P[4][2] = {{-0.27f, -0.25f}, {0.28f, -0.23f}, {0.25f, 0.27f}, {-0.25f, 0.26f}};
    for (int k = 0; k < 4; k++) {
        const float *a = P[k], *b = P[(k + 1) % 4];
        V3 p0 = mtx_apply(m, v3(a[0], 0.11f, a[1])), p1 = mtx_apply(m, v3(b[0], 0.11f, b[1]));
        wb_beam(p0, p1, 0.075f, 0.14f, color_scale(sand, 0.97f));
        tower(m, a[0], a[1], 0.092f, 0.2f + 0.02f * (k & 1), false, sand);
    }
    tower(m, 0.01f, 0.02f, 0.135f, 0.36f, true, sand);
    // the gate, and a shell set over it
    sub(q, m, v3(0.01f, 0.12f, -0.138f), v3(0, 0, 0), v3(0.07f, 0.13f, 0.03f));
    mb_box(q, rgb(112, 90, 66));
    sub(q, m, v3(0.01f, 0.235f, -0.135f), v3(0, 0, 0), v3(0.035f, 0.03f, 0.018f));
    mb_sphere(q, 5, 3, rgb(250, 240, 226));
}

static void bucket(float u, float v, float yaw) {
    GXColor red = rgb(206, 78, 66), in = rgb(150, 54, 48);
    Mtx m, q;
    place(m, u, v, 0.085f, yaw);
    // on its side, where it was let go
    sub(q, m, v3(0, 0, -0.09f), v3(PI_F * 0.5f, 0, 0), v3(0.085f, 0.19f, 0.085f));
    wb_frustum(q, 0.76f, 1.0f, 12, red, red, false);
    sub(q, m, v3(0, 0, -0.085f), v3(PI_F * 0.5f, 0, 0), v3(0.065f, 1, 0.065f));
    mb_disc(q, 12, in);
    sub(q, m, v3(0, 0, -0.086f), v3(-PI_F * 0.5f, 0, 0), v3(0.065f, 1, 0.065f));
    mb_disc(q, 12, red);
    // inside wall, seen through the mouth
    const int N = 12;
    for (int i = 0; i < N; i++) {
        float a0 = TAU_F * i / N, a1 = TAU_F * (i + 1) / N;
        V3 p0 = mtx_apply(m, v3(sinf(a0) * 0.082f, cosf(a0) * 0.082f, 0.1f)), p1 = mtx_apply(m, v3(sinf(a1) * 0.082f, cosf(a1) * 0.082f, 0.1f));
        V3 b0 = mtx_apply(m, v3(sinf(a0) * 0.062f, cosf(a0) * 0.062f, -0.08f)), b1 = mtx_apply(m, v3(sinf(a1) * 0.062f, cosf(a1) * 0.062f, -0.08f));
        wb_flat_quad(p0, b0, b1, p1, in);
    }
    sub(q, m, v3(0, 0, 0.1f), v3(PI_F * 0.5f, 0, 0), v3(1, 1, 1));
    mb_torus(q, 0.085f, 0.008f, 12, 3, color_scale(red, 1.12f));
}

// a small tree the sea brought in: root end with its stumps, the trunk half sunk in the sand, one limb left
#define LOG_N 10
static const V3 LOG_P[LOG_N] = {{0.92f, 0.075f, 0.02f}, {0.8f, 0.062f, 0.0f}, {0.62f, 0.045f, -0.03f}, {0.38f, 0.035f, -0.06f}, {0.12f, 0.03f, -0.04f},
                                {-0.14f, 0.03f, 0.02f}, {-0.4f, 0.027f, 0.07f}, {-0.64f, 0.026f, 0.07f}, {-0.84f, 0.03f, 0.02f}, {-0.98f, 0.034f, -0.04f}};
static const float LOG_R[LOG_N] = {0.118f, 0.106f, 0.086f, 0.08f, 0.076f, 0.067f, 0.058f, 0.048f, 0.036f, 0.022f};
static const V3 LOG_B[5] = {{0.02f, 0.05f, -0.03f}, {-0.12f, 0.105f, -0.11f}, {-0.29f, 0.15f, -0.18f}, {-0.45f, 0.17f, -0.27f}, {-0.6f, 0.21f, -0.32f}};
static const float LOG_BR[5] = {0.05f, 0.042f, 0.033f, 0.023f, 0.011f};
#define LOG_U 2.62f
#define LOG_V (-2.12f)
#define LOG_YAW (-0.2f)
static void driftwood(void) {
    GXColor a = rgb(190, 178, 158), b = rgb(214, 204, 186);
    static const V3 ROOT[3][3] = {{{0.86f, 0.1f, 0.03f}, {1.0f, 0.17f, 0.1f}, {1.09f, 0.26f, 0.13f}}, {{0.86f, 0.08f, -0.04f}, {1.0f, 0.13f, -0.13f}, {1.08f, 0.15f, -0.24f}},
                                  {{0.88f, 0.06f, 0.03f}, {1.03f, 0.05f, 0.12f}, {1.12f, 0.0f, 0.2f}}};
    static const V3 TWIG[3] = {{-0.29f, 0.15f, -0.18f}, {-0.34f, 0.22f, -0.13f}, {-0.42f, 0.3f, -0.11f}};
    static const float RR[3] = {0.052f, 0.036f, 0.016f}, TR[3] = {0.02f, 0.014f, 0.007f};
    Mtx m;
    place(m, LOG_U, LOG_V, 0, LOG_YAW);
    limb(m, LOG_P, LOG_R, LOG_N, 11, a, b, 71);
    limb(m, LOG_B, LOG_BR, 5, 7, a, b, 77);
    for (int k = 0; k < 3; k++) limb(m, ROOT[k], RR, 3, 5, a, a, 81 + k);
    limb(m, TWIG, TR, 3, 4, b, b, 91);
}

// a fan shell lying cup down
static void shell(float u, float v, float yaw, float s, GXColor c) {
    enum { N = 7 };
    Mtx m;
    place(m, u, v, 0, yaw);
    V3 apex = mtx_apply(m, v3(0, 0.12f * s, -0.36f * s)), prev = v3(0, 0, 0), ptop = prev;
    for (int k = 0; k <= N; k++) {
        float a = (k / (float)N - 0.5f) * 2.5f, r = s * (0.98f + 0.05f * (k & 1));
        V3 e = mtx_apply(m, v3(sinf(a) * r * 0.8f, 0.002f, cosf(a) * r * 0.72f - 0.3f * s)), t = mtx_apply(m, v3(sinf(a) * r * 0.5f, 0.3f * s, cosf(a) * r * 0.42f - 0.3f * s));
        if (k) {
            GXColor q = (k & 1) ? c : color_scale(c, 0.9f);
            wb_flat_quad(prev, e, t, ptop, q);
            wb_flat_tri(ptop, t, apex, q);
        }
        prev = e;
        ptop = t;
    }
}

// marram grass: each blade a folded strip that arches over under its own weight
static void grass(float u, float v, int n, float h, int seed) {
    for (int i = 0; i < n; i++) {
        float a = TAU_F * h01(i, seed), d = 0.13f * sqrtf(h01(i, seed + 1)), hh = h * (0.55f + 0.45f * h01(i, seed + 2)), out = hh * (0.18f + 0.6f * h01(i, seed + 3));
        V3 r = at(u, v, -0.02f), dir = v3(sinf(a), 0, cosf(a)), side = v3(cosf(a), 0, -sinf(a));
        r = v3_add(r, v3_scale(dir, d));
        GXColor lo = rgb(116, 128, 70), hi = color_lerp(rgb(188, 186, 116), rgb(146, 164, 88), h01(i, seed + 4));
        u16 b = mb_count();
        const int K = 3;
        for (int k = 0; k <= K; k++) {
            float t = (float)k / K, w = 0.0085f * (1 - t * t);
            V3 c = v3_add(r, v3_add(v3_scale(dir, out * t * t), v3(0, hh * (t - 0.28f * t * t * t), 0)));
            V3 nn = v3_norm(v3_add(v3(0, 1, 0), v3_scale(dir, -0.5f + t)));
            GXColor col = color_lerp(lo, hi, t);
            mb_vert(v3_sub(c, v3_scale(side, w)), nn, col);
            mb_vert(v3_add(c, v3_scale(side, w)), nn, col);
        }
        for (int k = 0; k < K; k++) {
            u16 q = b + k * 2;
            mb_tri(q, q + 1, q + 3);
            if (k < K - 1) mb_tri(q, q + 3, q + 2);     // the tip is a point
        }
    }
}

// ---------------------------------------------------------------- what they leave on the sand

// a soft shadow from the foot of a thing out along the noon sun: a tall one is darkest where it stands
static void shade(float u, float v, float w, float h, float k) {
    V3 sun = v3_norm(world_palette(TIME_DAY)->sun_dir), c = at(u, v, 0.012f);
    float len = h * sqrtf(sun.x * sun.x + sun.z * sun.z) / -sun.y;
    V3 d = v3_norm(v3(sun.x, 0, sun.z)), s = v3(d.z, 0, -d.x);
    const float OFF[4] = {-w, 0, len * 0.55f, len + w}, V[4] = {0.01f, 0.5f, 0.5f, 0.99f};
    GXColor col = rgba(38, 34, 54, (u8)(255 * k));
    u16 q = mb_count();
    for (int e = 0; e < 4; e++)
        for (int i = 0; i < 2; i++)
            mb_vert_uv(v3_add(v3_add(c, v3_scale(d, OFF[e])), v3_scale(s, i ? w : -w)), v3(0, 1, 0), e == 2 ? with_alpha(col, 0.75f * k) : col, i ? 0.99f : 0.01f, V[e]);
    for (int e = 0; e < 3; e++) { u16 a = q + e * 2; mb_quad(a, a + 1, a + 3, a + 2); }
}

// the same for something long that lies on the ground
static void shade_along(Mtx m, const V3* p, const float* r, int n, float k) {
    V3 sun = v3_norm(world_palette(TIME_DAY)->sun_dir), ground = g_spot[SPOT_BEACH];
    GXColor col = rgba(38, 34, 54, (u8)(255 * k));
    u16 b = mb_count();
    for (int i = 0; i < n; i++) {
        V3 t = v3_norm(mtx_apply_dir(m, v3_sub(p[i + 1 < n ? i + 1 : i], p[i ? i - 1 : 0]))), s = v3_norm(v3(t.z, 0, -t.x)), c = mtx_apply(m, p[i]);
        float h = c.y - ground.y, w = r[i] * 1.9f + 0.03f, end = i > 0 && i < n - 1;
        c = v3(c.x - sun.x / sun.y * h, ground.y + 0.012f, c.z - sun.z / sun.y * h);
        for (int e = -1; e <= 1; e++) mb_vert_uv(v3_add(c, v3_scale(s, e * w)), v3(0, 1, 0), with_alpha(col, k * end), 0.5f + e * 0.49f, 0.5f);
    }
    for (int i = 0; i + 1 < n; i++)
        for (int e = 0; e < 2; e++) { u16 a = b + i * 3 + e; mb_quad(a, a + 1, a + 4, a + 3); }
}

// one print: heel and ball pressed in, a low lip pushed up round them
static void build_foot_tex(void) {
    enum { W = 32, H = 64 };
    u8* px = malloc(W * H * 4);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float u = (x + 0.5f) / W * 2 - 1, v = (y + 0.5f) / H * 2 - 1;
            float ball_ = 1 - sqrtf((u + 0.04f) * (u + 0.04f) / 0.3f + (v + 0.4f) * (v + 0.4f) / 0.17f), heel = 1 - sqrtf((u - 0.02f) * (u - 0.02f) / 0.16f + (v - 0.56f) * (v - 0.56f) / 0.09f);
            float arch = 1 - sqrtf((u - 0.1f) * (u - 0.1f) / 0.08f + v * v / 0.4f);
            float d = maxf(maxf(ball_, heel), arch);
            float pit = smoothstep(-0.02f, 0.3f, d), lip = smoothstep(-0.42f, -0.16f, d) * (1 - smoothstep(-0.12f, 0.06f, d));
            // the lip on the lit side is the brighter one
            lip *= 0.55f + 0.45f * saturate(0.5f + v * 0.5f - u * 0.3f);
            u8* q = px + (y * W + x) * 4;
            q[0] = q[1] = q[2] = (u8)(255 * (pit > lip * 0.5f ? 0.3f + 0.12f * (1 - pit) : 1.0f));
            q[3] = (u8)(255 * saturate(maxf(pit * 0.42f, lip * 0.38f)));
        }
    tex_create(&s_tex_foot, W, H, px, GX_TF_IA8, false, true);
    free(px);
}

// someone's walk along a line of points, left and right in turn
static void track(const float (*p)[2], int n, float scale, int seed) {
    float carry = 0;
    int step = 0;
    for (int i = 0; i + 1 < n; i++) {
        V3 a = at(p[i][0], p[i][1], 0), b = at(p[i + 1][0], p[i + 1][1], 0), d = v3_norm(v3_sub(b, a)), s = v3(d.z, 0, -d.x);
        float len = v3_dist_xz(a, b);
        for (float t = carry; t < len; t += 0.36f * scale, step++) {
            carry = t + 0.36f * scale - len;
            float o = (step & 1 ? 1 : -1) * 0.075f * scale + 0.02f * (h01(step, seed) - 0.5f), turn = (step & 1 ? 1 : -1) * 0.12f + 0.2f * (h01(step, seed + 1) - 0.5f);
            V3 c = v3_add(v3_add(a, v3_scale(d, t)), v3_scale(s, o));
            c.y = world_island_height(c.x, c.z) + 0.014f;
            V3 f = v3_add(v3_scale(d, cosf(turn)), v3_scale(s, sinf(turn))), r = v3(f.z, 0, -f.x);
            f = v3_scale(f, 0.115f * scale);
            r = v3_scale(r, 0.06f * scale * (step & 1 ? 1 : -1));
            u16 q = mb_count();
            V3 nr = v3(0, 1, 0);
            mb_vert_uv(v3_add(v3_sub(c, r), f), nr, WHITE, 0.01f, 0.01f);
            mb_vert_uv(v3_add(v3_add(c, r), f), nr, WHITE, 0.99f, 0.01f);
            mb_vert_uv(v3_sub(v3_add(c, r), f), nr, WHITE, 0.99f, 0.99f);
            mb_vert_uv(v3_sub(v3_sub(c, r), f), nr, WHITE, 0.01f, 0.99f);
            mb_quad(q, q + 1, q + 2, q + 3);
        }
    }
}

void wx_build(void) {
    build_foot_tex();
    mb_begin(0);
    towel(-2.25f, -1.75f, 0.5f);
    grass(3.5f, -1.95f, 32, 0.62f, 900);
    grass(3.15f, -1.75f, 16, 0.42f, 930);
    grass(-3.3f, -2.05f, 24, 0.5f, 960);
    s_thin = mb_end(0);
    mb_begin(0);
    // left: somebody's place for the afternoon
    bag(-3.05f, -0.95f, -0.35f);
    hat(-2.0f, -1.45f, 0.4f);
    flipflop(-1.42f, -2.0f, 0.25f, rgb(222, 104, 76), 1);
    flipflop(-1.28f, -1.93f, -0.1f, rgb(222, 104, 76), -1);
    castle(-4.1f, 0.75f, 0.3f);
    bucket(-3.35f, 0.35f, 0.9f);
    // right: what the sea and the surfers left
    surfboard(5.75f, 2.1f, 0.14f, -0.09f);
    ball(3.3f, -0.95f, 0.15f);
    driftwood();
    static const float SH[7][4] = {{1.75f, -2.35f, 0.4f, 0.055f}, {-0.35f, -2.4f, 1.9f, 0.045f}, {0.75f, -1.9f, 2.7f, 0.04f}, {2.15f, -1.6f, 4.0f, 0.05f},
                                   {-1.0f, -1.35f, 5.1f, 0.036f}, {4.3f, -0.4f, 1.1f, 0.05f}, {-4.4f, -0.4f, 3.3f, 0.05f}};
    static const GXColor SC[3] = {{250, 240, 226, 255}, {238, 204, 178, 255}, {226, 214, 206, 255}};
    for (int k = 0; k < 7; k++) shell(SH[k][0], SH[k][1], SH[k][2], SH[k][3], SC[k % 3]);
    s_set = mb_end(0);
    mb_begin(0);
    shade(-3.05f, -0.95f, 0.26f, 0.34f, 0.62f);
    shade(-2.0f, -1.45f, 0.2f, 0.08f, 0.4f);
    shade(-4.1f, 0.75f, 0.5f, 0.2f, 0.5f);
    shade(-4.1f, 0.75f, 0.16f, 0.6f, 0.5f);
    shade(-3.35f, 0.35f, 0.13f, 0.12f, 0.5f);
    shade(5.75f, 2.1f, 0.26f, 1.7f, 0.6f);
    shade(3.3f, -0.95f, 0.17f, 0.2f, 0.62f);
    {
        Mtx m;
        place(m, LOG_U, LOG_V, 0, LOG_YAW);
        shade_along(m, LOG_P, LOG_R, LOG_N, 0.75f);
        shade_along(m, LOG_B, LOG_BR, 5, 0.5f);
    }
    shade(3.5f, -1.95f, 0.3f, 0.3f, 0.4f);
    shade(-3.3f, -2.05f, 0.26f, 0.25f, 0.4f);
    s_shade = mb_end(0);
    // tracks: up from the camera to the group, out to the water, and one across the whole beach
    static const float A[5][2] = {{2.0f, -6.0f}, {1.75f, -3.4f}, {1.9f, -1.6f}, {2.6f, -0.9f}, {3.45f, 0.7f}};
    static const float B[5][2] = {{-1.5f, -2.3f}, {-1.1f, -0.9f}, {-0.5f, 0.2f}, {-0.9f, 2.6f}, {-1.9f, 8.2f}};
    static const float C[6][2] = {{-10.5f, -1.5f}, {-7.0f, 0.6f}, {-4.6f, 3.4f}, {0.5f, 4.6f}, {5.0f, 4.9f}, {9.5f, 6.4f}};
    static const float E[5][2] = {{5.7f, 1.7f}, {5.2f, 3.4f}, {4.4f, 6.0f}, {4.6f, 8.6f}, {5.0f, 10.4f}};
    static const float F[4][2] = {{-3.6f, -6.5f}, {-2.9f, -4.0f}, {-2.7f, -2.9f}, {-2.2f, -2.75f}};
    mb_begin(0);
    track(A, 5, 1.15f, 11);
    track(B, 5, 1.0f, 21);
    track(C, 6, 1.2f, 31);
    track(E, 5, 1.15f, 41);
    track(F, 4, 1.05f, 51);
    s_tracks = mb_end(0);
    test_log("world: beach set %u tris, tracks %u", (unsigned)(s_set->ntris + s_thin->ntris), (unsigned)s_tracks->ntris);
}

void wx_draw(void) {
    const Scene* sc = app_scene();
    if (!s_set || !sc || !sc->name || (strcmp(sc->name, "title") && strcmp(sc->name, "menu"))) return;
    Mtx id;
    mtx_identity(id);
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    gfx_cull(GX_CULL_NONE);
    gfx_draw_tex(s_tracks, id, &s_tex_foot, color_scale(g_wp.terr_lit, 0.98f), false);
    gfx_draw_tex(s_shade, id, &g_tex_dot, WHITE, false);
    gfx_cull(GX_CULL_BACK);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
    gfx_draw(s_set, id, WHITE);
    gfx_cull(GX_CULL_NONE);
    gfx_draw(s_thin, id, WHITE);
    gfx_cull(GX_CULL_BACK);
}
