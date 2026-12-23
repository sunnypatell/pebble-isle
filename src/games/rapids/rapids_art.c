// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// river run art: generated textures, wet rocks, inflatable rafts and their crews, paddles,
// speed gates, logs and overhanging branches, bank vegetation, spectators at the finish,
// wakes, mist off the drops and the falls, and light shafts in the caves
#include "rapids.h"
#include "../../core/app.h"
#include "../../core/crowd.h"
#include "../../core/fx.h"
#include "../../core/mem.h"
#include "../../core/test.h"
#include "../../core/world.h"

Texture g_tx_foam, g_tx_ripple, g_tx_rock, g_tx_grain, g_tx_bed, g_tx_puff, g_tx_fern, g_tx_beam, g_tx_fall, g_tx_banner, g_tx_glint, g_tx_ramp;
float g_shake;
int g_star = -1;
u32 g_cost[8];
static u32 s_cost_shown[8];

void art_log_cost(void) {
    test_log("rapids cost: bank=%u bed=%u water=%u rock=%u veg=%u raft=%u peb=%u other=%u", (unsigned)s_cost_shown[0], (unsigned)s_cost_shown[1],
             (unsigned)s_cost_shown[2], (unsigned)s_cost_shown[3], (unsigned)s_cost_shown[4], (unsigned)s_cost_shown[5], (unsigned)s_cost_shown[6],
             (unsigned)s_cost_shown[7]);
}
static void cost_frame(void) {
    memcpy(s_cost_shown, g_cost, sizeof g_cost);
    memset(g_cost, 0, sizeof g_cost);
}

// ---------------------------------------------------------------- noise

static u32 hash3(int x, int y, u32 seed) {
    u32 h = (u32)x * 0x8da6b343u ^ (u32)y * 0xd8163841u ^ seed * 0xcb1ab31fu;
    h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
    return h;
}
static float hf(int x, int y, u32 seed) { return (hash3(x, y, seed) & 0xffff) / 65535.0f * 2.0f - 1.0f; }

float rn_noise2(float x, float y, u32 seed) {
    int xi = (int)floorf(x), yi = (int)floorf(y);
    float fx = x - xi, fy = y - yi;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    float a = hf(xi, yi, seed), b = hf(xi + 1, yi, seed), c = hf(xi, yi + 1, seed), d = hf(xi + 1, yi + 1, seed);
    return lerpf(lerpf(a, b, fx), lerpf(c, d, fx), fy);
}

float rn_fbm2(float x, float y, int oct, u32 seed) {
    float s = 0, a = 1, n = 0;
    for (int i = 0; i < oct; i++) {
        s += rn_noise2(x, y, seed + i * 101u) * a;
        n += a;
        a *= 0.5f;
        x *= 2.03f;
        y *= 2.03f;
    }
    return s / n;
}

// tileable value noise with period p
static float tnoise(float x, float y, int px, int py, u32 seed) {
    int xi = (int)floorf(x), yi = (int)floorf(y);
    float fx = x - xi, fy = y - yi;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    int x0 = ((xi % px) + px) % px, y0 = ((yi % py) + py) % py, x1 = (x0 + 1) % px, y1 = (y0 + 1) % py;
    float a = hf(x0, y0, seed), b = hf(x1, y0, seed), c = hf(x0, y1, seed), d = hf(x1, y1, seed);
    return lerpf(lerpf(a, b, fx), lerpf(c, d, fx), fy);
}
static float tfbm(float u, float v, int fx, int fy, int oct, u32 seed) {
    float s = 0, a = 1, n = 0;
    for (int i = 0; i < oct; i++) {
        s += tnoise(u * fx, v * fy, fx, fy, seed + i * 77u) * a;
        n += a;
        a *= 0.5f;
        fx *= 2;
        fy *= 2;
    }
    return s / n;
}

// a bright line wherever a noise field crosses zero
static float crest(float n, float sharp) {
    float c = saturate(1.0f - fabsf(n) * sharp);
    return c * c;
}

// ---------------------------------------------------------------- textures

static u8* s_tmp;

static void put(int w, int x, int y, float r, float g, float b, float a) {
    u8* p = &s_tmp[(y * w + x) * 4];
    p[0] = (u8)clampf(r * 255, 0, 255);
    p[1] = (u8)clampf(g * 255, 0, 255);
    p[2] = (u8)clampf(b * 255, 0, 255);
    p[3] = (u8)clampf(a * 255, 0, 255);
}
// intensity maps: gx's i8 format is read from the alpha channel
static void put_i(int w, int x, int y, float i) { put(w, x, y, i, i, i, i); }

// chipped stone: the upper envelope of one leaning plane per cell, tileable over nx by ny cells
typedef struct { float x, y, h, gx, gy; } Chip;
static float chipped(const Chip* cell, int nx, int ny, float u, float v) {
    u *= nx;
    v *= ny;
    int x0 = (int)floorf(u), y0 = (int)floorf(v);
    float top = -9;
    for (int j = y0 - 2; j <= y0 + 2; j++)
        for (int i = x0 - 2; i <= x0 + 2; i++) {
            const Chip* c = &cell[(j + 4 * ny) % ny * nx + (i + 4 * nx) % nx];
            float dx = u - i - c->x, dy = v - j - c->y;
            top = maxf(top, c->h - sqrtf(dx * dx + dy * dy) + dx * c->gx + dy * c->gy);
        }
    return top;
}

// layered rock: a relief of chipped beds lit from the sky, with shade under every ledge
static void rock_texture(void) {
    enum { N = 128 };
    static const int GRID[2][2] = {{3, 7}, {7, 14}};
    static Chip cell[2][7 * 14];
    for (int k = 0; k < 2; k++)
        for (int y = 0; y < GRID[k][1]; y++)
            for (int x = 0; x < GRID[k][0]; x++) {
                u32 q = 75 + 16 * k;
                cell[k][y * GRID[k][0] + x] = (Chip){0.5f + 0.45f * hf(x, y, q), 0.5f + 0.45f * hf(x, y, q + 2), 0.35f * hf(x, y, q + 4),
                                                     0.6f * hf(x, y, q + 6), 0.6f * hf(x, y, q + 8)};
            }
    float* h = pi_alloc(N * N * sizeof(float), 32, "rapids rock relief");
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            float u = (float)x / N, v = (float)y / N;
            float wu = u + 0.05f * tfbm(u, v, 3, 3, 3, 71), wv = v + 0.04f * tfbm(u, v, 3, 4, 3, 73);
            h[y * N + x] = chipped(cell[0], 3, 7, wu, wv) + 0.35f * chipped(cell[1], 7, 14, wu, wv) + 0.14f * tfbm(u, v, 2, 20, 2, 93) +
                           0.12f * tfbm(u, v, 8, 8, 3, 95);
        }
#define H(X, Y) h[((Y) & (N - 1)) * N + ((X) & (N - 1))]
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            float gx = (H(x + 1, y) - H(x - 1, y)) * (N / 16.0f), gy = (H(x, y + 1) - H(x, y - 1)) * (N / 16.0f), mean = 0;
            for (int j = -6; j <= 6; j += 3)
                for (int i = -6; i <= 6; i += 3) mean += H(x + i, y + j);
            float r = 0.74f - 0.28f * clampf(gy, -1.4f, 1.4f) - 0.15f * clampf(gx, -1.4f, 1.4f) + 0.6f * clampf(H(x, y) - mean / 25.0f, -0.4f, 0.2f);
            put_i(N, x, y, maxf(r, 0.12f));
        }
#undef H
    pi_free(h);
}

static void make_textures(void) {
    s_tmp = pi_alloc(128 * 128 * 4, 32, "rapids tex scratch");
    // foam: torn lace stretched along the flow (v), the water showing through its holes
    for (int y = 0; y < 128; y++)
        for (int x = 0; x < 128; x++) {
            float u = x / 128.0f, v = y / 128.0f, lace = tfbm(u, v, 24, 10, 3, 37);
            float thick = crest(tfbm(u + 0.02f * lace, v + 0.03f * lace, 7, 3, 3, 31), 4.2f);
            float thin = crest(tfbm(u - 0.02f * lace, v, 13, 6, 2, 35), 3.4f);
            float a = saturate(1.15f * thick + 0.75f * thin * (0.35f + 0.65f * smoothstep(-0.25f, 0.2f, tfbm(u, v, 12, 3, 2, 39))));
            a = a * (0.72f + 0.28f * smoothstep(-0.3f, 0.2f, lace)) + 0.2f * smoothstep(0.5f, 0.9f, tnoise(u * 64, v * 40, 64, 40, 41));
            float i = 0.9f + 0.1f * lace;
            put(128, x, y, i, i, i, saturate(a));
        }
    tex_create_mip(&g_tx_foam, 128, 128, s_tmp, GX_TF_IA8, true, 5);
    // ripples: a net of light on calm water, mid grey on average
    for (int y = 0; y < 128; y++)
        for (int x = 0; x < 128; x++) {
            float u = x / 128.0f, v = y / 128.0f, wu = u + 0.03f * tfbm(u, v, 4, 4, 2, 71), wv = v + 0.03f * tfbm(u, v, 4, 4, 2, 73);
            put_i(128, x, y, 0.45f + 0.12f * crest(tfbm(wu, wv, 5, 5, 2, 53), 3.0f) + 0.06f * crest(tfbm(wu, wv, 11, 8, 2, 57), 2.6f));
        }
    tex_create_mip(&g_tx_ripple, 128, 128, s_tmp, GX_TF_I8, true, 5);
    // sun glitter: sparse flecks, a little wider across the flow than along it
    memset(s_tmp, 0, 64 * 64 * 4);
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            if ((hash3(x, y, 61) & 0xffff) > 0xffff * 3 / 100) continue;
            for (int dx = -1; dx <= 1; dx++) {
                float g = dx == 0 ? 1.0f : 0.45f;
                u8* p = &s_tmp[(y * 64 + ((x + dx + 64) & 63)) * 4];
                u8 v = (u8)(g * 255);
                if (v > p[3]) p[0] = p[1] = p[2] = p[3] = v;
            }
        }
    tex_create_mip(&g_tx_glint, 64, 64, s_tmp, GX_TF_I8, true, 3);
    // a plain ramp, sampled along the depth axis to fade things with distance
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 32; x++) put_i(32, x, y, smoothstep(0.0f, 1.0f, x / 31.0f));
    tex_create(&g_tx_ramp, 32, 8, s_tmp, GX_TF_I8, false, true);
    rock_texture();
    tex_create_mip(&g_tx_rock, 128, 128, s_tmp, GX_TF_I8, true, 5);
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float u = x / 64.0f, v = y / 64.0f;
            float r = 0.72f + 0.17f * tfbm(u, v, 7, 7, 3, 79) + 0.07f * tnoise(u * 32, v * 32, 32, 32, 83);
            put_i(64, x, y, r);
        }
    tex_create_mip(&g_tx_grain, 64, 64, s_tmp, GX_TF_I8, true, 4);
    // riverbed: rounded pebbles with dark gaps
    for (int y = 0; y < 128; y++)
        for (int x = 0; x < 128; x++) {
            float best = 9, second = 9, shade = 0;
            int cx = x / 16, cy = y / 16;
            for (int j = -1; j <= 1; j++)
                for (int i = -1; i <= 1; i++) {
                    int gx = cx + i, gy = cy + j;
                    int wx = (gx + 8) % 8, wy = (gy + 8) % 8;
                    float px = gx * 16 + 8 + hf(wx, wy, 91) * 6, py = gy * 16 + 8 + hf(wx, wy, 93) * 6;
                    float dx = x - px, dy = y - py, d = sqrtf(dx * dx + dy * dy);
                    if (d < best) { second = best; best = d; shade = hf(wx, wy, 97); }
                    else if (d < second) second = d;
                }
            float edge = smoothstep(0.0f, 3.5f, second - best);
            float r = (0.72f + 0.2f * shade) * (0.45f + 0.55f * edge);
            put_i(128, x, y, r);
        }
    tex_create_mip(&g_tx_bed, 128, 128, s_tmp, GX_TF_I8, true, 5);
    // soft puff for spray, mist and foam patches
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float dx = (x - 31.5f) / 31.5f, dy = (y - 31.5f) / 31.5f, d = sqrtf(dx * dx + dy * dy);
            float n = rn_fbm2(x * 0.12f, y * 0.12f, 3, 101);
            float a = saturate(1.0f - d) * saturate(1.0f - d);
            a *= 0.7f + 0.3f * n;
            put(64, x, y, 1, 1, 1, a);
        }
    tex_create_mip(&g_tx_puff, 64, 64, s_tmp, GX_TF_IA8, false, 4);
    // fern frond: a stem with tapering leaflets, alpha cut out
    memset(s_tmp, 0, 64 * 64 * 4);
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float v = y / 63.0f, u = (x - 31.5f) / 31.5f;
            float half = 0.85f * sinf(PI_F * minf(1.0f, v * 1.15f)) * (1.0f - 0.3f * v);
            float leaflet = 0.5f + 0.5f * cosf(v * 46.0f - fabsf(u) * 5.0f);
            float in = fabsf(u) < half * (0.55f + 0.45f * leaflet) ? 1.0f : 0.0f;
            if (fabsf(u) < 0.05f) in = 1;
            float g = 0.75f + 0.25f * rn_noise2(x * 0.3f, y * 0.3f, 107);
            put(64, x, y, 0.5f * g, 0.78f * g, 0.35f * g, in);
        }
    tex_create_mip(&g_tx_fern, 64, 64, s_tmp, GX_TF_RGB5A3, false, 4);
    // light beam: bright core, soft edges, fading toward the water
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 32; x++) {
            float u = (x - 15.5f) / 15.5f, v = y / 63.0f;
            float a = expf(-u * u * 3.0f) * (0.35f + 0.65f * (1 - v)) * smoothstep(0.0f, 0.12f, v) * smoothstep(0.0f, 0.2f, 1 - v);
            a *= 0.8f + 0.2f * rn_noise2(x * 0.5f, y * 0.15f, 113);
            put(32, x, y, 1, 0.97f, 0.88f, a);
        }
    tex_create_mip(&g_tx_beam, 32, 64, s_tmp, GX_TF_IA8, false, 3);
    // falling water: vertical streaks, tileable down the sheet
    for (int y = 0; y < 128; y++)
        for (int x = 0; x < 64; x++) {
            float u = x / 64.0f, v = y / 128.0f;
            float st = tfbm(u, v, 16, 2, 4, 127);
            float a = smoothstep(-0.4f, 0.3f, st) * 0.55f + 0.45f;
            float i = 0.9f + 0.1f * st;
            put(64, x, y, i, i, i, a);
        }
    tex_create_mip(&g_tx_fall, 64, 128, s_tmp, GX_TF_IA8, true, 4);
    // banners: speed gate chevrons on top, chequered finish below
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 64; x++) {
            float i;
            if (y < 16) {
                // two arrows to a repeat, pointing down at the water: this way, under here
                int fx = x % 32, tip = y + (fx < 16 ? 15 - fx : fx - 16);
                i = y == 0 || y == 15 ? 0.3f : tip % 16 < 8 ? 1.0f : 0.58f;
            } else i = ((x / 8) + ((y - 16) / 8)) & 1 ? 0.1f : 0.97f;
            put(64, x, y, i, i, i, 1);
        }
    tex_create_mip(&g_tx_banner, 64, 32, s_tmp, GX_TF_RGB565, true, 3);
    pi_free(s_tmp);
    s_tmp = NULL;
}

