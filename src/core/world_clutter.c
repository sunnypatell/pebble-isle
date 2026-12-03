// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// ground detail: instances are scattered once by density fields read off the terrain, then baked
// into one compact vertex pool per 10 m cell with tiered display lists (opaque, cutout, contact
// decals, far). colors are relit on the cpu the first time a cell is drawn after a time change.
#include "world_clutter.h"
#include "world_internal.h"
#include "app.h"
#include "audio.h"
#include "mem.h"
#include "test.h"

#include <ogc/lwp_watchdog.h>
#include <stdio.h>

// ---------------------------------------------------------------- layout

#define CC 10.0f                       // cell size
#define CN 17                          // cells per side
#define CX0 (-84.0f)
#define GV (WT_N + 1)                  // terrain grid vertices per side
#define VFMT GX_VTXFMT5
#define POS_FRAC 9                     // s16 positions relative to the cell origin, 2 mm steps

static float h01(u32 h) { return (h & 0xffff) / 65535.0f; }
static float hs(u32 h) { return h01(h) * 2 - 1; }

// broadway has no hardware sqrt and libm's is slow: frsqrte plus two newton steps
static inline float frsqrt(float x) {
    float y;
    __asm__("frsqrte %0,%1" : "=f"(y) : "f"(x));
    y = y * (1.5f - 0.5f * x * y * y);
    return y * (1.5f - 0.5f * x * y * y);
}
static inline float fsqrt(float x) { return x > 1e-12f ? x * frsqrt(x) : 0; }
static inline V3 nrm(V3 a) {
    float l2 = a.x * a.x + a.y * a.y + a.z * a.z;
    return l2 > 1e-12f ? v3_scale(a, frsqrt(l2)) : v3(0, 0, 0);
}
static int maxi_(int a, int b) { return a > b ? a : b; }
static int mini_(int a, int b) { return a < b ? a : b; }
static inline bool within(float x, float z, V3 c, float r) { float dx = x - c.x, dz = z - c.z; return dx * dx + dz * dz < r * r; }

// cheap value noise for density pockets (wt_noise is reserved for matching the terrain exactly)
static float qhash(int x, int z) { return (wt_hash(x, z) & 0xffff) * (2.0f / 65535.0f) - 1; }
static float vnoise(float x, float z) {
    int ix = (int)(x + 4096.0f) - 4096, iz = (int)(z + 4096.0f) - 4096;
    float fx = x - ix, fz = z - iz;
    fx = fx * fx * (3 - 2 * fx);
    fz = fz * fz * (3 - 2 * fz);
    float a = qhash(ix, iz), b = qhash(ix + 1, iz), c = qhash(ix, iz + 1), d = qhash(ix + 1, iz + 1);
    return a + (b - a) * fx + (c - a) * fz + (a - b - c + d) * fx * fz;
}

static Rng s_rng = {0x5eed1e5u};

// init runs as resumable steps; each step checks the clock and picks up where it left off
static u64 s_deadline;
static int s_pi;
static bool slice_over(void) { return gettime() > s_deadline; }
static int s_step;
static int cell_of(float x, float z);
#define MAX_STEPS 40
static u16 s_acnt[MAX_STEPS][17 * 17], s_abest[MAX_STEPS];
static float s_apos[MAX_STEPS][2];
static float rf(void) { return rng_f(&s_rng); }
static float rr(float a, float b) { return rng_range(&s_rng, a, b); }
// sizes with pdf ~ s^-alpha between lo and hi: many small, few large
static float powlaw(float lo, float hi, float alpha) {
    float e = 1 - alpha, a = powf(lo, e), b = powf(hi, e);
    return powf(a + (b - a) * rf(), 1.0f / e);
}

// ---------------------------------------------------------------- terrain fields

// per terrain grid vertex, mirroring how the terrain colors itself (world_terrain.c vert_material)
typedef struct { u8 sand, rock, dirt, road, shade, rnear, pathd, ny; s8 nx, nz; u8 pathlb, pad; } FV;
static FV* s_fv;

static float s_rseg[WT_RIVER_N], s_rtotal;

static float river_dist(float x, float z, float* t_out) {
    if (s_rtotal <= 0) {
        for (int i = 0; i + 1 < WT_RIVER_N; i++) {
            s_rseg[i] = sqrtf((g_river[i + 1].x - g_river[i].x) * (g_river[i + 1].x - g_river[i].x) + (g_river[i + 1].z - g_river[i].z) * (g_river[i + 1].z - g_river[i].z));
            s_rtotal += s_rseg[i];
        }
    }
    float best = 1e18f, best_t = 0, acc = 0;
    for (int i = 0; i + 1 < WT_RIVER_N; i++) {
        WtP2 a = g_river[i], b = g_river[i + 1];
        float abx = b.x - a.x, abz = b.z - a.z, len = s_rseg[i];
        float t = saturate(((x - a.x) * abx + (z - a.z) * abz) / (len * len));
        float dx = x - (a.x + abx * t), dz = z - (a.z + abz * t), d = dx * dx + dz * dz;
        if (d < best) { best = d; best_t = (acc + t * len) / s_rtotal; }
        acc += len;
    }
    if (t_out) *t_out = best_t;
    return sqrtf(best);
}

static V3 grid_normal(int i, int j) {
    return nrm(v3(wt_grid(i - 1, j) - wt_grid(i + 1, j), 2 * WT_CELL, wt_grid(i, j - 1) - wt_grid(i, j + 1)));
}

// path distances: exact queries on a 7 m grid bound (distance fields are 1-lipschitz) which terrain
// vertices are close enough to a trail or road to need their own exact query
#define CS 4
#define CNC (WT_N / CS + 1)
#define PATH_REACH 5.0f
static float s_ct[CNC * CNC], s_cd[CNC * CNC];
static float *s_td, *s_rd, *s_rockf;

static bool step_paths_coarse(void) {
    for (; s_pi < CNC * CNC; s_pi++) {
        if ((s_pi & 7) == 0 && slice_over()) return false;
        float x = WT_X0 + (s_pi % CNC) * CS * WT_CELL, z = WT_X0 + (s_pi / CNC) * CS * WT_CELL;
        s_ct[s_pi] = wt_trail_dist(x, z);
        s_cd[s_pi] = wt_road_dist(x, z);
    }
    s_pi = 0;
    return true;
}

static bool step_paths_fine(void) {
    if (!s_td) {
        s_td = pi_alloc(sizeof(float) * GV * GV * 3, 8, "clutter path fields");
        s_rd = s_td + GV * GV;
        s_rockf = s_rd + GV * GV;
    }
    for (; s_pi < GV * GV; s_pi++) {
        if ((s_pi & 15) == 0 && slice_over()) return false;
        int i = s_pi % GV, j = s_pi / GV;
        int ci = mini_(i / CS, CNC - 2), cj = mini_(j / CS, CNC - 2);
        float fx = (i - ci * CS) / (float)CS, fz = (j - cj * CS) / (float)CS;
        float tl = -1e9f, dl = -1e9f;
        for (int q = 0; q < 4; q++) {
            int a = ci + (q & 1), b = cj + (q >> 1);
            float dx = (i - a * CS) * WT_CELL, dz = (j - b * CS) * WT_CELL, d = fsqrt(dx * dx + dz * dz);
            tl = maxf(tl, s_ct[b * CNC + a] - d);
            dl = maxf(dl, s_cd[b * CNC + a] - d);
        }
        float x = WT_X0 + i * WT_CELL, z = WT_X0 + j * WT_CELL;
#define BLI(arr) lerpf(lerpf(arr[cj * CNC + ci], arr[cj * CNC + ci + 1], fx), lerpf(arr[(cj + 1) * CNC + ci], arr[(cj + 1) * CNC + ci + 1], fx), fz)
        s_td[s_pi] = tl < PATH_REACH ? wt_trail_dist(x, z) : BLI(s_ct);
        s_rd[s_pi] = dl < PATH_REACH ? wt_road_dist(x, z) : BLI(s_cd);
#undef BLI
    }
    s_pi = 0;
    return true;
}

// GUESS until world_surface lands: mirrors world_terrain.c vert_material (sand, rock, trail dirt, road)
static void surface_guess(float x, float y, float z, V3 n, float td, float pd, float* sand, float* rock, float* dirt, float* road) {
    // td: trail distance, pd: road distance
    float slope = 1 - n.y, nz = wt_noise(x * 0.07f, z * 0.07f);
    float sand_line = 1.05f + 0.45f * nz;
    float sd = 1 - smoothstep(sand_line - 0.15f, sand_line + 0.5f, y);
    if (x > -10 && x < 30 && z > -30 && z < 20) {
        float t, rd = river_dist(x, z, &t);
        if (rd < 30) sd = maxf(sd, (1 - smoothstep(wt_river_half(t), wt_river_half(t) + 1.2f, rd)) * 0.8f);
    }
    float rk = smoothstep(0.44f, 0.62f, slope + 0.08f * wt_noise(x * 0.2f, z * 0.2f));
    rk = maxf(rk, smoothstep(31, 39, y + nz * 4) * 0.9f);
    if (y < -1.0f) rk *= smoothstep(-3.0f, -1.0f, y);
    float dt = 0, rd_ = 0;
    if (slope < 0.35f && y > 0.3f) {
        dt = smoothstep(2.0f, 0.9f, td) * 0.9f;
        sd *= 1 - dt;
        rd_ = pd < 2.6f ? smoothstep(2.6f, 1.6f, pd) : 0;
    }
    *sand = sd * (1 - rk);
    *rock = rk;
    *dirt = dt;
    *road = rd_;
}

// shade: 1 - sun visibility on the ground from the island's shadow map at the time init runs (day)
static float shade_at(float x, float z) { return 1 - world_shade(x, z); }

static bool step_fields(void) {
    if (!s_fv) s_fv = pi_alloc(sizeof(FV) * GV * GV, 8, "clutter fields");
    for (; s_pi < GV * GV; s_pi++) {
        if ((s_pi & 31) == 0 && slice_over()) return false;
        int i = s_pi % GV, j = s_pi / GV;
        float x = WT_X0 + i * WT_CELL, z = WT_X0 + j * WT_CELL, y = wt_grid(i, j);
        V3 n = grid_normal(i, j);
        float sd, rk, dirt, road;
        surface_guess(x, y, z, n, s_td[s_pi], s_rd[s_pi], &sd, &rk, &dirt, &road);
        FV* f = &s_fv[s_pi];
        f->sand = (u8)(saturate(sd) * 255);
        f->rock = (u8)(saturate(rk) * 255);
        f->dirt = (u8)(saturate(dirt) * 255);
        f->road = (u8)(saturate(road) * 255);
        f->pathd = (u8)clampf(minf(s_td[s_pi], s_rd[s_pi]) * 10, 0, 255);
        f->nx = (s8)clampf(n.x * 127, -127, 127); f->nz = (s8)clampf(n.z * 127, -127, 127); f->ny = (u8)clampf(n.y * 255, 0, 255);
        f->shade = (u8)(saturate(shade_at(x, z)) * 255);
        s_rockf[s_pi] = rk;
    }
    s_pi = 0;
    return true;
}

// rock nearby, so scree and families gather at the foot of cliffs and at the rocky beach ends
static bool step_dilate(void) {
    static float wtab[7][7];
    if (s_pi == 0)
        for (int dj = -3; dj <= 3; dj++)
            for (int di = -3; di <= 3; di++) wtab[dj + 3][di + 3] = 1 - fsqrt((float)(di * di + dj * dj)) / 4.5f;
    for (; s_pi < GV; s_pi++) {
        if (slice_over()) return false;
        int j = s_pi;
        for (int i = 0; i < GV; i++) {
            float best = 0;
            for (int dj = -3; dj <= 3; dj++) {
                int b = clampi(j + dj, 0, WT_N);
                for (int di = -3; di <= 3; di++) {
                    float r = s_rockf[b * GV + clampi(i + di, 0, WT_N)];
                    if (r > best) best = maxf(best, r * wtab[dj + 3][di + 3]);
                }
            }
            s_fv[j * GV + i].rnear = (u8)(saturate(best) * 255);
        }
    }
    pi_free(s_td);
    s_td = s_rd = s_rockf = NULL;
    s_pi = 0;
    return true;
}

typedef struct { float x, z, h, sand, rock, dirt, road, shade, rnear, pathd, slope; V3 n; } Site;

static void site_at(float x, float z, Site* s) {
    float gx = clampf((x - WT_X0) / WT_CELL, 0, WT_N - 0.001f), gz = clampf((z - WT_X0) / WT_CELL, 0, WT_N - 0.001f);
    int i = (int)gx, j = (int)gz;
    float fx = gx - i, fz = gz - j;
    const FV *a = &s_fv[j * GV + i], *b = &s_fv[j * GV + i + 1], *c = &s_fv[(j + 1) * GV + i], *d = &s_fv[(j + 1) * GV + i + 1];
#define BL(f) (lerpf(lerpf(a->f, b->f, fx), lerpf(c->f, d->f, fx), fz) * (1.0f / 255))
    s->sand = BL(sand); s->rock = BL(rock); s->dirt = BL(dirt); s->road = BL(road);
    s->shade = BL(shade); s->rnear = BL(rnear); s->pathd = BL(pathd) * 25.5f;
#undef BL
    float nx = lerpf(lerpf(a->nx, b->nx, fx), lerpf(c->nx, d->nx, fx), fz) * (1.0f / 127);
    float nz = lerpf(lerpf(a->nz, b->nz, fx), lerpf(c->nz, d->nz, fx), fz) * (1.0f / 127);
    float ny = lerpf(lerpf(a->ny, b->ny, fx), lerpf(c->ny, d->ny, fx), fz) * (1.0f / 255);
    s->x = x; s->z = z;
    s->h = wt_height(x, z);
    s->n = nrm(v3(nx, ny, nz));
    s->slope = 1 - s->n.y;
}

static float field_pathd(float x, float z) {
    float gx = clampf((x - WT_X0) / WT_CELL, 0, WT_N - 0.001f), gz = clampf((z - WT_X0) / WT_CELL, 0, WT_N - 0.001f);
    int i = (int)gx, j = (int)gz;
    float fx = gx - i, fz = gz - j;
    float a = s_fv[j * GV + i].pathd, b = s_fv[j * GV + i + 1].pathd, c = s_fv[(j + 1) * GV + i].pathd, d = s_fv[(j + 1) * GV + i + 1].pathd;
    return lerpf(lerpf(a, b, fx), lerpf(c, d, fx), fz) * 0.1f;
}

// ---------------------------------------------------------------- keep-outs

// guessed from world_props.c (off_buildings) and world_build.c: hotel, court, marina, kiosk,
// boathouse, hilltop fence, lighthouse footing and the town ring around the plaza
static const float KEEP[][3] = {
    {-46, 30, 9.5f}, {-62, 8, 10.5f}, {-28, 40, 12.0f}, {-16, 22, 4.0f}, {-17.5f, 34, 4.5f},
};
static float s_bld[64][3];
static int s_nbld;

typedef struct { float x, z, r; } Circ;
#define MAX_PALMS 64
static Circ s_palm[MAX_PALMS];
static int s_npalm;
#define MAX_BOULD 256
static Circ s_bould[MAX_BOULD];
static int s_nbould;
#define MAX_OCC 512
#define BX0_OCC (-88.0f)
static Circ s_occ[MAX_OCC];
static int s_nocc;
static u32 s_prop_q;
#define OB 22
#define OB_SIZE 8.0f
static u16 s_ob_start[OB * OB + 1], s_ob_list[MAX_OCC * 4];

static void occ_buckets(void) {
    static u16 cnt[OB * OB];
    memset(cnt, 0, sizeof cnt);
    int total = 0;
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 1) {
            s_ob_start[0] = 0;
            for (int b = 0; b < OB * OB; b++) s_ob_start[b + 1] = s_ob_start[b] + cnt[b];
            memset(cnt, 0, sizeof cnt);
        }
        for (int i = 0; i < s_nocc; i++) {
            int x0 = clampi((int)((s_occ[i].x - s_occ[i].r - 3 - BX0_OCC) / OB_SIZE), 0, OB - 1), x1 = clampi((int)((s_occ[i].x + s_occ[i].r + 3 - BX0_OCC) / OB_SIZE), 0, OB - 1);
            int z0 = clampi((int)((s_occ[i].z - s_occ[i].r - 3 - BX0_OCC) / OB_SIZE), 0, OB - 1), z1 = clampi((int)((s_occ[i].z + s_occ[i].r + 3 - BX0_OCC) / OB_SIZE), 0, OB - 1);
            for (int bz = z0; bz <= z1; bz++)
                for (int bx = x0; bx <= x1; bx++) {
                    int b = bz * OB + bx;
                    if (pass == 1 && s_ob_start[b] + cnt[b] < MAX_OCC * 4) s_ob_list[s_ob_start[b] + cnt[b]] = (u16)i;
                    cnt[b]++;
                    total++;
                }
        }
    }
    (void)total;
}

// world_surface answers decks and paving from cheap tests first; its terrain fallback is slow, so
// it is only asked inside the boxes that hold the pier, marina, court, plaza and terrace
static bool hard_at(float x, float z) {
    bool zone = (x > 52 && x < 86 && z > 31 && z < 49) || (x > -37 && x < -19 && z > 29 && z < 50) || (fabsf(x + 62) < 6.5f && fabsf(z - 8) < 10.5f) ||
                within(x, z, g_spot[SPOT_PLAZA], PLAZA_PAVE_R + 1) || within(x, z, g_spot[SPOT_LIGHTHOUSE], LH_TERRACE_R + 1.5f);
    if (!zone) return false;
    int sf = world_surface(x, z);
    return sf == SURF_WOOD || sf == SURF_STONE;
}

static bool on_deck(float x, float z, float r) {
    float m = r + 0.3f;
    return hard_at(x, z) || hard_at(x + m, z) || hard_at(x - m, z) || hard_at(x, z + m) || hard_at(x, z - m);
}

// true when an item of radius r at x,z would intrude on a clearing, path, deck, paving or building
static bool blocked(float x, float z, float r, bool allow_trail) {
    for (int s = 0; s < SPOT_COUNT; s++) {
        if (s == SPOT_PIER_END) continue;
        float sr = g_spot_r[s];
        if (s == SPOT_PLAZA) sr = maxf(sr, PLAZA_PAVE_R + 0.5f);
        if (s == SPOT_LIGHTHOUSE) sr = maxf(sr, 9.5f);
        if (s == SPOT_HILLTOP) sr = maxf(sr, 8.9f);
        if (within(x, z, g_spot[s], sr + r + 0.25f)) return true;
    }
    if (on_deck(x, z, r)) return true;
    for (int k = 0; k < ARRAY_LEN(KEEP); k++)
        if (within(x, z, v3(KEEP[k][0], 0, KEEP[k][1]), KEEP[k][2] + r)) return true;
    for (int k = 0; k < s_nbld; k++)
        if (within(x, z, v3(s_bld[k][0], 0, s_bld[k][1]), s_bld[k][2] + r)) return true;
    if (field_pathd(x, z) > 3.9f + r) return false;
    if (wt_road_dist(x, z) < 2.7f + r) return true;
    if (!allow_trail && wt_trail_dist(x, z) < 1.45f + r) return true;
    return false;
}

