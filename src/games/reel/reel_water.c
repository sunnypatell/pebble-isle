// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// the water off the pier: a clear surface you can see into (depth-graded transparency, sky
// reflections by fresnel, sun on the wave faces), caustics on the sand, weed, the old jetty
#include "reel.h"
#include "../../core/mem.h"
#include "../../core/test.h"
#include "../../core/world.h"

// ---- the surface grid: dense over the fishing water, widening rings out to the horizon
#define DX0  48.0f
#define DX1  106.0f
#define DZ0  40.0f
#define DZ1  92.0f
#define DSTEP 1.25f
#define NRING 8
static const float RING_OUT[NRING] = {3, 8, 18, 38, 80, 170, 380, 820};
#define MAXV 80
static float s_gx[MAXV], s_gz[MAXV];
static int s_nx, s_nz;
static Mesh* s_surf;
typedef struct {
    float wave, shine;          // swell strength (none on the coarse rings), how much the sun glints
    float murk, clear;          // optical depth of the water, and how much of the bed may show at all
    float body[3];              // the water's own color
    float inv, steep, glare;    // from the current view: 1 / distance, slope exaggeration, how straight into the sun
} Cell;
static Cell* s_cell;
static u32* s_detail;           // ripple strength per vertex (second color channel): fades with distance
static float s_sky[33][3];
static float s_wx[MAXV][8], s_wz[MAXV][8];           // sine and cosine of each wave along x and z
static u32 s_parity;
static Camera s_seen;           // the view the surface is shaded for
static int s_settle;            // frames until every row has been shaded for it; below zero, none ever was
static u8 s_first[MAXV], s_last[MAXV];               // the columns of each row that view can show

// the sea floor's depth on a fine grid over the fishing water (the terrain query is not cheap)
#define GD_X0 50.0f
#define GD_Z0 43.0f
#define GD_STEP 0.5f
#define GD_NX 113
#define GD_NZ 95
static float* s_gd;
static void build_depth_grid(void);
bool g_under_view = true;

typedef struct { float kx, kz, a, w; } Wave;
static const Wave WAVES[4] = {
    {0.21f, 0.33f, 0.030f, 1.15f},
    {-0.37f, 0.19f, 0.020f, 1.55f},
    {0.55f, -0.41f, 0.011f, 2.10f},
    {-0.13f, 0.71f, 0.008f, 2.60f},
};

// ---- the sea floor
// the caustics lie on the island terrain's own grid, so they never cut into the sand they light
#define BED_ORG  (-84.0f)
#define BED_CELL 1.75f
#define CX0 80               // cells from the terrain's corner: x 56 .. 82, z 47 .. 82
#define CX1 95
#define CZ0 75
#define CZ1 95
static Mesh* s_caus;
static Mesh* s_weed;
static Mesh* s_grass;
static Mesh* s_jetty;
static Mesh* s_bar;
typedef struct { V3 p; float yaw, s, ph; int kind; } Clump;
#define MAX_CLUMPS 40
static Clump s_clump[MAX_CLUMPS];
static int s_nclump;

static Texture s_tx_ripple, s_tx_caustic, s_tx_glint;
Texture g_tx_ring, g_tx_soft;
static GXColor s_tint;

// ---------------------------------------------------------------- small helpers

static inline float fexp(float x) {
    // 2^(x*log2e) via the exponent bits; ~1e-4 relative, plenty for shading
    if (x < -30.0f) return 0;
    float t = x * 1.44269504f;
    int i = (int)t;
    if (t < (float)i) i--;
    float f = t - (float)i;
    float p = 1.0f + f * (0.69314718f + f * (0.24022650f + f * (0.05550411f + f * 0.00961813f)));
    union { float f; s32 i; } u;
    u.f = p;
    u.i += i << 23;
    return u.f;
}

static inline float rsq(float x) {
    float e;
    __asm__("frsqrte %0,%1" : "=f"(e) : "f"(x));
    e *= 1.5f - 0.5f * x * e * e;
    return e * (1.5f - 0.5f * x * e * e);
}

