// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// pebble isle terrain: analytic shape -> height grid -> smooth chunks with baked light
// and a mipmapped detail texture projected from above
#include "world_internal.h"
#include "strip.h"
#include <ogc/lwp_watchdog.h>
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

static inline float hash24(int x, int z) { return (float)(wt_hash(x, z) & 0xffffff); }
static inline float hash01(int x, int z) { return hash24(x, z) / 16777215.0f; }

// a million calls while the island loads: no library floor, and a cell's corners are kept for the next call in it
static float vnoise(float x, float z) {
    static struct { u32 key; float a, b, c, d; } memo[64];
    int ix = (int)x - (x < 0), iz = (int)z - (z < 0);
    float fx = x - ix, fz = z - iz;
    fx = fx * fx * (3 - 2 * fx);
    fz = fz * fz * (3 - 2 * fz);
    u32 key = (u32)(ix + 0x4000) << 16 | (u16)(iz + 0x4000);   // never 0, an empty entry, this side of 16000 cells
    typeof(memo[0])* m = &memo[(ix + iz * 11) & 63];
    if (m->key != key)
        *m = (typeof(memo[0])){key, hash24(ix, iz), hash24(ix + 1, iz), hash24(ix, iz + 1), hash24(ix + 1, iz + 1)};
    return lerpf(lerpf(m->a / 16777215.0f, m->b / 16777215.0f, fx), lerpf(m->c / 16777215.0f, m->d / 16777215.0f, fx), fz) * 2 - 1;
}

float wt_noise(float x, float z) { return vnoise(x, z) * 0.65f + vnoise(x * 2.13f + 5.3f, z * 2.13f - 1.7f) * 0.35f; }

// ---------------------------------------------------------------- polylines

typedef WtP2 P2;

// the river leaves the waterfall pool and runs down a gorge into the bay
const P2 g_river[WT_RIVER_N] = {{0, -14}, {3, -8.5f}, {6.5f, -3.5f}, {9, 0}, {12.5f, 3}};

// a polyline measured once: 1e9 separates pieces
typedef struct { float x, z, dx, dz, len, len2, acc; } Seg;
static int measure(const P2* pts, int n, Seg* s) {
    int k = 0;
    float acc = 0;
    for (int i = 0; i + 1 < n; i++) {
        if (pts[i].x > 1e8f || pts[i + 1].x > 1e8f) { acc = 0; continue; }
        float dx = pts[i + 1].x - pts[i].x, dz = pts[i + 1].z - pts[i].z, len = sqrtf(dx * dx + dz * dz);
        s[k++] = (Seg){pts[i].x, pts[i].z, dx, dz, len, len * len, acc};
        acc += len;
    }
    return k;
}

static float seg_dist2(const Seg* s, float x, float z, float* t) {
    *t = saturate(((x - s->x) * s->dx + (z - s->z) * s->dz) / s->len2);
    float dx = x - (s->x + s->dx * *t), dz = z - (s->z + s->dz * *t);
    return dx * dx + dz * dz;
}

// distance to the river and the normalized position along it
static float river_dist(float x, float z, float* t_out) {
    static Seg s[WT_RIVER_N];
    static float inv;
    static int n;
    if (!n) {
        n = measure(g_river, WT_RIVER_N, s);
        inv = 1 / (s[n - 1].acc + s[n - 1].len);
    }
    float best = 1e18f, at = 0, t;
    int seg = 0;
    for (int i = 0; i < n; i++) {
        float d = seg_dist2(&s[i], x, z, &t);
        if (d < best) { best = d; at = t; seg = i; }
    }
    *t_out = (s[seg].acc + at * s[seg].len) * inv;
    return sqrtf(best);
}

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
    float dx = x - cx, dz = z - cz, e = (dx * dx + dz * dz) / (2 * s * s);
    return e > 30 ? 0 : a * expf(-e);
}

#define BAY_R 30.0f
#define MT_X (-12.0f)
#define MT_Z (-26.0f)
#define MT_H 46.0f
#define MT_R 46.0f

// noise stays within one, so where it cannot change the outcome it is never worked out
static float islet(float L, float c, float x, float z, float ox, float amp) {
    return c + amp * 1.001f <= L ? L : maxf(L, c + wt_noise(x * 0.3f + ox, z * 0.3f) * amp);
}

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
    L = islet(L, circ(x, z, -72, 58, 6.5f), x, z, 0, 1.5f);
    L = islet(L, circ(x, z, 22, -75, 5.0f), x, z, 9, 1.2f);
    L = islet(L, circ(x, z, 64, 72, 4.0f), x, z, -4, 1.0f);
    float db = v3_dist_xz(v3(x, 0, z), g_spot[SPOT_BAY]) - BAY_R;
    if (db - 1.51f < L) L = minf(L, db + wt_noise(x * 0.1f, z * 0.1f + 4) * 1.5f);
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

typedef struct { V3 c; float flat, blend; bool roll; } Flat;   // roll: the edge turns over slowly before it drops
static const Flat FLATS[] = {
    {{2.0f, 0.55f, 24.0f}, 12.0f + 2.6f, 6.0f},
    {{-38.0f, 3.32f, 6.0f}, PLAZA_PAVE_R + 1.6f, 10.0f},
    {{56.0f, 11.92f, -42.0f}, LH_TERRACE_R + 1.0f + 2.6f, 6.0f},
    {{-52.0f, 20.0f, -30.0f}, 6.0f + 2.6f, 8.0f, true},   // a sharp rim shows the grid as teeth against the sea
    {{55.0f, 0.55f, 40.0f}, 2.5f, 5.0f},
    {{-62.0f, 2.9f, 8.0f}, 8.8f, 5.0f},
    {{-46.0f, 3.1f, 30.0f}, 7.6f, 5.0f},
    {{-19.6f, 3.4f, 0.8f}, 3.4f, 5.0f},   // the cafe and its tables, cut into the foot of the hill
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
        float inland = L <= bw ? 0 : 1.8f * smoothstep(bw, bw + 22, L) + wt_noise(x * 0.07f, z * 0.07f) * 1.2f * smoothstep(bw, bw + 10, L);
        float hills = gauss(x, z, -54, -30, 15.0f, 8.5f) + gauss(x, z, 50, -40, 10.5f, 9) + gauss(x, z, 30, -36, 5, 7) +
                      gauss(x, z, 30, 45, 4, 7) + gauss(x, z, -52, 28, 4, 9) + gauss(x, z, -60, 4, 3, 8) +
                      gauss(x, z, -72, 58, 4.5f, 3) + gauss(x, z, 22, -75, 7, 2.6f) + gauss(x, z, 64, 72, 3, 2.2f);
        float ramp = smoothstep(bw * 0.6f, bw * 0.6f + lerpf(16, 3.5f, cw), L);
        h += (inland + hills + mountain(x, z)) * ramp;
    }
    // the gorge: a flat river bed whose walls steepen toward the waterfall at its head
    float t, d = river_dist(x, z, &t);
    if (d < 40) {
        // near the head the wall is a sheer cliff the waterfall pours over
        float wall = lerpf(6.0f, 1.0f, smoothstep(0.0f, 0.35f, t)), w = river_half(t);
        float c = river_bed(t) + maxf(0, d - w) * wall;
        if (c - 0.36f < h) h = minf(h, c + wt_noise(x * 0.4f, z * 0.4f) * 0.35f * smoothstep(w, w + 3, d));
    }
    for (int s = 0; s < ARRAY_LEN(FLATS); s++) {
        float fd = v3_dist_xz(v3(x, 0, z), FLATS[s].c);
        float e = saturate((fd - FLATS[s].flat) / FLATS[s].blend), w = 1 - e * e * (FLATS[s].roll ? e * (4 - 3 * e) : 3 - 2 * e);
        h = lerpf(h, FLATS[s].c.y, w);
    }
    // the bay: a sandy lagoon floor that deepens toward its mouth, always below the waves inside
    float db = v3_dist_xz(v3(x, 0, z), g_spot[SPOT_BAY]);
    if (db < 40) {
        float floor_y = lerpf(-3.0f + 0.5f * wt_noise(x * 0.09f, z * 0.09f), -9.0f, smoothstep(22, 40, db));
        h = maxf(h, floor_y);
        h = minf(h, lerpf(-0.8f, 4.0f, smoothstep(24.5f, BAY_R + 2, db)));
        // its cliff stops at the lighthouse terrace instead of cutting the ground away under the paving
        if (v3_dist_xz(v3(x, 0, z), g_spot[SPOT_LIGHTHOUSE]) < LH_TERRACE_R + 1.4f) h = g_spot[SPOT_LIGHTHOUSE].y - 0.08f;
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

static float segs_dist2(const Seg* s, int n, float x, float z) {
    float best = 1e18f, t;
    for (int i = 0; i < n; i++) best = minf(best, seg_dist2(&s[i], x, z, &t));
    return best;
}

static float trail_dist2(float x, float z) {
    static Seg s[ARRAY_LEN(TRAIL_PTS)];
    static int n;
    if (!n) n = measure(TRAIL_PTS, ARRAY_LEN(TRAIL_PTS), s);
    return segs_dist2(s, n, x, z);
}
static float road_dist2(float x, float z) {
    static Seg s[ARRAY_LEN(ROAD_PTS)];
    static int n;
    if (!n) n = measure(ROAD_PTS, ARRAY_LEN(ROAD_PTS), s);
    return segs_dist2(s, n, x, z);
}

float wt_path_dist(float x, float z) { return sqrtf(minf(trail_dist2(x, z), road_dist2(x, z))); }
float wt_trail_dist(float x, float z) { return sqrtf(trail_dist2(x, z)); }
V3 wt_trail_dir(float x, float z) {
    float best = 1e9f, at = 0;
    for (int k = 0; k < 48; k++) {
        float a = PI_F * k / 48, dx = sinf(a) * 3, dz = cosf(a) * 3, d = wt_trail_dist(x + dx, z + dz) + wt_trail_dist(x - dx, z - dz);
        if (d < best) { best = d; at = a; }
    }
    return v3(sinf(at), 0, cosf(at));
}
float wt_road_dist(float x, float z) { return sqrtf(road_dist2(x, z)); }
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
    float t, rd = river_dist(x, z, &t);
    if (rd < river_half(t) + 1.0f + margin) return true;
    return wt_path_dist(x, z) < 1.6f + margin * 0.5f;
}