// exact check against every prop base; only where props crowd (beach kit, plaza ring, trails, palms)
// prop keep-outs: a 0.5 m bitmap of cells with a prop base within 0.65 m, found by refining 8 m
// blocks with wp_props_in_circle only where something is there and props crowd
#define KO_N 352
#define KO_X0 (-88.0f)
static u8 s_ko[KO_N * KO_N / 8];
static u32 s_ko_q;

static bool ko_risky(float x, float z) {
    float h = wt_height(x, z);
    return h < 2.6f || field_pathd(x, z) < 7 || within(x, z, g_spot[SPOT_PLAZA], 32) || within(x, z, g_spot[SPOT_LIGHTHOUSE], 17) ||
           within(x, z, g_spot[SPOT_HILLTOP], 16) || within(x, z, g_pier_start, 12);
}

static void ko_refine(float x0, float z0, float size) {
    s_ko_q++;
    if (wp_props_in_circle(x0 + size * 0.5f, z0 + size * 0.5f, size * 0.7072f + 0.3f) == 0) return;
    if (size <= 0.51f) {
        int i = (int)((x0 - KO_X0) / 0.5f + 0.5f), j = (int)((z0 - KO_X0) / 0.5f + 0.5f);
        if (i >= 0 && j >= 0 && i < KO_N && j < KO_N) s_ko[(j * KO_N + i) >> 3] |= (u8)(1 << (i & 7));
        return;
    }
    float h = size * 0.5f;
    for (int q = 0; q < 4; q++) ko_refine(x0 + (q & 1) * h, z0 + (q >> 1) * h, h);
}

static bool step_keepout(void) {
    const int NB = KO_N / 8;
    for (; s_pi < NB * NB; s_pi++) {
        if (slice_over()) return false;
        float x0 = KO_X0 + (s_pi % NB) * 4.0f, z0 = KO_X0 + (s_pi / NB) * 4.0f;
        bool risky = false;
        for (int q = 0; q < 4 && !risky; q++) risky = ko_risky(x0 + (q & 1) * 4.0f, z0 + (q >> 1) * 4.0f);
        if (risky) ko_refine(x0, z0, 4.0f);
    }
    s_pi = 0;
    return true;
}

static bool ko_hit(float x, float z, float r) {
    int i0 = (int)((x - r - KO_X0) * 2), i1 = (int)((x + r - KO_X0) * 2), j0 = (int)((z - r - KO_X0) * 2), j1 = (int)((z + r - KO_X0) * 2);
    for (int j = maxi_(j0, 0); j <= mini_(j1, KO_N - 1); j++)
        for (int i = maxi_(i0, 0); i <= mini_(i1, KO_N - 1); i++)
            if (s_ko[(j * KO_N + i) >> 3] & (1 << (i & 7))) return true;
    return false;
}

static bool near_props(float x, float z, float r, float h, float pathd) {
    int b = clampi((int)((z - BX0_OCC) / OB_SIZE), 0, OB - 1) * OB + clampi((int)((x - BX0_OCC) / OB_SIZE), 0, OB - 1);
    for (int q = s_ob_start[b]; q < s_ob_start[b + 1] && q < MAX_OCC * 4; q++) {
        const Circ* o = &s_occ[s_ob_list[q]];
        float dx = o->x - x, dz = o->z - z, rr_ = o->r + r;
        if (dx * dx + dz * dz < rr_ * rr_) return true;
    }
    if (ko_hit(x, z, maxf(r, 0))) return true;
    (void)h; (void)pathd;
    // loungers, towels, benches and cafe tables are long; their centre alone undersells them
    bool kit = (within(x, z, g_spot[SPOT_BEACH], 21) && !within(x, z, g_spot[SPOT_BEACH], 12.5f)) ||
               (within(x, z, g_spot[SPOT_PLAZA], 26) && !within(x, z, g_spot[SPOT_PLAZA], 15));
    if (!kit || r < 0.03f) return false;
    s_prop_q++;
    return wp_props_in_circle(x, z, r + 1.1f) > 0;
}

// the island's props and buildings as their shadow casters describe them (world_props.c wp_casters):
// palm crowns, low boulders and bushes as ellipsoids, trunks and poles as cylinders, loungers,
// benches, crates and buildings as boxes
static WCaster s_cs[1600];

static void occ_add(float x, float z, float r) { if (s_nocc < MAX_OCC) s_occ[s_nocc++] = (Circ){x, z, r}; }

static bool read_world(void) {
    int n = wp_casters(s_cs, ARRAY_LEN(s_cs));
    s_npalm = s_nbould = s_nocc = s_nbld = 0;
    for (int i = 0; i < n; i++) {
        const WCaster* c = &s_cs[i];
        float g = wt_height(c->c.x, c->c.z);
        if (c->kind == WC_ELLIPSOID) {
            float above = c->c.y - g;
            if (above > 4.3f) {
                if (s_npalm < MAX_PALMS) s_palm[s_npalm++] = (Circ){c->c.x, c->c.z, c->r};
            } else if (above < 0.4f * c->r) {
                // a boulder: radius 0.75 s, so its footprint is about s
                float sz = c->r / 0.75f;
                if (s_nbould < MAX_BOULD) s_bould[s_nbould++] = (Circ){c->c.x, c->c.z, sz * 1.1f};
                occ_add(c->c.x, c->c.z, sz * 1.25f);
            } else if (above < 1.6f) occ_add(c->c.x, c->c.z, c->r);
        } else if (c->kind == WC_CYLINDER) {
            occ_add(c->c.x, c->c.z, c->r + (c->r < 0.5f ? 0.25f : 0.2f));
        } else {
            float L = maxf(c->hx, c->hz), S = minf(c->hx, c->hz);
            if (L > 1.6f && s_nbld < ARRAY_LEN(s_bld)) {
                s_bld[s_nbld][0] = c->c.x; s_bld[s_nbld][1] = c->c.z; s_bld[s_nbld][2] = fsqrt(c->hx * c->hx + c->hz * c->hz) + 0.3f;
                s_nbld++;
                continue;
            }
            // a long box as a row of circles along its long axis (local x turns to (cos, -sin) by yaw)
            float cy = cosf(c->yaw), sy = sinf(c->yaw);
            float ax = c->hx >= c->hz ? cy : sy, az = c->hx >= c->hz ? -sy : cy;
            int k = (int)ceilf(L / maxf(S, 0.1f));
            for (int q = 0; q < k; q++) {
                float t = k == 1 ? 0 : (q / (float)(k - 1) * 2 - 1) * (L - S);
                occ_add(c->c.x + ax * t, c->c.z + az * t, S + 0.25f);
            }
        }
    }
    occ_buckets();
    return true;
}

// ---------------------------------------------------------------- instances

enum { K_STONE, K_SHELL, K_CONE, K_STAR, K_COCO, K_WOOD, K_WRACK, K_FROND, K_TUFT, K_CLUMP, K_DUNE, K_FLOWER, K_FERN,
       K_REED, K_CORAL, K_COUNT };
static const char* KNAME[K_COUNT] = {"stone", "shell", "cone", "star", "coco", "wood", "wrack", "frond", "tuft", "clump",
                                     "dune", "flower", "fern", "reed", "coral"};

typedef struct {
    float x, y, z;              // ground contact
    float s, len;               // size; length for wood and cards
    float yaw;
    V3 up;
    u32 seed;
    u8 kind, var, wet, moss;
    float bury;
    GXColor col;
} Inst;

#define MAX_INST 24000
static Inst* s_in;
static int s_nin, s_kcount[K_COUNT];

// blockers: a 1 m hash per layer (0 hard, 1 soft) for poisson spacing and overlap rejection
#define BN 176
#define BX0 (-88.0f)
typedef struct { float x, z, r; s32 next; } Blk;
#define MAX_BLK 40000
static Blk* s_blk;
static s32* s_head[2];
static int s_nblk;

static void blk_add(int layer, float x, float z, float r) {
    int bx = (int)(x - BX0), bz = (int)(z - BX0);
    if (bx < 0 || bz < 0 || bx >= BN || bz >= BN || s_nblk >= MAX_BLK) return;
    Blk* b = &s_blk[s_nblk];
    b->x = x; b->z = z; b->r = r;
    b->next = s_head[layer][bz * BN + bx];
    s_head[layer][bz * BN + bx] = s_nblk++;
}

// any blocker of a layer closer than (r + its r) * k
static bool blk_hit(int layer, float x, float z, float r, float k) {
    int span = (int)ceilf((r + 1.3f) * k);
    int bx = (int)(x - BX0), bz = (int)(z - BX0);
    for (int j = bz - span; j <= bz + span; j++) {
        if (j < 0 || j >= BN) continue;
        for (int i = bx - span; i <= bx + span; i++) {
            if (i < 0 || i >= BN) continue;
            for (s32 q = s_head[layer][j * BN + i]; q >= 0; q = s_blk[q].next) {
                const Blk* b = &s_blk[q];
                float dx = b->x - x, dz = b->z - z, d = (r + b->r) * k;
                if (dx * dx + dz * dz < d * d) return true;
            }
        }
    }
    return false;
}

static Inst* inst_new(int kind, const Site* st, float s) {
    if (s_nin >= MAX_INST) return NULL;
    Inst* in = &s_in[s_nin++];
    memset(in, 0, sizeof *in);
    in->kind = (u8)kind;
    in->x = st->x; in->z = st->z; in->y = st->h;
    in->s = s;
    in->yaw = rr(0, TAU_F);
    in->up = v3(0, 1, 0);
    in->seed = rng_u32(&s_rng);
    s_kcount[kind]++;
    int c = cell_of(in->x, in->z);
    if (s_step < MAX_STEPS && st->slope < 0.2f && st->h < 14 && st->sand < 0.3f && ++s_acnt[s_step][c] >= s_abest[s_step]) {
        s_abest[s_step] = s_acnt[s_step][c];
        s_apos[s_step][0] = in->x;
        s_apos[s_step][1] = in->z;
    }
    return in;
}

// tilt toward the ground normal plus a little random lean
static V3 tilt_up(V3 n, float follow, float jitter) {
    V3 u = v3_lerp(v3(0, 1, 0), n, follow);
    u = v3_add(u, v3(rr(-jitter, jitter), 0, rr(-jitter, jitter)));
    return nrm(u);
}

// ---------------------------------------------------------------- palettes

static GXColor mixc(GXColor a, GXColor b, float t) { return color_lerp(a, b, t); }
static GXColor vary(GXColor c, u32 h, float amt) {
    float k = 1 + hs(h) * amt;
    return rgb((u8)clampf(c.r * k, 0, 255), (u8)clampf(c.g * k, 0, 255), (u8)clampf(c.b * k, 0, 255));
}

// open beach: sand-toned, cream and grey, one dark stone in a dozen; rocky ends: basalt and grey
static const GXColor STONE_BEACH[6] = {{198, 182, 152, 255}, {222, 212, 192, 255}, {180, 178, 172, 255},
                                       {166, 156, 142, 255}, {208, 194, 166, 255}, {150, 146, 140, 255}};
static const GXColor STONE_ROCKY[4] = {{104, 102, 100, 255}, {84, 82, 82, 255}, {136, 132, 128, 255}, {148, 112, 92, 255}};
static const GXColor STONE_LAND[4] = {{150, 142, 130, 255}, {128, 122, 114, 255}, {166, 156, 140, 255}, {112, 108, 104, 255}};

// a stone's albedo from where it lies: darker and cooler when wet, bleached high on the sand
static GXColor stone_color(const Site* st, u32 h, bool beach) {
    GXColor c = !beach ? STONE_LAND[h % 4] : st->rnear > 0.35f || (h >> 11) % 12 == 0 ? STONE_ROCKY[h % 4] : STONE_BEACH[h % 6];
    c = vary(c, h >> 5, 0.07f);
    if (beach && st->h > 0.7f) c = mixc(c, rgb(214, 208, 196), 0.35f * smoothstep(0.7f, 1.3f, st->h));
    float wet = 1 - smoothstep(0.08f, 0.38f, st->h);
    if (wet > 0) c = rgb((u8)(c.r * (1 - 0.24f * wet)), (u8)(c.g * (1 - 0.21f * wet)), (u8)(c.b * (1 - 0.17f * wet)));
    return c;
}

// ---------------------------------------------------------------- placement passes

static float pocket(float x, float z, float f, float ox) { return vnoise(x * f + ox * 7.1f, z * f - ox * 5.3f); }
static Site s_st;

// darts land in terrain grid cells of a zone, so the work scales with the area that can hold anything
enum { Z_SHORE, Z_LAND, Z_PATH, Z_N };
static u16* s_zone[Z_N];
static int s_nzone[Z_N];

static bool build_zones(void) {
    for (int z = 0; z < Z_N; z++) { s_zone[z] = pi_alloc(sizeof(u16) * WT_N * WT_N, 8, "clutter zones"); s_nzone[z] = 0; }
    for (int j = 0; j < WT_N; j++)
        for (int i = 0; i < WT_N; i++) {
            float hmin = 1e9f, hmax = -1e9f, smax = 0;
            for (int q = 0; q < 4; q++) {
                int a = i + (q & 1), b = j + (q >> 1);
                hmin = minf(hmin, wt_grid(a, b));
                hmax = maxf(hmax, wt_grid(a, b));
                smax = maxf(smax, s_fv[b * GV + a].sand / 255.0f);
            }
            if (hmax > -0.9f && hmin < 2.0f && (smax > 0.2f || (hmin < 0.1f && hmax > -0.9f))) s_zone[Z_SHORE][s_nzone[Z_SHORE]++] = (u16)(j * WT_N + i);
            if (hmax > 0.5f) s_zone[Z_LAND][s_nzone[Z_LAND]++] = (u16)(j * WT_N + i);
            if (hmax > 0.5f && s_fv[j * GV + i].pathd < 45) s_zone[Z_PATH][s_nzone[Z_PATH]++] = (u16)(j * WT_N + i);
        }
    return true;
}

static bool dart(int zone, Site* st, float hmin, float hmax) {
    if (!s_nzone[zone]) return false;
    u16 c = s_zone[zone][rng_u32(&s_rng) % (u32)s_nzone[zone]];
    float x = WT_X0 + (c % WT_N + rf()) * WT_CELL, z = WT_X0 + (c / WT_N + rf()) * WT_CELL, h = wt_height(x, z);
    if (h < hmin || h > hmax) return false;
    site_at(x, z, st);
    return true;
}

static GXColor wet_tint(GXColor c, float h) {
    float wet = 1 - smoothstep(0.05f, 0.4f, h);
    return rgb((u8)(c.r * (1 - 0.3f * wet)), (u8)(c.g * (1 - 0.28f * wet)), (u8)(c.b * (1 - 0.22f * wet)));
}

static bool place_stone(const Site* st, float s, float bury, float follow, bool beach, float lee_spacing) {
    float fr = s * 1.05f;
    if (blk_hit(0, st->x, st->z, fr, 1.0f + lee_spacing)) return false;
    if (blocked(st->x, st->z, fr, false) || near_props(st->x, st->z, s < 0.08f ? fr - 0.3f : fr, st->h, st->pathd)) return false;
    Inst* in = inst_new(K_STONE, st, s);
    if (!in) return false;
    in->bury = bury;
    in->up = tilt_up(st->n, follow, 0.12f);
    in->col = stone_color(st, in->seed, beach);
    in->moss = (u8)(saturate((st->shade - 0.25f) * 1.6f) * (st->h > 1.6f ? 255 : 0));
    in->wet = (u8)(saturate(1 - smoothstep(0.05f, 0.4f, st->h)) * 255);
    in->var = (u8)((in->seed >> 24) & 0x3f) | (beach ? 0x40 : 0);
    blk_add(0, st->x, st->z, fr);
    return true;
}

// one large half-buried stone with smaller ones scattered on its lee side
static void family(const Site* site, float ps, float lee) {
    bool beach = site->sand > 0.4f;
    place_stone(site, ps, rr(0.3f, 0.55f), 0.7f, beach, 0.25f);
    int nk = 2 + (int)powlaw(1, 14, 1.7f);
    for (int k = 0; k < nk; k++) {
        float a = lee + (rf() + rf() + rf() - 1.5f) * 1.3f, d = ps * (1.15f + powlaw(0.1f, 3.2f, 1.4f));
        Site cs;
        site_at(site->x + sinf(a) * d, site->z + cosf(a) * d, &cs);
        if (cs.h < -0.7f || cs.rock > 0.7f) continue;
        place_stone(&cs, ps * powlaw(0.07f, 0.55f, 1.9f), rr(0.15f, 0.5f), 0.8f, cs.sand > 0.4f, 0.1f);
    }
}

static float lee_dir(const Site* st) {
    // scree rolls downhill; on flat sand the onshore breeze leaves debris on the landward side
    V3 dn = v3(st->n.x, 0, st->n.z);
    float sl = fsqrt(dn.x * dn.x + dn.z * dn.z);
    float wind = atan2f(-1.0f, 0.15f);
    if (sl < 0.05f) return wind;
    float down = atan2f(dn.x, dn.z);
    return sl > 0.25f ? down : wind + wrap_pi(down - wind) * (sl / 0.25f);
}

static bool pass_families(void) {
    for (int n_ = (int)(s_nzone[Z_LAND] * 1.0f); s_pi < n_; s_pi++) {
        if ((s_pi & 31) == 0 && slice_over()) return false;
        Site* st = &s_st;
        if (!dart(Z_LAND, st, 0.1f, 40) || st->rock > 0.55f) continue;
        float t, rd = river_dist(st->x, st->z, &t);
        float bank = (1 - smoothstep(wt_river_half(t) + 0.5f, wt_river_half(t) + 3.0f, rd)) * smoothstep(-1, 0.5f, -fabsf(rd - wt_river_half(t)));
        float foot = st->rnear * (1 - st->rock) * smoothstep(0.15f, 0.5f, st->rnear);
        float ends = st->sand * st->rnear * 1.4f;
        float meadow = 0.05f * (1 - st->sand) * (st->h > 2 ? 1 : 0);
        float shore = 0.1f * st->sand * smoothstep(0.15f, 0.4f, st->h);
        float d = (foot * 0.5f + ends + bank * 0.6f + meadow + shore) * smoothstep(-0.35f, 0.35f, pocket(st->x, st->z, 0.08f, 3.3f));
        if (rf() > d * 0.6f) continue;
        if (blk_hit(0, st->x, st->z, 2.6f, 1.0f)) continue;
        float ps = powlaw(0.16f, 0.8f, 2.1f) * (foot > ends ? 1.15f : 0.85f);
        family(st, ps, lee_dir(st));
    }
    s_pi = 0;
    return true;
}

