// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// peb part meshes: every part is a parametric surface built once at boot at four detail
// levels. sizes are peb units for an average build (~1.0 tall, head about a third of it)
#include "pebs_internal.h"

#include <stdlib.h>
#include "mem.h"
#include "test.h"

PebMeshes g_pm;

static const int SEG_HEAD_U[PL_COUNT] = {30, 14, 9, 6};
static const int SEG_HEAD_V[PL_COUNT] = {20, 9, 6, 4};
static const int SEG_TORSO_U[PL_COUNT] = {32, 16, 8, 5};
static const int SEG_TORSO_V[PL_COUNT] = {18, 10, 4, 3};
static const int SEG_SMALL[PL_COUNT] = {10, 6, 4, 4};
static const int SEG_LIMB[PL_COUNT] = {12, 5, 4, 3};
static const int LIMB_RINGS[PL_COUNT] = {3, 2, 1, 1};
static const int SEG_HAIR_U[PL_COUNT] = {40, 14, 8, 6};
static const int SEG_HAIR_V[PL_COUNT] = {10, 6, 4, 2};
// no cartoon outlines: soft shading carries the silhouettes
static const float OUTLINE[PL_COUNT] = {0.0f, 0.0f, 0.0f, 0.0f};

static GXColor grey(float k) { u8 v = (u8)clampf(k * 255.0f, 0, 255); return rgb(v, v, v); }

// ------------------------------------------------------------------ parametric surfaces

typedef V3 (*SurfFn)(float u, float v, const void* ud);
typedef GXColor (*SurfCol)(float u, float v, V3 p, const void* ud);

typedef struct {
    SurfFn f;
    const void* ud;
    SurfCol col;
    GXColor base;
    bool face_uv;       // head: equirect face mapping
    bool closed_u;
    bool flip;          // inward facing (open shells seen from inside)
} Surf;

static V3 surf_normal(const Surf* s, float u, float v) {
    float e = 0.002f;
    float vv = clampf(v, 0.003f, 0.997f);
    float u0 = u - e, u1 = u + e;
    if (!s->closed_u) { u0 = maxf(u0, 0); u1 = minf(u1, 1); }
    float v0 = maxf(vv - e, 0), v1 = minf(vv + e, 1);
    V3 pu = v3_sub(s->f(u1, vv, s->ud), s->f(u0, vv, s->ud));
    V3 pv = v3_sub(s->f(u, v1, s->ud), s->f(u, v0, s->ud));
    V3 n = v3_cross(pu, pv);
    if (v3_len(n) < 1e-12f) return v3(0, v >= 0.5f ? 1.0f : -1.0f, 0);
    n = v3_norm(n);
    return s->flip ? v3_scale(n, -1) : n;
}

static void surf_build(const Surf* s, int nu, int nv) {
    u16 base = mb_count();
    for (int j = 0; j <= nv; j++) {
        float v = (float)j / nv;
        for (int i = 0; i <= nu; i++) {
            float u = (float)i / nu;
            V3 p = s->f(u, v, s->ud);
            V3 n = surf_normal(s, u, v);
            GXColor c = s->col ? s->col(u, v, p, s->ud) : s->base;
            float tu = 0, tv = 0;
            if (s->face_uv) {
                float yaw = (u - 0.5f) * TAU_F, pitch = (v - 0.5f) * PI_F;
                tu = 0.5f + yaw / (2 * FR_YAW_SPAN);
                tv = 0.5f - pitch / (2 * FR_PITCH_SPAN);
            }
            mb_vert_uv(p, n, c, tu, tv);
        }
    }
    for (int j = 0; j < nv; j++)
        for (int i = 0; i < nu; i++) {
            u16 a = base + j * (nu + 1) + i, b = a + 1, c = b + nu + 1, d = a + nu + 1;
            if (s->flip) mb_quad(a, d, c, b);
            else mb_quad(a, b, c, d);
        }
}

static void ellipsoid(V3 c, V3 r, V3 rot, int seg, GXColor col) {
    Mtx m;
    mtx_trs_euler(m, c, rot, r);
    int sv = seg * 2 / 3;
    mb_sphere(m, seg, sv < 3 ? 3 : sv, col);
}

// ------------------------------------------------------------------ head

// face shapes only reshape the jaw, cheeks and chin (below the ears and the nose), so hats,
// hair, ears and noses fit every shape by construction. {jaw taper, taper start, lower width, chin}
static const float SHAPE[PEB_FACES][4] = {
    {0.21f, -0.05f, 0.000f, 0.00f},     // oval
    {0.11f, -0.20f, 0.050f, -0.07f},    // round: fuller cheeks, short chin
    {0.25f, -0.05f, -0.035f, 0.13f},    // long: narrow with a longer chin
    {0.08f, -0.60f, 0.045f, -0.02f},    // square: a wide jaw that turns late
};

V3 skull_shape(float yaw, float pitch, float f, int shape) {
    const float* k = SHAPE[clampi(shape, 0, PEB_FACES - 1)];
    float jaw = 1.0f - k[0] * smoothstep(k[1], -1.35f, pitch);
    float lo = smoothstep(-0.25f, -0.8f, pitch);
    float wide = 1.0f + k[2] * lo;
    float jz = (1.0f - 0.06f * smoothstep(-0.25f, -1.35f, pitch)) * (1.0f + 0.5f * k[2] * lo);
    float back = 1.0f + 0.04f * smoothstep(0.0f, -1.0f, cosf(yaw)) * smoothstep(-0.6f, 0.4f, pitch);
    float ys = 1.0f + k[3] * smoothstep(-0.35f, -1.4f, pitch);
    return v3(HX * f * cosf(pitch) * sinf(yaw) * jaw * wide, HY * f * sinf(pitch) * ys,
              HZ * f * cosf(pitch) * cosf(yaw) * jz * back);
}

V3 skull(float yaw, float pitch, float f) { return skull_shape(yaw, pitch, f, 0); }

static V3 head_fn(float u, float v, const void* ud) {
    return skull_shape((u - 0.5f) * TAU_F, (v - 0.5f) * PI_F, 1, *(const int*)ud);
}
static GXColor head_col(float u, float v, V3 p, const void* ud) {
    float pitch = (v - 0.5f) * PI_F;
    return grey(1.0f - 0.1f * smoothstep(-0.55f, -1.3f, pitch));
}

// ears and nose: plain lit skin drawn as one part in head space, so they share the ramp with
// the cheeks instead of sampling the face texture (which smeared them dark)
static void ears(int lod) {
    int seg = lod == PL_HERO ? 9 : lod == PL_FULL ? 6 : 4;
    for (int sd = -1; sd <= 1; sd += 2) {
        V3 c = skull(sd * 1.5f, -0.1f, 0.97f);
        c.x += sd * 0.006f;
        c.z -= 0.006f;
        ellipsoid(c, v3(0.013f, 0.03f, 0.022f), v3(0.12f, sd * 0.35f, sd * 0.1f), seg, grey(0.97f));
        if (lod == PL_HERO)
            ellipsoid(v3_add(c, v3(sd * 0.006f, 0.001f, 0.004f)), v3(0.007f, 0.019f, 0.012f), v3(0.1f, sd * 0.35f, 0), seg - 2, grey(0.86f));
    }
}

// a rounded tip with soft wings either side and an optional low bridge
static void nose_form(const float* ns, int seg) {
    float w = ns[0], h = ns[1], pr = ns[2];
    V3 c = skull(0, -0.24f + ns[3], 0.962f);
    ellipsoid(c, v3(w, h, pr), v3(ns[4], 0, 0), seg, WHITE);
    for (int sd = -1; sd <= 1; sd += 2)
        ellipsoid(v3_add(c, v3(sd * w * 0.8f, -h * 0.3f, -pr * 0.45f)), v3(w * 0.55f, h * 0.48f, pr * 0.6f),
                  v3(0, sd * 0.4f, 0), seg - 2, grey(0.96f));
    if (ns[5] > 0) {
        // a broad, shallow ridge that melts into the brow
        V3 br = skull(0, -0.18f + ns[3], 0.962f);
        ellipsoid(br, v3(w * 0.8f, h * 1.6f, pr * 0.75f), v3(-0.3f, 0, 0), seg - 2, WHITE);
    }
}

static void soften_nose(Mesh* m) {
    for (int i = 0; i < m->nverts; i++) {
        float* p = &m->pos[i * 3];
        if (fabsf(p[0]) > 0.04f || p[2] < 0.07f || p[1] > 0.0f) continue;
        float* n = &m->nrm[i * 3];
        V3 face = v3_norm(v3(p[0] / (HX * HX), p[1] / (HY * HY), p[2] / (HZ * HZ)));
        V3 b = v3_norm(v3_add(v3(n[0], n[1], n[2]), v3_scale(face, 1.3f)));
        n[0] = b.x; n[1] = b.y; n[2] = b.z;
    }
    DCFlushRange(m->nrm, m->nverts * 12);
}

static void build_features(int lod) {
    for (int e = 0; e < 2; e++)
        for (int st = 0; st < NOSE_STYLES; st++) g_pm.nose[e][st][lod] = NULL;
    if (lod == PL_FAR) return;
    // {width, height, projection, y offset, pitch tilt, bridge}
    static const float NS[NOSE_STYLES][6] = {
        {0.0120f, 0.0150f, 0.0120f, 0.000f, -0.20f, 1}, {0.0130f, 0.0120f, 0.0115f, -0.008f, -0.1f, 0},
        {0.0095f, 0.0170f, 0.0125f, 0.006f, -0.28f, 1}, {0.0160f, 0.0140f, 0.0110f, -0.006f, -0.15f, 0},
        {0.0115f, 0.0200f, 0.0140f, 0.008f, -0.34f, 1}, {0.0120f, 0.0130f, 0.0125f, -0.004f, 0.22f, 0},
        {0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0}};
    int seg = lod == PL_HERO ? 10 : 6;
    for (int e = 0; e < 2; e++) {
        Mesh* plain = NULL;
        for (int st = 0; st < NOSE_STYLES; st++) {
            bool drawn = NS[st][0] == 0 || lod >= PL_MED;
            if (drawn && !e) continue;
            if (drawn && plain) { g_pm.nose[e][st][lod] = plain; continue; }
            mb_begin(0);
            if (e) ears(lod);
            if (!drawn) nose_form(NS[st], seg);
            g_pm.nose[e][st][lod] = mb_end(0);
            if (!drawn) soften_nose(g_pm.nose[e][st][lod]);
            if (drawn) plain = g_pm.nose[e][st][lod];
        }
    }
}

// long hair hides the ears
bool hair_covers_ears(int hair) {
    return hair == 2 || hair == 5 || hair == 7 || hair == 13 || hair == 15 || hair == 19 || hair == 20;
}

static void build_head(void) {
    static const int shapes[PEB_FACES] = {0, 1, 2, 3};
    for (int lod = 0; lod < PL_COUNT; lod++) {
        for (int sh = 0; sh < PEB_FACES; sh++) {
            // far heads are a few pixels tall: every shape shares the oval
            if (lod == PL_FAR && sh) { g_pm.head[sh][lod] = g_pm.head[0][lod]; continue; }
            mb_begin(0);
            Surf s = {head_fn, &shapes[sh], head_col, WHITE, true, true, false};
            surf_build(&s, SEG_HEAD_U[lod], SEG_HEAD_V[lod]);
            g_pm.head[sh][lod] = mb_end(OUTLINE[lod]);
        }
        build_features(lod);

        mb_begin(0);
        Mtx nm;
        mtx_trs(nm, v3(0, 0, 0), 0, v3(0.046f, NECK_LEN, 0.042f));
        mb_cylinder(nm, lod < PL_MED ? 12 : 6, false, grey(0.9f));
        g_pm.neck[lod] = mb_end(0);
    }
}

// ------------------------------------------------------------------ torso

// profile in torso units: y 0 = hip line, 1 = shoulder line; half widths in peb units
typedef struct { float y, wx, wz, zo; } Prof;
static const Prof TP[] = {
    {-0.21f, 0.000f, 0.000f, 0.000f},
    {-0.18f, 0.070f, 0.060f, 0.000f},
    {-0.09f, 0.106f, 0.078f, 0.000f},
    { 0.00f, 0.117f, 0.083f, 0.000f},
    { 0.22f, 0.114f, 0.081f, 0.003f},
    { 0.45f, 0.122f, 0.086f, 0.008f},
    { 0.66f, 0.140f, 0.090f, 0.010f},
    { 0.82f, 0.157f, 0.087f, 0.007f},
    { 0.92f, 0.162f, 0.080f, 0.003f},
    { 1.00f, 0.150f, 0.072f, 0.000f},
    { 1.07f, 0.124f, 0.063f, 0.000f},
    { 1.13f, 0.094f, 0.055f, 0.000f},
    { 1.19f, 0.062f, 0.047f, 0.000f},
    { 1.23f, 0.044f, 0.041f, 0.000f},
    { 1.25f, 0.000f, 0.000f, 0.000f},
};
#define TPN ((int)(sizeof TP / sizeof TP[0]))
#define TORSO_LEN 0.235f

