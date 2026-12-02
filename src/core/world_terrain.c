// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// pebble isle terrain: analytic shape -> height grid -> smooth chunks with baked light
// and a mipmapped detail texture projected from above
#include "world_internal.h"
#include "test.h"

#include <malloc.h>
#include <stdlib.h>

const V3 g_spot[SPOT_COUNT] = {
    [SPOT_BEACH] = {2.0f, 0.55f, 24.0f},
    [SPOT_PLAZA] = {-38.0f, 3.4f, 6.0f},
    [SPOT_PIER_END] = {76.0f, PIER_Y, 40.0f},
    [SPOT_LIGHTHOUSE] = {56.0f, 12.0f, -42.0f},
    [SPOT_HILLTOP] = {-52.0f, 20.0f, -30.0f},
    [SPOT_BAY] = {40.0f, 0.0f, 2.0f},
};
const float g_spot_r[SPOT_COUNT] = {
    [SPOT_BEACH] = 12.0f, [SPOT_PLAZA] = 14.0f, [SPOT_PIER_END] = 5.0f,
    [SPOT_LIGHTHOUSE] = LH_TERRACE_R, [SPOT_HILLTOP] = 6.0f, [SPOT_BAY] = 24.0f,
};
const V3 g_pier_start = {56.0f, PIER_Y, 40.0f};
const float g_pier_yaw = 0.0f;

#define GV (WT_N + 1)
static float s_h[GV * GV];
static Texture s_detail;

// ---------------------------------------------------------------- noise