static void free_textures(void) {
    Texture* ts[] = {&g_tx_foam, &g_tx_ripple, &g_tx_rock, &g_tx_grain, &g_tx_bed, &g_tx_puff, &g_tx_fern, &g_tx_beam, &g_tx_fall, &g_tx_banner, &g_tx_glint, &g_tx_ramp};
    for (int i = 0; i < ARRAY_LEN(ts); i++) tex_free(ts[i]);
}

// ---------------------------------------------------------------- meshes

#define ROCK_U 12
static float s_rim[4][ROCK_U + 1];   // each boulder's outline at the waterline
static Mesh *s_rock[4][2], *s_tube, *s_tube_lo, *s_floor, *s_lid, *s_shaft, *s_blade, *s_pole, *s_banner, *s_finish, *s_buoy, *s_log, *s_trunk, *s_leaves, *s_fern, *s_beam, *s_ghost_crew;

static void mtx_basis(Mtx m, V3 x, V3 y, V3 z, V3 p) {
    m[0][0] = x.x; m[0][1] = y.x; m[0][2] = z.x; m[0][3] = p.x;
    m[1][0] = x.y; m[1][1] = y.y; m[1][2] = z.y; m[1][3] = p.y;
    m[2][0] = x.z; m[2][1] = y.z; m[2][2] = z.z; m[2][3] = p.z;
}

// a boulder: displaced sphere, wet and dark near the waterline (local y = 0), dry above
static void build_rock(int v, int mossy) {
    mb_begin(0);
    enum { U = ROCK_U, W = 7 };
    u16 base = mb_count();
    for (int j = 0; j <= W; j++) {
        float b = (float)j / W;
        float ph = lerpf(-0.75f, 1.0f, b) * PI_F * 0.5f;
        for (int i = 0; i <= U; i++) {
            float a = TAU_F * i / U;
            float ca = cosf(a), sa = sinf(a);
            float n = rn_fbm2(ca * 1.9f + v * 3.1f, sa * 1.9f + sinf(ph) * 1.8f, 3, 200 + v * 7) * 0.42f;
            float r = cosf(ph) * (1.0f + n);
            float y = sinf(ph) * (1.0f + n * 0.6f);
            if (v == 1) { y *= 0.45f; r *= 1.15f; }
            if (v == 2) { y *= 1.0f; r *= 0.85f - 0.25f * saturate(y); }
            if (v == 3) r *= 1.0f + 0.25f * cosf(a * 2.0f);
            V3 p = v3(ca * r, y * (v == 2 ? 1.1f : 0.9f), sa * r);
            V3 nn = v3_norm(v3(ca * cosf(ph), sinf(ph) * 1.2f, sa * cosf(ph)));
            float wet = 1.0f - smoothstep(0.05f, 0.22f, p.y);
            float shade = 0.78f + 0.22f * rn_noise2(p.x * 3.0f, p.z * 3.0f + p.y * 2.0f, 211);
            GXColor c = color_scale(rgb(240, 236, 228), shade * (1.0f - 0.4f * wet));
            if (mossy && nn.y > 0.45f && p.y > 0.25f) c = color_lerp(c, rgb(120, 168, 92), smoothstep(0.45f, 0.8f, nn.y));
            mb_vert_uv(p, nn, c, 5.0f * i / U, p.y * 1.2f + 0.3f);
            if (j == 3) s_rim[v][i] = r;
        }
    }
    for (int j = 0; j < W; j++)
        for (int i = 0; i < U; i++) {
            u16 a = (u16)(base + j * (U + 1) + i), b = (u16)(a + 1), c = (u16)(a + U + 2), d = (u16)(a + U + 1);
            mb_quad(a, d, c, b);
        }
    s_rock[v][mossy] = mb_end();
}

static float tube_x(float a) { float c = cosf(a); return 0.68f * signf(c) * powf(fabsf(c), 0.78f); }
static float tube_z(float a) { float s = sinf(a); return 1.14f * signf(s) * powf(fabsf(s), 0.85f); }

static Mesh* build_tube(int NA, int NT, bool thwarts) {
    mb_begin(0);
    for (int i = 0; i <= NA; i++) {
        float a = TAU_F * i / NA;
        float x = tube_x(a), z = tube_z(a);
        float kick = powf(fabsf(z) / 1.14f, 3.0f);
        float cy = 0.2f + 0.12f * kick, r = 0.2f + 0.02f * kick;
        float a2 = TAU_F * (i + 0.01f) / NA;
        V3 tan = v3_norm(v3(tube_x(a2) - x, 0, tube_z(a2) - z));
        V3 out = v3(tan.z, 0, -tan.x);
        if (out.x * x + out.z * z < 0) out = v3_scale(out, -1);
        for (int j = 0; j <= NT; j++) {
            float b = TAU_F * j / NT;
            V3 n = v3_add(v3_scale(out, cosf(b)), v3(0, sinf(b), 0));
            V3 p = v3(x + n.x * r, cy + n.y * r, z + n.z * r);
            float sh = 0.72f + 0.28f * saturate(n.y + 0.6f);
            mb_vert(p, n, color_scale(WHITE, sh));
        }
    }
    for (int i = 0; i < NA; i++)
        for (int j = 0; j < NT; j++) {
            u16 a = (u16)(i * (NT + 1) + j), b = (u16)(a + 1), c = (u16)(a + NT + 2), d = (u16)(a + NT + 1);
            mb_quad(a, b, c, d);
        }
    // thwarts across the middle
    for (int k = 0; k < 2 && thwarts; k++) {
        Mtx m;
        mtx_trs_local(m, v3(-0.6f, 0.2f, k ? -0.32f : 0.3f), v3(0, 0, -PI_F * 0.5f), v3(0.12f, 1.2f, 0.12f));
        mb_cylinder(m, 8, false, color_scale(WHITE, 0.92f));
    }
    return mb_end();
}

// a cloth panel one unit wide hanging from y = 0; v picks the pattern, u how often it repeats
static void rod(V3 a, V3 b, float r) {
    V3 y = v3_sub(b, a), x = v3_norm(v3_cross(y, v3(0.2f, 0.1f, 1))), z = v3_norm(v3_cross(x, y));
    Mtx m;
    mtx_basis(m, v3_scale(x, r), y, v3_scale(z, r), a);
    mb_cylinder(m, 6, true, WHITE);
}

// the ghost's two paddlers, plain figures in the places of a real crew
static void build_ghost_crew(void) {
    Mtx m;
    mb_begin(0);
    for (int c = 0; c < 2; c++) {
        float s = c ? -1 : 1;
        V3 at = v3(0.16f * s, 0.1f, c ? 0.42f : -0.66f), grip = v3_add(at, v3(0.06f * s, 0.6f, 0.36f)), blade = v3(1.0f * s, 0.06f, at.z + 0.5f);
        mtx_trs_local(m, at, v3(0.22f, 0, 0), v3(1.2f, 1, 0.9f));
        mb_capsule(m, 0.165f, 0.2f, 10, WHITE);
        mtx_trs_local(m, v3_add(at, v3(0, 0.7f, 0.14f)), v3(0, 0, 0), v3(0.21f, 0.22f, 0.21f));
        mb_sphere(m, 12, 9, WHITE);
        rod(v3_add(at, v3(-0.17f * s, 0.42f, 0.1f)), grip, 0.055f);
        rod(v3_add(at, v3(0.17f * s, 0.42f, 0.1f)), v3_lerp(grip, blade, 0.4f), 0.055f);
        rod(blade, grip, 0.03f);
        mtx_trs_local(m, blade, v3(0, 0, 0.9f * s), v3(0.2f, 0.4f, 0.05f));
        mb_box(m, WHITE);
    }
    s_ghost_crew = mb_end();
}

static Mesh* build_banner(float repeats, float v0, float drop, float sag) {
    mb_begin(0);
    for (int k = 0; k <= 8; k++) {
        float x = k / 8.0f, y = -sag * sinf(PI_F * x);
        mb_vert_uv(v3(x - 0.5f, y, 0), v3(0, 0, -1), WHITE, x * repeats, v0);
        mb_vert_uv(v3(x - 0.5f, y - drop, 0), v3(0, 0, -1), WHITE, x * repeats, v0 + 0.49f);
    }
    for (int k = 0; k < 8; k++) mb_quad((u16)(k * 2), (u16)(k * 2 + 1), (u16)(k * 2 + 3), (u16)(k * 2 + 2));
    return mb_end();
}