static bool pass_boulders(void) {
    // ground the island's existing boulders with their own scatter
    for (int b = 0; b < s_nbould; b++) {
        Site st;
        site_at(s_bould[b].x, s_bould[b].z, &st);
        float lee = lee_dir(&st);
        int nk = 3 + (int)powlaw(1, 8, 1.8f);
        for (int k = 0; k < nk; k++) {
            float a = lee + (rf() + rf() - 1.0f) * 1.4f, d = s_bould[b].r * rr(1.25f, 2.4f);
            Site cs;
            site_at(st.x + sinf(a) * d, st.z + cosf(a) * d, &cs);
            if (cs.h < -0.7f || cs.rock > 0.75f) continue;
            place_stone(&cs, s_bould[b].r * powlaw(0.05f, 0.3f, 1.8f), rr(0.2f, 0.5f), 0.8f, cs.sand > 0.4f, 0.1f);
        }
    }
    s_pi = 0;
    return true;
}

// loose pebbles: dense in pockets along the wet sand and at the rocky ends, bare stretches between
static bool pass_pebbles(void) {
    for (int n_ = (int)(s_nzone[Z_SHORE] * 11.0f); s_pi < n_; s_pi++) {
        if ((s_pi & 31) == 0 && slice_over()) return false;
        Site* st = &s_st;
        if (!dart(Z_SHORE, st, -0.75f, 1.6f)) continue;
        float h = st->h;
        bool sandy = st->sand > 0.35f || h < 0.05f;
        if (!sandy || h > 1.6f || h < -0.3f) continue;
        float pk = smoothstep(-0.2f, 0.5f, pocket(st->x, st->z, 0.07f, 1.7f));
        float pk2 = smoothstep(0.0f, 0.6f, pocket(st->x, st->z, 0.21f, 8.1f));
        float wetband = smoothstep(-0.55f, -0.2f, h) * (1 - smoothstep(0.25f, 0.45f, h));
        float tide = 1 - smoothstep(0.0f, 0.12f, fabsf(h - 0.46f));
        float d = 0.32f + wetband * 1.5f * pk2 + tide * 0.7f + st->sand * st->rnear * 1.0f;
        d *= 0.3f + 0.7f * pk;
        if (rf() > d) continue;
        float s = powlaw(0.025f, 0.24f, 2.1f);
        if (st->rnear > 0.3f) s *= 1.4f;
        place_stone(st, s, rr(0.05f, 0.4f), 0.85f, true, 0.6f);
    }
    s_pi = 0;
    return true;
}

static bool pass_scree(void) {
    // scree: small angular stones below rock faces and along the stream
    for (int n_ = (int)(s_nzone[Z_LAND] * 3.0f); s_pi < n_; s_pi++) {
        if ((s_pi & 31) == 0 && slice_over()) return false;
        Site* st = &s_st;
        if (!dart(Z_LAND, st, 0.2f, 40) || st->sand > 0.35f) continue;
        float t, rd = river_dist(st->x, st->z, &t);
        float bed = (1 - smoothstep(wt_river_half(t) - 0.4f, wt_river_half(t) + 1.6f, rd)) * (rd < 30 ? 1 : 0);
        float d = st->rnear * (1 - st->rock) * 0.35f + bed * 0.4f + 0.004f;
        d *= 0.3f + 0.7f * smoothstep(-0.3f, 0.4f, pocket(st->x, st->z, 0.1f, 5.5f));
        if (st->slope > 0.5f || rf() > d) continue;
        place_stone(st, powlaw(0.025f, 0.22f, 2.4f), rr(0.15f, 0.45f), 0.9f, bed > 0.3f, 0.4f);
    }
    s_pi = 0;
    return true;
}

static bool pass_shells(void) {
    static const GXColor SH[6] = {{248, 242, 230, 255}, {244, 230, 212, 255}, {252, 250, 244, 255},
                                  {240, 220, 202, 255}, {246, 236, 224, 255}, {242, 226, 224, 255}};
    for (int n_ = (int)(s_nzone[Z_SHORE] * 5.0f); s_pi < n_; s_pi++) {
        if ((s_pi & 31) == 0 && slice_over()) return false;
        Site* st = &s_st;
        if (!dart(Z_SHORE, st, -0.45f, 1.0f)) continue;
        float h = st->h;
        if (h < -0.45f || h > 1.0f || (st->sand < 0.5f && h > 0.05f)) continue;
        float tide = 1 - smoothstep(0.0f, 0.16f, fabsf(h - 0.44f));
        float wet = smoothstep(-0.45f, -0.1f, h) * (1 - smoothstep(0.2f, 0.4f, h));
        float pk = smoothstep(-0.3f, 0.5f, pocket(st->x, st->z, 0.09f, 6.2f));
        float d = (tide * 0.9f + wet * 0.45f + 0.07f) * pk;
        if (rf() > d) continue;
        float s = powlaw(0.028f, 0.085f, 2.0f);
        if (blk_hit(0, st->x, st->z, s, 1.2f) || blocked(st->x, st->z, s, false) || near_props(st->x, st->z, s, h, st->pathd)) continue;
        float pick = rf();
        int kind = pick < 0.6f ? K_SHELL : pick < 0.82f ? K_CONE : pick < 0.93f ? K_CORAL : K_SHELL;
        if (h < 0.18f && h > -0.3f && rf() < 0.05f) { kind = K_STAR; s = rr(0.07f, 0.12f); }
        Inst* in = inst_new(kind, st, s);
        if (!in) break;
        in->up = tilt_up(st->n, 0.9f, 0.15f);
        in->var = (u8)(in->seed >> 20);
        GXColor c = SH[in->seed % 6];
        if (kind == K_STAR) c = (in->seed & 1) ? rgb(198, 110, 70) : rgb(176, 96, 74);
        if (kind == K_CORAL) c = rgb(232, 226, 214);
        in->col = kind == K_STAR ? wet_tint(vary(c, in->seed >> 7, 0.06f), h) : mixc(vary(c, in->seed >> 7, 0.04f), wet_tint(c, h), 0.4f);
        in->wet = (u8)(saturate(1 - smoothstep(0.05f, 0.4f, h)) * 255);
        blk_add(0, st->x, st->z, s);
    }
    s_pi = 0;
    return true;
}

static float contour_yaw(float x, float z) {
    float e = 0.7f;
    float gx = wt_height(x + e, z) - wt_height(x - e, z), gz = wt_height(x, z + e) - wt_height(x, z - e);
    return atan2f(-gz, gx);
}

// the wrack line: broken drifts of dark weed along the high-water mark, and an older fainter one above
static bool pass_wrack(void) {
    for (int n_ = (int)(s_nzone[Z_SHORE] * 14.0f); s_pi < n_; s_pi++) {
        if ((s_pi & 31) == 0 && slice_over()) return false;
        Site* st = &s_st;
        if (!dart(Z_SHORE, st, 0.3f, 0.95f)) continue;
        float h = st->h;
        if (h < 0.3f || h > 0.95f || st->sand < 0.6f || st->slope > 0.25f) continue;
        float T = 0.45f + 0.06f * vnoise(st->x * 0.05f, st->z * 0.05f);
        float T2 = 0.74f + 0.08f * vnoise(st->x * 0.06f + 4, st->z * 0.06f);
        float line = vnoise(st->x * 0.11f + 7, st->z * 0.11f - 2);
        float clus = smoothstep(0.05f, 0.45f, pocket(st->x, st->z, 0.45f, 2.9f));
        float a = (1 - smoothstep(0.04f, 0.13f, fabsf(h - T))) * smoothstep(-0.35f, 0.1f, line) * (0.15f + 0.85f * clus);
        float b = (1 - smoothstep(0.01f, 0.05f, fabsf(h - T2))) * smoothstep(0.1f, 0.45f, line) * 0.35f;
        if (rf() > maxf(a, b) * 2.6f) continue;
        bool old = b > a;
        float len = rr(0.45f, 1.0f) * (old ? 0.7f : 1.0f), w = len * rr(0.35f, 0.5f);
        if (blk_hit(1, st->x, st->z, len * 0.15f, 1.0f) || blocked(st->x, st->z, len * 0.5f, false) ||
            near_props(st->x, st->z, len * 0.3f, h, st->pathd))
            continue;
        Inst* in = inst_new(K_WRACK, st, w);
        if (!in) break;
        in->len = len;
        in->yaw = contour_yaw(st->x, st->z) + rr(-0.6f, 0.6f);
        in->var = (u8)(in->seed & 3);
        static const GXColor W[4] = {{126, 110, 70, 255}, {140, 120, 78, 255}, {110, 120, 70, 255}, {152, 130, 90, 255}};
        GXColor c = vary(W[in->seed % 4], in->seed >> 9, 0.1f);
        if (old) c = mixc(c, rgb(150, 132, 104), 0.45f);
        in->col = c;
        blk_add(1, st->x, st->z, len * 0.15f);
    }
    s_pi = 0;
    return true;
}

static bool pass_wood(void) {
    for (int n_ = (int)(s_nzone[Z_SHORE] * 3.0f); s_pi < n_; s_pi++) {
        if ((s_pi & 31) == 0 && slice_over()) return false;
        Site* st = &s_st;
        if (!dart(Z_SHORE, st, 0.42f, 1.5f)) continue;
        float h = st->h;
        if (h < 0.42f || h > 1.5f || st->sand < 0.5f || st->slope > 0.3f) continue;
        float pk = smoothstep(-0.1f, 0.6f, pocket(st->x, st->z, 0.06f, 9.4f));
        float d = (0.05f + st->rnear * 0.15f + (1 - smoothstep(0, 0.2f, fabsf(h - 0.6f))) * 0.14f) * pk;
        if (rf() > d) continue;
        float len = powlaw(0.25f, 3.4f, 1.9f), r = 0.012f + 0.04f * len * rr(0.7f, 1.2f);
        float yaw = len > 1.0f ? contour_yaw(st->x, st->z) + rr(-0.6f, 0.6f) : rr(0, TAU_F);
        // a log blocks along its length, sampled as a few circles
        bool bad = false;
        int nb = 1 + (int)(len / 0.6f);
        for (int k = 0; k <= nb && !bad; k++) {
            float t = (float)k / nb - 0.5f, px = st->x + sinf(yaw) * len * t, pz = st->z + cosf(yaw) * len * t;
            Site ps;
            site_at(px, pz, &ps);
            bad = ps.h < 0.35f || blk_hit(0, px, pz, r * 2.2f, 1.0f) || blocked(px, pz, r * 2, false) || near_props(px, pz, r * 2, ps.h, ps.pathd);
        }
        if (bad) continue;
        Inst* in = inst_new(K_WOOD, st, r);
        if (!in) break;
        in->len = len;
        in->yaw = yaw;
        in->var = (u8)(in->seed >> 24);
        static const GXColor WD[4] = {{190, 182, 166, 255}, {176, 166, 150, 255}, {204, 196, 182, 255}, {158, 146, 130, 255}};
        in->col = vary(WD[in->seed % 4], in->seed >> 11, 0.06f);
        for (int k = 0; k <= nb; k++) {
            float t = (float)k / nb - 0.5f;
            blk_add(0, st->x + sinf(yaw) * len * t, st->z + cosf(yaw) * len * t, r * 2.2f);
        }
    }
    s_pi = 0;
    return true;
}

static bool pass_palms(void) {
    for (int p = 0; p < s_npalm; p++) {
        float cx = s_palm[p].x, cz = s_palm[p].z, cr = s_palm[p].r;
        int nc = (int)powlaw(1, 6, 1.6f) - 1 + (rf() < 0.5f);
        for (int k = 0, tries = 0; k < nc && tries < 30; tries++) {
            float a = rr(0, TAU_F), d = cr * sqrtf(rf()) * 0.75f;
            Site st;
            site_at(cx + sinf(a) * d, cz + cosf(a) * d, &st);
            float s = rr(0.11f, 0.15f);
            if (st.h < 0.35f || st.slope > 0.35f || blk_hit(0, st.x, st.z, s, 1.1f) || blocked(st.x, st.z, s, false) ||
                wp_props_in_circle(st.x, st.z, 0.55f) > 0)
                continue;
            s_prop_q++;
            Inst* in = inst_new(K_COCO, &st, s);
            if (!in) return true;
            in->up = tilt_up(st.n, 0.6f, 0.3f);
            in->bury = rr(0.0f, 0.12f);
            in->var = (u8)(in->seed % 5);
            static const GXColor CO[5] = {{112, 80, 50, 255}, {96, 70, 46, 255}, {128, 96, 60, 255}, {120, 104, 62, 255}, {142, 120, 92, 255}};
            in->col = vary(CO[in->var], in->seed >> 6, 0.08f);
            blk_add(0, st.x, st.z, s);
            k++;
        }
        int nf = rf() < 0.75f ? 1 + (rf() < 0.35f) : 0;
        for (int k = 0, tries = 0; k < nf && tries < 20; tries++) {
            float a = rr(0, TAU_F), d = rr(0.9f, 2.0f);
            Site st;
            site_at(cx + sinf(a) * d, cz + cosf(a) * d, &st);
            float len = rr(2.2f, 3.0f);
            float ex = st.x + sinf(a) * len * 0.5f, ez = st.z + cosf(a) * len * 0.5f;
            if (st.h < 0.35f || st.slope > 0.3f || blocked(st.x, st.z, 0.6f, false) || blocked(ex, ez, 0.4f, false) ||
                blk_hit(1, st.x, st.z, 0.5f, 1.0f) || wp_props_in_circle(st.x, st.z, 0.5f) > 0)
                continue;
            s_prop_q++;
            Inst* in = inst_new(K_FROND, &st, rr(0.75f, 0.95f));
            if (!in) return true;
            in->len = len;
            in->yaw = a + rr(-0.4f, 0.4f);
            in->col = vary((in->seed & 1) ? rgb(196, 170, 124) : rgb(180, 158, 120), in->seed >> 5, 0.07f);
            blk_add(1, st.x, st.z, 0.5f);
            blk_add(1, ex, ez, 0.4f);
            k++;
        }
    }
    s_pi = 0;
    return true;
}

static GXColor grass_tint(const Site* st, u32 h) {
    static const GXColor G[5] = {{120, 168, 82, 255}, {98, 150, 70, 255}, {140, 172, 88, 255}, {84, 134, 66, 255}, {150, 168, 96, 255}};
    GXColor c = vary(G[h % 5], h >> 4, 0.08f);
    // drier and yellower toward the sand
    c = mixc(c, rgb(176, 170, 112), saturate(st->sand * 1.6f) * 0.6f);
    return c;
}

static bool pass_grass(void) {
    // dune grass where the sand gives way to the meadow
    for (int n_ = (int)(s_nzone[Z_LAND] * 4.0f); s_pi < n_; s_pi++) {
        if ((s_pi & 31) == 0 && slice_over()) return false;
        Site* st = &s_st;
        if (!dart(Z_LAND, st, 0.65f, 3.0f) || st->slope > 0.35f) continue;
        float edge = smoothstep(0.1f, 0.4f, st->sand) * (1 - smoothstep(0.75f, 0.98f, st->sand));
        float pk = smoothstep(-0.2f, 0.5f, pocket(st->x, st->z, 0.12f, 2.2f));
        if (rf() > edge * pk * 0.9f) continue;
        float s = rr(0.7f, 1.25f);
        if (blk_hit(1, st->x, st->z, 0.3f * s, 1.0f) || blk_hit(0, st->x, st->z, 0.15f, 1.0f) || blocked(st->x, st->z, 0.25f, false) ||
            near_props(st->x, st->z, 0.25f, st->h, st->pathd))
            continue;
        Inst* in = inst_new(K_DUNE, st, s);
        if (!in) break;
        in->up = tilt_up(st->n, 0.4f, 0.08f);
        in->col = vary(mixc(rgb(168, 166, 104), rgb(132, 150, 84), rf()), in->seed, 0.07f);
        blk_add(1, st->x, st->z, 0.3f * s);
    }
    s_pi = 0;
    return true;
}

static bool pass_meadow(void) {
    // meadow tufts and taller clumps, thinning toward sand, paths and rock
    for (int n_ = (int)(s_nzone[Z_LAND] * 4.5f); s_pi < n_; s_pi++) {
        if ((s_pi & 31) == 0 && slice_over()) return false;
        Site* st = &s_st;
        if (!dart(Z_LAND, st, 0.9f, 40) || st->slope > 0.55f) continue;
        float grass = (1 - st->sand) * (1 - st->rock) * (1 - st->dirt) * (1 - st->road);
        // patches ~10 m across, clumping inside them, short grass in between
        float patch = smoothstep(0.0f, 0.35f, pocket(st->x, st->z, 0.07f, 4.4f));
        float sub = smoothstep(-0.2f, 0.4f, pocket(st->x, st->z, 0.25f, 6.6f));
        float path = smoothstep(1.4f, 3.2f, st->pathd);
        float edges = (1 - path) * smoothstep(1.4f, 2.0f, st->pathd) * 0.6f + st->rnear * 0.4f;
        float d = grass * (0.025f + 1.1f * patch * (0.35f + 0.65f * sub)) * (0.35f + 0.65f * path) + edges * grass;
        if (rf() > d) continue;
        bool clump = (sub > 0.7f && patch > 0.5f) || (edges > 0.3f && rf() < 0.4f);
        float s = clump ? rr(0.8f, 1.3f) : rr(0.6f, 1.1f);
        float fr = (clump ? 0.3f : 0.2f) * s;
        if (blk_hit(1, st->x, st->z, fr, 1.0f) || blk_hit(0, st->x, st->z, 0.1f, 1.0f) || blocked(st->x, st->z, fr * 0.8f, false) ||
            near_props(st->x, st->z, 0.2f, st->h, st->pathd))
            continue;
        Inst* in = inst_new(clump ? K_CLUMP : K_TUFT, st, s);
        if (!in) break;
        in->up = tilt_up(st->n, 0.5f, 0.06f);
        in->col = grass_tint(st, in->seed);
        blk_add(1, st->x, st->z, fr);
    }
    s_pi = 0;
    return true;
}