static float cr(float p0, float p1, float p2, float p3, float t) {
    return 0.5f * ((2 * p1) + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t * t + (-p0 + 3 * p1 - 3 * p2 + p3) * t * t * t);
}

static Prof prof(float s) {
    s = clampf(s, 0, TPN - 1.0001f);
    int i = (int)s;
    float t = s - i;
    const Prof *a = &TP[i > 0 ? i - 1 : 0], *b = &TP[i], *c = &TP[i + 1], *d = &TP[i + 2 < TPN ? i + 2 : TPN - 1];
    Prof o;
    o.y = cr(a->y, b->y, c->y, d->y, t);
    o.wx = maxf(0, cr(a->wx, b->wx, c->wx, d->wx, t));
    o.wz = maxf(0, cr(a->wz, b->wz, c->wz, d->wz, t));
    o.zo = cr(a->zo, b->zo, c->zo, d->zo, t);
    // the poles close as round caps
    if (i == 0) { float k = sinf(t * 0.5f * PI_F); o.wx = c->wx * k; o.wz = c->wz * k; }
    if (i == TPN - 2) { float k = cosf(t * 0.5f * PI_F); o.wx = b->wx * k; o.wz = b->wz * k; }
    return o;
}

static float prof_s_for_y(float y) {
    float lo = 0, hi = TPN - 1.0001f;
    for (int k = 0; k < 24; k++) {
        float m = (lo + hi) * 0.5f;
        if (prof(m).y < y) lo = m; else hi = m;
    }
    return (lo + hi) * 0.5f;
}

static float spow(float x, float e) { return x < 0 ? -powf(-x, e) : powf(x, e); }

// u around (0.5 = front), s = profile parameter. grow pushes layers outward (peb units)
static V3 torso_pt(float u, float s, float grow) {
    Prof p = prof(s);
    float phi = (u - 0.5f) * TAU_F;
    float sx = spow(sinf(phi), 0.82f), cz = spow(cosf(phi), 0.82f);
    float wx = p.wx > 0 ? p.wx + grow : 0, wz = p.wz > 0 ? p.wz + grow : 0;
    return v3(wx * sx, p.y * TORSO_LEN, wz * cz + p.zo);
}

typedef struct { float s0, s1, u0, u1, grow; int mode, body; } TorsoUd;

static V3 torso_fn(float u, float v, const void* ud) {
    const TorsoUd* t = ud;
    return torso_pt(lerpf(t->u0, t->u1, u), lerpf(t->s0, t->s1, v), t->grow);
}

static GXColor prism_at(float u, float v) {
    // iridescent finish: soft pastel hues drifting across the fabric
    float k = fmodf(v * 1.4f + u * 0.9f + 10, 1.0f) * 6;
    static const u8 hues[7][3] = {{236, 170, 196}, {240, 206, 160}, {220, 230, 170}, {164, 220, 200},
                                  {160, 196, 238}, {196, 172, 236}, {236, 170, 196}};
    int i = (int)k;
    float f = smoothstep(0.2f, 0.8f, k - i);
    return rgb((u8)lerpf(hues[i][0], hues[i + 1][0], f), (u8)lerpf(hues[i][1], hues[i + 1][1], f),
               (u8)lerpf(hues[i][2], hues[i + 1][2], f));
}
static GXColor gold_at(float u, float v) {
    // satin metallic: bright bands with warm deep folds
    float s = 0.5f + 0.5f * sinf(v * 11.0f + sinf(u * TAU_F * 2) * 0.7f);
    float k = 0.74f + 0.26f * s;
    return rgb((u8)(250 * k), (u8)(204 * k), (u8)(96 * k * (0.85f + 0.15f * s)));
}

static GXColor s_patch_col;   // mode 4 patches: a fixed colour (the tee under an open jacket)

static GXColor torso_col(float u, float v, V3 p, const void* ud) {
    const TorsoUd* t = ud;
    float uu = lerpf(t->u0, t->u1, u), ss = lerpf(t->s0, t->s1, v);
    float y = prof(ss).y;
    // soft occlusion under the arms and at the collar
    float side = fabsf(sinf((uu - 0.5f) * TAU_F));
    float ao = 1.0f - 0.08f * smoothstep(0.55f, 0.95f, side) * smoothstep(0.95f, 0.5f, y) - 0.1f * smoothstep(1.1f, 1.2f, y);
    GXColor c = t->mode == 1 ? gold_at(uu, y) : t->mode == 2 ? prism_at(uu, y) : t->mode == 4 ? s_patch_col : WHITE;
    return color_scale(c, ao);
}

static void torso_patch(float y0, float y1, float u0, float u1, float grow, int mode, int body, int nu, int nv, bool closed) {
    TorsoUd t = {y0 <= TP[0].y ? 0 : prof_s_for_y(y0), y1 >= TP[TPN - 1].y ? TPN - 1.0001f : prof_s_for_y(y1), u0, u1, grow, mode, body};
    Surf s = {torso_fn, &t, torso_col, WHITE, false, closed, false};
    surf_build(&s, nu, nv);
}

static void torso_ring(float y0, float y1, float grow, GXColor c, int nu) {
    TorsoUd t = {prof_s_for_y(y0), prof_s_for_y(y1), 0, 1, grow, 3, 0};
    Surf s = {torso_fn, &t, NULL, c, false, true, false};
    surf_build(&s, nu, 2);
}

#define HEM_Y 0.02f

static void build_torso(void) {
    for (int lod = 0; lod < PL_COUNT; lod++) {
        int nu = SEG_TORSO_U[lod], nv = SEG_TORSO_V[lod];
        for (int body = 0; body < PEB_BODIES; body++)
            for (int mode = 0; mode < 3; mode++) {
                mb_begin(0);
                // shirt from just below the hip line up over the shoulders
                // far pebs skip the pants draw, so their shirt closes at the bottom
                torso_patch(lod == PL_FAR ? -1 : HEM_Y - 0.06f, 1.3f, 0, 1, 0.004f, mode, body, nu, nv, true);
                if (lod < PL_MED) {
                    GXColor shade = mode == 1 ? gold_at(0.5f, 1.15f) : mode == 2 ? prism_at(0.3f, 1.15f) : grey(0.86f);
                    if (body == 0) {
                        torso_ring(1.12f, 1.17f, 0.009f, shade, nu);                 // crew neck rib
                    } else if (body == 1) {
                        torso_ring(1.09f, 1.19f, 0.014f, color_scale(shade, 1.1f), nu);    // folded polo collar
                        for (int sd = -1; sd <= 1; sd += 2) {
                            // a flat pointed flap lying on the chest
                            V3 t0 = torso_pt(0.5f + sd * 0.012f, prof_s_for_y(1.12f), 0.016f);
                            V3 t1 = torso_pt(0.5f + sd * 0.085f, prof_s_for_y(1.1f), 0.016f);
                            V3 t2 = torso_pt(0.5f + sd * 0.03f, prof_s_for_y(0.99f), 0.016f);
                            V3 n = v3_norm(v3_cross(v3_sub(t1, t0), v3_sub(t2, t0)));
                            if (n.z < 0) n = v3_scale(n, -1);
                            V3 off = v3_scale(n, 0.0035f);
                            GXColor fc = color_scale(shade, 1.12f);
                            u16 f0 = mb_vert(v3_add(t0, off), n, fc), f1 = mb_vert(v3_add(t1, off), n, fc), f2 = mb_vert(v3_add(t2, off), n, fc);
                            V3 nb = v3_scale(n, -1);
                            u16 b0 = mb_vert(t0, nb, fc), b1 = mb_vert(t1, nb, fc), b2 = mb_vert(t2, nb, fc);
                            if (sd > 0) { mb_tri(f0, f1, f2); mb_tri(b0, b2, b1); }
                            else { mb_tri(f0, f2, f1); mb_tri(b0, b1, b2); }
                        }
                    } else {
                        torso_ring(1.08f, 1.22f, 0.02f, shade, nu);                   // stand-up collar
                    }
                }
                Mesh* m = mb_end(OUTLINE[lod]);
                g_pm.shirt[body][mode][lod] = m;
            }

        // fixed trims
        for (int body = 0; body < PEB_BODIES; body++) {
            mb_begin(0);
            if (body == 1 && lod < PL_FAR) {
                // polo placket with two buttons
                torso_patch(0.82f, 1.12f, 0.5f - 0.011f, 0.5f + 0.011f, 0.007f, 3, body, 2, 3, false);
                for (int k = 0; k < 2; k++) {
                    V3 c = torso_pt(0.5f, prof_s_for_y(0.9f + k * 0.12f), 0.009f);
                    ellipsoid(c, v3(0.006f, 0.006f, 0.003f), v3(0, 0, 0), 6, rgb(250, 250, 248));
                }
            } else if (body == 3 && lod < PL_FAR) {
                // the heather grey tee showing down the open front, and the jacket's two zip edges
                s_patch_col = rgb(150, 153, 160);
                torso_patch(0.55f, 1.13f, 0.5f - 0.027f, 0.5f + 0.027f, 0.006f, 4, body, 3, lod < PL_MED ? 6 : 3, false);
                torso_ring(1.1f, 1.135f, 0.012f, rgb(140, 143, 150), lod == PL_HERO ? 24 : 12);
                s_patch_col = rgb(120, 122, 130);
                for (int sd = -1; sd <= 1; sd += 2)
                    torso_patch(HEM_Y - 0.05f, 1.2f, 0.5f + sd * 0.03f - 0.002f, 0.5f + sd * 0.03f + 0.002f, 0.0085f, 4, body, 1,
                                lod < PL_MED ? 8 : 4, false);
            } else if (body == 2 && lod < PL_FAR) {
                // zip line and white side stripes
                torso_patch(HEM_Y - 0.05f, 1.16f, 0.5f - 0.005f, 0.5f + 0.005f, 0.0075f, 3, body, 1, lod < PL_MED ? 8 : 4, false);
                for (int sd = -1; sd <= 1; sd += 2)
                    torso_patch(HEM_Y - 0.05f, 0.92f, 0.5f + sd * 0.25f - 0.012f, 0.5f + sd * 0.25f + 0.012f, 0.0075f, 3, body, 1, lod < PL_MED ? 8 : 4, false);
            }
            Mesh* m = mb_end(0);
            g_pm.trim[body][lod] = m;
        }

        mb_begin(0);
        torso_patch(-1, HEM_Y + 0.02f, 0, 1, 0, 0, 0, nu, nv / 2 + 1, true);
        g_pm.pants[lod] = mb_end(OUTLINE[lod]);
    }
    for (int body = 0; body < PEB_BODIES; body++)
        for (int mode = 1; mode < 3; mode++) {
            pmesh_free(g_pm.shirt[body][mode][PL_HERO]);
            g_pm.shirt[body][mode][PL_HERO] = g_pm.shirt[body][mode][PL_FULL];
        }
}

// ------------------------------------------------------------------ limbs, hands, shoes

// tapered capsule from joint a (y 0, radius r0) to joint b (y 1, radius r1)
static void taper_capsule(float r0, float r1, float len, int seg, int rings) {
    u16 base = mb_count();
    int rows = 0;
    // bottom cap, side, top cap as one lathe profile
    for (int j = 0; j <= rings; j++, rows++) {
        float a = -0.5f * PI_F + 0.5f * PI_F * j / rings;
        float y = sinf(a) * r0, r = cosf(a) * r0;
        for (int i = 0; i <= seg; i++) {
            float ph = TAU_F * i / seg;
            V3 n = v3(cosf(a) * sinf(ph), sinf(a), cosf(a) * cosf(ph));
            mb_vert(v3(r * sinf(ph), y, r * cosf(ph)), n, WHITE);
        }
    }
    for (int j = 0; j <= rings; j++, rows++) {
        float a = 0.5f * PI_F * j / rings;
        float y = len + sinf(a) * r1, r = cosf(a) * r1;
        for (int i = 0; i <= seg; i++) {
            float ph = TAU_F * i / seg;
            V3 n = v3(cosf(a) * sinf(ph), sinf(a), cosf(a) * cosf(ph));
            mb_vert(v3(r * sinf(ph), y, r * cosf(ph)), n, WHITE);
        }
    }
    for (int j = 0; j < rows - 1; j++)
        for (int i = 0; i < seg; i++) {
            u16 a = base + j * (seg + 1) + i, b = a + seg + 1;
            mb_quad(a, a + 1, b + 1, b);
        }
}

