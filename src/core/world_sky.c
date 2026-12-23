// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// sky: gradient dome, sun and moon, stars, drifting clouds and circling seagulls
#include "world_internal.h"
#include "test.h"

#include <stdlib.h>

#define DOME_SEG 36
static const float DOME_ELEV[] = {-90, -25, -6, -1.5f, 0, 1.5f, 4, 8, 13, 20, 29, 40, 53, 67, 80, 90};
#define DOME_RINGS ARRAY_LEN(DOME_ELEV)
static Mesh *s_dome, *s_dome_lo, *s_wedge[6];   // the dome's wedges share its vertices
static Mesh* s_stars;
static u8* s_star_base;               // per-star rgba
static float* s_star_ph;
#define NSTARS 240
static Texture s_tex_disc, s_tex_halo, s_tex_moon, s_tex_cirrus;
static Mesh* s_cirrus;

// clouds are clusters of soft sprites: noise-shaped puffs lit from above, plus a bank on the horizon
#define CLOUD_TEX 3
static Texture s_tex_cloud[CLOUD_TEX], s_tex_bank;
static Mesh* s_bank;
typedef struct { V3 p; float s; int v; } Cloud;
#define NCLOUDS 15
static Cloud s_clouds[NCLOUDS];

// gulls
static Mesh *s_gull_body, *s_gull_wing[2];
typedef struct { V3 c; float r, h, w, ph; } Gull;
static const Gull GULLS[] = {
    {{-12, 0, -26}, 22, 52, 0.2f, 0.0f},
    {{-12, 0, -26}, 28, 57, -0.16f, 2.1f},
    {{4, 0, 34}, 13, 12, -0.31f, 1.0f},
    {{60, 0, 40}, 10, 11, 0.36f, 3.3f},
    {{40, 0, 2}, 16, 15, -0.25f, 4.4f},
    {{-52, 0, -30}, 10, 30, 0.3f, 5.2f},
    {{-28, 0, 44}, 8, 10, 0.34f, 1.7f},
};

// periodic value noise for the cloud and cirrus textures
static float cnoise(float x, float y, int p) {
    int ix = (int)floorf(x), iy = (int)floorf(y);
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
#define CH(a, b) ((wt_hash((((a) % p) + p) % p, (((b) % p) + p) % p + 333) & 1023) / 1023.0f)
    return lerpf(lerpf(CH(ix, iy), CH(ix + 1, iy), fx), lerpf(CH(ix, iy + 1), CH(ix + 1, iy + 1), fx), fy);
#undef CH
}

// value noise tiling at px cells across and py down (both must divide the texture)
static float cnoise2(float x, float y, int px, int py) {
    int ix = (int)floorf(x), iy = (int)floorf(y);
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
#define CH(a, b) ((wt_hash((((a) % px) + px) % px, (((b) % py) + py) % py + 333) & 1023) / 1023.0f)
    return lerpf(lerpf(CH(ix, iy), CH(ix + 1, iy), fx), lerpf(CH(ix, iy + 1), CH(ix + 1, iy + 1), fx), fy);
#undef CH
}

// ---------------------------------------------------------------- textures

static void make_textures(void) {
    static u8 px[64 * 64 * 4];
    for (int k = 0; k < 3; k++) {
        for (int y = 0; y < 64; y++)
            for (int x = 0; x < 64; x++) {
                float dx = (x + 0.5f) / 32.0f - 1, dy = (y + 0.5f) / 32.0f - 1;
                float r = sqrtf(dx * dx + dy * dy), a, i = 1;
                if (k == 0) a = 1 - smoothstep(0.86f, 0.98f, r);
                else if (k == 1) { float t = saturate(1 - r); a = t * t * (0.6f + 0.4f * t); }
                else {
                    a = 1 - smoothstep(0.86f, 0.98f, r);
                    // soft maria on the moon
                    float m = 0.5f + 0.5f * sinf(dx * 7.1f + 1.3f) * sinf(dy * 6.3f - 0.4f);
                    float spot = smoothstep(0.32f, 0.0f, sqrtf((dx + 0.3f) * (dx + 0.3f) + (dy - 0.2f) * (dy - 0.2f)));
                    i = 1.0f - 0.12f * m - 0.14f * spot;
                }
                u8* p = px + (y * 64 + x) * 4;
                p[0] = p[1] = p[2] = (u8)(i * 255);
                p[3] = (u8)(saturate(a) * 255);
            }
        tex_create(k == 0 ? &s_tex_disc : k == 1 ? &s_tex_halo : &s_tex_moon, 64, 64, px, GX_TF_IA8, false, true);
    }
}

// ---------------------------------------------------------------- build

static V3 dome_dir(int ring, int k) {
    float e = DOME_ELEV[ring] * PI_F / 180.0f, a = TAU_F * k / DOME_SEG;
    return v3(cosf(e) * sinf(a), sinf(e), cosf(e) * cosf(a));
}