static bool pass_flowers(void) {
    static const GXColor FL[6] = {{252, 252, 248, 255}, {246, 222, 120, 255}, {214, 184, 240, 255},
                                  {246, 190, 206, 255}, {252, 236, 210, 255}, {196, 206, 250, 255}};
    for (int n_ = (int)(s_nzone[Z_LAND] * 5.0f); s_pi < n_; s_pi++) {
        if ((s_pi & 31) == 0 && slice_over()) return false;
        Site* st = &s_st;
        if (!dart(Z_LAND, st, 1.2f, 24) || st->slope > 0.4f) continue;
        float grass = (1 - st->sand) * (1 - st->rock) * (1 - st->dirt) * (1 - st->road);
        float dn = vnoise(st->x * 0.075f + 13, st->z * 0.075f - 5);
        float drift = smoothstep(0.05f, 0.32f, dn) * smoothstep(1.6f, 2.6f, st->pathd);
        if (rf() > grass * drift * 0.95f) continue;
        if (blk_hit(1, st->x, st->z, 0.13f, 1.0f) || blk_hit(0, st->x, st->z, 0.1f, 1.0f) || blocked(st->x, st->z, 0.2f, false) ||
            near_props(st->x, st->z, 0.2f, st->h, st->pathd))
            continue;
        // one or two colors per drift, picked from the drift's own cell
        u32 dh = wt_hash((int)floorf(st->x / 14.0f), (int)floorf(st->z / 14.0f) + 77);
        int c0 = dh % 6, c1 = (dh >> 8) % 6;
        bool second = ((dh >> 16) & 1) && pocket(st->x, st->z, 0.4f, 1.1f) > 0.2f;
        Inst* in = inst_new(K_FLOWER, st, rr(0.75f, 1.15f));
        if (!in) break;
        in->var = (u8)((dh >> 20) & 1);
        in->up = tilt_up(st->n, 0.4f, 0.06f);
        in->col = vary(FL[second ? c1 : c0], in->seed, 0.04f);
        blk_add(1, st->x, st->z, 0.13f);
    }
    s_pi = 0;
    return true;
}

static bool pass_shade_and_water(void) {
    // ferns in the shade of trees and cliffs
    for (int n_ = (int)(s_nzone[Z_LAND] * 2.5f); s_pi < n_; s_pi++) {
        if ((s_pi & 31) == 0 && slice_over()) return false;
        Site* st = &s_st;
        if (!dart(Z_LAND, st, 2.0f, 40) || st->slope > 0.6f) continue;
        float grass = (1 - st->sand) * (1 - st->dirt) * (1 - st->road) * (1 - st->rock * 0.7f);
        float d = grass * smoothstep(0.12f, 0.45f, st->shade) * 0.5f * smoothstep(-0.3f, 0.3f, pocket(st->x, st->z, 0.15f, 7.7f));
        if (rf() > d) continue;
        float s = rr(0.7f, 1.2f);
        if (blk_hit(1, st->x, st->z, 0.45f * s, 1.0f) || blk_hit(0, st->x, st->z, 0.2f, 1.0f) || blocked(st->x, st->z, 0.5f * s, false) ||
            near_props(st->x, st->z, 0.4f, st->h, st->pathd))
            continue;
        Inst* in = inst_new(K_FERN, st, s);
        if (!in) break;
        in->up = tilt_up(st->n, 0.5f, 0.05f);
        in->col = vary(mixc(rgb(92, 140, 70), rgb(70, 118, 66), rf()), in->seed, 0.06f);
        blk_add(1, st->x, st->z, 0.45f * s);
    }
    s_pi = 0;
    return true;
}

static bool pass_reeds(void) {
    // reeds along the stream banks
    for (; s_pi < 9000; s_pi++) {
        if ((s_pi & 31) == 0 && slice_over()) return false;
        Site* st = &s_st;
        float x = rr(-4, 18), z = rr(-18, 10);
        float t, rd = river_dist(x, z, &t);
        float half = wt_river_half(t), lvl = wt_river_level(t);
        if (rd < half - 1.0f || rd > half + 2.2f) continue;
        site_at(x, z, st);
        if (st->h < lvl - 0.05f || st->h > lvl + 1.2f || rd < half - 1.0f || rd > half + 2.2f || t < 0.15f) continue;
        float d = 0.7f * smoothstep(-0.3f, 0.2f, pocket(x, z, 0.25f, 3.1f));
        if (rf() > d) continue;
        float s = rr(0.8f, 1.3f);
        if (blk_hit(1, x, z, 0.22f * s, 1.0f) || blk_hit(0, x, z, 0.12f, 1.0f) || on_deck(x, z, 0.2f) || near_props(x, z, 0.25f, st->h, st->pathd)) continue;
        if (within(x, z, g_spot[SPOT_BAY], g_spot_r[SPOT_BAY] + 0.5f) || wt_road_dist(x, z) < 3.0f) continue;
        Inst* in = inst_new(K_REED, st, s);
        if (!in) break;
        in->up = tilt_up(st->n, 0.2f, 0.05f);
        in->col = vary(mixc(rgb(130, 150, 86), rgb(160, 160, 98), rf()), in->seed, 0.06f);
        blk_add(1, x, z, 0.22f * s);
    }
    s_pi = 0;
    return true;
}

// low stones set along the trail edges, with gaps
static bool pass_edging(void) {
    for (int n_ = (int)(s_nzone[Z_PATH] * 4.0f); s_pi < n_; s_pi++) {
        if ((s_pi & 31) == 0 && slice_over()) return false;
        Site* st = &s_st;
        if (!dart(Z_PATH, st, 0.5f, 40) || st->pathd > 4.5f) continue;
        float td = wt_trail_dist(st->x, st->z);
        if (td < 1.5f || td > 1.95f || wt_road_dist(st->x, st->z) < 3.0f) continue;
        if (rf() > 0.9f * smoothstep(-0.4f, 0.1f, pocket(st->x, st->z, 0.35f, 4.9f))) continue;
        float s = rr(0.08f, 0.17f);
        if (blk_hit(0, st->x, st->z, s, 1.6f) || blocked(st->x, st->z, s, true) || near_props(st->x, st->z, s, st->h, td)) continue;
        Inst* in = inst_new(K_STONE, st, s);
        if (!in) break;
        in->bury = rr(0.35f, 0.5f);
        in->up = tilt_up(st->n, 0.8f, 0.08f);
        in->col = vary(rgb(184, 176, 160), in->seed, 0.08f);
        in->var = (u8)(128 | (in->seed & 127));
        blk_add(0, st->x, st->z, s);
    }
    s_pi = 0;
    return true;
}

// ---------------------------------------------------------------- atlas

#define AT 256
static Texture s_atlas;
// cells in texels: x0, y0, x1, y1
enum { A_TUFT, A_TALL, A_DAISY, A_SPRAY, A_FERN, A_FROND, A_REED, A_WRACK, A_N };
static const u16 ACELL[A_N][4] = {{0, 0, 128, 128}, {128, 0, 256, 128}, {0, 128, 64, 192}, {64, 128, 128, 192},
                                  {128, 128, 192, 256}, {192, 128, 256, 256}, {0, 192, 64, 256}, {64, 192, 128, 256}};
static u8* s_px;

static void stamp(int cell, float cx, float cy, float r, GXColor c) {
    const u16* b = ACELL[cell];
    int x0 = (int)floorf(cx - r - 1), x1 = (int)ceilf(cx + r + 1), y0 = (int)floorf(cy - r - 1), y1 = (int)ceilf(cy + r + 1);
    for (int y = y0; y <= y1; y++) {
        if (y < b[1] + 1 || y >= b[3] - 1) continue;
        for (int x = x0; x <= x1; x++) {
            if (x < b[0] + 1 || x >= b[2] - 1) continue;
            float d2 = (x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy);
            if (d2 >= (r + 0.5f) * (r + 0.5f)) continue;
            float cov = d2 <= (r - 0.5f) * (r - 0.5f) ? 1.0f : saturate(r - sqrtf(d2) + 0.5f);
            u8* p = s_px + (y * AT + x) * 4;
            u8 a = (u8)(cov * 255);
            if (a >= p[3]) { p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = a; }
        }
    }
}

// a tapered curved stroke from base (x0,y0) to tip with a control point; local cell coords.
// rasterized as distance to a short polyline so each pixel is visited about once
static void stroke(int cell, float x0, float y0, float cx, float cy, float x1, float y1, float w0, float w1, GXColor c0, GXColor c1) {
    const u16* b = ACELL[cell];
    enum { NS = 10 };
    float px[NS + 1], py[NS + 1];
    for (int k = 0; k <= NS; k++) {
        float t = (float)k / NS, u = 1 - t;
        px[k] = b[0] + u * u * x0 + 2 * u * t * cx + t * t * x1;
        py[k] = b[1] + u * u * y0 + 2 * u * t * cy + t * t * y1;
    }
    for (int k = 0; k < NS; k++) {
        float ax = px[k], ay = py[k], ex = px[k + 1] - ax, ey = py[k + 1] - ay;
        float ra = lerpf(w0, w1, (float)k / NS) * 0.5f, rb = lerpf(w0, w1, (float)(k + 1) / NS) * 0.5f, rm = maxf(ra, rb) + 1;
        float l2 = maxf(ex * ex + ey * ey, 1e-4f);
        int xa = maxi_(b[0] + 1, (int)floorf(minf(ax, ax + ex) - rm)), xb = mini_(b[2] - 2, (int)ceilf(maxf(ax, ax + ex) + rm));
        int ya = maxi_(b[1] + 1, (int)floorf(minf(ay, ay + ey) - rm)), yb = mini_(b[3] - 2, (int)ceilf(maxf(ay, ay + ey) + rm));
        for (int y = ya; y <= yb; y++)
            for (int x = xa; x <= xb; x++) {
                float qx = x + 0.5f - ax, qy = y + 0.5f - ay;
                float t = saturate((qx * ex + qy * ey) / l2);
                float dx = qx - ex * t, dy = qy - ey * t, d2 = dx * dx + dy * dy, r = lerpf(ra, rb, t);
                if (d2 >= (r + 0.5f) * (r + 0.5f)) continue;
                float cov = d2 <= (r - 0.5f) * (r - 0.5f) ? 1.0f : saturate(r - sqrtf(d2) + 0.5f);
                u8* p = s_px + (y * AT + x) * 4;
                u8 al = (u8)(cov * 255);
                if (al < p[3]) continue;
                GXColor c = color_lerp(c0, c1, (k + t) / NS);
                p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = al;
            }
    }
}

static GXColor gray(float v) { u8 g = (u8)clampf(v * 255, 0, 255); return rgb(g, g, g); }

static void paint_cell(int k) {
    switch (k) {
    case 0: {
    // tuft: many thin blades rising from a tight root, leaning out, dark at the base, tips varied
    for (int i = 0; i < 72; i++) {
        u32 h = wt_hash(i, 101);
        float off = hs(h) * 12, bx = 64 + off, hgt = 44 + 80 * powf(h01(h >> 4), 0.8f);
        float lean = off * 2.2f + hs(h >> 9) * 16, tx = bx + lean, ty = 126 - hgt;
        GXColor tip = h01(h >> 23) < 0.25f ? rgb(255, 236, 186) : gray(0.86f + 0.14f * h01(h >> 21));
        stroke(A_TUFT, bx, 127, bx + lean * 0.25f, 127 - hgt * 0.65f, tx, ty, 2.0f + 0.9f * h01(h >> 13), 0.35f,
               gray(0.3f + 0.08f * h01(h >> 17)), tip);
    }
    } break;
    case 1: {
    // tall clump: long fine blades and a few seed heads
    for (int i = 0; i < 56; i++) {
        u32 h = wt_hash(i, 202);
        float off = hs(h) * 10, bx = 64 + off, hgt = 76 + 50 * h01(h >> 4), lean = off * 2.0f + hs(h >> 9) * 18;
        float tx = bx + lean, ty = 126 - hgt;
        GXColor tip = h01(h >> 23) < 0.3f ? rgb(255, 238, 196) : gray(0.88f + 0.1f * h01(h >> 15));
        stroke(A_TALL, bx, 127, bx + lean * 0.2f, 127 - hgt * 0.7f, tx, ty, 1.7f, 0.3f, gray(0.32f), tip);
        if (i % 7 == 0) stroke(A_TALL, tx, ty + 8, tx, ty + 2, tx + lean * 0.05f, ty - 6, 3.0f, 1.4f, gray(0.78f), gray(0.9f));
    }
    } break;
    case 2: {
    // daisies: thin stems, leaves at the base, white heads with warm centers
    for (int i = 0; i < 22; i++) {
        u32 h = wt_hash(i, 303);
        float bx = 32 + hs(h) * 20, hgt = 16 + 40 * h01(h >> 4), lean = hs(h >> 8) * 10;
        stroke(A_DAISY, bx, 63, bx + lean * 0.3f, 63 - hgt * 0.5f, bx + lean, 63 - hgt, 1.6f, 1.0f, rgb(80, 124, 62), rgb(104, 150, 76));
    }
    for (int i = 0; i < 10; i++) {
        u32 h = wt_hash(i, 304);
        float bx = 32 + hs(h) * 20, ang = hs(h >> 6) * 1.2f;
        stroke(A_DAISY, bx, 63, bx + sinf(ang) * 6, 56, bx + sinf(ang) * 14, 63 - 12 * cosf(ang), 3.0f, 0.8f, rgb(70, 114, 58), rgb(98, 144, 70));
    }
    for (int i = 0; i < 22; i++) {
        u32 h = wt_hash(i, 303);
        float bx = 32 + hs(h) * 20, hgt = 16 + 40 * h01(h >> 4), lean = hs(h >> 8) * 10;
        float cx = bx + lean, cy = 63 - hgt;
        if (h01(h >> 26) < 0.35f) continue;
        for (int k = 0; k < 7; k++) {
            float a = TAU_F * k / 7 + h01(h) * 3;
            stroke(A_DAISY, cx, cy, cx + sinf(a) * 2.0f, cy + cosf(a) * 1.3f, cx + sinf(a) * 4.0f, cy + cosf(a) * 2.5f, 1.8f, 1.3f,
                   rgb(240, 240, 236), rgb(252, 252, 250));
        }
        stamp(A_DAISY, ACELL[A_DAISY][0] + cx, ACELL[A_DAISY][1] + cy, 1.1f, rgb(232, 196, 84));
    }
    } break;
    case 3: {
    // spray: branching stems with clusters of tiny florets (sea lavender, yarrow)
    for (int i = 0; i < 9; i++) {
        u32 h = wt_hash(i, 404);
        float bx = 32 + hs(h) * 14, hgt = 28 + 28 * h01(h >> 4), lean = hs(h >> 8) * 12;
        float tx = bx + lean, ty = 63 - hgt;
        stroke(A_SPRAY, bx, 63, bx + lean * 0.2f, 63 - hgt * 0.5f, tx, ty, 1.6f, 0.9f, rgb(86, 128, 66), rgb(110, 148, 80));
        for (int k = 0; k < 16; k++) {
            u32 q = wt_hash(k, (int)h);
            stamp(A_SPRAY, ACELL[A_SPRAY][0] + tx + hs(q) * 6, ACELL[A_SPRAY][1] + ty + hs(q >> 8) * 3.5f, 1.1f + 0.5f * h01(q >> 16),
                  gray(0.94f + 0.06f * h01(q >> 20)));
        }
    }
    } break;
    case 4: {
    // fern frond: a rachis from the bottom with paired pinnae shrinking toward the tip
    {
        const float L = 124;
        for (int k = 0; k < 22; k++) {
            float t = (k + 0.5f) / 22, y = 127 - t * L, plen = 26 * (1 - t * 0.85f) * minf(1, t * 6 + 0.3f);
            for (int s = -1; s <= 1; s += 2)
                stroke(A_FERN, 32, y, 32 + s * plen * 0.5f, y - 3, 32 + s * plen, y - 6 - plen * 0.15f, 4.2f * (1 - t * 0.6f), 1.0f,
                       gray(0.62f), gray(0.92f));
        }
        stroke(A_FERN, 32, 127, 32, 64, 32, 127 - L, 2.6f, 1.0f, gray(0.5f), gray(0.8f));
    }
    } break;
    case 5: {
    // dry palm frond: a midrib with dense leaflets swept toward the tip, a few broken
    {
        for (int k = 0; k < 44; k++) {
            float t = (k + 0.5f) / 44, y = 124 - t * 120;
            for (int sd = -1; sd <= 1; sd += 2) {
                u32 h = wt_hash(k * 2 + (sd > 0), 505);
                if (h01(h) < 0.06f) continue;
                float ll = (27 + 4 * hs(h >> 3)) * (1 - t * 0.55f) * (h01(h >> 20) < 0.1f ? 0.5f : 1);
                stroke(A_FROND, 32, y, 32 + sd * ll * 0.5f, y - ll * 0.35f, 32 + sd * ll, y - ll * 0.42f, 3.4f, 1.2f,
                       gray(0.74f + 0.08f * h01(h >> 12)), gray(0.86f + 0.1f * h01(h >> 15)));
            }
        }
        stroke(A_FROND, 32, 127, 32, 64, 32, 3, 3.6f, 1.6f, gray(0.7f), gray(0.82f));
    }
    } break;
    case 6: {
    // reeds: tall straight blades and a couple of brown heads
    for (int i = 0; i < 16; i++) {
        u32 h = wt_hash(i, 606);
        float bx = 32 + hs(h) * 12, hgt = 40 + 22 * h01(h >> 4), lean = hs(h >> 8) * 8;
        stroke(A_REED, bx, 63, bx + lean * 0.2f, 63 - hgt * 0.6f, bx + lean, 63 - hgt, 2.0f, 0.5f, gray(0.5f), gray(0.92f));
    }
    for (int i = 0; i < 3; i++) {
        float bx = 22 + i * 10;
        stroke(A_REED, bx, 63, bx, 40, bx + 1, 6, 1.0f, 0.8f, gray(0.6f), gray(0.7f));
        stroke(A_REED, bx + 0.6f, 20, bx + 0.8f, 14, bx + 1, 8, 4.4f, 4.0f, rgb(96, 70, 52), rgb(110, 82, 60));
    }
    } break;
    case 7: {
    // wrack: tangled strands and small bladders in a horizontal drift
    for (int i = 0; i < 46; i++) {
        u32 h = wt_hash(i, 707);
        float x0 = 4 + 56 * h01(h), y0 = 18 + 28 * h01(h >> 6);
        float x1 = x0 + hs(h >> 10) * 30, y1 = y0 + hs(h >> 14) * 8;
        stroke(A_WRACK, x0, y0, (x0 + x1) * 0.5f + hs(h >> 18) * 10, (y0 + y1) * 0.5f + hs(h >> 22) * 8, x1, y1,
               1.1f + 1.0f * h01(h >> 3), 0.7f, gray(0.55f + 0.3f * h01(h >> 7)), gray(0.6f + 0.3f * h01(h >> 11)));
    }
    for (int i = 0; i < 14; i++) {
        u32 h = wt_hash(i, 708);
        stamp(A_WRACK, ACELL[A_WRACK][0] + 8 + 48 * h01(h), ACELL[A_WRACK][1] + 22 + 20 * h01(h >> 8), 1.0f + 0.8f * h01(h >> 16),
              gray(0.5f + 0.3f * h01(h >> 20)));
    }
    } break;
    }
}