static void build_limbs(void) {
    // real sizes: draws only stretch them a little, so the lighting normals stay unit length
    static const float R[LIMB_COUNT][3] = {
        {0.034f, 0.028f, LIMB_LEN_UPPER_ARM},
        {0.028f, 0.023f, LIMB_LEN_FOREARM},
        {0.050f, 0.038f, LIMB_LEN_THIGH},
        {0.038f, 0.030f, LIMB_LEN_SHIN},
    };
    for (int lod = 0; lod < PL_COUNT; lod++) {
        int seg = SEG_LIMB[lod];
        for (int l = 0; l < LIMB_COUNT; l++) {
            mb_begin(0);
            taper_capsule(R[l][0], R[l][1], R[l][2], seg, LIMB_RINGS[lod]);
            g_pm.limb[l][lod] = mb_end(0);
        }
        int s = SEG_SMALL[lod];
        for (int side = 0; side < 2; side++) {
            float sx = side ? 1.0f : -1.0f;   // [1] left hand at +x, palm toward -x
            mb_begin(0);
            ellipsoid(v3(0, -0.03f, 0.002f), v3(0.019f, 0.034f, 0.028f), v3(0, 0, 0), lod == PL_HERO ? s : lod == PL_FULL ? 6 : 5, WHITE);
            if (lod < PL_MED)
                ellipsoid(v3(-sx * 0.006f, -0.012f, 0.024f), v3(0.01f, 0.019f, 0.01f), v3(0.45f, 0, sx * 0.3f), lod == PL_HERO ? s - 2 : 4, WHITE);
            if (lod == PL_HERO)   // knuckle roll keeps the silhouette from reading as a ball
                ellipsoid(v3(sx * 0.002f, -0.052f, 0.0f), v3(0.017f, 0.014f, 0.026f), v3(0, 0, 0), s - 2, grey(0.97f));
            g_pm.hand[side][lod] = mb_end(OUTLINE[lod]);
        }
        // sneaker: origin on the ground under the ankle, toes toward +z
        mb_begin(0);
        ellipsoid(v3(0, 0.034f, 0.026f), v3(0.036f, 0.033f, 0.066f), v3(-0.05f, 0, 0), lod == PL_HERO ? s + 2 : lod == PL_FULL ? s + 1 : s, WHITE);
        if (lod == PL_HERO) ellipsoid(v3(0, 0.05f, -0.01f), v3(0.031f, 0.03f, 0.035f), v3(0, 0, 0), s, WHITE);
        g_pm.shoe[lod] = mb_end(OUTLINE[lod]);
        mb_begin(0);
        {
            Mtx m;
            mtx_trs(m, v3(0, 0.0f, 0.026f), 0, v3(0.039f, 0.014f, 0.07f));
            mb_cylinder(m, lod == PL_HERO ? s + 4 : s + 1, true, WHITE);
        }
        g_pm.sole[lod] = mb_end(0);
    }
    mb_begin(0);
    mb_sphere(NULL, 10, 7, WHITE);
    g_pm.blob = mb_end(0);
    mb_begin(0);
    u16 a = mb_vert(v3(0, 0, 0), v3(0, 0, 1), WHITE);
    u16 b = mb_vert(v3(0, 0, 0), v3(0, 0, 1), WHITE);
    u16 c = mb_vert(v3(0, 0, 0), v3(0, 0, 1), WHITE);
    mb_tri(a, b, c);
    g_pm.dummy = mb_end(0);
}

// ------------------------------------------------------------------ hair

typedef struct {
    float front, side, back;   // hairline pitch at yaw 0, +-pi/2, pi
    float thick, flare, top;   // shell thickness, extra at the edge (bob), crown volume
    float bangs; int bang_n; float bang_w;
    float part;                // side part asymmetry
    float shade;               // vertex shade (buzzed sides)
    float pmax;                // hat-trimmed caps stop at this pitch (0 = full)
    float temple, sideburn;    // hairline recedes at the temples, runs down in front of the ears
    float lump;                // tousled volume
    bool flat;                 // under headwear: a uniform thin layer
    float comb;                // combed stripes in the shading (slicked, crew)
} CapStyle;

// hair under hats and bands is pressed into a layer this thick with a swept-back fringe, so
// every hat can be built for one known surface
#define HAIR_FLAT 0.05f

static float hairline(const CapStyle* c, float yaw) {
    float a1 = (c->front - c->back) * 0.5f;
    float m = (c->front + c->back) * 0.5f;
    float a0 = (m + c->side) * 0.5f, a2 = (m - c->side) * 0.5f;
    float h = a0 + a1 * cosf(yaw) + a2 * cosf(2 * yaw);
    float win = smoothstep(c->bang_w, c->bang_w * 0.5f, fabsf(yaw));
    if (c->bang_n > 0) {
        float k = 0.5f + 0.5f * cosf(c->bang_n * yaw * PI_F / c->bang_w);
        h -= c->bangs * (0.35f + 0.65f * k * k) * win;
    } else {
        h -= c->bangs * win;
    }
    h += c->part * 0.14f * sinf(yaw) * smoothstep(1.6f, 0.2f, fabsf(yaw));
    float a = fabsf(yaw);
    h += c->temple * expf(-powf((a - 0.72f) / 0.2f, 2));
    h -= c->sideburn * expf(-powf((a - 1.36f) / 0.11f, 2));
    return h;
}

static float cap_f(const CapStyle* c, float yaw, float s);

static V3 cap_fn(float u, float v, const void* ud) {
    const CapStyle* c = ud;
    float yaw = (u - 0.5f) * TAU_F;
    float h = hairline(c, yaw);
    float top = c->pmax > 0 ? c->pmax : 0.5f * PI_F;
    // v < 0.1 is the inner lip that tucks the edge into the scalp
    if (v < 0.1f) {
        float k = v / 0.1f;
        float pitch = h - 0.03f * (1 - k);
        return skull(yaw, pitch, lerpf(0.97f, 1.0f + c->thick * 0.3f, k));
    }
    float s = (v - 0.1f) / 0.9f;
    float pitch = lerpf(h, top, powf(s, 0.85f));
    float edge = 0.3f + 0.7f * smoothstep(0.0f, 0.18f, s);
    if (c->flat) return skull(yaw, pitch, 1.0f + HAIR_FLAT * edge);
    return skull(yaw, pitch, cap_f(c, yaw, s));
}

// height of the cap over the skull at a point; 1 below the hairline
static float cap_height(const CapStyle* c, float yaw, float pitch) {
    float h = hairline(c, yaw), top = c->pmax > 0 ? c->pmax : 0.5f * PI_F;
    if (pitch <= h) return 1.0f;
    return cap_f(c, yaw, powf(clampf((pitch - h) / (top - h), 0, 1), 1 / 0.85f));
}

static float cap_f(const CapStyle* c, float yaw, float s) {
    float edge = 0.3f + 0.7f * smoothstep(0.0f, 0.18f, s);
    float pole = 1 - smoothstep(0.78f, 1.0f, s);
    // close to the head at the temples, the way real hair lies there
    float temple = 1 - 0.45f * expf(-powf((fabsf(yaw) - 0.95f) / 0.32f, 2)) * (1 - smoothstep(0.0f, 0.4f, s));
    float f = 1.0f + c->thick * edge * temple * (1 + c->flare * (1 - s) * (1 - s)) + c->top * s * s;
    if (c->part != 0) f -= 0.016f * expf(-powf((yaw + c->part * 0.42f) / 0.2f, 2)) * smoothstep(0.35f, 0.9f, s) * pole;
    // fuller over the crown and at the back, with soft tousled lumps
    f += c->thick * 0.35f * smoothstep(0.2f, -0.9f, cosf(yaw)) * s * (1 - s) * 4 * (c->pmax > 0 ? 0 : 1);
    f += c->lump * sinf(yaw * 7 + s * 4.5f) * sinf(yaw * 3 - 1 + s * 2) * smoothstep(0.08f, 0.35f, s) * pole;
    return f;
}

static GXColor cap_col(float u, float v, V3 p, const void* ud) {
    const CapStyle* c = ud;
    float s = v < 0.1f ? 0 : (v - 0.1f) / 0.9f;
    // darker roots at the hairline, a gentle sheen across the crown
    float k = 0.84f + 0.1f * smoothstep(0.0f, 0.3f, s);
    k += 0.06f * expf(-powf((s - 0.55f) / 0.12f, 2));
    k *= 1 - c->comb * 0.12f * (0.5f + 0.5f * cosf(u * TAU_F * 38));
    return grey(k * c->shade);
}

// tapered tube along a curve of points
static void tube(const V3* pts, const float* rad, int n, int seg, GXColor c) {
    u16 base = mb_count();
    for (int i = 0; i < n; i++) {
        V3 t = v3_norm(v3_sub(pts[i < n - 1 ? i + 1 : i], pts[i > 0 ? i - 1 : i]));
        V3 up = fabsf(t.y) > 0.9f ? v3(1, 0, 0) : v3(0, 1, 0);
        V3 bx = v3_norm(v3_cross(t, up)), by = v3_cross(bx, t);
        for (int k = 0; k <= seg; k++) {
            float a = TAU_F * k / seg;
            V3 n = v3_add(v3_scale(bx, cosf(a)), v3_scale(by, sinf(a)));
            mb_vert(v3_add(pts[i], v3_scale(n, rad[i])), n, c);
        }
    }
    for (int i = 0; i + 1 < n; i++)
        for (int k = 0; k < seg; k++) {
            u16 a = base + i * (seg + 1) + k, b = a + seg + 1;
            mb_quad(a, b, b + 1, a + 1);
        }
    ellipsoid(pts[0], v3(rad[0], rad[0], rad[0]), v3(0, 0, 0), seg, c);
    ellipsoid(pts[n - 1], v3(rad[n - 1], rad[n - 1], rad[n - 1]), v3(0, 0, 0), seg, c);
}

// a lock of hair: flat across the head, tapering to a point, with a soft s-wave along it.
// L = root yaw, root pitch, tip yaw, tip pitch, width, wave; f0/f1/f2 = height over the
// cap surface at the root, the middle and the tip
static void hair_lock(const CapStyle* cs, const float* L, float f0, float f1, float f2, int seg, int N, GXColor c) {
    V3 pts[8];
    float w[8];
    if (N > 8) N = 8;
    for (int i = 0; i < N; i++) {
        float t = i / (float)(N - 1);
        float yaw = lerpf(L[0], L[2], t) + L[5] * sinf(t * TAU_F * 0.75f);
        float pitch = lerpf(L[1], L[3], t * (1.25f - 0.25f * t));
        float f = t < 0.35f ? lerpf(f0, f1, smoothstep(0.0f, 0.35f, t)) : lerpf(f1, f2, smoothstep(0.35f, 1.0f, t));
        pts[i] = skull(yaw, pitch, cap_height(cs, yaw, pitch) + f);
        w[i] = L[4] * (1 - 0.9f * powf(t, 1.6f)) + 0.0015f;
    }
    u16 base = mb_count();
    for (int i = 0; i < N; i++) {
        V3 t = v3_norm(v3_sub(pts[i < N - 1 ? i + 1 : i], pts[i > 0 ? i - 1 : i]));
        V3 bx = v3_norm(v3_cross(t, v3_norm(pts[i]))), by = v3_cross(bx, t);
        GXColor ci = color_scale(c, 0.86f + 0.14f * i / (N - 1));
        for (int k = 0; k <= seg; k++) {
            float a = TAU_F * k / seg, ca = cosf(a), sa = sinf(a);
            V3 off = v3_add(v3_scale(bx, ca * w[i]), v3_scale(by, sa * w[i] * 0.42f));
            V3 n = v3_norm(v3_add(v3_scale(bx, ca * 0.42f), v3_scale(by, sa)));
            mb_vert(v3_add(pts[i], off), n, ci);
        }
    }
    for (int i = 0; i + 1 < N; i++)
        for (int k = 0; k < seg; k++) {
            u16 a = base + i * (seg + 1) + k, b = a + seg + 1;
            mb_quad(a, b, b + 1, a + 1);
        }
}

