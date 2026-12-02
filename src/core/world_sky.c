// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// sky: gradient dome, sun and moon, stars, drifting clouds and circling seagulls
#include "world_internal.h"
#include "test.h"

#include <stdlib.h>

#define DOME_SEG 36
static const float DOME_ELEV[] = {-90, -25, -6, -1.5f, 0, 1.5f, 4, 8, 13, 20, 29, 40, 53, 67, 80, 90};
#define DOME_RINGS ARRAY_LEN(DOME_ELEV)
static Mesh* s_dome;
static Mesh* s_stars;
static u8* s_star_base;               // per-star rgba
static float* s_star_ph;
#define NSTARS 240
static Texture s_tex_disc, s_tex_halo, s_tex_moon, s_tex_cirrus;
static Mesh* s_cirrus;

#define CLOUD_VARIANTS 4
static Mesh* s_cloud[CLOUD_VARIANTS];
typedef struct { V3 p; float s; int v; } Cloud;
#define NCLOUDS 10
static Cloud s_clouds[NCLOUDS];

// gulls
static Mesh *s_gull_body, *s_gull_wing[2];
typedef struct { V3 c; float r, h, w, ph; } Gull;
static const Gull GULLS[] = {
    {{-8, 0, -30}, 11, 27, 0.28f, 0.0f},
    {{-8, 0, -30}, 15, 31, 0.22f, 2.1f},
    {{4, 0, 34}, 13, 15, -0.31f, 1.0f},
    {{40, 0, 40}, 9, 11, 0.36f, 3.3f},
    {{30, 0, -26}, 14, 20, -0.25f, 4.4f},
    {{-46, 0, -12}, 10, 19, 0.3f, 5.2f},
};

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
}