#define PADDLE_LEN 1.22f
static void build_raft(void) {
    const int NA = 24;
    // tube: a swept circle round a rounded oval, kicked up at bow and stern
    s_tube = build_tube(NA, 8, true);
    s_tube_lo = build_tube(12, 5, false);
    // floor, rope line and the hardware: not tinted
    mb_begin(0);
    u16 c0 = mb_vert(v3(0, 0.1f, 0), v3(0, 1, 0), rgb(50, 54, 58));
    for (int i = 0; i <= NA; i++) {
        float a = TAU_F * i / NA;
        mb_vert(v3(tube_x(a) * 0.9f, 0.1f, tube_z(a) * 0.92f), v3(0, 1, 0), rgb(58, 62, 66));
    }
    for (int i = 0; i < NA; i++) mb_tri(c0, (u16)(c0 + 2 + i), (u16)(c0 + 1 + i));
    for (int i = 0; i <= NA; i++) {
        float a = TAU_F * i / NA, a2 = TAU_F * (i + 0.01f) / NA;
        float x = tube_x(a), z = tube_z(a);
        V3 tan = v3_norm(v3(tube_x(a2) - x, 0, tube_z(a2) - z));
        V3 out = v3(tan.z, 0, -tan.x);
        if (out.x * x + out.z * z < 0) out = v3_scale(out, -1);
        float kick = powf(fabsf(z) / 1.14f, 3.0f);
        float sag = 0.03f * sinf(a * 8.0f);
        V3 p = v3(x + out.x * 0.215f, 0.2f + 0.12f * kick + sag, z + out.z * 0.215f);
        for (int j = 0; j < 3; j++) {
            float b = TAU_F * j / 3;
            V3 n = v3_add(v3_scale(out, cosf(b)), v3(0, sinf(b), 0));
            mb_vert(v3_add(p, v3_scale(n, 0.024f)), n, rgb(40, 42, 46));
        }
    }
    u16 rb = (u16)(c0 + NA + 2);
    for (int i = 0; i < NA; i++)
        for (int j = 0; j < 3; j++) {
            u16 a = (u16)(rb + i * 3 + j), b = (u16)(rb + i * 3 + (j + 1) % 3), c = (u16)(rb + (i + 1) * 3 + (j + 1) % 3), d = (u16)(rb + (i + 1) * 3 + j);
            mb_quad(a, b, c, d);
        }
    s_floor = mb_end();
    // a lid over the well, drawn into the depth buffer only: the river never shows inside a raft
    mb_begin(0);
    c0 = mb_vert(v3(0, 0.3f, 0), v3(0, 1, 0), WHITE);
    for (int i = 0; i <= NA; i++) mb_vert(v3(tube_x(TAU_F * i / NA), 0.3f + 0.1f * powf(fabsf(tube_z(TAU_F * i / NA)) / 1.14f, 3.0f), tube_z(TAU_F * i / NA)), v3(0, 1, 0), WHITE);
    for (int i = 0; i < NA; i++) mb_tri(c0, (u16)(c0 + 2 + i), (u16)(c0 + 1 + i));
    s_lid = mb_end();
    // paddle: black shaft with a t-grip, the blade separate so it can carry the crew colour
    mb_begin(0);
    Mtx m;
    mtx_trs_local(m, v3(0, 0.34f, 0), v3(0, 0, 0), v3(0.021f, PADDLE_LEN - 0.36f, 0.021f));
    mb_cylinder(m, 6, false, rgb(58, 62, 70));
    mtx_trs_local(m, v3(0, PADDLE_LEN - 0.01f, 0), v3(0, 0, 0), v3(0.12f, 0.042f, 0.045f));
    mb_box(m, rgb(58, 62, 70));
    s_shaft = mb_end();
    mb_begin(0);
    mtx_trs_local(m, v3(0, 0.19f, 0), v3(0, 0, 0), v3(0.19f, 0.38f, 0.024f));
    mb_box(m, WHITE);
    mtx_trs_local(m, v3(0, 0.02f, 0), v3(0, 0, 0), v3(0.14f, 0.05f, 0.026f));
    mb_box(m, WHITE);
    s_blade = mb_end();
    // gate pole (striped) with a float at its foot, and the banner strip
    mb_begin(0);
    for (int k = 0; k < 6; k++) {
        mtx_trs_local(m, v3(0, k * 0.5f, 0), v3(0, 0, 0), v3(0.07f, 0.5f, 0.07f));
        mb_cylinder(m, 8, k == 5, (k & 1) ? rgb(240, 240, 236) : rgb(32, 34, 40));
    }
    mtx_trs_local(m, v3(0, 0.05f, 0), v3(0, 0, 0), v3(0.32f, 0.22f, 0.32f));
    mb_sphere(m, 10, 6, rgb(244, 120, 40));
    s_pole = mb_end();
    // gates average four metres across and hang one panel a crew, arrows as wide as they are tall
    s_banner = build_banner(1.7f / g_nraft, 0.0f, 0.6f, 0.05f);
    s_finish = build_banner(5.0f, 0.5f, 0.92f, 0.4f);
    // start buoy
    mb_begin(0);
    mtx_trs_local(m, v3(0, 0.02f, 0), v3(0, 0, 0), v3(0.22f, 0.18f, 0.22f));
    mb_sphere(m, 10, 6, rgb(240, 236, 228));
    mtx_trs_local(m, v3(0, 0.12f, 0), v3(0, 0, 0), v3(0.225f, 0.06f, 0.225f));
    mb_cylinder(m, 10, false, rgb(214, 52, 58));
    s_buoy = mb_end();
    // a fallen log along +x, one unit long and stretched to size: root plate at x = 0, broken off at x = 1
    mb_begin(0);
    static const float LX[] = {0, 0.02f, 0.05f, 0.1f, 0.2f, 0.36f, 0.52f, 0.68f, 0.84f, 1.0f};
    enum { LN = ARRAY_LEN(LX), LA = 10 };
    for (int i = 0; i < LN; i++)
        for (int j = 0; j <= LA; j++) {
            float x = LX[i], a = TAU_F * j / LA;
            float r = 1.0f - 0.2f * x + 0.1f * rn_noise2(x * 7, (j % LA) * 0.9f, 301) + 1.1f * expf(-x * 30.0f) * (0.75f + 0.25f * cosf(a * 5.0f));
            // dry and mossy on top, wet below
            GXColor c = color_lerp(rgb(168, 138, 104), rgb(112, 128, 72), smoothstep(0.0f, 0.5f, rn_noise2(x * 5 + cosf(a), sinf(a) * 1.5f, 303)) * saturate(cosf(a) * 1.4f));
            c = color_scale(c, cosf(a) < 0.1f ? 0.6f : 1.0f);
            mb_vert_uv(v3(x, cosf(a) * r, sinf(a) * r), v3(0, cosf(a), sinf(a)), c, x * 1.3f, (float)j / LA * 3.0f);
        }
    for (int i = 0; i + 1 < LN; i++)
        for (int j = 0; j < LA; j++) {
            u16 q = (u16)(i * (LA + 1) + j);
            mb_quad(q, (u16)(q + 1), (u16)(q + LA + 2), (u16)(q + LA + 1));
        }
    for (int e = 0; e < 2; e++) {
        u16 mid = mb_vert_uv(v3((float)e, 0, 0), v3(e ? 1 : -1, 0, 0), rgb(222, 186, 138), 0, 0), rim = 0;
        for (int j = 0; j <= LA; j++) {
            float a = TAU_F * j / LA, r = e ? 0.82f : 1.7f;
            u16 q = mb_vert_uv(v3((float)e, cosf(a) * r, sinf(a) * r), v3(e ? 1 : -1, 0, 0), e ? rgb(196, 158, 112) : rgb(120, 92, 66), 0.2f * cosf(a), 0.2f * sinf(a));
            if (j == 0) rim = q;
            else if (e) mb_tri(mid, (u16)(rim + j - 1), (u16)(rim + j));
            else mb_tri(mid, (u16)(rim + j), (u16)(rim + j - 1));
        }
    }
    // two snapped-off boughs, thin along x because the log is stretched that way
    for (int k = 0; k < 2; k++) {
        mtx_trs_local(m, v3(k ? 0.72f : 0.4f, 0.6f, k ? -0.35f : 0.4f), v3(k ? -0.8f : 0.7f, 0, 0), v3(0.013f, k ? 0.62f : 0.8f, 0.3f));
        mb_cylinder(m, 7, true, rgb(176, 144, 106));
    }
    s_log = mb_end();
    // overhanging tree: trunk out of the bank, arching over the water (local +x reaches over)
    mb_begin(0);
    const int TR = 8;
    for (int i = 0; i <= TR; i++) {
        float t = (float)i / TR;
        V3 c = v3(t * 6.0f, 0.4f + 2.6f * sinf(t * PI_F * 0.6f) - 0.6f * t * t, 0);
        float r = 0.32f * (1.0f - 0.6f * t);
        for (int j = 0; j <= 6; j++) {
            float a = TAU_F * j / 6;
            V3 n = v3(-0.3f, cosf(a), sinf(a));
            mb_vert_uv(v3_add(c, v3(0, cosf(a) * r, sinf(a) * r)), v3_norm(n), color_scale(rgb(168, 140, 108), 0.7f + 0.3f * cosf(a)), t * 1.3f, j / 2.0f);
        }
    }
    for (int i = 0; i < TR; i++)
        for (int j = 0; j < 6; j++) {
            u16 a = (u16)(i * 7 + j), b = (u16)(a + 1), c = (u16)(a + 8), d = (u16)(a + 7);
            mb_quad(a, b, c, d);
        }
    s_trunk = mb_end();
    // a curtain of leaves hanging along the reach
    mb_begin(0);
    for (int k = 0; k < 36; k++) {
        float t = 0.32f + 0.62f * k / 35.0f;
        V3 c = v3(t * 6.0f + hf(k, 1, 307) * 0.4f, 0.4f + 2.6f * sinf(t * PI_F * 0.6f) - 0.6f * t * t - 0.08f, hf(k, 2, 307) * 0.12f);
        float yaw = hf(k, 3, 307) * PI_F, w = 0.24f + 0.08f * hf(k, 4, 307), h = 1.35f + 0.6f * hf(k, 5, 307);
        V3 ax = v3(cosf(yaw) * w, 0, sinf(yaw) * w);
        u16 b = mb_count();
        GXColor col = color_scale(WHITE, 0.85f + 0.15f * hf(k, 6, 307));
        mb_vert_uv(v3_sub(c, ax), v3(0, 1, 0), col, 0, 0);
        mb_vert_uv(v3_add(c, ax), v3(0, 1, 0), col, 1, 0);
        mb_vert_uv(v3_add(v3_add(c, ax), v3(0, -h, 0.2f)), v3(0, 1, 0), col, 1, 1);
        mb_vert_uv(v3_add(v3_sub(c, ax), v3(0, -h, 0.2f)), v3(0, 1, 0), col, 0, 1);
        mb_quad(b, (u16)(b + 1), (u16)(b + 2), (u16)(b + 3));
    }
    s_leaves = mb_end();
    // fern: a crown of fronds that rise, arch over and hang at the tips
    mb_begin(0);
    for (int k = 0; k < 8; k++) {
        float yaw = TAU_F * (k + 0.3f * hf(k, 1, 311)) / 8, len = 0.95f + 0.2f * hf(k, 2, 311), rise = 0.62f + 0.16f * hf(k, 3, 311);
        V3 out = v3(cosf(yaw), 0, sinf(yaw)), ax = v3(-out.z * 0.21f, 0, out.x * 0.21f);
        for (int j = 0; j <= 3; j++) {
            float t = j / 3.0f;
            V3 c = v3(out.x * len * t, rise * (2.6f * t - 2.3f * t * t), out.z * len * t), n = v3_norm(v3(out.x * t, 1, out.z * t));
            GXColor col = color_scale(WHITE, (0.66f + 0.34f * t) * (0.9f + 0.1f * hf(k, 4, 311)));
            mb_vert_uv(v3_sub(c, ax), n, col, 0, t);
            mb_vert_uv(v3_add(c, ax), n, col, 1, t);
        }
        for (int j = 0; j < 3; j++) {
            u16 a = (u16)(k * 8 + j * 2);
            mb_quad(a, (u16)(a + 1), (u16)(a + 3), (u16)(a + 2));
        }
    }
    s_fern = mb_end();
    // light beam: three crossed vertical cards (unit radius, unit height, top at y = 1)
    mb_begin(0);
    for (int k = 0; k < 3; k++) {
        float a = k * PI_F / 3;
        V3 ax = v3(cosf(a), 0, sinf(a));
        u16 b = mb_count();
        mb_vert_uv(v3(-ax.x, 1, -ax.z), v3(0, 1, 0), WHITE, 0, 0);
        mb_vert_uv(v3(ax.x, 1, ax.z), v3(0, 1, 0), WHITE, 1, 0);
        mb_vert_uv(v3(ax.x * 1.5f, 0, ax.z * 1.5f), v3(0, 1, 0), WHITE, 1, 1);
        mb_vert_uv(v3(-ax.x * 1.5f, 0, -ax.z * 1.5f), v3(0, 1, 0), WHITE, 0, 1);
        mb_quad(b, (u16)(b + 1), (u16)(b + 2), (u16)(b + 3));
    }
    s_beam = mb_end();
}