static void build_dome_lo(void) {
    static const float E[] = {-90, -8, 0, 3, 9, 20, 38, 62, 90};
    enum { SEG = 18, R = ARRAY_LEN(E) };
    mb_begin(0);
    for (int r = 0; r < R; r++)
        for (int k = 0; k <= SEG; k++) {
            float e = E[r] * PI_F / 180.0f, a = TAU_F * k / SEG;
            V3 d = v3(cosf(e) * sinf(a), sinf(e), cosf(e) * cosf(a));
            mb_vert(d, v3_scale(d, -1), WHITE);
        }
    for (int r = 0; r < R - 1; r++)
        for (int k = 0; k < SEG; k++) {
            u16 a = r * (SEG + 1) + k, b = a + SEG + 1;
            mb_quad(a, a + 1, b + 1, b);
        }
    s_dome_lo = mb_end(0);
}

static void build_dome(void) {
    mb_begin(0);
    for (int r = 0; r < DOME_RINGS; r++)
        for (int k = 0; k <= DOME_SEG; k++) {
            V3 d = dome_dir(r, k);
            mb_vert(d, v3_scale(d, -1), WHITE);
        }
    for (int r = 0; r < DOME_RINGS - 1; r++)
        for (int k = 0; k < DOME_SEG; k++) {
            u16 a = r * (DOME_SEG + 1) + k, b = a + DOME_SEG + 1;
            mb_quad(a, a + 1, b + 1, b);
        }
    s_dome = mb_end(0);
    for (int w = 0; w < 6; w++) {
        mb_begin(0);
        for (int v = 0; v < s_dome->nverts; v++) mb_vert(v3(0, 0, 0), v3(0, 1, 0), WHITE);
        for (int r = 0; r < DOME_RINGS - 1; r++)
            for (int k = w * DOME_SEG / 6; k < (w + 1) * DOME_SEG / 6; k++) {
                u16 a = r * (DOME_SEG + 1) + k, b = a + DOME_SEG + 1;
                mb_quad(a, a + 1, b + 1, b);
            }
        Mesh* m = s_wedge[w] = mb_end(0);
        free(m->pos); free(m->nrm); free(m->clr);
        m->pos = s_dome->pos; m->nrm = s_dome->nrm; m->clr = s_dome->clr;
    }
}

// whether a wedge of the sky can come into a view with this half angle, looking up or down included
static bool wedge_seen(int w, V3 f, float half) {
    float off = fabsf(wrap_pi(atan2f(f.x, f.z) - TAU_F * (w + 0.5f) / 6)) - TAU_F / 12, flat = sqrtf(maxf(1 - f.y * f.y, 0));
    if (off <= 0) return true;
    return (off < PI_F * 0.5f ? asinf(flat * sinf(off)) : acosf(minf(fabsf(f.y), 1))) < half;
}

static void build_stars(void) {
    Rng r = {0x51a25};
    s_star_base = pi_alloc(NSTARS * 4, 8, "sky");
    s_star_ph = pi_alloc(NSTARS * sizeof(float), 8, "sky");
    mb_begin(0);
    for (int i = 0; i < NSTARS; i++) {
        float y = rng_range(&r, 0.08f, 1.0f);
        y = 1 - (1 - y) * (1 - y) * 0.3f - 0.0f;   // bias toward the zenith a little
        y = clampf(rng_range(&r, 0.06f, 1.0f) * 0.5f + y * 0.5f, 0.05f, 0.999f);
        float a = rng_range(&r, 0, TAU_F), rr = sqrtf(1 - y * y);
        V3 d = v3(rr * sinf(a), y, rr * cosf(a));
        V3 right = v3_norm(v3_cross(d, v3(0, 1, 0)));
        if (v3_len(right) < 0.5f) right = v3(1, 0, 0);
        V3 up = v3_cross(right, d);
        float big = rng_f(&r);
        float s = 0.0042f + 0.0065f * big * big * big;
        GXColor c = rng_f(&r) < 0.2f ? rgb(255, 230, 200) : rng_f(&r) < 0.3f ? rgb(200, 220, 255) : WHITE;
        s_star_base[i * 4] = c.r; s_star_base[i * 4 + 1] = c.g; s_star_base[i * 4 + 2] = c.b;
        s_star_base[i * 4 + 3] = (u8)(150 + 105 * big);
        s_star_ph[i] = rng_range(&r, 0, TAU_F);
        V3 n = v3_scale(d, -1);
        for (int q = 0; q < 4; q++) {
            float u = (q == 1 || q == 2) ? 1 : 0, v = q >= 2 ? 1 : 0;
            V3 p = v3_add(d, v3_add(v3_scale(right, (u * 2 - 1) * s), v3_scale(up, (v * 2 - 1) * s)));
            mb_vert_uv(p, n, c, u, v);
        }
        u16 b = i * 4;
        mb_quad(b, b + 1, b + 2, b + 3);
    }
    s_stars = mb_end(0);
}