// ---------------------------------------------------------------- exact grid height

static inline float gh(int i, int j) { return s_h[clampi(j, 0, WT_N) * GV + clampi(i, 0, WT_N)]; }
float wt_grid(int i, int j) { return gh(i, j); }
V3 wt_grid_normal(int i, int j) {
    return v3_norm(v3(gh(i - 1, j) - gh(i + 1, j), 2 * WT_CELL, gh(i, j - 1) - gh(i, j + 1)));
}

float wt_height(float x, float z) {
    float gx = (x - WT_X0) / WT_CELL, gz = (z - WT_X0) / WT_CELL;
    if (gx < 0 || gz < 0 || gx >= WT_N || gz >= WT_N) return wt_shape(x, z);
    int i = (int)gx, j = (int)gz;
    float fx = gx - i, fz = gz - j;
    const float* g = &s_h[j * GV + i];
    float h00 = g[0], h10 = g[1], h01 = g[GV], h11 = g[GV + 1];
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
    // each layer is mixed only where some of it shows, and its noise worked out only where it can matter
    float slope = 1 - n.y, nz = (y > 0.45f && y < 2) || y > 26.9f ? wt_noise(x * 0.07f, z * 0.07f) : 0;
    float sand_line = 1.05f + 0.45f * nz;
    float t, rd = river_dist(x, z, &t);
    // sand on beaches and the seabed, pebbles on the river bed
    float sd = 1 - smoothstep(sand_line - 0.15f, sand_line + 0.5f, y);
    if (rd < 30) sd = maxf(sd, (1 - smoothstep(wt_river_half(t), wt_river_half(t) + 1.2f, rd)) * 0.8f);
    // rock: cliffs, and bare rock taking over toward the summit
    float rk = smoothstep(0.44f, 0.62f, slope + (slope > 0.359f && slope < 0.701f ? 0.08f * wt_noise(x * 0.2f, z * 0.2f) : 0));
    rk = maxf(rk, smoothstep(31, 39, y + nz * 4) * 0.9f);
    if (y < -1.0f) rk *= smoothstep(-3.0f, -1.0f, y);
    GXColor grass = GRASS_B, rock = ROCK_A, sand = SAND_WET;
    if (sd < 1) {
        // broad meadow variation, darker and lusher up the mountain
        float g = wt_noise(x * 0.04f + 11, z * 0.04f - 7), g2 = wt_noise(x * 0.13f - 3, z * 0.13f + 9);
        grass = color_lerp(GRASS_B, GRASS_A, smoothstep(-0.6f, 0.2f, g));
        grass = color_lerp(grass, GRASS_C, smoothstep(0.25f, 0.9f, g) * 0.6f);
        grass = color_lerp(grass, GRASS_D, smoothstep(0.2f, 0.8f, g2) * 0.45f);
        grass = color_lerp(grass, FOREST, smoothstep(7, 18, y) * (0.55f + 0.25f * g2));
    }
    if (rk > 0) {
        rock = color_lerp(ROCK_A, ROCK_B, saturate(0.5f + 0.5f * wt_noise(x * 0.15f, z * 0.15f)));
        rock = color_lerp(rock, ROCK_W, smoothstep(-0.5f, 2.0f, y) * smoothstep(5.0f, 1.0f, y) * 0.6f);
        // weathering runs down the faces in broad warm and dark streaks
        float streak = wt_noise(x * 0.27f + 2, z * 0.27f + y * 0.05f), warm = wt_noise(x * 0.09f - 4, y * 0.16f + z * 0.05f);
        rock = color_scale(color_lerp(rock, rgb(176, 148, 116), 0.35f * saturate(0.4f + warm)), 1.0f + 0.16f * streak);
    }
    if (sd > 0) {
        if (y < -0.2f) sand = color_lerp(SAND_WET, SAND_DEEP, smoothstep(-0.2f, -3.0f, y));
        else sand = color_lerp(color_lerp(SAND_WET, SAND, smoothstep(-0.1f, 0.35f, y)), SAND_DRY, smoothstep(0.5f, sand_line, y) * 0.7f);
        // the high-water mark: a soft band of damp darker sand with broken edges
        float tide = smoothstep(0.22f, 0.36f, y) * smoothstep(0.62f, 0.46f, y);
        if (tide > 0) sand = color_scale(sand, 1.0f - 0.1f * saturate(tide * (0.6f + 0.4f * wt_noise(x * 0.35f, z * 0.35f))));
        // damp hollows and sun-bleached rises a few metres across
        float damp = y > 0 ? wt_noise(x * 0.12f + 5, z * 0.12f - 17) * 0.65f + wt_noise(x * 0.33f - 9, z * 0.33f + 2) * 0.35f : 0;
        if (y > 0) sand = color_lerp(sand, damp > 0 ? rgb(240, 226, 196) : rgb(178, 152, 114), fabsf(damp) * (damp > 0 ? 0.55f : 0.6f));
    }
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

// where people walk the wind ripples are gone: the beach itself, and along the trails
static float trodden(float x, float y, float z) {
    if (y < 0.05f) return 0;
    float b = smoothstep(19, 8, v3_dist_xz(v3(x, 0, z), g_spot[SPOT_BEACH]));
    float k = maxf(b * 0.8f, smoothstep(3.2f, 1.2f, wt_path_dist(x, z)));
    return saturate(k + 0.75f * wt_noise(x * 0.17f + 31, z * 0.17f - 12) * (0.35f + k)) * smoothstep(0.05f, 0.3f, y);
}

static u32 pack(GXColor c, float ao) { return ((u32)c.r << 24) | ((u32)c.g << 16) | ((u32)c.b << 8) | (u8)(clampf(ao, 0, 1) * 255); }

// ---------------------------------------------------------------- terrain chunks (custom display lists)

#define CHUNKS 6
#define CHUNK_CELLS (WT_N / CHUNKS)
#define CV (CHUNK_CELLS + 1)
#define NV (CV * CV)
#define NSK (4 * CHUNK_CELLS)          // skirt vertices, one below each border vertex
#define NVA (NV + NSK)

// what a triangle's blend needs: most of the island is one plain ground, which takes 3 stages instead of 13
enum { N_GRASS = 1, N_SAND = 2, N_ROCK = 4, N_STEEP = 8, N_TROD = 16, N_WATER = 32, N_ALL = 64 };
typedef struct { void* dl; u32 size; u16 nt; u8 need; } Part;

typedef struct {
    f32* pos;                 // gpu: position
    u8* clr;                  // gpu: lit color, alpha = rock weight
    u8* mat;                  // gpu: alpha = sand weight
    f32* nrm;                 // cpu only, for baking
    u32* base;                // color + ao
    Part* part[4];            // per lod, by what they need
    u8 np[4];
    u32 nt[4];
    WBox box;
} TChunk;

#define WR_Y0 (-10.0f)
#define WR_Y1 2.0f
#define WR_N 64
static TChunk s_tc[CHUNKS * CHUNKS];
// below this the floor is one sheet past the grid, so a low look through the shallows never comes out at the sky
#define BED_Y (-4.6f)
#define BED_EXT 240.0f
static GXColor s_floor[WR_N];          // flat sand seen through the water ramp, by height
static Texture s_tex_grass, s_tex_sand, s_tex_trod, s_tex_rock, s_tex_boulder;
// per-pixel ramp over world height: wet band at the waterline, shallow hue and depth absorption.
// done in tev so the waterline stays crisp on coarse lods and steep cliffs
static Texture s_tex_water;

typedef struct { Mesh* m; u32* base; } WBake;
static WBake s_pave_plaza, s_pave_lh, s_pave_plaza_far, s_pave_lh_far;

static V3 grid_normal(int i, int j) {
    return v3_norm(v3(gh(i - 1, j) - gh(i + 1, j), 2 * WT_CELL, gh(i, j - 1) - gh(i, j + 1)));
}

// a grid breaks steep crests into teeth one cell wide, so the high crags are eased; trails and level spots stay
static float crag(float x, float y, float z) {
    float k = smoothstep(6, 11, y) * smoothstep(2.5f, 5, wt_path_dist(x, z));
    for (int s = 0; s < SPOT_COUNT; s++) k *= smoothstep(g_spot_r[s] + 2, g_spot_r[s] + 6, v3_dist_xz(v3(x, 0, z), g_spot[s]));
    return k;
}

static bool ease_crags_step(u64 t0) {
    static float *src, *k;
    static int row;
    if (!src) {
        src = pi_alloc(sizeof s_h, 8, "terrain");
        k = pi_alloc(sizeof s_h, 8, "terrain");
        for (int i = 0; i < GV * GV; i++) k[i] = -1;
    }
    // four passes over the grid, each reading what the last one left
    for (; row < 4 * WT_N; row++) {
        int j = row % WT_N;
        if (wr_ms_since(t0) > 2.5f) return false;
        if (!j) { memcpy(src, s_h, sizeof s_h); continue; }
        for (int i = 1; i < WT_N; i++) {
            const float* p = &src[j * GV + i];
            if (*p < 6) continue;
            float drop = maxf(maxf(fabsf(p[-1] - *p), fabsf(p[1] - *p)), maxf(fabsf(p[-GV] - *p), fabsf(p[GV] - *p))) / WT_CELL;
            if (drop < 0.8f) continue;
            float side = p[-1] + p[1] + p[-GV] + p[GV], diag = p[-GV - 1] + p[-GV + 1] + p[GV - 1] + p[GV + 1], *q = &k[j * GV + i];
            if (*q < 0) *q = crag(WT_X0 + i * WT_CELL, *p, WT_X0 + j * WT_CELL);
            s_h[j * GV + i] = lerpf(*p, side / 6 + diag / 12, smoothstep(0.8f, 1.7f, drop) * *q * 0.7f);
        }
    }
    free(src);
    free(k);
    return true;
}

static void* alloc32z(u32 n) {
    void* p = pi_alloc((n + 31) & ~31u, 32, "terrain");
    memset(p, 0, n);
    return p;
}

static void vtxfmt(void) {
    GX_SetVtxAttrFmt(GX_VTXFMT2, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT2, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT2, GX_VA_CLR1, GX_CLR_RGBA, GX_RGBA8, 0);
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

// the chunk border, counter-clockwise from above
static u16 s_sk_src[NSK];
static void skirt_ring(void) {
    int n = 0, k = 1, E = CHUNK_CELLS;
    for (int q = 0; q < E; q += k) s_sk_src[n++] = (u16)(q * CV);
    for (int q = 0; q < E; q += k) s_sk_src[n++] = (u16)(E * CV + q);
    for (int q = E; q > 0; q -= k) s_sk_src[n++] = (u16)(q * CV + E);
    for (int q = E; q > 0; q -= k) s_sk_src[n++] = (u16)q;
}

static void build_chunk(int ci, int cj) {
    TChunk* c = &s_tc[cj * CHUNKS + ci];
    c->pos = alloc32z(NVA * 12);
    c->clr = alloc32z(NVA * 4);
    c->mat = alloc32z(NVA * 4);
    c->nrm = pi_alloc(NV * 12, 8, "terrain");
    c->base = pi_alloc(NV * 4, 8, "terrain");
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
            // r: how steep, g: which side (1 = the slope faces along x), b: trodden rather than rippled sand, a: sand weight
            float side = n.x * n.x / maxf(n.x * n.x + n.z * n.z, 1e-6f);
            c->mat[v * 4] = (u8)(255 * smoothstep(0.28f, 0.62f, 1 - n.y));
            c->mat[v * 4 + 1] = (u8)(255 * smoothstep(0.2f, 0.8f, side));
            c->mat[v * 4 + 2] = (u8)(255 * trodden(x, y, z));
            c->mat[v * 4 + 3] = (u8)(saturate(mt.sand) * 255);
            lo = v3(minf(lo.x, x), minf(lo.y, y), minf(lo.z, z));
            hi = v3(maxf(hi.x, x), maxf(hi.y, y), maxf(hi.z, z));
        }
    c->box = (WBox){lo, hi};
    // skirts hang below the border of a coarse chunk, over the gap to a finer neighbour
    for (int s = 0; s < NSK; s++) {
        int v = s_sk_src[s], o = NV + s;
        c->pos[o * 3] = c->pos[v * 3];
        c->pos[o * 3 + 1] = c->pos[v * 3 + 1] - 2.5f;
        c->pos[o * 3 + 2] = c->pos[v * 3 + 2];
        memcpy(&c->mat[o * 4], &c->mat[v * 4], 4);
        c->clr[o * 4 + 3] = c->clr[v * 4 + 3];
    }
    DCFlushRange(c->pos, NVA * 12);
    DCFlushRange(c->mat, NVA * 4);
}

// ---------------------------------------------------------------- lods

// lods are cut from one hierarchy of right triangles, so chunks split alike at a border; coarse ones also hang a skirt
typedef struct { u8 ax, ay, bx, by, cx, cy; } RTri;     // long side a-b, right angle at c
#define RT_ALL (2 * CHUNK_CELLS * CHUNK_CELLS - 2)
#define RT_PARENTS (RT_ALL - CHUNK_CELLS * CHUNK_CELLS)
typedef struct { float h, col, nrm; } LodTol;           // what may be off: metres, colour and slope (0..1)
static const LodTol TOL[4] = {{0.004f, 0.012f, 0.05f}, {0.15f, 0.07f, 0.22f}, {0.5f, 0.16f, 0.5f}, {1.3f, 0.3f, 0.9f}};
static RTri* s_rt;
static float* s_err;
static u16 *s_idx, *s_pick;
static int s_nidx;

static void rt_begin(void) {
    s_rt = pi_alloc(sizeof(RTri) * RT_ALL, 8, "terrain");
    s_err = pi_alloc((GV * GV) * sizeof(float), 8, "terrain");
    s_idx = pi_alloc((CHUNK_CELLS * CHUNK_CELLS * 2 + NSK * 2) * 3 * sizeof(u16), 8, "terrain");
    s_pick = pi_alloc((CHUNK_CELLS * CHUNK_CELLS * 2 + NSK * 2) * 3 * sizeof(u16), 8, "terrain");
    for (int i = 0; i < RT_ALL; i++) {
        int id = i + 2, ax = 0, ay = 0, bx = 0, by = 0, cx = 0, cy = 0;
        if (id & 1) bx = by = cx = CHUNK_CELLS;
        else ax = ay = cy = CHUNK_CELLS;
        while ((id >>= 1) > 1) {
            int mx = (ax + bx) >> 1, my = (ay + by) >> 1;
            if (id & 1) { bx = ax; by = ay; ax = cx; ay = cy; }
            else { ax = bx; ay = by; bx = cx; by = cy; }
            cx = mx; cy = my;
        }
        s_rt[i] = (RTri){(u8)ax, (u8)ay, (u8)bx, (u8)by, (u8)cx, (u8)cy};
    }
}

// height counts for more round level ground and at the waterline, where every slip shows from afar
static float edge_weight(float x, float y, float z) {
    float k = 2 * smoothstep(0.9f, 0.4f, fabsf(y - 0.1f));
    for (int s = 1; s < 4; s++) k = maxf(k, 5 * smoothstep(6, 4, fabsf(v3_dist_xz(v3(x, 0, z), FLATS[s].c) - FLATS[s].flat)));
    return 1 + k;
}

// how far the straight line a-b strays from the ground at its middle, in units of the tolerance
static float rt_off(const TChunk* c, int a, int b, int m, const LodTol* t) {
    const f32 *p = c->pos, *n = c->nrm;
    float y = p[m * 3 + 1], see = lerpf(0.2f, 1, smoothstep(-2.5f, 0.2f, y)), dn = 0, dc = 0;
    float dh = fabsf((p[a * 3 + 1] + p[b * 3 + 1]) * 0.5f - y) * n[m * 3 + 1] * edge_weight(p[m * 3], y, p[m * 3 + 2]);
    for (int k = 0; k < 3; k++) { float d = (n[a * 3 + k] + n[b * 3 + k]) * 0.5f - n[m * 3 + k]; dn += d * d; }
    u32 ca = c->base[a], cb = c->base[b], cm = c->base[m];
    for (int s = 0; s < 32; s += 8) dc = maxf(dc, fabsf((((ca >> s) & 255) + ((cb >> s) & 255)) * 0.5f - ((cm >> s) & 255)));
    // the texture weights count for half: they only trade one ground for another of about the same tone
    dc = maxf(dc, fabsf((c->clr[a * 4 + 3] + c->clr[b * 4 + 3]) * 0.25f - c->clr[m * 4 + 3] * 0.5f));
    for (int k = 0; k < 4; k++)
        if (k != 1) dc = maxf(dc, fabsf((c->mat[a * 4 + k] + c->mat[b * 4 + k]) * 0.25f - c->mat[m * 4 + k] * 0.5f));
    return maxf(maxf(dh / t->h, dc / (255 * t->col)), sqrtf(dn) / t->nrm) * see;
}

// one triangle of the hierarchy in every chunk, smallest first, so a border's error is whole before a parent reads it
static void rt_error(int i, int lod) {
    const RTri* t = &s_rt[i];
    int mx = (t->ax + t->bx) >> 1, my = (t->ay + t->by) >> 1;
    for (int k = 0; k < CHUNKS * CHUNKS; k++) {
        const TChunk* c = &s_tc[k];
        float *e = &s_err[(k / CHUNKS) * CHUNK_CELLS * GV + (k % CHUNKS) * CHUNK_CELLS], *m = &e[my * GV + mx];
        *m = maxf(*m, rt_off(c, t->ay * CV + t->ax, t->by * CV + t->bx, my * CV + mx, &TOL[lod]));
        if (i < RT_PARENTS) *m = maxf(*m, maxf(e[((t->ay + t->cy) >> 1) * GV + ((t->ax + t->cx) >> 1)], e[((t->by + t->cy) >> 1) * GV + ((t->bx + t->cx) >> 1)]));
    }
}

static void rt_tri(int a, int b, int c) {
    s_idx[s_nidx++] = (u16)a;
    s_idx[s_nidx++] = (u16)b;
    s_idx[s_nidx++] = (u16)c;
}

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

// a border edge in ring order, and the curtain below it
static void rt_skirt(const TChunk* c, int x0, int y0, int x1, int y1) {
    const int E = CHUNK_CELLS;
    int s0, s1;
    if (x0 == 0 && x1 == 0) { s0 = imin(y0, y1); s1 = imax(y0, y1); }
    else if (y0 == E && y1 == E) { s0 = E + imin(x0, x1); s1 = E + imax(x0, x1); }
    else if (x0 == E && x1 == E) { s0 = 3 * E - imax(y0, y1); s1 = 3 * E - imin(y0, y1); }
    else if (y0 == 0 && y1 == 0) { s0 = 4 * E - imax(x0, x1); s1 = 4 * E - imin(x0, x1); }
    else return;
    int a = s_sk_src[s0], b = s_sk_src[s1 % NSK];
    float ya = c->pos[a * 3 + 1], yb = c->pos[b * 3 + 1], gap = 0;
    for (int s = s0 + 1; s < s1; s++) gap = maxf(gap, lerpf(ya, yb, (float)(s - s0) / (s1 - s0)) - c->pos[s_sk_src[s] * 3 + 1]);
    if (gap < 0.02f || (ya < -3.5f && yb < -3.5f)) return;   // nothing to cover, or under deep water
    s1 %= NSK;
    rt_tri(NV + s0, NV + s1, b);
    rt_tri(NV + s0, b, a);
}

static void rt_cut(const TChunk* c, const float* e, bool skirt, int ax, int ay, int bx, int by, int cx, int cy) {
    int mx = (ax + bx) >> 1, my = (ay + by) >> 1;
    if (abs(ax - cx) + abs(ay - cy) > 1 && e[my * GV + mx] > 1) {
        rt_cut(c, e, skirt, cx, cy, ax, ay, mx, my);
        rt_cut(c, e, skirt, bx, by, cx, cy, mx, my);
        return;
    }
    int a = ay * CV + ax, b = by * CV + bx, d = cy * CV + cx;
    if (maxf(maxf(c->pos[a * 3 + 1], c->pos[b * 3 + 1]), c->pos[d * 3 + 1]) < BED_Y) return;
    if ((bx - ax) * (cy - ay) < (by - ay) * (cx - ax)) rt_tri(a, b, d);
    else rt_tri(a, d, b);
    if (!skirt) return;
    rt_skirt(c, ax, ay, bx, by);
    rt_skirt(c, bx, by, cx, cy);
    rt_skirt(c, cx, cy, ax, ay);
}

static u8 tri_blend(const TChunk* c, const u16* t) {
    int rock0 = 255, rock1 = 0, sand0 = 255, sand1 = 0, steep = 0, trod = 0;
    float y = 1e9f;
    for (int k = 0; k < 3; k++) {
        const u8* m = &c->mat[t[k] * 4];
        int rock = c->clr[t[k] * 4 + 3];
        rock0 = imin(rock0, rock); rock1 = imax(rock1, rock);
        sand0 = imin(sand0, m[3]); sand1 = imax(sand1, m[3]);
        steep = imax(steep, m[0]); trod = imax(trod, m[2]);
        y = minf(y, c->pos[t[k] * 3 + 1]);
    }
    // a weight of 2 in 255 cannot be seen
    u8 n = y < 0.9f ? N_WATER : 0;
    if (rock1 > 2) n |= N_ROCK;
    if (rock0 > 252) return n;
    if (sand0 < 253) n |= N_GRASS | (steep > 2 ? N_STEEP : 0);
    if (sand1 > 2) n |= N_SAND | (trod > 2 ? N_TROD : 0);
    return n;
}

// a few rare mixes ride along with a richer one: fewer changes of state, same picture
static u8 tri_need(const TChunk* c, const u16* t) {
    u8 n = tri_blend(c, t), dry = n & ~N_WATER;
    if (dry == N_SAND || n == (N_GRASS | N_WATER)) n |= N_WATER | (dry & N_GRASS ? N_SAND : 0);
    else if ((dry & N_GRASS) && (n & N_WATER) && (n & (N_ROCK | N_STEEP))) n = N_ALL - 1;
    else if ((dry & (N_SAND | N_GRASS)) == (N_SAND | N_GRASS) && (n & (N_ROCK | N_STEEP))) n = N_ALL - 1 - N_WATER;
    return n;
}

static void rt_chunk(int k, int lod) {
    static u8 has[CHUNK_CELLS * CHUNK_CELLS * 2 + NSK * 2];
    TChunk* c = &s_tc[k];
    const float* e = &s_err[(k / CHUNKS) * CHUNK_CELLS * GV + (k % CHUNKS) * CHUNK_CELLS];
    const int E = CHUNK_CELLS;
    s_nidx = 0;
    rt_cut(c, e, lod > 0, 0, 0, E, E, E, 0);
    rt_cut(c, e, lod > 0, E, E, 0, 0, 0, E);
    int n = c->nt[lod] = s_nidx / 3, of[N_ALL] = {0};
    for (int t = 0; t < n; t++) c->np[lod] += !of[has[t] = tri_need(c, &s_idx[t * 3])]++;
    Part* p = c->part[lod] = pi_alloc(sizeof(Part) * c->np[lod], 4, "terrain");
    for (int need = 0; need < N_ALL; need++) {
        if (!of[need]) continue;
        int m = 0;
        for (int t = 0; t < n; t++)
            if (has[t] == need) memcpy(&s_pick[3 * m++], &s_idx[t * 3], 6);
        *p = (Part){NULL, 0, (u16)m, (u8)need};
        p->dl = strip_dl(s_pick, m, NVA, 3, GX_VTXFMT2, &p->size);
        p++;
    }
}

static int s_lod, s_lodi;
static bool build_lods_step(u64 t0) {
    if (!s_rt) { rt_begin(); s_lodi = RT_ALL - 1; }
    while (s_lod < 4) {
        while (s_lodi >= -CHUNKS * CHUNKS) {
            if (s_lodi >= 0) rt_error(s_lodi, s_lod);
            else rt_chunk(-1 - s_lodi, s_lod);
            s_lodi--;
            if (wr_ms_since(t0) > 2.5f) return false;
        }
        memset(s_err, 0, GV * GV * sizeof(float));
        s_lodi = RT_ALL - 1;
        s_lod++;
    }
    free(s_rt); free(s_err); free(s_idx); free(s_pick);
    s_rt = NULL; s_err = NULL; s_idx = s_pick = NULL;
    return true;
}

// ---------------------------------------------------------------- relight

static void relight_chunk(TChunk* c) {
    if (!c->nt[0]) return;
    V3 L = v3_scale(v3_norm(g_wp.sun_dir), -1);
    float tr = g_wp.terr_shadow.r / 255.0f, tg = g_wp.terr_shadow.g / 255.0f, tb = g_wp.terr_shadow.b / 255.0f;
    float lr = g_wp.terr_lit.r / 255.0f, lg = g_wp.terr_lit.g / 255.0f, lb = g_wp.terr_lit.b / 255.0f;
    for (int v = 0; v < NV; v++) {
        const f32* n = &c->nrm[v * 3];
        float ndl = n[0] * L.x + n[1] * L.y + n[2] * L.z;
        // soft lambert-like wrap; cast shadows pull lit ground toward the shadow tint
        float k = smoothstep(-0.3f, 0.6f, ndl);
        float hi = 0.95f + 0.07f * smoothstep(0.6f, 0.95f, ndl) * k;
        float mr = lerpf(tr, lr, k) * hi, mg = lerpf(tg, lg, k) * hi, mb = lerpf(tb, lb, k) * hi;
        u32 b = c->base[v];
        float ao = (b & 255) / 255.0f;
        float cr = ((b >> 24) & 255) * mr * ao, cg = ((b >> 16) & 255) * mg * ao, cb = ((b >> 8) & 255) * mb * ao;
        u8* p = &c->clr[v * 4];
        p[0] = (u8)clampf(cr, 0, 255);
        p[1] = (u8)clampf(cg, 0, 255);
        p[2] = (u8)clampf(cb, 0, 255);
    }
    for (int s = 0; s < NSK; s++) memcpy(&c->clr[(NV + s) * 4], &c->clr[s_sk_src[s] * 4], 3);
    DCFlushRange(c->clr, NVA * 4);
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
// coarse builds one slab per ring sector (no tile joints) for the far view
static void build_paving(WBake* out, V3 c, float r_out, float curb_w, u32 seed, bool coarse) {
    static u32 base[8192];
    int nb = 0;
    mb_begin(0);
    // far off the joints between rings are thinner than a pixel and break into dashes: none there
    float y = c.y, gap = coarse ? 0.0f : 0.08f;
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
        int n = coarse ? (int)maxf(12, TAU_F * mid / 2.5f) : (int)(TAU_F * mid / (curb ? 2.0f : 1.5f)) + 1;
        float tg = coarse ? 0 : gap;
        float off = coarse ? 0 : hash01(ring, seed) * TAU_F;
        for (int i = 0; i < n; i++) {
            float a0 = off + TAU_F * i / n + tg / mid * 0.5f, a1 = off + TAU_F * (i + 1) / n - tg / mid * 0.5f;
            u32 h = wt_hash(i + ring * 131, seed);
            GXColor col = curb ? rgb(186, 180, 170) : coarse ? STONE[(ring + 1) & 3] : wb_vary(STONE[h & 3], h >> 4, 0.03f);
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
    out->m = mb_end();
    out->base = pi_alloc(sizeof(u32) * (nb ? nb : 1), 8, "terrain");
    memcpy(out->base, base, sizeof(u32) * nb);
}

// ---------------------------------------------------------------- procedural textures

enum { TX_DETAIL, TX_GRASS, TX_SAND, TX_TROD, TX_ROCK, TX_BOULDER, TX_COUNT };
#define TEX_S 256
static u8* s_lat;                     // random lattice shared by every tile

// octaves of value noise over one row of the unit tile; a cell is a whole number of texels, so its lattice blends once
static void fbm_row(float* out, int y, int oct0, int octs, float gain, int seed) {
    float amp = 1, tot = 0, ease[TEX_S / 4];
    memset(out, 0, sizeof(float) * TEX_S);
    for (int o = 0; o < octs; o++, seed++, amp *= gain) {
        int p = oct0 << o, w = TEX_S / p, m = p - 1, ox = seed * 29, oy = seed * 47;
        for (int k = 0; k < w; k++) { float t = (k + 0.5f) / w; ease[k] = t * t * (3 - 2 * t); }
        float fy = ease[y % w];
        const u8 *r0 = &s_lat[((y / w + oy) & 127) * 128], *r1 = &s_lat[((((y / w + 1) & m) + oy) & 127) * 128];
        float a = lerpf(r0[ox & 127], r1[ox & 127], fy) * (2.0f / 255) - 1;
        for (int i = 0; i < p; i++) {
            int c = (((i + 1) & m) + ox) & 127;
            float b = lerpf(r0[c], r1[c], fy) * (2.0f / 255) - 1, v = a * amp, d = (b - a) * amp;
            for (int k = 0; k < w; k++) *out++ += v + d * ease[k];
            a = b;
        }
        out -= TEX_S;
        tot += amp;
    }
    for (int x = 0; x < TEX_S; x++) out[x] /= tot;
}

// broken rock: angular facets with cracks between some of them, taller than wide, the way a cliff splits
typedef struct { float x, y, tone, crack; } Stone;
enum { ROCK_PAD = 2, ROCK_ROW = 26 + 2 * ROCK_PAD, ROCK_CELLS = ROCK_ROW * (19 + 2 * ROCK_PAD) };   // a border repeats the far side
static const struct { int cx, cy, seed; float crack; } ROCKS[5] = {{5, 3, 5, 0.9f}, {11, 8, 9, 0.8f}, {26, 19, 14, 0.5f}, {7, 6, 21, 0.7f}, {19, 15, 26, 0.5f}};
static Stone* s_stone;

static void lay_stones(void) {
    s_stone = pi_alloc(sizeof(Stone) * 5 * ROCK_CELLS, 8, "terrain");
    for (int l = 0; l < 5; l++)
        for (int k = 0; k < ROCK_CELLS; k++) {
            int cx = ROCKS[l].cx, cy = ROCKS[l].cy;
            u32 h = wt_hash((k % ROCK_ROW - ROCK_PAD + cx) % cx + ROCKS[l].seed * 97, (k / ROCK_ROW - ROCK_PAD + cy) % cy + ROCKS[l].seed);
            s_stone[l * ROCK_CELLS + k] = (Stone){0.02f + 0.96f * (h & 1023) / 1023.0f, 0.02f + 0.96f * ((h >> 10) & 1023) / 1023.0f,
                                                  (((h >> 20) & 255) / 127.5f - 1) * 0.75f, ROCKS[l].crack * (0.35f + ((h >> 13) & 127) / 127.0f)};
        }
}

static float facets(float u, float v, int layer) {
    int cx = ROCKS[layer].cx, cy = ROCKS[layer].cy;
    float fx = (u + 1) * cx, fy = (v + 1) * cy, f1 = 9, f2 = 9;
    int gx = (int)fx, gy = (int)fy;
    const Stone *mid = &s_stone[layer * ROCK_CELLS + (gy - cy + ROCK_PAD) * ROCK_ROW + gx - cx + ROCK_PAD], *top = mid;
    float bx = gx - fx, by = gy - fy;
    // the middle row first: it mostly settles both distances, and what cannot come closer is skipped
    static const s8 ROWS[3] = {0, -1, 1};
    float left = 1.25f * (0.02f - bx), right = 1.25f * (1.02f + bx), far[3] = {0, 1.05f * (0.02f - by), 1.05f * (1.02f + by)};
    for (int q = 0; q < 3; q++) {
        int j = ROWS[q];
        if (far[q] >= f2) continue;
        for (int i = -1; i <= 1; i++) {
            if (i && (i < 0 ? left : right) >= f2) continue;
            const Stone* s = &mid[j * ROCK_ROW + i];
            float ox = fabsf(bx + i + s->x), oy = fabsf(by + j + s->y), d = ox * 0.75f + oy * 0.55f;
            if (d + 0.5f * maxf(ox, oy) >= f2) continue;
            d += 0.5f * sqrtf(ox * ox + oy * oy);
            if (d < f1) { f2 = f1; f1 = d; top = s; } else if (d < f2) f2 = d;
        }
    }
    return top->tone - top->crack * smoothstep(0.09f, 0.0f, f2 - f1);
}

static float* s_tx;
static int s_tx_kind, s_tx_row, s_tx_phase, s_tx_k;

// one row of a ground texture, around 0
static void tex_row(int y) {
    static float a[TEX_S], b[TEX_S], c[TEX_S];
    float* f = &s_tx[y * TEX_S];
    float v = (y + 0.5f) / TEX_S;
#define GRAIN(x) (hash01((x) + s_tx_kind * 311, y) - 0.5f)
    switch (s_tx_kind) {
        case TX_DETAIL:
            fbm_row(a, y, 8, 5, 0.62f, 1);
            for (int x = 0; x < TEX_S; x++) f[x] = a[x] * 25 + (GRAIN(x) > 0.44f ? -8 : 0);
            break;
        case TX_GRASS:
            fbm_row(a, y, 8, 4, 0.7f, 7);
            for (int x = 0; x < TEX_S; x++) f[x] = a[x] * 30 + GRAIN(x) * 16;
            break;
        case TX_SAND:
            // wind ripples a hand apart: they bend, fork and die out, with grain over everything
            fbm_row(a, y, 4, 3, 0.55f, 11);
            fbm_row(b, y, 4, 2, 0.5f, 19);
            fbm_row(c, y, 16, 3, 0.6f, 23);
            for (int x = 0; x < TEX_S; x++) {
                float r = sinf(TAU_F * (v * 34 + (x + 0.5f) / TEX_S * 3 + a[x] * 1.9f)), amp = smoothstep(-0.45f, 0.35f, b[x]);
                f[x] = (r - 0.35f * r * r) * (3 + 8 * amp) + c[x] * 11 + GRAIN(x) * 15;
            }
            break;
        case TX_TROD:
            fbm_row(a, y, 8, 5, 0.66f, 29);
            for (int x = 0; x < TEX_S; x++) f[x] = a[x] * 21 + GRAIN(x) * 14;
            break;
        case TX_ROCK:
        case TX_BOULDER: {
            bool cliff = s_tx_kind == TX_ROCK;
            fbm_row(a, y, 8, 3, 0.5f, 31);
            fbm_row(b, y, 8, 3, 0.55f, 37);
            fbm_row(c, y, 16, 4, cliff ? 0.7f : 0.75f, cliff ? 41 : 43);
            for (int x = 0; x < TEX_S; x++) {
                float wu = (x + 0.5f) / TEX_S + 0.035f * a[x], wv = v + 0.03f * b[x];
                f[x] = cliff ? facets(wu, wv, 0) * 17 + facets(wu, wv, 1) * 12 + facets(wu, wv, 2) * 7 + c[x] * 15 + GRAIN(x) * 8
                             : facets(wu, wv, 3) * 9 + facets(wu, wv, 4) * 8 + c[x] * 24 + GRAIN(x) * 20;
            }
            break;
        }
    }
#undef GRAIN
}

// what goes on top of a finished field, a few milliseconds a call; true once there is nothing left
static bool tex_marks(void) {
    const int S = TEX_S, M = S - 1;
    float* f = s_tx;
    if (s_tx_kind == TX_GRASS) {
        // blades: short strokes pointing up the tile, bright tips over dark roots
        for (int k = 0; k < 5200; k++) {
            u32 h = wt_hash(k, 6007), h2 = wt_hash(k, 6011);
            float x = h & 255, y = (h >> 8) & 255, lean = ((h >> 16 & 255) / 255.0f - 0.5f) * 1.1f, b = (h >> 24) / 255.0f * 34 - 12;
            int len = 4 + (int)(h2 & 7);
            for (int q = 0; q < len; q++) {
                float* p = &f[(((int)y + q) & M) * S + (((int)(x + lean * q)) & M)];
                *p = *p * 0.45f + b * (0.35f + (float)q / len);
            }
        }
    } else if (s_tx_kind == TX_TROD) {
        // the soft hollows feet leave: ragged, overlapping, most of them nearly filled in again
        for (int n = 0; s_tx_k < 130; n++) {
            if (n == 20) return false;
            u32 h = wt_hash(s_tx_k++, 6101);
            float cx = h & 255, cy = (h >> 8) & 255, r = 5 + (h >> 16 & 15) * 0.7f, e = 0.5f + (h >> 20 & 15) / 15.0f, q = (h >> 24 & 255) / 255.0f, dp = 2.5f + 9 * q * q * q;
            for (int j = -24; j <= 24; j++)
                for (int i = -24; i <= 24; i++) {
                    float *p = &f[(((int)cy + j) & M) * S + (((int)cx + i) & M)], sk = i * 0.4f + j;
                    float d2 = (i * i) * e + sk * sk / e;
                    if (d2 > 4 * r * r) continue;
                    float d = sqrtf(d2) / r + 0.012f * *p;
                    if (d < 1.7f) *p += d < 1 ? -dp * (1 - d * d) : dp * 0.5f * maxf(1 - fabsf(d - 1.3f) / 0.4f, 0);
                }
        }
        s_tx_k = 0;
    }
    return true;
}

static void tex_end(Texture* t) {
    const int S = TEX_S;
    const float* f = s_tx;
    u8* img = pi_alloc(S * S, 8, "terrain");
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            float v = f[y * S + x];
            img[y * S + x] = (u8)clampf(128 + v, 0, 255);
        }
    // a mean of exactly mid grey: the texture only modulates. boulders are drawn without the x2
    float mean = 0;
    for (int i = 0; i < S * S; i++) mean += img[i];
    mean = mean / (S * S) - (s_tx_kind == TX_BOULDER ? 208 : 127.5f);
    for (int i = 0; i < S * S; i++) img[i] = (u8)clampf(img[i] - mean + 0.5f, 0, 255);
    wr_tex_mip_i8(t, S, S, img, 9);
    // seen at a grazing angle the ground keeps its detail instead of going to mush
    GX_InitTexObjLOD(&t->obj, GX_LIN_MIP_LIN, GX_LINEAR, 0, 8, 0, GX_FALSE, GX_TRUE, GX_ANISO_2);
    free(img);
}

// one texture per finished pass; true after the last
static bool build_textures_step(void) {
    static Texture* const OUT[TX_COUNT] = {&s_detail, &s_tex_grass, &s_tex_sand, &s_tex_trod, &s_tex_rock, &s_tex_boulder};
    if (!s_tx) {
        s_tx = pi_alloc(TEX_S * TEX_S * sizeof(float), 8, "terrain");
        s_lat = pi_alloc(128 * 128, 8, "terrain");
        for (int i = 0; i < 128 * 128; i++) s_lat[i] = (u8)(wt_hash(i, 2027) >> 8);
        lay_stones();
    }
    if (s_tx_phase == 0) { if (wr_rows(&s_tx_row, TEX_S, tex_row)) s_tx_phase = 1; return false; }
    if (s_tx_phase == 1) { if (tex_marks()) s_tx_phase = 2; return false; }
    tex_end(OUT[s_tx_kind]);
    s_tx_phase = 0;
    if (++s_tx_kind < TX_COUNT) return false;
    free(s_tx);
    free(s_lat);
    free(s_stone);
    s_tx = NULL;
    s_lat = NULL;
    return true;
}

// ---------------------------------------------------------------- build / bake / draw

static int s_bstage, s_bidx;

bool wt_build_step(void) {
    u64 t0 = gettime();
    switch (s_bstage) {
        case 0:
            while (s_bidx < GV) {
                int j = s_bidx++;
                for (int i = 0; i < GV; i++) s_h[j * GV + i] = wt_shape(WT_X0 + i * WT_CELL, WT_X0 + j * WT_CELL);
                if (wr_ms_since(t0) > 2.5f) return false;
            }
            if (!ease_crags_step(t0)) return false;
            vtxfmt();
            skirt_ring();
            s_bstage++;
            s_bidx = 0;
            return false;
        case 1:
            build_chunk(s_bidx % CHUNKS, s_bidx / CHUNKS);
            if (++s_bidx == CHUNKS * CHUNKS) s_bstage++;
            return false;
        case 2:
            if (build_lods_step(t0)) s_bstage++;
            return false;
        case 3:
            build_paving(&s_pave_plaza, g_spot[SPOT_PLAZA], PLAZA_PAVE_R, 0.7f, 77, false);
            build_paving(&s_pave_lh, g_spot[SPOT_LIGHTHOUSE], LH_TERRACE_R + 0.6f, 0.5f, 91, false);
            build_paving(&s_pave_plaza_far, g_spot[SPOT_PLAZA], PLAZA_PAVE_R, 0.7f, 77, true);
            build_paving(&s_pave_lh_far, g_spot[SPOT_LIGHTHOUSE], LH_TERRACE_R + 0.6f, 0.5f, 91, true);
            s_bstage++;
            return false;
        case 4:
            if (build_textures_step()) s_bstage++;
            return false;
        default: break;
    }
    u32 tris = 0, lod = 0, lod2 = 0, lod3 = 0;
    for (int i = 0; i < CHUNKS * CHUNKS; i++) { tris += s_tc[i].nt[0]; lod += s_tc[i].nt[1]; lod2 += s_tc[i].nt[2]; lod3 += s_tc[i].nt[3]; }
    test_log("world: terrain %u tris (lods %u, %u, %u) in %d chunks, plaza paving %u tris (far %u)", (unsigned)tris, (unsigned)lod,
             (unsigned)lod2, (unsigned)lod3, CHUNKS * CHUNKS, (unsigned)s_pave_plaza.m->ntris, (unsigned)s_pave_plaza_far.m->ntris);
    return true;
}

const Texture* wt_boulder_tex(void) { return &s_tex_boulder; }

int wt_grid_ref(float x, float z) {
    int gi = clampi((int)((x - WT_X0) / WT_CELL + 0.5f), 0, WT_N), gj = clampi((int)((z - WT_X0) / WT_CELL + 0.5f), 0, WT_N);
    return gj * GV + gi;
}


static void water_ramp(void) {
    static u8 px[WR_N * 4 * 4];
    GXColor sh = g_wp.sea_shallow, dp = g_wp.sea_deep;
    float am = maxf(maxf(sh.g, sh.b), 1);
    float hue[3] = {sh.r / am, sh.g / am, sh.b / am};
    // the lit deep-sand colour the absorption is measured against
    float ref[3] = {SAND_DEEP.r * g_wp.terr_lit.r / 255.0f, SAND_DEEP.g * g_wp.terr_lit.g / 255.0f, SAND_DEEP.b * g_wp.terr_lit.b / 255.0f};
    float deep[3] = {dp.r, dp.g, dp.b}, up = smoothstep(-0.3f, 0.6f, -g_wp.sun_dir.y), flat[3];
    GXColor lit = color_lerp(g_wp.terr_shadow, g_wp.terr_lit, up);
    flat[0] = SAND_DEEP.r * lit.r / 255.0f; flat[1] = SAND_DEEP.g * lit.g / 255.0f; flat[2] = SAND_DEEP.b * lit.b / 255.0f;
    for (int i = 0; i < WR_N; i++) {
        float y = WR_Y0 + (i + 0.5f) * (WR_Y1 - WR_Y0) / WR_N, m[3] = {1, 1, 1};
        float wet = lerpf(0.72f, 1.0f, smoothstep(0.06f, 0.7f, y));
        if (y < 0.12f) {
            float d = 0.12f - y, t1 = smoothstep(0.0f, 1.6f, d), t2 = smoothstep(0.6f, 7.5f, d) * 0.92f;
            // and a soft darker band where the shelf drops away, per pixel through the water
            float band = 1 - 0.16f * smoothstep(1.8f, 3.5f, d) * smoothstep(8.0f, 4.5f, d);
            for (int k = 0; k < 3; k++) m[k] = lerpf(lerpf(1, hue[k], t1), deep[k] / maxf(ref[k], 8), t2) * band;
        }
        for (int r = 0; r < 4; r++) {
            u8* q = px + (r * WR_N + i) * 4;
            for (int k = 0; k < 3; k++) q[k] = (u8)clampf(m[k] * wet * 127.5f, 0, 255);
            q[3] = 255;
        }
        s_floor[i] = rgb((u8)minf(flat[0] * m[0] * wet, 255), (u8)minf(flat[1] * m[1] * wet, 255), (u8)minf(flat[2] * m[2] * wet, 255));
    }
    if (!s_tex_water.data) tex_create(&s_tex_water, WR_N, 4, px, GX_TF_RGBA8, false, true);
    else tex_update(&s_tex_water, px);
}

GXColor wt_floor_color(float y) { return s_floor[clampi((int)((y - WR_Y0) * WR_N / (WR_Y1 - WR_Y0)), 0, WR_N - 1)]; }

static int s_wtb;

bool wt_bake_step(void) {
    u64 t0 = gettime();
    if (s_wtb == 0) { water_ramp(); s_wtb = 1; }
    while (s_wtb <= CHUNKS * CHUNKS) {
        relight_chunk(&s_tc[s_wtb - 1]);
        s_wtb++;
        if (wr_ms_since(t0) > g_slice_ms) return false;
    }
    if (s_wtb == CHUNKS * CHUNKS + 1) { relight_mesh(&s_pave_plaza); relight_mesh(&s_pave_lh); s_wtb++; return false; }
    relight_mesh(&s_pave_plaza_far);
    relight_mesh(&s_pave_lh_far);
    s_wtb = 0;
    return true;
}

void wt_bake_reset(void) { s_wtb = 0; }

// two stages that multiply the island shadow map in: reg1 = lerp(tint, 1, map), prev *= reg1
static void shadow_stages(u8 st, u8 tc, u8 map) {
    GX_SetTevKColor(GX_KCOLOR3, wsm_tint());
    GX_SetTevKColorSel(st, GX_TEV_KCSEL_K3);
    GX_SetTevOrder(st, tc, map, GX_COLORNULL);
    GX_SetTevSwapMode(st, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(st, GX_CC_KONST, GX_CC_ONE, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevAlphaIn(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevColorOp(st, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVREG1);
    GX_SetTevAlphaOp(st, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevOrder(st + 1, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLORNULL);
    GX_SetTevSwapMode(st + 1, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(st + 1, GX_CC_ZERO, GX_CC_CPREV, GX_CC_C1, GX_CC_ZERO);
    GX_SetTevAlphaIn(st + 1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevColorOp(st + 1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(st + 1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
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
    GX_SetNumTexGens(3);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX0);
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX1);
    wsm_bind(GX_TEXMAP2, GX_TEXCOORD2, GX_TEXMTX2);
    tex_bind(&s_detail, GX_TEXMAP0);
    tex_bind(&s_detail, GX_TEXMAP1);
    GX_SetNumTevStages(4);
    shadow_stages(GX_TEVSTAGE2, GX_TEXCOORD2, GX_TEXMAP2);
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

// one colour stage: a + (b - a) * c + d, scaled, into a register
static void tev(u8 st, u8 tc, u8 map, u8 chan, u8 swap, u8 a, u8 b, u8 c, u8 d, u8 scale, u8 reg) {
    GX_SetTevOrder(st, tc, map, chan);
    GX_SetTevSwapMode(st, swap, GX_TEV_SWAP0);
    GX_SetTevColorIn(st, a, b, c, d);
    GX_SetTevColorOp(st, GX_TEV_ADD, GX_TB_ZERO, scale, GX_TRUE, reg);
    GX_SetTevKAlphaSel(st, GX_TEV_KASEL_1);
    GX_SetTevAlphaIn(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
    GX_SetTevAlphaOp(st, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

// the ground's textures, coordinates and vertex layout; ground_tev decides how they mix
static void ground_begin(void) {
    // grass and sand from above, rock and steep grass from both sides so neither smears down a face
    Mtx tg = {{1.0f / 5.0f, 0, 0, 0}, {0, 0, 1.0f / 5.0f, 0}, {0, 0, 0, 1}};
    Mtx ts = {{0.8f / 4.7f, 0, 0.6f / 4.7f, 0.2f}, {-0.6f / 4.7f, 0, 0.8f / 4.7f, 0.7f}, {0, 0, 0, 1}};
    Mtx tt = {{0.42f / 3.6f, 0, -0.91f / 3.6f, 0.5f}, {0.91f / 3.6f, 0, 0.42f / 3.6f, 0.1f}, {0, 0, 0, 1}};
    Mtx tx = {{0, 0, 1.0f / 6.2f, 0}, {0, 1.0f / 6.2f, 0.01f, 0}, {0, 0, 0, 1}};
    Mtx tz = {{1.0f / 6.2f, 0, 0, 0.37f}, {0.01f, 1.0f / 6.2f, 0, 0}, {0, 0, 0, 1}};
    Mtx tw = {{0, 1.0f / (WR_Y1 - WR_Y0), 0, -WR_Y0 / (WR_Y1 - WR_Y0)}, {0, 0, 0, 0.5f}, {0, 0, 0, 1}};
    GX_LoadTexMtxImm(tg, GX_TEXMTX0, GX_MTX2x4);
    GX_LoadTexMtxImm(ts, GX_TEXMTX1, GX_MTX2x4);
    GX_LoadTexMtxImm(tx, GX_TEXMTX2, GX_MTX2x4);
    GX_LoadTexMtxImm(tw, GX_TEXMTX3, GX_MTX2x4);
    GX_LoadTexMtxImm(tz, GX_TEXMTX5, GX_MTX2x4);
    GX_LoadTexMtxImm(tt, GX_TEXMTX6, GX_MTX2x4);
    GX_SetNumChans(2);
    for (int c = 0; c < 4; c++) {
        static const u8 CH[4] = {GX_COLOR0, GX_ALPHA0, GX_COLOR1, GX_ALPHA1};
        GX_SetChanCtrl(CH[c], GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    }
    wsm_bind(GX_TEXMAP4, GX_TEXCOORD4, GX_TEXMTX4);
    tex_bind(&s_tex_grass, GX_TEXMAP0);
    tex_bind(&s_tex_sand, GX_TEXMAP1);
    tex_bind(&s_tex_rock, GX_TEXMAP2);
    tex_bind(&s_tex_water, GX_TEXMAP3);
    tex_bind(&s_tex_trod, GX_TEXMAP5);
    vtxfmt();
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_CLR0, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_CLR1, GX_INDEX16);
}

#define SW_R GX_TEV_SWAP1
#define SW_G GX_TEV_SWAP2
#define SW_B GX_TEV_SWAP3
enum { TC_TOP, TC_SAND, TC_X, TC_WATER, TC_SHADE, TC_Z, TC_TROD, TC_N };   // in the order of ground_begin's matrices
static u8 s_tcg[TC_N], s_ntcg;
// a texture coordinate is only made for who reads it
static u8 coord(int k) {
    if (s_tcg[k] == 0xff) {
        s_tcg[k] = GX_TEXCOORD0 + s_ntcg++;
        GX_SetTexCoordGen(s_tcg[k], GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX0 + 3 * k);
    }
    return s_tcg[k];
}

static void ground_tev(u8 need) {
    const u8 NT = GX_TEXCOORDNULL, NM = GX_TEXMAP_NULL, NC = GX_COLORNULL, S0 = GX_TEV_SWAP0, Z = GX_CC_ZERO, X1 = GX_CS_SCALE_1, X2 = GX_CS_SCALE_2, P = GX_TEVPREV;
    bool grass = need & N_GRASS, sand = need & N_SAND, rock = need & N_ROCK, mixed = (grass + sand + rock) > 1, lit = false;
    u8 st = GX_TEVSTAGE0;
    memset(s_tcg, 0xff, sizeof s_tcg);
    s_ntcg = 0;
    // rock, from the side the face looks to
    if (rock) {
        tev(st++, coord(TC_X), GX_TEXMAP2, NC, S0, Z, Z, Z, GX_CC_TEXC, X1, GX_TEVREG0);
        tev(st++, coord(TC_Z), GX_TEXMAP2, GX_COLOR1A1, SW_G, GX_CC_TEXC, GX_CC_C0, GX_CC_RASC, Z, X1, mixed ? GX_TEVREG0 : P);
    }
    if (grass && (need & N_STEEP)) {
        tev(st++, coord(TC_X), GX_TEXMAP0, NC, S0, Z, Z, Z, GX_CC_TEXC, X1, GX_TEVREG1);
        tev(st++, coord(TC_Z), GX_TEXMAP0, GX_COLOR1A1, SW_G, GX_CC_TEXC, GX_CC_C1, GX_CC_RASC, Z, X1, GX_TEVREG1);
        tev(st++, coord(TC_TOP), GX_TEXMAP0, GX_COLOR1A1, SW_R, GX_CC_TEXC, GX_CC_C1, GX_CC_RASC, Z, X1, P);
    } else if (grass && mixed) tev(st++, coord(TC_TOP), GX_TEXMAP0, NC, S0, Z, Z, Z, GX_CC_TEXC, X1, P);
    if (sand && (need & N_TROD)) {
        tev(st++, coord(TC_SAND), GX_TEXMAP1, NC, S0, Z, Z, Z, GX_CC_TEXC, X1, GX_TEVREG1);
        tev(st++, coord(TC_TROD), GX_TEXMAP5, GX_COLOR1A1, SW_B, GX_CC_C1, GX_CC_TEXC, GX_CC_RASC, Z, X1, grass ? GX_TEVREG1 : P);
        if (grass) tev(st++, NT, NM, GX_COLOR1A1, S0, GX_CC_CPREV, GX_CC_C1, GX_CC_RASA, Z, X1, P);
    } else if (sand && grass) tev(st++, coord(TC_SAND), GX_TEXMAP1, GX_COLOR1A1, S0, GX_CC_CPREV, GX_CC_TEXC, GX_CC_RASA, Z, X1, P);
    else if (sand && rock) tev(st++, coord(TC_SAND), GX_TEXMAP1, NC, S0, Z, Z, Z, GX_CC_TEXC, X1, P);
    // one plain texture meets the baked light in its own stage
    if (!mixed && !rock && !(need & (N_STEEP | N_TROD))) {
        tev(st++, coord(sand ? TC_SAND : TC_TOP), sand ? GX_TEXMAP1 : GX_TEXMAP0, GX_COLOR0A0, S0, Z, GX_CC_TEXC, GX_CC_RASC, Z, X2, P);
        lit = true;
    }
    if (rock && mixed) tev(st++, NT, NM, GX_COLOR0A0, S0, GX_CC_CPREV, GX_CC_C0, GX_CC_RASA, Z, X1, P);
    // times the baked light and the water ramp, both x2 (textures and ramp are stored halved)
    if (!lit) tev(st++, NT, NM, GX_COLOR0A0, S0, Z, GX_CC_CPREV, GX_CC_RASC, Z, X2, P);
    if (need & N_WATER) tev(st++, coord(TC_WATER), GX_TEXMAP3, NC, S0, Z, GX_CC_CPREV, GX_CC_TEXC, Z, X2, P);
    shadow_stages(st, coord(TC_SHADE), GX_TEXMAP4);
    GX_SetNumTexGens(s_ntcg);
    GX_SetNumTevStages(st - GX_TEVSTAGE0 + 2);
}

static void draw_bed(void) {
    gfx_quads_begin(&g_tex_white, 1);
    gfx_quad_ground(v3(0, BED_Y, 0), BED_EXT, BED_EXT, wt_floor_color(BED_Y));
    gfx_quads_end();
}

void wt_draw(void) {
    gfx_blend(BLEND_OFF);
    gfx_depth(true, true);
    gfx_cull(GX_CULL_BACK);
    // paving first: the ground under it is then dropped before its blend stages
    detail_begin();
    float pk = wr_detail() >= 2 ? 0 : 45 * wr_lod();
    if (wr_visible(g_spot[SPOT_PLAZA], PLAZA_PAVE_R))
        draw_detail(wr_dist(g_spot[SPOT_PLAZA]) - PLAZA_PAVE_R > pk ? s_pave_plaza_far.m : s_pave_plaza.m);
    if (wr_visible(g_spot[SPOT_LIGHTHOUSE], LH_TERRACE_R + 1))
        draw_detail(wr_dist(g_spot[SPOT_LIGHTHOUSE]) - LH_TERRACE_R > pk ? s_pave_lh_far.m : s_pave_lh.m);
    Mtx id;
    mtx_identity(id);
    wr_load_model(id);
    ground_begin();
    // single channels of the second colour steer the mix
    GX_SetTevSwapModeTable(SW_R, GX_CH_RED, GX_CH_RED, GX_CH_RED, GX_CH_ALPHA);
    GX_SetTevSwapModeTable(SW_G, GX_CH_GREEN, GX_CH_GREEN, GX_CH_GREEN, GX_CH_ALPHA);
    GX_SetTevSwapModeTable(SW_B, GX_CH_BLUE, GX_CH_BLUE, GX_CH_BLUE, GX_CH_ALPHA);
    // whoever is in front goes first
    struct { TChunk* c; float d; const Part *p, *end; } see[CHUNKS * CHUNKS];
    int ns = 0;
    for (int i = 0; i < CHUNKS * CHUNKS; i++) {
        TChunk* c = &s_tc[i];
        if (!c->nt[0] || !wr_box_visible(&c->box)) continue;
        static const float FROM[3][4] = {{0, 22, 56, 130}, {0, 13, 33, 75}, {0, 5, 18, 42}};
        float d = wr_box_dist(&c->box);
        int dt = wr_detail(), l = 3, k = ns++;
        while (l > 0 && d < FROM[dt][l]) l--;
        for (; k > 0 && see[k - 1].d > d; k--) see[k] = see[k - 1];
        see[k].c = c; see[k].d = d; see[k].p = c->part[l]; see[k].end = see[k].p + c->np[l];
    }
    for (int far = 0; far < 2; far++)
        for (int need = 0; need < N_ALL; need++) {
            bool set = false;
            for (int i = 0; i < ns; i++) {
                if ((see[i].d > 34 * wr_lod()) != far || see[i].p == see[i].end || see[i].p->need != need) continue;
                // from afar one sand and one grass are all that is left to see
                if (!set) ground_tev(far ? need & ~(N_STEEP | N_TROD) : need);
                set = true;
                const TChunk* c = see[i].c;
                const Part* p = see[i].p++;
                GX_SetArray(GX_VA_POS, c->pos, 12);
                GX_SetArray(GX_VA_CLR0, c->clr, 4);
                GX_SetArray(GX_VA_CLR1, c->mat, 4);
                GX_CallDispList(p->dl, p->size);
                wr_count_tris(p->nt);
                Mesh fake = {0};
                fake.ntris = p->nt;
                wr_stat(WS_TERRAIN, &fake);
            }
        }
    // text reads fill coverage through table 1
    GX_SetTevSwapModeTable(GX_TEV_SWAP1, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_RED);
    draw_bed();
}

// the ground at a point, by the same rules as the vertex colours
static Mat ground_at(float x, float z) {
    float e = 0.9f;
    return vert_material(x, wt_height(x, z), z, v3_norm(v3(wt_height(x - e, z) - wt_height(x + e, z), 2 * e, wt_height(x, z - e) - wt_height(x, z + e))));
}

void wt_material(float x, float z, float* sand, float* rock) {
    Mat m = ground_at(x, z);
    *sand = m.sand;
    *rock = m.rock;
}

GXColor wt_ground_color(float x, float z) { return ground_at(x, z).col; }