// ---------------------------------------------------------------- scenery placement

enum { V_PALM, V_BUSH, V_FERN, V_ROCK };
typedef struct { V3 p; float yaw, scale; u8 kind, var; GXColor tint; } Veg;
#define MAX_VEG 900
static Veg s_veg[MAX_VEG];
static int s_nveg;
static float s_rock_vis[MAX_ROCKS];
static Rng s_vrng;

typedef struct { V3 p; float yaw; int g; } Fan;
#define MAX_FANS 8
static Fan s_fan[MAX_FANS];
static int s_nfan;

// loose stone is grey whatever the walls are made of; a hint of the gorge's colour
static GXColor rock_tint(int theme) {
    switch (theme) {
        case TH_CANYON: return rgb(236, 208, 188);
        case TH_FOREST: return rgb(214, 218, 198);
        case TH_ESTUARY: return rgb(246, 236, 218);
        case TH_STAIRS: return rgb(236, 236, 230);
        case TH_CAVE: return rgb(182, 176, 166);
        default: return rgb(196, 200, 200);
    }
}
static bool rock_mossy(int theme) { return theme == TH_FOREST || theme == TH_FALLS; }

static void add_veg(int i, int side, float e, int kind, float scale) {
    if (s_nveg >= MAX_VEG || i < 0 || i >= g_crs.n) return;
    Veg* v = &s_veg[s_nveg++];
    v->p = terrain_bank_point(i, side, e);
    if (g_crs.estuary && v->p.y < 0.55f) { s_nveg--; return; }   // nothing grows below the tide line
    // on a slope it stands as low as the ground at its downhill edge, or that side hangs in the air
    if (kind != V_FERN && e > 0) v->p.y = minf(v->p.y, terrain_bank_point(i, side, e - (kind == V_PALM ? 0.3f : 0.45f) * scale).y);
    v->p.y -= 0.08f;
    v->yaw = rng_range(&s_vrng, -PI_F, PI_F);
    v->scale = scale * rng_range(&s_vrng, 0.8f, 1.2f);
    v->kind = (u8)kind;
    v->var = (u8)rng_int(&s_vrng, 4);
    if (kind == V_PALM && i < 12) { s_nveg--; return; }          // the rock round the first falls would cut its trunk
    int theme = g_crs.smp[i].theme;
    float vis = kind == V_FERN || kind == V_ROCK ? terrain_sun_vis(v3(v->p.x, v->p.y + 0.6f, v->p.z), &i) : 1.0f;
    if (kind == V_FERN) v->tint = leaf_light(0.3f + 0.7f * vis);
    if (kind == V_ROCK) {
        v->tint = color_scale(rock_tint(theme), 0.62f + 0.38f * vis);
        v->var = (u8)((v->var & 1) * 2 + rock_mossy(theme));
    }
}

static void place_scenery(void) {
    const Course* C = &g_crs;
    s_nveg = 0;
    s_vrng.s = 0x5eed + C->id * 7919u;
    for (int i = 4; i < C->n - 2; i += 3) {
        const CSample* c = &C->smp[i];
        if (c->cave > 0.3f) continue;
        for (int side = 0; side < 2; side++) {
            float r = rng_f(&s_vrng);
            switch (c->theme) {
                case TH_FOREST:
                    // ferns crowd the waterline, bushes and palms climb the bank behind them
                    add_veg(i, side, rng_range(&s_vrng, 0.25f, 0.9f), V_FERN, 1.1f);
                    if (r < 0.5f) add_veg(i, side, rng_range(&s_vrng, 0.9f, 1.8f), V_FERN, 1.3f);
                    if (r > 0.25f && r < 0.75f) add_veg(i, side, rng_range(&s_vrng, 1.6f, 4.5f), V_BUSH, 1.5f);
                    if (r > 0.7f) add_veg(i, side, rng_range(&s_vrng, 2.5f, 7.0f), V_PALM, 0.95f);
                    if (r > 0.08f && r < 0.18f) add_veg(i, side, rng_range(&s_vrng, 0.6f, 3.0f), V_ROCK, 1.4f);
                    break;
                case TH_ESTUARY:
                    if (r < 0.35f) add_veg(i, side, rng_range(&s_vrng, 4.0f, 11.0f), V_PALM, 1.0f);
                    else if (r < 0.6f) add_veg(i, side, rng_range(&s_vrng, 2.0f, 8.0f), V_BUSH, 1.2f);
                    break;
                case TH_FALLS:
                    if (r < 0.4f) add_veg(i, side, rng_range(&s_vrng, 0.3f, 1.2f), V_FERN, 1.1f);
                    if (r > 0.75f) add_veg(i, side, 6.0f, V_PALM, 0.9f);
                    // ferns cling to the ledges of the wet walls by the falls
                    if (r > 0.3f && r < 0.6f) add_veg(i, side, rng_range(&s_vrng, 0.9f, 3.4f), V_FERN, 0.9f);
                    break;
                case TH_CANYON:
                case TH_STAIRS:
                    if (r < 0.22f) add_veg(i, side, rng_range(&s_vrng, 5.0f, 8.0f), V_BUSH, 1.6f);
                    else if (r < 0.3f) add_veg(i, side, rng_range(&s_vrng, 6.0f, 9.0f), V_PALM, 0.85f);
                    // fallen rocks lie at the foot of the wall: any further out is metres up the face
                    else if (r < 0.42f) add_veg(i, side, rng_range(&s_vrng, -0.4f, -0.1f), V_ROCK, 1.2f);
                    else if (r < 0.5f) add_veg(i, side, rng_range(&s_vrng, 1.2f, 3.6f), V_FERN, 0.8f);
                    break;
            }
        }
    }
    int hint = 0;
    for (int i = 0; i < C->nrock; i++) {
        const Rock* k = &C->rock[i];
        s_rock_vis[i] = terrain_sun_vis(v3(k->x, crs_water_y(k->s) + k->h * 0.8f, k->z), &hint);
    }
    // a few onlookers on the banks by the finish
    s_nfan = 0;
    int fi = (int)(C->finish_s / CDS);
    for (int k = 0; k < MAX_FANS; k++) {
        int side = k & 1;
        int i = clampi(fi - 5 + (k >> 1) * 3, 0, C->n - 1);
        Fan* f = &s_fan[s_nfan++];
        const CSample* c = &C->smp[i];
        // a sheer wall has no footing below its rim
        bool sheer = c->theme != TH_FOREST && c->theme != TH_ESTUARY;
        f->p = terrain_bank_point(i, side, (sheer ? 3.3f : 1.3f) + (k % 3) * 0.6f);
        V3 to = v3(c->x - f->p.x, 0, c->z - f->p.z);
        f->yaw = atan2f(to.x, to.z);
        f->g = k;
    }
}

// ---------------------------------------------------------------- crews and effects state

// foam a raft leaves behind, kept in river space so it drifts with the current through bends and drops
typedef struct { float s, d, flow, age, run, white; } Wake;
#define WAKE_N 20
#define WAKE_T 1.7f
static Wake s_wake[MAX_RAFTS][WAKE_N], s_stern[MAX_RAFTS];
static int s_wake_head[MAX_RAFTS];
// swirls where a blade went in
typedef struct { float s, d, flow, age; } Swirl;
#define SWIRL_N 24
#define SWIRL_T 1.1f
static Swirl s_swirl[SWIRL_N];
static int s_swirl_next;
static float s_sunlit[MAX_RAFTS];    // how much sun reaches each raft between the walls
static int s_gate_last[MAX_RAFTS];   // the gate each crew took last, and how long ago
static float s_gate_t[MAX_RAFTS];
void art_gate_taken(int i, int gate) { s_gate_last[i] = gate; s_gate_t[i] = 0; }
static const Peb* s_crew[MAX_RAFTS][2];
static PebPose s_pose[MAX_RAFTS][2];
static int s_shadow[MAX_RAFTS];
static bool s_aim_on[MAX_RAFTS], s_rhythm_on[MAX_RAFTS];
static float s_aim_x[MAX_RAFTS], s_aim_z[MAX_RAFTS];
static bool s_ghost_on;
static V3 s_ghost_p;
static float s_ghost_yaw;

typedef struct { V3 p, v; float age, life, size; } Mist;
#define MIST_N 48
static Mist s_mist[MIST_N];
static int s_mist_next;
static float s_mist_t;

void art_set_crew(int i, const Peb* stern, const Peb* bow) {
    s_crew[i][0] = stern;
    s_crew[i][1] = bow;
    pose_reset(&s_pose[i][0]);
    pose_reset(&s_pose[i][1]);
}
static bool in_a_raft(const Peb* p) {
    for (int i = 0; i < g_nraft * 2; i++)
        if (s_crew[i / 2][i & 1] && !strcmp(s_crew[i / 2][i & 1]->name, p->name)) return true;
    return false;
}
void art_ghost(bool on, float x, float z, float y, float yaw) {
    s_ghost_on = on;
    s_ghost_p = v3(x, y, z);
    s_ghost_yaw = yaw;
}
// side by side the ghost steps back, or its tag would sit on the player's own crew
static float ghost_clear(void) { return smoothstep(1.2f, 3.2f, v3_dist_xz(s_ghost_p, g_raft[0].p)); }
bool art_ghost_tag(float* x, float* y, float* alpha) {
    *alpha = ghost_clear();
    return s_ghost_on && *alpha > 0.02f && cam_project(v3_add(s_ghost_p, v3(0, 1.5f, 0)), x, y) && *x > 0 && *x < UI_W && *y > 0 && *y < UI_H;
}
void art_set_rhythm(int i, bool on) { s_rhythm_on[i] = on; }
void art_set_aim(int i, bool on, float x, float z) {
    s_aim_on[i] = on;
    s_aim_x[i] = x;
    s_aim_z[i] = z;
}

static void update_mist(void);

void art_init(void) {
    make_textures();
    for (int v = 0; v < 4; v++)
        for (int m = 0; m < 2; m++) build_rock(v, m);
    build_raft();
    build_ghost_crew();
    terrain_build();
    place_scenery();
    memset(s_wake, 0, sizeof s_wake);
    memset(s_stern, 0, sizeof s_stern);
    memset(s_wake_head, 0, sizeof s_wake_head);
    memset(s_swirl, 0, sizeof s_swirl);
    for (int i = 0; i < MAX_RAFTS; i++) {
        s_sunlit[i] = 1;
        s_gate_last[i] = -1;
        for (int k = 0; k < WAKE_N; k++) s_wake[i][k].age = WAKE_T;
    }
    for (int k = 0; k < SWIRL_N; k++) s_swirl[k].age = SWIRL_T;
    s_swirl_next = 0;
    memset(s_mist, 0, sizeof s_mist);
    memset(s_aim_on, 0, sizeof s_aim_on);
    memset(s_rhythm_on, 0, sizeof s_rhythm_on);
    s_mist_next = 0;
    s_mist_t = 0;
    // the run opens on the falls: their spray is already in the air
    g_fr.eye = terrain_falls_base();
    for (int k = 0; k < 150; k++) update_mist();
    s_ghost_on = false;
    g_shake = 0;
}