// a cloud is a cluster of chunky low-poly puffs sitting on a flat-ish base

// density field from a handful of puffs, eroded by noise; light comes from how much cloud sits
// above each texel, so tops glow and bellies go grey
enum { CS = 128 };
static float s_cdens[CS * CS];
static u8 s_cpx[CS * CS * 4];
static float s_cbx[9], s_cby[9], s_cbr[9];
static int s_cnb, s_cvar;

static void cloud_setup(int variant) {
    s_cvar = variant;
    s_cnb = 0;
    u32 h = wt_hash(variant, 777);
    int base = 4 + (h & 1);
    for (int i = 0; i < base; i++) {
        float t2 = (i + 0.5f) / base;
        s_cbx[s_cnb] = 0.16f + 0.68f * t2;
        s_cby[s_cnb] = 0.6f + ((wt_hash(i, variant) & 255) / 255.0f - 0.5f) * 0.06f;
        s_cbr[s_cnb] = 0.13f + 0.08f * sinf(PI_F * t2) + ((wt_hash(i + 9, variant) & 255) / 255.0f) * 0.04f;
        s_cnb++;
    }
    for (int i = 0; i < 3 + variant % 2; i++) {
        s_cbx[s_cnb] = 0.32f + 0.36f * ((wt_hash(i + 30, variant) & 255) / 255.0f);
        s_cby[s_cnb] = 0.38f + 0.1f * ((wt_hash(i + 40, variant) & 255) / 255.0f);
        s_cbr[s_cnb] = 0.13f + 0.07f * ((wt_hash(i + 50, variant) & 255) / 255.0f);
        s_cnb++;
    }
}

// density from a handful of puffs, eroded by noise
static void cloud_dens_row(int y) {
    for (int x = 0; x < CS; x++) {
        float u = (x + 0.5f) / CS, v = (y + 0.5f) / CS, d = 0;
        for (int b = 0; b < s_cnb; b++) {
            float dx = (u - s_cbx[b]) / s_cbr[b], dy = (v - s_cby[b]) / (s_cbr[b] * 0.9f);
            float q = 1 - sqrtf(dx * dx + dy * dy);
            if (q > 0) d += q * q * (3 - 2 * q);
        }
        float n = cnoise(u * 6 + s_cvar * 3, v * 6, 64) * 0.6f + cnoise(u * 14, v * 14 + s_cvar, 64) * 0.4f;
        d = d * 1.05f + (n - 0.5f) * 0.38f - 0.1f;
        d *= smoothstep(0.8f, 0.66f, v);
        d *= smoothstep(0.0f, 0.1f, u) * smoothstep(1.0f, 0.9f, u) * smoothstep(0.0f, 0.12f, v);
        s_cdens[y * CS + x] = saturate(d);
    }
}

// one soft style: a blurred density (no puff edges left to draw arcs), lit from the top and
// greying smoothly toward a flat base, with a soft feathered outline
static void cloud_light_row(int y) {
    for (int x = 0; x < CS; x++) {
        float d = 0, wsum = 0;
        for (int dy = -3; dy <= 3; dy++)
            for (int dx = -3; dx <= 3; dx += 2) {
                int yy = y + dy, xx = x + dx;
                if (yy < 0 || yy >= CS || xx < 0 || xx >= CS) continue;
                float w = 1.0f / (1 + dx * dx * 0.15f + dy * dy * 0.15f);
                d += s_cdens[yy * CS + xx] * w;
                wsum += w;
            }
        d /= wsum;
        float v = (y + 0.5f) / CS;
        // depth into the cloud from above, measured on the blurred field
        float above = 0;
        for (int k = 1; k <= 6; k++) {
            int yy = y - k * 4;
            if (yy >= 0) above += s_cdens[yy * CS + x];
        }
        float light = lerpf(1.0f, 0.68f, smoothstep(0.3f, 0.72f, v)) * (1 - 0.18f * saturate(above / 3.0f));
        u8* q = s_cpx + (y * CS + x) * 4;
        q[0] = q[1] = q[2] = (u8)(saturate(light) * 255);
        q[3] = (u8)(smoothstep(0.04f, 0.7f, d) * 230);
    }
}