static const CapStyle CAPS[PEB_HAIRS] = {
    {0},
    // short: neat crop, fringe tufts, temples and sideburns
    {0.66f, 0.14f, -0.50f, 0.075f, 0, 0.06f, 0.08f, 5, 0.9f, 0.0f, 1, 0, 0.08f, 0.22f, 0.008f},
    // bob: soft fringe, ends at the jaw
    {0.52f, -0.72f, -0.80f, 0.085f, 0.35f, 0.04f, 0.05f, 7, 1.25f, 0.45f, 1, 0, 0.03f, 0.0f, 0.012f},
    // ponytail: pulled back
    {0.70f, 0.06f, -0.30f, 0.06f, 0, 0.04f, 0.05f, 0, 0.8f, 0.3f, 1, 0, 0.06f, 0.14f, 0.004f},
    // side part: swept
    {0.62f, 0.08f, -0.50f, 0.085f, 0, 0.09f, 0.1f, 2, 1.0f, 1.0f, 1, 0, 0.07f, 0.2f, 0.008f},
    // long: framing the face, curtain down the back
    {0.58f, -0.60f, -0.75f, 0.07f, 0.0f, 0.04f, 0.03f, 0, 1.0f, -0.9f, 1, 0, 0.05f, 0.0f, 0.012f},
    // bun: swept up
    {0.68f, 0.02f, -0.38f, 0.06f, 0, 0.03f, 0.04f, 0, 0.8f, 0.0f, 1, 0, 0.06f, 0.1f, 0.004f},
    // big curls (unlock)
    {0.56f, -0.3f, -0.6f, 0.1f, 0.15f, 0.05f, 0.0f, 0, 1.0f, 0, 1, 0, 0.0f, 0.0f, 0.02f},
    // spiky (unlock)
    {0.62f, 0.10f, -0.46f, 0.08f, 0, 0.04f, 0.1f, 5, 1.0f, 0, 1, 0, 0.05f, 0.2f, 0.01f},
    // mohawk (unlock): faded sides under a crest
    {0.74f, 0.2f, -0.42f, 0.03f, 0, 0.0f, 0.0f, 0, 1.0f, 0, 0.58f, 0, 0.0f, 0.25f, 0.0f},
    // buzz cut
    {0.7f, 0.18f, -0.5f, 0.018f, 0, 0, 0, 0, 1.0f, 0, 0.7f, 0, 0.1f, 0.18f, 0, false, 0.6f},
    // crew cut with a short part
    {0.66f, 0.14f, -0.5f, 0.05f, 0, 0.03f, 0.04f, 3, 0.8f, 0.5f, 1, 0, 0.08f, 0.2f, 0.004f, false, 0.5f},
    // tousled waves with a messy fringe, shorter sides
    {0.5f, -0.12f, -0.55f, 0.08f, 0.18f, 0.11f, 0.06f, 5, 1.05f, 0.35f, 1, 0, 0.0f, 0.2f, 0.03f},
    // long waves
    {0.58f, -0.6f, -0.75f, 0.075f, 0.05f, 0.04f, 0.03f, 0, 1.0f, 0.9f, 1, 0, 0.05f, 0, 0.02f},
    // pixie
    {0.6f, 0.05f, -0.45f, 0.055f, 0, 0.04f, 0.09f, 6, 1.0f, -0.6f, 1, 0, 0.05f, 0.12f, 0.01f},
    // afro
    {0.62f, -0.2f, -0.55f, 0.27f, 0.25f, 0.12f, 0, 0, 1.0f, 0, 1, 0, 0, 0, 0.018f},
    // slicked back
    {0.74f, 0.1f, -0.48f, 0.06f, 0, 0.1f, 0, 0, 1.0f, 0.3f, 1, 0, 0.12f, 0.15f, 0.002f, false, 1.0f},
    // receding
    {0.95f, 0.12f, -0.5f, 0.045f, 0, 0.02f, 0, 0, 1.0f, 0.3f, 1, 0, 0.3f, 0.15f, 0.003f},
    // short curls
    {0.62f, 0.1f, -0.5f, 0.07f, 0, 0.05f, 0.04f, 0, 1.0f, 0, 1, 0, 0.05f, 0.12f, 0.03f},
    // shoulder length
    {0.56f, -0.5f, -0.65f, 0.07f, 0.15f, 0.04f, 0.03f, 0, 1.0f, 0.5f, 1, 0, 0.04f, 0, 0.006f},
    // locs
    {0.6f, -0.55f, -0.7f, 0.08f, 0.1f, 0.04f, 0, 0, 1.0f, 0, 1, 0, 0.04f, 0, 0.03f},
    // high top fade
    {0.68f, 0.25f, -0.4f, 0.03f, 0, 0, 0, 0, 1.0f, 0, 0.7f, 0, 0, 0.2f, 0},
    // bowl cut
    {0.34f, 0.0f, -0.4f, 0.07f, 0.1f, 0.02f, 0.02f, 0, 1.4f, 0, 1, 0, 0, 0, 0.004f},
    // pigtails
    {0.62f, 0.0f, -0.4f, 0.06f, 0, 0.03f, 0.05f, 5, 0.9f, 0, 1, 0, 0.05f, 0.1f, 0.004f},
};

static const float HAIR_TOP[PEB_HAIRS] = {HY, HY * 1.1f, HY * 1.12f, HY * 1.08f, HY * 1.14f, HY * 1.12f,
                                          HY * 1.36f, HY * 1.32f, HY * 1.38f, HY * 1.52f,
                                          HY * 1.03f, HY * 1.08f, HY * 1.21f, HY * 1.12f, HY * 1.13f, HY * 1.42f,
                                          HY * 1.08f, HY * 1.07f, HY * 1.12f, HY * 1.11f, HY * 1.12f, HY * 1.5f,
                                          HY * 1.1f, HY * 1.1f};
static const float HAIR_SHELL[PEB_HAIRS] = {1.0f, 1.08f, 1.11f, 1.07f, 1.09f, 1.1f, 1.07f, 1.2f, 1.12f, 1.04f,
                                            1.03f, 1.06f, 1.1f, 1.09f, 1.07f, 1.22f, 1.06f, 1.05f, 1.09f, 1.08f,
                                            1.1f, 1.04f, 1.08f, 1.07f};
float hair_top(int h) { return HAIR_TOP[clampi(h, 0, PEB_HAIRS - 1)]; }
float hair_shell(int h) { return HAIR_SHELL[clampi(h, 0, PEB_HAIRS - 1)]; }

// headwear that presses the hair flat: crown hats, the band, and the two that sit on top
bool hat_covers_hair(int hat) { return hat == 1 || hat == 2 || hat == 3 || hat == 4 || hat == 8 || hat == 9; }

static void hair_curtain(int lod, float len, bool flat, float ripple) {
    // long hair: a soft shell hanging behind the shoulders
    float y0 = flat ? -0.065f : 0.012f, r0 = flat ? 1.03f : 1.04f;
    u16 base = mb_count();
    int nu = SEG_HAIR_U[lod] / 2, nv = SEG_HAIR_V[lod] + 2;
    for (int j = 0; j <= nv; j++)
        for (int i = 0; i <= nu; i++) {
            float a = lerpf(0.55f * PI_F, 1.45f * PI_F, (float)i / nu);
            float t = (float)j / nv;
            float ends = 1 - 0.16f * (0.5f + 0.5f * cosf(a * 11 + 0.7f)) * (0.5f + 0.5f * cosf(a * 5));
            float y = lerpf(y0, -len * ends, t);
            float r = lerpf(r0, 0.98f, t) + 0.1f * t * t * (1 - 0.6f * t);
            float rr = r * (1 + ripple * cosf(a * (ripple > 0.05f ? 16 : 9)));
            V3 p = v3(HX * rr * sinf(a) * 1.05f, y, HZ * rr * cosf(a) - 0.012f * t);
            V3 n = v3_norm(v3(sinf(a), 0.1f, cosf(a)));
            mb_vert(p, n, grey(lerpf(0.94f, 0.82f, t)));
        }
    for (int j = 0; j < nv; j++)
        for (int i = 0; i < nu; i++) {
            u16 a = base + j * (nu + 1) + i, b = a + nu + 1;
            mb_quad(a, a + 1, b + 1, b);
        }
    // inner face so the curtain reads from the front too
    u16 base2 = mb_count();
    for (int j = 0; j <= nv; j++)
        for (int i = 0; i <= nu; i++) {
            float a = lerpf(0.55f * PI_F, 1.45f * PI_F, (float)i / nu);
            float t = (float)j / nv;
            float ends = 1 - 0.16f * (0.5f + 0.5f * cosf(a * 11 + 0.7f)) * (0.5f + 0.5f * cosf(a * 5));
            float y = lerpf(y0, -len * ends, t);
            float r = lerpf(r0, 0.98f, t) + 0.1f * t * t * (1 - 0.6f * t) - 0.07f;
            V3 p = v3(HX * r * sinf(a) * 1.05f, y, HZ * r * cosf(a) - 0.012f * t);
            V3 n = v3_norm(v3(-sinf(a), 0, -cosf(a)));
            mb_vert(p, n, grey(0.7f));
        }
    for (int j = 0; j < nv; j++)
        for (int i = 0; i < nu; i++) {
            u16 a = base2 + j * (nu + 1) + i, b = a + nu + 1;
            mb_quad(a, b, b + 1, a + 1);
        }
}

static void hair_separate(int style, bool trimmed, int lod, PartMesh* pm) {
    int seg = SEG_SMALL[lod];
    bool far = lod == PL_FAR;
    if (style == 23) {   // pigtails: two short tails swinging together
        mb_begin(0);
        for (int sd = -1; sd <= 1; sd += 2) {
            V3 pts[6];
            float rad[6];
            for (int i = 0; i < 6; i++) {
                float t = i / 5.0f;
                pts[i] = v3(sd * (HX * 0.95f + 0.02f * t), (trimmed ? -HY * 0.3f : HY * 0.15f) - t * 0.13f, -0.03f - 0.01f * t);
                rad[i] = 0.024f * (1 - 0.55f * t * t) + 0.003f;
            }
            tube(pts, rad, 6, far ? 4 : seg, WHITE);
        }
        pm->dangle = mb_end(OUTLINE[lod]);
        pm->dangle_tinted = true;
        pm->pivot = v3(0, trimmed ? -HY * 0.3f : HY * 0.15f, -0.03f);
        pm->swing = 0.7f;
    }
    if (style == 3) { // ponytail swinging from a band
            mb_begin(0);
            V3 pts[8];
            float rad[8];
            for (int i = 0; i < 8; i++) {
                float t = i / 7.0f;
                float y0 = trimmed ? -HY * 0.4f : HY * 0.42f;
                pts[i] = v3(0, y0 - t * 0.17f + 0.03f * sinf(t * 2.5f), -HZ * (trimmed ? 1.02f : 1.1f) - 0.035f * sinf(t * 2.4f) - t * 0.012f);
                rad[i] = 0.03f * (0.8f + 0.45f * sinf(t * 2.6f + 0.35f)) * (1 - 0.6f * t * t) + 0.003f;
            }
            tube(pts, rad, 8, far ? 4 : seg, WHITE);
            pm->dangle = mb_end(OUTLINE[lod]);
            pm->dangle_tinted = true;
            pm->pivot = trimmed ? v3(0, -HY * 0.37f, -HZ * 1.0f) : v3(0, HY * 0.45f, -HZ * 1.06f);
            pm->swing = 1.0f;
            if (!far) {
                mb_begin(0);
                Mtx m;
                mtx_trs_euler(m, trimmed ? v3(0, -HY * 0.38f, -HZ * 1.0f) : v3(0, HY * 0.44f, -HZ * 1.06f), v3(trimmed ? 1.7f : 1.2f, 0, 0), v3(1, 1, 1));
                mb_torus(m, 0.021f, 0.0085f, seg, 5, rgb(70, 70, 82));
                pm->fixed = mb_end(0);
            }
    }
}