static u16 enc5a3(const u8* p) {
    if (p[3] >= 224) return (u16)(0x8000 | ((p[0] >> 3) << 10) | ((p[1] >> 3) << 5) | (p[2] >> 3));
    return (u16)(((p[3] >> 5) << 12) | ((p[0] >> 4) << 8) | ((p[1] >> 4) << 4) | (p[2] >> 4));
}

// rgb5a3 with an alpha-weighted mip chain; coverage is boosted per level so cutouts stay full at range
static bool step_atlas_paint(void) {
    if (!s_px) s_px = pi_alloc(AT * AT * 4, 32, "clutter atlas paint");
    for (; s_pi < A_N; s_pi++) {
        // a cell is a few ms of painting: only start one with room left in the slice
        if (gettime() + millisecs_to_ticks(3) > s_deadline) return false;
        paint_cell(s_pi);
    }
    s_pi = 0;
    return true;
}

// bleed opaque colors one texel into the transparent border so filtering doesn't pull in black
static bool step_atlas_bleed(void) {
    for (; s_pi < AT; s_pi++) {
        if ((s_pi & 15) == 0 && slice_over()) return false;
        int y = s_pi;
        for (int x = 0; x < AT; x++) {
            u8* p = s_px + (y * AT + x) * 4;
            if (p[3] || (p[0] | p[1] | p[2])) continue;
            int r = 0, g = 0, b = 0, n = 0;
            for (int k = 0; k < 4; k++) {
                int nx = x + (k == 0) - (k == 1), ny = y + (k == 2) - (k == 3);
                if (nx < 0 || ny < 0 || nx >= AT || ny >= AT) continue;
                const u8* q = s_px + (ny * AT + nx) * 4;
                if (!q[3]) continue;
                r += q[0]; g += q[1]; b += q[2]; n++;
            }
            if (n) { p[0] = (u8)(r / n); p[1] = (u8)(g / n); p[2] = (u8)(b / n); }
        }
    }
    s_pi = 0;
    return true;
}

// rgb5a3 with an alpha-weighted mip chain, one level per call; coverage is boosted per level so
// cutouts stay full at range
#define AT_LEVELS 5
static bool step_atlas_mips(void) {
    static u8* nxt;
    static u16* dst;
    static int lvl, row, phase;
    if (!nxt) {
        u32 total = 0;
        for (int l = 0; l < AT_LEVELS; l++) total += (u32)(AT >> l) * (AT >> l) * 2;
        s_atlas.data = pi_alloc(total, 32, "clutter atlas");
        s_atlas.size = total; s_atlas.w = AT; s_atlas.h = AT; s_atlas.fmt = GX_TF_RGB5A3;
        nxt = pi_alloc(AT * AT, 32, "clutter atlas mip");
        dst = s_atlas.data;
        lvl = row = phase = 0;
    }
    // encode one row of 4x4 tiles, or build one row of the next level, per check of the clock
    for (;;) {
        if (slice_over()) return false;
        int w = AT >> lvl;
        if (phase == 0) {
            for (int bx = 0; bx < w; bx += 4)
                for (int y = 0; y < 4; y++)
                    for (int x = 0; x < 4; x++) *dst++ = enc5a3(s_px + ((row + y) * w + bx + x) * 4);
            row += 4;
            if (row < w) continue;
            row = 0;
            if (lvl == AT_LEVELS - 1) break;
            phase = 1;
            continue;
        }
        int nw = w / 2, y = row;
        for (int x = 0; x < nw; x++) {
            float a = 0, r = 0, g = 0, b = 0, wsum = 0;
            for (int q = 0; q < 4; q++) {
                const u8* p = s_px + ((y * 2 + (q >> 1)) * w + x * 2 + (q & 1)) * 4;
                float wt = p[3] + 8.0f;
                a += p[3]; r += p[0] * wt; g += p[1] * wt; b += p[2] * wt; wsum += wt;
            }
            u8* o = nxt + (y * nw + x) * 4;
            o[0] = (u8)(r / wsum); o[1] = (u8)(g / wsum); o[2] = (u8)(b / wsum);
            o[3] = (u8)clampf(a * 0.25f * (1.25f + 0.1f * lvl), 0, 255);
        }
        if (++row < nw) continue;
        // the next level fits in the first quarter of the paint buffer
        memcpy(s_px, nxt, (size_t)nw * nw * 4);
        row = phase = 0;
        lvl++;
    }
    pi_free(nxt);
    pi_free(s_px);
    nxt = NULL;
    s_px = NULL;
    DCFlushRange(s_atlas.data, s_atlas.size);
    GX_InitTexObj(&s_atlas.obj, s_atlas.data, AT, AT, GX_TF_RGB5A3, GX_CLAMP, GX_CLAMP, GX_TRUE);
    GX_InitTexObjLOD(&s_atlas.obj, GX_LIN_MIP_LIN, GX_LINEAR, 0, AT_LEVELS - 1, -0.4f, GX_FALSE, GX_FALSE, GX_ANISO_1);
    s_pi = 0;
    return true;
}

// ---------------------------------------------------------------- cell builder

// tiers are drawn as prefixes of one display list: T0 always, then T1.. as the camera nears
enum { S_T0, S_T1, S_T2, S_T3, S_DEC, S_FAR, S_N };
#define F_NOLIGHT 1
#define F_CARD 2

typedef struct { V3 p; s8 n[3]; u8 ao; u8 c[3]; u8 fl; u8 u, v; u16 uvi; } BV;
static int s_nuv;
#define CB_MAXV 16000
static BV* s_bv;
static int s_nbv;
typedef struct { u8* b; u32 n, cap, tris, open; u8 op; u16 cnt; } Sec;
static Sec s_sec[S_N];

static bool sec_tex(int s) { return s <= S_T3; }

static u16 bv(V3 p, V3 n, GXColor c, float ao, u8 fl, float u, float v) {
    if (s_nbv >= CB_MAXV) return 0;
    BV* b = &s_bv[s_nbv];
    b->p = p;
    n = nrm(n);
    b->n[0] = (s8)clampf(n.x * 127, -127, 127); b->n[1] = (s8)clampf(n.y * 127, -127, 127); b->n[2] = (s8)clampf(n.z * 127, -127, 127);
    b->ao = (u8)(saturate(ao) * 255);
    b->c[0] = c.r; b->c[1] = c.g; b->c[2] = c.b;
    b->fl = fl;
    b->u = (u8)clampf(u * 256, 0, 255); b->v = (u8)clampf(v * 256, 0, 255);
    b->uvi = (fl & F_CARD) ? (u16)s_nuv++ : 0;
    return (u16)s_nbv++;
}

static void sec_byte(Sec* s, u8 v) { if (s->n < s->cap) s->b[s->n] = v; s->n++; }
static void sec_u16(Sec* s, u16 v) { sec_byte(s, (u8)(v >> 8)); sec_byte(s, (u8)v); }

// one primitive into a section; consecutive quads share a single GX_Begin
static void prim(int si, u8 op, const u16* idx, int n) {
    Sec* s = &s_sec[si];
    bool tex = sec_tex(si);
    if (op == GX_QUADS && s->op == GX_QUADS && s->cnt + n < 65000 && s->open + 3 <= s->n) {
        s->cnt += n;
        if (s->open + 2 < s->cap) { s->b[s->open + 1] = (u8)(s->cnt >> 8); s->b[s->open + 2] = (u8)s->cnt; }
    } else {
        s->open = s->n;
        s->op = op;
        s->cnt = (u16)n;
        sec_byte(s, (u8)(op | VFMT));
        sec_u16(s, (u16)n);
    }
    for (int i = 0; i < n; i++) {
        sec_u16(s, idx[i]);
        sec_u16(s, idx[i]);
        if (tex) sec_u16(s, s_bv[idx[i]].uvi);
    }
    s->tris += op == GX_QUADS ? n / 2 : op == GX_TRIANGLES ? n / 3 : n - 2;
}

static void quad(int si, u16 a, u16 b, u16 c, u16 d) {
    u16 q[4] = {a, b, c, d};
    prim(si, GX_QUADS, q, 4);
}

typedef struct { V3 o, X, Y, Z; } Frame;
static float s_ring8[9][2], s_ring6[7][2];
static void build_rings(void) {
    for (int i = 0; i <= 8; i++) { s_ring8[i][0] = sinf(TAU_F * (i % 8) / 8); s_ring8[i][1] = cosf(TAU_F * (i % 8) / 8); }
    for (int i = 0; i <= 6; i++) { s_ring6[i][0] = sinf(TAU_F * (i % 6) / 6); s_ring6[i][1] = cosf(TAU_F * (i % 6) / 6); }
}

static Frame frame_of(const Inst* in) {
    Frame f;
    f.o = v3(in->x, in->y, in->z);
    f.Y = in->up;
    V3 fw = v3(sinf(in->yaw), 0, cosf(in->yaw));
    f.Z = nrm(v3_sub(fw, v3_scale(f.Y, v3_dot(fw, f.Y))));
    f.X = v3_cross(f.Y, f.Z);
    return f;
}

static V3 fp(const Frame* f, V3 l) { return v3_add(f->o, v3_add(v3_scale(f->X, l.x), v3_add(v3_scale(f->Y, l.y), v3_scale(f->Z, l.z)))); }
static V3 fd(const Frame* f, V3 l) { return v3_add(v3_scale(f->X, l.x), v3_add(v3_scale(f->Y, l.y), v3_scale(f->Z, l.z))); }

// ---- stones: smooth deformed domes sunk into the ground, from a small library of prototypes

enum { PR_TINY, PR_SMALL, PR_MED, PR_LARGE, PR_HUGE, PR_FAR, PR_CONE, PR_COCO, PR_N };
#define NVAR 8
static const struct { u8 S, R; float thmax; } PRDEF[PR_N] = {
    {6, 1, 1.65f}, {7, 2, 2.05f}, {10, 2, 2.05f}, {13, 3, 2.05f}, {14, 4, 2.05f}, {5, 1, 1.75f}, {6, 2, 2.1f}, {9, 3, 2.5f},
};
typedef struct { u16 nv; V3 p[64]; V3 n[64]; } Proto;
static Proto s_proto[PR_N][NVAR];

static int pv_index(int S, int j, int i) { return j == 0 ? 0 : 1 + (j - 1) * S + (i % S); }

static void face_acc(Proto* P, int a, int b, int c) {
    V3 fa = P->p[a], fb = P->p[b], fc = P->p[c];
    V3 fn = v3_cross(v3_sub(fb, fa), v3_sub(fc, fa));
    if (v3_dot(fn, v3_add(fa, v3_add(fb, fc))) < 0) fn = v3_scale(fn, -1);
    P->n[a] = v3_add(P->n[a], fn);
    P->n[b] = v3_add(P->n[b], fn);
    P->n[c] = v3_add(P->n[c], fn);
}

// a unit dome: a deformed sphere cut below the equator; variants 6 and 7 are blocky
static bool build_protos(void) {
    for (int pr = 0; pr < PR_N; pr++)
        for (int vr = 0; vr < NVAR; vr++) {
            Proto* P = &s_proto[pr][vr];
            int S = PRDEF[pr].S, R = PRDEF[pr].R;
            u32 h = wt_hash(vr * 31 + 7, pr * 13 + 5);
            float k[6];
            for (int q = 0; q < 6; q++) k[q] = hs(wt_hash(q, (int)h));
            float irr = pr == PR_COCO ? 0.05f : 0.1f + 0.16f * h01(h >> 9);
            float boxy = (vr >= 6 && pr != PR_COCO && pr != PR_CONE) ? 0.3f + 0.2f * h01(h >> 13) : 0;
            P->nv = (u16)(1 + R * S);
            for (int j = 0; j <= R; j++) {
                float th = j == 0 ? 0 : PRDEF[pr].thmax * powf((float)j / R, 0.85f);
                for (int i = 0; i < (j == 0 ? 1 : S); i++) {
                    float ph = TAU_F * (i + (j & 1) * 0.5f) / S;
                    float dx = sinf(th) * cosf(ph), dy = cosf(th), dz = sinf(th) * sinf(ph);
                    float r = 1 + irr * (k[0] * dx + k[1] * dz + k[2] * dx * dz + k[3] * (dx * dx - dz * dz) + k[4] * dy * dx + k[5] * dy * dz);
                    if (boxy > 0) {
                        float m = maxf(fabsf(dx), maxf(fabsf(dy), fabsf(dz)));
                        r *= lerpf(1, 0.82f / maxf(m, 0.55f), boxy);
                    }
                    // a spire: one end drawn out to a point
                    if (pr == PR_CONE) r *= 1 + 0.6f * maxf(dx, 0) * maxf(dx, 0);
                    P->p[pv_index(S, j, i)] = v3(dx * r, dy * r, dz * r);
                    P->n[pv_index(S, j, i)] = v3(0, 0, 0);
                }
            }
            // smooth normals: face normals averaged over the fan and the strips
            for (int i = 0; i < S; i++) face_acc(P, 0, pv_index(S, 1, i), pv_index(S, 1, i + 1));
            for (int j = 1; j < R; j++)
                for (int i = 0; i < S; i++) {
                    face_acc(P, pv_index(S, j, i), pv_index(S, j + 1, i), pv_index(S, j, i + 1));
                    face_acc(P, pv_index(S, j, i + 1), pv_index(S, j + 1, i), pv_index(S, j + 1, i + 1));
                }
            for (int v = 0; v < P->nv; v++) P->n[v] = nrm(P->n[v]);
        }
    build_rings();
    return true;
}

typedef struct { float a, b, c, bury; } Dims;

static Dims stone_dims(const Inst* in) {
    u32 h = in->seed;
    float s = in->s;
    bool edging = in->kind == K_STONE && (in->var & 128);
    Dims d;
    d.a = s;
    d.c = s * (0.7f + 0.3f * h01(h >> 3));
    d.b = s * (edging ? 0.45f : 0.55f + 0.35f * h01(h >> 7));
    // pebbles the sea has worked are a little flatter
    if (in->wet > 128) d.b *= 0.88f;
    d.bury = in->bury;
    return d;
}

typedef GXColor (*TintFn)(const Inst* in, GXColor base, V3 ln, float above, int vi);

static GXColor stone_tint(const Inst* in, GXColor c, V3 ln, float above, int vi) {
    c = vary(c, wt_hash(vi, (int)in->seed), 0.05f);
    if (in->moss && ln.y > 0.3f) c = mixc(c, rgb(96, 124, 70), (in->moss / 255.0f) * smoothstep(0.3f, 0.85f, ln.y) * 0.8f);
    // a damp band where wet stones meet the sand, sun-bleached tops on dry ones
    if (in->wet > 60 && above < in->s * 0.15f) c = color_scale(c, 1 - 0.18f * (in->wet / 255.0f));
    if (ln.y > 0.45f) c = color_scale(c, 1 + (in->wet < 40 ? 0.16f : 0.1f) * smoothstep(0.45f, 0.95f, ln.y));
    return c;
}

static GXColor coco_tint(const Inst* in, GXColor c, V3 ln, float above, int vi) {
    c = vary(c, wt_hash(vi, (int)in->seed), 0.05f);
    // husk ridges and a darker stalk end
    if (vi > 0 && (vi % 3) == 0) c = color_scale(c, 0.9f);
    if (ln.x > 0.75f) c = color_scale(c, 0.78f);
    (void)above;
    return c;
}

static void emit_dome(const Inst* in, int pr, int vr, Dims dm, int si, TintFn tint, bool decal, float dark) {
    const Proto* P = &s_proto[pr][((vr % NVAR) + NVAR) % NVAR];
    int S = PRDEF[pr].S, R = PRDEF[pr].R;
    Frame f = frame_of(in);
    u16 base = (u16)s_nbv;
    for (int v = 0; v < P->nv; v++) {
        V3 lp = v3(P->p[v].x * dm.a, P->p[v].y * dm.b - dm.bury * dm.b, P->p[v].z * dm.c);
        V3 ln = nrm(v3(P->n[v].x / dm.a, P->n[v].y / dm.b, P->n[v].z / dm.c));
        V3 wp = fp(&f, lp);
        float above = wp.y - wt_height(wp.x, wp.z);
        float ao = lerpf(0.5f, 1.0f, smoothstep(-0.01f, dm.b * 0.9f + 0.01f, above));
        bv(wp, fd(&f, ln), tint(in, in->col, ln, above, v), ao, 0, 0, 0);
    }
    u16 idx[64];
    idx[0] = base;
    for (int i = 0; i <= S; i++) idx[1 + i] = base + pv_index(S, 1, i);
    prim(si, GX_TRIANGLEFAN, idx, S + 2);
    for (int j = 1; j < R; j++) {
        int n = 0;
        for (int i = 0; i <= S; i++) {
            idx[n++] = base + pv_index(S, j, i);
            idx[n++] = base + pv_index(S, j + 1, i);
        }
        prim(si, GX_TRIANGLESTRIP, idx, n);
    }
    if (!decal) return;
    // contact shadow: a soft multiply disc hugging the ground
    idx[0] = bv(v3(in->x, wt_height(in->x, in->z) + 0.012f, in->z), v3(0, 1, 0), gray(dark), 1, F_NOLIGHT, 0, 0);
    const int DS = in->s < 0.1f ? 6 : 8;
    for (int i = 0; i <= DS; i++) {
        float sa = DS == 6 ? s_ring6[i][0] : s_ring8[i][0], ca = DS == 6 ? s_ring6[i][1] : s_ring8[i][1];
        float x = in->x + (f.X.x * sa * dm.a + f.Z.x * ca * dm.c) * 1.5f + sa * 0.015f;
        float z = in->z + (f.X.z * sa * dm.a + f.Z.z * ca * dm.c) * 1.5f + ca * 0.015f;
        idx[1 + i] = i < DS ? bv(v3(x, wt_height(x, z) + 0.012f, z), v3(0, 1, 0), WHITE, 1, F_NOLIGHT, 0, 0) : idx[1];
    }
    prim(S_DEC, GX_TRIANGLEFAN, idx, DS + 2);
}

