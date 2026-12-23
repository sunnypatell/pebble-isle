// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// the art: parametric fish bodies (fins, eyes, patterns) with a swimming bend, rods that load
// up, lines with sag, floats in each angler's colour, tackle boxes, buckets, gulls and a boat
#include "reel.h"
#include "../../core/audio.h"
#include "../../core/fx.h"
#include "../../core/mem.h"
#include "../../core/test.h"
#include "../../core/world.h"

typedef struct {
    float hmax, wmax, tp, pr, nose;
    int tail;                      // 0 forked, 1 rounded, 2 lunate, 3 pointed, 4 none
    float tail_h;
    float dor_h, dor0, dor1;
    int spiny;
    float anal_h, pect, eye, mouth;
} Shape;

static const Shape SHAPES[SH_COUNT] = {
    [SH_SPRAT] = {0.075f, 0.036f, 0.34f, 0.28f, 0.6f, 0, 0.11f, 0.05f, 0.42f, 0.56f, 0, 0.03f, 0.05f, 0.046f, 0.3f},
    [SH_PERCH] = {0.150f, 0.066f, 0.36f, 0.30f, 0.75f, 0, 0.15f, 0.085f, 0.22f, 0.72f, 1, 0.06f, 0.08f, 0.040f, 0.4f},
    [SH_DEEP] = {0.215f, 0.060f, 0.40f, 0.24f, 0.85f, 0, 0.18f, 0.07f, 0.25f, 0.72f, 1, 0.07f, 0.08f, 0.046f, 0.3f},
    [SH_TORPEDO] = {0.105f, 0.075f, 0.38f, 0.17f, 0.55f, 2, 0.17f, 0.07f, 0.28f, 0.45f, 0, 0.04f, 0.07f, 0.035f, 0.35f},
    [SH_FLAT] = {0.034f, 0.235f, 0.46f, 0.35f, 0.95f, 1, 0.10f, 0.0f, 0.0f, 0.0f, 0, 0.0f, 0.0f, 0.032f, 0.2f},
    [SH_RAY] = {0.035f, 0.30f, 0.40f, 0.10f, 0.9f, 4, 0.0f, 0.0f, 0.0f, 0.0f, 0, 0.0f, 0.0f, 0.020f, 0.1f},
    [SH_EEL] = {0.045f, 0.034f, 0.18f, 0.55f, 0.7f, 3, 0.03f, 0.022f, 0.16f, 0.98f, 0, 0.018f, 0.025f, 0.018f, 0.5f},
    [SH_GROUPER] = {0.170f, 0.088f, 0.38f, 0.38f, 0.95f, 1, 0.14f, 0.07f, 0.25f, 0.75f, 1, 0.06f, 0.095f, 0.030f, 0.6f},
    [SH_PUFFER] = {0.240f, 0.215f, 0.46f, 0.30f, 1.0f, 1, 0.10f, 0.04f, 0.62f, 0.72f, 0, 0.035f, 0.06f, 0.052f, 0.2f},
    [SH_PARROT] = {0.170f, 0.070f, 0.38f, 0.32f, 0.98f, 2, 0.15f, 0.06f, 0.22f, 0.78f, 0, 0.05f, 0.07f, 0.035f, 0.2f},
    [SH_NEEDLE] = {0.068f, 0.050f, 0.46f, 0.25f, 0.32f, 0, 0.12f, 0.055f, 0.40f, 0.50f, 0, 0.04f, 0.05f, 0.017f, 0.6f},
};

static Mesh* s_lo[N_SPECIES];
static Mesh* s_hi[N_SPECIES];
// per vertex: which slice along the body (0 nose .. 15 tail tip) and how far that slice swings
#define NBIN 16
typedef struct { float* w; u8* bin; } Bend;
static Bend s_lo_b[N_SPECIES], s_hi_b[N_SPECIES];
static f32* s_inst[MAX_FISH];      // deformed copies for swimming fish
static f32* s_inst_hi[MAX_ANGLERS];
static int s_lo_max, s_hi_max;
Mesh* g_fish_mesh[SH_COUNT];

static Texture s_tx_rod, s_tx_line;
static Mesh *s_float, *s_float_cap, *s_reel, *s_crank, *s_box, *s_bucket, *s_tail, *s_gull_body, *s_gull_stand, *s_gull_wing[2], *s_boat, *s_rod_grip;

enum { GULL_PERCH, GULL_SOAR, GULL_SCRAPS };
#define GULL_HOP  1.3f                 // seconds from its post down to the deck
#define GULL_STAY 2.4f
typedef struct { V3 p, to; float yaw, face, roll, flap, beat, t; int mode; } Gull;
static const V3 GULL_POST[MAX_GULLS] = {{69.12f, 2.65f, 45.88f}, {82.88f, 2.65f, 45.88f}, {87.6f, 1.39f, 49.4f}, {80.0f, 6.0f, 60.0f}};
static Gull s_gull[MAX_GULLS];
static float s_boat_x, s_boat_t0;
static V3 s_gull_over;
static Rng s_arng;

static float af(int x, int y, int s) {
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u + (u32)s * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return ((h ^ (h >> 16)) & 0xffffff) / 16777215.0f;
}

static GXColor hexa(u32 h) { return hexc(h); }
static bool is_flat(int sp) { return SPECIES[sp].shape == SH_RAY || SPECIES[sp].shape == SH_FLAT; }

// ---------------------------------------------------------------- fish bodies

static float profile(const Shape* sh, float t) {
    float tp = sh->tp;
    if (t < tp) {
        float u = (tp - t) / tp;
        float s = 1.0f - u * u;
        return powf(maxf(s, 0), 0.5f + 0.5f * (1.0f - sh->nose));
    }
    float u = (t - tp) / (0.82f - tp);
    float s = 1.0f - u * u;
    return sh->pr + (1.0f - sh->pr) * maxf(s, 0);
}

static GXColor body_color(const Species* sp, float t, float ny, float ang, int ring, int seg, bool hi) {
    GXColor back = hexa(sp->back), side = hexa(sp->side), belly = hexa(sp->belly), acc = hexa(sp->accent);
    GXColor c = ny > 0 ? color_lerp(side, back, smoothstep(0.05f, 0.75f, ny)) : color_lerp(side, belly, smoothstep(-0.05f, -0.6f, ny));
    switch (sp->pattern) {
        case PAT_STRIPES: {
            float m = expf(-powf((ny - 0.28f) / 0.08f, 2)) + 0.75f * expf(-powf((ny + 0.05f) / 0.07f, 2));
            m *= smoothstep(0.12f, 0.22f, t) * (1.0f - smoothstep(0.74f, 0.84f, t));
            c = color_lerp(c, acc, m * 0.75f);
            break;
        }
        case PAT_BARS: {
            float b = smoothstep(0.55f, 0.85f, 0.5f + 0.5f * sinf(t * 6.5f * TAU_F + 0.9f + ny * 1.2f));
            b *= smoothstep(-0.35f, 0.25f, ny) * smoothstep(0.12f, 0.2f, t);
            c = color_lerp(c, acc, b * 0.78f);
            break;
        }
        case PAT_SPOTS: {
            float s = af(ring, seg, sp->accent & 0xff);
            float k = hi ? (s > 0.80f ? 1.0f : 0.0f) : (s > 0.88f ? 0.6f : 0.0f);
            k *= smoothstep(-0.6f, 0.0f, ny) * smoothstep(0.08f, 0.15f, t);
            c = color_lerp(c, acc, k * 0.85f);
            break;
        }
        case PAT_MOTTLE: {
            float n = 0.5f * sinf(t * 17.0f + ang * 2.1f) + 0.5f * sinf(t * 9.0f - ang * 3.3f + 1.7f);
            c = color_lerp(c, acc, smoothstep(0.25f, 0.75f, n) * 0.6f * smoothstep(-0.5f, 0.1f, ny));
            break;
        }
        case PAT_SCALES: {
            float k = 0.94f + 0.06f * (float)((ring + seg) & 1);
            c = color_scale(c, k);
            break;
        }
        default: break;
    }
    // gill line, mouth and a soft lateral sheen
    if (t > 0.2f && t < 0.235f && ny > -0.6f) c = color_scale(c, 0.78f);
    if (t < 0.035f) c = color_scale(c, 0.7f);
    if (fabsf(ny - 0.12f) < 0.05f && t > 0.25f && t < 0.8f) c = color_lerp(c, WHITE, 0.08f);
    return c;
}

static float* s_tbuf;
static int s_tn, s_tcap;
static u16 vt(V3 p, V3 n, GXColor c, float t) {
    u16 i = mb_vert(p, n, c);
    if (s_tn < s_tcap) s_tbuf[s_tn++] = t;
    return i;
}

// a flat fin as a double-sided fan: root points along the body, tips out
static void fin_strip(V3* root, V3* tip, int n, GXColor c0, GXColor c1, float tz0, float tz1) {
    u16 pr0 = 0, pt0 = 0, pr1 = 0, pt1 = 0;
    for (int k = 0; k < n; k++) {
        float t = lerpf(tz0, tz1, k / (float)(n - 1));
        V3 d = v3_sub(tip[k], root[k]);
        V3 nn = v3_norm(v3_cross(d, v3(0, 0, 1)));
        if (v3_len(nn) < 0.1f) nn = v3(1, 0, 0);
        u16 r0 = vt(root[k], nn, c0, t), t0 = vt(tip[k], nn, c1, t);
        u16 r1 = vt(root[k], v3_scale(nn, -1), c0, t), t1 = vt(tip[k], v3_scale(nn, -1), c1, t);
        if (k > 0) {
            mb_quad(pr0, r0, t0, pt0);
            mb_quad(pr1, pt1, t1, r1);
        }
        pr0 = r0;
        pt0 = t0;
        pr1 = r1;
        pt1 = t1;
    }
}