u32 wt_hash(int x, int z) {
    u32 h = (u32)x * 374761393u + (u32)z * 668265263u + 0x9e3779b9u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static float hash01(int x, int z) { return (wt_hash(x, z) & 0xffffff) / 16777215.0f; }

static float vnoise(float x, float z) {
    float fx0 = floorf(x), fz0 = floorf(z);
    int ix = (int)fx0, iz = (int)fz0;
    float fx = x - fx0, fz = z - fz0;
    fx = fx * fx * (3 - 2 * fx);
    fz = fz * fz * (3 - 2 * fz);
    float a = hash01(ix, iz), b = hash01(ix + 1, iz), c = hash01(ix, iz + 1), d = hash01(ix + 1, iz + 1);
    return lerpf(lerpf(a, b, fx), lerpf(c, d, fx), fz) * 2 - 1;
}

float wt_noise(float x, float z) { return vnoise(x, z) * 0.65f + vnoise(x * 2.13f + 5.3f, z * 2.13f - 1.7f) * 0.35f; }

// ---------------------------------------------------------------- polylines

typedef WtP2 P2;

// distance to a polyline and the normalized position along it
static float poly_dist(const P2* pts, int n, float x, float z, float* t_out) {
    float best = 1e18f, best_t = 0, total = 0, acc = 0;
    for (int i = 0; i + 1 < n; i++) total += sqrtf((pts[i + 1].x - pts[i].x) * (pts[i + 1].x - pts[i].x) + (pts[i + 1].z - pts[i].z) * (pts[i + 1].z - pts[i].z));
    for (int i = 0; i + 1 < n; i++) {
        P2 a = pts[i], b = pts[i + 1];
        float abx = b.x - a.x, abz = b.z - a.z, len = sqrtf(abx * abx + abz * abz);
        float t = saturate(((x - a.x) * abx + (z - a.z) * abz) / (len * len));
        float dx = x - (a.x + abx * t), dz = z - (a.z + abz * t), d = dx * dx + dz * dz;
        if (d < best) { best = d; best_t = (acc + t * len) / total; }
        acc += len;
    }
    if (t_out) *t_out = best_t;
    return sqrtf(best);
}

// the river leaves the waterfall pool and runs down a gorge into the bay
const P2 g_river[WT_RIVER_N] = {{0, -14}, {3, -8.5f}, {6.5f, -3.5f}, {9, 0}, {12.5f, 3}};

static float river_bed(float t) { return lerpf(3.6f, -0.7f, t); }
static float river_half(float t) { return lerpf(2.4f, 4.5f, t); }
float wt_river_level(float t) { return maxf(river_bed(t) + 0.55f, 0.06f); }
float wt_river_half(float t) { return river_half(t); }

// ---------------------------------------------------------------- shape

static float circ(float x, float z, float cx, float cz, float r) {
    float dx = x - cx, dz = z - cz;
    return r - sqrtf(dx * dx + dz * dz);
}

static float ellip(float x, float z, float cx, float cz, float rx, float rz) {
    float dx = (x - cx) / rx, dz = (z - cz) / rz;
    return (1 - sqrtf(dx * dx + dz * dz)) * minf(rx, rz);
}

static float smax(float a, float b, float k) {
    float h = saturate(0.5f + 0.5f * (a - b) / k);
    return lerpf(b, a, h) + k * h * (1 - h);
}

static float gauss(float x, float z, float cx, float cz, float a, float s) {
    float dx = x - cx, dz = z - cz;
    return a * expf(-(dx * dx + dz * dz) / (2 * s * s));
}

#define BAY_R 30.0f
#define MT_X (-12.0f)
#define MT_Z (-26.0f)
#define MT_H 46.0f
#define MT_R 46.0f

float wt_land(float x, float z) {
    float L = ellip(x, z, -34, 0, 40, 46);
    L = smax(L, ellip(x, z, -8, -26, 36, 31), 8);
    L = smax(L, ellip(x, z, 44, -38, 32, 14), 7);
    L = smax(L, ellip(x, z, 32, 40, 34, 13), 7);
    L = smax(L, circ(x, z, 0, 26, 18), 8);
    L = smax(L, circ(x, z, -56, -28, 15), 6);
    L = smax(L, circ(x, z, -52, 32, 14), 7);
    L += wt_noise(x * 0.06f + 3.1f, z * 0.06f - 8.2f) * 3.4f + wt_noise(x * 0.17f, z * 0.17f - 3) * 1.1f;
    // offshore islets
    L = maxf(L, circ(x, z, -72, 58, 6.5f) + wt_noise(x * 0.3f, z * 0.3f) * 1.5f);
    L = maxf(L, circ(x, z, 22, -75, 5.0f) + wt_noise(x * 0.3f + 9, z * 0.3f) * 1.2f);
    L = maxf(L, circ(x, z, 64, 72, 4.0f) + wt_noise(x * 0.3f - 4, z * 0.3f) * 1.0f);
    float db = v3_dist_xz(v3(x, 0, z), g_spot[SPOT_BAY]) - BAY_R;
    L = minf(L, db + wt_noise(x * 0.1f, z * 0.1f + 4) * 1.5f);
    // the marina: a sheltered cove cut into the south coast below the town
    float dh = minf(sqrtf((x + 28) * (x + 28) + (z - 41) * (z - 41)) - 9.0f, sqrtf((x + 28) * (x + 28) + (z - 52) * (z - 52)) - 6.5f);
    return minf(L, dh);
}

static float cliffiness(float x, float z) {
    float c = gauss(x, z, -12, -60, 1, 20);
    c = maxf(c, gauss(x, z, -76, -30, 1, 13));
    c = maxf(c, gauss(x, z, 76, -38, 1, 10));
    c = maxf(c, gauss(x, z, 44, -54, 1, 12));
    c = maxf(c, gauss(x, z, -44, -50, 1, 12));
    c = maxf(c, gauss(x, z, 36, 54, 1, 10));
    c = maxf(c, gauss(x, z, 22, -75, 1, 5));
    return saturate(c * 1.4f);
}

static float mountain(float x, float z) {
    float dx = x - MT_X, dz = z - MT_Z;
    float d = sqrtf(dx * dx + dz * dz + 9);
    float t = saturate(1 - d / MT_R);
    if (t <= 0) return 0;
    float base = powf(t, 1.65f);
    // spurs radiating from the summit, broken up by ridged noise so they read as eroded rock
    float ang = atan2f(dz, dx);
    float spur = 1 - fabsf(sinf(ang * 3.5f + wt_noise(x * 0.03f, z * 0.03f) * 2.2f));
    float rn = 1 - fabsf(vnoise(x * 0.06f + 7, z * 0.06f - 3));
    float rn2 = 1 - fabsf(vnoise(x * 0.13f - 2, z * 0.13f + 5));
    float mid = t * (1 - t) * 4;
    return MT_H * base + mid * (spur * spur * 7 + rn * rn * 5 + rn2 * rn2 * 2 - 6);
}

typedef struct { V3 c; float flat, blend; } Flat;
static const Flat FLATS[] = {
    {{2.0f, 0.55f, 24.0f}, 12.0f + 2.6f, 6.0f},
    {{-38.0f, 3.32f, 6.0f}, PLAZA_PAVE_R + 1.6f, 10.0f},
    {{56.0f, 11.92f, -42.0f}, LH_TERRACE_R + 1.0f + 2.6f, 6.0f},
    {{-52.0f, 20.0f, -30.0f}, 6.0f + 2.6f, 6.0f},
    {{55.0f, 0.55f, 40.0f}, 2.5f, 5.0f},
    {{-62.0f, 2.9f, 8.0f}, 8.8f, 5.0f},
    {{-46.0f, 3.1f, 30.0f}, 7.6f, 5.0f},
};

float wt_shape(float x, float z) {
    float L = wt_land(x, z), cw = cliffiness(x, z), h;
    if (L < 0) {
        h = -0.3f + L * lerpf(0.28f, 0.9f, cw);
        if (h < -4) h = -4 + (h + 4) * 0.35f;
        h = maxf(h, -9.0f);
    } else {
        float bw = lerpf(6.5f, 0.8f, cw);
        h = -0.3f + 1.3f * smoothstep(0, bw, L);
        float inland = 1.8f * smoothstep(bw, bw + 22, L) + wt_noise(x * 0.07f, z * 0.07f) * 1.2f * smoothstep(bw, bw + 10, L);
        float hills = gauss(x, z, -54, -30, 15.0f, 8.5f) + gauss(x, z, 50, -40, 10.5f, 9) + gauss(x, z, 30, -36, 5, 7) +
                      gauss(x, z, 30, 45, 4, 7) + gauss(x, z, -52, 28, 4, 9) + gauss(x, z, -60, 4, 3, 8) +
                      gauss(x, z, -72, 58, 4.5f, 3) + gauss(x, z, 22, -75, 7, 2.6f) + gauss(x, z, 64, 72, 3, 2.2f);
        float ramp = smoothstep(bw * 0.6f, bw * 0.6f + lerpf(16, 3.5f, cw), L);
        h += (inland + hills + mountain(x, z)) * ramp;
    }
    // the gorge: a flat river bed whose walls steepen toward the waterfall at its head
    float t, d = poly_dist(g_river, WT_RIVER_N, x, z, &t);
    if (d < 40) {
        // near the head the wall is a sheer cliff the waterfall pours over
        float wall = lerpf(6.0f, 1.0f, smoothstep(0.0f, 0.35f, t)), w = river_half(t);
        float c = river_bed(t) + maxf(0, d - w) * wall + wt_noise(x * 0.4f, z * 0.4f) * 0.35f * smoothstep(w, w + 3, d);
        h = minf(h, c);
    }
    for (int s = 0; s < ARRAY_LEN(FLATS); s++) {
        float fd = v3_dist_xz(v3(x, 0, z), FLATS[s].c);
        float w = 1 - smoothstep(FLATS[s].flat, FLATS[s].flat + FLATS[s].blend, fd);
        h = lerpf(h, FLATS[s].c.y, w);
    }
    // the bay: a sandy lagoon floor that deepens toward its mouth, always below the waves inside
    float db = v3_dist_xz(v3(x, 0, z), g_spot[SPOT_BAY]);
    if (db < 40) {
        float floor_y = lerpf(-3.0f + 0.5f * wt_noise(x * 0.09f, z * 0.09f), -9.0f, smoothstep(22, 40, db));
        h = maxf(h, floor_y);
        h = minf(h, lerpf(-0.8f, 4.0f, smoothstep(24.5f, BAY_R + 2, db)));
    }
    // the marina basin stays deep enough for boats
    float dm = sqrtf((x + 28) * (x + 28) + (z - 44) * (z - 44));
    if (dm < 12) h = minf(h, lerpf(-2.2f, h, smoothstep(6.5f, 11.0f, dm)));
    return h;
}

// ---------------------------------------------------------------- paths

// paved town roads (with curbs) and dirt trails; 1e9 separates polylines
static const P2 ROAD_PTS[] = {
    {-34.5f, 21.4f}, {-32, 28}, {-29.5f, 31.5f}, {1e9f, 0},
    {-23.2f, 11.5f}, {-17, 15}, {-12.5f, 19.5f}, {1e9f, 0},
};
static const P2 TRAIL_PTS[] = {
    {-45, -7.5f}, {-49, -15}, {-51.5f, -21.5f}, {1e9f, 0},
    {4, 11}, {5, 3}, {6, -3}, {9.5f, -10}, {16, -20}, {28, -29}, {40, -35}, {48.5f, -39.5f}, {1e9f, 0},
    {14, 31}, {26, 35.5f}, {40, 38.5f}, {54, 40}, {1e9f, 0},
    {-52.5f, -38.5f}, {-44, -44}, {-36, -40}, {1e9f, 0},
};

static float multi_dist(const P2* pts, int n, float x, float z) {
    float best = 1e9f;
    int start = 0;
    for (int i = 0; i <= n; i++) {
        if (i == n || pts[i].x > 1e8f) {
            if (i - start >= 2) best = minf(best, poly_dist(pts + start, i - start, x, z, NULL));
            start = i + 1;
        }
    }
    return best;
}

float wt_path_dist(float x, float z) { return minf(multi_dist(TRAIL_PTS, ARRAY_LEN(TRAIL_PTS), x, z), wt_road_dist(x, z)); }
float wt_trail_dist(float x, float z) { return multi_dist(TRAIL_PTS, ARRAY_LEN(TRAIL_PTS), x, z); }
float wt_road_dist(float x, float z) { return multi_dist(ROAD_PTS, ARRAY_LEN(ROAD_PTS), x, z); }
const float* wt_road_pts(int* n) { *n = ARRAY_LEN(ROAD_PTS); return &ROAD_PTS[0].x; }

bool wt_in_clearing(float x, float z, float margin) {
    V3 p = v3(x, 0, z);
    for (int s = 0; s < SPOT_COUNT; s++) {
        if (s == SPOT_PIER_END) continue;
        float r = g_spot_r[s];
        if (s == SPOT_PLAZA) r = PLAZA_PAVE_R;
        if (s == SPOT_LIGHTHOUSE) r = LH_TERRACE_R + 0.6f;
        if (v3_dist_xz(p, g_spot[s]) < r + margin) return true;
    }
    V3 e = g_spot[SPOT_PIER_END];
    if (fabsf(x - e.x) < PIER_END_X * 0.5f + margin && fabsf(z - e.z) < PIER_END_Z * 0.5f + margin) return true;
    if (x > g_pier_start.x - margin - 1.6f && x < e.x && fabsf(z - g_pier_start.z) < PIER_W * 0.5f + margin) return true;
    float t, rd = poly_dist(g_river, WT_RIVER_N, x, z, &t);
    if (rd < river_half(t) + 1.0f + margin) return true;
    return wt_path_dist(x, z) < 1.6f + margin * 0.5f;
}

// ---------------------------------------------------------------- exact grid height

static inline float gh(int i, int j) { return s_h[clampi(j, 0, WT_N) * GV + clampi(i, 0, WT_N)]; }
float wt_grid(int i, int j) { return gh(i, j); }

float wt_height(float x, float z) {
    float gx = (x - WT_X0) / WT_CELL, gz = (z - WT_X0) / WT_CELL;
    if (gx < 0 || gz < 0 || gx >= WT_N || gz >= WT_N) return wt_shape(x, z);
    int i = (int)gx, j = (int)gz;
    float fx = gx - i, fz = gz - j;
    float h00 = gh(i, j), h10 = gh(i + 1, j), h01 = gh(i, j + 1), h11 = gh(i + 1, j + 1);
    if (((i + j) & 1) == 0) {
        if (fx >= fz) return h00 + fx * (h10 - h00) + fz * (h11 - h10);
        return h00 + fz * (h01 - h00) + fx * (h11 - h01);
    }
    if (fx + fz <= 1) return h00 + fx * (h10 - h00) + fz * (h01 - h00);
    return h11 + (1 - fx) * (h01 - h11) + (1 - fz) * (h10 - h11);
}

// ---------------------------------------------------------------- colors and materials

static const GXColor SAND_DRY = {232, 216, 182, 255}, SAND = {222, 202, 162, 255}, SAND_WET = {190, 172, 138, 255};
static const GXColor SAND_DEEP = {196, 190, 160, 255};
static const GXColor GRASS_A = {98, 150, 64, 255}, GRASS_B = {70, 124, 52, 255}, GRASS_C = {140, 160, 76, 255};
static const GXColor GRASS_D = {52, 98, 46, 255}, FOREST = {48, 88, 44, 255};
static const GXColor ROCK_A = {150, 142, 130, 255}, ROCK_B = {120, 114, 108, 255}, ROCK_W = {172, 160, 140, 255};
static const GXColor DIRT = {168, 140, 104, 255}, ROAD = {146, 142, 136, 255};

GXColor wb_vary(GXColor c, u32 h, float amount) {
    float k = 1.0f + ((h & 1023) / 1023.0f - 0.5f) * 2 * amount;
    return color_scale(c, k);
}

typedef struct { GXColor col; float rock, sand; } Mat;

static Mat vert_material(float x, float y, float z, V3 n) {
    Mat m;
    float slope = 1 - n.y, nz = wt_noise(x * 0.07f, z * 0.07f);
    float sand_line = 1.05f + 0.45f * nz;
    float t, rd = poly_dist(g_river, WT_RIVER_N, x, z, &t);
    // grass: broad meadow variation, darker and lusher up the mountain
    float g = wt_noise(x * 0.04f + 11, z * 0.04f - 7), g2 = wt_noise(x * 0.13f - 3, z * 0.13f + 9);
    GXColor grass = color_lerp(GRASS_B, GRASS_A, smoothstep(-0.6f, 0.2f, g));
    grass = color_lerp(grass, GRASS_C, smoothstep(0.25f, 0.9f, g) * 0.6f);
    grass = color_lerp(grass, GRASS_D, smoothstep(0.2f, 0.8f, g2) * 0.45f);
    grass = color_lerp(grass, FOREST, smoothstep(7, 18, y) * (0.55f + 0.25f * g2));
    // rock: cliffs, and bare rock taking over toward the summit
    float rk = smoothstep(0.44f, 0.62f, slope + 0.08f * wt_noise(x * 0.2f, z * 0.2f));
    rk = maxf(rk, smoothstep(31, 39, y + nz * 4) * 0.9f);
    if (y < -1.0f) rk *= smoothstep(-3.0f, -1.0f, y);
    GXColor rock = color_lerp(ROCK_A, ROCK_B, saturate(0.5f + 0.5f * wt_noise(x * 0.15f, z * 0.15f)));
    rock = color_lerp(rock, ROCK_W, smoothstep(-0.5f, 2.0f, y) * smoothstep(5.0f, 1.0f, y) * 0.6f);
    // sand on beaches and the seabed, pebbles on the river bed
    float sd = 1 - smoothstep(sand_line - 0.15f, sand_line + 0.5f, y);
    if (rd < 30) sd = maxf(sd, (1 - smoothstep(wt_river_half(t), wt_river_half(t) + 1.2f, rd)) * 0.8f);
    GXColor sand;
    if (y < -0.2f) sand = color_lerp(SAND_WET, SAND_DEEP, smoothstep(-0.2f, -3.0f, y));
    else sand = color_lerp(color_lerp(SAND_WET, SAND, smoothstep(-0.1f, 0.35f, y)), SAND_DRY, smoothstep(0.5f, sand_line, y) * 0.7f);
    // the high-water mark: a soft band of damp darker sand with broken edges
    float tide = smoothstep(0.22f, 0.36f, y) * smoothstep(0.62f, 0.46f, y) * (0.6f + 0.4f * wt_noise(x * 0.35f, z * 0.35f));
    sand = color_scale(sand, 1.0f - 0.1f * saturate(tide));
    m.col = color_lerp(grass, sand, sd);
    m.sand = sd;
    // trails are packed earth, roads sit under their own paved ribbon
    if (slope < 0.35f && y > 0.3f) {
        float td = wt_trail_dist(x, z), dd = wt_road_dist(x, z);
        float k = smoothstep(2.0f, 0.9f, td) * 0.9f;
        m.col = color_lerp(m.col, DIRT, k);
        m.sand = maxf(m.sand * (1 - k), 0);
        if (dd < 2.6f) m.col = color_lerp(m.col, ROAD, smoothstep(2.6f, 1.6f, dd));
    }
    m.col = color_lerp(m.col, rock, rk);
    m.rock = rk;
    m.sand *= 1 - rk;
    // under the paving the ground shows only through the joints: dark mortar
    V3 p = v3(x, 0, z);
    if (v3_dist_xz(p, g_spot[SPOT_PLAZA]) < PLAZA_PAVE_R + 0.6f || v3_dist_xz(p, g_spot[SPOT_LIGHTHOUSE]) < LH_TERRACE_R + 1.2f) {
        m.col = rgb(112, 106, 98);
        m.rock = 0.6f;
        m.sand = 0;
    }
    return m;
}

static u32 pack(GXColor c, float ao) { return ((u32)c.r << 24) | ((u32)c.g << 16) | ((u32)c.b << 8) | (u8)(clampf(ao, 0, 1) * 255); }

// ---------------------------------------------------------------- terrain chunks (custom display lists)

#define CHUNKS 6
#define CHUNK_CELLS (WT_N / CHUNKS)
#define CV (CHUNK_CELLS + 1)
#define NV (CV * CV)

typedef struct {
    f32* pos;                 // gpu: position
    u8* clr;                  // gpu: lit color, alpha = rock weight
    u8* mat;                  // gpu: alpha = sand weight
    f32* nrm;                 // cpu only, for baking
    u32* base;                // color + ao
    u8* shadow[TIME_COUNT];   // 255 = in sunlight
    void* dl[3];
    u32 dl_size[3], nt[3];
    V3 center;
    float radius;
} TChunk;

static TChunk s_tc[CHUNKS * CHUNKS];
static Texture s_tex_grass, s_tex_sand, s_tex_rock;

typedef struct { Mesh* m; u32* base; } WBake;
static WBake s_pave_plaza, s_pave_lh;

static V3 grid_normal(int i, int j) {
    return v3_norm(v3(gh(i - 1, j) - gh(i + 1, j), 2 * WT_CELL, gh(i, j - 1) - gh(i, j + 1)));
}

static void* alloc32z(u32 n) {
    void* p = memalign(32, (n + 31) & ~31u);
    memset(p, 0, n);
    return p;
}

static void vtxfmt(void) {
    GX_SetVtxAttrFmt(GX_VTXFMT2, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT2, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT2, GX_VA_CLR1, GX_CLR_RGBA, GX_RGBA8, 0);
}

// builder winds counter-clockwise seen from above; gx fronts are clockwise
static void* make_dl(const u16* idx, int ntri, u32* size) {
    u32 est = ((u32)ntri * 3 * 3 * 2 + 96 + 31) & ~31u;
    void* dl = alloc32z(est);
    DCInvalidateRange(dl, est);
    GX_BeginDispList(dl, est);
    GX_Begin(GX_TRIANGLES, GX_VTXFMT2, ntri * 3);
    for (int t = 0; t < ntri; t++) {
        static const int ord[3] = {0, 2, 1};
        for (int k = 0; k < 3; k++) {
            u16 i = idx[t * 3 + ord[k]];
            GX_Position1x16(i);
            GX_Color1x16(i);
            GX_Color1x16(i);
        }
    }
    GX_End();
    *size = GX_EndDispList();
    return dl;
}

// how much sky a vertex sees: the steepest horizon in eight directions at three ranges
static float horizon_ao(float x, float y, float z) {
    float occ = 0;
    static const float R[3] = {2.5f, 6.0f, 13.0f};
    for (int d = 0; d < 8; d++) {
        float a = TAU_F * d / 8, sx = sinf(a), sz = cosf(a), best = 0;
        for (int r = 0; r < 3; r++) {
            float h = wt_height(x + sx * R[r], z + sz * R[r]) - y;
            if (h > 0) best = maxf(best, h / sqrtf(h * h + R[r] * R[r]));
        }
        occ += best;
    }
    return 1.0f - 0.55f * occ / 8;
}

static void build_chunk(int ci, int cj) {
    TChunk* c = &s_tc[cj * CHUNKS + ci];
    c->pos = alloc32z(NV * 12);
    c->clr = alloc32z(NV * 4);
    c->mat = alloc32z(NV * 4);
    c->nrm = malloc(NV * 12);
    c->base = malloc(NV * 4);
    V3 lo = v3(1e9f, 1e9f, 1e9f), hi = v3(-1e9f, -1e9f, -1e9f);
    for (int j = 0; j < CV; j++)
        for (int i = 0; i < CV; i++) {
            int gi = ci * CHUNK_CELLS + i, gj = cj * CHUNK_CELLS + j, v = j * CV + i;
            float x = WT_X0 + gi * WT_CELL, z = WT_X0 + gj * WT_CELL, y = gh(gi, gj);
            V3 n = grid_normal(gi, gj);
            Mat mt = vert_material(x, y, z, n);
            float ao = y > -0.5f ? horizon_ao(x, y, z) : 1.0f;
            ao *= 1.0f + 0.04f * wt_noise(x * 0.5f, z * 0.5f);
            c->base[v] = pack(mt.col, ao);
            c->pos[v * 3] = x; c->pos[v * 3 + 1] = y; c->pos[v * 3 + 2] = z;
            c->nrm[v * 3] = n.x; c->nrm[v * 3 + 1] = n.y; c->nrm[v * 3 + 2] = n.z;
            c->clr[v * 4 + 3] = (u8)(saturate(mt.rock) * 255);
            c->mat[v * 4] = c->mat[v * 4 + 1] = c->mat[v * 4 + 2] = 255;
            c->mat[v * 4 + 3] = (u8)(saturate(mt.sand) * 255);
            lo = v3(minf(lo.x, x), minf(lo.y, y), minf(lo.z, z));
            hi = v3(maxf(hi.x, x), maxf(hi.y, y), maxf(hi.z, z));
        }
    c->center = v3_scale(v3_add(lo, hi), 0.5f);
    c->radius = v3_dist(lo, hi) * 0.5f + 0.5f;
    DCFlushRange(c->pos, NV * 12);
    DCFlushRange(c->mat, NV * 4);
    static u16 idx[CHUNK_CELLS * CHUNK_CELLS * 2 * 3];
    int nt = 0;
    for (int j = 0; j < CHUNK_CELLS; j++)
        for (int i = 0; i < CHUNK_CELLS; i++) {
            int gi = ci * CHUNK_CELLS + i, gj = cj * CHUNK_CELLS + j;
            float m = maxf(maxf(gh(gi, gj), gh(gi + 1, gj)), maxf(gh(gi, gj + 1), gh(gi + 1, gj + 1)));
            if (m < -4.8f) continue;
            u16 a = j * CV + i, a1 = a + 1, b0 = a + CV, b1 = b0 + 1;
            u16 t6[6];
            if (((gi + gj) & 1) == 0) { t6[0] = a; t6[1] = b0; t6[2] = b1; t6[3] = a; t6[4] = b1; t6[5] = a1; }
            else { t6[0] = a; t6[1] = b0; t6[2] = a1; t6[3] = a1; t6[4] = b0; t6[5] = b1; }
            memcpy(&idx[nt * 3], t6, sizeof t6);
            nt += 2;
        }
    c->nt[0] = nt;
    if (nt) c->dl[0] = make_dl(idx, nt, &c->dl_size[0]);
    // far lods: kxk-cell blocks over the same vertices; blocks on the chunk border keep every
    // full-res border vertex so neighbours of any lod meet without cracks
    for (int lv = 1; lv <= 2; lv++) {
        int k = lv == 1 ? 2 : 4, NB = CHUNK_CELLS / k;
        nt = 0;
        for (int bj = 0; bj < NB; bj++)
            for (int bi = 0; bi < NB; bi++) {
                int i0 = bi * k, j0 = bj * k, gi = ci * CHUNK_CELLS + i0, gj = cj * CHUNK_CELLS + j0;
                float m = -100;
                for (int q = 0; q <= k; q++)
                    for (int r = 0; r <= k; r++) m = maxf(m, gh(gi + r, gj + q));
                if (m < -4.8f) continue;
#define LV(i, j) ((u16)((j0 + (j)) * CV + i0 + (i)))
#define TRI(p_, q_, r_) do { idx[nt * 3] = (p_); idx[nt * 3 + 1] = (q_); idx[nt * 3 + 2] = (r_); nt++; } while (0)
                bool border = bi == 0 || bj == 0 || bi == NB - 1 || bj == NB - 1;
                if (!border) {
                    TRI(LV(0, 0), LV(0, k), LV(k, k));
                    TRI(LV(0, 0), LV(k, k), LV(k, 0));
                    continue;
                }
                u16 per[20];
                int np = 0;
                for (int q = 0; q < k; q++) if (q == 0 || bi == 0) per[np++] = LV(0, q);
                for (int q = 0; q < k; q++) if (q == 0 || bj == NB - 1) per[np++] = LV(q, k);
                for (int q = k; q > 0; q--) if (q == k || bi == NB - 1) per[np++] = LV(k, q);
                for (int q = k; q > 0; q--) if (q == k || bj == 0) per[np++] = LV(q, 0);
                for (int e = 0; e < np; e++) TRI(LV(k / 2, k / 2), per[e], per[(e + 1) % np]);
#undef TRI
#undef LV
            }
        c->nt[lv] = nt;
        if (nt) c->dl[lv] = make_dl(idx, nt, &c->dl_size[lv]);
    }
}

// ---------------------------------------------------------------- sun shadows (baked once per time of day)

#define OCC_CELL 8.0f
#define OCC_N 22
typedef struct { V3 c; float r, y0, y1; u8 kind; } Occ;   // kind 0 sphere, 1 vertical cylinder
static Occ* s_occ;
static int s_nocc;
static u16* s_occ_cell[OCC_N * OCC_N];
static u8 s_occ_cnt[OCC_N * OCC_N];

static int occ_cell(float x, float z) {
    int cx = (int)((x - WT_X0 - 8) / OCC_CELL), cz = (int)((z - WT_X0 - 8) / OCC_CELL);
    if (cx < 0 || cz < 0 || cx >= OCC_N || cz >= OCC_N) return -1;
    return cz * OCC_N + cx;
}

static bool occ_hit(V3 p) {
    int c = occ_cell(p.x, p.z);
    if (c < 0) return false;
    for (int k = 0; k < s_occ_cnt[c]; k++) {
        const Occ* o = &s_occ[s_occ_cell[c][k]];
        if (o->kind == 0) {
            if (v3_dist(p, o->c) < o->r) return true;
        } else if (p.y > o->y0 && p.y < o->y1 && v3_dist_xz(p, o->c) < o->r) return true;
    }
    return false;
}

static float sun_visible(V3 p, V3 L) {
    if (L.y < 0.02f) return 0;
    float t = 0.6f;
    for (int i = 0; i < 48 && t < 170; i++) {
        V3 q = v3_add(p, v3_scale(L, t));
        if (q.y > 50) break;
        if (wt_height(q.x, q.z) > q.y) return 0;
        if (t < 30 && q.y < 22 && occ_hit(q)) return 0;
        t += 0.9f + t * 0.1f;
    }
    return 1;
}

void wt_bake_shadows(const float* occ, int n, int stride) {
    // occ rows: x, y, z, r, y0, y1, kind
    s_occ = malloc(sizeof(Occ) * (n ? n : 1));
    s_nocc = n;
    memset(s_occ_cnt, 0, sizeof s_occ_cnt);
    for (int i = 0; i < n; i++) {
        const float* o = occ + i * stride;
        s_occ[i] = (Occ){v3(o[0], o[1], o[2]), o[3], o[4], o[5], (u8)o[6]};
    }
    // each occluder is listed in every cell its footprint touches
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 1)
            for (int c = 0; c < OCC_N * OCC_N; c++) {
                s_occ_cell[c] = s_occ_cnt[c] ? malloc(sizeof(u16) * s_occ_cnt[c]) : NULL;
                s_occ_cnt[c] = 0;
            }
        for (int i = 0; i < n; i++) {
            Occ* o = &s_occ[i];
            for (float dz = -o->r; dz <= o->r + 0.01f; dz += OCC_CELL * 0.5f)
                for (float dx = -o->r; dx <= o->r + 0.01f; dx += OCC_CELL * 0.5f) {
                    int c = occ_cell(o->c.x + dx, o->c.z + dz);
                    if (c < 0) continue;
                    bool dup = false;
                    if (pass == 1)
                        for (int k = 0; k < s_occ_cnt[c]; k++) dup |= s_occ_cell[c][k] == i;
                    else if (s_occ_cnt[c] == 255) dup = true;
                    if (dup) continue;
                    if (pass == 1) s_occ_cell[c][s_occ_cnt[c]] = (u16)i;
                    s_occ_cnt[c]++;
                }
        }
    }
    for (int tm = 0; tm < TIME_COUNT; tm++) {
        V3 L = v3_scale(v3_norm(world_palette(tm)->sun_dir), -1);
        for (int k = 0; k < CHUNKS * CHUNKS; k++) {
            TChunk* c = &s_tc[k];
            c->shadow[tm] = malloc(NV);
            for (int v = 0; v < NV; v++) {
                V3 p = v3(c->pos[v * 3], c->pos[v * 3 + 1] + 0.2f, c->pos[v * 3 + 2]);
                c->shadow[tm][v] = p.y < -1.2f ? 255 : (u8)(sun_visible(p, L) * 255);
            }
        }
    }
}