static void emit_stone(const Inst* in, int pr, int si, bool decal) {
    Dims dm = stone_dims(in);
    float dark = lerpf(0.7f, 0.56f, smoothstep(0.03f, 0.4f, in->s));
    if (in->wet > 128) dark = lerpf(dark, 1, 0.3f);
    // beach stones are always smooth; blocky variants only inland
    int vr = (int)((in->seed >> 8) % (u32)((in->var & 0x40) || in->wet > 60 ? 6 : NVAR));
    emit_dome(in, pr, vr, dm, si, stone_tint, decal, dark);
}

// ---- shells, coral, starfish

static void emit_shell(const Inst* in, int si) {
    Frame f = frame_of(in);
    float s = in->s;
    bool inner = in->var & 1;
    GXColor c = in->col, dark = color_scale(in->col, 0.88f), in_c = mixc(in->col, rgb(250, 238, 234), 0.6f);
    float ch = inner ? -0.02f * s : 0.32f * s;
    u16 ctr = bv(fp(&f, v3(0, ch + 0.004f, 0.1f * s)), fd(&f, v3(0, 1, 0)), inner ? in_c : c, 1, 0, 0, 0);
    u16 idx[16];
    idx[0] = ctr;
    const int N = 9;
    for (int i = 0; i < N; i++) {
        // a fan from the hinge (-z) round the rim
        float a = -PI_F * 0.85f + 1.7f * PI_F * i / (N - 1);
        float rx = sinf(a) * s * 0.95f, rz = cosf(a) * s * 0.85f + 0.1f * s;
        float ry = inner ? 0.06f * s : 0.004f;
        V3 n = fd(&f, nrm(v3(sinf(a) * 0.6f, 1, cosf(a) * 0.6f)));
        GXColor rc = (i & 1) ? dark : c;
        if (inner) rc = in_c;
        idx[1 + i] = bv(fp(&f, v3(rx, ry, rz)), n, rc, 0.95f, 0, 0, 0);
    }
    u16 hinge = bv(fp(&f, v3(0, 0.004f, -0.7f * s)), fd(&f, v3(0, 1, -0.5f)), dark, 0.8f, 0, 0, 0);
    idx[1 + N] = hinge;
    idx[2 + N] = idx[1];
    prim(si, GX_TRIANGLEFAN, idx, N + 3);
}

static void emit_star(const Inst* in, int si) {
    Frame f = frame_of(in);
    float R = in->s;
    GXColor c = in->col, tip = mixc(in->col, rgb(236, 196, 150), 0.35f);
    u16 idx[16];
    idx[0] = bv(fp(&f, v3(0, 0.14f * R, 0)), fd(&f, v3(0, 1, 0)), color_scale(c, 1.05f), 1, 0, 0, 0);
    for (int i = 0; i < 10; i++) {
        float a = TAU_F * i / 10 + hs(wt_hash(i, (int)in->seed)) * 0.08f;
        bool arm = !(i & 1);
        float r = arm ? R * (0.9f + 0.15f * h01(wt_hash(i, (int)in->seed + 3))) : R * 0.3f;
        V3 n = fd(&f, nrm(v3(sinf(a) * 0.4f, 1, cosf(a) * 0.4f)));
        idx[1 + i] = bv(fp(&f, v3(sinf(a) * r, arm ? 0.012f : 0.03f * R, cosf(a) * r)), n, arm ? tip : c, 0.85f, 0, 0, 0);
    }
    idx[11] = idx[1];
    prim(si, GX_TRIANGLEFAN, idx, 12);
}

static void emit_coral(const Inst* in, int si) {
    Frame f = frame_of(in);
    float s = in->s;
    // two or three bleached branch bits lying in a loose cross
    for (int b = 0; b < 2 + (int)(in->seed & 1); b++) {
        u32 h = wt_hash(b, (int)in->seed);
        float a = TAU_F * h01(h), len = s * (0.8f + 0.6f * h01(h >> 8)), r = s * 0.14f;
        V3 d = v3(sinf(a), 0.08f, cosf(a)), side = v3(cosf(a), 0, -sinf(a));
        V3 p0 = v3_scale(d, -len * 0.5f), p1 = v3_scale(d, len * 0.5f);
        u16 v[6];
        for (int k = 0; k < 3; k++) {
            float ang = TAU_F * k / 3;
            V3 o = v3_add(v3_scale(side, cosf(ang) * r), v3(0, sinf(ang) * r + r * 0.6f, 0));
            V3 n = fd(&f, nrm(o));
            v[k] = bv(fp(&f, v3_add(p0, o)), n, in->col, 0.8f, 0, 0, 0);
            v[3 + k] = bv(fp(&f, v3_add(p1, v3_scale(o, 0.7f))), n, color_scale(in->col, 1.03f), 0.9f, 0, 0, 0);
        }
        u16 st[8] = {v[0], v[3], v[1], v[4], v[2], v[5], v[0], v[3]};
        prim(si, GX_TRIANGLESTRIP, st, 8);
    }
}

// ---- driftwood: a bent tapering branch lying on the sand, bleached with darker ends

static void emit_wood(const Inst* in, int si, bool far, bool decal) {
    float L = in->len, r0 = in->s;
    int sides = far ? 3 : (L > 1.0f ? 6 : L > 0.5f ? 5 : 4), segs = far ? 1 : (L > 1.4f ? 4 : L > 0.6f ? 3 : 2);
    float yaw = in->yaw, bend = hs(in->seed >> 4) * 0.12f * L;
    V3 dir = v3(sinf(yaw), 0, cosf(yaw)), side = v3(cosf(yaw), 0, -sinf(yaw));
    V3 ctr[6];
    float rad[6];
    for (int k = 0; k <= segs; k++) {
        float t = (float)k / segs, u = t - 0.5f;
        float x = in->x + dir.x * L * u + side.x * bend * (1 - 4 * u * u), z = in->z + dir.z * L * u + side.z * bend * (1 - 4 * u * u);
        rad[k] = r0 * (1.1f - 0.55f * t) * (1 + 0.1f * hs(wt_hash(k, (int)in->seed)));
        ctr[k] = v3(x, wt_height(x, z) + rad[k] * 0.55f, z);
    }
    // keep it rigid: lift the middle onto the highest ground under it
    for (int k = 1; k < segs; k++) {
        float t = (float)k / segs, line = lerpf(ctr[0].y, ctr[segs].y, t);
        ctr[k].y = maxf(ctr[k].y, line) * 0.5f + line * 0.5f;
        ctr[k].y = maxf(ctr[k].y, wt_height(ctr[k].x, ctr[k].z) + rad[k] * 0.3f);
    }
    u16 ring[6][8];
    for (int k = 0; k <= segs; k++) {
        V3 axis = k < segs ? nrm(v3_sub(ctr[k + 1], ctr[k])) : nrm(v3_sub(ctr[k], ctr[k - 1]));
        V3 sx = nrm(v3_cross(axis, v3(0, 1, 0))), sy = v3_cross(sx, axis);
        for (int i = 0; i < sides; i++) {
            float a = TAU_F * i / sides + 0.3f;
            V3 n = v3_add(v3_scale(sx, cosf(a)), v3_scale(sy, sinf(a)));
            V3 p = v3_add(ctr[k], v3_scale(n, rad[k]));
            float above = p.y - wt_height(p.x, p.z);
            GXColor c = vary(in->col, wt_hash(i + k * 9, (int)in->seed), 0.06f);
            if (k == 0 || k == segs) c = color_scale(c, 0.9f);
            ring[k][i] = bv(p, n, c, lerpf(0.5f, 1.0f, smoothstep(-0.01f, rad[k] * 1.5f, above)), 0, 0, 0);
        }
    }
    u16 idx[20];
    for (int k = 0; k < segs; k++) {
        int n = 0;
        for (int i = 0; i <= sides; i++) {
            idx[n++] = ring[k + 1][i % sides];
            idx[n++] = ring[k][i % sides];
        }
        prim(si, GX_TRIANGLESTRIP, idx, n);
    }
    if (!far) {
        // end grain
        for (int e = 0; e < 2; e++) {
            int k = e ? segs : 0;
            V3 axis = nrm(v3_sub(ctr[segs], ctr[0]));
            if (!e) axis = v3_scale(axis, -1);
            idx[0] = bv(v3_add(ctr[k], v3_scale(axis, rad[k] * 0.2f)), axis, mixc(in->col, rgb(206, 186, 154), 0.5f), 0.9f, 0, 0, 0);
            for (int i = 0; i <= sides; i++) idx[1 + i] = ring[k][e ? (sides - i % sides) % sides : i % sides];
            prim(si, GX_TRIANGLEFAN, idx, sides + 2);
        }
    }
    if (!decal) return;
    for (int k = 0; k <= segs; k++) {
        float r = rad[k] * 2.6f + 0.03f;
        idx[0] = bv(v3(ctr[k].x, wt_height(ctr[k].x, ctr[k].z) + 0.012f, ctr[k].z), v3(0, 1, 0), gray(0.68f), 1, F_NOLIGHT, 0, 0);
        for (int i = 0; i <= 6; i++) {
            float x = ctr[k].x + s_ring6[i][0] * r, z = ctr[k].z + s_ring6[i][1] * r;
            idx[1 + i] = i < 6 ? bv(v3(x, wt_height(x, z) + 0.012f, z), v3(0, 1, 0), WHITE, 1, F_NOLIGHT, 0, 0) : idx[1];
        }
        prim(S_DEC, GX_TRIANGLEFAN, idx, 8);
    }
}

static void emit_coco(const Inst* in, int si, bool decal) {
    Dims dm = {in->s * 1.12f, in->s * 0.86f, in->s, in->bury};
    emit_dome(in, PR_COCO, (int)(in->seed >> 5), dm, si, coco_tint, decal, 0.6f);
}

// ---- cards

static float cu(int cell, float t) { return lerpf(ACELL[cell][0], ACELL[cell][2], t) / AT; }
static float cv(int cell, float t) { return lerpf(ACELL[cell][1], ACELL[cell][3], t) / AT; }

// upright crossed cards around a vertical-ish axis; base darkened, tops lighter
// a clump of crossed cards, narrow at the root and fanned at the top, leaning a little each way;
// roots dark, tips shifted warm or cool per card
static void emit_cross(const Inst* in, int si, int cell, int n, float w, float hgt, float lean, float ao0) {
    Frame f = frame_of(in);
    float sy = sinf(in->yaw), cy = cosf(in->yaw);
    static const float SA[4][4] = {{0, 0, 0, 0}, {0, 1, 0, 0}, {0, 0.8660254f, 0.8660254f, 0}, {0, 0.7071068f, 1, 0.7071068f}};
    static const float CA[4][4] = {{1, 0, 0, 0}, {1, 0, 0, 0}, {1, 0.5f, -0.5f, 0}, {1, 0.7071068f, 0, -0.7071068f}};
    for (int k = 0; k < n; k++) {
        u32 h = wt_hash(k, (int)in->seed);
        float j = hs(h) * 0.25f, sa = SA[n - 1][k], ca = CA[n - 1][k];
        float rs0 = sy * ca + cy * sa, rc0 = cy * ca - sy * sa;
        float rs = rs0 + rc0 * j, rc = rc0 - rs0 * j;
        V3 d = v3(rs * w * 0.5f, 0, rc * w * 0.5f), db = v3_scale(d, 0.3f);
        V3 ln = v3(rc, 0, -rs);
        float lk = lean * hs(h >> 5);
        V3 top = v3(ln.x * lk, hgt * (0.85f + 0.3f * h01(h >> 9)), ln.z * lk);
        GXColor c0 = color_scale(in->col, 0.74f);
        GXColor c1 = mixc(vary(in->col, h >> 13, 0.08f), (h & 1) ? rgb(206, 200, 120) : rgb(120, 170, 110), 0.2f * h01(h >> 17));
        V3 nb = fd(&f, nrm(v3(ln.x * 0.35f, 1, ln.z * 0.35f))), nt = fd(&f, nrm(v3(-ln.x * 0.35f, 1, -ln.z * 0.35f)));
        u16 i0 = bv(fp(&f, v3(-db.x, -0.03f, -db.z)), nb, c0, ao0, F_CARD, cu(cell, 0.35f), cv(cell, 1));
        u16 i1 = bv(fp(&f, v3(db.x, -0.03f, db.z)), nb, c0, ao0, F_CARD, cu(cell, 0.65f), cv(cell, 1));
        u16 i2 = bv(fp(&f, v3_add(d, top)), nt, c1, 1, F_CARD, cu(cell, 1), cv(cell, 0));
        u16 i3 = bv(fp(&f, v3_add(v3_scale(d, -1), top)), nt, c1, 1, F_CARD, cu(cell, 0), cv(cell, 0));
        quad(si, i0, i1, i2, i3);
    }
}

// a card lying on the ground, following it at each corner
static void emit_flat(const Inst* in, int si, int cell, float len, float w, float lift) {
    float cy = cosf(in->yaw), sy = sinf(in->yaw);
    V3 ax = v3(sy * len * 0.5f, 0, cy * len * 0.5f), sd = v3(cy * w * 0.5f, 0, -sy * w * 0.5f);
    V3 c = v3(in->x, 0, in->z);
    V3 q[4] = {v3_sub(v3_sub(c, ax), sd), v3_add(v3_sub(c, ax), sd), v3_add(v3_add(c, ax), sd), v3_sub(v3_add(c, ax), sd)};
    static const float U[4] = {0, 1, 1, 0}, V[4] = {1, 1, 0, 0};
    u16 v[4];
    for (int k = 0; k < 4; k++) {
        q[k].y = wt_height(q[k].x, q[k].z) + lift;
        v[k] = bv(q[k], v3(0, 1, 0), vary(in->col, wt_hash(k, (int)in->seed), 0.05f), 0.9f, F_CARD, cu(cell, U[k]), cv(cell, V[k]));
    }
    quad(si, v[0], v[1], v[2], v[3]);
}

// a dry frond: a stiff rachis arching from its woody stalk (resting raised) down to a tip on the
// sand, leaflets folded up into a shallow V that curls to one side along the length
static void emit_frond(const Inst* in, int si) {
    float cy = cosf(in->yaw), sy = sinf(in->yaw), L = in->len, W = in->s;
    V3 dir = v3(sy, 0, cy), side = v3(cy, 0, -sy);
    float curl = hs(in->seed >> 3) * 0.35f, fold = 0.25f + 0.2f * h01(in->seed >> 9), lift0 = 0.16f + 0.08f * h01(in->seed >> 13);
    enum { N = 6 };
    V3 rib[N + 1];
    u16 prev[3] = {0, 0, 0};
    for (int k = 0; k <= N; k++) {
        float t = (float)k / N, w = W * (0.3f + 0.7f * sinf(PI_F * minf(t * 1.05f + 0.08f, 1.0f)));
        V3 c = v3_add(v3(in->x, 0, in->z), v3_add(v3_scale(dir, L * (t - 0.1f)), v3_scale(side, curl * L * t * t)));
        float ground = wt_height(c.x, c.z);
        c.y = ground + 0.02f + lift0 * (1 - t) * (1 - t) + 0.05f * sinf(PI_F * t);
        rib[k] = c;
        // the fold opens toward the tip, one half curling higher than the other
        float up = w * fold * (0.6f + 0.4f * t);
        V3 l = v3_add(c, v3_scale(side, w * 0.5f)), r = v3_sub(c, v3_scale(side, w * 0.5f));
        l.y = maxf(c.y + up * (1 + curl), wt_height(l.x, l.z) + 0.02f);
        r.y = maxf(c.y + up * (1 - curl), wt_height(r.x, r.z) + 0.02f);
        GXColor col = vary(mixc(in->col, rgb(150, 116, 78), 0.45f * (1 - t) * (1 - t)), wt_hash(k, (int)in->seed), 0.05f);
        GXColor tip = mixc(col, rgb(196, 188, 170), 0.25f * t);
        V3 nl = nrm(v3_add(v3(0, 1, 0), v3_scale(side, -0.5f))), nr = nrm(v3_add(v3(0, 1, 0), v3_scale(side, 0.5f)));
        u16 vl = bv(l, nl, tip, 0.95f, F_CARD, cu(A_FROND, 0), cv(A_FROND, 1 - t));
        u16 vm = bv(c, v3(0, 1, 0), col, 0.8f, F_CARD, cu(A_FROND, 0.5f), cv(A_FROND, 1 - t));
        u16 vr = bv(r, nr, tip, 0.95f, F_CARD, cu(A_FROND, 1), cv(A_FROND, 1 - t));
        if (k) {
            quad(si, prev[0], prev[1], vm, vl);
            quad(si, prev[1], prev[2], vr, vm);
        }
        prev[0] = vl; prev[1] = vm; prev[2] = vr;
    }
    // the woody stalk: a short tapered solid running from the raised base back to the sand
    V3 b0 = rib[0], b1 = v3_sub(v3(b0.x, 0, b0.z), v3_scale(dir, L * 0.22f));
    b1.y = wt_height(b1.x, b1.z) + 0.03f;
    V3 ax = nrm(v3_sub(b0, b1)), sx = nrm(v3_cross(ax, v3(0, 1, 0))), sy2 = v3_cross(sx, ax);
    GXColor wood = vary(rgb(136, 108, 76), in->seed >> 17, 0.06f);
    u16 ring[2][5];
    for (int e = 0; e < 2; e++)
        for (int q = 0; q < 4; q++) {
            float an = TAU_F * q / 4 + 0.785f, rad = e ? 0.035f : 0.055f;
            V3 nn = v3_add(v3_scale(sx, cosf(an)), v3_scale(sy2, sinf(an)));
            ring[e][q] = bv(v3_add(e ? b0 : b1, v3_scale(nn, rad)), nn, e ? wood : color_scale(wood, 0.85f), e ? 0.9f : 0.7f, 0, 0, 0);
        }
    u16 st[10];
    for (int q = 0; q <= 4; q++) { st[q * 2] = ring[1][q % 4]; st[q * 2 + 1] = ring[0][q % 4]; }
    prim(si, GX_TRIANGLESTRIP, st, 10);
}