static void build_body(int spi, bool hi) {
    const Species* sp = &SPECIES[spi];
    const Shape* sh = &SHAPES[sp->shape];
    int rings = hi ? 26 : 10, segs = hi ? 16 : 8;
    // seen from the pier a fish is its tail and fins: drawn larger there, and paler than the body
    float fk = hi ? 1.0f : 1.35f;
    GXColor finc = color_lerp(hexa(sp->side), hexa(sp->accent), 0.55f);
    GXColor fint = color_lerp(finc, hexa(sp->back), 0.3f);
    if (sp->pattern == PAT_BARS || sp->pattern == PAT_MOTTLE) finc = color_lerp(hexa(sp->side), hexa(sp->back), 0.5f), fint = hexa(sp->back);
    if (!hi) {
        finc = color_lerp(finc, hexa(sp->belly), 0.25f);
        fint = color_lerp(fint, hexa(sp->belly), 0.45f);
    }
    u16 ring_idx[32][17];
    float hh[32], zz[32];
    for (int r = 0; r < rings; r++) {
        float t = 0.82f * r / (rings - 1);
        t = t * t * (0.6f / 0.82f) + t * 0.4f;     // denser rings at the head
        float s = profile(sh, t);
        float h = maxf(sh->hmax * s, 0.004f), w = maxf(sh->wmax * powf(s, 1.1f), 0.004f);
        if (sp->shape == SH_PUFFER) w = h * 0.92f;
        hh[r] = h;
        zz[r] = 0.5f - t;
        float yc = -h * 0.06f * smoothstep(0.1f, 0.5f, t);
        for (int s2 = 0; s2 <= segs; s2++) {
            float a = s2 * TAU_F / segs;
            float ny = cosf(a), nxs = sinf(a);
            V3 p = v3(w * nxs, yc + h * ny, zz[r]);
            V3 n = v3_norm(v3(nxs / w, ny / h, (r == 0 ? 0.8f : 0.05f) * (1.0f / maxf(w, h)) * 0.2f));
            GXColor c = body_color(sp, t, ny, a, r, s2, hi);
            // a dark back over bright flanks: the contrast that makes it a fish and not a stone
            if (!hi) c = color_scale(c, ny > 0.55f ? 0.72f : 1.0f);
            ring_idx[r][s2] = vt(p, n, c, t);
        }
    }
    // nose cap and the body skin
    u16 nose = vt(v3(0, 0, 0.5f + 0.004f), v3(0, 0, 1), color_scale(hexa(sp->side), 0.8f), 0);
    for (int s2 = 0; s2 < segs; s2++) mb_tri(nose, ring_idx[0][s2 + 1], ring_idx[0][s2]);
    for (int r = 0; r < rings - 1; r++)
        for (int s2 = 0; s2 < segs; s2++) mb_quad(ring_idx[r][s2], ring_idx[r][s2 + 1], ring_idx[r + 1][s2 + 1], ring_idx[r + 1][s2]);
    u16 rear = vt(v3(0, 0, zz[rings - 1] - 0.003f), v3(0, 0, -1), finc, 0.82f);
    for (int s2 = 0; s2 < segs; s2++) mb_tri(rear, ring_idx[rings - 1][s2], ring_idx[rings - 1][s2 + 1]);

    float zp = zz[rings - 1], hp = hh[rings - 1];
    // tail fin
    if (sh->tail != 4) {
        int n = hi ? 9 : 5;
        V3 root[12], tip[12];
        for (int k = 0; k < n; k++) {
            float u = k / (float)(n - 1) * 2 - 1;      // -1 bottom .. 1 top
            float ext;
            switch (sh->tail) {
                case 0: ext = 0.15f + 0.08f * fabsf(u) * fabsf(u) * 1.6f - 0.06f * (1 - fabsf(u)); break;   // forked
                case 1: ext = 0.15f * (1.0f - 0.35f * u * u); break;                                        // rounded
                case 2: ext = 0.10f + 0.12f * powf(fabsf(u), 1.6f); break;                                  // lunate
                default: ext = 0.12f * (1.0f - fabsf(u)); break;                                            // pointed
            }
            if (sp->shape == SH_EEL) ext *= 0.6f;
            root[k] = v3(0, u * hp * 0.9f, zp + 0.01f);
            tip[k] = v3(0, u * sh->tail_h * fk * (sh->tail == 2 ? 1.1f : 1.0f), zp - ext * fk);
            if (sh->tail == 3) tip[k].y = u * sh->tail_h * 0.5f;
        }
        fin_strip(root, tip, n, finc, fint, 0.85f, 1.0f);
        // rays: alternate tips a touch for a scalloped edge on the close-up
    }
    // dorsal fin
    if (sh->dor_h > 0) {
        int n = hi ? 12 : 4;
        V3 root[16], tip[16];
        for (int k = 0; k < n; k++) {
            float u = k / (float)(n - 1);
            float t = lerpf(sh->dor0, sh->dor1, u);
            float s = profile(sh, t);
            float h = sh->hmax * s - sh->hmax * s * 0.06f * smoothstep(0.1f, 0.5f, t);
            float fh = sh->dor_h * fk * sinf(PI_F * minf(1.0f, u * 1.4f + 0.05f)) * (sh->spiny && (k & 1) && hi ? 0.82f : 1.0f);
            if (sp->shape == SH_EEL) fh = sh->dor_h;
            root[k] = v3(0, h * 0.94f, 0.5f - t);
            tip[k] = v3(0, h + fh, 0.5f - t - fh * 0.35f);
        }
        fin_strip(root, tip, n, finc, fint, sh->dor0, sh->dor1);
        // anal fin mirrors part of it underneath
        if (sh->anal_h > 0) {
            int m = hi ? 6 : 3;
            float a0 = sp->shape == SH_EEL ? 0.35f : 0.56f, a1 = sp->shape == SH_EEL ? 0.98f : 0.74f;
            for (int k = 0; k < m; k++) {
                float u = k / (float)(m - 1);
                float t = lerpf(a0, a1, u);
                float s = profile(sh, t);
                float h = sh->hmax * s;
                float fh = sh->anal_h * sinf(PI_F * minf(1.0f, u * 1.3f + 0.08f));
                root[k] = v3(0, -h * 1.02f, 0.5f - t);
                tip[k] = v3(0, -h - fh, 0.5f - t - fh * 0.4f);
            }
            fin_strip(root, tip, m, finc, fint, a0, a1);
        }
    }
    // pectoral fins: little fans behind the gills
    if (sh->pect > 0) {
        for (int side = -1; side <= 1; side += 2) {
            float t = 0.26f;
            float s = profile(sh, t);
            float w = sh->wmax * s, h = sh->hmax * s;
            V3 root[3] = {v3(side * w * 0.9f, -h * 0.25f, 0.5f - t), v3(side * w * 0.9f, -h * 0.05f, 0.5f - t + 0.01f), v3(side * w * 0.85f, h * 0.1f, 0.5f - t + 0.02f)};
            V3 tip[3] = {v3(side * (w + sh->pect * 0.5f), -h * 0.45f, 0.5f - t - sh->pect), v3(side * (w + sh->pect * 0.7f), -h * 0.2f, 0.5f - t - sh->pect * 1.1f),
                         v3(side * (w + sh->pect * 0.5f), h * 0.0f, 0.5f - t - sh->pect * 0.9f)};
            fin_strip(root, tip, 3, finc, fint, t, t + 0.05f);
        }
    }
    // eyes: a gold iris and a dark pupil standing just proud of the head
    {
        float t = sp->shape == SH_FLAT || sp->shape == SH_NEEDLE ? 0.14f : 0.105f;
        float s = profile(sh, t);
        float w = sh->wmax * s, h = sh->hmax * s;
        float er = sh->eye;
        int es = hi ? 10 : 5;
        GXColor iris = sp->shape == SH_PUFFER || sp->shape == SH_PARROT ? rgb(240, 200, 80) : rgb(226, 214, 170);
        if (spi == SP_GOLDSNAPPER) iris = rgb(255, 236, 160);
        for (int side = -1; side <= 1; side += 2) {
            V3 c, n;
            if (sp->shape == SH_FLAT || sp->shape == SH_RAY) {
                c = v3(side * w * 0.3f, h * 1.02f, 0.5f - t);
                n = v3(0, 1, 0);
            } else {
                float ey = 0.32f;
                c = v3(side * w * sqrtf(maxf(0, 1 - ey * ey)) * 1.02f, h * ey, 0.5f - t);
                n = v3(side * 1.0f, 0.15f, 0.1f);
            }
            n = v3_norm(n);
            V3 ax = v3_norm(v3_cross(n, v3(0, 1, 0)));
            if (v3_len(ax) < 0.1f) ax = v3(1, 0, 0);
            V3 ay = v3_cross(ax, n);
            u16 ci = vt(v3_add(c, v3_scale(n, er * 0.25f)), n, rgb(14, 14, 18), t);
            u16 pr = 0, po = 0, first_r = 0, first_o = 0;
            for (int k = 0; k <= es; k++) {
                float a = k * TAU_F / es;
                V3 d = v3_add(v3_scale(ax, cosf(a)), v3_scale(ay, sinf(a)));
                u16 rp = vt(v3_add(v3_add(c, v3_scale(n, er * 0.2f)), v3_scale(d, er * 0.55f)), n, rgb(10, 10, 14), t);
                u16 ro = vt(v3_add(c, v3_scale(d, er)), v3_norm(v3_add(n, v3_scale(d, 0.6f))), iris, t);
                if (k > 0) {
                    if (side > 0) {
                        mb_tri(ci, pr, rp);
                        mb_quad(pr, po, ro, rp);
                    } else {
                        mb_tri(ci, rp, pr);
                        mb_quad(pr, rp, ro, po);
                    }
                } else {
                    first_r = rp;
                    first_o = ro;
                }
                pr = rp;
                po = ro;
            }
            (void)first_r;
            (void)first_o;
        }
    }
}