// ---------------------------------------------------------------- relight

static void relight_chunk(TChunk* c) {
    if (!c->nt[0]) return;
    V3 L = v3_scale(v3_norm(g_wp.sun_dir), -1);
    float tr = g_wp.terr_shadow.r / 255.0f, tg = g_wp.terr_shadow.g / 255.0f, tb = g_wp.terr_shadow.b / 255.0f;
    float lr = g_wp.terr_lit.r / 255.0f, lg = g_wp.terr_lit.g / 255.0f, lb = g_wp.terr_lit.b / 255.0f;
    GXColor sh = g_wp.sea_shallow, dp = g_wp.sea_deep;
    float am = maxf(maxf(sh.g, sh.b), 1);
    float ar = sh.r / am, ag = sh.g / am, ab = sh.b / am;
    const u8* shadow = c->shadow[world_time()];
    float sk = g_wp.shadow_k;
    for (int v = 0; v < NV; v++) {
        const f32* n = &c->nrm[v * 3];
        float ndl = n[0] * L.x + n[1] * L.y + n[2] * L.z;
        // soft lambert-like wrap; cast shadows pull lit ground toward the shadow tint
        float k = smoothstep(-0.3f, 0.6f, ndl);
        if (shadow) k *= 1 - sk * (1 - shadow[v] / 255.0f);
        float hi = 0.95f + 0.07f * smoothstep(0.6f, 0.95f, ndl) * k;
        float mr = lerpf(tr, lr, k) * hi, mg = lerpf(tg, lg, k) * hi, mb = lerpf(tb, lb, k) * hi;
        u32 b = c->base[v];
        float ao = (b & 255) / 255.0f;
        float cr = ((b >> 24) & 255) * mr * ao, cg = ((b >> 16) & 255) * mg * ao, cb = ((b >> 8) & 255) * mb * ao;
        float y = c->pos[v * 3 + 1];
        if (y < 0.12f) {
            float d = 0.12f - y, t1 = smoothstep(0.0f, 1.6f, d), t2 = smoothstep(0.6f, 7.5f, d) * 0.92f;
            cr *= lerpf(1, ar, t1); cg *= lerpf(1, ag, t1); cb *= lerpf(1, ab, t1);
            cr = lerpf(cr, dp.r, t2); cg = lerpf(cg, dp.g, t2); cb = lerpf(cb, dp.b, t2);
        }
        u8* p = &c->clr[v * 4];
        p[0] = (u8)clampf(cr, 0, 255);
        p[1] = (u8)clampf(cg, 0, 255);
        p[2] = (u8)clampf(cb, 0, 255);
    }
    DCFlushRange(c->clr, NV * 4);
}