void art_free(void) {
    terrain_free();
    for (int v = 0; v < 4; v++)
        for (int m = 0; m < 2; m++) {
            if (s_rock[v][m]) mesh_free(s_rock[v][m]);
            s_rock[v][m] = NULL;
        }
    Mesh** ms[] = {&s_tube, &s_tube_lo, &s_floor, &s_lid, &s_shaft, &s_blade, &s_pole, &s_banner, &s_finish, &s_buoy, &s_log, &s_trunk, &s_leaves, &s_fern, &s_beam, &s_ghost_crew};
    for (int i = 0; i < ARRAY_LEN(ms); i++) {
        if (*ms[i]) mesh_free(*ms[i]);
        *ms[i] = NULL;
    }
    free_textures();
}

float art_cave_light(V3 p) {
    const Course* C = &g_crs;
    int hint = 0;
    float s, d;
    crs_project(p.x, p.z, &hint, &s, &d);
    CSample c;
    crs_sample(s, &c);
    if (c.cave <= 0.01f) return 1.0f;
    float l = 0.22f + 0.78f * (1.0f - c.cave) * (1.0f - c.cave);
    for (int k = 0; k < C->nshaft; k++) {
        float dx = p.x - C->shaft[k].x, dz = p.z - C->shaft[k].z;
        l += 0.85f * expf(-(dx * dx + dz * dz) / (C->shaft[k].r * C->shaft[k].r * 1.6f));
    }
    return saturate(l);
}

// ---------------------------------------------------------------- crew poses

static float stroke_phase(const Raft* r) { return r->stroke_t / 0.62f; }

void art_raft_pose(int i, int crew, PebPose* p) {
    const Raft* r = &g_raft[i];
    PebPose* st = &s_pose[i][crew];
    float ph = stroke_phase(r);
    PebAnim anim = PEB_PUSH;
    PebFace face = FACE_AUTO;
    float lean = 0, squash = 0;
    if (ph < 1.0f) {
        // dig in at the catch, lay back through the pull, come forward on the recovery
        lean = ph < 0.15f ? 0.28f * (ph / 0.15f) : ph < 0.55f ? lerpf(0.28f, -0.2f, (ph - 0.15f) / 0.4f) : lerpf(-0.2f, 0.12f, (ph - 0.55f) / 0.45f);
        if (r->cadence > 0.55f) face = FACE_DETERMINED;
    } else lean = 0.08f + 0.03f * sinf(g_anim * 2.0f + crew);
    if (crew == 0 && ph >= 1.0f) lean = 0.0f;
    if (r->branch_t > 0) { lean = 0.62f; face = FACE_SHOUT; }
    if (r->bump_t < 0.4f) { lean = -0.32f * (1 - r->bump_t / 0.4f); face = FACE_SURPRISED; squash = -0.15f * (1 - r->bump_t / 0.4f); }
    if (r->air) { anim = PEB_CHEER; face = r->boofed ? FACE_GRIN : FACE_SURPRISED; }
    if (r->splash_t < 0.35f) squash = -0.2f * (1 - r->splash_t / 0.35f);
    if (r->spin_t > 1.0f) face = FACE_DIZZY;
    if (r->finished) {
        int place = 1;
        for (int j = 0; j < g_nraft; j++)
            if (j != i && g_raft[j].finished && g_raft[j].finish_t < r->finish_t) place++;
        float since = g_time - r->finish_t;
        if (place == 1) { anim = since < 4.0f ? PEB_CELEBRATE : PEB_CHEER; face = FACE_GRIN; }
        else if (place == 2 || place == 3) { anim = since < 2.0f ? PEB_CHEER : PEB_WAVE; face = FACE_HAPPY; }
        else { anim = PEB_SIT; face = FACE_SAD; }
    }
    if (r->scoop_t > 0) { anim = PEB_FALL; face = FACE_SURPRISED; }
    if (anim != st->anim) { st->anim = anim; st->t = 0; }
    // asked for twice a picture, by the shadow and by the raft: only a new step moves it on
    static u32 stepped[MAX_RAFTS][2];
    u32 steps = app_steps() - stepped[i][crew];
    stepped[i][crew] += steps;
    st->t += minf(steps * DT, 0.1f);
    st->speed = 0;
    st->face = face;
    if (steps) {
        st->lean = approach(st->lean, lean, 14.0f);
        st->squash = approach(st->squash, squash, 18.0f);
    }
    st->look_x = clampf(-r->w * 0.3f, -0.8f, 0.8f);
    st->look_y = -0.1f;
    *p = *st;
}

// ---------------------------------------------------------------- raft drawing

#define DRAFT 0.12f                  // how deep a loaded raft sits
static void raft_mtx(const Raft* r, Mtx m) {
    float flex = r->bump_t < 0.35f ? 0.07f * sinf(r->bump_t * 40.0f) * (1 - r->bump_t / 0.35f) : 0;
    if (r->splash_t < 0.4f) flex += 0.08f * sinf(r->splash_t * 30.0f) * (1 - r->splash_t / 0.4f);
    // leans half way with the water and rises just enough that no crest cuts through the hull
    CSample c;
    crs_sample(r->s, &c);
    float ds = sinf(r->yaw) * c.tx + cosf(r->yaw) * c.tz, dd = sinf(r->yaw) * c.tz - cosf(r->yaw) * c.tx;
    float bow = crs_surface(r->s + ds, r->d + dd).y - r->p.y, stern = crs_surface(r->s - ds, r->d - dd).y - r->p.y;
    float pitch = r->air ? 0 : clampf((stern - bow) * 0.25f, -0.25f, 0.25f);
    float lift = r->air ? 0 : clampf(maxf(bow + pitch, stern - pitch) - 0.16f, 0, 0.5f);
    Mtx a, b;
    mtx_trs_euler(a, v3(r->p.x, r->p.y + lift - DRAFT, r->p.z), v3(pitch, r->yaw, 0), v3(1, 1, 1));
    mtx_trs_local(b, v3(0, 0, 0), v3(0, 0, 0), v3(1 + flex, 1 - flex * 0.6f, 1 - flex));
    mtx_mul(m, a, b);
}

static V3 xform(Mtx m, V3 p) { return mtx_apply(m, p); }

// the paddle's t-grip and blade in raft space for this crew member's pose and stroke
static void paddle_points(const Raft* r, int crew, const PebPose* pose, V3* grip_out, V3* blade_out) {
    float side = crew == 0 ? 1.0f : -1.0f;
    float seat_z = crew == 0 ? -0.66f : 0.42f, seat_x = crew == 0 ? 0.16f : -0.16f;
    V3 grip, blade;
    if (pose->anim == PEB_SIT || pose->anim == PEB_FALL || pose->anim == PEB_WAVE) {
        grip = v3(seat_x - side * 0.3f, 0.5f, seat_z + 0.35f);
        blade = v3(seat_x + side * 0.9f, 0.25f, seat_z - 0.3f);
    } else {
        float ph = stroke_phase(r), bz, by;
        if (ph < 0.15f) { bz = 0.55f; by = lerpf(0.25f, -0.15f, ph / 0.15f); }
        else if (ph < 0.55f) { bz = lerpf(0.55f, -0.5f, (ph - 0.15f) / 0.4f); by = -0.15f; }
        else if (ph < 1.0f) { float k = (ph - 0.55f) / 0.45f; bz = lerpf(-0.5f, 0.5f, k); by = -0.15f + 0.45f * sinf(k * PI_F); }
        else if (crew == 0) {
            // the guide holds the blade behind as a rudder, angled into the turn
            bz = -0.55f; by = -0.05f;
        } else { bz = 0.42f; by = 0.2f + 0.03f * sinf(g_anim * 2.0f); }
        float lean = pose->lean;
        // the top hand works at chest height: any higher and the shaft crosses the face
        grip = v3(seat_x + side * 0.02f, 0.5f - lean * 0.1f, seat_z + 0.26f + lean * 0.26f);
        blade = v3(side * 0.95f, by, seat_z + bz);
    }
    *grip_out = grip;
    *blade_out = blade;
}

static bool cheering(const PebPose* p) { return p->anim == PEB_CHEER || p->anim == PEB_CELEBRATE; }

// hand: where the top hand was drawn, NULL when the paddle just lies there
static void draw_paddle(Mtx raft, const Raft* r, int crew, GXColor col, const PebPose* pose, const V3* hand) {
    V3 grip, blade;
    paddle_points(r, crew, pose, &grip, &blade);
    V3 gw = hand ? *hand : xform(raft, grip), bw = xform(raft, blade);
    if (hand && cheering(pose)) {
        // held up in one hand, blade in the air
        V3 up = v3_norm(mtx_apply_dir(raft, v3((crew ? 1 : -1) * 0.2f, -1, 0.1f)));
        gw = v3_add(gw, v3_scale(up, 0.4f));
        bw = v3_sub(gw, up);
    }
    V3 ax = v3_norm(v3_sub(gw, bw));
    V3 tip = v3_sub(gw, v3_scale(ax, PADDLE_LEN));
    V3 fwd = v3(sinf(r->yaw), 0, cosf(r->yaw));
    V3 x = v3_norm(v3_cross(ax, fwd));
    if (v3_len(x) < 0.1f) x = v3(cosf(r->yaw), 0, -sinf(r->yaw));
    V3 z = v3_cross(x, ax);
    Mtx m;
    mtx_basis(m, x, ax, z, tip);
    gfx_draw_soft(s_shaft, m, WHITE);
    gfx_draw_soft(s_blade, m, col);
}

static void draw_raft_body(int i, bool silhouette) {
    const Raft* r = &g_raft[i];
    Mtx m;
    raft_mtx(r, m);
    GXColor col = color_scale(PLAYER_COLORS[i], 0.9f);
    if (silhouette) {
        g_cost[COST_RAFT] += s_tube_lo->ntris;
        gfx_draw_soft(s_tube_lo, m, col);
    } else {
        g_cost[COST_RAFT] += s_tube->ntris + s_floor->ntris + 2 * (s_shaft->ntris + s_blade->ntris);
        gfx_gloss(0.45f);
        gfx_draw_soft(s_tube, m, col);
        gfx_gloss(0.0f);
        gfx_draw_soft(s_floor, m, WHITE);
    }
    for (int c = 0; c < 2; c++) {
        if (!s_crew[i][c]) continue;
        PebPose pose;
        art_raft_pose(i, c, &pose);
        float seat_z = c == 0 ? -0.66f : 0.42f, seat_x = c == 0 ? 0.16f : -0.16f;
        float sink = (pose.anim == PEB_PUSH) ? -0.11f : (pose.anim == PEB_SIT ? 0.12f : -0.1f);
        Mtx l, pm;
        mtx_trs(l, v3(seat_x, sink, seat_z), c == 0 ? 0.12f : -0.12f, v3(1.12f, 1.12f, 1.12f));
        mtx_mul(pm, m, l);
        // hands on the paddle: the top hand caps the t-grip, the lower one holds the shaft on the
        // paddling side (crew 0 paddles on the left, crew 1 on the right)
        int top = cheering(&pose) ? 1 - c : c;
        bool holds = pose.anim == PEB_PUSH || cheering(&pose);
        if (pose.anim == PEB_PUSH) {
            V3 grip, blade;
            paddle_points(r, c, &pose, &grip, &blade);
            // hand targets live in the body's space: the push pose drops the hips and leans on top of our lean
            Mtx b, body, inv;
            mtx_trs_euler(b, v3(0, peb_hip_height(s_crew[i][c]) - 0.05f, -0.04f), v3(0.36f + pose.lean, 0, 0), v3(1, 1, 1));
            mtx_mul(body, l, b);
            guMtxInverse(body, inv);
            pose.hand_at[top] = mtx_apply(inv, grip);
            pose.hand_at[1 - top] = mtx_apply(inv, v3_lerp(grip, blade, 0.22f));
            pose.hand_w[0] = pose.hand_w[1] = 1;
        } else if (holds) {
            pose.hand_at[top] = v3(top ? 0.24f : -0.24f, 0.36f, 0.1f);
            pose.hand_w[top] = 1;
        }
        V3 wp = xform(m, v3(seat_x, 0, seat_z));
        int lod = silhouette ? 2 : peb_lod_for(wp);
        if (g_star >= 0 && i != g_star && lod == 0) lod = 1;
        peb_draw_lod(s_crew[i][c], &pose, pm, lod);
        g_cost[COST_PEB] += lod == 0 ? 1692 : lod == 1 ? 616 : 402;
        V3 hand;
        if (!silhouette) draw_paddle(m, r, c, col, &pose, holds && peb_hand_world(s_crew[i][c], wp, top, &hand) ? &hand : NULL);
    }
    if (silhouette) return;
    GX_SetColorUpdate(GX_FALSE);
    gfx_draw_unlit(s_lid, m, WHITE);
    GX_SetColorUpdate(GX_TRUE);
}