static void build_ray(int spi, bool hi) {
    const Species* sp = &SPECIES[spi];
    int segs = hi ? 28 : 12, rings = hi ? 6 : 3;
    u16 idx[8][32];
    u16 bot[8][32];
    for (int r = 0; r < rings; r++) {
        float k = (r + 1) / (float)rings;
        for (int s = 0; s <= segs; s++) {
            float a = s * TAU_F / segs;
            float ca = cosf(a), sa = sinf(a);
            // a broad diamond: wide wings, pointed snout and rear
            float rad = 0.28f + 0.22f * powf(fabsf(sa), 1.4f) - 0.06f * powf(fabsf(ca), 3.0f);
            float x = sa * rad * k * 1.15f, z = ca * rad * k * 0.82f + 0.02f;
            float y = 0.045f * (1.0f - k * k);
            GXColor c = color_lerp(hexa(sp->back), hexa(sp->side), k);
            if (af(r, s, 7) > 0.8f && hi) c = hexa(sp->accent);
            idx[r][s] = vt(v3(x, y, z), v3_norm(v3(x * 0.4f, 1, z * 0.4f)), c, 0.5f + 0.5f * fabsf(sa));
            bot[r][s] = vt(v3(x, -y * 0.5f, z), v3(0, -1, 0), hexa(sp->belly), 0.5f + 0.5f * fabsf(sa));
        }
    }
    u16 top = vt(v3(0, 0.05f, 0.02f), v3(0, 1, 0), hexa(sp->back), 0.5f), btm = vt(v3(0, -0.02f, 0.02f), v3(0, -1, 0), hexa(sp->belly), 0.5f);
    for (int s = 0; s < segs; s++) {
        mb_tri(top, idx[0][s], idx[0][s + 1]);
        mb_tri(btm, bot[0][s + 1], bot[0][s]);
        for (int r = 0; r < rings - 1; r++) {
            mb_quad(idx[r][s], idx[r + 1][s], idx[r + 1][s + 1], idx[r][s + 1]);
            mb_quad(bot[r][s], bot[r][s + 1], bot[r + 1][s + 1], bot[r + 1][s]);
        }
    }
    // the whip tail
    V3 root[2] = {v3(0, 0.01f, -0.18f), v3(0, 0.01f, -0.62f)}, tip[2] = {v3(0, 0.035f, -0.18f), v3(0, 0.012f, -0.62f)};
    fin_strip(root, tip, 2, hexa(sp->back), hexa(sp->back), 0.9f, 1.0f);
    (void)btm;
    // eyes on top
    for (int side = -1; side <= 1; side += 2) {
        Mtx m;
        mtx_trs_local(m, v3(side * 0.05f, 0.05f, 0.2f), v3(0, 0, 0), v3(0.02f, 0.015f, 0.02f));
        mb_sphere(m, hi ? 6 : 4, 3, rgb(20, 20, 24));
    }
    while (s_tn < mb_count() && s_tn < s_tcap) s_tbuf[s_tn++] = 0.5f;
}

static void build_junk(int spi) {
    const Species* sp = &SPECIES[spi];
    Mtx m;
    switch (sp->shape) {
        case SH_BOOT:
            mtx_trs_local(m, v3(0, 0.12f, -0.12f), v3(0, 0, 0), v3(0.2f, 0.42f, 0.22f));
            mb_rounded_box(m, v3(1, 1, 1), 0.2f, 3, hexa(sp->side));
            mtx_trs_local(m, v3(0, -0.04f, 0.08f), v3(0, 0, 0), v3(0.21f, 0.12f, 0.46f));
            mb_rounded_box(m, v3(1, 1, 1), 0.25f, 3, hexa(sp->back));
            mtx_trs_local(m, v3(0, -0.1f, 0.06f), v3(0, 0, 0), v3(0.23f, 0.03f, 0.5f));
            mb_box(m, rgb(40, 32, 26));
            break;
        case SH_CAN:
            mtx_trs_local(m, v3(0, 0, -0.5f), v3(PI_F * 0.5f, 0, 0), v3(0.33f, 1.0f, 0.33f));
            mb_cylinder(m, 12, true, hexa(sp->side));
            mtx_trs_local(m, v3(0, 0, -0.15f), v3(PI_F * 0.5f, 0, 0), v3(0.335f, 0.35f, 0.335f));
            mb_cylinder(m, 12, false, hexa(sp->belly));
            break;
        case SH_BOTTLE:
            mtx_trs_local(m, v3(0, 0, -0.5f), v3(PI_F * 0.5f, 0, 0), v3(0.16f, 0.62f, 0.16f));
            mb_cylinder(m, 10, true, hexa(sp->side));
            mtx_trs_local(m, v3(0, 0, 0.12f), v3(PI_F * 0.5f, 0, 0), v3(0.16f, 0.16f, 0.16f));
            mb_cone(m, 10, false, hexa(sp->side));
            mtx_trs_local(m, v3(0, 0, 0.2f), v3(PI_F * 0.5f, 0, 0), v3(0.06f, 0.28f, 0.06f));
            mb_cylinder(m, 8, true, hexa(sp->back));
            mtx_trs_local(m, v3(0, 0, 0.46f), v3(PI_F * 0.5f, 0, 0), v3(0.065f, 0.06f, 0.065f));
            mb_cylinder(m, 8, true, rgb(150, 110, 70));
            mtx_trs_local(m, v3(0, 0, -0.18f), v3(PI_F * 0.5f, 0, 0), v3(0.1f, 0.4f, 0.1f));
            mb_cylinder(m, 6, true, hexa(sp->accent));
            break;
        default:
            for (int k = 0; k < 6; k++) {
                mtx_trs_local(m, v3(af(k, 1, 3) * 0.2f - 0.1f, 0, af(k, 2, 3) * 0.3f - 0.15f), v3(af(k, 3, 3) * 2, af(k, 4, 3) * 6, 0.3f),
                              v3(0.05f, 0.5f, 0.12f));
                mb_rounded_box(m, v3(1, 1, 1), 0.3f, 2, color_lerp(hexa(sp->side), hexa(sp->belly), af(k, 5, 3)));
            }
            break;
    }
    while (s_tn < mb_count() && s_tn < s_tcap) s_tbuf[s_tn++] = 0.0f;
}

static void build_species(int spi, bool hi) {
    s_tcap = 4096;
    s_tbuf = pi_alloc(sizeof(float) * s_tcap, 32, "reel fish t");
    s_tn = 0;
    mb_begin(0);
    const Species* sp = &SPECIES[spi];
    if (sp->shape == SH_RAY) build_ray(spi, hi);
    else if (sp_junk(spi)) build_junk(spi);
    else build_body(spi, hi);
    Mesh* m = mb_end();
    int nv = m->nverts ? m->nverts : 1;
    Bend b;
    b.w = pi_alloc(sizeof(float) * nv, 32, "reel fish bend");
    b.bin = pi_alloc(nv, 32, "reel fish bin");
    int shape = SPECIES[spi].shape;
    float we = shape == SH_EEL ? 0.8f : 1.6f;
    for (int i = 0; i < m->nverts; i++) {
        float t = saturate(i < s_tn ? s_tbuf[i] : 0.5f);
        if (shape == SH_RAY) t = saturate(fabsf(m->pos[i * 3]) * 2.0f);
        b.bin[i] = (u8)clampi((int)(t * (NBIN - 1) + 0.5f), 0, NBIN - 1);
        b.w[i] = sp_junk(spi) ? 0 : shape == SH_RAY ? t : powf(t, we);
    }
    pi_free(s_tbuf);
    s_tbuf = NULL;
    if (hi) {
        s_hi[spi] = m;
        s_hi_b[spi] = b;
        if (m->nverts > s_hi_max) s_hi_max = m->nverts;
    } else {
        s_lo[spi] = m;
        s_lo_b[spi] = b;
        if (m->nverts > s_lo_max) s_lo_max = m->nverts;
    }
}

// ---------------------------------------------------------------- props

// a wall turned about y from (radius, height) pairs, outside first; past `in` it is the inner face
static void lathe(const float (*w)[2], int n, int seg, GXColor out, GXColor inner, int in) {
    u16 base = mb_count();
    for (int k = 0; k < n; k++) {
        const float *a = w[k > 0 ? k - 1 : 0], *b = w[k < n - 1 ? k + 1 : n - 1];
        V3 e = v3_norm(v3(b[1] - a[1], a[0] - b[0], 0));
        for (int s = 0; s <= seg; s++) {
            float q = s * TAU_F / seg, c = cosf(q), d = sinf(q);
            mb_vert(v3(w[k][0] * d, w[k][1], w[k][0] * c), v3(e.x * d, e.y, e.x * c), k >= in ? inner : out);
        }
    }
    for (int k = 0; k < n - 1; k++)
        for (int s = 0; s < seg; s++) {
            u16 q = (u16)(base + k * (seg + 1) + s);
            mb_quad(q, q + 1, q + seg + 2, q + seg + 1);
        }
}

// a round wire through points
static void tube(const V3* p, int n, float r, int seg, GXColor c) {
    u16 base = mb_count();
    for (int k = 0; k < n; k++) {
        V3 t = v3_norm(v3_sub(p[k < n - 1 ? k + 1 : k], p[k > 0 ? k - 1 : k]));
        V3 u = v3_norm(v3_cross(t, fabsf(t.y) < 0.9f ? v3(0, 1, 0) : v3(1, 0, 0))), v = v3_cross(u, t);
        for (int s = 0; s <= seg; s++) {
            float a = s * TAU_F / seg;
            V3 d = v3_add(v3_scale(u, cosf(a)), v3_scale(v, sinf(a)));
            mb_vert(v3_add(p[k], v3_scale(d, r)), d, c);
        }
    }
    for (int k = 0; k < n - 1; k++)
        for (int s = 0; s < seg; s++) {
            u16 q = (u16)(base + k * (seg + 1) + s);
            mb_quad(q, q + seg + 1, q + seg + 2, q + 1);
        }
}