static u32 hash2(int x, int y, int s) {
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u + (u32)s * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
static float h01(int x, int y, int s) { return (hash2(x, y, s) & 0xffffff) / 16777215.0f; }

// tileable value noise on a period-p lattice
static float vnoise(float x, float y, int p, int s) {
    int xi = (int)floorf(x), yi = (int)floorf(y);
    float fx = x - xi, fy = y - yi;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    int x0 = ((xi % p) + p) % p, y0 = ((yi % p) + p) % p, x1 = (x0 + 1) % p, y1 = (y0 + 1) % p;
    float a = h01(x0, y0, s), b = h01(x1, y0, s), c = h01(x0, y1, s), d = h01(x1, y1, s);
    return lerpf(lerpf(a, b, fx), lerpf(c, d, fx), fy);
}

// ---------------------------------------------------------------- textures

static void make_textures(void) {
    const int N = 128;
    u8* px = pi_alloc(N * N * 4, 32, "reel tex scratch");
    // ripples: mid grey with soft crests, tileable
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            float u = x / (float)N, v = y / (float)N;
            float n = 0.6f * vnoise(u * 4, v * 4, 4, 1) + 0.3f * vnoise(u * 8, v * 8, 8, 2) + 0.1f * vnoise(u * 16, v * 16, 16, 3);
            float ridge = 1.0f - fabsf(n * 2 - 1);
            // gentle: the fish and the bed have to read through it
            float g = 128 + (ridge - 0.62f) * 84 + (n - 0.5f) * 28;
            u8 c = (u8)clampf(g, 0, 255);
            u8* q = &px[(y * N + x) * 4];
            q[0] = q[1] = q[2] = q[3] = c;
        }
    tex_create_mip(&s_tx_ripple, N, N, px, GX_TF_I8, true, 5);
    // caustics: bright threads along the borders of drifting cells (worley f2 - f1)
    const int C = 7;
    float cx[49], cy[49];
    for (int j = 0; j < C; j++)
        for (int i = 0; i < C; i++) {
            cx[j * C + i] = (i + 0.15f + 0.7f * h01(i, j, 11)) / C;
            cy[j * C + i] = (j + 0.15f + 0.7f * h01(i, j, 12)) / C;
        }
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            float u = x / (float)N, v = y / (float)N;
            float f1 = 9, f2 = 9;
            for (int k = 0; k < C * C; k++)
                for (int oy = -1; oy <= 1; oy++)
                    for (int ox = -1; ox <= 1; ox++) {
                        float dx = u - (cx[k] + ox), dy = v - (cy[k] + oy);
                        float d = dx * dx + dy * dy;
                        if (d < f1) {
                            f2 = f1;
                            f1 = d;
                        } else if (d < f2) f2 = d;
                    }
            float e = sqrtf(f2) - sqrtf(f1);
            float c = fexp(-e * 38.0f);
            u8* q = &px[(y * N + x) * 4];
            q[0] = q[1] = q[2] = q[3] = (u8)clampf(c * 255, 0, 255);
        }
    tex_create_mip(&s_tx_caustic, N, N, px, GX_TF_I8, true, 5);
    // glints: sparse hard sparkles
    memset(px, 0, N * N * 4);
    for (int k = 0; k < 50; k++) {
        int gx = (int)(h01(k, 1, 31) * N), gy = (int)(h01(k, 2, 31) * N);
        float b = 0.25f + 0.3f * h01(k, 3, 31);
        for (int oy = -2; oy <= 2; oy++)
            for (int ox = -2; ox <= 2; ox++) {
                float d = (float)(ox * ox + oy * oy);
                float c = b * fexp(-d * 0.9f);
                u8* q = &px[(((gy + oy + N) % N) * N + (gx + ox + N) % N) * 4];
                q[0] = q[1] = q[2] = q[3] = (u8)clampf(q[0] + c * 255, 0, 255);
            }
    }
    tex_create_mip(&s_tx_glint, N, N, px, GX_TF_I8, true, 4);
    // ring: a soft annulus with a bright inner lip
    const int R = 64;
    for (int y = 0; y < R; y++)
        for (int x = 0; x < R; x++) {
            float dx = (x + 0.5f) / R * 2 - 1, dy = (y + 0.5f) / R * 2 - 1;
            float d = sqrtf(dx * dx + dy * dy);
            float a = fexp(-(d - 0.86f) * (d - 0.86f) * 260.0f) + 0.35f * fexp(-(d - 0.72f) * (d - 0.72f) * 180.0f);
            u8* q = &px[(y * R + x) * 4];
            q[0] = q[1] = q[2] = 255;
            q[3] = (u8)clampf(a * 255, 0, 255);
        }
    tex_create_mip(&g_tx_ring, R, R, px, GX_TF_IA8, false, 4);
    // soft: gaussian blob for shadows and glows
    for (int y = 0; y < R; y++)
        for (int x = 0; x < R; x++) {
            float dx = (x + 0.5f) / R * 2 - 1, dy = (y + 0.5f) / R * 2 - 1;
            float d = dx * dx + dy * dy;
            float a = d >= 1 ? 0 : fexp(-d * 3.2f) * (1 - d);
            u8* q = &px[(y * R + x) * 4];
            q[0] = q[1] = q[2] = 255;
            q[3] = (u8)clampf(a * 255, 0, 255);
        }
    tex_create_mip(&g_tx_soft, R, R, px, GX_TF_IA8, false, 4);
    pi_free(px);
}

// ---------------------------------------------------------------- direct draws

static int s_dd_n;
void dd_begin(const Texture* t, u8 prim, int nverts) {
    s_dd_n = nverts;
    if (nverts <= 0 || gfx_in_shadow_pass()) {
        s_dd_n = 0;
        return;
    }
    Mtx view;
    gfx_view_mtx(view);
    GX_LoadPosMtxImm(view, GX_PNMTX1);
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
    tex_bind(t ? t : &g_tex_white, GX_TEXMAP0);
    GX_SetNumTevStages(1);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_RASC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_Begin(prim, GX_VTXFMT1, (u16)nverts);
    gfx_count(prim == GX_QUADS ? (u32)nverts / 2 : (u32)maxf(0, nverts - 2), 1);
}

void dd_v(V3 p, GXColor c, float u, float v) {
    if (s_dd_n <= 0) return;
    s_dd_n--;
    GX_Position3f32(p.x, p.y, p.z);
    GX_Color4u8(c.r, c.g, c.b, c.a);
    GX_TexCoord2f32(u, v);
}

void dd_end(void) {
    // gx needs exactly the promised count
    while (s_dd_n > 0) dd_v(v3(0, -100, 0), rgba(0, 0, 0, 0), 0, 0);
}

// ---------------------------------------------------------------- build

static void build_grid_lines(void) {
    s_nx = s_nz = 0;
    for (int k = NRING - 1; k >= 0; k--) s_gx[s_nx++] = DX0 - RING_OUT[k];
    for (float x = DX0; x <= DX1 + 0.01f; x += DSTEP) s_gx[s_nx++] = x;
    for (int k = 0; k < NRING; k++) s_gx[s_nx++] = DX1 + RING_OUT[k];
    for (int k = NRING - 1; k >= 0; k--) s_gz[s_nz++] = DZ0 - RING_OUT[k];
    for (float z = DZ0; z <= DZ1 + 0.01f; z += DSTEP) s_gz[s_nz++] = z;
    for (int k = 0; k < NRING; k++) s_gz[s_nz++] = DZ1 + RING_OUT[k];
}