static void relight_mesh(WBake* b) {
    Mesh* m = b->m;
    if (!m || !m->nverts) return;
    V3 L = v3_scale(v3_norm(g_wp.sun_dir), -1);
    float tr = g_wp.terr_shadow.r / 255.0f, tg = g_wp.terr_shadow.g / 255.0f, tb = g_wp.terr_shadow.b / 255.0f;
    float lr = g_wp.terr_lit.r / 255.0f, lg = g_wp.terr_lit.g / 255.0f, lb = g_wp.terr_lit.b / 255.0f;
    for (int v = 0; v < m->nverts; v++) {
        const f32* n = &m->nrm[v * 3];
        float k = smoothstep(-0.3f, 0.6f, n[0] * L.x + n[1] * L.y + n[2] * L.z);
        u32 c = b->base[v];
        u8* p = &m->clr[v * 4];
        p[0] = (u8)clampf(((c >> 24) & 255) * lerpf(tr, lr, k), 0, 255);
        p[1] = (u8)clampf(((c >> 16) & 255) * lerpf(tg, lg, k), 0, 255);
        p[2] = (u8)clampf(((c >> 8) & 255) * lerpf(tb, lb, k), 0, 255);
        p[3] = 255;
    }
    DCFlushRange(m->clr, m->nverts * 4);
}