void art_shadow_pass(void) {
    for (int i = 0; i < MAX_RAFTS; i++) s_shadow[i] = -1;
    for (int i = 0; i < g_nraft; i++) {
        const Raft* r = &g_raft[i];
        if (r->scoop_t > 0.15f) continue;
        if (!fr_visible(r->p, 3.0f)) continue;
        s_shadow[i] = gfx_shadow_begin(v3_add(r->p, v3(0, 0.55f, 0)), 1.75f);
        if (s_shadow[i] < 0) continue;
        draw_raft_body(i, true);
        gfx_shadow_end();
    }
}

static void lit_for(V3 p, float sunlit) {
    float k = art_cave_light(p);
    V3 d;
    gfx_sun_get(&d, NULL, NULL);
    gfx_sun(d, color_scale(g_sun_col, k * (0.65f + 0.35f * sunlit)), color_scale(g_amb_col, 0.35f + 0.65f * k));
}
static void lit_restore(void) {
    V3 d;
    gfx_sun_get(&d, NULL, NULL);
    gfx_sun(d, g_sun_col, g_amb_col);
}

static void draw_rafts(void) {
    for (int i = 0; i < g_nraft; i++) {
        const Raft* r = &g_raft[i];
        if (r->scoop_t > 0.15f || !fr_visible(r->p, 3.0f)) continue;
        lit_for(r->p, s_sunlit[i]);
        draw_raft_body(i, false);
        lit_restore();
    }
}