static void hair_inline(int style, bool trimmed, int lod) {
    int seg = SEG_SMALL[lod];
    bool far = lod == PL_FAR;
    switch (style) {
        case 6:   // bun
            if (!trimmed) ellipsoid(v3(0, HY * 1.16f, -HZ * 0.42f), v3(0.052f, 0.046f, 0.05f), v3(0.4f, 0, 0), seg + 2, grey(0.95f));
            break;
        case 7:   // big curls: a cloud of soft puffs
            if (!trimmed) {
                int n = far ? 10 : 28;
                for (int i = 0; i < n; i++) {
                    float t = (i + 0.5f) / n;
                    float pitch = asinf(lerpf(-0.2f, 0.98f, t));
                    float yaw = i * 2.39996f;
                    float c = cosf(yaw);
                    if (c > 0.5f && pitch < 0.62f) pitch = 0.62f + 0.05f * t;   // keep the face clear
                    V3 p = skull(yaw, pitch, 1.1f);
                    float r = 0.034f + 0.007f * sinf(i * 1.7f);
                    ellipsoid(p, v3(r, r, r), v3(0, 0, 0), far ? 5 : seg, grey(0.86f + 0.12f * t));
                }
            }
            break;
        case 8:   // swept spikes
            if (!trimmed) {
                // smooth tufts swept up and back, longest over the crown
                static const float sp[9][3] = {{0.0f, 0.95f, 0.085f}, {0.42f, 0.85f, 0.07f}, {-0.42f, 0.85f, 0.07f},
                                                {0.0f, 1.3f, 0.08f}, {1.1f, 0.8f, 0.055f}, {-1.1f, 0.8f, 0.055f},
                                                {2.4f, 0.9f, 0.06f}, {-2.4f, 0.9f, 0.06f}, {3.14f, 0.75f, 0.065f}};
                for (int i = 0; i < (far ? 5 : 9); i++) {
                    V3 b = skull(sp[i][0], sp[i][1], 0.98f);
                    V3 out = v3_norm(b);
                    V3 d = v3_norm(v3_add(v3_scale(out, 0.5f), v3(0, 0.6f, -0.85f)));
                    V3 pts[5];
                    float rad[5];
                    float len = sp[i][2] + 0.012f;
                    for (int k = 0; k < 5; k++) {
                        float t = k / 4.0f;
                        // the tip curls back a little
                        pts[k] = v3_add(b, v3_add(v3_scale(d, len * t), v3(0, -0.012f * t * t, -0.02f * t * t)));
                        rad[k] = 0.036f * (1 - t) * (1 - 0.25f * t) + 0.009f;
                    }
                    tube(pts, rad, 5, far ? 4 : seg, grey(0.96f));
                }
            }
            break;
        case 21:  // high top: a tall, square, flat-topped block over the crown
            if (!trimmed) {
                Mtx m;
                mtx_trs(m, v3(0, HY * 1.13f, -0.012f), 0, v3(1, 1, 1));
                mb_rounded_box(m, v3(0.205f, 0.11f, 0.215f), 0.045f, far ? 2 : 4, grey(0.95f));
            }
            break;
        case 15:  // afro: a big round cloud of curl clusters
        case 18:  // short curls: tight clusters close to the head
            if (!trimmed) {
                bool afro = style == 15;
                int n = far ? 12 : afro ? 46 : 52;
                for (int i = 0; i < n; i++) {
                    float t = (i + 0.5f) / n;
                    float pitch = asinf(lerpf(afro ? -0.3f : 0.05f, 0.985f, t));
                    float yaw = i * 2.39996f;
                    if (cosf(yaw) > 0.45f && pitch < (afro ? 0.56f : 0.64f)) pitch = (afro ? 0.56f : 0.64f) + 0.04f * t;
                    float r = afro ? 0.046f + 0.008f * sinf(i * 1.7f) : 0.021f + 0.004f * sinf(i * 2.3f);
                    V3 p = skull(yaw, pitch, afro ? 1.24f : 1.055f);
                    ellipsoid(p, v3(r, r, r), v3(0, 0, 0), far ? 4 : seg, grey(0.84f + 0.14f * t));
                }
            }
            break;
        case 20:  // locs: rope-like strands hanging round the back and sides, gaps between them
            {
                int n = far ? 8 : 20;
                for (int i = 0; i < n; i++) {
                    float yaw = lerpf(0.52f * PI_F, 1.48f * PI_F, (i + 0.5f) / n) + 0.04f * sinf(i * 3.1f);
                    float root = trimmed ? -0.34f : 0.05f;
                    V3 r0 = skull(yaw, root, 1.05f);
                    V3 out = v3_norm(v3(r0.x, 0, r0.z));
                    float len = (trimmed ? 0.2f : 0.3f) + 0.05f * sinf(i * 2.7f);
                    V3 pts[6];
                    float rad[6];
                    for (int k = 0; k < 6; k++) {
                        float t = k / 5.0f;
                        pts[k] = v3_add(r0, v3_add(v3_scale(out, 0.025f * sinf(t * 2.0f) + 0.01f), v3(0, -len * t, 0)));
                        rad[k] = 0.0125f * (1 - 0.25f * t);
                    }
                    tube(pts, rad, 6, far ? 3 : (seg > 6 ? 6 : seg), grey(0.9f + 0.08f * sinf(i * 1.3f)));
                }
            }
            break;
        case 11:  // crew: a short quiff lifted at the front
            if (!trimmed) ellipsoid(skull(0, 0.8f, 1.06f), v3(0.062f, 0.018f, 0.032f), v3(-0.5f, 0, 0), seg, grey(0.95f));
            break;
        case 12:  // tousled: wavy locks over the crown, a broken fringe falling across the forehead
            if (!trimmed) {
                // root yaw, root pitch, tip yaw, tip pitch, width, wave
                static const float crown[8][6] = {
                    {-0.35f, 1.5f, -0.05f, 0.95f, 0.05f, 0.05f}, {0.4f, 1.48f, 0.62f, 0.98f, 0.048f, -0.05f},
                    {1.25f, 1.42f, 1.5f, 0.92f, 0.046f, 0.04f}, {-1.3f, 1.42f, -1.05f, 0.94f, 0.046f, -0.04f},
                    {2.15f, 1.4f, 2.35f, 0.9f, 0.044f, 0.05f}, {-2.2f, 1.38f, -2.45f, 0.9f, 0.044f, -0.05f},
                    {3.0f, 1.36f, 2.9f, 0.86f, 0.044f, 0.04f}, {0.05f, 1.56f, 0.3f, 1.12f, 0.05f, 0.06f}};
                static const float fr[8][6] = {
                    {-0.64f, 1.02f, -0.6f, 0.42f, 0.032f, 0.05f}, {-0.44f, 1.08f, -0.27f, 0.27f, 0.036f, -0.05f},
                    {-0.26f, 1.12f, -0.16f, 0.2f, 0.04f, 0.06f}, {-0.08f, 1.14f, 0.1f, 0.17f, 0.042f, -0.05f},
                    {0.1f, 1.12f, 0.2f, 0.23f, 0.04f, 0.05f}, {0.28f, 1.1f, 0.42f, 0.2f, 0.038f, -0.06f},
                    {0.46f, 1.06f, 0.52f, 0.31f, 0.035f, 0.04f}, {0.64f, 1.0f, 0.57f, 0.43f, 0.031f, -0.03f}};
                // fuller at the temples: a pair of locks falls over each side toward the ear
                static const float side[4][6] = {
                    {1.0f, 1.12f, 1.22f, 0.42f, 0.042f, 0.04f}, {-1.0f, 1.12f, -1.22f, 0.44f, 0.042f, -0.04f},
                    {1.42f, 1.18f, 1.62f, 0.5f, 0.04f, -0.03f}, {-1.42f, 1.18f, -1.62f, 0.52f, 0.04f, 0.03f}};
                int nc = far ? 0 : lod == PL_MED ? 5 : 8, nf = far ? 4 : lod == PL_MED ? 6 : 8, ns = far ? 0 : lod == PL_MED ? 2 : 4;
                int ls = lod == PL_HERO ? 8 : lod == PL_FULL ? 5 : 4, ln = lod <= PL_FULL ? 8 : 5;
                for (int i = 0; i < nc; i++) hair_lock(&CAPS[12], crown[i], -0.012f, 0.03f, 0.02f, ls, ln, grey(0.92f + 0.06f * sinf(i * 1.9f)));
                for (int i = 0; i < ns; i++) hair_lock(&CAPS[12], side[i], -0.012f, 0.034f, 0.03f, ls, ln, grey(0.9f + 0.05f * sinf(i * 2.3f)));
                for (int i = 0; i < nf; i++) {
                    static const int ORDER[8] = {0, 7, 2, 5, 3, 4, 1, 6};
                    const float* L = fr[far || lod == PL_MED ? ORDER[i] : i];
                    hair_lock(&CAPS[12], L, -0.012f, 0.045f, 0.04f, far ? 3 : ls, ln, grey(0.9f + 0.06f * sinf(i * 2.7f)));
                }
            }
            break;
        case 9:   // mohawk crest
            if (!trimmed) {
                int n = far ? 4 : 8;
                for (int i = 0; i < n; i++) {
                    float t = (float)i / (n - 1);
                    float pitch = lerpf(1.0f, 2.35f, t);
                    V3 b = v3(0, HY * sinf(pitch) * 0.97f, HZ * cosf(pitch) * 0.97f);
                    V3 d = v3_norm(v3_add(v3(0, sinf(pitch), cosf(pitch)), v3(0, 0.6f, 0.3f)));
                    Mtx m, sc, mm;
                    mtx_align_y(m, b, v3_add(b, v3_scale(d, 0.075f + 0.02f * sinf(t * 3.1f))), 1);
                    guMtxScale(sc, 0.012f, 1, 0.04f);
                    mtx_mul(mm, m, sc);
                    mb_cone(mm, far ? 4 : seg, false, WHITE);
                }
            }
            break;
    }
}

// the flattened variant: fringe swept back above the forehead, sides and back reaching at
// least below every rim, one uniform layer
static CapStyle flat_style(int style, bool flat) {
    CapStyle c = CAPS[style];
    if (!flat) return c;
    c.flat = true;
    c.front = 0.5f;
    c.side = minf(c.side, 0.0f);
    c.back = minf(c.back, -0.38f);
    c.bangs = 0; c.bang_n = 0; c.part = 0; c.temple = 0;
    c.sideburn = maxf(c.sideburn, 0.12f);
    c.pmax = 0;
    return c;
}

// lowest flattened hairline over every style: the hat envelope rises over it
static float s_hairline_lo[65];
static void hairline_table(void) {
    for (int i = 0; i <= 64; i++) {
        float yaw = (i / 64.0f - 0.5f) * TAU_F, lo = 9;
        for (int st = 1; st < PEB_HAIRS; st++) {
            CapStyle c = flat_style(st, true);
            lo = minf(lo, hairline(&c, yaw));
        }
        s_hairline_lo[i] = lo;
    }
}
static float hairline_lo(float yaw) {
    float k = (yaw / TAU_F + 0.5f) * 64;
    k = k - floorf(k / 64) * 64;
    int i = (int)k;
    return lerpf(s_hairline_lo[i], s_hairline_lo[i + 1 > 64 ? 64 : i + 1], k - i);
}

// outer surface of a style's full hair at a direction (1 = bare skin there)
float hair_surface(int style, float yaw, float pitch) {
    if (style <= 0) return 1.0f;
    const CapStyle* c = &CAPS[style % PEB_HAIRS];
    float h = hairline(c, yaw), top = 0.5f * PI_F;
    if (pitch < h) return 1.0f;
    float s = powf(clampf((pitch - h) / (top - h), 0, 1), 1 / 0.85f);
    float edge = 0.3f + 0.7f * smoothstep(0.0f, 0.18f, s);
    float f = 1.0f + c->thick * edge * (1 + c->flare * (1 - s) * (1 - s)) + c->top * s * s;
    f += c->thick * 0.35f * smoothstep(0.2f, -0.9f, cosf(yaw)) * s * (1 - s) * 4;
    if (style == 7) f += 0.08f;   // curls stand off the shell in puffs
    return f;
}

static void build_hair_style(int style) {
    if (style == 1) hairline_table();
    if (style > 0)
        for (int trimmed = 0; trimmed < 2; trimmed++)
            for (int lod = 0; lod < PL_COUNT; lod++) {
                PartMesh* pm = &g_pm.hair[style][trimmed][lod];
                memset(pm, 0, sizeof *pm);
                CapStyle c = flat_style(style, trimmed);
                // below hero detail the tufts would alias into a sawtooth: a smooth fringe instead
                if (lod > PL_HERO) c.bang_n = 0, c.bangs *= 0.6f, c.lump *= 0.5f;
                mb_begin(0);
                Surf s = {cap_fn, &c, cap_col, WHITE, false, true, false};
                surf_build(&s, SEG_HAIR_U[lod], SEG_HAIR_V[lod] + 1);
                if (style == 5 || style == 13) hair_curtain(lod, style == 20 ? 0.34f : 0.3f, trimmed, style == 20 ? 0.07f : style == 13 ? 0.045f : 0.025f);
                hair_inline(style, trimmed, lod);
                pm->tint = mb_end(OUTLINE[lod]);
                hair_separate(style, trimmed, lod, pm);
            }
}

// ------------------------------------------------------------------ facial hair
// shells built on each face shape's own jaw and lip with a small offset. their edges dip just
// under the skin, so the outline is wherever the shell meets the face: no hovering bib, and
// the sideburns run straight into the hair
#define FH_RING 100    // goatee: the moustache that drops down to meet the chin

typedef struct { int kind, shape; } FhUd;

static float fh_edge(float v, float a, float b) { return smoothstep(0.0f, a, v) * smoothstep(1.0f, b, v); }