// circular stone paving: rings of stones with dark joints (the terrain below shows through)
static void build_paving(WBake* out, V3 c, float r_out, float curb_w, u32 seed) {
    static u32 base[8192];
    int nb = 0;
    mb_begin(0);
    float y = c.y, gap = 0.08f;
    static const GXColor STONE[4] = {{214, 206, 190, 255}, {200, 192, 178, 255}, {222, 214, 200, 255}, {192, 186, 176, 255}};
#define PV(p, col) do { if (nb < 8192) base[nb++] = pack(col, 1); mb_vert(p, v3(0, 1, 0), col); } while (0)
    float r0 = 1.6f;
    u16 ctr = mb_count();
    PV(c, STONE[2]);
    for (int i = 0; i <= 12; i++) {
        float a = TAU_F * i / 12;
        PV(v3(c.x + sinf(a) * r0, y, c.z + cosf(a) * r0), STONE[2]);
    }
    for (int i = 0; i < 12; i++) mb_tri(ctr, ctr + 1 + i, ctr + 2 + i);
    float rr = r0 + gap;
    int ring = 0;
    while (rr < r_out - 0.05f) {
        bool curb = rr >= r_out - curb_w - 0.01f;
        float w = curb ? r_out - rr : minf(1.25f, r_out - curb_w - rr);
        if (!curb && r_out - curb_w - (rr + w) < 0.6f) w = r_out - curb_w - rr;
        float r_in = rr, r_o = rr + w - gap, mid = (r_in + r_o) * 0.5f;
        int n = (int)(TAU_F * mid / (curb ? 2.0f : 1.5f)) + 1;
        float off = hash01(ring, seed) * TAU_F;
        for (int i = 0; i < n; i++) {
            float a0 = off + TAU_F * i / n + gap / mid * 0.5f, a1 = off + TAU_F * (i + 1) / n - gap / mid * 0.5f;
            u32 h = wt_hash(i + ring * 131, seed);
            GXColor col = curb ? rgb(186, 180, 170) : wb_vary(STONE[h & 3], h >> 4, 0.03f);
            u16 q = mb_count();
            PV(v3(c.x + sinf(a0) * r_in, y, c.z + cosf(a0) * r_in), col);
            PV(v3(c.x + sinf(a1) * r_in, y, c.z + cosf(a1) * r_in), col);
            PV(v3(c.x + sinf(a1) * r_o, y, c.z + cosf(a1) * r_o), col);
            PV(v3(c.x + sinf(a0) * r_o, y, c.z + cosf(a0) * r_o), col);
            mb_tri(q, q + 2, q + 1);
            mb_tri(q, q + 3, q + 2);
            if (curb) {
                GXColor sc = color_scale(col, 0.82f);
                V3 o0 = v3(c.x + sinf(a0) * r_o, y, c.z + cosf(a0) * r_o), o1 = v3(c.x + sinf(a1) * r_o, y, c.z + cosf(a1) * r_o);
                V3 nn = v3(sinf((a0 + a1) * 0.5f), 0, cosf((a0 + a1) * 0.5f));
                u16 s = mb_count();
                if (nb < 8188) { base[nb++] = pack(sc, 1); base[nb++] = pack(sc, 1); base[nb++] = pack(sc, 1); base[nb++] = pack(sc, 1); }
                mb_vert(o0, nn, sc); mb_vert(o1, nn, sc);
                mb_vert(v3(o1.x, y - 0.6f, o1.z), nn, sc); mb_vert(v3(o0.x, y - 0.6f, o0.z), nn, sc);
                mb_tri(s, s + 3, s + 2);
                mb_tri(s, s + 2, s + 1);
            }
        }
        rr += w;
        ring++;
    }
#undef PV
    out->m = mb_end(0);
    out->base = malloc(sizeof(u32) * (nb ? nb : 1));
    memcpy(out->base, base, sizeof(u32) * nb);
}