// the island's sea bed is only modelled out to x and z 84, so the bottom drops out of sight before that
#define BED_END 84.0f
static float look_depth(float x, float z) {
    if (fabsf(x) > 190 || fabsf(z) > 190) return 30.0f;
    // over the deck the height query answers with the planks: take the bed just off them
    bool deck = fabsf(x - PIER_CX) < 8.0f && z > 40.0f && z < 46.3f;
    float d = water_depth(x, deck ? 46.3f : z);
    return d > 0 ? d + 6.0f * maxf(smoothstep(73.0f, BED_END - 1.0f, x), smoothstep(73.0f, BED_END - 1.0f, z)) : 0;
}

static void build_surface(void) {
    build_grid_lines();
    int nv = s_nx * s_nz;
    s_cell = pi_alloc(sizeof(Cell) * nv, 32, "reel water cells");
    s_detail = pi_alloc(sizeof(u32) * nv, 32, "reel water detail");
    mb_begin(0);
    for (int j = 0; j < s_nz; j++)
        for (int i = 0; i < s_nx; i++) {
            float x = s_gx[i], z = s_gz[j];
            static const float shallow[3] = {22, 112, 128}, deep[3] = {12, 56, 98};
            float far = maxf(maxf(DX0 - x, x - DX1), maxf(DZ0 - z, z - DZ1)), d = look_depth(x, z), sun = saturate(world_shade(x, z));
            Cell* c = &s_cell[j * s_nx + i];
            *c = (Cell){.wave = 1.0f - smoothstep(0.0f, 18.0f, far), .murk = d * 0.27f, .clear = 1.0f - smoothstep(3.7f, 4.7f, d)};
            if (c->wave < 0.001f) c->wave = 0;
            c->shine = 1.6f * sun * c->wave;
            for (int k = 0; k < 3; k++) c->body[k] = lerpf(shallow[k], deep[k], saturate(d / 5.0f)) * (0.8f + 0.2f * sun);
            mb_vert(v3(x, 0, z), v3(0, 1, 0), rgba(30, 90, 120, 200));
        }
    // wave tables: the x part never changes, the z part turns with time by angle addition
    for (int w = 0; w < 4; w++) {
        for (int i = 0; i < s_nx; i++) {
            s_wx[i][w * 2] = sinf(WAVES[w].kx * s_gx[i]);
            s_wx[i][w * 2 + 1] = cosf(WAVES[w].kx * s_gx[i]);
        }
        for (int j = 0; j < s_nz; j++) {
            s_wz[j][w * 2] = sinf(WAVES[w].kz * s_gz[j]);
            s_wz[j][w * 2 + 1] = cosf(WAVES[w].kz * s_gz[j]);
        }
    }
    memset(s_first, 0, sizeof s_first);
    memset(s_last, s_nx - 1, sizeof s_last);
    s_settle = -1;
    for (int j = 0; j < s_nz - 1; j++)
        for (int i = 0; i < s_nx - 1; i++) {
            int a = j * s_nx + i;
            // cells wholly under dry land never show
            if (s_cell[a].murk <= 0 && s_cell[a + 1].murk <= 0 && s_cell[a + s_nx].murk <= 0 && s_cell[a + s_nx + 1].murk <= 0) continue;
            mb_quad(a + s_nx, a + s_nx + 1, a + 1, a);
        }
    s_surf = mb_end(0);
}

static float bed_y(float x, float z) { return world_island_height(x, z); }

static void build_caustics(void) {
    const int nx = CX1 - CX0 + 1, nz = CZ1 - CZ0 + 1;
    mb_begin(0);
    for (int j = 0; j < nz; j++)
        for (int i = 0; i < nx; i++) {
            float x = BED_ORG + (CX0 + i) * BED_CELL, z = BED_ORG + (CZ0 + j) * BED_CELL, d = water_depth(x, z);
            // brightest in the sunny shallows, gone by the channel floor
            float k = world_shade(x, z) * fexp(-d * 0.45f) * smoothstep(0.05f, 0.5f, d) * 0.42f;
            u8 c = (u8)clampf(k * 255, 0, 255);
            mb_vert(v3(x, bed_y(x, z) + 0.03f, z), v3(0, 1, 0), rgba(c, (u8)(c * 0.97f), (u8)(c * 0.86f), 255));
        }
    for (int j = 0; j < nz - 1; j++)
        for (int i = 0; i < nx - 1; i++) {
            u16 a = (u16)(j * nx + i), r = a + 1, f = a + nx, q = a + nx + 1;
            // the terrain splits its cells along alternating diagonals
            if (((CX0 + i + CZ0 + j) & 1) == 0) mb_tri(a, q, r), mb_tri(a, f, q);
            else mb_tri(a, f, r), mb_tri(r, f, q);
        }
    s_caus = mb_end(0);
}