static V3 fh_fn(float u, float v, const void* ud) {
    const FhUd* h = ud;
    float yaw = 0, pitch = 0, T = 0, e = 0;
    switch (h->kind) {
        case FHS_BEARD: case FHS_SHORT: {
            bool sh = h->kind == FHS_SHORT;
            yaw = lerpf(-1.5f, 1.5f, u);
            float a = fabsf(yaw);
            float cheek = lerpf(-0.6f, sh ? -0.34f : -0.27f, smoothstep(0.24f, 1.05f, a)) +
                          (sh ? 0.36f : 0.3f) * smoothstep(1.12f, 1.45f, a);
            float top = lerpf(-0.64f, cheek, smoothstep(0.13f, 0.3f, a));
            float bot = lerpf(-1.26f, -0.68f, smoothstep(0.35f, 1.45f, a));
            pitch = lerpf(bot, top, v);
            // thin at the sideburns, fullest over the chin
            T = (sh ? 0.015f : 0.026f) * (0.45f + 0.55f * smoothstep(1.42f, 0.7f, a));
            T *= 1.0f + 0.3f * smoothstep(0.5f, 0.0f, a) * (1 - v);
            e = fh_edge(v, 0.2f, 0.78f) * smoothstep(1.5f, 1.38f, a);
            break;
        }
        case FHS_STRAP: {
            yaw = lerpf(-1.5f, 1.5f, u);
            float a = fabsf(yaw);
            float bot = lerpf(-1.22f, -0.7f, smoothstep(0.35f, 1.45f, a));
            float top = lerpf(bot + lerpf(0.22f, 0.16f, smoothstep(0.2f, 1.0f, a)), 0.04f, smoothstep(1.15f, 1.42f, a));
            pitch = lerpf(bot, top, v);
            T = 0.014f;
            e = fh_edge(v, 0.25f, 0.75f) * smoothstep(1.5f, 1.38f, a);
            break;
        }
        case FHS_STACHE: case FH_RING: {
            bool ring = h->kind == FH_RING;
            float w = ring ? 0.36f : 0.36f;
            yaw = lerpf(-w, w, u);
            float a = fabsf(yaw);
            float top = (ring ? -0.355f : -0.37f) - 0.06f * smoothstep(0.0f, w, a);
            float bot = (ring ? -0.47f : -0.458f) - (ring ? 0.22f : 0.07f) * smoothstep(ring ? 0.12f : 0.16f, w, a);
            pitch = lerpf(bot, top, v);
            T = (ring ? 0.017f : 0.012f) * (1.0f - 0.4f * smoothstep(0.15f, w, a));
            e = fh_edge(v, ring ? 0.3f : 0.55f, 0.72f) * smoothstep(w, w - 0.1f, a);
            break;
        }
        case FHS_CHIN: {
            // a rounded patch wrapping the front of the chin, soft all round, never a spike
            yaw = lerpf(-0.34f, 0.34f, u);
            pitch = lerpf(-1.0f, -0.635f, v);
            // a little below the lower lip, rounder at the bottom than the top
            float ry = (pitch + 0.8f) / (pitch < -0.8f ? 0.2f : 0.14f), rx = yaw / 0.27f;
            float r = sqrtf(rx * rx + ry * ry);
            T = 0.013f;
            e = smoothstep(1.0f, 0.45f, r);
            break;
        }
        case FHS_GOATEE: {
            bool g = true;
            // narrower toward the point of the chin
            float w = lerpf(g ? 0.17f : 0.13f, g ? 0.31f : 0.25f, v);
            yaw = lerpf(-w, w, u);
            float a = fabsf(yaw);
            float top = -0.645f + 0.04f * smoothstep(0.1f, 0.28f, a);
            pitch = lerpf(g ? -1.16f : -1.1f, top, v);
            T = g ? 0.023f : 0.021f;
            e = fh_edge(v, 0.22f, 0.8f) * fh_edge(u, 0.2f, 0.8f);
            break;
        }
    }
    // edges dip under the faceted skin; the round chin patch dips deeper so only its ellipse shows
    float dip = h->kind == FHS_CHIN ? 0.02f : 0.006f;
    float off = -dip + (T + dip) * e;
    return skull_shape(yaw, pitch, 1.0f + off, h->shape);
}
static GXColor fh_col(float u, float v, V3 p, const void* ud) { return grey(0.88f + 0.08f * v); }

int fh_shell(int style) {
    static const s8 M[PEB_FACIAL_HAIRS] = {-1, FHS_STACHE, FHS_BEARD, -1, FHS_GOATEE, FHS_STRAP, FHS_CHIN, FHS_SHORT};
    return M[((style % PEB_FACIAL_HAIRS) + PEB_FACIAL_HAIRS) % PEB_FACIAL_HAIRS];
}

static int imax(int a, int b) { return a > b ? a : b; }

static void build_facial_hair(int k) {
    static const int RES[PL_COUNT][2] = {{18, 6}, {11, 4}, {7, 3}, {5, 2}};
    if (k >= 0)
        for (int sh = 0; sh < PEB_FACES; sh++)
            for (int lod = 0; lod < PL_COUNT; lod++) {
                if (lod == PL_FAR && sh) { g_pm.fhair[k][sh][lod] = g_pm.fhair[k][0][lod]; continue; }
                int nu = RES[lod][0], nv = RES[lod][1];
                mb_begin(0);
                FhUd ud = {k, sh};
                Surf s = {fh_fn, &ud, fh_col, WHITE, false, false, false};
                if (k == FHS_STACHE) surf_build(&s, imax(nu / 2, 3), imax(nv - 2, 1));
                else if (k == FHS_CHIN) surf_build(&s, imax(nu, 5), imax(nv * 2, 4));
                else if (k == FHS_GOATEE) surf_build(&s, imax(nu / 3, 3), nv);
                else surf_build(&s, nu, nv);
                if (k == FHS_BEARD || k == FHS_SHORT || k == FHS_GOATEE) {
                    FhUd m = {k == FHS_GOATEE ? FH_RING : FHS_STACHE, sh};
                    Surf t = {fh_fn, &m, fh_col, WHITE, false, false, false};
                    surf_build(&t, imax(nu / 2, 3), imax(nv - 2, 1));
                }
                g_pm.fhair[k][sh][lod] = mb_end(0);
            }
}

// ------------------------------------------------------------------ hats
// every hat is built from the surface it rests on: the skull for bare heads, or the flattened
// hair layer (HAIR_FLAT over the lowest swept-back hairline) when there is hair. a lip at the
// rim curls the edge into the head, so no gap shows under it from any side

typedef struct { float front, side, back; } Rim;
static float rim_at(Rim r, float yaw) {
    float a1 = (r.front - r.back) * 0.5f, m = (r.front + r.back) * 0.5f;
    float a0 = (m + r.side) * 0.5f, a2 = (m - r.side) * 0.5f;
    return a0 + a1 * cosf(yaw) + a2 * cosf(2 * yaw);
}

// radius factor of what a hat rests on
static float sit_on(bool haired, float yaw, float pitch) {
    if (!haired) return 1.0f;
    float lo = hairline_lo(yaw);
    return 1.0f + HAIR_FLAT * smoothstep(lo - 0.08f, lo + 0.01f, pitch);
}

typedef struct { Rim rim; float gap, lift, slouch, tuck, start; bool haired; } Shell;

static float shell_f(const Shell* h, float yaw, float pitch, float t) {
    float f = sit_on(h->haired, yaw, pitch) + h->gap + h->lift * t * t;
    // slouch: extra knit volume over the back of the crown, none at the very top
    f += h->slouch * smoothstep(0.25f, 0.7f, t) * (1 - smoothstep(0.8f, 1.0f, t)) * (0.5f - 0.5f * cosf(yaw));
    return f;
}

static V3 shell_fn(float u, float v, const void* ud) {
    const Shell* h = ud;
    float yaw = (u - 0.5f) * TAU_F, r = rim_at(h->rim, yaw) + h->start;
    if (h->tuck > 0 && v < 0.08f) {
        float k = v / 0.08f;
        return skull(yaw, r - h->tuck * (1 - k), lerpf(0.975f, shell_f(h, yaw, r, 0), k));
    }
    float t = h->tuck > 0 ? (v - 0.08f) / 0.92f : v;
    float pitch = lerpf(r, 0.5f * PI_F, powf(t, 0.85f));
    return skull(yaw, pitch, shell_f(h, yaw, pitch, t));
}

static GXColor panel_col(float u, float v, V3 p, const void* ud) {
    // six stitched panels and a slightly darker band where the crown meets the head
    float k = u * 6 - floorf(u * 6);
    float d = k < 0.5f ? k : 1 - k;
    return grey((0.97f - 0.08f * expf(-(d / 0.035f) * (d / 0.035f))) * (0.92f + 0.08f * smoothstep(0.05f, 0.2f, v)));
}
static GXColor knit_col(float u, float v, V3 p, const void* ud) {
    return grey(0.9f + 0.07f * (0.5f + 0.5f * cosf(u * TAU_F * 24)));
}
static GXColor straw_col(float u, float v, V3 p, const void* ud) {
    float k = 0.9f + 0.1f * sinf(u * 90.0f) * sinf(v * 30.0f);
    return rgb((u8)(232 * k), (u8)(206 * k), (u8)(150 * k));
}

// the cap's bill: a curved, thick visor that projects forward with a darker underside
static void cap_bill(const Shell* sh, int lod) {
    int na = lod == PL_HERO ? 16 : lod == PL_FULL ? 9 : lod == PL_MED ? 5 : 3;
    int nt = lod == PL_HERO ? 4 : lod <= PL_MED ? 2 : 1;
    const float A = 0.95f, R = 0.1f, TH = 0.011f;
    V3 P[17][5], N[17][5];
    for (int i = 0; i <= na; i++) {
        float a = lerpf(-A, A, (float)i / na);
        float r = rim_at(sh->rim, a) + 0.02f;
        V3 p0 = skull(a, r, shell_f(sh, a, r, 0) - 0.006f);
        V3 out = v3_norm(v3(p0.x, 0, p0.z));
        V3 d = v3_add(v3_scale(out, cosf(0.24f)), v3(0, -sinf(0.24f), 0));
        float reach = R * (0.3f + 0.7f * cosf(a / A * 0.5f * PI_F));
        for (int j = 0; j <= nt; j++) {
            float t = (float)j / nt;
            P[i][j] = v3_add(p0, v3_add(v3_scale(d, reach * t), v3(0, -0.016f * (a / A) * (a / A) * t, 0)));
        }
    }
    for (int i = 0; i <= na; i++)
        for (int j = 0; j <= nt; j++) {
            V3 da = v3_sub(P[i < na ? i + 1 : i][j], P[i > 0 ? i - 1 : i][j]);
            V3 dt = v3_sub(P[i][j < nt ? j + 1 : j], P[i][j > 0 ? j - 1 : j]);
            N[i][j] = v3_norm(v3_cross(dt, da));
        }
    u16 top = mb_count();
    for (int i = 0; i <= na; i++) for (int j = 0; j <= nt; j++) mb_vert(P[i][j], N[i][j], grey(0.96f));
    u16 bot = mb_count();
    for (int i = 0; i <= na; i++)
        for (int j = 0; j <= nt; j++) mb_vert(v3_sub(P[i][j], v3_scale(N[i][j], TH)), v3_scale(N[i][j], -1), grey(0.5f));
    for (int i = 0; i < na; i++)
        for (int j = 0; j < nt; j++) {
            u16 a = (u16)(i * (nt + 1) + j), b = a + 1, c = (u16)(a + nt + 2), dd = (u16)(a + nt + 1);
            mb_quad(top + a, top + b, top + c, top + dd);
            mb_quad(bot + a, bot + dd, bot + c, bot + b);
        }
    // the front edge
    u16 e = mb_count();
    for (int i = 0; i <= na; i++) {
        V3 o = v3_norm(v3(P[i][nt].x - P[i][0].x, 0, P[i][nt].z - P[i][0].z));
        mb_vert(P[i][nt], o, grey(0.8f));
        mb_vert(v3_sub(P[i][nt], v3_scale(N[i][nt], TH)), o, grey(0.7f));
    }
    for (int i = 0; i < na; i++) {
        u16 t0 = e + i * 2, b0 = t0 + 1, t1 = t0 + 2, b1 = t0 + 3;
        mb_quad(b0, b1, t1, t0);
    }
}

// a beanie's folded cuff: a raised ribbed band around the rim
static V3 cuff_fn(float u, float v, const void* ud) {
    const Shell* h = ud;
    float yaw = (u - 0.5f) * TAU_F, r = rim_at(h->rim, yaw);
    const float H = 0.16f, F = 0.026f;
    float pitch, f;
    if (v < 0.15f) {
        float k = v / 0.15f;
        pitch = r - 0.04f * (1 - k);
        f = lerpf(0.975f, sit_on(h->haired, yaw, r) + h->gap + F, k);
    } else if (v < 0.85f) {
        float k = (v - 0.15f) / 0.7f;
        pitch = lerpf(r, r + H, k);
        f = sit_on(h->haired, yaw, pitch) + h->gap + F + 0.004f * sinf(k * PI_F);
    } else {
        float k = (v - 0.85f) / 0.15f;
        pitch = r + H;
        f = lerpf(sit_on(h->haired, yaw, pitch) + h->gap + F, sit_on(h->haired, yaw, pitch) + h->gap - 0.002f, k);
    }
    return skull(yaw, pitch, f);
}
static GXColor rib_col(float u, float v, V3 p, const void* ud) {
    return grey(0.86f + 0.12f * (0.5f + 0.5f * cosf(u * TAU_F * 28)));
}

// a band that follows the head (or flattened hair) between two rim lines
typedef struct { Rim rim; float h, lift, bulge; bool haired; } Band;
static V3 band_fn(float u, float v, const void* ud) {
    const Band* b = ud;
    float yaw = (u - 0.5f) * TAU_F, r = rim_at(b->rim, yaw);
    float pitch = r + b->h * v;
    float s = sinf(v * PI_F);
    return skull(yaw, pitch, sit_on(b->haired, yaw, pitch) + b->lift + b->bulge * s - 0.006f * (1 - s));
}