static int s_cphase, s_crow;
// one cloud texture at a time, a few rows per call; true after the last
static bool cloud_tex_step(void) {
    int v = s_cphase / 3, ph = s_cphase % 3;
    if (v >= CLOUD_TEX) return true;
    if (ph == 0) {
        if (s_crow == 0 && !s_cnb) cloud_setup(v);
        if (!wr_rows(&s_crow, CS, cloud_dens_row)) return false;
    } else if (ph == 1) {
        if (!wr_rows(&s_crow, CS, cloud_light_row)) return false;
    } else {
        tex_create(&s_tex_cloud[v], CS, CS, s_cpx, GX_TF_IA8, false, true);
        s_cnb = 0;
    }
    s_cphase++;
    return s_cphase >= CLOUD_TEX * 3;
}

// a tileable strip of cumulus resting on the horizon, flat bellies fading into the haze
enum { BANK_W = 128, BANK_H = 32 };
static u8 s_bank_px[BANK_W * BANK_H * 4];
static void bank_row(int y) {
    const int W = BANK_W, H = BANK_H;
    u8* px = s_bank_px;
    for (int x = 0; x < W; x++) {
            float u = (float)x / W, v = (y + 0.5f) / H;
            float top = 0.35f + 0.38f * (cnoise(u * 8, 3.5f, 8) * 0.7f + cnoise(u * 24, 7.5f, 24) * 0.3f);
            float d = smoothstep(top, top + 0.16f, v);
            d *= 0.75f + 0.25f * cnoise(u * 32, v * 4, 32);
            float a = d * smoothstep(1.0f, 0.55f, v);
            float light = 1 - 0.55f * smoothstep(top, top + 0.45f, v);
            u8* q = px + (y * W + x) * 4;
            q[0] = q[1] = q[2] = (u8)(saturate(light) * 255);
            q[3] = (u8)(saturate(a) * 230);
        }
}

static void make_bank_tex(void) {
    tex_create(&s_tex_bank, BANK_W, BANK_H, s_bank_px, GX_TF_IA8, true, true);
    // ring just above the horizon, centered on the camera like the dome
    const int SEG = 40;
    mb_begin(0);
    for (int i = 0; i <= SEG; i++) {
        float a = TAU_F * i / SEG;
        float e0 = -1.0f * PI_F / 180.0f, e1 = 7.5f * PI_F / 180.0f;
        V3 d0 = v3(cosf(e0) * sinf(a), sinf(e0), cosf(e0) * cosf(a)), d1 = v3(cosf(e1) * sinf(a), sinf(e1), cosf(e1) * cosf(a));
        mb_vert_uv(d1, v3_scale(d1, -1), WHITE, 5.0f * i / SEG, 0.0f);
        mb_vert_uv(d0, v3_scale(d0, -1), WHITE, 5.0f * i / SEG, 1.0f);
    }
    for (int i = 0; i < SEG; i++) {
        u16 a = i * 2;
        mb_quad(a, a + 1, a + 3, a + 2);
    }
    s_bank = mb_end(0);
}

static void build_clouds(void) {
    make_bank_tex();
    Rng r = {0xc10d5};
    // three bands: a few big clouds overhead, a ring further out, small ones toward the horizon
    for (int i = 0; i < NCLOUDS; i++) {
        int band = i % 3;
        float a = TAU_F * i / NCLOUDS + rng_range(&r, -0.25f, 0.25f);
        float d = band == 0 ? rng_range(&r, 70, 150) : band == 1 ? rng_range(&r, 170, 280) : rng_range(&r, 300, 430);
        s_clouds[i].p = v3(sinf(a) * d, rng_range(&r, 64, 92) + d * 0.04f, cosf(a) * d);
        s_clouds[i].s = (band == 0 ? rng_range(&r, 11, 15) : band == 1 ? rng_range(&r, 10, 14) : rng_range(&r, 9, 12)) * (0.85f + d / 500.0f);
        s_clouds[i].v = i;
    }
}

static void build_gulls(void) {
    GXColor white = rgb(244, 244, 242), grey = rgb(178, 186, 198), beak = rgb(226, 170, 70), dark = rgb(64, 68, 78);
    Mtx m;
    mb_begin(0);
    mtx_trs(m, v3(0, 0, 0), 0, v3(0.17f, 0.16f, 0.42f)); mb_sphere(m, 6, 4, white);
    mtx_trs(m, v3(0, 0.08f, 0.36f), 0, v3(0.13f, 0.13f, 0.14f)); mb_sphere(m, 5, 4, white);
    mtx_trs_euler(m, v3(0, 0.07f, 0.48f), v3(PI_F * 0.5f, 0, 0), v3(0.035f, 0.13f, 0.035f)); mb_cone(m, 4, false, beak);
    mtx_trs_euler(m, v3(0, 0.02f, -0.45f), v3(-PI_F * 0.5f, 0, 0), v3(0.1f, 0.18f, 0.04f)); mb_cone(m, 3, false, grey);
    s_gull_body = mb_end(0);
    // wings run along local +x (right) or -x (left): a broad inner panel and a swept dark-tipped hand
    for (int side = 0; side < 2; side++) {
        float sx = side ? -1.0f : 1.0f;
        mb_begin(MB_FLAT);
        mtx_trs_euler(m, v3(sx * 0.38f, 0, 0), v3(0, 0, sx * 0.05f), v3(0.76f, 0.035f, 0.34f)); mb_box(m, white);
        mtx_trs_euler(m, v3(sx * 1.0f, 0.03f, -0.06f), v3(0, sx * 0.28f, -sx * 0.12f), v3(0.56f, 0.03f, 0.22f)); mb_box(m, grey);
        mtx_trs_euler(m, v3(sx * 1.32f, 0.06f, -0.14f), v3(0, sx * 0.45f, -sx * 0.15f), v3(0.2f, 0.025f, 0.12f)); mb_box(m, dark);
        s_gull_wing[side] = mb_end(0);
    }
}