// a clump of kelp: tapered ribbons with a gentle s-curve, dark at the root, golden at the tips
static void build_weed(void) {
    mb_begin(0);
    Rng r = {0x5eed};
    int blades = 7;
    for (int b = 0; b < blades; b++) {
        float a = b * TAU_F / blades + rng_range(&r, -0.3f, 0.3f);
        float rad = rng_range(&r, 0.05f, 0.22f);
        float h = rng_range(&r, 0.9f, 1.6f), w = rng_range(&r, 0.07f, 0.11f);
        float bend = rng_range(&r, 0.15f, 0.4f), ph = rng_range(&r, 0, TAU_F);
        V3 base = v3(cosf(a) * rad, 0, sinf(a) * rad);
        V3 side = v3(-sinf(a + 0.8f), 0, cosf(a + 0.8f));
        u16 prev[2] = {0, 0};
        const int SEG = 8;
        for (int s = 0; s <= SEG; s++) {
            float t = s / (float)SEG;
            float off = bend * sinf(t * 2.4f + ph) * t;
            V3 c = v3(base.x + cosf(a) * off, t * h, base.z + sinf(a) * off);
            float ww = w * (1.0f - 0.75f * t) * (0.6f + 0.4f * sinf(t * PI_F + 0.4f));
            GXColor col = color_lerp(rgb(46, 62, 30), rgb(150, 150, 70), powf(t, 1.3f));
            V3 n = v3(cosf(a), 0.2f, sinf(a));
            u16 v0 = mb_vert(v3_add(c, v3_scale(side, -ww)), n, col);
            u16 v1 = mb_vert(v3_add(c, v3_scale(side, ww)), n, col);
            if (s > 0) {
                mb_quad(prev[0], prev[1], v1, v0);
                mb_quad(v0, v1, prev[1], prev[0]);
            }
            prev[0] = v0;
            prev[1] = v1;
        }
    }
    s_weed = mb_end(0);
    // short sea grass tufts for the sandbar
    mb_begin(0);
    for (int b = 0; b < 14; b++) {
        float a = rng_range(&r, 0, TAU_F), rad = rng_range(&r, 0, 0.35f);
        float h = rng_range(&r, 0.18f, 0.36f), w = 0.025f;
        V3 base = v3(cosf(a) * rad, 0, sinf(a) * rad);
        V3 side = v3(-sinf(a), 0, cosf(a));
        V3 tip = v3_add(base, v3(cosf(a) * 0.06f, h, sinf(a) * 0.06f));
        GXColor c0 = rgb(70, 92, 48), c1 = rgb(150, 160, 90);
        V3 n = v3(0, 1, 0);
        u16 v0 = mb_vert(v3_add(base, v3_scale(side, -w)), n, c0), v1 = mb_vert(v3_add(base, v3_scale(side, w)), n, c0);
        u16 v2 = mb_vert(tip, n, c1);
        mb_tri(v0, v1, v2);
        mb_tri(v1, v0, v2);
    }
    s_grass = mb_end(0);
}

// the old jetty: a line of weathered posts off the pier's east corner, algae at the waterline
#define NPOST 6
static const float POST[NPOST][4] = {      // x, z, top, radius
    {87.6f, 49.4f, 1.15f, 0.19f}, {88.3f, 51.6f, 0.95f, 0.18f}, {88.9f, 53.9f, 0.55f, 0.17f},
    {89.7f, 56.2f, 0.82f, 0.18f}, {90.3f, 58.3f, 0.35f, 0.16f}, {86.5f, 52.4f, 0.25f, 0.15f},
};

static void build_jetty(void) {
    mb_begin(0);
    for (int p = 0; p < NPOST; p++) {
        float x = POST[p][0], z = POST[p][1], top = POST[p][2], r = POST[p][3];
        float bed = bed_y(x, z) - 0.2f;
        const int SEG = 10, RINGS = 9;
        u16 base = mb_count();
        for (int k = 0; k < RINGS; k++) {
            float y = lerpf(bed, top, k / (float)(RINGS - 1));
            for (int s = 0; s <= SEG; s++) {
                float a = s * TAU_F / SEG;
                float wob = 1.0f + 0.06f * sinf(a * 3 + p) + (k == RINGS - 1 ? -0.12f : 0);
                V3 n = v3(cosf(a), 0, sinf(a));
                // weathered silver-brown wood, green-black algae from the bed to just above the waterline
                float alg = 1.0f - smoothstep(0.05f, 0.3f, y);
                GXColor c = color_lerp(rgb(132, 116, 96), rgb(108, 96, 82), h01(s, k, p));
                c = color_lerp(c, rgb(40, 56, 34), alg * 0.85f);
                if (y > 0.0f && y < 0.18f && h01(s * 7, k, p) > 0.6f) c = rgb(214, 208, 190);   // barnacles
                mb_vert(v3(x + n.x * r * wob, y, z + n.z * r * wob), n, c);
            }
        }
        for (int k = 0; k < RINGS - 1; k++)
            for (int s = 0; s < SEG; s++) {
                u16 a = base + k * (SEG + 1) + s;
                mb_quad(a, a + SEG + 1, a + SEG + 2, a + 1);
            }
        // weathered top
        u16 c = mb_vert(v3(x, top + 0.02f, z), v3(0, 1, 0), rgb(150, 136, 114));
        for (int s = 0; s < SEG; s++) {
            u16 a = base + (RINGS - 1) * (SEG + 1) + s;
            mb_tri(c, a + 1, a);
        }
    }
    // what is left of the stringers: a weathered beam across the two tallest posts
    {
        V3 a = v3(87.6f, 0.8f, 49.4f), b = v3(88.3f, 0.7f, 51.6f), d = v3_sub(b, a);
        Mtx m;
        mtx_trs_local(m, v3_lerp(a, b, 0.5f), v3(0, atan2f(d.x, d.z), 0.06f), v3(0.09f, 0.13f, v3_len(d) + 0.4f));
        mb_rounded_box(m, v3(1, 1, 1), 0.02f, 1, rgb(118, 102, 84));
    }
    s_jetty = mb_end(0);
}

// the sandbar's dry crown: pale sand with wind ripples, fading out where the water thins over it
#define BAR_X 64.8f
#define BAR_Z 72.2f
static void build_bar(void) {
    enum { RINGS = 7, SEG = 28 };
    mb_begin(0);
    for (int k = 0; k <= RINGS; k++)
        for (int s = 0; s <= SEG; s++) {
            float a = s * TAU_F / SEG, r = 3.6f * k / RINGS;
            float x = BAR_X + cosf(a) * r, z = BAR_Z + sinf(a) * r * 1.15f, h = world_island_height(x, z);
            float dry = smoothstep(-0.05f, 0.10f, h + 0.03f * sinf(a * 5 + r));
            float ripple = 0.96f + 0.05f * sinf(x * 9.0f + 2.0f * sinf(z * 1.7f));
            GXColor c = color_scale(color_lerp(rgb(196, 176, 142), rgb(240, 222, 188), dry), ripple);
            c.a = (u8)(255 * smoothstep(-0.12f, 0.0f, h) * (1.0f - smoothstep(0.8f, 1.0f, k / (float)RINGS)));
            mb_vert(v3(x, maxf(h, 0) + 0.03f, z), v3(0, 1, 0), c);
        }
    for (int k = 0; k < RINGS; k++)
        for (int s = 0; s < SEG; s++) {
            int a = k * (SEG + 1) + s;
            mb_quad(a, a + 1, a + SEG + 2, a + SEG + 1);
        }
    s_bar = mb_end(0);
}