static void emit_fern(const Inst* in, int si) {
    Frame f = frame_of(in);
    float s = in->s;
    int nf = 6 + (int)(in->seed % 3);
    for (int k = 0; k < nf; k++) {
        u32 h = wt_hash(k, (int)in->seed);
        float a = in->yaw + TAU_F * k / nf + hs(h) * 0.3f, len = s * (0.6f + 0.3f * h01(h >> 8)), w = s * 0.32f;
        V3 dir = v3(sinf(a), 0, cosf(a)), side = v3(cosf(a), 0, -sinf(a));
        u16 pv[2] = {0, 0};
        for (int j = 0; j <= 2; j++) {
            float t = j / 2.0f;
            // arch up and out, the tip drooping back toward the ground
            V3 c = v3_add(v3_scale(dir, len * t), v3(0, len * (0.75f * t - 0.55f * t * t) + 0.02f, 0));
            V3 l = v3_add(c, v3_scale(side, w * 0.5f)), r = v3_sub(c, v3_scale(side, w * 0.5f));
            V3 n = fd(&f, nrm(v3(dir.x * 0.3f * (t - 0.4f), 1, dir.z * 0.3f * (t - 0.4f))));
            GXColor col = j == 0 ? color_scale(in->col, 0.8f) : vary(in->col, h >> (j * 3), 0.06f);
            float ao = j == 0 ? 0.6f : 1;
            u16 va = bv(fp(&f, l), n, col, ao, F_CARD, cu(A_FERN, 0), cv(A_FERN, 1 - t));
            u16 vb = bv(fp(&f, r), n, col, ao, F_CARD, cu(A_FERN, 1), cv(A_FERN, 1 - t));
            if (j) quad(si, pv[0], pv[1], vb, va);
            pv[0] = va; pv[1] = vb;
        }
    }
}

// ---------------------------------------------------------------- cells

typedef struct {
    s16* pos; u8* clr; u8* uv; u8* cpu;
    u8* dl;
    u32 off[S_N + 1];                  // section offsets inside dl (each section padded to 32)
    u32 tris[S_N];
    u16 nv;
    s8 lit;                            // time of day the colors were last baked for (-1 never)
    V3 org, lo, hi;
    float rad;
} Cell;

static Cell s_cell[CN * CN];
static u32 s_bytes, s_last_tris, s_last_draws;
static bool s_ready;
static u32 s_overflow;

static int tier_of(const Inst* in) {
    switch (in->kind) {
        case K_STONE: return in->s >= 0.25f ? S_T0 : in->s >= 0.09f ? S_T1 : in->s >= 0.04f ? S_T2 : S_T3;
        case K_WOOD: return in->len > 1.2f ? S_T0 : in->len > 0.6f ? S_T1 : S_T2;
        case K_COCO: case K_FROND: case K_WRACK: return S_T1;
        case K_STAR: return S_T2;
        case K_SHELL: case K_CONE: case K_CORAL: return S_T3;
        case K_FERN: case K_REED: case K_CLUMP: case K_DUNE: return S_T0;
        case K_TUFT: case K_FLOWER: return in->s > 0.9f ? S_T1 : S_T2;
    }
    return S_T3;
}

static void emit_inst(const Inst* in) {
    int t = tier_of(in);
    if (s_nbv > CB_MAXV - 120) { s_overflow++; return; }
    switch (in->kind) {
        case K_STONE: {
            float s = in->s;
            int pr = s < 0.035f ? PR_TINY : s < 0.07f ? PR_SMALL : s < 0.16f ? PR_MED : s < 0.4f ? PR_LARGE : PR_HUGE;
            emit_stone(in, pr, t, s >= 0.04f);
            if (s >= 0.22f) emit_stone(in, PR_FAR, S_FAR, false);
            break;
        }
        case K_SHELL: emit_shell(in, t); break;
        case K_CONE: {
            Dims dm = {in->s, in->s * 0.42f, in->s * 0.42f, 0.25f};
            emit_dome(in, PR_CONE, (int)in->seed, dm, t, stone_tint, false, 1);
            break;
        }
        case K_STAR: emit_star(in, t); break;
        case K_CORAL: emit_coral(in, t); break;
        case K_COCO: emit_coco(in, t, true); break;
        case K_WOOD:
            emit_wood(in, t, false, true);
            if (in->len > 0.9f) emit_wood(in, S_FAR, true, false);
            break;
        case K_WRACK: {
            emit_flat(in, t, A_WRACK, in->len, in->s, 0.015f);
            float cy = cosf(in->yaw), sy = sinf(in->yaw), L = in->len * 0.45f, W = in->s * 0.18f;
            u16 v[4];
            for (int k = 0; k < 4; k++) {
                float a = (k == 0 || k == 3) ? -L : L, b = (k < 2) ? -W : W;
                float x = in->x + sy * a + cy * b, z = in->z + cy * a - sy * b;
                v[k] = bv(v3(x, wt_height(x, z) + 0.03f, z), v3(0, 1, 0), color_scale(in->col, 0.9f), 1, 0, 0, 0);
            }
            u16 q[4] = {v[0], v[3], v[2], v[1]};
            prim(S_FAR, GX_QUADS, q, 4);
            break;
        }
        case K_FROND: emit_frond(in, t); break;
        case K_TUFT: emit_cross(in, t, A_TUFT, 4, 0.55f * in->s, 0.4f * in->s, 0.06f, 0.66f); break;
        case K_CLUMP: emit_cross(in, t, A_TALL, 4, 0.6f * in->s, 0.55f * in->s, 0.08f, 0.66f); break;
        case K_DUNE: emit_cross(in, t, A_TALL, 3, 0.65f * in->s, 0.6f * in->s, 0.16f, 0.6f); break;
        case K_FLOWER: emit_cross(in, t, (in->var & 1) ? A_SPRAY : A_DAISY, 3, 0.4f * in->s, 0.34f * in->s, 0.04f, 0.6f); break;
        case K_FERN: emit_fern(in, t); break;
        case K_REED: emit_cross(in, t, A_REED, 3, 0.5f * in->s, 1.5f * in->s, 0.08f, 0.6f); break;
    }
}



static void bake_cell(int ci, const int* list, int n) {
    Cell* c = &s_cell[ci];
    s_nbv = 0;
    s_nuv = 1;
    for (int s = 0; s < S_N; s++) { s_sec[s].n = 0; s_sec[s].tris = 0; s_sec[s].op = 0; s_sec[s].cnt = 0; s_sec[s].open = 0; }
    for (int k = 0; k < n; k++) emit_inst(&s_in[list[k]]);
    c->lit = -1;
    if (!s_nbv) return;
    V3 lo = s_bv[0].p, hi = lo;
    for (int i = 1; i < s_nbv; i++) {
        V3 p = s_bv[i].p;
        lo = v3(minf(lo.x, p.x), minf(lo.y, p.y), minf(lo.z, p.z));
        hi = v3(maxf(hi.x, p.x), maxf(hi.y, p.y), maxf(hi.z, p.z));
    }
    c->lo = lo; c->hi = hi;
    c->rad = v3_dist(lo, hi) * 0.5f + 0.2f;
    c->org = v3(floorf(lo.x), floorf(lo.y), floorf(lo.z));
    c->nv = (u16)s_nbv;
    u32 nv = s_nbv;
    c->pos = pi_alloc(nv * 6, 32, "clutter pos");
    c->clr = pi_alloc(nv * 4, 32, "clutter clr");
    u32 nuv = (u32)s_nuv;
    c->uv = pi_alloc(nuv * 2, 32, "clutter uv");
    c->cpu = pi_alloc(nv * 6, 8, "clutter cpu");
    const float q = (float)(1 << POS_FRAC);
    for (u32 i = 0; i < nv; i++) {
        const BV* b = &s_bv[i];
        c->pos[i * 3] = (s16)clampf((b->p.x - c->org.x) * q, -32767, 32767);
        c->pos[i * 3 + 1] = (s16)clampf((b->p.y - c->org.y) * q, -32767, 32767);
        c->pos[i * 3 + 2] = (s16)clampf((b->p.z - c->org.z) * q, -32767, 32767);
        if (b->uvi) { c->uv[b->uvi * 2] = b->u; c->uv[b->uvi * 2 + 1] = b->v; }
        u8* p = &c->cpu[i * 6];
        u16 c565 = (u16)(((b->c[0] >> 3) << 11) | ((b->c[1] >> 2) << 5) | (b->c[2] >> 3));
        p[0] = (u8)b->n[0]; p[1] = (u8)b->n[2]; p[2] = b->ao; p[3] = (u8)(c565 >> 8); p[4] = (u8)c565;
        p[5] = (u8)(b->fl | (b->n[1] < 0 ? 0x80 : 0));
        u8* cl = &c->clr[i * 4];
        cl[0] = b->c[0]; cl[1] = b->c[1]; cl[2] = b->c[2]; cl[3] = (b->fl & F_CARD) ? 0 : 255;
    }
    u32 total = 0;
    for (int s = 0; s < S_N; s++) total += (s_sec[s].n + 31) & ~31u;
    c->dl = pi_alloc(total ? total : 32, 32, "clutter dl");
    u32 off = 0;
    for (int s = 0; s < S_N; s++) {
        c->off[s] = off;
        u32 n_ = s_sec[s].n > s_sec[s].cap ? s_sec[s].cap : s_sec[s].n;
        memcpy(c->dl + off, s_sec[s].b, n_);
        off += (s_sec[s].n + 31) & ~31u;
        c->tris[s] = s_sec[s].tris;
        if (s_sec[s].n > s_sec[s].cap) s_overflow++;
    }
    c->off[S_N] = off;
    DCFlushRange(c->pos, nv * 6);
    DCFlushRange(c->clr, nv * 4);
    DCFlushRange(c->uv, nuv * 2);
    DCFlushRange(c->dl, total);
    s_bytes += ((nv * 6 + 31) & ~31u) + ((nv * 4 + 31) & ~31u) + ((nuv * 2 + 31) & ~31u) + nv * 6 + total;
}


static int cell_of(float x, float z) {
    int i = clampi((int)floorf((x - CX0) / CC), 0, CN - 1), j = clampi((int)floorf((z - CX0) / CC), 0, CN - 1);
    return j * CN + i;
}

static int *s_order, *s_start;

static bool step_cells_prep(void) {
    s_bv = pi_alloc(sizeof(BV) * CB_MAXV, 8, "clutter builder");
    for (int k = 0; k < S_N; k++) {
        s_sec[k].cap = k == S_DEC ? 96 * 1024 : 128 * 1024;
        s_sec[k].b = pi_alloc(s_sec[k].cap, 32, "clutter section");
    }
    s_order = pi_alloc(sizeof(int) * (s_nin + 1), 8, "clutter order");
    s_start = pi_alloc(sizeof(int) * (CN * CN + 1), 8, "clutter buckets");
    memset(s_start, 0, sizeof(int) * (CN * CN + 1));
    for (int i = 0; i < s_nin; i++) s_start[cell_of(s_in[i].x, s_in[i].z) + 1]++;
    for (int c = 0; c < CN * CN; c++) s_start[c + 1] += s_start[c];
    int* fill = pi_alloc(sizeof(int) * CN * CN, 8, "clutter fill");
    memcpy(fill, s_start, sizeof(int) * CN * CN);
    for (int i = 0; i < s_nin; i++) s_order[fill[cell_of(s_in[i].x, s_in[i].z)]++] = i;
    pi_free(fill);
    s_bytes = s_atlas.size;
    return true;
}

static bool step_cells(void) {
    for (; s_pi < CN * CN; s_pi++) {
        if (slice_over()) return false;
        bake_cell(s_pi, s_order + s_start[s_pi], s_start[s_pi + 1] - s_start[s_pi]);
    }
    pi_free(s_start);
    pi_free(s_order);
    s_start = s_order = NULL;
    for (int k = 0; k < S_N; k++) { pi_free(s_sec[k].b); s_sec[k].b = NULL; }
    pi_free(s_bv);
    s_bv = NULL;
    s_pi = 0;
    return true;
}

// ---------------------------------------------------------------- relight

static float shadow_at(float x, float z) { return world_shade(x, z); }

// same model as the baked props (world_props.c bake_mesh): wrapped sun term, cast shadow, palette tints
static void relight(Cell* c) {
    V3 L = v3_scale(nrm(g_wp.sun_dir), -1);
    float tr = g_wp.terr_shadow.r / 255.0f, tg = g_wp.terr_shadow.g / 255.0f, tb = g_wp.terr_shadow.b / 255.0f;
    float lr = g_wp.terr_lit.r / 255.0f, lg = g_wp.terr_lit.g / 255.0f, lb = g_wp.terr_lit.b / 255.0f;
    float sk = g_wp.shadow_k;
    const float iq = 1.0f / (1 << POS_FRAC);
    float last_x = 1e9f, last_z = 1e9f, sh = 1;
    for (int v = 0; v < c->nv; v++) {
        const u8* p = &c->cpu[v * 6];
        u8* o = &c->clr[v * 4];
        u16 c565 = (u16)((p[3] << 8) | p[4]);
        float br = ((c565 >> 11) & 31) * (255.0f / 31), bg = ((c565 >> 5) & 63) * (255.0f / 63), bb = (c565 & 31) * (255.0f / 31);
        if (p[5] & F_NOLIGHT) { o[0] = (u8)br; o[1] = (u8)bg; o[2] = (u8)bb; o[3] = 255; continue; }
        o[3] = (p[5] & F_CARD) ? 0 : 255;
        float x = c->org.x + c->pos[v * 3] * iq, z = c->org.z + c->pos[v * 3 + 2] * iq;
        // neighbouring vertices of one item share a shadow sample
        if (fabsf(x - last_x) > 0.25f || fabsf(z - last_z) > 0.25f) { sh = shadow_at(x, z); last_x = x; last_z = z; }
        float nx = (s8)p[0] * (1.0f / 127), nz = (s8)p[1] * (1.0f / 127), ny = fsqrt(maxf(0, 1 - nx * nx - nz * nz));
        if (p[5] & 0x80) ny = -ny;
        float ndl = nx * L.x + ny * L.y + nz * L.z;
        float k = smoothstep(-0.3f, 0.6f, ndl) * (1 - sk * (1 - sh));
        float ao = p[2] * (1.0f / 255), hi = (0.96f + 0.06f * k) * ao;
        o[0] = (u8)clampf(br * lerpf(tr, lr, k) * hi, 0, 255);
        o[1] = (u8)clampf(bg * lerpf(tg, lg, k) * hi, 0, 255);
        o[2] = (u8)clampf(bb * lerpf(tb, lb, k) * hi, 0, 255);
    }
    DCFlushRange(c->clr, c->nv * 4);
    c->lit = (s8)world_time();
}

// ---------------------------------------------------------------- init

static bool step_begin(void) {
    s_rng.s = 0x5eed1e5u;
    s_nin = s_nblk = 0;
    memset(s_kcount, 0, sizeof s_kcount);
    return true;
}

static bool step_place_begin(void) {
    s_in = pi_alloc(sizeof(Inst) * MAX_INST, 8, "clutter instances");
    s_blk = pi_alloc(sizeof(Blk) * MAX_BLK, 8, "clutter blockers");
    for (int l = 0; l < 2; l++) {
        s_head[l] = pi_alloc(sizeof(s32) * BN * BN, 8, "clutter hash");
        memset(s_head[l], 0xff, sizeof(s32) * BN * BN);
    }
    return true;
}

static bool step_place_end(void) {
    for (int l = 0; l < 2; l++) { pi_free(s_head[l]); s_head[l] = NULL; }
    pi_free(s_blk);
    s_blk = NULL;
    pi_free(s_fv);
    s_fv = NULL;
    for (int z = 0; z < Z_N; z++) { pi_free(s_zone[z]); s_zone[z] = NULL; }
    return true;
}

static size_t s_heap0;

static bool step_finish(void) {
    pi_free(s_in);
    s_in = NULL;
    s_ready = true;
    return true;
}

typedef struct { const char* name; bool (*fn)(void); } Step;
static const Step STEPS[] = {
    {"begin", step_begin}, {"paths", step_paths_coarse}, {"paths2", step_paths_fine}, {"fields", step_fields},
    {"dilate", step_dilate}, {"zones", build_zones}, {"world", read_world}, {"keepout", step_keepout},
    {"place", step_place_begin}, {"families", pass_families}, {"boulders", pass_boulders}, {"palms", pass_palms},
    {"wood", pass_wood}, {"pebbles", pass_pebbles}, {"scree", pass_scree}, {"edging", pass_edging}, {"shells", pass_shells},
    {"wrack", pass_wrack}, {"dune", pass_grass}, {"meadow", pass_meadow}, {"flowers", pass_flowers},
    {"ferns", pass_shade_and_water}, {"reeds", pass_reeds}, {"placed", step_place_end}, {"paint", step_atlas_paint},
    {"bleed", step_atlas_bleed}, {"mips", step_atlas_mips}, {"protos", build_protos}, {"prep", step_cells_prep},
    {"cells", step_cells}, {"finish", step_finish},
};
#define NSTEPS ARRAY_LEN(STEPS)
static u64 s_step_ticks[NSTEPS];
static u32 s_calls;
static float s_worst_ms;
static int s_worst_step;

static void init_report(void) {
    u32 tris = 0, far = 0, cells = 0;
    for (int i = 0; i < CN * CN; i++) {
        if (!s_cell[i].nv) continue;
        cells++;
        for (int k = 0; k < S_FAR; k++) tris += s_cell[i].tris[k];
        far += s_cell[i].tris[S_FAR];
    }
    char kc[600];
    int o = 0;
    for (int k = 0; k < K_COUNT; k++) o += snprintf(kc + o, sizeof kc - o, " %s=%d", KNAME[k], s_kcount[k]);
    test_log("clutter: %d instances (%s), %u cells, %u near tris, %u far tris, %u prop queries + %u keep-out, overflow %u", s_nin,
             kc + 1, (unsigned)cells, (unsigned)tris, (unsigned)far, (unsigned)s_prop_q, (unsigned)s_ko_q, (unsigned)s_overflow);
    char st[700];
    u64 total = 0;
    o = 0;
    for (int k = 0; k < (int)NSTEPS; k++) {
        total += s_step_ticks[k];
        o += snprintf(st + o, sizeof st - o, " %s %.0f", STEPS[k].name, ticks_to_microsecs(s_step_ticks[k]) / 1000.0f);
    }
    test_log("clutter: init %.1fms in %u calls (worst call %.1fms in %s):%s", ticks_to_microsecs(total) / 1000.0f, (unsigned)s_calls, s_worst_ms,
             STEPS[s_worst_step].name, st);
    test_log("clutter: kept %u KB, heap delta %d KB", (unsigned)(s_bytes / 1024), (int)(((long)pi_heap_used() - (long)s_heap0) / 1024));
}

bool world_clutter_init_step(void) {
    if (s_ready) return true;
    if (s_step == 0 && s_calls == 0) s_heap0 = pi_heap_used();
    u64 t0 = gettime();
    s_deadline = t0 + millisecs_to_ticks(6);
    s_calls++;
    while (s_step < (int)NSTEPS) {
        u64 a = gettime();
        bool done = STEPS[s_step].fn();
        s_step_ticks[s_step] += gettime() - a;
        if (ticks_to_microsecs(gettime() - t0) / 1000.0f > s_worst_ms) s_worst_step = s_step;
        if (!done) break;
        s_step++;
        // some steps run a few ms without checking the clock: start the next one only with room left
        if (gettime() + millisecs_to_ticks(2.5f) > s_deadline) break;
    }
    s_worst_ms = maxf(s_worst_ms, ticks_to_microsecs(gettime() - t0) / 1000.0f);
    if (s_ready) init_report();
    return s_ready;
}