// ---------------------------------------------------------------- procedural textures

static float tnoise(float x, float y, int period) {
    int ix = (int)floorf(x), iy = (int)floorf(y);
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
#define TH(a, b) hash01(((a) % period + period) % period, ((b) % period + period) % period + period * 977)
    float v = lerpf(lerpf(TH(ix, iy), TH(ix + 1, iy), fx), lerpf(TH(ix, iy + 1), TH(ix + 1, iy + 1), fx), fy);
#undef TH
    return v * 2 - 1;
}

static float fbm_tile(float x, float y, int S, int oct0, int octs, float gain) {
    float n = 0, amp = 1, tot = 0;
    for (int o = 0; o < octs; o++) {
        int period = oct0 << o;
        float f = (float)period / S;
        n += tnoise(x * f, y * f, period) * amp;
        tot += amp;
        amp *= gain;
    }
    return n / tot;
}

static void build_textures(void) {
    const int S = 128;
    u8* px = malloc(S * S);
    // generic detail (paving, sea surface)
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            float n = fbm_tile(x, y, S, 8, 4, 0.6f);
            float speck = hash01(x * 3 + 1, y * 5 + 2) > 0.93f ? -0.25f : 0;
            px[y * S + x] = (u8)clampf(128 + (n * 0.75f + speck) * 34, 0, 255);
        }
    wr_tex_mip_i8(&s_detail, S, S, px, 8);
    // grass: clumps, darker roots between them and bright blade tips
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            float clump = fbm_tile(x, y, S, 16, 3, 0.55f), fine = fbm_tile(x + 31, y + 7, S, 64, 1, 0.5f);
            float blade = hash01(x, y + 4000);
            float v = clump * 0.55f + fine * 0.3f + (blade > 0.82f ? 0.35f : blade < 0.12f ? -0.3f : 0);
            px[y * S + x] = (u8)clampf(128 + v * 52, 0, 255);
        }
    wr_tex_mip_i8(&s_tex_grass, S, S, px, 8);
    // sand: wind ripples warped by noise, plus grain
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            float warp = fbm_tile(x, y, S, 4, 2, 0.5f) * 1.3f;
            float rip = sinf(TAU_F * (y * 6.0f / S + warp));
            float grain = hash01(x + 900, y) - 0.5f;
            float v = rip * 0.45f + grain * 0.35f + fbm_tile(x + 50, y, S, 16, 2, 0.5f) * 0.3f;
            px[y * S + x] = (u8)clampf(128 + v * 34, 0, 255);
        }
    wr_tex_mip_i8(&s_tex_sand, S, S, px, 8);
    // rock: horizontal strata with cracks; t runs with height so cliffs show layers
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            float wob = fbm_tile(x, y, S, 4, 3, 0.55f) * 0.45f;
            float band = sinf(TAU_F * (y * 3.0f / S + wob)) * 0.5f + sinf(TAU_F * (y * 7.0f / S + wob * 1.7f)) * 0.3f;
            float crack = fabsf(fbm_tile(x + 11, y + 3, S, 8, 2, 0.5f));
            float v = band * 0.3f + fbm_tile(x + 70, y + 20, S, 16, 3, 0.6f) * 0.6f - smoothstep(0.035f, 0.0f, crack) * 0.3f;
            px[y * S + x] = (u8)clampf(128 + v * 48, 0, 255);
        }
    wr_tex_mip_i8(&s_tex_rock, S, S, px, 8);
    free(px);
}