static void place_clumps(void) {
    Rng r = {0xc1a5};
    s_nclump = 0;
    // the weed bed
    for (int k = 0; k < 22 && s_nclump < MAX_CLUMPS; k++) {
        float a = rng_range(&r, 0, TAU_F), d = sqrtf(rng_f(&r));
        float x = 66.5f + cosf(a) * d * 4.4f, z = 55.5f + sinf(a) * d * 3.2f;
        if (water_depth(x, z) < 0.7f) continue;
        float fit = (water_depth(x, z) - 0.05f) / 1.6f;      // no blade breaks the surface
        s_clump[s_nclump++] = (Clump){v3(x, bed_y(x, z) - 0.05f, z), rng_range(&r, 0, TAU_F), minf(rng_range(&r, 0.75f, 1.25f), fit), rng_range(&r, 0, TAU_F), 0};
    }
    // a few at the foot of the pilings and the old posts
    static const float P[][2] = {{72.6f, 46.6f}, {79.4f, 46.7f}, {83.0f, 47.0f}, {88.6f, 51.9f}, {89.4f, 55.6f}, {69.2f, 46.9f}};
    for (int k = 0; k < ARRAY_LEN(P) && s_nclump < MAX_CLUMPS; k++)
        s_clump[s_nclump++] = (Clump){v3(P[k][0], bed_y(P[k][0], P[k][1]) - 0.05f, P[k][1]), rng_range(&r, 0, TAU_F), rng_range(&r, 0.6f, 0.9f), rng_range(&r, 0, TAU_F), 0};
    // sea grass on the sandbar
    for (int k = 0; k < 40 && s_nclump < MAX_CLUMPS; k++) {
        float x = rng_range(&r, 58.0f, 68.0f), z = rng_range(&r, 61.0f, 78.0f);
        float d = water_depth(x, z);
        if (d < 0.3f || d > 2.2f) continue;
        s_clump[s_nclump++] = (Clump){v3(x, bed_y(x, z) - 0.02f, z), rng_range(&r, 0, TAU_F), minf(rng_range(&r, 1.2f, 2.2f), d / 0.4f), rng_range(&r, 0, TAU_F), 1};
    }
}

static void build_sky_lut(void) {
    GXColor hz = world_sky_horizon(), top = world_sky_top();
    for (int e = 0; e <= 32; e++) {
        float t = e / 32.0f;
        float k = powf(t, 0.55f);
        s_sky[e][0] = lerpf(hz.r, top.r, k);
        s_sky[e][1] = lerpf(hz.g, top.g, k);
        s_sky[e][2] = lerpf(hz.b, top.b, k);
    }
}

void water_init(void) {
    build_depth_grid();
    make_textures();
    build_surface();
    build_caustics();
    build_weed();
    build_jetty();
    build_bar();
    place_clumps();
    build_sky_lut();
    s_tint = rgb(18, 86, 104);
    test_log("reel water: grid %dx%d %u tris, caustics %u tris", s_nx, s_nz, (unsigned)s_surf->ntris, (unsigned)s_caus->ntris);
}

void water_free(void) {
    mesh_free(s_surf);
    mesh_free(s_caus);
    mesh_free(s_weed);
    mesh_free(s_grass);
    mesh_free(s_jetty);
    mesh_free(s_bar);
    s_surf = s_caus = s_weed = s_grass = s_jetty = s_bar = NULL;
    pi_free(s_gd);
    s_gd = NULL;
    pi_free(s_cell);
    pi_free(s_detail);
    s_cell = NULL;
    s_detail = NULL;
    tex_free(&s_tx_ripple);
    tex_free(&s_tx_caustic);
    tex_free(&s_tx_glint);
    tex_free(&g_tx_ring);
    tex_free(&g_tx_soft);
}

// ---------------------------------------------------------------- animation

static void build_depth_grid(void) {
    s_gd = pi_alloc(sizeof(float) * GD_NX * GD_NZ, 32, "reel depth grid");
    for (int j = 0; j < GD_NZ; j++)
        for (int i = 0; i < GD_NX; i++) s_gd[j * GD_NX + i] = maxf(0.0f, -world_island_height(GD_X0 + i * GD_STEP, GD_Z0 + j * GD_STEP));
}

float water_depth(float x, float z) {
    float fx = (x - GD_X0) / GD_STEP, fz = (z - GD_Z0) / GD_STEP;
    if (!s_gd || fx < 0 || fz < 0 || fx >= GD_NX - 1 || fz >= GD_NZ - 1) return maxf(0.0f, -world_island_height(x, z));
    int i = (int)fx, j = (int)fz;
    float u = fx - i, v = fz - j;
    const float* g = &s_gd[j * GD_NX + i];
    return lerpf(lerpf(g[0], g[1], u), lerpf(g[GD_NX], g[GD_NX + 1], u), v);
}

float water_height(float x, float z) {
    float h = 0;
    for (int w = 0; w < 4; w++) h += WAVES[w].a * sinf(WAVES[w].kx * x + WAVES[w].kz * z + WAVES[w].w * g_time);
    return h;
}

GXColor water_tint(void) { return s_tint; }

float water_haze(V3 p, V3 eye, float* fres) {
    V3 v = v3_sub(p, eye);
    float l = v3_len(v) + 1e-4f;
    float c = clampf(-v.y / l, 0.05f, 1.0f);
    float oc = 1 - c;
    if (fres) *fres = clampf(0.04f + 1.1f * oc * oc * oc * oc * oc, 0, 0.9f);
    float under = maxf(0, -p.y);
    return 1.0f - fexp(-under * 0.28f / maxf(c, 0.55f));
}

