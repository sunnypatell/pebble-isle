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

static Mesh *s_float, *s_reel, *s_box, *s_bucket, *s_tail, *s_gull_body, *s_gull_wing, *s_boat, *s_rod_grip;

typedef struct { V3 p, v; float yaw, flap, t, perch_t; int mode, perch; V3 to; } Gull;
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
        float er = sh->eye * (sp->shape == SH_GROUPER || sp->shape == SH_PUFFER ? 1.0f : 1.0f);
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
    Mesh* m = mb_end(0);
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

static void build_props(void) {
    Mtx m;
    // float: a slim two-tone bobber with an antenna (white body, coloured top added by tint pass)
    mb_begin(0);
    mtx_trs_local(m, v3(0, 0, 0), v3(0, 0, 0), v3(0.075f, 0.11f, 0.075f));
    mb_sphere(m, 10, 6, rgb(250, 250, 246));
    mtx_trs_local(m, v3(0, 0.06f, 0), v3(0, 0, 0), v3(0.012f, 0.2f, 0.012f));
    mb_cylinder(m, 6, true, rgb(250, 250, 246));
    s_float = mb_end(0);
    // reel: a drum with a crank
    mb_begin(0);
    mtx_trs_local(m, v3(-0.05f, 0, 0), v3(0, 0, PI_F * 0.5f), v3(0.065f, 0.1f, 0.065f));
    mb_cylinder(m, 12, true, rgb(70, 74, 82));
    mtx_trs_local(m, v3(-0.03f, 0, 0), v3(0, 0, PI_F * 0.5f), v3(0.07f, 0.03f, 0.07f));
    mb_cylinder(m, 12, true, rgb(196, 160, 90));
    mtx_trs_local(m, v3(0.06f, 0.0f, 0.0f), v3(0, 0, 0), v3(0.012f, 0.07f, 0.012f));
    mb_box(m, rgb(60, 60, 64));
    mtx_trs_local(m, v3(0.07f, 0.035f, 0.0f), v3(0, 0, PI_F * 0.5f), v3(0.012f, 0.03f, 0.012f));
    mb_cylinder(m, 6, true, rgb(30, 30, 34));
    s_reel = mb_end(0);
    mb_begin(0);
    mtx_trs_local(m, v3(0, 0, 0), v3(0, 0, 0), v3(0.026f, 0.38f, 0.026f));
    mb_cylinder(m, 8, true, rgb(176, 136, 92));
    s_rod_grip = mb_end(0);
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
    s_box = mb_end(0);
    // bucket: galvanised with a rim, a handle and water inside
    mb_begin(0);
    mtx_trs_local(m, v3(0, 0, 0), v3(0, 0, 0), v3(0.2f, 0.36f, 0.2f));
    mb_cylinder(m, 14, true, rgb(160, 166, 170));
    mtx_trs_local(m, v3(0, 0.34f, 0), v3(0, 0, 0), v3(0.215f, 0.035f, 0.215f));
    mb_cylinder(m, 14, true, rgb(186, 190, 194));
    mtx_trs_local(m, v3(0, 0.3f, 0), v3(0, 0, 0), v3(0.19f, 0.01f, 0.19f));
    mb_disc(m, 14, rgb(70, 110, 120));
    mtx_trs_local(m, v3(0, 0.36f, 0), v3(PI_F * 0.5f, 0, 0), v3(1, 1, 1));
    mb_torus(m, 0.2f, 0.008f, 14, 4, rgb(90, 92, 96));
    s_bucket = mb_end(0);
    // a fish tail poking out of the bucket
    mb_begin(0);
    mtx_trs_local(m, v3(0, 0.06f, 0), v3(0, 0, 0), v3(0.03f, 0.12f, 0.07f));
    mb_sphere(m, 6, 4, rgb(190, 196, 200));
    mtx_trs_local(m, v3(0, 0.2f, 0), v3(0, 0, 0), v3(0.01f, 0.06f, 0.09f));
    mb_box(m, rgb(150, 156, 160));
    s_tail = mb_end(0);
    // gull: white body, grey mantle, black-tipped wings, yellow bill
    mb_begin(0);
    mtx_trs_local(m, v3(0, 0, 0), v3(0, 0, 0), v3(0.11f, 0.11f, 0.24f));
    mb_sphere(m, 10, 6, rgb(246, 246, 244));
    mtx_trs_local(m, v3(0, 0.05f, -0.03f), v3(0, 0, 0), v3(0.1f, 0.06f, 0.2f));
    mb_sphere(m, 10, 5, rgb(176, 184, 194));
    mtx_trs_local(m, v3(0, 0.1f, 0.19f), v3(0, 0, 0), v3(0.07f, 0.07f, 0.08f));
    mb_sphere(m, 8, 5, rgb(248, 248, 246));
    mtx_trs_local(m, v3(0, 0.09f, 0.27f), v3(PI_F * 0.5f, 0, 0), v3(0.018f, 0.08f, 0.014f));
    mb_cone(m, 6, false, rgb(240, 196, 60));
    mtx_trs_local(m, v3(0, 0.0f, -0.28f), v3(0, 0, 0), v3(0.07f, 0.02f, 0.1f));
    mb_box(m, rgb(40, 40, 44));
    for (int k = -1; k <= 1; k += 2) {
        mtx_trs_local(m, v3(k * 0.035f, 0.13f, 0.235f), v3(0, 0, 0), v3(0.012f, 0.012f, 0.012f));
        mb_sphere(m, 4, 3, rgb(20, 20, 20));
        mtx_trs_local(m, v3(k * 0.04f, -0.2f, 0.0f), v3(0, 0, 0), v3(0.012f, 0.12f, 0.012f));
        mb_cylinder(m, 4, false, rgb(220, 160, 90));
    }
    s_gull_body = mb_end(0);
    // one wing, root at the origin, spanning +x
    mb_begin(0);
    {
        V3 a = v3(0, 0, 0.08f), b = v3(0, 0, -0.08f), c = v3(0.32f, 0.01f, -0.06f), d = v3(0.32f, 0.01f, 0.06f);
        V3 e = v3(0.55f, 0.0f, -0.1f), f = v3(0.5f, 0.0f, 0.0f);
        GXColor g1 = rgb(178, 186, 196), g2 = rgb(30, 30, 34);
        u16 ia = mb_vert(a, v3(0, 1, 0), g1), ib = mb_vert(b, v3(0, 1, 0), g1), ic = mb_vert(c, v3(0, 1, 0), g1), id = mb_vert(d, v3(0, 1, 0), g1);
        u16 ie = mb_vert(e, v3(0, 1, 0), g2), iff = mb_vert(f, v3(0, 1, 0), g2);
        mb_quad(ia, id, ic, ib);
        mb_quad(id, iff, ie, ic);
        u16 ja = mb_vert(a, v3(0, -1, 0), rgb(232, 234, 236)), jb = mb_vert(b, v3(0, -1, 0), rgb(232, 234, 236)), jc = mb_vert(c, v3(0, -1, 0), rgb(232, 234, 236)),
            jd = mb_vert(d, v3(0, -1, 0), rgb(232, 234, 236));
        u16 je = mb_vert(e, v3(0, -1, 0), g2), jf = mb_vert(f, v3(0, -1, 0), g2);
        mb_quad(ja, jb, jc, jd);
        mb_quad(jd, jc, je, jf);
    }
    s_gull_wing = mb_end(0);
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
    s_boat = mb_end(0);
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
    s_arng.s = 0x9e11;
    memset(s_gull, 0, sizeof s_gull);
    // two gulls on posts, one on the old jetty, one aloft
    static const float perch[MAX_GULLS][3] = {{69.12f, 2.47f, 45.88f}, {82.88f, 2.47f, 45.88f}, {87.6f, 1.2f, 49.4f}, {80.0f, 6.0f, 60.0f}};
    for (int g = 0; g < MAX_GULLS; g++) {
        s_gull[g].p = v3(perch[g][0], perch[g][1], perch[g][2]);
        s_gull[g].perch = g;
        s_gull[g].mode = g == 3 ? 1 : 0;
        s_gull[g].yaw = g == 0 ? 0.6f : g == 1 ? -0.5f : 2.6f;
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
    Mesh** ms[] = {&s_float, &s_reel, &s_box, &s_bucket, &s_tail, &s_gull_body, &s_gull_wing, &s_boat, &s_rod_grip};
    for (int k = 0; k < ARRAY_LEN(ms); k++) {
        mesh_free(*ms[k]);
        *ms[k] = NULL;
    }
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

// a landed fish held up by angler i (or tossed into the bucket)
static void draw_fish_hi(const Fish* f, int slot, V3 p, float yaw, float roll) {
    if (slot < 0 || slot >= MAX_ANGLERS) return;
    Mesh* base = s_hi[f->sp];
    deform(base, &s_hi_b[f->sp], s_inst_hi[slot], f->sp, f->sway, f->sway_amp);
    DCFlushRange(s_inst_hi[slot], base->nverts * 12);
    GX_InvVtxCache();
    s_tmp = *base;
    s_tmp.pos = s_inst_hi[slot];
    Mtx m;
    float len = held_len(f->len);
    if (SPECIES[f->sp].shape == SH_RAY) len *= 0.8f;
    // flatfish and rays are held up showing their backs
    if (SPECIES[f->sp].shape == SH_RAY || SPECIES[f->sp].shape == SH_FLAT) roll += PI_F * 0.5f;
    fish_mtx(m, p, yaw, 0, roll, len);
    gfx_gloss(sp_junk(f->sp) ? 0.25f : 0.75f);
    gfx_draw(&s_tmp, m, WHITE);
    gfx_gloss(0);
}

static int s_fish_shadow_slot[MAX_ANGLERS];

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
    (void)s_fish_shadow_slot;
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

static float px_size(V3 p) {
    const Camera* cam = gfx_current_camera();
    float d = v3_dist(p, cam->eye);
    float vx, vy, vw, vh;
    gfx_viewport_get(&vx, &vy, &vw, &vh);
    return d * 2.0f * tanf(cam->fovy * PI_F / 360.0f) / maxf(vh, 1.0f);
}

// a camera-facing ribbon through a polyline
static void ribbon(const V3* pts, int n, float w_world0, float w_world1, float min_px, GXColor c0, GXColor c1) {
    const Camera* cam = gfx_current_camera();
    gfx_cull(GX_CULL_NONE);
    dd_begin(&g_tex_white, GX_TRIANGLESTRIP, n * 2);
    for (int k = 0; k < n; k++) {
        V3 a = pts[k > 0 ? k - 1 : 0], b = pts[k < n - 1 ? k + 1 : n - 1];
        V3 t = v3_norm(v3_sub(b, a));
        V3 v = v3_norm(v3_sub(pts[k], cam->eye));
        V3 s = v3_norm(v3_cross(t, v));
        float u = k / (float)(n - 1);
        float w = maxf(lerpf(w_world0, w_world1, u), min_px * px_size(pts[k])) * 0.5f;
        GXColor c = color_lerp(c0, c1, u);
        dd_v(v3_add(pts[k], v3_scale(s, w)), c, 0, u);
        dd_v(v3_sub(pts[k], v3_scale(s, w)), c, 1, u);
    }
    dd_end();
    gfx_cull(GX_CULL_BACK);
}

static void rod_curve(int i, V3* pts, int n) {
    Angler* A = &g_ang[i];
    V3 b = rod_butt(i), t = rod_tip(i);
    // the blank bows: the middle sags toward the load
    V3 mid = v3_lerp(b, t, 0.5f);
    V3 load = A->st == A_FIGHT || A->st == A_WAIT ? v3_norm(v3_sub(A->lure, t)) : v3(0, -1, 0);
    V3 axis = v3_norm(v3_sub(t, b));
    V3 perp = v3_norm(v3_sub(load, v3_scale(axis, v3_dot(load, axis))));
    V3 ctrl = v3_add(mid, v3_scale(perp, ROD_LEN * (0.04f + 0.16f * A->bend)));
    for (int k = 0; k < n; k++) {
        float u = k / (float)(n - 1);
        V3 p0 = v3_lerp(b, ctrl, u), p1 = v3_lerp(ctrl, t, u);
        pts[k] = v3_lerp(p0, p1, u);
    }
}

void art_draw_gear(int i) {
    Angler* A = &g_ang[i];
    if (!A->active) return;
    // both hands are on the fish while it is shown off; the rod rests against the rail
    if (A->st == A_SHOW) {
        if (gfx_in_shadow_pass()) return;
        V3 pts[2] = {v3(A->at.x + 0.42f, DECK_Y + 0.03f, A->at.z + 0.18f), v3(A->at.x + 0.62f, DECK_Y + ROD_LEN * 0.9f, A->at.z + 1.25f)};
        ribbon(pts, 2, 0.034f, 0.009f, 1.6f, rgb(36, 34, 38), rgb(70, 60, 54));
        return;
    }
    V3 pts[24];
    rod_curve(i, pts, 12);
    V3 b = rod_butt(i), tip = rod_tip(i);
    // grip and reel at the butt
    V3 axis = v3_norm(v3_sub(pts[2], pts[0]));
    float pitch = asinf(clampf(axis.y, -1, 1)), yaw = atan2f(axis.x, axis.z);
    Mtx m;
    mtx_trs_local(m, v3_sub(b, v3_scale(axis, 0.18f)), v3(PI_F * 0.5f - pitch, yaw, 0), v3(1, 1, 1));
    gfx_draw(s_rod_grip, m, WHITE);
    mtx_trs_local(m, v3_add(b, v3_scale(axis, 0.02f)), v3(0, yaw, 0), v3(1, 1, 1));
    m[1][3] -= 0.07f;
    gfx_gloss(0.6f);
    gfx_draw(s_reel, m, WHITE);
    gfx_gloss(0);
    if (gfx_in_shadow_pass()) return;
    ribbon(pts, 12, 0.034f, 0.009f, 1.6f, rgb(36, 34, 38), rgb(70, 60, 54));
    // the line: sags when slack, straight under load
    bool out = A->st == A_FLIGHT || A->st == A_WAIT || A->st == A_FIGHT || A->st == A_RETRIEVE || A->st == A_LAND;
    if (!out) return;
    V3 end = A->lure;
    V3 entry = end;
    bool under = end.y < -0.05f && A->st == A_FIGHT;
    if (under) {
        // the line enters the water short of the fish
        float k = saturate(0.05f / maxf(0.05f, tip.y - end.y)) ;
        entry = v3_lerp(end, tip, k);
        entry = v3(end.x + (tip.x - end.x) * 0.06f, water_height(end.x, end.z), end.z + (tip.z - end.z) * 0.06f);
    }
    float slack = A->st == A_FIGHT ? (1.0f - saturate(A->tension * 2.2f)) * 0.9f : A->st == A_FLIGHT ? 0.2f : 0.55f;
    float span = v3_dist(tip, entry);
    int n = 18;
    for (int k = 0; k < n; k++) {
        float u = k / (float)(n - 1);
        V3 p = v3_lerp(tip, entry, u);
        p.y -= slack * span * 0.12f * 4 * u * (1 - u);
        if (A->st == A_FIGHT && A->tension > 0.85f) {
            float j = (A->tension - 0.85f) * 0.06f * sinf(g_time * 90 + u * 40);
            p.x += j;
            p.y += j;
        }
        if (p.y < water_height(p.x, p.z) && u > 0.5f) p.y = water_height(p.x, p.z) + 0.005f;
        pts[k] = p;
    }
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    GXColor lc = A->st == A_FIGHT && A->tension > 0.85f ? rgba(255, 200, 190, 230) : rgba(245, 248, 250, 200);
    ribbon(pts, n, 0.006f, 0.006f, 1.25f, lc, lc);
    if (under) {
        V3 u2[2] = {entry, end};
        ribbon(u2, 2, 0.006f, 0.006f, 1.0f, rgba(220, 240, 250, 110), rgba(220, 240, 250, 40));
    }
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

void art_draw_float(int i) {
    Angler* A = &g_ang[i];
    if (!(A->st == A_WAIT || A->st == A_FLIGHT || A->st == A_RETRIEVE)) return;
    V3 p = A->lure;
    float tilt = A->st == A_WAIT ? clampf(-A->dip_v * 0.08f, -0.5f, 0.5f) : 0;
    Mtx m;
    float s = 2.0f;
    mtx_trs_local(m, v3(p.x, p.y + 0.02f, p.z), v3(tilt, 0, tilt * 0.6f), v3(s, s, s));
    gfx_gloss(0.5f);
    gfx_draw(s_float, m, WHITE);
    // the top half in the angler's colour
    Mtx t;
    mtx_trs_local(t, v3(p.x, p.y + 0.06f * s, p.z), v3(tilt, 0, tilt * 0.6f), v3(s * 1.03f, s * 0.62f, s * 1.03f));
    gfx_draw(s_float, t, PLAYER_COLORS[i]);
    gfx_gloss(0);
}

// ---------------------------------------------------------------- props, gulls, boat

static V3 box_pos(int i) { return v3(g_ang[i].at.x + ((i & 1) ? 0.7f : -0.75f), DECK_Y, g_ang[i].at.z - 0.75f - 0.12f * (i & 2)); }
static V3 bucket_pos(int i) { return v3(g_ang[i].at.x + ((i & 1) ? -0.62f : 0.66f), DECK_Y, g_ang[i].at.z - 0.4f); }

void art_draw_held(void) {
    for (int i = 0; i < g_nang; i++) {
        Angler* A = &g_ang[i];
        if ((A->st == A_LAND || A->st == A_SHOW) && A->fish >= 0) {
            Fish* f = &g_fish[A->fish];
            float roll = A->st == A_SHOW ? 0.1f * sinf(A->st_t * 7) : 0;
            draw_fish_hi(f, i, f->p, f->yaw, roll);
        }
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
        f.len = A->best_len10 * 0.1f;
        f.sway = t * 5.0f + i;
        f.sway_amp = 0.25f;
        float h = peb_height(peb_of(i)) * PEB_SCALE;
        // held up over the head, side on to the camera out on the water
        V3 p = v3(A->at.x, DECK_Y + h * 0.99f + 0.03f * sinf(t * 7 + i), A->at.z + 0.1f);
        draw_fish_hi(&f, i, p, PI_F * 0.5f, 0.08f * sinf(t * 3 + i));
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
            mtx_trs(m, v3(bp.x + cosf(a) * 0.05f, bp.y + 0.17f, bp.z + sinf(a) * 0.05f), a, v3(0.7f, 0.7f, 0.7f));
            gfx_draw(s_tail, m, WHITE);
        }
    }
}


void art_draw_gulls(void) {
    for (int g = 0; g < MAX_GULLS; g++) {
        Gull* G = &s_gull[g];
        Mtx m;
        mtx_trs(m, G->p, G->yaw, v3(1.1f, 1.1f, 1.1f));
        gfx_draw(s_gull_body, m, WHITE);
        bool perched = G->mode == 0 || (G->mode == 2 && G->t > 1.2f && G->t < 3.4f);
        float flap = sinf(G->flap) * 0.75f;
        gfx_cull(GX_CULL_NONE);
        for (int k = -1; k <= 1; k += 2) {
            Mtx l, r;
            if (perched) mtx_trs_local(l, v3(k * 0.075f, 0.05f, -0.02f), v3(0, k < 0 ? PI_F + 1.35f : -1.35f, 0.2f), v3(0.55f, 1, 0.8f));
            else mtx_trs_local(l, v3(k * 0.07f, 0.06f, 0.02f), v3(0, k < 0 ? PI_F : 0, flap), v3(1, 1, 1));
            mtx_mul(r, m, l);
            gfx_draw(s_gull_wing, r, WHITE);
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
        if (s_gull[g].mode == 0 && d < bd) {
            bd = d;
            best = g;
        }
    }
    if (best < 0) return;
    Gull* G = &s_gull[best];
    G->mode = 2;
    G->t = 0;
    G->to = v3(g_ang[i].at.x + 0.9f, DECK_Y + 0.22f, g_ang[i].at.z - 1.2f);
    sfx_play(SFX_GULL, 0.5f, 1.0f + rng_f(&s_arng) * 0.2f, pan_of(G->p.x));
}

float art_boat_x(void) { return s_boat_x; }

void art_update(void) {
    for (int g = 0; g < MAX_GULLS; g++) {
        Gull* G = &s_gull[g];
        G->t += DT;
        if (G->mode == 1) {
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
            G->yaw = approach_angle(G->yaw, atan2f(d.x, d.z), 3.0f);
            G->flap += DT * (fmodf(G->t, 5.0f) < 1.3f ? 11.0f : 1.5f);
            if (fmodf(G->t, 9.3f) < DT && rng_f(&s_arng) < 0.5f) sfx_play(SFX_GULL, 0.25f, 1.0f + rng_f(&s_arng) * 0.2f, pan_of(G->p.x));
        } else if (G->mode == 2) {
            // flutter down to the deck for scraps, then back to the perch
            float u = saturate(G->t / 1.2f);
            G->flap += DT * 12;
            V3 home = g == 0 ? v3(69.12f, 2.47f, 45.88f) : g == 1 ? v3(82.88f, 2.47f, 45.88f) : v3(87.6f, 1.2f, 49.4f);
            if (G->t < 1.2f) G->p = v3_lerp(G->p, G->to, u * 0.2f);
            else if (G->t < 3.4f) {
                G->p = v3_lerp(G->p, G->to, 0.3f);
                G->flap = -1.2f;
            } else {
                G->p = v3_lerp(G->p, home, 0.06f);
                if (v3_dist(G->p, home) < 0.05f) {
                    G->p = home;
                    G->mode = 0;
                }
            }
            if (G->t > 1.2f && G->t < 3.4f && fmodf(G->t, 0.5f) < DT) G->yaw += rng_range(&s_arng, -0.6f, 0.6f);
        } else {
            // perched: the odd head turn
            if (fmodf(G->t, 3.7f) < DT) G->yaw += rng_range(&s_arng, -0.5f, 0.5f);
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