static void sunhat_brim(const Shell* sh, int lod) {
    int nu = SEG_HAIR_U[lod], nv = lod < PL_MED ? 3 : 1;
    u16 top = mb_count();
    for (int j = 0; j <= nv; j++)
        for (int i = 0; i <= nu; i++) {
            float yaw = (float)i / nu * TAU_F - PI_F, r = rim_at(sh->rim, yaw) + 0.015f;
            V3 p0 = skull(yaw, r, shell_f(sh, yaw, r, 0) - 0.008f);
            V3 dir = v3_norm(v3(p0.x, 0, p0.z));
            float t = (float)j / nv, w = 0.095f + 0.02f * cosf(yaw);
            V3 p = v3_add(p0, v3_scale(dir, w * t));
            p.y -= t * t * (0.022f + 0.008f * sinf(3 * yaw + 0.5f));
            GXColor c = straw_col(yaw, t, p, NULL);
            mb_vert(p, v3_norm(v3(dir.x * 0.25f * t, 1, dir.z * 0.25f * t)), c);
            mb_vert(v3(p.x, p.y - 0.006f, p.z), v3(0, -1, 0), color_scale(c, 0.72f));
        }
    for (int j = 0; j < nv; j++)
        for (int i = 0; i < nu; i++) {
            u16 a0 = top + (j * (nu + 1) + i) * 2, a1 = a0 + 2;
            u16 b0 = top + ((j + 1) * (nu + 1) + i) * 2, b1 = b0 + 2;
            mb_quad(a0, b0, b1, a1);
            mb_quad(a0 + 1, a1 + 1, b1 + 1, b0 + 1);
            if (j == nv - 1) mb_quad(b0, b0 + 1, b1 + 1, b1);
        }
}

static void flower(V3 c, V3 nrm, float r, GXColor petal, int seg) {
    V3 up = fabsf(nrm.y) > 0.9f ? v3(1, 0, 0) : v3(0, 1, 0);
    V3 bx = v3_norm(v3_cross(nrm, up)), by = v3_cross(bx, nrm);
    for (int k = 0; k < 5; k++) {
        float a = TAU_F * k / 5;
        V3 x = v3_add(v3_scale(bx, cosf(a)), v3_scale(by, sinf(a)));
        V3 z = nrm, y = v3_cross(z, x);
        V3 p = v3_add(c, v3_scale(x, r * 0.6f));
        Mtx m;
        mtx_basis(m, v3_scale(x, r * 0.55f), v3_scale(y, r * 0.42f), v3_scale(z, r * 0.2f), p);
        int sv = seg * 2 / 3;
        mb_sphere(m, seg, sv < 3 ? 3 : sv, petal);
    }
    ellipsoid(v3_add(c, v3_scale(nrm, r * 0.12f)), v3(r * 0.3f, r * 0.3f, r * 0.3f), v3(0, 0, 0), seg, rgb(250, 208, 80));
}

static const Rim FLOWER_LINE = {0.72f, 0.5f, 0.3f};
#define BOW_YAW 0.95f
#define BOW_PITCH 0.66f

// per hair style placement for the accessories that rest on full hair
void hat_fit(Mtx out, int hat, int hair) {
    bool haired = hair > 0;
    switch (hat) {
        case 5: {   // bow clips onto the hair at the side
            float k = hair_surface(hair, BOW_YAW, BOW_PITCH);
            mtx_trs(out, v3(0, 0, 0), 0, v3(k, k, k));
            break;
        }
        case 6: {   // flower crown nestles into the hair along its line
            float k = 0;
            for (int i = 0; i < 16; i++) {
                float yaw = TAU_F * i / 16;
                k += hair_surface(hair, yaw, rim_at(FLOWER_LINE, yaw));
            }
            k /= 16;
            mtx_trs(out, v3(0, 0, 0), 0, v3(k, k, k));
            break;
        }
        case 7: {   // headphones: the band rides over the top, cups stay over the ears
            float sy = maxf(1.0f, hair_top(hair) / HY + 0.005f);
            float sx = maxf(1.0f, hair_surface(hair, 0.5f * PI_F, -0.05f) * HX / (HX * 1.2f - 0.024f));
            mtx_trs(out, v3(0, 0, 0), 0, v3(sx, sy, 1));
            break;
        }
        case 8: mtx_trs(out, v3(0, haired ? HY * HAIR_FLAT : 0, 0), 0, v3(1, 1, 1)); break;
        case 9: mtx_trs(out, v3(0, haired ? HY * 0.065f : 0, 0), 0, v3(1, 1, 1)); break;
        default: mtx_identity(out);
    }
}

static void build_hat(int hat) {
    if (hat > 0)
        for (int hv = 0; hv < 2; hv++)
            for (int lod = 0; lod < PL_COUNT; lod++) {
                PartMesh* pm = &g_pm.hat[hat][hv][lod];
                memset(pm, 0, sizeof *pm);
                // only hats that rest on the head itself need a second fit over flattened hair
                if (hv && hat > 4) { *pm = g_pm.hat[hat][0][lod]; continue; }
                bool haired = hv == 1;
                int seg = SEG_SMALL[lod];
                int nu = SEG_HAIR_U[lod], nv = SEG_HAIR_V[lod] + 2;
                bool far = lod == PL_FAR;
                switch (hat) {
                    case 1: {   // ball cap: panelled crown hugging the head, curved bill
                        Shell sh = {{0.30f, 0.14f, -0.12f}, 0.012f, 0.03f, 0, 0.035f, 0, haired};
                        mb_begin(0);
                        Surf s = {shell_fn, &sh, panel_col, WHITE, false, true, false};
                        surf_build(&s, nu, nv);
                        cap_bill(&sh, lod);
                        float ft = shell_f(&sh, 0, 0.5f * PI_F, 1);
                        if (!far) ellipsoid(v3(0, HY * ft, 0), v3(0.011f, 0.006f, 0.011f), v3(0, 0, 0), seg, grey(0.9f));
                        pm->tint = mb_end(0);
                        break;
                    }
                    case 2: {   // knit beanie: down to the brows, over the tops of the ears
                        Shell body = {{0.23f, 0.11f, -0.30f}, 0.014f, 0.035f, 0.05f, 0, 0.1f, haired};
                        mb_begin(0);
                        Surf s = {shell_fn, &body, knit_col, WHITE, false, true, false};
                        surf_build(&s, nu, nv);
                        Shell cuff = body;
                        cuff.gap = 0.012f;
                        Surf c = {cuff_fn, &cuff, lod == PL_HERO ? rib_col : knit_col, WHITE, false, true, false};
                        surf_build(&c, lod == PL_HERO ? nu * 2 : nu, lod == PL_HERO ? 6 : 4);
                        pm->tint = mb_end(0);
                        float ft = shell_f(&body, 0, 0.5f * PI_F, 1);
                        mb_begin(0);
                        V3 bc = v3(0, HY * ft + 0.022f, -0.006f);
                        ellipsoid(bc, v3(0.032f, 0.029f, 0.032f), v3(0, 0, 0), seg + 2, rgb(244, 240, 232));
                        pm->dangle = mb_end(0);
                        pm->pivot = v3(0, HY * ft, 0);
                        pm->swing = 0.8f;
                        break;
                    }
                    case 3: {   // straw sun hat: tall crown, brim resting on the head
                        Shell sh = {{0.36f, 0.20f, 0.03f}, 0.016f, 0.26f, 0, 0.035f, 0, haired};
                        mb_begin(0);
                        Surf s = {shell_fn, &sh, straw_col, WHITE, false, true, false};
                        surf_build(&s, nu, nv);
                        sunhat_brim(&sh, lod);
                        pm->fixed = mb_end(0);
                        mb_begin(0);
                        Band rb = {{0.375f, 0.215f, 0.045f}, 0.1f, 0.022f, 0.004f, haired};
                        Surf r = {band_fn, &rb, NULL, WHITE, false, true, false};
                        surf_build(&r, nu, 3);
                        pm->tint = mb_end(0);
                        break;
                    }
                    case 4: {   // sports headband across the forehead
                        Band b = {{0.26f, 0.13f, -0.04f}, 0.12f, 0.006f, 0.012f, haired};
                        mb_begin(0);
                        Surf s = {band_fn, &b, NULL, WHITE, false, true, false};
                        surf_build(&s, nu, far ? 2 : 4);
                        pm->tint = mb_end(0);
                        if (!far) {
                            Band st = {{0.31f, 0.18f, 0.01f}, 0.025f, 0.02f, 0.0f, haired};
                            mb_begin(0);
                            Surf t = {band_fn, &st, NULL, rgb(250, 250, 250), false, true, false};
                            surf_build(&t, nu, 1);
                            pm->fixed = mb_end(0);
                        }
                        break;
                    }
                    case 5: {   // ribbon bow clipped on at the side, bouncing on its knot
                        mb_begin(0);
                        V3 k = skull(BOW_YAW, BOW_PITCH, 1.012f);
                        ellipsoid(v3_add(k, v3(-0.035f, 0.012f, 0)), v3(0.036f, 0.022f, 0.013f), v3(0.1f, 0.3f, 0.35f), seg + 2, WHITE);
                        ellipsoid(v3_add(k, v3(0.035f, 0.012f, 0)), v3(0.036f, 0.022f, 0.013f), v3(0.1f, -0.3f, -0.35f), seg + 2, WHITE);
                        if (!far) {
                            ellipsoid(v3_add(k, v3(-0.014f, -0.02f, 0.004f)), v3(0.01f, 0.024f, 0.006f), v3(0.2f, 0, -0.4f), seg, grey(0.9f));
                            ellipsoid(v3_add(k, v3(0.014f, -0.02f, 0.004f)), v3(0.01f, 0.024f, 0.006f), v3(0.2f, 0, 0.4f), seg, grey(0.9f));
                        }
                        ellipsoid(v3_add(k, v3(0, 0.008f, 0.006f)), v3(0.014f, 0.014f, 0.012f), v3(0, 0, 0), seg, grey(0.86f));
                        pm->dangle = mb_end(0);
                        pm->dangle_tinted = true;
                        pm->pivot = k;
                        pm->swing = 0.5f;
                        break;
                    }
                    case 6: {   // flower crown (unlock): flowers nestled along a line around the head
                        mb_begin(0);
                        static const GXColor petals[4] = {{240, 150, 176, 255}, {250, 248, 244, 255}, {246, 206, 104, 255}, {190, 164, 232, 255}};
                        int n = far ? 5 : 9;
                        for (int i = 0; i < n; i++) {
                            float yaw = TAU_F * i / n + 0.2f;
                            float pitch = rim_at(FLOWER_LINE, yaw);
                            V3 c = skull(yaw, pitch, 1.012f);
                            V3 nrm = v3_norm(v3(c.x / (HX * HX), c.y / (HY * HY), c.z / (HZ * HZ)));
                            flower(c, nrm, 0.03f, petals[i % 4], far ? 4 : seg > 6 ? 6 : seg);
                            if (!far) {
                                float ly = yaw + PI_F / n;
                                V3 lc = skull(ly, rim_at(FLOWER_LINE, ly), 1.006f);
                                ellipsoid(lc, v3(0.018f, 0.006f, 0.01f), v3(0, ly + 1.2f, 0.3f), seg, rgb(112, 168, 92));
                            }
                        }
                        pm->fixed = mb_end(0);
                        break;
                    }
                    case 7: {   // headphones (unlock): band over the crown, cups over the ears
                        mb_begin(0);
                        u16 base = mb_count();
                        int su = lod < PL_MED ? 16 : 8, sv = 6;
                        for (int j = 0; j <= sv; j++)
                            for (int i = 0; i <= su; i++) {
                                float a = lerpf(-1.45f, 1.45f, (float)i / su), b = TAU_F * j / sv;
                                V3 cdir = v3(sinf(a), cosf(a), 0);
                                float out = lerpf(1.035f, 1.2f, smoothstep(0.95f, 1.42f, fabsf(a)));
                                V3 ctr = v3(cdir.x * HX * out, cdir.y * HY * 1.035f, 0);
                                V3 n = v3_add(v3_scale(cdir, cosf(b)), v3(0, 0, sinf(b)));
                                V3 p = v3_add(ctr, v3(n.x * 0.009f, n.y * 0.009f, n.z * 0.015f));
                                mb_vert(p, v3_norm(n), rgb(58, 60, 70));
                            }
                        for (int j = 0; j < sv; j++)
                            for (int i = 0; i < su; i++) {
                                u16 a = base + j * (su + 1) + i, b = a + su + 1;
                                mb_quad(a, b, b + 1, a + 1);
                            }
                        for (int sd = -1; sd <= 1; sd += 2) {
                            Mtx m;
                            mtx_trs_euler(m, v3(sd * HX * 1.0f, -0.012f, 0), v3(0, 0, sd * PI_F * 0.5f), v3(0.038f, 0.02f, 0.044f));
                            mb_cylinder(m, seg + 2, true, rgb(50, 52, 62));
                        }
                        pm->fixed = mb_end(0);
                        mb_begin(0);
                        for (int sd = -1; sd <= 1; sd += 2)
                            ellipsoid(v3(sd * HX * 1.2f, -0.012f, 0), v3(0.022f, 0.048f, 0.052f), v3(0, 0, 0), seg + 2, WHITE);
                        pm->tint = mb_end(0);
                        break;
                    }
                    case 8: {   // party hat (unlock): base seated on the crown of the head
                        mb_begin(0);
                        Mtx m;
                        mtx_trs_euler(m, v3(0.012f, HY * 0.935f, 0), v3(0, 0, -0.2f), v3(0.058f, 0.15f, 0.058f));
                        mb_cone(m, seg + 4, true, WHITE);
                        pm->tint = mb_end(0);
                        if (!far) {
                            mb_begin(0);
                            for (int k = 0; k < 3; k++) {
                                float t = 0.16f + k * 0.26f;
                                Mtx r;
                                V3 c = mtx_apply(m, v3(0, t, 0));
                                float rr = (1 - t) * 0.058f + 0.002f;
                                mtx_trs_euler(r, c, v3(0, 0, -0.2f), v3(1, 1, 1));
                                mb_torus(r, rr, 0.0048f, seg + 4, 4, rgb(252, 252, 250));
                            }
                            pm->fixed = mb_end(0);
                        }
                        mb_begin(0);
                        V3 tip = mtx_apply(m, v3(0, 1, 0));
                        ellipsoid(v3_add(tip, v3(0, 0.011f, 0)), v3(0.022f, 0.022f, 0.022f), v3(0, 0, 0), seg + 2, rgb(248, 206, 80));
                        pm->dangle = mb_end(0);
                        pm->pivot = tip;
                        pm->swing = 1.0f;
                        break;
                    }
                    case 9: {   // crown (unlock): the band seated where the skull is as wide as it
                        mb_begin(0);
                        GXColor gold = rgb(250, 202, 70), deep = rgb(214, 150, 36);
                        Mtx m;
                        mtx_trs_euler(m, v3(0, HY * 0.8f, -0.006f), v3(-0.1f, 0, 0.07f), v3(1, 1, 1));
                        u16 base = mb_count();
                        int su = lod < PL_MED ? 20 : 10;
                        for (int j = 0; j <= 1; j++)
                            for (int i = 0; i <= su; i++) {
                                float a = TAU_F * i / su;
                                float rr = 0.074f;
                                V3 p = v3(sinf(a) * rr, j * 0.03f, cosf(a) * rr);
                                mb_vert(mtx_apply(m, p), mtx_apply_dir(m, v3(sinf(a), 0, cosf(a))), j ? gold : deep);
                            }
                        for (int i = 0; i < su; i++) mb_quad(base + i, base + i + 1, base + su + 2 + i, base + su + 1 + i);
                        for (int k = 0; k < 5; k++) {
                            float a = TAU_F * k / 5;
                            V3 b = mtx_apply(m, v3(sinf(a) * 0.071f, 0.027f, cosf(a) * 0.071f));
                            V3 t = mtx_apply(m, v3(sinf(a) * 0.077f, 0.072f, cosf(a) * 0.077f));
                            Mtx c;
                            mtx_align_y(c, b, t, 0.025f);
                            mb_cone(c, far ? 4 : seg, false, gold);
                            ellipsoid(t, v3(0.009f, 0.009f, 0.009f), v3(0, 0, 0), far ? 4 : seg, rgb(255, 232, 140));
                        }
                        if (!far) {
                            static const GXColor gems[3] = {{214, 52, 80, 255}, {52, 132, 230, 255}, {56, 186, 124, 255}};
                            for (int k = -1; k <= 1; k++) {
                                float a = k * 0.55f;
                                V3 c = mtx_apply(m, v3(sinf(a) * 0.076f, 0.015f, cosf(a) * 0.076f));
                                ellipsoid(c, v3(0.01f, 0.01f, 0.005f), v3(0, a, 0), seg, gems[k + 1]);
                            }
                        }
                        pm->fixed = mb_end(0);
                        break;
                    }
                }
            }
}