void world_clutter_init(void) {
    while (!world_clutter_init_step()) {}
}

// ---------------------------------------------------------------- draw

void world_clutter_stats(u32* tris, u32* draws) {
    if (tris) *tris = s_last_tris;
    if (draws) *draws = s_last_draws;
}

u32 world_clutter_bytes(void) { return s_bytes; }

typedef struct { int cell; float d; u8 lvl, max; } Vis;

// levels: 0 far, 1..4 the first n tiers, decals from level 3
static u32 lvl_tris(const Cell* c, int l) {
    if (l == 0) return c->tris[S_FAR];
    u32 t = 0;
    for (int s = S_T0; s < S_T0 + l; s++) t += c->tris[s];
    return t + (l >= 3 ? c->tris[S_DEC] : 0);
}

static u32 lvl_draws(const Cell* c, int l) {
    if (l == 0) return c->tris[S_FAR] ? 1 : 0;
    return (lvl_tris(c, l) - (l >= 3 ? c->tris[S_DEC] : 0) ? 1 : 0) + (l >= 3 && c->tris[S_DEC] ? 1 : 0);
}

static float cell_dist(const Cell* c, V3 e) {
    float dx = maxf(maxf(c->lo.x - e.x, 0), e.x - c->hi.x), dy = maxf(maxf(c->lo.y - e.y, 0), e.y - c->hi.y);
    float dz = maxf(maxf(c->lo.z - e.z, 0), e.z - c->hi.z);
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

static void call(const Cell* c, int s0, int s1, u32* tris, u32* draws) {
    u32 a = c->off[s0], b = c->off[s1 + 1];
    if (b <= a) return;
    u32 t = 0;
    for (int s = s0; s <= s1; s++) t += c->tris[s];
    if (!t) return;
    GX_CallDispList(c->dl + a, b - a);
    gfx_count(t, 1);
    *tris += t;
    *draws += 1;
}

// tex: card texels where vertex alpha is 0, solid vertex color where it is 255; then x vertex color
static void set_tev(bool tex) {
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    if (tex) {
        GX_SetNumTexGens(1);
        GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
        tex_bind(&s_atlas, GX_TEXMAP0);
        GX_SetNumTevStages(2);
        GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
        GX_SetTevKAlphaSel(GX_TEVSTAGE0, GX_TEV_KASEL_1);
        GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_TEXC, GX_CC_ONE, GX_CC_RASA, GX_CC_ZERO);
        GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_TEXA, GX_CA_KONST, GX_CA_RASA, GX_CA_ZERO);
        GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
        GX_SetTevSwapMode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
        GX_SetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_CPREV, GX_CC_RASC, GX_CC_ZERO);
        GX_SetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
        GX_SetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        GX_SetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        return;
    }
    GX_SetNumTexGens(0);
    GX_SetNumTevStages(1);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_RASC);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
    GX_SetTevKAlphaSel(GX_TEVSTAGE0, GX_TEV_KASEL_1);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

static void bind_cell(const Cell* c, bool tex) {
    Mtx m;
    guMtxTrans(m, c->org.x, c->org.y, c->org.z);
    wr_load_model(m);
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_CLR0, GX_INDEX16);
    if (tex) GX_SetVtxDesc(GX_VA_TEX0, GX_INDEX16);
    GX_SetArray(GX_VA_POS, c->pos, 6);
    GX_SetArray(GX_VA_CLR0, c->clr, 4);
    if (tex) GX_SetArray(GX_VA_TEX0, c->uv, 2);
}

void world_draw_clutter(void) {
    s_last_tris = s_last_draws = 0;
    if (!s_ready || gfx_in_shadow_pass()) return;
    wr_begin_view();
    int det = world_detail();
    static const u32 TRI_CAP[3] = {6000, 3000, 1200};
    static const float DSCALE[3] = {1.0f, 0.72f, 0.5f};
    const u32 tri_cap = TRI_CAP[det], draw_cap = 40;
    const float ds = DSCALE[det];
    V3 e = wr_eye();
    static Vis vis[CN * CN];
    int nvis = 0;
    for (int i = 0; i < CN * CN; i++) {
        Cell* c = &s_cell[i];
        if (!c->nv) continue;
        float d = cell_dist(c, e);
        if (d > 80 * ds) continue;
        V3 ctr = v3_scale(v3_add(c->lo, c->hi), 0.5f);
        if (!wr_visible(ctr, c->rad)) continue;
        u8 mx = d < 9 * ds ? 4 : d < 17 * ds ? 3 : d < 30 * ds ? 2 : d < 42 * ds ? 1 : 0;
        if (mx == 0 && !c->tris[S_FAR]) continue;
        if (mx > 0 && !lvl_tris(c, mx)) mx = 0;
        int k = nvis++;
        while (k > 0 && vis[k - 1].d > d) { vis[k] = vis[k - 1]; k--; }
        vis[k] = (Vis){i, d, 0, mx};
    }
    // coverage first (everyone's cheapest level), then upgrade the nearest cells while it fits
    u32 tris = 0, draws = 0;
    for (int k = 0; k < nvis; k++) {
        Cell* c = &s_cell[vis[k].cell];
        int l = vis[k].max >= 1 ? 1 : 0;
        if (l == 1 && !c->tris[S_T0]) l = vis[k].max >= 2 ? 2 : 0;
        u32 t = lvl_tris(c, l), d = lvl_draws(c, l);
        if (tris + t > tri_cap || draws + d > draw_cap) { vis[k].lvl = 255; continue; }
        vis[k].lvl = (u8)l;
        tris += t; draws += d;
    }
    for (int k = 0; k < nvis; k++) {
        if (vis[k].lvl == 255) continue;
        Cell* c = &s_cell[vis[k].cell];
        int cur = vis[k].lvl;
        for (int l = vis[k].max; l > cur; l--) {
            u32 t = lvl_tris(c, l) - lvl_tris(c, cur), d = lvl_draws(c, l) - lvl_draws(c, cur);
            if (lvl_tris(c, l) < lvl_tris(c, cur)) continue;
            if (tris + t <= tri_cap && draws + d <= draw_cap) { tris += t; draws += d; vis[k].lvl = (u8)l; break; }
        }
    }
    GX_SetVtxAttrFmt(VFMT, GX_VA_POS, GX_POS_XYZ, GX_S16, POS_FRAC);
    GX_SetVtxAttrFmt(VFMT, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetVtxAttrFmt(VFMT, GX_VA_TEX0, GX_TEX_ST, GX_U8, 8);
    GX_InvVtxCache();
    gfx_blend(BLEND_OFF);
    gfx_depth(true, true);
    u32 dt = 0, dd = 0;
    // a time change rebakes the island's shadows over a few frames; relight against the finished map
    bool settled = world_time_settled();
    // far stand-ins: solid only
    gfx_cull(GX_CULL_BACK);
    set_tev(false);
    for (int k = 0; k < nvis; k++) {
        if (vis[k].lvl != 0) continue;
        Cell* c = &s_cell[vis[k].cell];
        if (settled && c->lit != (s8)world_time()) relight(c);
        bind_cell(c, false);
        call(c, S_FAR, S_FAR, &dt, &dd);
    }
    // near: stones, shells, wood and the cutout cards in one draw per cell
    gfx_cull(GX_CULL_NONE);
    gfx_alpha_cutout(true);
    set_tev(true);
    for (int k = 0; k < nvis; k++) {
        int l = vis[k].lvl;
        if (l == 255 || l == 0) continue;
        Cell* c = &s_cell[vis[k].cell];
        if (settled && c->lit != (s8)world_time()) relight(c);
        bind_cell(c, true);
        call(c, S_T0, S_T0 + l - 1, &dt, &dd);
    }
    gfx_alpha_cutout(false);
    // contact shadows multiply the ground; no depth write, no fog
    gfx_blend(BLEND_MUL);
    gfx_depth(true, false);
    gfx_fog_off();
    set_tev(false);
    for (int k = 0; k < nvis; k++) {
        int l = vis[k].lvl;
        if (l == 255 || l < 3) continue;
        Cell* c = &s_cell[vis[k].cell];
        bind_cell(c, false);
        call(c, S_DEC, S_DEC, &dt, &dd);
    }
    gfx_blend(BLEND_OFF);
    gfx_depth(true, true);
    gfx_cull(GX_CULL_BACK);
    wr_fog_restore();
    s_last_tris = dt;
    s_last_draws = dd;
}

// ---------------------------------------------------------------- lab scene (mode=clutter)

// mode 0 absolute, 1 heights above the ground under eye and target, 2 seek: walk from the eye toward
// the target until the sand is wet and look down at that edge from close by
// mode 3: frame the densest cell of the named placement step from eye.x metres away, eye.y up
typedef struct { const char* name; V3 eye, target; float fov; u8 mode; s8 time, det; const char* anchor; } LabView;

static const LabView LAB[] = {
    {"south_map", {20, 90, 30}, {20, 0, 30}, 40, 0, -1, 0},
    {"tide_ground", {23.5f, 0.55f, 31.0f}, {34, 0.1f, 31.8f}, 52, 1, -1, 0},
    {"pebbles_close", {25, 0, 33.5f}, {27, 0, 27}, 55, 2, -1, 0},
    {"beach_mid", {31, 3.5f, 24}, {30, 0.3f, 32}, 50, 1, -1, 0},
    {"beach_aerial", {40, 30, 72}, {40, 0, 45}, 50, 0, -1, 0},
    {"bay_shore", {21, 1.1f, 28.0f}, {33, 0.3f, 31.5f}, 52, 1, -1, 0},
    {"under_palms", {27, 1.5f, 36.5f}, {32, 0.2f, 32.5f}, 55, 1, -1, 0},
    {"spot_edge", {-7, 1.2f, 42}, {6, 0.2f, 40.5f}, 52, 1, -1, 0},
    {"meadow", {4.5f, 1.5f, 0}, {0, 0, 0}, 52, 3, -1, 0, "meadow"},
    {"grass_close", {1.6f, 0.65f, 0}, {0, 0, 0}, 55, 3, -1, 0, "meadow"},
    {"flowers", {3.0f, 1.2f, 0}, {0, 0, 0}, 52, 3, -1, 0, "flowers"},
    {"ferns", {3.2f, 1.3f, 0}, {0, 0, 0}, 52, 3, -1, 0, "ferns"},
    {"reeds", {4.5f, 1.5f, 0}, {0, 0, 0}, 52, 3, -1, 0, "reeds"},
    {"path_edge", {5.5f, 2.0f, 0}, {0, 0, 0}, 52, 3, -1, 0, "edging"},
    {"stones", {4.5f, 1.7f, 0}, {0, 0, 0}, 52, 3, -1, 0, "families"},
    {"plaza_edge", {-42.6f, 1.7f, -2.9f}, {-48.1f, 0.3f, -13.6f}, 52, 1, -1, 0},
    {"pier_head", {51, 1.4f, 43}, {56, 0.4f, 40}, 52, 1, -1, 0},
    {"meadow_aerial", {20, 13, 0}, {0, 0, 0}, 50, 3, -1, 0, "meadow"},
    {"spot_edge", {-7, 1.2f, 42}, {6, 0.2f, 40.5f}, 52, 1, TIME_NIGHT, 0},
    {"meadow", {4.5f, 1.5f, 0}, {0, 0, 0}, 52, 3, TIME_MORNING, 0, "meadow"},
    {"bay_shore", {21, 1.1f, 28.0f}, {33, 0.3f, 31.5f}, 52, 1, TIME_SUNSET, 0},
    {"beach_mid_d1", {31, 3.5f, 24}, {30, 0.3f, 32}, 50, 1, TIME_DAY, 1},
    {"spot_edge_d2", {-7, 1.2f, 42}, {6, 0.2f, 40.5f}, 52, 1, TIME_DAY, 2},
};
#define NLAB ARRAY_LEN(LAB)
static const char* TNAME[TIME_COUNT] = {"morning", "day", "golden", "sunset", "night"};
static u8 s_run_v[64], s_run_t[64];
static int s_nrun, s_ri, s_lp;

static void check_surface_guess(void) {
    float worst_s = 0, worst_r = 0, sum = 0;
    int n = 0;
    for (int k = 0; k < 400; k++) {
        float x = WT_X0 + 4 + (k % 20) * 8.1f, z = WT_X0 + 4 + (k / 20) * 8.1f, y = wt_height(x, z);
        if (y < 0.05f) continue;
        float e = 0.9f;
        V3 nn = nrm(v3(wt_height(x - e, z) - wt_height(x + e, z), 2 * e, wt_height(x, z - e) - wt_height(x, z + e)));
        float gs, gr, gd, gro, ts, tr;
        surface_guess(x, y, z, nn, wt_trail_dist(x, z), wt_road_dist(x, z), &gs, &gr, &gd, &gro);
        wt_material(x, z, &ts, &tr);
        worst_s = maxf(worst_s, fabsf(gs - ts));
        worst_r = maxf(worst_r, fabsf(gr - tr));
        sum += fabsf(gs - ts);
        n++;
    }
    test_log("clutter: surface guess vs wt_material over %d land samples: sand worst %.3f mean %.3f, rock worst %.3f", n, worst_s,
             n ? sum / n : 0.0f, worst_r);
}

static void lab_enter(void) {
    check_surface_guess();
    s_nrun = 0;
    static const int MAIN_T[2] = {TIME_DAY, TIME_GOLDEN};
    for (int t = 0; t < 2; t++)
        for (int v = 0; v < (int)NLAB; v++)
            if (LAB[v].time < 0) { s_run_v[s_nrun] = (u8)v; s_run_t[s_nrun++] = (u8)MAIN_T[t]; }
    for (int v = 0; v < (int)NLAB; v++)
        if (LAB[v].time >= 0) { s_run_v[s_nrun] = (u8)v; s_run_t[s_nrun++] = (u8)LAB[v].time; }
    s_ri = s_lp = 0;
    world_set_detail(LAB[s_run_v[0]].det);
    world_set_time_now(s_run_t[0]);
}

static void lab_camera(const LabView* v, Camera* c) {
    *c = (Camera){v->eye, v->target, {0, 1, 0}, v->fov, 0.1f, 600};
    if (v->mode == 1) {
        c->eye.y += maxf(world_island_height(c->eye.x, c->eye.z), 0.3f);
        c->target.y += maxf(world_island_height(c->target.x, c->target.z), 0.0f);
    } else if (v->mode == 2) {
        V3 d = v3_sub(v->target, v->eye);
        d.y = 0;
        d = nrm(d);
        V3 p = v->eye;
        for (int k = 0; k < 200 && world_island_height(p.x, p.z) > 0.3f; k++) p = v3_add(p, v3_scale(d, 0.1f));
        V3 e = v3_sub(p, v3_scale(d, 2.2f));
        c->eye = v3(e.x, world_island_height(e.x, e.z) + 0.75f, e.z);
        V3 t = v3_sub(p, v3_scale(d, 0.4f));
        c->target = v3(t.x, world_island_height(t.x, t.z), t.z);
    }
    if (v->mode == 3) {
        int st = 0;
        while (st < (int)NSTEPS && strcmp(STEPS[st].name, v->anchor)) st++;
        float ax = s_apos[st][0], az = s_apos[st][1], ag = world_island_height(ax, az), best = -1e9f;
        c->target = v3(ax, ag + 0.15f, az);
        c->eye = v3(ax + v->eye.x, ag + v->eye.y, az);
        for (int k = 0; k < 24; k++) {
            float a = TAU_F * k / 24, ex = ax + sinf(a) * v->eye.x, ez = az + cosf(a) * v->eye.x, eg = world_island_height(ex, ez);
            if (eg < 0.15f) continue;
            float ey = eg + v->eye.y;
            bool clear = true;
            for (int q = 1; q < 10 && clear; q++) {
                float t = q / 10.0f, x = lerpf(ex, ax, t), z = lerpf(ez, az, t);
                clear = world_island_height(x, z) < lerpf(ey, ag + 0.15f, t) - 0.08f;
            }
            for (int q = 0; q < s_nbld && clear; q++) clear = !within(ex, ez, v3(s_bld[q][0], 0, s_bld[q][1]), s_bld[q][2] + 1);
            for (int q = 0; q < s_nocc && clear; q++) clear = !within(ex, ez, v3(s_occ[q].x, 0, s_occ[q].z), s_occ[q].r + 0.6f);
            for (int q = 0; q < ARRAY_LEN(KEEP) && clear; q++) clear = !within(ex, ez, v3(KEEP[q][0], 0, KEEP[q][1]), KEEP[q][2]);
            // level ground with a little downhill view reads best
            float score = clear ? -fabsf(eg - ag - 0.3f) : -100 - fabsf(eg - ag);
            if (score > best) { best = score; c->eye = v3(ex, ey, ez); }
        }
    }
    if (c->eye.y > 60) c->up = v3(0, 0, -1);
}

static void lab_draw(void) {
    const LabView* v = &LAB[s_run_v[s_ri]];
    Camera c;
    lab_camera(v, &c);
    gfx_camera(&c);
    world_draw_sky();
    world_draw_island();
    u32 ct, cd;
    world_clutter_stats(&ct, &cd);
    world_draw_sea(0);
    if (!test_active()) return;
    if (s_lp == 3) {
        char n[64];
        snprintf(n, sizeof n, "%s_%s", TNAME[s_run_t[s_ri]], v->name);
        test_shot(n);
        test_log("clutter view %s/%s det %d: clutter tris=%u draws=%u", TNAME[s_run_t[s_ri]], v->name, v->det, (unsigned)ct, (unsigned)cd);
    } else if (s_lp == 4) {
        s_lp = -1;
        if (++s_ri >= s_nrun) {
            world_set_detail(0);
            for (int k = 0; k < (int)NSTEPS; k++)
                if (s_abest[k]) test_log("  anchor %s (%.1f, %.1f) x%u", STEPS[k].name, s_apos[k][0], s_apos[k][1], (unsigned)s_abest[k]);
            test_log("clutter lab done, kept %u KB", (unsigned)(s_bytes / 1024));
            test_finish(true, NULL);
            return;
        }
        world_set_detail(LAB[s_run_v[s_ri]].det);
        if (s_run_t[s_ri] != s_run_t[s_ri - 1]) {
            test_exempt_frame();
            world_set_time_now(s_run_t[s_ri]);
        }
    }
    s_lp++;
}

const Scene scene_clutter_lab = {"clutter_lab", lab_enter, NULL, lab_draw, NULL};