// a herring gull along +z: body from bill to tail, two hinged wing parts, legs and folded wings to stand
static void build_gull(void) {
    Mtx m;
    const GXColor white = rgb(248, 248, 244), grey = rgb(168, 178, 190), dark = rgb(38, 40, 46);
    static const float R[][4] = {      // z, height, half width, half height
        {0.232f, 0.092f, 0.006f, 0.006f}, {0.218f, 0.094f, 0.026f, 0.026f}, {0.190f, 0.097f, 0.040f, 0.041f}, {0.155f, 0.093f, 0.044f, 0.045f},
        {0.115f, 0.070f, 0.043f, 0.047f}, {0.070f, 0.040f, 0.056f, 0.062f}, {0.010f, 0.018f, 0.078f, 0.078f}, {-0.060f, 0.012f, 0.082f, 0.076f},
        {-0.130f, 0.016f, 0.068f, 0.058f}, {-0.195f, 0.024f, 0.042f, 0.033f}, {-0.250f, 0.030f, 0.020f, 0.012f},
    };
    enum { SEG = 12, NR = 11 };
    mb_begin(0);
    for (int k = 0; k < NR; k++)
        for (int s = 0; s <= SEG; s++) {
            float a = s * TAU_F / SEG, ca = cosf(a), sa = sinf(a);
            // the mantle: grey over the back from the shoulders on
            GXColor c = color_lerp(white, grey, smoothstep(0.35f, 0.55f, ca) * smoothstep(0.085f, 0.04f, R[k][0]) * smoothstep(-0.24f, -0.19f, R[k][0]));
            float slope = k > 0 && k < NR - 1 ? (R[k + 1][2] - R[k - 1][2]) / (R[k - 1][0] - R[k + 1][0]) : k ? 1.0f : -1.0f;
            mb_vert(v3(R[k][2] * sa, R[k][1] + R[k][3] * ca, R[k][0]), v3_norm(v3(sa, ca, -slope)), c);
        }
    for (int k = 0; k < NR - 1; k++)
        for (int s = 0; s < SEG; s++) {
            u16 q = (u16)(k * (SEG + 1) + s);
            mb_quad(q, q + 1, q + SEG + 2, q + SEG + 1);
        }
    mtx_trs_local(m, v3(0, 0.030f, -0.295f), v3(0.06f, 0, 0), v3(0.085f, 0.008f, 0.13f));
    mb_rounded_box(m, v3(1, 1, 1), 0.1f, 1, white);
    mtx_trs_local(m, v3(0, 0.088f, 0.225f), v3(PI_F * 0.5f + 0.12f, 0, 0), v3(0.013f, 0.075f, 0.015f));
    mb_cone(m, 6, false, rgb(240, 190, 56));
    for (int k = -1; k <= 1; k += 2) {
        mtx_trs_local(m, v3(k * 0.035f, 0.108f, 0.200f), v3(0, 0, 0), v3(0.008f, 0.008f, 0.008f));
        mb_sphere(m, 5, 4, rgb(20, 20, 20));
    }
    s_gull_body = mb_end();
    mb_begin(0);
    for (int k = -1; k <= 1; k += 2) {
        mtx_trs_local(m, v3(k * 0.072f, 0.030f, -0.085f), v3(0.05f, k * 0.10f, k * -0.12f), v3(0.022f, 0.058f, 0.185f));
        mb_sphere(m, 8, 8, grey);
        mtx_trs_local(m, v3(k * 0.045f, 0.034f, -0.285f), v3(0.05f, k * 0.16f, 0), v3(0.012f, 0.020f, 0.10f));
        mb_sphere(m, 6, 6, dark);
        mtx_trs_local(m, v3(k * 0.034f, -0.215f, 0.0f), v3(0, 0, 0), v3(0.007f, 0.17f, 0.007f));
        mb_cylinder(m, 5, false, rgb(226, 168, 120));
        mtx_trs_local(m, v3(k * 0.034f, -0.212f, 0.022f), v3(0, 0, 0), v3(0.05f, 0.008f, 0.07f));
        mb_box(m, rgb(226, 168, 120));
    }
    s_gull_stand = mb_end();
    // wings: spanwise sections of leading and trailing edge, both faces; the outer one hinges at the wrist
    static const float IN[][3] = {{0, 0.070f, -0.080f}, {0.10f, 0.084f, -0.082f}, {0.20f, 0.100f, -0.066f}, {0.30f, 0.108f, -0.044f}};
    static const float OUT[][3] = {{0, 0.108f, -0.044f}, {0.10f, 0.084f, -0.046f}, {0.20f, 0.040f, -0.052f}, {0.29f, -0.014f, -0.060f}, {0.35f, -0.066f, -0.072f}};
    for (int w = 0; w < 2; w++) {
        const float (*S)[3] = w ? OUT : IN;
        int n = w ? 5 : 4;
        mb_begin(0);
        for (int face = 0; face < 2; face++) {
            u16 base = mb_count();
            for (int k = 0; k < n; k++) {
                float tip = w ? smoothstep(0.17f, 0.24f, S[k][0]) : 0;
                GXColor c = color_lerp(face ? white : grey, dark, tip), edge = color_lerp(face ? white : color_lerp(grey, white, 0.6f), dark, tip);
                V3 nn = v3(0, face ? -1 : 1, 0);
                mb_vert(v3(S[k][0], 0.004f, S[k][1]), nn, c);
                mb_vert(v3(S[k][0], 0.010f, lerpf(S[k][1], S[k][2], 0.45f)), nn, c);
                mb_vert(v3(S[k][0], 0, S[k][2]), nn, edge);
            }
            for (int k = 0; k < n - 1; k++)
                for (int e = 0; e < 2; e++) {
                    u16 q = (u16)(base + k * 3 + e);
                    if (face) mb_quad(q, q + 1, q + 4, q + 3);
                    else mb_quad(q, q + 3, q + 4, q + 1);
                }
        }
        s_gull_wing[w] = mb_end();
    }
}

static void build_props(void) {
    Mtx m;
    // float: white below the waterline, the angler's color above it, a bright tip on the antenna
    mb_begin(0);
    mtx_trs_local(m, v3(0, 0, 0), v3(0, 0, 0), v3(0.075f, 0.11f, 0.075f));
    mb_sphere(m, 10, 7, rgb(250, 250, 246));
    mtx_trs_local(m, v3(0, -0.006f, 0), v3(0, 0, 0), v3(0.078f, 0.014f, 0.078f));
    mb_cylinder(m, 10, false, rgb(44, 48, 56));
    mtx_trs_local(m, v3(0, 0.225f, 0), v3(0, 0, 0), v3(0.015f, 0.05f, 0.015f));
    mb_cylinder(m, 6, true, rgb(255, 250, 236));
    s_float = mb_end();
    mb_begin(0);
    mtx_trs_local(m, v3(0, 0.006f, 0), v3(0, 0, 0), v3(0.077f, 0.108f, 0.077f));
    mb_hemisphere(m, 10, 4, WHITE);
    mtx_trs_local(m, v3(0, 0.10f, 0), v3(0, 0, 0), v3(0.012f, 0.13f, 0.012f));
    mb_cylinder(m, 6, false, WHITE);
    s_float_cap = mb_end();
    // reel: a drum across the blank and the foot that holds it there; +z faces away from the rod
    mb_begin(0);
    mtx_trs_local(m, v3(0.055f, 0, 0), v3(0, 0, PI_F * 0.5f), v3(0.065f, 0.11f, 0.065f));
    mb_cylinder(m, 14, true, rgb(70, 74, 82));
    mtx_trs_local(m, v3(0.018f, 0, 0), v3(0, 0, PI_F * 0.5f), v3(0.070f, 0.036f, 0.070f));
    mb_cylinder(m, 14, true, rgb(196, 160, 90));
    mtx_trs_local(m, v3(0, 0, -0.06f), v3(0, 0, 0), v3(0.03f, 0.12f, 0.05f));
    mb_box(m, rgb(58, 60, 66));
    s_reel = mb_end();
    // the crank: an arm along +z from the axle with its knob at the end
    mb_begin(0);
    mtx_trs_local(m, v3(0.066f, 0, 0.036f), v3(0, 0, 0), v3(0.014f, 0.02f, 0.09f));
    mb_box(m, rgb(150, 152, 158));
    mtx_trs_local(m, v3(0.118f, 0, 0.075f), v3(0, 0, PI_F * 0.5f), v3(0.018f, 0.05f, 0.018f));
    mb_cylinder(m, 8, true, rgb(34, 34, 38));
    s_crank = mb_end();
    mb_begin(0);
    mtx_trs_local(m, v3(0, 0, 0), v3(0, 0, 0), v3(0.026f, 0.38f, 0.026f));
    mb_cylinder(m, 8, true, rgb(176, 136, 92));
    s_rod_grip = mb_end();
    // tackle box: weathered teal plastic with a tray lid and brass catches
    mb_begin(0);
    mtx_trs_local(m, v3(0, 0.13f, 0), v3(0, 0, 0), v3(0.52f, 0.26f, 0.3f));
    mb_rounded_box(m, v3(1, 1, 1), 0.03f, 2, rgb(46, 104, 104));
    mtx_trs_local(m, v3(0, 0.285f, 0), v3(0, 0, 0), v3(0.54f, 0.06f, 0.32f));
    mb_rounded_box(m, v3(1, 1, 1), 0.02f, 2, rgb(58, 126, 124));
    mtx_trs_local(m, v3(0, 0.36f, 0), v3(0, 0, 0), v3(0.24f, 0.03f, 0.04f));
    mb_box(m, rgb(40, 44, 48));
    for (int k = -1; k <= 1; k += 2) {
        mtx_trs_local(m, v3(k * 0.12f, 0.33f, 0), v3(0, 0, 0), v3(0.025f, 0.08f, 0.03f));
        mb_box(m, rgb(40, 44, 48));
        mtx_trs_local(m, v3(k * 0.17f, 0.23f, 0.16f), v3(0, 0, 0), v3(0.05f, 0.05f, 0.02f));
        mb_box(m, rgb(200, 164, 90));
    }
    s_box = mb_end();
    // bucket: ribbed galvanised wall rolled over at the rim, open down to the water in it
    mb_begin(0);
    {
        static const float W[][2] = {{0.158f, 0}, {0.170f, 0.09f}, {0.177f, 0.105f}, {0.174f, 0.12f}, {0.188f, 0.235f}, {0.195f, 0.25f}, {0.192f, 0.265f}, {0.201f, 0.34f},
                                     {0.213f, 0.348f}, {0.216f, 0.360f}, {0.207f, 0.370f}, {0.194f, 0.364f}, {0.188f, 0.340f}, {0.170f, 0.21f}};
        lathe(W, ARRAY_LEN(W), 14, rgb(166, 172, 178), rgb(92, 98, 106), 11);
        mtx_trs_local(m, v3(0, 0.25f, 0), v3(0, 0, 0), v3(0.177f, 1, 0.177f));
        mb_disc(m, 14, rgb(58, 104, 118));
        // the handle, fallen to one side
        V3 h[11];
        for (int k = 0; k < 11; k++) {
            float a = PI_F * k / 10, r = 0.20f * sinf(a);
            h[k] = v3(-0.205f * cosf(a), 0.345f + r * 0.50f, r * 0.86f);
        }
        tube(h, 11, 0.007f, 5, rgb(96, 100, 106));
    }
    s_bucket = mb_end();
    // a tail sticking up out of it: the wrist of the fish and a forked fin, light so the species can tint it
    mb_begin(0);
    mtx_trs_local(m, v3(0, 0.05f, 0), v3(0, 0, 0), v3(0.022f, 0.13f, 0.038f));
    mb_sphere(m, 8, 6, rgb(250, 250, 250));
    for (int side = -1; side <= 1; side += 2) {
        V3 n = v3(side, 0, 0);
        u16 q0 = mb_vert(v3(side * 0.002f, 0.13f, 0), n, rgb(236, 236, 236)), q1 = mb_vert(v3(side * 0.002f, 0.29f, 0.10f), n, WHITE),
            q2 = mb_vert(v3(side * 0.002f, 0.215f, 0), n, WHITE), q3 = mb_vert(v3(side * 0.002f, 0.29f, -0.10f), n, WHITE);
        if (side > 0) mb_tri(q0, q2, q1), mb_tri(q0, q3, q2);
        else mb_tri(q0, q1, q2), mb_tri(q0, q2, q3);
    }
    s_tail = mb_end();
    build_gull();
    // a small working boat for the horizon
    mb_begin(0);
    mtx_trs_local(m, v3(0, 0.25f, 0), v3(0, 0, 0), v3(1.3f, 0.55f, 4.2f));
    mb_rounded_box(m, v3(1, 1, 1), 0.25f, 2, rgb(236, 232, 222));
    mtx_trs_local(m, v3(0, 0.02f, 0), v3(0, 0, 0), v3(1.32f, 0.2f, 4.22f));
    mb_rounded_box(m, v3(1, 1, 1), 0.08f, 2, rgb(150, 44, 40));
    mtx_trs_local(m, v3(0, 0.95f, -0.4f), v3(0, 0, 0), v3(1.0f, 0.9f, 1.4f));
    mb_rounded_box(m, v3(1, 1, 1), 0.1f, 2, rgb(244, 242, 236));
    mtx_trs_local(m, v3(0, 1.1f, 0.32f), v3(0, 0, 0), v3(0.9f, 0.4f, 0.04f));
    mb_box(m, rgb(60, 80, 100));
    mtx_trs_local(m, v3(0, 1.4f, -0.6f), v3(0, 0, 0), v3(0.05f, 2.4f, 0.05f));
    mb_cylinder(m, 6, true, rgb(90, 90, 94));
    s_boat = mb_end();
}