static void draw_ghost(void) {
    if (!s_ghost_on || !fr_visible(s_ghost_p, 3.0f)) return;
    Mtx raft, crew, lean;
    mtx_trs_euler(raft, v3(s_ghost_p.x, s_ghost_p.y - DRAFT, s_ghost_p.z), v3(0, s_ghost_yaw, 0), v3(1, 1, 1));
    mtx_trs_euler(lean, v3(0, 0, 0), v3(0.05f + 0.07f * sinf(g_anim * TAU_F / 0.9f), 0, 0), v3(1, 1, 1));
    mtx_mul(crew, raft, lean);
    // depth first: a see-through raft must not show its own far side
    GX_SetColorUpdate(GX_FALSE);
    gfx_draw_unlit(s_tube, raft, WHITE);
    gfx_draw_unlit(s_ghost_crew, crew, WHITE);
    GX_SetColorUpdate(GX_TRUE);
    GXColor c = rgba(206, 232, 255, (u8)lerpf(40, 150, ghost_clear()));
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    gfx_draw_soft(s_tube, raft, c);
    gfx_draw_soft(s_ghost_crew, crew, c);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

// ---------------------------------------------------------------- props

static int rock_shape(int i) { int kind = g_crs.rock[i].kind; return kind == 1 || kind == 2 ? kind : i % 3 == 0 ? 3 : 0; }
static float rock_yaw(int i) { return i * 2.39996f; }

static void draw_rocks(void) {
    const Course* C = &g_crs;
    gfx_gloss(0.32f);
    for (int i = 0; i < C->nrock; i++) {
        const Rock* k = &C->rock[i];
        V3 p = v3(k->x, crs_water_y(k->s) - 0.04f, k->z);
        if (!fr_visible(p, k->r * 1.5f + 1)) continue;
        CSample c;
        crs_sample(k->s, &c);
        float vis = s_rock_vis[i];
        float lk = art_cave_light(p);
        GXColor tint = color_scale(rock_tint(c.theme), (0.62f + 0.38f * vis) * (0.35f + 0.65f * lk));
        Mtx m;
        int v = rock_shape(i);
        float hy = maxf(k->h, 0.3f) * (v == 1 ? 1.9f : 1.15f);
        mtx_trs_local(m, p, v3(0, rock_yaw(i), 0), v3(k->r * 1.05f, hy, k->r * 1.05f));
        gfx_draw_tex2(s_rock[v][rock_mossy(c.theme)], m, &g_tx_rock, &g_tx_grain, 3.0f, tint, true);
        g_cost[COST_ROCK] += s_rock[v][0]->ntris;
    }
    gfx_gloss(0.0f);
}

static void draw_gates(void) {
    const Course* C = &g_crs;
    for (int i = 0; i < C->ngate; i++) {
        const Gate* g = &C->gate[i];
        V3 c = v3(g->x, g->y, g->z);
        if (!fr_visible(c, g->hw + 3)) continue;
        V3 side = v3(cosf(g->th), 0, -sinf(g->th));
        Mtx m;
        for (int k = -1; k <= 1; k += 2) {
            V3 p = v3_add(c, v3_scale(side, k * (g->hw + 0.12f)));
            mtx_trs(m, p, g->th, v3(1, 1, 1));
            gfx_draw_soft(s_pole, m, WHITE);
        }
        // one panel a crew: arrows down while it is still to come, their colour once taken, grey once missed
        float w = (g->hw + 0.12f) * 2 / g_nraft;
        gfx_cull(GX_CULL_NONE);
        for (int j = 0; j < g_nraft; j++) {
            const Raft* r = &g_raft[j];
            bool took = r->gate_mask & (1u << i), missed = !took && r->s > g->s + 0.4f;
            float pop = took && s_gate_last[j] == i ? 0.35f * sinf(PI_F * saturate(s_gate_t[j] / 0.4f)) : 0;
            Mtx b;
            mtx_trs_local(b, v3_add(v3_add(c, v3(0, 2.96f + pop * 0.3f, 0)), v3_scale(side, (j - (g_nraft - 1) * 0.5f) * w)), v3(0, g->th, 0),
                          v3(w * (0.96f + pop * 0.5f), 1 + pop, 1));
            gfx_draw_tex(s_banner, b, &g_tx_banner, took ? PLAYER_COLORS[j] : missed ? rgb(126, 132, 142) : rgb(108, 214, 255), false);
        }
        gfx_cull(GX_CULL_BACK);
    }
    // the start line: a string of floats across the pool
    CSample c;
    crs_sample(C->start_s + 1.6f, &c);
    for (int k = -6; k <= 6; k++) {
        float d = k * (c.hw / 6.5f);
        V3 p = crs_point(crs_start_s(d) + 1.6f, d);
        if (!fr_visible(p, 1)) continue;
        Mtx m;
        mtx_trs(m, v3(p.x, p.y + 0.03f * sinf(g_anim * 2 + k), p.z), 0, v3(1, 1, 1));
        gfx_draw_soft(s_buoy, m, WHITE);
    }
    // the finish: posts on both banks and a chequered banner high across the river
    crs_sample(C->finish_s, &c);
    V3 fc = crs_point(C->finish_s, 0);
    if (fr_visible(fc, c.hw + 6)) {
        V3 side = v3(c.tz, 0, -c.tx);
        float w = c.hw + 0.6f;
        // between sheer walls the banner runs into the rock, a post there would be buried to its tip
        bool sheer = c.theme != TH_FOREST && c.theme != TH_ESTUARY;
        for (int k = -1; k <= 1 && !sheer; k += 2) {
            Mtx m;
            V3 p = v3_add(fc, v3_scale(side, k * w));
            mtx_trs_local(m, v3(p.x, p.y - 0.5f, p.z), v3(0, 0, 0), v3(2.2f, 1.45f, 2.2f));
            gfx_draw_soft(s_pole, m, WHITE);
        }
        Mtx b;
        mtx_trs_local(b, v3_add(fc, v3(0, 4.6f, 0)), v3(0, c.th, 0), v3((w + (sheer ? 1.0f : 0)) * 2, 1, 1));
        gfx_cull(GX_CULL_NONE);
        gfx_draw_tex(s_finish, b, &g_tx_banner, WHITE, false);
        gfx_cull(GX_CULL_BACK);
    }
}

static void draw_logs_branches(void) {
    const Course* C = &g_crs;
    for (int i = 0; i < C->nlog; i++) {
        const Log* l = &C->log[i];
        V3 a = v3(l->x0, l->y, l->z0);
        float dx = l->x1 - l->x0, dz = l->z1 - l->z0, len = sqrtf(dx * dx + dz * dz);
        if (!fr_visible(a, len + 2)) continue;
        float yaw = atan2f(dx, dz) - PI_F * 0.5f;
        Mtx m;
        mtx_trs_local(m, a, v3(0, yaw, 0), v3(len, l->r, l->r));
        gfx_draw_tex2(s_log, m, &g_tx_rock, &g_tx_grain, 3.0f, WHITE, true);
        gfx_shadow_blob(v3(l->x0 + dx * 0.5f, l->y - 0.1f, l->z0 + dz * 0.5f), len * 0.4f, 0.25f);
    }
    GXColor leaf = leaf_light(0.9f);
    for (int i = 0; i < C->nbranch; i++) {
        const Branch* b = &C->branch[i];
        CSample c;
        crs_sample(b->s, &c);
        bool left = (b->d0 + b->d1) > 0;
        float droot = left ? c.hw + 2.5f : -(c.hw + 2.5f);
        V3 root = crs_point(b->s, droot);
        V3 tip = crs_point(b->s, left ? b->d0 : b->d1);
        if (!fr_visible(root, 8)) continue;
        float yaw = atan2f(tip.x - root.x, tip.z - root.z) - PI_F * 0.5f;
        float reach = v3_dist_xz(root, tip) / 6.0f;
        Mtx m;
        mtx_trs_local(m, v3(root.x, c.y - 0.2f, root.z), v3(0, yaw, 0), v3(reach, 1, 1));
        gfx_draw_tex2(s_trunk, m, &g_tx_rock, &g_tx_grain, 3.0f, WHITE, true);
        gfx_cull(GX_CULL_NONE);
        gfx_alpha_cutout(true);
        gfx_draw_tex(s_leaves, m, &g_tx_fern, leaf, false);
        gfx_alpha_cutout(false);
        gfx_cull(GX_CULL_BACK);
    }
}

// plants grow out of the haze over the last stretch of their range instead of popping in
static float grown(float dist, float range) { return 1.0f - smoothstep(range * 0.8f, range, dist); }

static void draw_scenery(void) {
    static const float RANGE[4] = {[V_PALM] = 84.0f, [V_BUSH] = 60.0f, [V_FERN] = 38.0f, [V_ROCK] = 95.0f};
    int palms = 0;
    for (int i = 0; i < s_nveg; i++) {
        const Veg* v = &s_veg[i];
        float k = v->scale * grown(v3_dist(v->p, g_fr.eye), RANGE[v->kind]);
        if (k < 0.05f || !fr_visible(v->p, 6.0f * v->scale)) continue;
        Mtx m;
        mtx_trs(m, v->p, v->yaw, v->kind == V_ROCK ? v3(0.58f * k, 0.75f * k, 0.52f * k) : v3(k, k, k));
        switch (v->kind) {
            case V_PALM:
                if (++palms > 7) break;
                g_cost[COST_VEG] += 700;
                world_draw_palm(m, 0.05f * sinf(g_anim * 0.9f + i));
                break;
            case V_BUSH:
                world_draw_bush(m, v->var);
                g_cost[COST_VEG] += 200;
                break;
            case V_ROCK: {
                Mesh* rock = s_rock[v->var & 2 ? 3 : 0][v->var & 1];
                gfx_draw_tex2(rock, m, &g_tx_rock, &g_tx_grain, 3.0f, v->tint, true);
                g_cost[COST_ROCK] += rock->ntris;
                break;
            }
            case V_FERN:
                gfx_cull(GX_CULL_NONE);
                gfx_alpha_cutout(true);
                gfx_draw_tex(s_fern, m, &g_tx_fern, v->tint, false);
                gfx_alpha_cutout(false);
                gfx_cull(GX_CULL_BACK);
                break;
        }
    }
}

static void draw_fans(void) {
    const Course* C = &g_crs;
    int finished = 0;
    for (int j = 0; j < g_nraft; j++) finished += g_raft[j].finished;
    for (int k = 0; k < s_nfan; k++) {
        const Fan* f = &s_fan[k];
        if (!fr_visible(f->p, 2) || v3_dist(f->p, g_fr.eye) > 70) continue;
        int n = peb_guest_count();
        if (n <= 0) break;
        int at = (k * 5 + 3 + C->id) % n;
        for (int t = 0; t < n && in_a_raft(peb_guest(at)); t++) at = (at + 1) % n;
        const Peb* pb = peb_guest(at);
        PebPose pose;
        pose_reset(&pose);
        pose.anim = finished > 0 ? (k & 1 ? PEB_CHEER : PEB_WAVE) : PEB_IDLE;
        pose.t = g_anim + k * 0.37f;
        Mtx m;
        mtx_trs(m, f->p, f->yaw, v3(1, 1, 1));
        peb_draw_lod(pb, &pose, m, peb_lod_for(f->p));
        gfx_shadow_blob(v3(f->p.x, f->p.y + 0.02f, f->p.z), 0.32f, 0.35f);
    }
}

// ---------------------------------------------------------------- effects

// drops off both shoulders of the bow. they keep the raft's pace, or they would rain back into it
static void bow_spray(const Raft* r, float rough) {
    float fx = sinf(r->yaw), fz = cosf(r->yaw);
    int t = (int)(g_anim * 60.0f);
    for (int k = 0; k < 4; k++) {
        float side = k & 1 ? -1 : 1, a = 0.5f + 0.5f * hf(t, k, 613), b = 0.5f + 0.5f * hf(t, k, 617);
        V3 at = v3(r->p.x + fx * 0.95f + fz * side * 0.5f, r->p.y + 0.05f, r->p.z + fz * 0.95f - fx * side * 0.5f);
        V3 v = v3(r->vx * 0.9f + fz * side * (0.7f + a), 1.1f + 0.4f * a + rough * b, r->vz * 0.9f - fx * side * (0.7f + a));
        fx_spawn(FX_SPLASH, at, v, rgba(240, 248, 252, 215), 0.045f + 0.045f * a * b, 0.42f);
    }
}

// the moment the blades bite: drops thrown off each one, and a swirl that drifts away
static void blade_splash(const Raft* r, float flow, float th) {
    float cy = cosf(r->yaw), sy = sinf(r->yaw);
    for (int c = 0; c < 2; c++) {
        float x = c == 0 ? 0.95f : -0.95f, z = c == 0 ? -0.1f : 0.95f, rel = wrap_pi(r->yaw - th);
        V3 p = v3(r->p.x + x * cy + z * sy, r->p.y - r->heave + 0.04f, r->p.z - x * sy + z * cy);
        for (int k = 0; k < 3; k++) {
            float side = 0.5f + 0.3f * k;
            fx_spawn(FX_SPLASH, p, v3(r->vx * 0.6f + x * cy * side, 1.1f + 0.35f * k, r->vz * 0.6f - x * sy * side), rgba(236, 246, 250, 220), 0.07f, 0.4f);
        }
        // heading and river tangent give the blade's place on the river
        s_swirl[s_swirl_next] = (Swirl){r->s + z * cosf(rel) - x * sinf(rel), r->d + x * cosf(rel) + z * sinf(rel), flow, 0};
        s_swirl_next = (s_swirl_next + 1) % SWIRL_N;
    }
}

static void update_wakes(void) {
    // the walls' shadow on one raft a frame: it changes slowly and the ray is long
    int turn = (int)(g_anim * 60.0f + 0.5f) % MAX_RAFTS;
    for (int k = 0; k < SWIRL_N; k++)
        if (s_swirl[k].age < SWIRL_T) {
            s_swirl[k].age += DT;
            s_swirl[k].s += s_swirl[k].flow * DT;
        }
    for (int i = 0; i < g_nraft; i++) {
        const Raft* r = &g_raft[i];
        for (int k = 0; k < WAKE_N; k++)
            if (s_wake[i][k].age < WAKE_T) {
                s_wake[i][k].age += DT;
                s_wake[i][k].s += s_wake[i][k].flow * DT;
            }
        int hint = r->hint;
        if (i == turn) s_sunlit[i] = approach(s_sunlit[i], terrain_sun_vis(v3(r->p.x, r->p.y + 0.6f, r->p.z), &hint), 60.0f);
        if (r->air || r->scoop_t > 0) continue;
        Flow f;
        CSample c;
        hint = r->hint;
        crs_flow(r->p.x, r->p.z, &hint, &f);
        crs_sample(r->s, &c);
        float rel = wrap_pi(r->yaw - c.th), dx = r->vx - f.vx, dz = r->vz - f.vz, through = sqrtf(dx * dx + dz * dz);
        Wake* w = &s_stern[i];
        w->s = r->s - cosf(rel) * 1.1f;
        w->d = r->d - sinf(rel) * 1.1f;
        w->flow = f.vx * c.tx + f.vz * c.tz;
        w->run += through * DT;
        w->white = approach(w->white, saturate((through - 0.1f) / 1.3f) * saturate(r->speed * 2.0f - 0.6f), 8.0f);
        if (w->run > 0.24f + s_wake[i][(s_wake_head[i] + WAKE_N - 1) % WAKE_N].run) {
            s_wake[i][s_wake_head[i]] = *w;
            s_wake_head[i] = (s_wake_head[i] + 1) % WAKE_N;
        }
        if (r->stroke_t >= 0.08f && r->stroke_t - DT < 0.08f && v3_dist(r->p, g_fr.eye) < 40.0f) blade_splash(r, w->flow, c.th);
        if (r->speed > 3.2f && f.rough > 0.35f && (int)(g_anim * 60.0f) % 6 == i && v3_dist(r->p, g_fr.eye) < 40.0f) bow_spray(r, f.rough);
    }
}

static void spawn_mist(V3 p, float spread, float size) {
    Mist* m = &s_mist[s_mist_next];
    s_mist_next = (s_mist_next + 1) % MIST_N;
    m->p = v3(p.x + hf((int)(s_mist_t * 100), 1, 401) * spread, p.y + 0.2f, p.z + hf((int)(s_mist_t * 100), 2, 401) * spread);
    m->v = v3(hf((int)(s_mist_t * 100), 3, 401) * 0.4f, 0.5f + 0.4f * (hf((int)(s_mist_t * 100), 4, 401) + 1), hf((int)(s_mist_t * 100), 5, 401) * 0.4f);
    m->age = 0;
    m->life = 2.4f;
    m->size = size;
}

static void update_mist(void) {
    const Course* C = &g_crs;
    s_mist_t += DT;
    for (int k = 0; k < MIST_N; k++) {
        Mist* m = &s_mist[k];
        if (m->age >= m->life) continue;
        m->age += DT;
        m->p = v3_add(m->p, v3_scale(m->v, DT));
        m->v.y *= 0.99f;
    }
    // every few frames, a puff off the falls or the nearest visible drop
    if (((int)(s_mist_t * 60)) % 5 == 0) {
        V3 fb = terrain_falls_base();
        if (v3_dist(fb, g_fr.eye) < 70) spawn_mist(fb, 3.0f, 4.5f);
        for (int i = 0; i < C->ndrop; i++) {
            V3 p = crs_point(C->drop[i].s + 1.0f, C->drop[i].tongue_d * 0.5f);
            if (v3_dist(p, g_fr.eye) < 55 && fr_visible(p, 4)) {
                CSample c;
                crs_sample(C->drop[i].s + 1.0f, &c);
                spawn_mist(p, c.hw * 0.8f, 2.0f + C->drop[i].h * 0.6f);
            }
        }
    }
}

// ---- foam lines on the water: a collar round every boulder and hull, and the rafts' wakes

static Mtx s_view;

static void foam_begin(const Texture* t) {
    gfx_view_mtx(s_view);
    gfx_billboard(v3(0, -1000, 0), 0, 0, 0, rgba(0, 0, 0, 0), t);   // loads the sprite state
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    gfx_cull(GX_CULL_NONE);
}
static void foam_end(void) {
    gfx_cull(GX_CULL_BACK);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}
static void foam_vert(V3 p, GXColor c, float a, float u, float v) {
    guVector o;
    guVecMultiply(s_view, &p, &o);
    GX_Position3f32(o.x, o.y, o.z);
    GX_Color4u8(c.r, c.g, c.b, (u8)clampf(a, 0, 255));
    GX_TexCoord2f32(u, v);
}

static void rock_collar(int i) {
    enum { N = 16 };
    const Rock* k = &g_crs.rock[i];
    CSample c;
    crs_sample(k->s, &c);
    const float* rim = s_rim[rock_shape(i)];
    float fast = saturate((c.speed - 1.0f) / 4.0f + c.rough * 0.5f), y = c.y + 0.05f, yaw = rock_yaw(i);
    GXColor col = color_scale(foam_light(0.35f + 0.65f * s_rock_vis[i]), art_cave_light(v3(k->x, y, k->z)));
    gfx_count(N * 2, 0);
    GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, (N + 1) * 2);
    for (int j = 0; j <= N; j++) {
        // from the upstream side round both flanks to the tail
        float q = TAU_F * j / N - PI_F, dx = sinf(c.th + q), dz = cosf(c.th + q), down = maxf(cosf(q), 0);
        float at = fmodf((atan2f(dz, dx) + yaw) / TAU_F + 40.0f, 1.0f) * ROCK_U;
        int a = (int)at % ROCK_U;
        float in = k->r * 1.05f * lerpf(rim[a], rim[a + 1], at - floorf(at));
        float w = 0.26f + 0.08f * sinf(g_anim * 2.3f + j * 2.4f + i) + (0.2f + k->r * 1.3f) * down * down * fast;
        float u = (PI_F - fabsf(q)) * k->r * 0.45f - g_anim * (0.15f + 0.5f * fast), a0 = 245.0f * (0.5f + 0.5f * fast);
        foam_vert(v3(k->x + dx * in * 0.94f, y, k->z + dz * in * 0.94f), col, a0, u, 0.1f * i);
        foam_vert(v3(k->x + dx * (in + w), y, k->z + dz * (in + w)), col, 0, u, 0.1f * i + 0.12f + w * 0.3f);
    }
    GX_End();
}

static void hull_foam(const Raft* r, GXColor col, float push) {
    enum { N = 20 };
    float cy = cosf(r->yaw), sy = sinf(r->yaw), y = r->p.y - r->heave + 0.04f;
    gfx_count(N * 2, 0);
    GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, (N + 1) * 2);
    for (int j = 0; j <= N; j++) {
        float a = TAU_F * j / N, x = tube_x(a), z = tube_z(a), nx = x / (0.68f * 0.68f), nz = z / (1.14f * 1.14f), l = sqrtf(nx * nx + nz * nz);
        nx /= l;
        nz /= l;
        float w = 0.1f + 0.04f * sinf(g_anim * 3.1f + j * 2.1f) + 0.22f * push * maxf(nz, 0), a0 = 120.0f + 110.0f * push;
        for (int o = 0; o < 2; o++) {
            float lx = x + nx * (0.14f + o * (0.05f + w)), lz = z + nz * (0.14f + o * (0.05f + w));
            foam_vert(v3(r->p.x + lx * cy + lz * sy, y, r->p.z - lx * sy + lz * cy), col, o ? 0 : a0, a * 0.5f, o * 0.2f - g_anim * 0.3f);
        }
    }
    GX_End();
}