// which columns of each row are in view, with a cell or two to spare; an empty row has first > last
static void find_seen(const Camera* cam) {
    V3 E = cam->eye, f = v3_norm(v3_sub(cam->target, E)), r = v3_norm(v3_cross(f, cam->up)), u = v3_cross(r, f);
    float tv = tanf(cam->fovy * PI_F / 360.0f), th = tv * UI_W / UI_H;
    u8 a[MAXV], b[MAXV];
    for (int j = 0; j < s_nz; j++) {
        float dz = s_gz[j] - E.z, ahead = dz * f.z - E.y * f.y, lo = -2000, hi = 2000;
        // inside the left and right planes, as p + q * dx >= 0
        for (int k = -1; k <= 1; k += 2) {
            float p = th * ahead + k * dz * r.z, q = th * f.x + k * r.x;
            if (q > 1e-3f) lo = maxf(lo, -p / q);
            else if (q < -1e-3f) hi = minf(hi, -p / q);
        }
        // and not wholly below the bottom of the screen
        float p = tv * ahead + dz * u.z - E.y * u.y, q = tv * f.x + u.x;
        bool out = lo > hi || (p + q * lo < 0 && p + q * hi < 0);
        int i0 = 0, i1 = s_nx - 1;
        while (i0 < s_nx - 1 && s_gx[i0 + 1] - E.x < lo) i0++;
        while (i1 > 0 && s_gx[i1 - 1] - E.x > hi) i1--;
        a[j] = (u8)(out ? s_nx : i0);
        b[j] = (u8)(out ? 0 : i1);
    }
    for (int j = 0; j < s_nz; j++) {
        // a triangle reaches into the rows either side of its own
        int i0 = s_nx, i1 = 0;
        for (int k = j > 0 ? j - 1 : 0; k <= j + 1 && k < s_nz; k++) {
            if (a[k] < i0) i0 = a[k];
            if (b[k] > i1) i1 = b[k];
        }
        s_first[j] = (u8)(i0 > 0 && i0 < s_nx ? i0 - 1 : i0);
        s_last[j] = (u8)(i0 < s_nx && i1 < s_nx - 1 ? i1 + 1 : i1);
    }
}

// shape and light of one row. `still`: it was shaded for this very view before, so only the swell moves it
static void shade_row(int j, V3 E, V3 L, GXColor sunc, bool still) {
    const int i0 = s_first[j], i1 = s_last[j], at = j * s_nx;
    if (i0 > i1) return;
    const float vz = s_gz[j] - E.z;
    float P[4], Q[4];
    for (int w = 0; w < 4; w++) {
        float sw = sinf(WAVES[w].w * g_time), cw = cosf(WAVES[w].w * g_time), s0 = s_wz[j][w * 2], c0 = s_wz[j][w * 2 + 1];
        P[w] = WAVES[w].a * (c0 * cw - s0 * sw);
        Q[w] = WAVES[w].a * (s0 * cw + c0 * sw);
    }
    f32* pos = &s_surf->pos[at * 3];
    u8* clr = &s_surf->clr[at * 4];
    for (int i = i0; i <= i1; i++) {
        Cell* v = &s_cell[at + i];
        __builtin_prefetch(v + 3);
        float h = 0, gx = 0, gz = 0;
        if (v->wave > 0) {
            const float* t = s_wx[i];
#define SWELL(w) { float s = t[w * 2], c = t[w * 2 + 1], g = P[w] * c - Q[w] * s; h += P[w] * s + Q[w] * c; gx += WAVES[w].kx * g; gz += WAVES[w].kz * g; }
            SWELL(0) SWELL(1) SWELL(2) SWELL(3)
#undef SWELL
            h *= v->wave;
            pos[i * 3 + 1] = h;
        } else if (still) continue;
        float vx = s_gx[i] - E.x, vy = h - E.y;
        if (!still) {
            float l2 = vx * vx + E.y * E.y + vz * vz, inv = rsq(l2), dist = l2 * inv;
            v->inv = inv;
            // slopes exaggerated so the shading reads from the pier; far off they would only band the sky
            v->steep = v->wave * lerpf(7.0f, 1.6f, smoothstep(14.0f, 60.0f, dist));
            v->glare = (vx * L.x - E.y * L.y + vz * L.z) * inv;
            // ripples fade into the distance, where any texture only tiles into a weave
            s_detail[at + i] = (u32)(255.0f * (1.0f - smoothstep(18.0f, 80.0f, dist))) * 0x01010101u;
        }
        float inv = v->inv, nx = -gx * v->steep, nz = -gz * v->steep, s2 = nx * nx + nz * nz;
        float ny = 1.0f - s2 * (0.5f - 0.375f * s2);         // 1 / sqrt(1 + s2) for slopes this small
        float vn = (vx * nx + vy + vz * nz) * inv * ny, bounce = -2 * vn * ny;
        float c = clampf(-vn, 0.02f, 1.0f), oc = 1 - c, oc2 = oc * oc;
        float F = minf(0.035f + 1.05f * oc2 * oc2 * oc, 0.93f);
        const float* sky = s_sky[(int)(saturate(vy * inv + bounce) * 32.0f)];
        float sp = saturate(v->glare + h * inv * L.y + bounce * (nx * L.x + L.y + nz * L.z));
        sp *= sp;
        sp *= sp;
        sp *= sp;
        sp *= sp;
        sp *= sp * v->shine;
        // transparency: how much of the sand shows through on the way down and back. colors are stored at half
        float own = 1 - F, a = 1, half = 0.5f;
        if (v->clear > 0) {
            float x = v->murk * (1.0f / 32.0f) / maxf(c, 0.24f), T = 1 - x * (1 - x * (0.5f - x * (1.0f / 6.0f)));
            T *= T;                                          // e^-32x by five squarings
            T *= T;
            T *= T;
            T *= T;
            T *= T * v->clear;
            a = 1 - T * own;
            own *= 1 - T;
            half = 0.5f / maxf(a, 0.06f);
        }
        float cr = (v->body[0] * own + sky[0] * F + sp * sunc.r) * half;
        float cg = (v->body[1] * own + sky[1] * F + sp * sunc.g) * half;
        float cb = (v->body[2] * own + sky[2] * F + sp * sunc.b) * half;
        // lace where the water thins over the sand, up to 0.35 deep
        if (v->murk < 0.0945f && v->murk > 0) {
            float f = (1 - v->murk / 0.0945f) * (0.55f + 0.45f * sinf(g_time * 1.7f + s_gx[i] * 0.9f + s_gz[j] * 0.6f));
            cr = lerpf(cr, 122, f * 0.75f);
            cg = lerpf(cg, 122, f * 0.75f);
            cb = lerpf(cb, 118, f * 0.75f);
            a = maxf(a, f * 0.7f);
        }
        u8* q = &clr[i * 4];
        q[0] = (u8)minf(cr, 255);
        q[1] = (u8)minf(cg, 255);
        q[2] = (u8)minf(cb, 255);
        q[3] = (u8)(minf(maxf(a, sp * 0.8f), 1.0f) * 255);
    }
    DCFlushRange(pos + i0 * 3, (i1 - i0 + 1) * 12);
    DCFlushRange(clr + i0 * 4, (i1 - i0 + 1) * 4);
    if (!still) DCFlushRange(s_detail + at + i0, (i1 - i0 + 1) * 4);
}