// ------------------------------------------------------------------ init

void mtx_basis(Mtx out, V3 x, V3 y, V3 z, V3 pos) {
    out[0][0] = x.x; out[0][1] = y.x; out[0][2] = z.x; out[0][3] = pos.x;
    out[1][0] = x.y; out[1][1] = y.y; out[1][2] = z.y; out[1][3] = pos.y;
    out[2][0] = x.z; out[2][1] = y.z; out[2][2] = z.z; out[2][3] = pos.z;
}

void mtx_align_len(Mtx out, V3 a, V3 b, float len0, float kxz) {
    V3 d = v3_sub(b, a);
    float len = v3_len(d);
    V3 y = len > 1e-6f ? v3_scale(d, 1.0f / len) : v3(0, 1, 0);
    V3 ref = fabsf(y.z) < 0.9f ? v3(0, 0, 1) : v3(1, 0, 0);
    V3 x = v3_norm(v3_cross(y, ref));
    V3 z = v3_cross(x, y);
    mtx_basis(out, v3_scale(x, kxz), v3_scale(y, len / len0), v3_scale(z, kxz), a);
}

void mtx_align_y(Mtx out, V3 a, V3 b, float r) {
    V3 d = v3_sub(b, a);
    float len = v3_len(d);
    V3 y = len > 1e-6f ? v3_scale(d, 1.0f / len) : v3(0, 1, 0);
    V3 ref = fabsf(y.z) < 0.9f ? v3(0, 0, 1) : v3(1, 0, 0);
    V3 x = v3_norm(v3_cross(y, ref));
    V3 z = v3_cross(x, y);
    mtx_basis(out, v3_scale(x, r), v3_scale(y, len), v3_scale(z, r), a);
}


// ------------------------------------------------------------------ glasses
// frames that follow the face's curve just in front of the eyes, with arms back to the ears.
// {lens half width, half height, squareness, rim radius, browline}
static const float GL[PEB_GLASSES][5] = {
    {0}, {0.15f, 0.13f, 2.0f, 0.0042f, 0}, {0.165f, 0.125f, 4.5f, 0.0045f, 0},
    {0.18f, 0.105f, 3.2f, 0.0032f, 0}, {0.165f, 0.12f, 3.0f, 0.0034f, 1}, {0.17f, 0.135f, 2.6f, 0.0048f, 0},
};

static V3 face_pt(float x, float y, float f) { return skull(x / maxf(cosf(y), 0.3f), y, f); }

static void build_glasses(int st) {
    for (int lod = 0; lod < PL_COUNT; lod++) {
        g_pm.glasses[st][lod] = NULL;
        if (lod == PL_FAR) continue;
        const float* g = GL[st];
        FrEyeMetrics m;
        fr_eye_metrics(0, &m);
        int n = lod == PL_HERO ? 28 : lod == PL_FULL ? 16 : 10, seg = lod == PL_HERO ? 6 : 4;
        GXColor frame = rgb(50, 46, 54);
        mb_begin(0);
        V3 pts[33];
        float rad[33];
        for (int sd = -1; sd <= 1; sd += 2) {
            for (int i = 0; i <= n; i++) {
                float a = TAU_F * i / n, c = cosf(a), s = sinf(a);
                // superellipse: rounder or squarer lenses
                float e = 2.0f / g[2];
                float x = g[0] * (c < 0 ? -powf(-c, e) : powf(c, e)), y = g[1] * (s < 0 ? -powf(-s, e) : powf(s, e));
                pts[i] = face_pt(sd * m.ex + x, m.ey + y, 1.085f);
                rad[i] = g[3] * (g[4] > 0 && s > 0.2f ? 2.1f : 1.0f);
            }
            tube(pts, rad, n + 1, seg, frame);
            if (st == 5) {   // sunglasses: dark lenses
                u16 c0 = mb_vert(face_pt(sd * m.ex, m.ey, 1.082f), v3(0, 0, 1), rgb(34, 36, 44));
                for (int i = 0; i < n; i++) {
                    u16 a = mb_vert(pts[i], v3(0, 0, 1), rgb(40, 42, 52)), b = mb_vert(pts[i + 1], v3(0, 0, 1), rgb(40, 42, 52));
                    if (sd > 0) mb_tri(c0, a, b); else mb_tri(c0, b, a);
                }
            }
            // arm from the outer rim back over the ear
            V3 arm[4];
            float ar[4];
            for (int k = 0; k < 4; k++) {
                float t = k / 3.0f;
                float yaw = sd * lerpf((m.ex + g[0]) / cosf(m.ey), 1.42f, t);
                arm[k] = skull(yaw, m.ey + 0.03f + 0.04f * t, lerpf(1.085f, 1.03f, t));
                ar[k] = 0.0036f;
            }
            tube(arm, ar, 4, seg, frame);
        }
        // bridge over the nose
        V3 br[5];
        float brr[5];
        for (int k = 0; k <= 4; k++) {
            float t = k / 4.0f * 2 - 1;
            br[k] = face_pt(t * (m.ex - g[0] + 0.01f), m.ey + 0.03f + 0.02f * (1 - t * t), 1.09f);
            brr[k] = 0.004f;
        }
        tube(br, brr, 5, seg, frame);
        g_pm.glasses[st][lod] = mb_end(0);
    }
}

static void build_earrings(void) {
    for (int lod = 0; lod < PL_COUNT; lod++) {
        g_pm.earrings[lod] = NULL;
        if (lod >= PL_MED) continue;
        mb_begin(0);
        for (int sd = -1; sd <= 1; sd += 2) {
            V3 c = skull(sd * 1.5f, -0.1f, 0.97f);
            V3 lobe = v3(c.x + sd * 0.019f, c.y - 0.022f, c.z + 0.004f);
            ellipsoid(lobe, v3(0.0055f, 0.0055f, 0.0055f), v3(0, 0, 0), lod == PL_HERO ? 8 : 5, rgb(214, 218, 226));
        }
        g_pm.earrings[lod] = mb_end(0);
    }
}

// one builder per call so boot can be sliced
static int s_mstep;
bool pebs_mesh_step(void) {
    int k = s_mstep++;
    if (k == 0) { memset(&g_pm, 0, sizeof g_pm); build_head(); return false; }
    if (k == 1) { build_torso(); return false; }
    if (k == 2) { build_limbs(); return false; }
    k -= 3;
    if (k < PEB_HAIRS - 1) { build_hair_style(k + 1); return false; }
    k -= PEB_HAIRS - 1;
    if (k < FH_SHELLS) { build_facial_hair(k); return false; }
    k -= FH_SHELLS;
    if (k < PEB_HATS - 1) { build_hat(k + 1); return false; }
    k -= PEB_HATS - 1;
    if (k < PEB_GLASSES - 1) { build_glasses(k + 1); if (k == 0) build_earrings(); return false; }
    k -= PEB_GLASSES - 1;
    if (k == 0) {
        for (int lod = 0; lod < PL_COUNT; lod++) {
            for (int l = 0; l < LIMB_COUNT; l++) g_pm.limb_pair[l][lod] = pair_build(g_pm.limb[l][lod], g_pm.limb[l][lod]);
            g_pm.hand_pair[lod] = pair_build(g_pm.hand[0][lod], g_pm.hand[1][lod]);
            g_pm.shoe_pair[lod] = pair_build(g_pm.shoe[lod], g_pm.shoe[lod]);
            g_pm.sole_pair[lod] = pair_build(g_pm.sole[lod], g_pm.sole[lod]);
            // only the pairs are ever drawn
            for (int l = 0; l < LIMB_COUNT; l++) pmesh_free(g_pm.limb[l][lod]);
            pmesh_free(g_pm.hand[0][lod]); pmesh_free(g_pm.hand[1][lod]);
            pmesh_free(g_pm.shoe[lod]); pmesh_free(g_pm.sole[lod]);
        }
        return false;
    }
    if (k == 1) {
        for (int lod = 0; lod < PL_COUNT; lod++) {
            for (int sh = 0; sh < PEB_FACES; sh++) mesh_compact(g_pm.head[sh][lod]);
            mesh_compact(g_pm.neck[lod]);
            mesh_compact(g_pm.pants[lod]);
            for (int e = 0; e < 2; e++) for (int st = 0; st < NOSE_STYLES; st++) mesh_compact(g_pm.nose[e][st][lod]);
            for (int b = 0; b < PEB_BODIES; b++) {
                mesh_compact(g_pm.trim[b][lod]);
                for (int m = 0; m < 3; m++) mesh_compact(g_pm.shirt[b][m][lod]);
            }
            for (int f = 0; f < FH_SHELLS; f++) for (int sh = 0; sh < PEB_FACES; sh++) mesh_compact(g_pm.fhair[f][sh][lod]);
            for (int g = 0; g < PEB_GLASSES; g++) mesh_compact(g_pm.glasses[g][lod]);
            mesh_compact(g_pm.earrings[lod]);
        }
        return false;
    }
    if (k == 2) {
        for (int lod = 0; lod < PL_COUNT; lod++) {
            for (int h = 0; h < PEB_HAIRS; h++)
                for (int t = 0; t < 2; t++) {
                    PartMesh* pm = &g_pm.hair[h][t][lod];
                    mesh_compact(pm->tint); mesh_compact(pm->fixed); mesh_compact(pm->dangle);
                }
            for (int h = 0; h < PEB_HATS; h++)
                for (int v = 0; v < 2; v++) {
                    PartMesh* pm = &g_pm.hat[h][v][lod];
                    mesh_compact(pm->tint); mesh_compact(pm->fixed); mesh_compact(pm->dangle);
                }
        }
        mesh_compact(g_pm.blob);
        compact_done();
        return false;
    }
    return true;
}

void pebs_mesh_init(void) {
    while (!pebs_mesh_step()) {}
}