static void raft_wake(int i, GXColor col) {
    enum { LANES = 5 };
    static const float AT[LANES] = {-1.0f, -0.62f, 0.0f, 0.62f, 1.0f}, WHITE_AT[LANES] = {0, 1.0f, 0.5f, 1.0f, 0};
    const Raft* r = &g_raft[i];
    const Wake* pt[WAKE_N + 1];
    int n = 0;
    if (!r->air && r->scoop_t <= 0) pt[n++] = &s_stern[i];
    for (int k = 0; k < WAKE_N; k++) {
        const Wake* w = &s_wake[i][(s_wake_head[i] + 2 * WAKE_N - 1 - k) % WAKE_N];
        // a scooped crew leaves its old wake where it was
        if (w->age >= WAKE_T || (n && fabsf(w->s - pt[n - 1]->s) > 3.0f)) break;
        pt[n++] = w;
    }
    if (n < 2) return;
    V3 at[WAKE_N + 1];
    for (int k = 0; k < n; k++) at[k] = crs_surface(pt[k]->s, pt[k]->d);
    V3 row[WAKE_N + 1][LANES];
    float alpha[WAKE_N + 1];
    for (int k = 0; k < n; k++) {
        V3 t = v3_sub(at[k ? k - 1 : 0], at[k < n - 1 ? k + 1 : k]);
        float l = maxf(sqrtf(t.x * t.x + t.z * t.z), 1e-3f), age = pt[k]->age, w = 0.5f + 0.55f * age;
        for (int j = 0; j < LANES; j++) row[k][j] = v3(at[k].x + t.z / l * w * AT[j], at[k].y + 0.05f, at[k].z - t.x / l * w * AT[j]);
        float u = 1.0f - age / WAKE_T;
        alpha[k] = 210.0f * pt[k]->white * u * sqrtf(u);
    }
    gfx_count((u32)((n - 1) * (LANES - 1) * 2), 0);
    GX_Begin(GX_QUADS, GX_VTXFMT1, (u16)((n - 1) * (LANES - 1) * 4));
    for (int k = 0; k + 1 < n; k++)
        for (int j = 0; j + 1 < LANES; j++) {
            float v0 = pt[k]->run * 0.32f, v1 = pt[k + 1]->run * 0.32f, u0 = AT[j] * 0.4f, u1 = AT[j + 1] * 0.4f;
            foam_vert(row[k][j], col, alpha[k] * WHITE_AT[j], u0, v0);
            foam_vert(row[k][j + 1], col, alpha[k] * WHITE_AT[j + 1], u1, v0);
            foam_vert(row[k + 1][j + 1], col, alpha[k + 1] * WHITE_AT[j + 1], u1, v1);
            foam_vert(row[k + 1][j], col, alpha[k + 1] * WHITE_AT[j], u0, v1);
        }
    GX_End();
}

static void draw_foam_lines(void) {
    const Course* C = &g_crs;
    foam_begin(&g_tx_foam);
    for (int i = 0; i < C->nrock; i++) {
        const Rock* k = &C->rock[i];
        V3 p = v3(k->x, crs_water_y(k->s), k->z);
        if (v3_dist(p, g_fr.eye) < 60.0f && fr_visible(p, k->r * 2.5f)) rock_collar(i);
    }
    GXColor lit[MAX_RAFTS];
    for (int i = 0; i < g_nraft; i++) {
        const Raft* r = &g_raft[i];
        lit[i] = color_scale(foam_light(0.35f + 0.65f * s_sunlit[i]), art_cave_light(r->p));
        if (!fr_visible(r->p, 9.0f)) continue;
        raft_wake(i, lit[i]);
        if (!r->air && r->scoop_t <= 0) hull_foam(r, lit[i], s_stern[i].white);
    }
    foam_end();
    int n = 0;
    for (int k = 0; k < SWIRL_N; k++) n += s_swirl[k].age < SWIRL_T;
    if (!n) return;
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    gfx_quads_begin(&g_tx_puff, n);
    for (int k = 0; k < SWIRL_N; k++) {
        const Swirl* w = &s_swirl[k];
        if (w->age >= SWIRL_T) continue;
        V3 p = crs_surface(w->s, w->d);
        float size = 0.24f + 0.4f * w->age;
        gfx_quad_ground(v3(p.x, p.y + 0.06f, p.z), size, size, with_alpha(lit[0], 0.7f * (1.0f - w->age / SWIRL_T)));
    }
    gfx_quads_end();
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

static void draw_mist(void) {
    int n = 0;
    for (int k = 0; k < MIST_N; k++) n += s_mist[k].age < s_mist[k].life;
    if (!n) return;
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    gfx_quads_begin(&g_tx_puff, n);
    for (int k = 0; k < MIST_N; k++) {
        const Mist* m = &s_mist[k];
        if (!(m->age < m->life)) continue;
        float u = m->age / m->life, size = m->size * (0.6f + u);
        float a = sinf(u * PI_F) * 0.22f;
        // resting on the water, not half in it: the surface would slice a puff through its densest part
        gfx_quad(v3(m->p.x, m->p.y + size * 0.42f, m->p.z), size, size, u * 1.3f, rgba(236, 244, 248, (u8)(a * 255)));
    }
    gfx_quads_end();
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

static void draw_shafts(void) {
    const Course* C = &g_crs;
    if (!C->nshaft) return;
    gfx_blend(BLEND_ADD);
    gfx_depth(true, false);
    gfx_cull(GX_CULL_NONE);
    gfx_fog_off();
    for (int k = 0; k < C->nshaft; k++) {
        const Shaft* sh = &C->shaft[k];
        V3 p = v3(sh->x, sh->y, sh->z);
        if (!fr_visible(p, 8)) continue;
        Mtx m;
        mtx_trs_local(m, p, v3(0, g_anim * 0.05f + k, 0), v3(sh->r * 0.55f, 6.2f, sh->r * 0.55f));
        gfx_draw_tex(s_beam, m, &g_tx_beam, rgba(150, 140, 110, 255), false);
    }
    // the pool of light drapes over the water, a flat card dives under it upstream
    foam_begin(&g_tx_puff);
    gfx_blend(BLEND_ADD);
    for (int k = 0; k < C->nshaft; k++) {
        enum { N = 5 };
        const Shaft* sh = &C->shaft[k];
        if (!fr_visible(v3(sh->x, sh->y, sh->z), 8)) continue;
        V3 p[N + 1][N + 1];
        int hint = -1;
        for (int i = 0; i <= N; i++)
            for (int j = 0; j <= N; j++) {
                float x = sh->x + sh->r * 1.1f * (2.0f * j / N - 1), z = sh->z + sh->r * 1.1f * (2.0f * i / N - 1);
                Flow f;
                crs_flow(x, z, &hint, &f);
                p[i][j] = v3(x, f.y + 0.05f, z);
            }
        for (int i = 0; i < N; i++) {
            GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, (N + 1) * 2);
            for (int j = 0; j <= N; j++)
                for (int e = 0; e < 2; e++) foam_vert(p[i + e][j], rgb(120, 112, 84), 255, (float)j / N, (float)(i + e) / N);
            GX_End();
        }
        gfx_count(N * N * 2, 0);
    }
    scene_fog();
    gfx_cull(GX_CULL_BACK);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

// fills after every stroke, gold where the next one bites. the dots count the rhythm built so far
static void ring_arc(const Raft* r, float a0, float a1, float r0, float r1, GXColor c) {
    int n = maxf(1, ceilf((a1 - a0) * 6.0f)), hint = r->hint;
    float from = atan2f(g_fr.eye.z - r->p.z, g_fr.eye.x - r->p.x);
    gfx_count((u32)(n * 2), 0);
    GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, (u16)((n + 1) * 2));
    for (int k = 0; k <= n; k++) {
        float a = from - lerpf(a0, a1, (float)k / n), ca = cosf(a), sa = sinf(a), rm = (r0 + r1) * 0.5f;
        // it lies on the water, which is neither level nor flat
        Flow f;
        crs_flow(r->p.x + ca * rm, r->p.z + sa * rm, &hint, &f);
        float y = f.y + 0.07f;
        foam_vert(v3(r->p.x + ca * r0, y, r->p.z + sa * r0), c, c.a, 0.5f, 0.5f);
        foam_vert(v3(r->p.x + ca * r1, y, r->p.z + sa * r1), c, c.a, 0.5f, 0.5f);
    }
    GX_End();
}

static void draw_rhythm(void) {
    bool any = false;
    for (int i = 0; i < g_nraft; i++) any = any || s_rhythm_on[i];
    if (!any) return;
    foam_begin(NULL);
    for (int i = 0; i < g_nraft; i++) {
        const Raft* r = &g_raft[i];
        if (!s_rhythm_on[i] || r->air || r->scoop_t > 0) continue;
        const float from = STROKE_LO / STROKE_HI, gap = 0.62f;       // the ring opens toward the camera, for the dots
        float k = r->stroke_t / STROKE_HI, a0 = gap, a1 = TAU_F - gap, am = lerpf(a0, a1, from);
        bool now = k >= from && k < 1.0f;
        ring_arc(r, a0, am, 1.86f, 2.02f, rgba(255, 255, 255, 60));
        ring_arc(r, am, a1, 1.82f, 2.06f, rgba(255, 200, 60, now ? 255 : 130));
        if (k < 1.0f) ring_arc(r, a0, lerpf(a0, a1, k), 1.86f, 2.02f, now ? rgb(255, 226, 120) : rgba(255, 255, 255, 230));
        // charge from stroking in slack water, released by paddling back into the current
        if (r->eddy_charge > 0.05f) ring_arc(r, a0, lerpf(a0, a1, r->eddy_charge), 2.12f, 2.2f, r->eddy_charge > 0.45f ? rgb(120, 220, 255) : rgba(120, 220, 255, 140));
        for (int p = 0; p < 5; p++) {
            float at = (p - 2) * 0.2f;
            bool on = r->cadence > p * 0.2f + 0.05f;
            ring_arc(r, at - 0.065f + (at < 0 ? TAU_F : 0), at + 0.065f + (at < 0 ? TAU_F : 0), 1.84f, 2.04f, on ? PLAYER_COLORS[i] : rgba(255, 255, 255, 70));
        }
    }
    foam_end();
}

static void draw_aims(void) {
    int n = 0;
    for (int i = 0; i < g_nraft; i++) n += s_aim_on[i] ? 3 : 0;
    if (!n) return;
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    gfx_quads_begin(NULL, n);
    for (int i = 0; i < g_nraft; i++) {
        if (!s_aim_on[i]) continue;
        const Raft* r = &g_raft[i];
        float dx = s_aim_x[i] - r->p.x, dz = s_aim_z[i] - r->p.z, len = sqrtf(dx * dx + dz * dz);
        if (len < 0.01f) len = 0.01f;
        dx /= len; dz /= len;
        for (int k = 0; k < 3; k++) {
            float t = 1.7f + k * 0.55f;
            V3 p = v3(r->p.x + dx * t, r->p.y - r->heave + 0.08f, r->p.z + dz * t);
            GXColor c = PLAYER_COLORS[i];
            c.a = (u8)(200 - k * 50);
            gfx_quad_ground(p, 0.16f - k * 0.025f, 0.16f - k * 0.025f, c);
        }
    }
    gfx_quads_end();
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

void art_update(void) {
    for (int i = 0; i < g_nraft; i++) s_gate_t[i] += DT;
    update_wakes();
    update_mist();
}

void art_draw_scene(bool walled) {
    cost_frame();
    terrain_draw_opaque();
    if (walled) {
        world_sky_flush();
        terrain_draw_hills(1, true);
        scene_fog();
    }
    draw_rocks();
    draw_logs_branches();
    draw_scenery();
    draw_gates();
    draw_fans();
    draw_rafts();
    terrain_draw_water();
    for (int i = 0; i < g_nraft; i++) {
        const Raft* r = &g_raft[i];
        if (s_shadow[i] >= 0) gfx_shadow_cast(s_shadow[i], r->p.y - r->heave + 0.02f, 0.42f * art_cave_light(r->p));
    }
    const Course* C = &g_crs;
    for (int i = 0; i < C->nrock; i++) {
        const Rock* k = &C->rock[i];
        V3 p = v3(k->x - g_sun_to.x * k->h * 0.8f, crs_water_y(k->s) + 0.02f, k->z - g_sun_to.z * k->h * 0.8f);
        if (s_rock_vis[i] > 0.4f && fr_visible(p, k->r + 1)) gfx_shadow_blob(p, k->r * 1.15f, 0.22f * s_rock_vis[i]);
    }
    draw_foam_lines();
    draw_rhythm();
    draw_aims();
    terrain_draw_falls();
    draw_ghost();
}

void art_draw_effects(void) {
    draw_mist();
    draw_shafts();
}