// ---------------------------------------------------------------- build / bake / draw

void wt_build(void) {
    for (int j = 0; j < GV; j++)
        for (int i = 0; i < GV; i++) s_h[j * GV + i] = wt_shape(WT_X0 + i * WT_CELL, WT_X0 + j * WT_CELL);
    vtxfmt();
    for (int cj = 0; cj < CHUNKS; cj++)
        for (int ci = 0; ci < CHUNKS; ci++) build_chunk(ci, cj);
    build_paving(&s_pave_plaza, g_spot[SPOT_PLAZA], PLAZA_PAVE_R, 0.7f, 77);
    build_paving(&s_pave_lh, g_spot[SPOT_LIGHTHOUSE], LH_TERRACE_R + 0.6f, 0.5f, 91);
    build_textures();
    u32 tris = 0, lod = 0;
    for (int i = 0; i < CHUNKS * CHUNKS; i++) { tris += s_tc[i].nt[0]; lod += s_tc[i].nt[1]; }
    test_log("world: terrain %u tris (far lod %u) in %d chunks, plaza paving %u tris", (unsigned)tris, (unsigned)lod,
             CHUNKS * CHUNKS, (unsigned)s_pave_plaza.m->ntris);
}

const Texture* wt_detail_tex(void) { return &s_detail; }