// wispy high cloud: stretched noise as alpha on a wide, edge-faded sheet

enum { CIR = 128 };
static u8 s_cir_px[CIR * CIR * 4];
static void cirrus_row(int y) {
    const int S = CIR;
    u8* px = s_cir_px;
    for (int x = 0; x < S; x++) {
            float n = 0, a = 0.55f, tot = 0;
            for (int o = 0; o < 4; o++) {
                int px_ = 2 << o, py = 8 << o;
                n += cnoise2(x * (float)px_ / S, y * (float)py / S, px_, py) * a;
                tot += a;
                a *= 0.55f;
            }
            n /= tot;
            float v = smoothstep(0.5f, 0.78f, n);
            u8* p = px + (y * S + x) * 4;
            p[0] = p[1] = p[2] = 255;
            p[3] = (u8)(v * 200);
        }
}

static void build_cirrus(void) {
    tex_create(&s_tex_cirrus, CIR, CIR, s_cir_px, GX_TF_IA8, true, true);
    enum { G = 6 };
    mb_begin(0);
    for (int j = 0; j <= G; j++)
        for (int i = 0; i <= G; i++) {
            float x = (float)i / G * 2 - 1, z = (float)j / G * 2 - 1;
            float r = sqrtf(x * x + z * z);
            u8 al = (u8)(255 * (1 - smoothstep(0.35f, 0.98f, r)));
            mb_vert_uv(v3(x, 0, z), v3(0, -1, 0), rgba(255, 255, 255, al), x * 1.6f + 2, z * 1.6f + 2);
        }
    for (int j = 0; j < G; j++)
        for (int i = 0; i < G; i++) {
            u16 a = j * (G + 1) + i;
            mb_quad(a, a + G + 1, a + G + 2, a + 1);
        }
    s_cirrus = mb_end(0);
}

static void draw_cirrus(V3 eye, float R) {
    GXColor c = color_lerp(g_wp.cloud_lit, g_wp.sky_horizon, 0.25f);
    c.a = g_wp.stars > 0.5f ? 90 : 255;
    Mtx m, tm = {{1, 0, 0, wr_scroll(0.004f)}, {0, 1, 0, wr_scroll(0.0015f)}, {0, 0, 1, 0}};
    mtx_trs(m, v3(eye.x, eye.y + R * 0.24f, eye.z), 0.4f, v3(R, 1, R));
    wr_load_model(m);
    wr_bind(s_cirrus, s_cirrus->pos, s_cirrus->clr);
    GX_LoadTexMtxImm(tm, GX_TEXMTX4, GX_MTX2x4);
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX4);
    tex_bind(&s_tex_cirrus, GX_TEXMAP0);
    GX_SetNumTevStages(1);
    GX_SetTevKColor(GX_KCOLOR0, c);
    GX_SetTevKColorSel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    GX_SetTevKAlphaSel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_KONST);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    // the konst alpha scales the whole layer down at night
    GX_SetNumTevStages(2);
    GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLORNULL);
    GX_SetTevKAlphaSel(GX_TEVSTAGE1, GX_TEV_KASEL_K0_A);
    GX_SetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_CPREV);
    GX_SetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_APREV, GX_CA_KONST, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gfx_blend(BLEND_ALPHA);
    gfx_cull(GX_CULL_NONE);
    GX_CallDispList(s_cirrus->dl, s_cirrus->dl_size);
    gfx_cull(GX_CULL_BACK);
    gfx_blend(BLEND_OFF);
    wr_count_tris(s_cirrus->ntris);
}

static int s_bstep, s_brow;
static bool s_cirrus_done, s_bank_done;
bool wk_build_step(void) {
    static void (*const STEPS[])(void) = {make_textures, build_cirrus, build_dome, build_dome_lo, build_stars, build_clouds, build_gulls};
    // the sliced texture passes run first: cirrus rows, then the cloud sprites
    if (!s_cirrus_done && !(s_cirrus_done = wr_rows(&s_brow, CIR, cirrus_row))) return false;
    if (s_bstep == 0 && !cloud_tex_step()) return false;
    if (!s_bank_done && !(s_bank_done = wr_rows(&s_brow, BANK_H, bank_row))) return false;
    if (s_bstep < (int)ARRAY_LEN(STEPS)) STEPS[s_bstep++]();
    return s_bstep >= (int)ARRAY_LEN(STEPS);
}