// across a rod: rounded by a highlight and shaded edges. across a line: a soft core, so it never breaks up
static void make_ribbons(void) {
    enum { W = 32, H = 4 };
    u8* px = pi_alloc(W * H * 4 * 2, 32, "reel ribbon scratch");
    u8* ln = px + W * H * 4;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float u = (x + 0.5f) / W, hl = (u - 0.36f) / 0.17f, c = (u - 0.5f) / 0.23f;
            u8 *q = &px[(y * W + x) * 4], *l = &ln[(y * W + x) * 4];
            q[0] = q[1] = q[2] = (u8)(255 * (0.55f + 0.45f * expf(-hl * hl)));
            q[3] = (u8)(255 * smoothstep(0.02f, 0.16f, minf(u, 1 - u)));
            l[0] = l[1] = l[2] = 255;
            l[3] = (u8)(255 * expf(-c * c) * smoothstep(0, 0.08f, minf(u, 1 - u)));
        }
    tex_create(&s_tx_rod, W, H, px, GX_TF_IA8, false, true);
    tex_create(&s_tx_line, W, H, ln, GX_TF_IA8, false, true);
    pi_free(px);
}

void art_init(void) {
    s_lo_max = s_hi_max = 0;
    for (int i = 0; i < N_SPECIES; i++) {
        build_species(i, false);
        build_species(i, true);
    }
    for (int i = 0; i < MAX_FISH; i++) s_inst[i] = pi_alloc(s_lo_max * 12 + 32, 32, "reel fish inst");
    for (int i = 0; i < MAX_ANGLERS; i++) s_inst_hi[i] = pi_alloc(s_hi_max * 12 + 32, 32, "reel fish hi inst");
    build_props();
    make_ribbons();
    s_arng.s = 0x9e11;
    memset(s_gull, 0, sizeof s_gull);
    // two gulls on posts, one on the old jetty, one aloft
    for (int g = 0; g < MAX_GULLS; g++) {
        s_gull[g].p = GULL_POST[g];
        s_gull[g].mode = g == 3 ? GULL_SOAR : GULL_PERCH;
        s_gull[g].yaw = s_gull[g].face = g == 0 ? 0.6f : g == 1 ? -0.5f : 2.6f;
        s_gull[g].t = g * 1.7f;
    }
    s_boat_t0 = 10.0f + (g_set.seed % 23);
    s_boat_x = 190;
    s_gull_over = v3(76.0f, 0, 62.0f);
    int tris = 0;
    for (int i = 0; i < N_SPECIES; i++) tris += s_hi[i]->ntris;
    test_log("reel art: fish lo max %d verts, hi max %d verts, hi tris total %d", s_lo_max, s_hi_max, tris);
}

void art_free(void) {
    for (int i = 0; i < N_SPECIES; i++) {
        mesh_free(s_lo[i]);
        mesh_free(s_hi[i]);
        pi_free(s_lo_b[i].w);
        pi_free(s_lo_b[i].bin);
        pi_free(s_hi_b[i].w);
        pi_free(s_hi_b[i].bin);
        s_lo[i] = s_hi[i] = NULL;
        memset(&s_lo_b[i], 0, sizeof(Bend));
        memset(&s_hi_b[i], 0, sizeof(Bend));
    }
    for (int i = 0; i < MAX_FISH; i++) {
        pi_free(s_inst[i]);
        s_inst[i] = NULL;
    }
    for (int i = 0; i < MAX_ANGLERS; i++) {
        pi_free(s_inst_hi[i]);
        s_inst_hi[i] = NULL;
    }
    Mesh** ms[] = {&s_float, &s_float_cap, &s_reel, &s_crank, &s_box, &s_bucket, &s_tail, &s_gull_body, &s_gull_stand, &s_gull_wing[0], &s_gull_wing[1], &s_boat, &s_rod_grip};
    for (int k = 0; k < ARRAY_LEN(ms); k++) {
        mesh_free(*ms[k]);
        *ms[k] = NULL;
    }
    tex_free(&s_tx_rod);
    tex_free(&s_tx_line);
}

// ---------------------------------------------------------------- fish drawing

// sine for the swim tables: one float->int per call, good to ~1e-3
static inline float qsin(float x) {
    float k = x * (1.0f / TAU_F);
    k -= (float)(int)(k + (k < 0 ? -0.5f : 0.5f));
    float y = k * TAU_F;
    float y2 = y * y;
    return y * (1.0f + y2 * (-0.16666f + y2 * (0.0083333f + y2 * (-0.000198f + y2 * 0.0000027f))));
}

// newcomers come up out of the blue instead of appearing
static float fish_shown(const Fish* f) { return smoothstep(0, 1.2f, f->age); }

// bends the body into a swimming s-curve: the tail swings, the head barely moves
static void deform(const Mesh* base, const Bend* b, f32* out, int sp, float sway, float amp) {
    int n = base->nverts;
    const f32* p = base->pos;
    int shape = SPECIES[sp].shape;
    if (sp_junk(sp)) {
        memcpy(out, p, n * 12);
        return;
    }
    float S[NBIN];
    float k = shape == SH_EEL ? 9.0f : 3.2f;
    for (int i = 0; i < NBIN; i++) {
        float t = i / (float)(NBIN - 1);
        S[i] = shape == SH_RAY ? amp * 0.7f * qsin(sway - t * 1.5f) : amp * 0.11f * qsin(sway - t * k);
    }
    memcpy(out, p, n * 12);
    if (shape == SH_RAY) {
        for (int i = 0; i < n; i++) out[i * 3 + 1] += S[b->bin[i]] * b->w[i];
        return;
    }
    for (int i = 0; i < n; i++) out[i * 3] += S[b->bin[i]] * b->w[i];
}

static void fish_mtx(Mtx m, V3 p, float yaw, float pitch, float roll, float len_units) {
    mtx_trs_local(m, p, v3(pitch, yaw, roll), v3(len_units, len_units, len_units));
}

static Mesh s_tmp;