int wt_grid_ref(float x, float z) {
    int gi = clampi((int)((x - WT_X0) / WT_CELL + 0.5f), 0, WT_N), gj = clampi((int)((z - WT_X0) / WT_CELL + 0.5f), 0, WT_N);
    return gj * GV + gi;
}

float wt_shadow_ref(int ref) {
    int gi = ref % GV, gj = ref / GV;
    int ci = gi / CHUNK_CELLS, cj = gj / CHUNK_CELLS;
    if (ci >= CHUNKS) ci = CHUNKS - 1;
    if (cj >= CHUNKS) cj = CHUNKS - 1;
    const u8* sh = s_tc[cj * CHUNKS + ci].shadow[world_time()];
    if (!sh) return 1;
    return sh[(gj - cj * CHUNK_CELLS) * CV + gi - ci * CHUNK_CELLS] / 255.0f;
}

void wt_bake(void) {
    for (int i = 0; i < CHUNKS * CHUNKS; i++) relight_chunk(&s_tc[i]);
    relight_mesh(&s_pave_plaza);
    relight_mesh(&s_pave_lh);
}

// vertex color x detail(7 m) x detail(31 m), each centered on 0.5 and scaled x2
static void detail_begin(void) {
    Mtx t0 = {{1.0f / 7.0f, 0, 0, 0}, {0, 0, 1.0f / 7.0f, 0}, {0, 0, 0, 1}};
    Mtx t1 = {{0, 0, 1.0f / 29.0f, 0.37f}, {-1.0f / 29.0f, 0, 0, 0.11f}, {0, 0, 0, 1}};
    GX_LoadTexMtxImm(t0, GX_TEXMTX0, GX_MTX2x4);
    GX_LoadTexMtxImm(t1, GX_TEXMTX1, GX_MTX2x4);
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(2);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX0);
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX1);
    tex_bind(&s_detail, GX_TEXMAP0);
    tex_bind(&s_detail, GX_TEXMAP1);
    GX_SetNumTevStages(2);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_RASC, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP1, GX_COLORNULL);
    GX_SetTevSwapMode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_CPREV, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

static void draw_detail(const Mesh* m) {
    Mtx id;
    mtx_identity(id);
    wr_load_model(id);
    wr_bind(m, m->pos, m->clr);
    GX_CallDispList(m->dl, m->dl_size);
    wr_count_tris(m->ntris);
    wr_stat(WS_TERRAIN, m);
}

static void tev_lerp_stage(u8 st, u8 tc, u8 map, u8 chan) {
    GX_SetTevOrder(st, tc, map, chan);
    GX_SetTevSwapMode(st, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(st, GX_CC_CPREV, GX_CC_TEXC, GX_CC_RASA, GX_CC_ZERO);
    GX_SetTevKAlphaSel(st, GX_TEV_KASEL_1);
    GX_SetTevAlphaIn(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
    GX_SetTevColorOp(st, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(st, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

// grass detail, lerped to sand by the second color's alpha and to rock strata by the first's,
// then multiplied by the baked light (x2: textures are centered on mid grey)
static void material_begin(void) {
    Mtx tg = {{1.0f / 5.0f, 0, 0, 0}, {0, 0, 1.0f / 5.0f, 0}, {0, 0, 0, 1}};
    Mtx ts = {{0.8f / 3.6f, 0, 0.6f / 3.6f, 0.2f}, {-0.6f / 3.6f, 0, 0.8f / 3.6f, 0.7f}, {0, 0, 0, 1}};
    Mtx tr = {{0.6f / 9.0f, 0.0f, 0.8f / 9.0f, 0}, {0.02f, 1.0f / 8.0f, 0.015f, 0}, {0, 0, 0, 1}};
    GX_LoadTexMtxImm(tg, GX_TEXMTX0, GX_MTX2x4);
    GX_LoadTexMtxImm(ts, GX_TEXMTX1, GX_MTX2x4);
    GX_LoadTexMtxImm(tr, GX_TEXMTX2, GX_MTX2x4);
    GX_SetNumChans(2);
    GX_SetChanCtrl(GX_COLOR0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_COLOR1, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA1, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(3);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX0);
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX1);
    GX_SetTexCoordGen(GX_TEXCOORD2, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX2);
    tex_bind(&s_tex_grass, GX_TEXMAP0);
    tex_bind(&s_tex_sand, GX_TEXMAP1);
    tex_bind(&s_tex_rock, GX_TEXMAP2);
    GX_SetNumTevStages(4);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_TEXC);
    GX_SetTevKAlphaSel(GX_TEVSTAGE0, GX_TEV_KASEL_1);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    tev_lerp_stage(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP1, GX_COLOR1A1);
    tev_lerp_stage(GX_TEVSTAGE2, GX_TEXCOORD2, GX_TEXMAP2, GX_COLOR0A0);
    GX_SetTevOrder(GX_TEVSTAGE3, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE3, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE3, GX_CC_ZERO, GX_CC_CPREV, GX_CC_RASC, GX_CC_ZERO);
    GX_SetTevKAlphaSel(GX_TEVSTAGE3, GX_TEV_KASEL_1);
    GX_SetTevAlphaIn(GX_TEVSTAGE3, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
    GX_SetTevColorOp(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    vtxfmt();
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_CLR0, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_CLR1, GX_INDEX16);
}

void wt_draw(void) {
    gfx_blend(BLEND_OFF);
    gfx_depth(true, true);
    gfx_cull(GX_CULL_BACK);
    Mtx id;
    mtx_identity(id);
    wr_load_model(id);
    material_begin();
    for (int i = 0; i < CHUNKS * CHUNKS; i++) {
        TChunk* c = &s_tc[i];
        if (!c->nt[0] || !wr_visible(c->center, c->radius)) continue;
        float d = wr_dist(c->center) - c->radius;
        int l = d > 60 && c->nt[2] ? 2 : d > 28 && c->nt[1] ? 1 : 0;
        GX_SetArray(GX_VA_POS, c->pos, 12);
        GX_SetArray(GX_VA_CLR0, c->clr, 4);
        GX_SetArray(GX_VA_CLR1, c->mat, 4);
        GX_CallDispList(c->dl[l], c->dl_size[l]);
        wr_count_tris(c->nt[l]);
        Mesh fake = {0};
        fake.ntris = c->nt[l];
        wr_stat(WS_TERRAIN, &fake);
    }
    detail_begin();
    if (wr_visible(g_spot[SPOT_PLAZA], PLAZA_PAVE_R)) draw_detail(s_pave_plaza.m);
    if (wr_visible(g_spot[SPOT_LIGHTHOUSE], LH_TERRACE_R + 1)) draw_detail(s_pave_lh.m);
}