void water_shade(const Camera* cam) {
    V3 L;
    GXColor sunc, amb;
    gfx_sun_get(&L, &sunc, &amb);
    L = v3_scale(L, -1);
    if (s_settle < 0) {
        // the whole sheet once, so nothing the camera may swing to is ever blank
        for (int j = 0; j < s_nz; j++) shade_row(j, cam->eye, L, sunc, false);
        s_settle = 0;
    }
    if (memcmp(cam, &s_seen, sizeof s_seen)) {
        s_seen = *cam;
        s_settle = 3;
        find_seen(cam);
    } else if (s_settle > 0) s_settle--;
    // a third of the rows each frame: every vertex refreshes at 20 hz, smooth swell hides it
    s_parity = (s_parity + 1) % 3;
    for (int j = (int)s_parity; j < s_nz; j += 3) shade_row(j, cam->eye, L, sunc, s_settle == 0);
    GX_InvVtxCache();
}

// ---------------------------------------------------------------- drawing

static void load_tex_mtx(u32 id, float scale, float rot, float sx, float sz) {
    float c = cosf(rot) / scale, s = sinf(rot) / scale;
    Mtx m = {{c, 0, s, sx}, {-s, 0, c, sz}, {0, 0, 0, 1}};
    GX_LoadTexMtxImm(m, id, GX_MTX2x4);
}

static void bind_grid(const Mesh* m) {
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_NRM, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_CLR0, GX_INDEX16);
    GX_SetArray(GX_VA_POS, m->pos, 12);
    GX_SetArray(GX_VA_NRM, m->nrm, 12);
    GX_SetArray(GX_VA_CLR0, m->clr, 4);
}

static void load_identity_model(void) {
    Mtx view;
    gfx_view_mtx(view);
    GX_LoadPosMtxImm(view, GX_PNMTX0);
    GX_LoadNrmMtxImm(view, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);
}

// drawn before the surface, which then closes round its waterline
static void draw_buoy(void) {
    Mtx b;
    float bob = sinf(g_time * 1.3f) * 0.05f;
    mtx_trs(b, v3(96.5f, water_height(96.5f, 66.0f) + bob - 0.12f, 66.0f), 0.3f, v3(0.55f, 0.55f, 0.55f));
    world_draw_buoy(b, bob);
}

static void draw_clumps(void) {
    gfx_cull(GX_CULL_NONE);
    for (int k = 0; k < s_nclump; k++) {
        Clump* c = &s_clump[k];
        float sway = 0.12f * sinf(g_time * 0.8f + c->ph) + 0.05f * sinf(g_time * 1.9f + c->ph * 2);
        float cy = cosf(c->yaw), sy = sinf(c->yaw), s = c->s;
        // rotation about y, then a shear that bends the blades with the swell
        Mtx m = {{cy * s, sway * s, sy * s, c->p.x}, {0, s, 0, c->p.y}, {-sy * s, sway * 0.6f * s, cy * s, c->p.z}};
        gfx_draw_soft(c->kind ? s_grass : s_weed, m, c->kind ? rgb(200, 210, 180) : WHITE);
    }
    gfx_cull(GX_CULL_BACK);
}

void water_draw_under(void) {
    if (!g_under_view) return;
    Mtx id;
    mtx_identity(id);
    gfx_draw(s_jetty, id, WHITE);
    draw_buoy();
    draw_clumps();
    // caustics: two drifting webs multiplied, added onto the sand
    load_identity_model();
    bind_grid(s_caus);
    float t = g_time;
    load_tex_mtx(GX_TEXMTX0, 4.6f, 0.4f, t * 0.021f, t * 0.012f);
    load_tex_mtx(GX_TEXMTX1, 3.7f, -0.7f, -t * 0.018f, t * 0.015f);
    gfx_blend(BLEND_ADD);
    gfx_depth(true, false);
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(2);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX0);
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX1);
    tex_bind(&s_tx_caustic, GX_TEXMAP0);
    GX_SetNumTevStages(2);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_RASC, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP0, GX_COLORNULL);
    GX_SetTevSwapMode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_CPREV, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_4, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_CallDispList(s_caus->dl, s_caus->dl_size);
    gfx_count(s_caus->ntris, 1);
    gfx_blend(BLEND_OFF);
    gfx_depth(true, true);
}