// ---------------------------------------------------------------- per time of day

GXColor wk_sky_color(V3 d) {
    V3 sun = v3_scale(g_wp.sun_dir, -1);
    float e = d.y;
    GXColor c;
    if (e >= 0) {
        c = color_lerp(g_wp.sky_horizon, g_wp.sky_mid, smoothstep(0.0f, 0.3f, e));
        c = color_lerp(c, g_wp.sky_top, smoothstep(0.18f, 0.95f, e));
    } else {
        c = color_lerp(g_wp.sky_horizon, g_wp.fog, smoothstep(0.0f, -0.05f, e));
    }
    // warm glow toward the sun, strongest along the horizon
    float s = v3_dot(d, v3_norm(sun));
    float sx = v3_dot(v3_norm(v3(d.x, 0, d.z)), v3_norm(v3(sun.x, 0, sun.z)));
    float glow = powf(saturate(s), 8.0f) * 0.75f + powf(saturate(sx * 0.5f + 0.5f), 3.0f) * smoothstep(0.45f, 0.0f, fabsf(e)) * 0.55f;
    if (e < 0) glow *= smoothstep(-0.05f, 0.0f, e);
    c = color_lerp(c, g_wp.sky_glow, saturate(glow));
    return c;
}

void wk_bake(void) {
    for (int dm = 0; dm < 2; dm++) {
        Mesh* m = dm ? s_dome_lo : s_dome;
        for (int i = 0; i < m->nverts; i++) {
            V3 d = v3(m->pos[i * 3], m->pos[i * 3 + 1], m->pos[i * 3 + 2]);
            GXColor c = wk_sky_color(d);
            u8* p = &m->clr[i * 4];
            p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = 255;
        }
        DCFlushRange(m->clr, m->nverts * 4);
    }
}

// ---------------------------------------------------------------- update / draw

void wk_update(void) {
    for (int i = 0; i < NCLOUDS; i++) {
        s_clouds[i].p.x += DT * 0.9f;
        if (s_clouds[i].p.x > 330) s_clouds[i].p.x -= 660;
    }
    if (g_wp.stars > 0) {
        Mesh* m = s_stars;
        for (int i = 0; i < NSTARS; i++) {
            float tw = 0.7f + 0.3f * sinf(g_wt * (1.3f + (i % 7) * 0.4f) + s_star_ph[i]);
            u8 a = (u8)(s_star_base[i * 4 + 3] * tw * g_wp.stars);
            for (int q = 0; q < 4; q++) m->clr[(i * 4 + q) * 4 + 3] = a;
        }
        DCFlushRange(m->clr, m->nverts * 4);
    }
}