// a landed fish, in the air or in the hands of angler `slot`
static void draw_fish_hi(const Fish* f, int slot, V3 p, float yaw, float pitch, float roll, float len) {
    if (slot < 0 || slot >= MAX_ANGLERS) return;
    Mesh* base = s_hi[f->sp];
    deform(base, &s_hi_b[f->sp], s_inst_hi[slot], f->sp, f->sway, f->sway_amp);
    DCFlushRange(s_inst_hi[slot], base->nverts * 12);
    GX_InvVtxCache();
    s_tmp = *base;
    s_tmp.pos = s_inst_hi[slot];
    s_tmp.radius = 0;
    Mtx m;
    if (SPECIES[f->sp].shape == SH_RAY) len *= 0.8f;
    // flatfish and rays are held up showing their backs
    fish_mtx(m, p, yaw, pitch, roll + (is_flat(f->sp) ? PI_F * 0.5f : 0), len);
    gfx_gloss(sp_junk(f->sp) ? 0.25f : 0.75f);
    gfx_draw(&s_tmp, m, WHITE);
    gfx_gloss(0);
}

// lying across both palms, wherever the character's hands really are
static bool in_hands(int i, int sp, float len, V3* p, float* yaw) {
    V3 r, l;
    const Peb* peb = peb_of(i);
    if (!peb_hand_world(peb, g_ang[i].at, 0, &r) || !peb_hand_world(peb, g_ang[i].at, 1, &l)) return false;
    const Shape* sh = &SHAPES[SPECIES[sp].shape];
    // a ray is held from behind, resting on its wing it would hide the face
    bool ray = SPECIES[sp].shape == SH_RAY;
    float half = sp_junk(sp) ? 0.12f : ray ? 0 : is_flat(sp) ? sh->wmax * 0.6f : sh->hmax * 0.55f;
    float y = angler_yaw(i), ahead = ray ? 0.075f : 0.045f;
    float lift = half * len;
    // at the weigh-in a deep fish hangs lower in the hands, or its back hides the face
    if (g_phase == PH_TALLY && !is_flat(sp) && !sp_junk(sp)) lift = minf(lift, 0.18f - sh->hmax * len);
    *p = v3_add(v3_lerp(r, l, 0.5f), v3(sinf(y) * ahead, 0.02f + lift, cosf(y) * ahead));
    *yaw = atan2f(l.x - r.x, l.z - r.z);
    return true;
}

// the fish in the water: drawn after the surface, hazed toward the water colour by their depth
void art_draw_fish_all(void) {
    const Camera* cam = gfx_current_camera();
    V3 eye = cam->eye;
    V3 fwd = v3_norm(v3_sub(cam->target, cam->eye));
    GXColor tint = water_tint();
    static float haze_of[MAX_FISH], fres_of[MAX_FISH];
    bool any = false;
    for (int i = 0; i < MAX_FISH; i++) {
        Fish* f = &g_fish[i];
        haze_of[i] = 2;
        if (!f->live || f->state == F_LANDED) continue;
        if (!g_under_view && f->p.y < -0.05f) continue;
        float fres;
        float haze = water_haze(f->p, eye, &fres);
        // the deep channel swallows what swims in it
        haze = saturate(haze + smoothstep(2.6f, 4.6f, water_depth(f->p.x, f->p.z)) * 0.25f);
        if (haze > 0.97f) continue;
        float sx, sy;
        if (!gfx_project(f->p, &sx, &sy) || sx < -60 || sx > UI_W + 60 || sy < -60 || sy > UI_H + 60) continue;
        haze_of[i] = haze;
        fres_of[i] = fres;
        Mesh* base = s_lo[f->sp];
        // a wider beat than life, or the tail never moves a pixel out there
        deform(base, &s_lo_b[f->sp], s_inst[i], f->sp, f->sway, 0.35f + f->sway_amp * 1.7f);
        DCFlushRange(s_inst[i], base->nverts * 12);
        any = true;
    }
    if (!any) return;
    GX_InvVtxCache();
    gfx_blend(BLEND_ALPHA);
    for (int i = 0; i < MAX_FISH; i++) {
        Fish* f = &g_fish[i];
        if (haze_of[i] > 1.5f) continue;
        float haze = haze_of[i], fres = fres_of[i];
        float ez = v3_dot(v3_sub(f->p, eye), fwd);
        float W = 60.0f;
        gfx_fog(tint, ez - haze * W, ez - haze * W + W);
        Mesh* base = s_lo[f->sp];
        s_tmp = *base;
        s_tmp.pos = s_inst[i];
        s_tmp.radius = 0;
        float len = swim_len(f->len);
        if (SPECIES[f->sp].shape == SH_RAY) len *= 0.8f;
        // it rocks as it swims, so the flanks catch the sun and flash
        float pitch = 0, roll = is_flat(f->sp) || sp_junk(f->sp) ? 0 : 0.30f * sinf(f->sway * 0.5f + i);
        gfx_gloss(sp_junk(f->sp) ? 0.1f : 0.85f * (1.0f - haze));
        if (f->state == F_HOOKED) {
            roll = 0.25f * sinf(f->age * 9.0f) * (f->phase == FP_THRASH ? 2.0f : 1.0f);
            if (f->jump_t > 0) pitch = -0.5f * cosf(PI_F * (0.62f - f->jump_t) / 0.62f);
        }
        Mtx m;
        fish_mtx(m, f->p, f->yaw, pitch, roll, len);
        float a = f->p.y > 0.0f ? 1.0f : (1.0f - 0.75f * fres) * fish_shown(f);
        gfx_draw(&s_tmp, m, rgba(255, 255, 255, (u8)(a * 255)));
    }
    gfx_gloss(0);
    world_fog_restore();
    gfx_blend(BLEND_OFF);
}