static void build_stars(void) {
    Rng r = {0x51a25};
    s_star_base = malloc(NSTARS * 4);
    s_star_ph = malloc(NSTARS * sizeof(float));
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
static void build_clouds(void) {
    static const float PUFFS[CLOUD_VARIANTS][6][4] = {
        {{0, 0.25f, 0, 1.0f}, {-1.2f, 0.05f, 0.1f, 0.75f}, {1.15f, 0.0f, -0.1f, 0.8f}, {0.4f, 0.55f, 0.25f, 0.7f}, {-0.5f, 0.45f, -0.3f, 0.6f}, {2.0f, -0.15f, 0.2f, 0.5f}},
        {{0, 0.2f, 0, 0.9f}, {-1.0f, 0.0f, 0.2f, 0.7f}, {1.0f, 0.05f, 0.0f, 0.65f}, {-0.2f, 0.5f, -0.2f, 0.6f}, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {{0, 0.15f, 0, 0.8f}, {-1.3f, 0.0f, 0.0f, 0.6f}, {1.2f, 0.0f, 0.15f, 0.65f}, {2.2f, -0.1f, -0.1f, 0.45f}, {-2.2f, -0.12f, 0.1f, 0.4f}, {0.3f, 0.45f, 0.1f, 0.55f}},
        {{0, 0.3f, 0, 1.1f}, {-1.1f, 0.05f, 0.4f, 0.8f}, {1.2f, 0.1f, 0.3f, 0.85f}, {0.2f, 0.0f, -0.8f, 0.75f}, {0.3f, 0.75f, 0.0f, 0.65f}, {-1.9f, -0.1f, -0.2f, 0.5f}},
    };
    for (int v = 0; v < CLOUD_VARIANTS; v++) {
        mb_begin(0);
        for (int i = 0; i < 6; i++) {
            const float* p = PUFFS[v][i];
            if (p[3] <= 0) continue;
            Mtx m;
            // squashed puffs sit on a common base so the cloud reads as a flat-bottomed cumulus
            mtx_trs(m, v3(p[0], p[1] * 0.8f + p[3] * 0.1f, p[2]), i * 0.7f, v3(p[3] * 1.15f, p[3] * 0.72f, p[3] * 1.05f));
            mb_sphere(m, 8, 5, WHITE);
        }
        s_cloud[v] = mb_end(0);
    }
    Rng r = {0xc10d5};
    for (int i = 0; i < NCLOUDS; i++) {
        float a = TAU_F * i / NCLOUDS + rng_range(&r, -0.2f, 0.2f);
        float d = (i & 1) ? rng_range(&r, 170, 300) : rng_range(&r, 70, 160);
        s_clouds[i].p = v3(sinf(a) * d, rng_range(&r, 48, 82) + d * 0.08f, cosf(a) * d);
        s_clouds[i].s = rng_range(&r, 9, 15) * (0.8f + d / 400.0f);
        s_clouds[i].v = i % CLOUD_VARIANTS;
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
static float cnoise(float x, float y, int p) {
    int ix = (int)floorf(x), iy = (int)floorf(y);
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
#define CH(a, b) ((wt_hash((((a) % p) + p) % p, (((b) % p) + p) % p + 333) & 1023) / 1023.0f)
    return lerpf(lerpf(CH(ix, iy), CH(ix + 1, iy), fx), lerpf(CH(ix, iy + 1), CH(ix + 1, iy + 1), fx), fy);
#undef CH
}

static void build_cirrus(void) {
    enum { S = 128 };
    static u8 px[S * S * 4];
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            float n = 0, a = 0.55f, tot = 0;
            for (int o = 0; o < 4; o++) {
                int px_ = 2 << o, py = 8 << o;
                n += cnoise(x * (float)px_ / S, y * (float)py / S, px_ > py ? px_ : py) * a;
                tot += a;
                a *= 0.55f;
            }
            n /= tot;
            float v = smoothstep(0.5f, 0.78f, n);
            u8* p = px + (y * S + x) * 4;
            p[0] = p[1] = p[2] = 255;
            p[3] = (u8)(v * 200);
        }
    tex_create(&s_tex_cirrus, S, S, px, GX_TF_IA8, true, true);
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
    Mtx m, tm = {{1, 0, 0, g_wt * 0.004f}, {0, 1, 0, g_wt * 0.0015f}, {0, 0, 1, 0}};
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

void wk_build(void) {
    make_textures();
    build_cirrus();
    build_dome();
    build_stars();
    build_clouds();
    build_gulls();
}

// ---------------------------------------------------------------- per time of day

static GXColor sky_color(V3 d) {
    V3 sun = v3_scale(g_wp.sun_dir, -1);
    float e = d.y;
    GXColor c;
    if (e >= 0) {
        c = color_lerp(g_wp.sky_horizon, g_wp.sky_mid, smoothstep(0.0f, 0.3f, e));
        c = color_lerp(c, g_wp.sky_top, smoothstep(0.18f, 0.95f, e));
    } else {
        c = color_lerp(g_wp.sky_horizon, g_wp.fog, smoothstep(0.0f, -0.08f, e));
    }
    // warm glow toward the sun, strongest along the horizon
    float s = v3_dot(d, v3_norm(sun));
    float sx = v3_dot(v3_norm(v3(d.x, 0, d.z)), v3_norm(v3(sun.x, 0, sun.z)));
    float glow = powf(saturate(s), 8.0f) * 0.75f + powf(saturate(sx * 0.5f + 0.5f), 3.0f) * smoothstep(0.45f, 0.0f, fabsf(e)) * 0.55f;
    c = color_lerp(c, g_wp.sky_glow, saturate(glow));
    return c;
}

void wk_bake(void) {
    Mesh* m = s_dome;
    for (int i = 0; i < m->nverts; i++) {
        V3 d = v3(m->pos[i * 3], m->pos[i * 3 + 1], m->pos[i * 3 + 2]);
        GXColor c = sky_color(d);
        u8* p = &m->clr[i * 4];
        p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = 255;
    }
    DCFlushRange(m->clr, m->nverts * 4);
    V3 L = v3_scale(g_wp.sun_dir, -1);
    for (int v = 0; v < CLOUD_VARIANTS; v++) {
        Mesh* c = s_cloud[v];
        for (int i = 0; i < c->nverts; i++) {
            V3 n = v3(c->nrm[i * 3], c->nrm[i * 3 + 1], c->nrm[i * 3 + 2]);
            float ndl = v3_dot(n, L);
            float k = smoothstep(-0.35f, 0.55f, ndl);
            GXColor col = color_lerp(g_wp.cloud_shadow, g_wp.cloud_lit, k);
            float under = smoothstep(-0.1f, -0.8f, n.y);
            col = color_lerp(col, color_lerp(g_wp.cloud_shadow, g_wp.sky_horizon, 0.25f), under * 0.6f);
            u8* p = &c->clr[i * 4];
            p[0] = col.r; p[1] = col.g; p[2] = col.b; p[3] = 255;
        }
        DCFlushRange(c->clr, c->nverts * 4);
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

void wk_cloud_draw(Mtx xf, int variant) { gfx_draw_unlit(s_cloud[((variant % CLOUD_VARIANTS) + CLOUD_VARIANTS) % CLOUD_VARIANTS], xf, WHITE); }

static void sky_billboard(V3 eye, V3 dir, float R, float size, GXColor c, const Texture* t) {
    gfx_billboard(v3_add(eye, v3_scale(dir, R)), size, size, 0, c, t);
}

static void draw_gulls(void) {
    for (int i = 0; i < ARRAY_LEN(GULLS); i++) {
        const Gull* g = &GULLS[i];
        float a = g_wt * g->w + g->ph;
        V3 p = v3(g->c.x + cosf(a) * g->r, g->h + sinf(g_wt * 0.4f + g->ph) * 1.6f, g->c.z + sinf(a) * g->r);
        if (!wr_visible(p, 2.0f)) continue;
        float dist = wr_dist(p);
        if (dist > 110) continue;
        // tangent of the circle; yaw so local +z follows it
        float dir = g->w > 0 ? 1.0f : -1.0f;
        V3 t = v3(-sinf(a) * dir, 0, cosf(a) * dir);
        float yaw = atan2f(t.x, t.z), bank = -0.38f * dir;
        float cyc = fmodf(g_wt * 0.35f + g->ph, 1.0f);
        float flap = cyc < 0.45f ? sinf(g_wt * 9.0f + g->ph) * 0.55f : 0.12f + 0.04f * sinf(g_wt * 2 + g->ph);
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
    gfx_depth(false, false);
    gfx_cull(GX_CULL_NONE);
    mtx_trs(m, eye, 0, v3(R, R, R));
    gfx_draw_unlit(s_dome, m, WHITE);
    wr_stat(WS_SKY, s_dome);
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
    draw_cirrus(eye, R * 0.9f);

    // clouds: real positions so the island sorts against them; pulled inside zfar when needed
    gfx_depth(true, true);
    wr_fog_apply(g_wp.sky_horizon, cam->zfar * 0.45f, cam->zfar * 1.6f);
    for (int i = 0; i < NCLOUDS; i++) {
        Cloud* c = &s_clouds[i];
        V3 p = c->p;
        float s = c->s, d = v3_dist(p, eye), lim = cam->zfar * 0.85f;
        if (d > lim) {
            float f = lim / d;
            p = v3_add(eye, v3_scale(v3_sub(p, eye), f));
            s *= f;
        }
        if (!wr_visible(p, s * 3.2f)) continue;
        mtx_trs(m, p, 0, v3(s, s, s));
        wk_cloud_draw(m, c->v);
        wr_stat(WS_CLOUDS, s_cloud[c->v]);
    }
    wr_fog_restore();
    draw_gulls();
}