// two-tone sprite shading: lerp(shade, lit, texture light), alpha = texture density * vertex alpha
static void cloud_tev(const Texture* t, GXColor lit, GXColor shade) {
    Mtx id;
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
    tex_bind(t, GX_TEXMAP0);
    GX_SetNumTevStages(1);
    GX_SetTevColor(GX_TEVREG1, shade);
    GX_SetTevKColor(GX_KCOLOR0, lit);
    GX_SetTevKColorSel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_C1, GX_CC_KONST, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

// one cloud: four or five overlapping puffs facing the camera
static void cloud_sprites(V3 p, float s, int v, GXColor lit, GXColor shade, float alpha) {
    Mtx view;
    gfx_view_mtx(view);
    float hz = smoothstep(150, 520, v3_dist(p, wr_eye())) * 0.55f;
    lit = color_lerp(lit, g_wp.sky_horizon, hz);
    shade = color_lerp(shade, g_wp.sky_horizon, hz);
    int n = wr_detail() >= 2 ? 3 : 4 + (v & 1);
    for (int k = 0; k < n; k++) {
        u32 h = wt_hash(k, v * 13 + 5);
        float ox = ((float)k / (n - 1) - 0.5f) * 2.4f * s + ((h & 255) / 255.0f - 0.5f) * 0.6f * s;
        float oy = ((h >> 8 & 255) / 255.0f) * 0.45f * s - (k == 0 || k == n - 1 ? 0.25f * s : 0);
        float oz = (((h >> 16) & 255) / 255.0f - 0.5f) * 0.8f * s;
        float w = s * (2.6f + 1.3f * sinf(PI_F * (k + 0.5f) / n)) * (0.85f + 0.3f * ((h >> 24) & 255) / 255.0f);
        V3 c = v3(p.x + ox, p.y + oy, p.z + oz);
        guVector q;
        guVecMultiply(view, &c, &q);
        float hw = w * 0.5f, hh = w * 0.36f;
        bool flip = (h >> 3) & 1;
        cloud_tev(&s_tex_cloud[(v + k) % CLOUD_TEX], lit, shade);
        u8 a = (u8)(clampf(alpha, 0, 1) * 255);
        GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
        GX_Position3f32(q.x - hw, q.y + hh, q.z); GX_Color4u8(255, 255, 255, a); GX_TexCoord2f32(flip ? 1 : 0, 0);
        GX_Position3f32(q.x + hw, q.y + hh, q.z); GX_Color4u8(255, 255, 255, a); GX_TexCoord2f32(flip ? 0 : 1, 0);
        GX_Position3f32(q.x + hw, q.y - hh, q.z); GX_Color4u8(255, 255, 255, a); GX_TexCoord2f32(flip ? 0 : 1, 1);
        GX_Position3f32(q.x - hw, q.y - hh, q.z); GX_Color4u8(255, 255, 255, a); GX_TexCoord2f32(flip ? 1 : 0, 1);
        GX_End();
        wr_count_tris(2);
    }
}

void wk_cloud_draw(Mtx xf, int variant) {
    V3 p = v3(xf[0][3], xf[1][3], xf[2][3]);
    float s = sqrtf(xf[0][0] * xf[0][0] + xf[1][0] * xf[1][0] + xf[2][0] * xf[2][0]);
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    cloud_sprites(p, s, variant, g_wp.cloud_lit, g_wp.cloud_shadow, 1.0f);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

static void draw_bank(V3 eye, float R) {
    Mtx m;
    mtx_trs(m, eye, 0.7f, v3(R, R, R));
    wr_load_model(m);
    wr_bind(s_bank, s_bank->pos, s_bank->clr);
    GXColor lit = color_lerp(g_wp.cloud_lit, g_wp.sky_horizon, 0.22f), shade = color_lerp(g_wp.cloud_shadow, g_wp.sky_horizon, 0.38f);
    cloud_tev(&s_tex_bank, lit, shade);
    // cloud_tev set direct mode; the bank is an indexed mesh with the model matrix above
    wr_load_model(m);
    wr_bind(s_bank, s_bank->pos, s_bank->clr);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    gfx_blend(BLEND_ALPHA);
    gfx_cull(GX_CULL_NONE);
    GX_CallDispList(s_bank->dl, s_bank->dl_size);
    gfx_cull(GX_CULL_BACK);
    gfx_blend(BLEND_OFF);
    wr_count_tris(s_bank->ntris);
}

static void sky_billboard(V3 eye, V3 dir, float R, float size, GXColor c, const Texture* t) {
    gfx_billboard(v3_add(eye, v3_scale(dir, R)), size, size, 0, c, t);
}

static void draw_gulls(void) {
    for (int i = 0; i < ARRAY_LEN(GULLS); i++) {
        const Gull* g = &GULLS[i];
        float a = g_wt * g->w + g->ph;
        V3 p = v3(g->c.x + cosf(a) * g->r, g->h + sinf(g_wt * 0.4f + g->ph) * 1.6f, g->c.z + sinf(a) * g->r);
        // one crossing right in front of the camera lifts over it
        float near = v3_dist_xz(p, wr_eye());
        p.y += 9 * (1 - smoothstep(3, 16, near)) * smoothstep(14, 4, fabsf(p.y - wr_eye().y));
        if (!wr_visible(p, 2.0f)) continue;
        float dist = wr_dist(p);
        if (dist > 70 * wr_lod() || wr_detail() >= 2) continue;
        // tangent of the circle; yaw so local +z follows it
        float dir = g->w > 0 ? 1.0f : -1.0f;
        V3 t = v3(-sinf(a) * dir, 0, cosf(a) * dir);
        float yaw = atan2f(t.x, t.z), bank = -0.38f * dir;
        float cyc = fmodf(g_wt * 0.35f + g->ph, 1.0f);
        float beat = smoothstep(0, 0.09f, cyc) * smoothstep(0.5f, 0.38f, cyc);
        float flap = lerpf(0.12f + 0.04f * sinf(g_wt * 2 + g->ph), sinf(g_wt * 9.0f + g->ph) * 0.55f, beat);
        Mtx body, wing, local;
        float s = 1.1f;
        mtx_trs_euler(body, p, v3(0.05f, yaw, bank), v3(s, s, s));
        gfx_draw(s_gull_body, body, WHITE);
        wr_stat(WS_GULLS, s_gull_body);
        wr_stat(WS_GULLS, s_gull_wing[0]);
        wr_stat(WS_GULLS, s_gull_wing[1]);
        for (int side = 0; side < 2; side++) {
            float sx = side ? -1.0f : 1.0f;
            mtx_trs_euler(local, v3(sx * 0.12f, 0.05f, 0.05f), v3(0, 0, sx * flap), v3(1, 1, 1));
            mtx_mul(wing, body, local);
            gfx_draw(s_gull_wing[side], wing, WHITE);
        }
        (void)dist;
    }
}

void wk_draw(void) {
    const Camera* cam = gfx_current_camera();
    V3 eye = cam->eye;
    float R = clampf(cam->zfar * 0.8f, 20.0f, 1200.0f);
    Mtx m;
    gfx_fog_off();
    gfx_backdrop(true);
    gfx_depth(true, false);
    gfx_cull(GX_CULL_NONE);
    mtx_trs(m, eye, 0, v3(R, R, R));
    V3 f = v3_norm(v3_sub(cam->target, eye));
    float vx, vy, vw, vh;
    gfx_viewport_get(&vx, &vy, &vw, &vh);
    float half = atanf(tanf(cam->fovy * PI_F / 360.0f) * sqrtf(1 + vw * vw / (vh * vh))) + 0.03f;   // out to the corners
    if (wr_detail() >= 2) { gfx_draw_unlit(s_dome_lo, m, WHITE); wr_stat(WS_SKY, s_dome_lo); }
    for (int w = 0; w < 6 && wr_detail() < 2; w++)
        if (wedge_seen(w, f, half)) { gfx_draw_unlit(s_wedge[w], m, WHITE); wr_stat(WS_SKY, s_wedge[w]); }
    gfx_cull(GX_CULL_BACK);

    V3 sun = v3_scale(g_wp.sun_dir, -1);
    float k = R / 400.0f;
    gfx_blend(BLEND_ADD);
    if (g_wp.stars > 0.01f) {
        mtx_trs(m, eye, 0, v3(R * 0.97f, R * 0.97f, R * 0.97f));
        gfx_draw_tex(s_stars, m, &g_tex_dot, WHITE, false);
    }
    if (g_wp.moon > 0.01f) {
        V3 md = v3_norm(sun);
        sky_billboard(eye, md, R * 0.9f, g_wp.halo_size * k, g_wp.sun_halo, &s_tex_halo);
        gfx_blend(BLEND_ALPHA);
        sky_billboard(eye, md, R * 0.89f, g_wp.sun_size * k, g_wp.sun_disc, &s_tex_moon);
        gfx_blend(BLEND_ADD);
    } else if (sun.y > -0.08f) {
        sky_billboard(eye, sun, R * 0.9f, g_wp.halo_size * k, g_wp.sun_halo, &s_tex_halo);
        sky_billboard(eye, sun, R * 0.9f, g_wp.halo_size * 0.35f * k, with_alpha(g_wp.sun_halo, 0.7f), &s_tex_halo);
        sky_billboard(eye, sun, R * 0.89f, g_wp.sun_size * k, g_wp.sun_disc, &s_tex_disc);
    }
    gfx_blend(BLEND_OFF);
    draw_bank(eye, R * 0.95f);
    draw_cirrus(eye, R * 0.9f);

    // clouds: sorted far to near
    int order[NCLOUDS];
    float dist[NCLOUDS];
    for (int i = 0; i < NCLOUDS; i++) {
        order[i] = i;
        dist[i] = v3_dist(s_clouds[i].p, eye);
    }
    for (int i = 1; i < NCLOUDS; i++)
        for (int j = i; j > 0 && dist[order[j]] > dist[order[j - 1]]; j--) { int t = order[j]; order[j] = order[j - 1]; order[j - 1] = t; }
    gfx_blend(BLEND_ALPHA);
    for (int k = 0; k < NCLOUDS; k++) {
        Cloud* c = &s_clouds[order[k]];
        V3 p = c->p;
        float s = c->s, d = dist[order[k]], lim = cam->zfar * 0.85f;
        if (d > lim) {
            float f = lim / d;
            p = v3_add(eye, v3_scale(v3_sub(p, eye), f));
            s *= f;
        }
        if (!wr_visible(p, s * 4.0f)) continue;
        // clouds low over the horizon thin out into the haze
        float elev = (p.y - eye.y) / maxf(v3_dist(p, eye), 1.0f);
        float fade = smoothstep(0.03f, 0.22f, elev) * (1.0f - 0.25f * smoothstep(250, 420, d));
        if (fade < 0.02f) continue;
        cloud_sprites(p, s, c->v, g_wp.cloud_lit, g_wp.cloud_shadow, fade);
        Mesh fake = {0};
        fake.ntris = 10;
        wr_stat(WS_CLOUDS, &fake);
    }
    gfx_backdrop(false);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
    wr_fog_restore();
    wr_gull_light(true);
    draw_gulls();
    wr_gull_light(false);
}