// soft shadows of the fish on the sand, cast along the low sun: lighter than any fish above them
void art_draw_fish_shadows(void) {
    if (!g_under_view) return;
    V3 L;
    gfx_sun_get(&L, NULL, NULL);
    float lh = sqrtf(L.x * L.x + L.z * L.z) + 1e-4f;
    float ox = L.x / lh, oz = L.z / lh;
    int n = 0;
    for (int i = 0; i < MAX_FISH; i++)
        if (g_fish[i].live && g_fish[i].state != F_LANDED && g_fish[i].p.y < 0.2f) n++;
    if (!n) return;
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    dd_begin(&g_tx_soft, GX_QUADS, n * 4);
    for (int i = 0; i < MAX_FISH; i++) {
        Fish* f = &g_fish[i];
        if (!f->live || f->state == F_LANDED || f->p.y >= 0.2f) continue;
        float bed = -water_depth(f->p.x, f->p.z);
        float gap = maxf(0, f->p.y - bed);
        float len = swim_len(f->len);
        float wid = len * (is_flat(f->sp) ? 0.6f : 0.26f) + gap * 0.08f;
        float hl = len * 0.62f + gap * 0.08f;
        float a = clampf(0.42f - gap * 0.08f, 0.14f, 0.42f) * fish_shown(f);
        V3 c = v3(f->p.x + ox * gap * 0.45f, bed + 0.06f, f->p.z + oz * gap * 0.45f);
        V3 ax = v3(sinf(f->yaw) * hl, 0, cosf(f->yaw) * hl), az = v3(cosf(f->yaw) * wid, 0, -sinf(f->yaw) * wid);
        GXColor col = rgba(8, 30, 40, (u8)(a * 255));
        dd_v(v3_sub(v3_sub(c, ax), az), col, 0, 0);
        dd_v(v3_add(v3_sub(c, az), ax), col, 1, 0);
        dd_v(v3_add(v3_add(c, ax), az), col, 1, 1);
        dd_v(v3_sub(v3_add(c, az), ax), col, 0, 1);
    }
    dd_end();
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

// ---------------------------------------------------------------- gear

// world units one ui pixel covers at distance 1
static float px_scale(void) {
    float vx, vy, vw, vh;
    gfx_viewport_get(&vx, &vy, &vw, &vh);
    return 2.0f * tanf(gfx_current_camera()->fovy * PI_F / 360.0f) / maxf(vh, 1.0f);
}

// a camera-facing ribbon through a polyline; the texture runs across it
static void ribbon(const Texture* tx, const V3* pts, const GXColor* cols, int n, float w0, float w1, float min_px) {
    const V3 eye = gfx_current_camera()->eye;
    float px = min_px * px_scale();
    gfx_cull(GX_CULL_NONE);
    dd_begin(tx, GX_TRIANGLESTRIP, n * 2);
    for (int k = 0; k < n; k++) {
        V3 a = pts[k > 0 ? k - 1 : 0], b = pts[k < n - 1 ? k + 1 : n - 1], v = v3_sub(pts[k], eye);
        V3 s = v3_norm(v3_cross(v3_sub(b, a), v));
        float w = maxf(lerpf(w0, w1, k / (float)(n - 1)), px * v3_len(v)) * 0.5f;
        dd_v(v3_add(pts[k], v3_scale(s, w)), cols[k], 0, 0.5f);
        dd_v(v3_sub(pts[k], v3_scale(s, w)), cols[k], 1, 0.5f);
    }
    dd_end();
    gfx_cull(GX_CULL_BACK);
}

#define ROD_N   15
#define GUIDES  5
#define LINE_N  20

// the blank leaves the grip along the hands and bows over toward the load at its tip
static V3 rod_point(const V3 q[3], float u) { return v3_lerp(v3_lerp(q[0], q[1], u), v3_lerp(q[1], q[2], u), u); }

// where the line ends: the float, or the mouth of whatever is on the hook
static V3 line_end(const Angler* A) {
    if ((A->st != A_FIGHT && A->st != A_LAND) || A->fish < 0) return v3_add(A->lure, v3(0, 0.08f, 0));
    const Fish* f = &g_fish[A->fish];
    float l = swim_len(f->len) * 0.46f;
    if (A->st == A_LAND) return v3_add(f->p, v3(0, l * (1.0f - A->land_t / LAND_TIME), 0));
    return v3_add(f->p, v3(sinf(f->yaw) * l, 0, cosf(f->yaw) * l));
}

// a straight line to a hooked fish goes through the surface here, and the float rides at that spot
static V3 line_entry(V3 tip, V3 end) {
    float s = water_height(end.x, end.z), k = saturate((s - end.y) / maxf(0.2f, tip.y - end.y));
    return v3_lerp(end, tip, k);
}

static bool has_line(const Angler* A) { return A->st != A_LOST || A->lost_why != LOST_SNAP; }

void art_draw_gear(int i) {
    Angler* A = &g_ang[i];
    if (!A->active) return;
    V3 b = rod_butt(i), d = rod_dir(i);
    float pitch = asinf(clampf(d.y, -1, 1)), yaw = atan2f(d.x, d.z);
    Mtx m;
    mtx_trs_local(m, v3_sub(b, v3_scale(d, 0.18f)), v3(PI_F * 0.5f - pitch, yaw, 0), v3(1, 1, 1));
    gfx_draw(s_rod_grip, m, WHITE);
    V3 r = reel_at(i);
    gfx_gloss(0.6f);
    mtx_trs_local(m, r, v3(PI_F * 0.5f - pitch, yaw, 0), v3(1, 1, 1));
    gfx_draw(s_reel, m, WHITE);
    mtx_trs_local(m, r, v3(A->crank - pitch, yaw, 0), v3(1, 1, 1));
    gfx_draw(s_crank, m, WHITE);
    gfx_gloss(0);
    if (gfx_in_shadow_pass()) return;
    const V3 bow[3] = {b, v3_add(b, v3_scale(d, ROD_LEN * 0.55f)), rod_tip(i)};
    V3 pts[ROD_N];
    GXColor cols[ROD_N];
    for (int k = 0; k < ROD_N; k++) {
        float u = k / (float)(ROD_N - 1);
        pts[k] = rod_point(bow, u);
        cols[k] = color_lerp(rgb(104, 92, 96), rgb(150, 128, 112), u);
    }
    // whippings in the angler's color near the tip, so each rod can be told apart
    cols[ROD_N - 1] = rgb(244, 240, 230);
    cols[ROD_N - 2] = cols[ROD_N - 3] = PLAYER_COLORS[i];
    gfx_blend(BLEND_ALPHA);
    ribbon(&s_tx_rod, pts, cols, ROD_N, 0.040f, 0.012f, 2.6f);
    // guides under the blank carry the line from the reel to the tip
    V3 path[LINE_N + GUIDES + 1];
    int n = 0;
    V3 under = v3_norm(v3_sub(r, v3_add(b, v3_scale(d, 0.10f))));
    path[n++] = v3_add(r, v3_scale(d, 0.05f));
    gfx_quads_begin(&g_tx_ring, GUIDES);
    for (int k = 0; k < GUIDES; k++) {
        static const float AT[GUIDES] = {0.24f, 0.42f, 0.59f, 0.75f, 0.89f};
        float s = lerpf(0.040f, 0.018f, k / (float)(GUIDES - 1));
        V3 g = v3_add(rod_point(bow, AT[k]), v3_scale(under, s * 0.86f + 0.006f));
        gfx_quad(g, s * 2, s * 2, 0, rgba(206, 208, 212, 255));
        path[n++] = g;
    }
    gfx_quads_end();
    if (!has_line(A)) {
        gfx_blend(BLEND_OFF);
        return;
    }
    V3 tip = pts[ROD_N - 1], end = line_end(A), entry = end;
    bool sunk = (A->st == A_FIGHT || A->st == A_WAIT) && end.y < water_height(end.x, end.z) - 0.03f;
    if (sunk) entry = line_entry(tip, end);
    // it hangs in a light curve when nothing pulls on it and draws straight under load
    float slack = A->st == A_FIGHT ? (1.0f - saturate(A->tension * 2.2f)) * 0.4f : A->st == A_FLIGHT ? 0.22f : A->st == A_WAIT ? 0.13f : 0.03f;
    float span = v3_dist(tip, entry), hum = A->st == A_FIGHT ? maxf(0, A->tension - 0.85f) * 0.06f : 0;
    for (int k = 0; k < LINE_N; k++) {
        float u = k / (float)(LINE_N - 1);
        V3 q = v3_lerp(tip, entry, u);
        q.y -= slack * span * 0.12f * 4 * u * (1 - u);
        float j = hum * sinf(g_time * 90 + u * 40);
        q.x += j;
        q.y += j;
        float s = water_height(q.x, q.z) + 0.008f;
        if (u > 0.4f && A->st != A_LAND && A->st != A_SHOW && q.z > RAIL_Z + 0.5f) q.y = maxf(q.y, s);
        path[n++] = q;
    }
    GXColor lc[LINE_N + GUIDES + 1];
    // the last of the load shows in the line before it goes
    GXColor c = color_lerp(rgba(244, 248, 250, 210), rgba(255, 120, 96, 240), A->st == A_FIGHT ? smoothstep(0.78f, 1.0f, A->tension) : 0);
    // faint along the rod, where it runs close to the eye
    for (int k = 0; k < n; k++) lc[k] = k <= GUIDES ? rgba(c.r, c.g, c.b, 90) : c;
    gfx_depth(true, false);
    ribbon(&s_tx_line, path, lc, n, 0.010f, 0.010f, 2.1f);
    if (sunk) {
        V3 u2[2] = {entry, end};
        GXColor uc[2] = {rgba(214, 236, 246, 120), rgba(214, 236, 246, 50)};
        ribbon(&s_tx_line, u2, uc, 2, 0.010f, 0.010f, 2.2f);
    }
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

void art_draw_float(int i) {
    const Angler* A = &g_ang[i];
    if (!has_line(A)) return;
    V3 p = A->lure;
    float tilt = 0, lean = 0;
    if (A->st == A_WAIT) tilt = clampf(-A->dip_v * 0.3f, -0.6f, 0.6f);
    else if (A->st == A_FIGHT) {
        // towed along where the line goes into the water
        p = line_entry(rod_tip(i), line_end(A));
        p.y -= 0.10f;
        lean = 0.5f;
    } else if (A->st == A_LAND) {
        V3 e = line_end(A);
        p = v3_add(e, v3_scale(v3_norm(v3_sub(rod_tip(i), e)), 0.4f));
    }
    // life size on the rod, drawn up as it gets further out so it still reads from the pier
    float s = lerpf(0.75f, 2.0f, smoothstep(1.5f, 9.0f, p.z - RAIL_Z)) * saturate(A->st == A_READY ? A->tie_t * 5 : 1);
    Mtx m;
    mtx_trs_local(m, p, v3(tilt - lean, 0, tilt * 0.6f), v3(s, s, s));
    gfx_gloss(0.5f);
    gfx_draw(s_float, m, WHITE);
    gfx_draw(s_float_cap, m, PLAYER_COLORS[i]);
    gfx_gloss(0);
}

// ---------------------------------------------------------------- props, gulls, boat

static V3 box_pos(int i) { return v3(g_ang[i].at.x + ((i & 1) ? 0.7f : -0.75f), DECK_Y, g_ang[i].at.z - 0.75f - 0.12f * (i & 2)); }
V3 bucket_pos(int i) { return v3(g_ang[i].at.x + ((i & 1) ? -0.62f : 0.66f), DECK_Y, g_ang[i].at.z - 0.4f); }

void art_draw_held(void) {
    for (int i = 0; i < g_nang; i++) {
        Angler* A = &g_ang[i];
        if ((A->st != A_LAND && A->st != A_SHOW) || A->fish < 0) continue;
        Fish* f = &g_fish[A->fish];
        float len = held_len(f->len), yaw = f->yaw, pitch = 0;
        V3 p = f->p;
        if (A->st == A_LAND) {
            // it hangs by the mouth until the hands take it
            float u = saturate(A->land_t / LAND_TIME);
            len = lerpf(swim_len(f->len), len, u);
            pitch = -1.3f * smoothstep(0, 0.2f, u) * (1.0f - smoothstep(0.65f, 1.0f, u));
        } else {
            float toss = saturate((A->st_t - show_len(f->sp) + SHOW_TOSS) / SHOW_TOSS), hy;
            V3 hp;
            if (toss < 1 && in_hands(i, f->sp, len, &hp, &hy)) {
                // taken over from the swing in, let go again on the way to the bucket
                float k = smoothstep(0, 0.12f, A->st_t) * (1.0f - smoothstep(0, 0.5f, toss));
                p = v3_lerp(p, hp, k);
                yaw += wrap_pi(hy - yaw) * k;
            }
            pitch = 1.35f * smoothstep(0, 0.7f, toss);
            len *= lerpf(1.0f, minf(1.0f, 0.45f / len), toss);
        }
        draw_fish_hi(f, i, p, yaw, pitch, A->st == A_SHOW ? 0.06f * sinf(A->st_t * 9) : 0, len);
    }
}

// test-only: every species side by side for a close look at the models
void art_draw_gallery(int page) {
    const Camera* cam = gfx_current_camera();
    V3 f = v3_norm(v3_sub(cam->target, cam->eye));
    V3 r = v3_norm(v3_cross(f, v3(0, 1, 0)));
    V3 u = v3_cross(r, f);
    int per = 8;
    for (int k = 0; k < per; k++) {
        int sp = page * per + k;
        if (sp >= N_SPECIES) break;
        const Species* s = &SPECIES[sp];
        float len = held_len((s->len_min + s->len_max) * 0.5f);
        float scale = minf(1.0f, 1.1f / len);
        int col = k % 4, row = k / 4;
        V3 p = v3_add(cam->eye, v3_scale(f, 4.2f));
        p = v3_add(p, v3_scale(r, (col - 1.5f) * 1.2f));
        p = v3_add(p, v3_scale(u, (0.5f - row) * 0.8f + 0.9f));
        Mtx m;
        mtx_trs_local(m, p, v3(0.15f, atan2f(r.x, r.z) + PI_F, 0), v3(len * scale, len * scale, len * scale));
        gfx_gloss(sp_junk(sp) ? 0.25f : 0.75f);
        gfx_draw(s_hi[sp], m, WHITE);
        gfx_gloss(0);
    }
}

void art_draw_trophies(float t) {
    for (int i = 0; i < g_nang; i++) {
        Angler* A = &g_ang[i];
        if (A->best_sp < 0) continue;
        Fish f;
        memset(&f, 0, sizeof f);
        f.sp = (u8)A->best_sp;
        f.sway = t * 5.0f + i;
        f.sway_amp = 0.2f;
        V3 p;
        float yaw, len = held_len(A->best_len10 * 0.1f);
        // a ray on its edge hides the face from this low camera: spread it across the chest, nose up
        float up = SPECIES[A->best_sp].shape == SH_RAY ? PI_F * 0.5f : 0;
        if (in_hands(i, A->best_sp, len, &p, &yaw)) draw_fish_hi(&f, i, p, yaw + up, -up, 0.05f * sinf(t * 3 + i) - up, len);
    }
}

void art_draw_props(void) {
    for (int i = 0; i < g_nang; i++) {
        if (!g_ang[i].active) continue;
        Mtx m;
        // not everyone brought a tackle box
        if (i != 1) {
            mtx_trs(m, box_pos(i), 0.35f * (i & 1 ? 1 : -1) + 0.2f * i, v3(0.72f, 0.72f, 0.72f));
            gfx_draw(s_box, m, i == 2 ? rgb(230, 150, 110) : WHITE);
            gfx_shadow_blob(box_pos(i), 0.34f, 0.45f);
        }
        V3 bp = bucket_pos(i);
        gfx_shadow_blob(bp, 0.2f, 0.5f);
        mtx_trs(m, bp, 0.3f * i, v3(0.7f, 0.7f, 0.7f));
        gfx_gloss(0.35f);
        gfx_draw(s_bucket, m, WHITE);
        gfx_gloss(0);
        int tails = g_ang[i].bucket < 3 ? g_ang[i].bucket : 3;
        for (int k = 0; k < tails; k++) {
            float a = k * 2.1f + i;
            mtx_trs_local(m, v3(bp.x + cosf(a) * 0.06f, bp.y + 0.17f, bp.z + sinf(a) * 0.06f), v3(0.22f * cosf(a * 3), a, 0.2f), v3(0.8f, 0.8f, 0.8f));
            gfx_draw(s_tail, m, hexa(SPECIES[g_ang[i].tail[k]].side));
        }
    }
}


static bool gull_stands(const Gull* G) { return G->mode == GULL_PERCH || (G->mode == GULL_SCRAPS && G->t > GULL_HOP && G->t < GULL_HOP + GULL_STAY); }

void art_draw_gulls(void) {
    for (int g = 0; g < MAX_GULLS; g++) {
        const Gull* G = &s_gull[g];
        bool stands = gull_stands(G);
        // on the deck it dips for what it came for
        float dip = stands && G->mode == GULL_SCRAPS ? 0.75f * maxf(0, sinf((G->t - GULL_HOP) * 6.5f)) : 0;
        Mtx m;
        mtx_trs_local(m, G->p, v3(stands ? dip - 0.18f : 0.05f, G->yaw, G->roll), v3(1.05f, 1.05f, 1.05f));
        gfx_draw(s_gull_body, m, WHITE);
        if (stands) {
            gfx_draw(s_gull_stand, m, WHITE);
            continue;
        }
        // the wrist trails the shoulder, so the wing rolls through the beat; gliding, it holds a shallow m
        float up = 0.16f + 0.62f * G->beat * sinf(G->flap), wrist = -0.24f + 0.55f * G->beat * sinf(G->flap - 1.0f);
        for (int k = 0; k < 2; k++) {
            // the left wing is the right one mirrored: winding flips with it
            float sx = k ? -1.0f : 1.0f;
            Mtx in, out, w;
            mtx_trs_local(in, v3(sx * 0.055f, 0.045f, 0.0f), v3(0, 0, sx * up), v3(sx, 1, 1));
            mtx_mul(w, m, in);
            gfx_cull(k ? GX_CULL_FRONT : GX_CULL_BACK);
            gfx_draw(s_gull_wing[0], w, WHITE);
            mtx_trs_local(out, v3(0.30f, 0, 0), v3(0, 0, wrist), v3(1, 1, 1));
            mtx_mul(in, w, out);
            gfx_draw(s_gull_wing[1], in, WHITE);
        }
        gfx_cull(GX_CULL_BACK);
    }
}

void art_scrap(int i) {
    // the nearest perched gull hops over for a look
    int best = -1;
    float bd = 99;
    for (int g = 0; g < MAX_GULLS; g++) {
        float d = v3_dist_xz(s_gull[g].p, g_ang[i].at);
        if (s_gull[g].mode == GULL_PERCH && d < bd) {
            bd = d;
            best = g;
        }
    }
    if (best < 0) return;
    Gull* G = &s_gull[best];
    G->mode = GULL_SCRAPS;
    G->t = 0;
    G->face = 0;
    // an open patch of deck between two anglers and behind their gear
    G->to = v3(g_ang[i].at.x + (g_ang[i].at.x < PIER_CX ? -1.38f : 1.38f), DECK_Y + 0.225f, g_ang[i].at.z - 1.05f);
    sfx_play(SFX_GULL, 0.5f, 1.0f + rng_f(&s_arng) * 0.2f, pan_of(G->p.x));
}

void art_update(void) {
    for (int g = 0; g < MAX_GULLS; g++) {
        Gull* G = &s_gull[g];
        G->t += DT;
        if (G->mode == GULL_SOAR) {
            // circling over the water; a gull knows where the big fish and the bait balls are
            if (fmodf(G->t, 4.0f) < DT) {
                float best = 0;
                s_gull_over = v3(76.0f, 0, 62.0f);
                for (int i = 0; i < MAX_FISH; i++) {
                    Fish* f = &g_fish[i];
                    if (!f->live || f->state == F_HOOKED || f->state == F_LANDED) continue;
                    const Species* s = &SPECIES[f->sp];
                    float k = (s->rarity == RAR_RARE || s->rarity == RAR_LEGEND ? 2.0f : 0) + (s->chase > 0.8f && s->power > 0.8f ? 1.0f : 0);
                    if (k > best) {
                        best = k;
                        s_gull_over = v3(f->p.x, 0, f->p.z);
                    }
                }
            }
            float r = 3.5f + 1.5f * sinf(G->t * 0.2f);
            V3 c = v3(s_gull_over.x, 5.5f + 0.8f * sinf(G->t * 0.5f), s_gull_over.z);
            if (g_frenzy) c = v3(78.0f, 4.0f + 1.5f * sinf(G->t * 1.3f), 58.0f);
            V3 target = v3(c.x + cosf(G->t * 0.35f) * r, c.y, c.z + sinf(G->t * 0.35f) * r * 0.6f);
            V3 d = v3_sub(target, G->p);
            G->p = v3_add(G->p, v3_scale(d, 1.0f - expf(-1.2f * DT)));
            float was = G->yaw;
            G->yaw = approach_angle(G->yaw, atan2f(d.x, d.z), 3.0f);
            // banks into its turns
            G->roll = approach(G->roll, clampf(-wrap_pi(G->yaw - was) * 28.0f, -0.6f, 0.6f), 3.0f);
            bool beats = fmodf(G->t, 5.0f) < 1.3f;
            G->beat = approach(G->beat, beats ? 1.0f : 0.06f, 4.0f);
            G->flap += DT * (beats ? 11.0f : 2.0f);
            if (fmodf(G->t, 9.3f) < DT && rng_f(&s_arng) < 0.5f) sfx_play(SFX_GULL, 0.25f, 1.0f + rng_f(&s_arng) * 0.2f, pan_of(G->p.x));
        } else if (G->mode == GULL_SCRAPS) {
            // up off its post, over everyone's gear and down for the scraps, then home the same way
            float back = G->t - GULL_HOP - GULL_STAY, u = back > 0 ? 1.0f - back / GULL_HOP : G->t / GULL_HOP;
            V3 home = GULL_POST[g], over = v3(lerpf(home.x, G->to.x, 0.45f), DECK_Y + 3.6f, 43.0f);
            if (u <= 0) {
                G->p = home;
                G->mode = GULL_PERCH;
                G->face = G->yaw;
            } else if (u < 1) {
                float e = smoothstep(0, 1, u);
                V3 q = v3_lerp(v3_lerp(home, over, e), v3_lerp(over, G->to, e), e), d = v3_sub(q, G->p);
                if (v3_dist_xz(q, G->p) > 0.002f) G->yaw = approach_angle(G->yaw, atan2f(d.x, d.z), 10.0f);
                G->p = q;
                G->beat = approach(G->beat, 1, 14);
                G->flap += DT * 15;
            } else {
                G->p = G->to;
                G->beat = 0;
                if (fmodf(G->t, 0.8f) < DT) G->face = G->yaw + rng_range(&s_arng, -0.5f, 0.5f);
                G->yaw = approach_angle(G->yaw, G->face, 6.0f);
            }
        } else {
            // perched: the odd shuffle round
            if (fmodf(G->t, 3.7f) < DT) G->face = G->yaw + rng_range(&s_arng, -0.5f, 0.5f);
            G->yaw = approach_angle(G->yaw, G->face, 6.0f);
        }
    }
    // the boat crosses the horizon once
    if (g_time > s_boat_t0 && s_boat_x > -60) {
        s_boat_x -= 4.2f * DT;
        if (fmodf(g_time, 0.4f) < DT) ring_add(v3(s_boat_x + 3.0f, 0, 128.0f), 2.2f, 2.5f, 0.4f, 1);
    }
}

void art_draw_boat(void) {
    if (s_boat_x > 240 || s_boat_x < -55) return;
    Mtx m;
    V3 p = v3(s_boat_x, 0.05f * sinf(g_time * 1.4f), 128.0f);
    mtx_trs_euler(m, p, v3(0.03f * sinf(g_time * 1.1f), -PI_F * 0.5f, 0.04f * sinf(g_time * 0.9f)), v3(1, 1, 1));
    gfx_draw(s_boat, m, WHITE);
}