void water_draw_decor(void) {
    Mtx id;
    mtx_identity(id);
    if (!g_under_view) {
        gfx_draw(s_jetty, id, WHITE);
        draw_buoy();
        return;
    }
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    gfx_draw_unlit(s_bar, id, WHITE);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

void water_draw_surface(void) {
    if (!g_under_view) return;
    water_shade(gfx_current_camera());
    load_identity_model();
    // the list's normal index doubles as the colour index, its colour index as the detail one
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_CLR0, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_CLR1, GX_INDEX16);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR1, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetArray(GX_VA_POS, s_surf->pos, 12);
    GX_SetArray(GX_VA_CLR0, s_surf->clr, 4);
    GX_SetArray(GX_VA_CLR1, s_detail, 4);
    float t = g_time;
    load_tex_mtx(GX_TEXMTX0, 5.0f, 0.3f, t * 0.012f, t * 0.008f);
    load_tex_mtx(GX_TEXMTX1, 3.3f, -0.9f, -t * 0.018f, t * 0.011f);
    load_tex_mtx(GX_TEXMTX2, 3.0f, 1.4f, t * 0.03f, -t * 0.018f);
    gfx_blend(BLEND_ALPHA);
    // no depth write: the fish drawn after it must still show beneath it
    gfx_depth(true, false);
    gfx_cull(GX_CULL_NONE);
    GX_SetNumChans(2);
    GX_SetChanCtrl(GX_COLOR0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_COLOR1, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA1, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(3);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX0);
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX1);
    GX_SetTexCoordGen(GX_TEXCOORD2, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX2);
    tex_bind(&s_tx_ripple, GX_TEXMAP0);
    tex_bind(&s_tx_glint, GX_TEXMAP1);
    GX_SetNumTevStages(5);
    // stages 0/1: each ripple layer eased toward flat grey by the detail channel, into reg1/reg2
    for (int k = 0; k < 2; k++) {
        u8 st = GX_TEVSTAGE0 + k;
        GX_SetTevOrder(st, GX_TEXCOORD0 + k, GX_TEXMAP0, GX_COLOR1A1);
        GX_SetTevSwapMode(st, GX_TEV_SWAP0, GX_TEV_SWAP0);
        GX_SetTevColorIn(st, GX_CC_HALF, GX_CC_TEXC, GX_CC_RASC, GX_CC_ZERO);
        GX_SetTevAlphaIn(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
        GX_SetTevColorOp(st, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, k ? GX_TEVREG2 : GX_TEVREG1);
        GX_SetTevAlphaOp(st, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, k ? GX_TEVREG2 : GX_TEVREG1);
    }
    // stage 2/3: vertex colour (stored at half) times both layers at 2x each
    GX_SetTevOrder(GX_TEVSTAGE2, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE2, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_RASC, GX_CC_C1, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
    GX_SetTevColorOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_4, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevOrder(GX_TEVSTAGE3, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLORNULL);
    GX_SetTevSwapMode(GX_TEVSTAGE3, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE3, GX_CC_ZERO, GX_CC_CPREV, GX_CC_C2, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE3, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevColorOp(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    // stage 4: sparkles, as bright as the water they sit in
    GX_SetTevOrder(GX_TEVSTAGE4, GX_TEXCOORD2, GX_TEXMAP1, GX_COLORNULL);
    GX_SetTevSwapMode(GX_TEVSTAGE4, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE4, GX_CC_ZERO, GX_CC_CPREV, GX_CC_TEXC, GX_CC_CPREV);
    GX_SetTevAlphaIn(GX_TEVSTAGE4, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevColorOp(GX_TEVSTAGE4, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE4, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_CallDispList(s_surf->dl, s_surf->dl_size);
    gfx_count(s_surf->ntris, 1);
    GX_SetNumChans(1);
    gfx_cull(GX_CULL_BACK);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

static void ring_quad(V3 p, float r, GXColor c) {
    dd_v(v3(p.x - r, p.y, p.z - r), c, 0, 0);
    dd_v(v3(p.x + r, p.y, p.z - r), c, 1, 0);
    dd_v(v3(p.x + r, p.y, p.z + r), c, 1, 1);
    dd_v(v3(p.x - r, p.y, p.z + r), c, 0, 1);
}

void water_draw_over(void) {
    if (!g_under_view) return;
    int n = NPOST + 1;
    for (int k = 0; k < MAX_RINGS; k++)
        if (g_ring[k].age < g_ring[k].life) n++;
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    dd_begin(&g_tx_ring, GX_QUADS, n * 4);
    // the swell laps round the old posts and the buoy
    for (int k = 0; k <= NPOST; k++) {
        float x = k < NPOST ? POST[k][0] : 96.5f, z = k < NPOST ? POST[k][1] : 66.0f, r = k < NPOST ? POST[k][3] : 0.30f;
        float w = water_height(x, z), s = r * (1.75f + 0.25f * sinf(g_time * 1.6f + k * 2.1f)) + w;
        ring_quad(v3(x, w + 0.012f, z), s, rgba(236, 246, 250, 150));
    }
    for (int k = 0; k < MAX_RINGS; k++) {
        Ring* r = &g_ring[k];
        if (r->age >= r->life) continue;
        float u = r->age / r->life;
        float rad = r->size * (0.25f + 0.9f * ease_out_cubic(u));
        float a = r->alpha * (1 - u) * (1 - u) * smoothstep(0.0f, 0.08f, u);
        GXColor c = r->kind ? rgba(230, 244, 250, (u8)(a * 170)) : rgba(248, 252, 255, (u8)(a * 230));
        ring_quad(v3(r->p.x, water_height(r->p.x, r->p.z) + 0.015f, r->p.z), rad, c);
    }
    dd_end();
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}
