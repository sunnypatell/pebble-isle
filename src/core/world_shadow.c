// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "world_internal.h"
#include "test.h"
#include <malloc.h>
#include <stdlib.h>
#include <ogc/lwp_watchdog.h>

// island-wide sun shadows, rebaked when the time of day changes:
//  - a 512x512 I8 map over the terrain grid (33 cm a texel): soft terrain self-shadowing plus
//    every caster's projected shadow, multiplied into the terrain in tev
//  - "sites" for props and buildings: a few rays per site against the same casters (its own
//    excluded) at three heights, so a palm in a villa's shadow darkens up to the roof line only

#define SM_N 512
#define SM_EXT (-2.0f * WT_X0)
#define SM_CELL (SM_EXT / SM_N)
#define GV (WT_N + 1)
#define OCC_CELL 8.0f
#define OCC_N 22
#define MAX_SITES 1024
#define MAX_CASTERS 1400
#define CAST_TOP 30.0f            // nothing casts above this height

typedef struct { float x, z, base, h; u8 s[3], face; } Site;

static Texture s_sm;
static u8* s_tvis[TIME_COUNT];   // terrain-only soft sun visibility on the height grid
static u8 s_face[GV * GV];       // how far the ground there is turned to the sun
static u8 s_level[GV * GV];      // 1 on slopes a shadow can lie on .. 0 on walls, where the flat map would smear it upward
static WCaster s_cast[MAX_CASTERS];
static int s_ncast;
static u16* s_cell[OCC_N * OCC_N];
static u16 s_cnt[OCC_N * OCC_N];
static u32 s_stamp[MAX_CASTERS], s_stamp_now;
static Site s_site[MAX_SITES];
static int s_nsite;
static int s_tv_t, s_tv_row;
static bool s_baked;

static V3 sun_to(void) {
    V3 L = v3_scale(v3_norm(g_wp.sun_dir), -1);
    return L;
}

// ---------------------------------------------------------------- sites and casters

int wsm_site(float x, float z, float base, float h) {
    if (s_nsite >= MAX_SITES) return 0xffff;
    s_site[s_nsite] = (Site){x, z, base, maxf(h, 0.2f), {255, 255, 255}, 255};
    return s_nsite++;
}

static int occ_cell(float x, float z) {
    int cx = (int)((x - WT_X0 - 8) / OCC_CELL), cz = (int)((z - WT_X0 - 8) / OCC_CELL);
    if (cx < 0 || cz < 0 || cx >= OCC_N || cz >= OCC_N) return -1;
    return cz * OCC_N + cx;
}

static float cast_reach(const WCaster* c) {
    return c->kind == WC_BOX ? sqrtf(c->hx * c->hx + c->hz * c->hz) : c->r;
}

void wsm_casters(const WCaster* c, int n) {
    if (n > MAX_CASTERS) n = MAX_CASTERS;
    memcpy(s_cast, c, sizeof(WCaster) * n);
    s_ncast = n;
    // each caster is listed in every lookup cell its footprint touches
    memset(s_cnt, 0, sizeof s_cnt);
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 1)
            for (int k = 0; k < OCC_N * OCC_N; k++) {
                free(s_cell[k]);
                s_cell[k] = s_cnt[k] ? pi_alloc(sizeof(u16) * s_cnt[k], 8, "island shade") : NULL;
                s_cnt[k] = 0;
            }
        for (int i = 0; i < n; i++) {
            const WCaster* o = &s_cast[i];
            float r = cast_reach(o);
            for (float dz = -r; dz <= r + 0.01f; dz += OCC_CELL * 0.5f)
                for (float dx = -r; dx <= r + 0.01f; dx += OCC_CELL * 0.5f) {
                    int k = occ_cell(o->c.x + dx, o->c.z + dz);
                    if (k < 0) continue;
                    bool dup = false;
                    if (pass == 1)
                        for (int q = 0; q < s_cnt[k]; q++) dup |= s_cell[k][q] == i;
                    if (dup) continue;
                    if (pass == 1) s_cell[k][s_cnt[k]] = (u16)i;
                    s_cnt[k]++;
                }
        }
    }
}

// ---------------------------------------------------------------- ray tests

static bool hit_caster(const WCaster* o, V3 p, V3 L) {
    const float eps = 0.05f;
    if (o->kind == WC_ELLIPSOID) {
        float sy = o->r / maxf(o->ry, 0.01f);
        V3 q = v3(p.x - o->c.x, (p.y - o->c.y) * sy, p.z - o->c.z), d = v3(L.x, L.y * sy, L.z);
        float a = v3_dot(d, d), b = 2 * v3_dot(q, d), cc = v3_dot(q, q) - o->r * o->r, disc = b * b - 4 * a * cc;
        return disc > 0 && (-b + sqrtf(disc)) / (2 * a) > eps;
    }
    if (o->kind == WC_CYLINDER) {
        float qx = p.x - o->c.x, qz = p.z - o->c.z, a = L.x * L.x + L.z * L.z;
        if (a < 1e-6f) return qx * qx + qz * qz < o->r * o->r && o->y1 > p.y;
        float b = 2 * (qx * L.x + qz * L.z), cc = qx * qx + qz * qz - o->r * o->r, disc = b * b - 4 * a * cc;
        if (disc <= 0) return false;
        float s = sqrtf(disc), t0 = maxf((-b - s) / (2 * a), eps), t1 = (-b + s) / (2 * a);
        if (t1 < t0) return false;
        return p.y + L.y * t0 < o->y1 && p.y + L.y * t1 > o->y0;
    }
    // oriented box: slabs in the box's frame
    float cs = cosf(o->yaw), sn = sinf(o->yaw);
    float dx = p.x - o->c.x, dz = p.z - o->c.z;
    float lp[3] = {dx * cs - dz * sn, p.y, dx * sn + dz * cs}, ld[3] = {L.x * cs - L.z * sn, L.y, L.x * sn + L.z * cs};
    float lo[3] = {-o->hx, o->y0, -o->hz}, hi[3] = {o->hx, o->y1, o->hz};
    float tmin = eps, tmax = 1e9f;
    for (int k = 0; k < 3; k++) {
        if (fabsf(ld[k]) < 1e-6f) {
            if (lp[k] < lo[k] || lp[k] > hi[k]) return false;
            continue;
        }
        float t0 = (lo[k] - lp[k]) / ld[k], t1 = (hi[k] - lp[k]) / ld[k];
        if (t0 > t1) { float t = t0; t0 = t1; t1 = t; }
        tmin = maxf(tmin, t0);
        tmax = minf(tmax, t1);
        if (tmin > tmax) return false;
    }
    return true;
}

// sun visibility through the casters, skipping those that belong to the site itself
static float casters_vis(V3 p, V3 L, int site) {
    if (L.y < 0.02f) return 1;
    float lh = sqrtf(L.x * L.x + L.z * L.z);
    float tmax = minf((CAST_TOP - p.y) / L.y, 60 / maxf(lh, 0.05f));
    float dt = lh > 0.01f ? (OCC_CELL * 0.45f) / lh : tmax + 1;
    float vis = 1;
    s_stamp_now++;
    for (float t = 0; t <= tmax + dt; t += dt) {
        float tt = minf(t, tmax);
        int k = occ_cell(p.x + L.x * tt, p.z + L.z * tt);
        if (k >= 0)
            for (int q = 0; q < s_cnt[k]; q++) {
                int i = s_cell[k][q];
                if (s_stamp[i] == s_stamp_now) continue;
                s_stamp[i] = s_stamp_now;
                const WCaster* o = &s_cast[i];
                if (o->site == site && site != 0xffff) continue;
                if (hit_caster(o, p, L)) vis *= 1 - o->op;
            }
        if (t >= tmax) break;
    }
    return vis;
}

// the highest ground in each block of cells: a ray that clears it by enough needs no closer look
#define HB 6
#define HBN ((WT_N + HB - 1) / HB)
static float s_high[HBN * HBN];
static void high_blocks(void) {
    for (int b = 0; b < HBN * HBN; b++) {
        int i0 = b % HBN * HB, j0 = b / HBN * HB;
        float h = -1e9f;
        for (int j = j0; j <= j0 + HB; j++)
            for (int i = i0; i <= i0 + HB; i++) h = maxf(h, wt_grid(i, j));
        s_high[b] = h + 0.001f;
    }
}

// soft terrain visibility: the closest the sun ray passes over the ground, relative to distance
#define SEABED_TOP (-1.6f)   // past the grid's edge the ground is all seabed, and no higher than this
static float terrain_vis(V3 p, V3 L) {
    if (L.y < 0.02f) return 0;
    float res = 1, t = 0.8f;
    for (int k = 0; k < 44 && t < 170; k++) {
        V3 q = v3_add(p, v3_scale(L, t));
        if (q.y > 48) break;
        float gx = (q.x - WT_X0) * (1.0f / (WT_CELL * HB)), gz = (q.z - WT_X0) * (1.0f / (WT_CELL * HB));
        bool in = gx > 0.01f && gz > 0.01f && gx < HBN - 0.01f && gz < HBN - 0.01f;
        if ((q.y - (in ? s_high[(int)gz * HBN + (int)gx] : SEABED_TOP)) * 7 < t * res) {
            float d = q.y - wt_height(q.x, q.z);
            if (d < 0) return 0;
            res = minf(res, 7.0f * d / t);
        }
        t += 0.8f + t * 0.09f;
    }
    return smoothstep(0, 1, res);
}

// ---------------------------------------------------------------- terrain visibility (init, sliced)

void wsm_init(void) {
    u32 sz = SM_N * SM_N;
    s_sm.data = pi_alloc(sz, 32, "island shade");
    memset(s_sm.data, 255, sz);
    s_sm.size = sz;
    s_sm.w = s_sm.h = SM_N;
    s_sm.fmt = GX_TF_I8;
    DCFlushRange(s_sm.data, sz);
    GX_InitTexObj(&s_sm.obj, s_sm.data, SM_N, SM_N, GX_TF_I8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObjLOD(&s_sm.obj, GX_LINEAR, GX_LINEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    for (int t = 0; t < TIME_COUNT; t++) s_tvis[t] = pi_alloc(GV * GV, 8, "island shade");
    s_tv_t = s_tv_row = 0;
}

bool wsm_terrain_step(void) {
    if (s_tv_t >= TIME_COUNT) return true;
    u64 t0 = gettime();
    if (!s_tv_t && !s_tv_row) high_blocks();
    while (s_tv_t < TIME_COUNT) {
        V3 L = v3_scale(v3_norm(world_palette(s_tv_t)->sun_dir), -1);
        u8* out = s_tvis[s_tv_t];
        int j = s_tv_row;
        for (int i = 0; i < GV; i++) {
            if (!s_tv_t) s_level[j * GV + i] = (u8)(smoothstep(0.45f, 0.72f, wt_grid_normal(i, j).y) * 255);
            float y = wt_grid(i, j);
            out[j * GV + i] = y < -1.2f ? 255 : (u8)(terrain_vis(v3(WT_X0 + i * WT_CELL, y + 0.25f, WT_X0 + j * WT_CELL), L) * 255);
        }
        if (++s_tv_row >= GV) { s_tv_row = 0; s_tv_t++; }
        if (ticks_to_microsecs(gettime() - t0) > 2500) break;
    }
    return s_tv_t >= TIME_COUNT;
}

// ---------------------------------------------------------------- map composition

static inline int sm_tile(int x, int y) { return ((y >> 2) * (SM_N >> 3) + (x >> 3)) * 32 + ((y & 3) << 3) + (x & 7); }

// grid -> map upsampling: texel i sits between grid columns s_ui[i] and +1, s_uf[i]/256 along
static u16 s_ui[SM_N];
static u16 s_uf[SM_N];
static void upsample_tables(void) {
    for (int i = 0; i < SM_N; i++) {
        float g = clampf(((i + 0.5f) * SM_CELL) / WT_CELL, 0, WT_N - 0.001f);
        s_ui[i] = (u16)g;
        s_uf[i] = (u16)((g - (int)g) * 256);
    }
}

static float grid_vis(const u8* g, float x, float z) {
    float gx = clampf((x - WT_X0) / WT_CELL, 0, WT_N - 0.001f), gz = clampf((z - WT_X0) / WT_CELL, 0, WT_N - 0.001f);
    int i = (int)gx, j = (int)gz;
    float fx = gx - i, fz = gz - j;
    float a = lerpf(g[j * GV + i], g[j * GV + i + 1], fx), b = lerpf(g[(j + 1) * GV + i], g[(j + 1) * GV + i + 1], fx);
    return lerpf(a, b, fz) * (1.0f / 255);
}

// one map row of a grid, bilinear: blend two grid rows, then walk the columns
static void upsample_row(const u8* g, int j, u8* out) {
    static u32 col[GV];
    int r = s_ui[j], fz = s_uf[j];
    const u8* a = g + r * GV;
    const u8* b = a + GV;
    for (int i = 0; i < GV; i++) col[i] = (u32)(a[i] * (256 - fz) + b[i] * fz);
    for (int i = 0; i < SM_N; i++) {
        int c = s_ui[i], fx = s_uf[i];
        out[i] = (u8)((col[c] * (256 - fx) + col[c + 1] * fx) >> 16);
    }
}

// splats draw only map rows inside this window, so one big shadow can be spread over slices;
// the full row span of the last splat is kept for the caller
static int s_win_lo = 0, s_win_hi = SM_N - 1, s_full_j0, s_full_j1;

static void texel_range(float x0, float z0, float x1, float z1, int* i0, int* j0, int* i1, int* j1) {
    *i0 = clampi((int)((x0 - WT_X0) / SM_CELL), 0, SM_N - 1);
    *i1 = clampi((int)((x1 - WT_X0) / SM_CELL) + 1, 0, SM_N - 1);
    *j0 = clampi((int)((z0 - WT_X0) / SM_CELL), 0, SM_N - 1);
    *j1 = clampi((int)((z1 - WT_X0) / SM_CELL) + 1, 0, SM_N - 1);
    s_full_j0 = *j0;
    s_full_j1 = *j1;
    if (*j0 < s_win_lo) *j0 = s_win_lo;
    if (*j1 > s_win_hi) *j1 = s_win_hi;
}

// shade is laid out on level ground at the caster's foot: where the ground rises, the sun's ray meets it sooner
static struct { bool on; float g, lx, lz, x, z, ax, az, r; } s_rise;

static void rise_from(const WCaster* o, float g, float lx, float lz, float ax, float az, float len) {
    float r = cast_reach(o);
    s_rise.g = g; s_rise.lx = lx; s_rise.lz = lz; s_rise.x = o->c.x; s_rise.z = o->c.z; s_rise.ax = ax; s_rise.az = az; s_rise.r = r;
    s_rise.on = false;
    for (int k = 0; k < 9 && !s_rise.on; k++) {
        float u = (len + r) * 0.5f * (k / 3), v = r * (k % 3 - 1);
        s_rise.on = wt_height(o->c.x + ax * u - az * v, o->c.z + az * u + ax * v) > g + 0.3f;
    }
}

static inline bool shade_at(int i, int j, float* x, float* z, float* op) {
    *x = WT_X0 + (i + 0.5f) * SM_CELL;
    *z = WT_X0 + (j + 0.5f) * SM_CELL;
    if (!s_rise.on) return true;
    float y = wt_height(*x, *z) - s_rise.g;
    *op *= grid_vis(s_level, *x, *z);
    if (y <= 0) return true;
    // higher ground on the sunny side is never behind the caster
    if ((*x - s_rise.x) * s_rise.ax + (*z - s_rise.z) * s_rise.az < -s_rise.r) return false;
    *x += s_rise.lx * y;
    *z += s_rise.lz * y;
    return true;
}

static inline void put(u8* buf, int i, int j, float cov, float op) {
    if (cov <= 0.003f) return;
    u8 v = (u8)(255 * (1 - op * minf(cov, 1)));
    u8* p = &buf[j * SM_N + i];
    if (v < *p) *p = v;
}

// texels already darker than this caster can make need no work
static inline bool covered(const u8* buf, int i, int j, float op) { return buf[j * SM_N + i] <= (u8)(255 * (1 - op)); }

static void splat_ellipse(u8* buf, float cx, float cz, float ax, float az, float a, float b, float w, float op) {
    float R = maxf(a, b) + w;
    int i0, j0, i1, j1;
    texel_range(cx - R, cz - R, cx + R, cz + R, &i0, &j0, &i1, &j1);
    float mr = minf(a, b), qo = 1 + w / mr, qi = maxf(1 - w / mr, 0);
    qo *= qo; qi *= qi;
    for (int j = j0; j <= j1; j++)
        for (int i = i0; i <= i1; i++) {
            float dx, dz, k = op;
            if (covered(buf, i, j, op) || !shade_at(i, j, &dx, &dz, &k)) continue;
            dx -= cx; dz -= cz;
            float u = (dx * ax + dz * az) / a, v = (dz * ax - dx * az) / b, q2 = u * u + v * v;
            if (q2 >= qo) continue;
            put(buf, i, j, q2 <= qi ? 1 : smoothstep(w, -w, (sqrtf(q2) - 1) * mr), k);
        }
}

static void splat_stadium(u8* buf, float x0, float z0, float x1, float z1, float r, float w0, float w1, float op) {
    float R = r + maxf(w0, w1);
    int i0, j0, i1, j1;
    texel_range(minf(x0, x1) - R, minf(z0, z1) - R, maxf(x0, x1) + R, maxf(z0, z1) + R, &i0, &j0, &i1, &j1);
    float ex = x1 - x0, ez = z1 - z0, ll = maxf(ex * ex + ez * ez, 1e-6f);
    for (int j = j0; j <= j1; j++)
        for (int i = i0; i <= i1; i++) {
            float px, pz, k = op;
            if (covered(buf, i, j, op) || !shade_at(i, j, &px, &pz, &k)) continue;
            px -= x0; pz -= z0;
            float t = saturate((px * ex + pz * ez) / ll);
            float dx = px - ex * t, dz = pz - ez * t, w = lerpf(w0, w1, t), d2 = dx * dx + dz * dz;
            if (d2 >= (r + w) * (r + w)) continue;
            put(buf, i, j, smoothstep(w, -w, sqrtf(d2) - r), k);
        }
}

// soft convex polygon, signed distance from its edge lines (either winding)
static void splat_poly(u8* buf, const float* px, const float* pz, int n, float w, float op) {
    float x0 = 1e9f, z0 = 1e9f, x1 = -1e9f, z1 = -1e9f, nx[16], nz[16], nd[16], area = 0;
    for (int k = 0; k < n; k++) area += px[k] * pz[(k + 1) % n] - px[(k + 1) % n] * pz[k];
    float sg = area > 0 ? 1.0f : -1.0f;
    for (int k = 0; k < n; k++) {
        x0 = minf(x0, px[k]); x1 = maxf(x1, px[k]); z0 = minf(z0, pz[k]); z1 = maxf(z1, pz[k]);
        int q = (k + 1) % n;
        float ex = px[q] - px[k], ez = pz[q] - pz[k], l = sqrtf(ex * ex + ez * ez);
        if (l < 1e-5f) { nx[k] = nz[k] = 0; nd[k] = -1e9f; continue; }
        nx[k] = sg * ez / l; nz[k] = -sg * ex / l;
        nd[k] = nx[k] * px[k] + nz[k] * pz[k];
    }
    int i0, j0, i1, j1;
    texel_range(x0 - w, z0 - w, x1 + w, z1 + w, &i0, &j0, &i1, &j1);
    for (int j = j0; j <= j1; j++)
        for (int i = i0; i <= i1; i++) {
            float x, z, k = op, sd = -1e9f;
            if (covered(buf, i, j, op) || !shade_at(i, j, &x, &z, &k)) continue;
            for (int e = 0; e < n && sd < w; e++) sd = maxf(sd, nx[e] * x + nz[e] * z - nd[e]);
            if (sd >= w) continue;
            put(buf, i, j, smoothstep(w, -w, sd), k);
        }
}

// convex hull of a few points (gift wrapping)
static int hull(const float* x, const float* z, int n, float* hx, float* hz) {
    int start = 0;
    for (int k = 1; k < n; k++)
        if (x[k] < x[start] || (x[k] == x[start] && z[k] < z[start])) start = k;
    int cur = start, m = 0;
    do {
        hx[m] = x[cur]; hz[m] = z[cur]; m++;
        int nxt = (cur + 1) % n;
        for (int k = 0; k < n; k++) {
            float cr = (x[nxt] - x[cur]) * (z[k] - z[cur]) - (z[nxt] - z[cur]) * (x[k] - x[cur]);
            if (cr < 0) nxt = k;
        }
        cur = nxt;
    } while (cur != start && m < 16);
    return m;
}

static void splat_caster(u8* buf, const WCaster* o, V3 L, float ly) {
    float g = wt_height(o->c.x, o->c.z);
    float lx = -L.x / ly, lz = -L.z / ly, lh = sqrtf(lx * lx + lz * lz);
    float ax = lh > 1e-4f ? lx / lh : 1, az = lh > 1e-4f ? lz / lh : 0;
    if (o->kind == WC_ELLIPSOID) {
        float h = o->c.y - g;
        if (h < -o->ry) return;
        rise_from(o, g, lx, lz, ax, az, lh * (h + o->ry));
        float a = sqrtf(o->r * o->r + o->ry * o->ry * lh * lh);
        float w = clampf(0.05f + 0.01f * maxf(h, 0) / ly, SM_CELL, 0.5f);
        splat_ellipse(buf, o->c.x + lx * maxf(h, 0), o->c.z + lz * maxf(h, 0), ax, az, a, o->r, w, o->op);
    } else if (o->kind == WC_CYLINDER) {
        float y0 = maxf(o->y0, g), y1 = o->y1;
        if (y1 <= y0) return;
        rise_from(o, g, lx, lz, ax, az, lh * (y1 - g));
        float w1 = clampf(0.05f + 0.01f * (y1 - g) / ly, SM_CELL, 0.5f);
        // thin poles and trunks throw a lighter line than their opacity says: sun wraps round them
        float op = o->op * minf(1, (o->r + 0.12f) / 0.45f);
        splat_stadium(buf, o->c.x + lx * (y0 - g), o->c.z + lz * (y0 - g), o->c.x + lx * (y1 - g), o->c.z + lz * (y1 - g), o->r, SM_CELL * 0.8f, w1, op);
    } else {
        float y0 = maxf(o->y0, g), y1 = o->y1;
        if (y1 <= y0) return;
        rise_from(o, g, lx, lz, ax, az, lh * (y1 - g));
        float cs = cosf(o->yaw), sn = sinf(o->yaw), px[8], pz[8], hx[16], hz[16];
        static const float SX[4] = {-1, 1, 1, -1}, SZ[4] = {-1, -1, 1, 1};
        for (int k = 0; k < 4; k++) {
            float lxk = SX[k] * o->hx, lzk = SZ[k] * o->hz;
            float wx = o->c.x + lxk * cs + lzk * sn, wz = o->c.z - lxk * sn + lzk * cs;
            px[k] = wx + lx * (y0 - g); pz[k] = wz + lz * (y0 - g);
            px[k + 4] = wx + lx * (y1 - g); pz[k + 4] = wz + lz * (y1 - g);
        }
        int m = hull(px, pz, 8, hx, hz);
        float w = clampf(0.04f + 0.007f * (y1 - g) / ly, SM_CELL, 0.4f);
        splat_poly(buf, hx, hz, m, w, o->op);
    }
}

static struct {
    int stage, idx, pass, sub, subend;
    u8* buf;
    u64 t_start;
    float ms[5];
} s_bk;

// one slice of the bake: rows, casters or sites until about 2 ms have gone by
bool wsm_bake_step(void) {
    u64 t0 = gettime();
    int tm = world_time();
    V3 L = sun_to();
    float ly = maxf(L.y, 0.3f);
    const u8* tv = s_tvis[tm];
    static const float HK[3] = {0.12f, 0.55f, 1.0f};
    static u8 line[SM_N], prev[SM_N], cur[SM_N], wr[SM_N];
#define SLICE_DONE() (wr_ms_since(t0) > g_slice_ms)
    u64 ts = gettime();
    switch (s_bk.stage) {
        case 0:
            s_bk.t_start = gettime();
            if (!s_bk.buf) s_bk.buf = pi_alloc(SM_N * SM_N, 8, "island shade");
            if (!s_ui[SM_N - 1]) upsample_tables();
            memset(s_bk.ms, 0, sizeof s_bk.ms);
            s_bk.idx = 0;
            s_bk.stage = 1;
            // fall through
        case 1:
            // terrain self-shadowing, upsampled from the grid
            while (s_bk.idx < SM_N) {
                upsample_row(tv, s_bk.idx, &s_bk.buf[s_bk.idx * SM_N]);
                s_bk.idx++;
                if (SLICE_DONE()) break;
            }
            s_bk.ms[0] += wr_ms_since(ts);
            if (s_bk.idx < SM_N) return false;
            s_bk.stage = 2;
            s_bk.idx = 0;
            s_bk.sub = -1;
            return false;
        case 2:
            // each caster in bands of 24 map rows: first an empty window to learn its span
            while (s_bk.idx < s_ncast) {
                const WCaster* o = &s_cast[s_bk.idx];
                if (s_bk.sub < 0) {
                    s_win_lo = 1; s_win_hi = 0;
                    s_full_j0 = 1; s_full_j1 = 0;
                    splat_caster(s_bk.buf, o, L, ly);
                    s_bk.sub = s_full_j0;
                    s_bk.subend = s_full_j1;
                }
                if (s_bk.sub > s_bk.subend) { s_bk.idx++; s_bk.sub = -1; continue; }
                s_win_lo = s_bk.sub;
                s_win_hi = s_bk.sub + 23;
                splat_caster(s_bk.buf, o, L, ly);
                s_bk.sub += 24;
                if (SLICE_DONE()) break;
            }
            s_win_lo = 0;
            s_win_hi = SM_N - 1;
            s_bk.ms[1] += wr_ms_since(ts);
            if (s_bk.idx < s_ncast) return false;
            s_bk.stage = 3;
            s_bk.idx = 0;
            return false;
        case 3:
            // a 1-2-1 blur takes the hard pixel steps out of the edges: rows first
            while (s_bk.idx < SM_N) {
                u8* r = &s_bk.buf[s_bk.idx * SM_N];
                memcpy(line, r, SM_N);
                for (int i = 1; i < SM_N - 1; i++) r[i] = (u8)((line[i - 1] + 2 * line[i] + line[i + 1] + 2) >> 2);
                s_bk.idx++;
                if (SLICE_DONE()) break;
            }
            s_bk.ms[2] += wr_ms_since(ts);
            if (s_bk.idx < SM_N) return false;
            memcpy(prev, s_bk.buf, SM_N);
            s_bk.stage = 4;
            s_bk.idx = 1;
            return false;
        case 4:
            // then columns, walking down the rows with the previous original row kept aside
            while (s_bk.idx < SM_N - 1) {
                u8* r = &s_bk.buf[s_bk.idx * SM_N];
                const u8* nx = r + SM_N;
                memcpy(cur, r, SM_N);
                for (int i = 0; i < SM_N; i++) r[i] = (u8)((prev[i] + 2 * cur[i] + nx[i] + 2) >> 2);
                memcpy(prev, cur, SM_N);
                s_bk.idx++;
                if (SLICE_DONE()) break;
            }
            s_bk.ms[2] += wr_ms_since(ts);
            if (s_bk.idx < SM_N - 1) return false;
            // more passes soften the long low-sun shadows
            if (++s_bk.pass < (tm == TIME_GOLDEN || tm == TIME_SUNSET ? 3 : 2)) {
                s_bk.stage = 3;
                s_bk.idx = 0;
                return false;
            }
            s_bk.pass = 0;
            s_bk.stage = 7;
            s_bk.idx = 0;
            return false;
        case 7:
            // the vertex lighting already darkens slopes turned from the sun: only shadow what it
            // lights. a few grid rows at a time
            while (s_bk.idx < GV) {
                int j = s_bk.idx++;
                for (int i = 0; i < GV; i++) s_face[j * GV + i] = (u8)(smoothstep(-0.3f, 0.6f, v3_dot(wt_grid_normal(i, j), L)) * 255);
                if (SLICE_DONE()) break;
            }
            if (s_bk.idx < GV) return false;
            s_bk.stage = 5;
            s_bk.idx = 0;
            return false;
        case 5: {
            u8* px = s_sm.data;
            while (s_bk.idx < SM_N) {
                int j = s_bk.idx++;
                upsample_row(s_face, j, wr);
                const u8* row = &s_bk.buf[j * SM_N];
                // the outer ring stays lit so the clamped edge never smears a shadow over the sea
                bool edge = j == 0 || j == SM_N - 1;
                for (int i = 0; i < SM_N; i++) {
                    int v = edge || i == 0 || i == SM_N - 1 ? 255 : row[i];
                    px[sm_tile(i, j)] = (u8)(255 - ((wr[i] * (255 - v) + 127) / 255));
                }
                // a finished band of tiles goes out to memory now rather than in one big flush
                if ((j & 3) == 3) DCFlushRange(px + (j >> 2) * SM_N * 4, SM_N * 4);
                if (SLICE_DONE()) break;
            }
            s_bk.ms[3] += wr_ms_since(ts);
            if (s_bk.idx < SM_N) return false;
            free(s_bk.buf);
            s_bk.buf = NULL;
            GX_InvalidateTexAll();
            s_bk.stage = 6;
            s_bk.idx = 0;
            return false;
        }
        case 6: {
            // site samples: three heights, two rays each across the sun direction
            float lh = sqrtf(L.x * L.x + L.z * L.z);
            float sx = lh > 1e-4f ? -L.z / lh : 1, sz = lh > 1e-4f ? L.x / lh : 0;
            while (s_bk.idx < s_nsite) {
                int s = s_bk.idx++;
                Site* st = &s_site[s];
                // terrain shading from the grid at the foot; tall sites march their top once
                float tg = grid_vis(tv, st->x, st->z);
                st->face = (u8)(grid_vis(s_face, st->x, st->z) * 255);
                float tsite[3] = {tg, tg, st->h > 5 ? terrain_vis(v3(st->x, st->base + st->h, st->z), L) : tg};
                for (int k = 0; k < 3; k++) {
                    float y = st->base + st->h * HK[k] + 0.1f;
                    // two rays across the sun direction keep thin casters from flicking on and off
                    float v = 0.5f * (casters_vis(v3(st->x + sx * 0.25f, y, st->z + sz * 0.25f), L, s) +
                                      casters_vis(v3(st->x - sx * 0.25f, y, st->z - sz * 0.25f), L, s));
                    st->s[k] = (u8)(v * tsite[k] * 255);
                }
                if (SLICE_DONE()) break;
            }
            s_bk.ms[4] += wr_ms_since(ts);
            if (s_bk.idx < s_nsite) return false;
            break;
        }
    }
#undef SLICE_DONE
    s_baked = true;
    s_bk.stage = 0;
    test_log("world: shadow map %.1fms of work over %.1fms (terrain %.1f, %d casters %.1f, blur %.1f, upload %.1f, %d sites %.1f)",
             s_bk.ms[0] + s_bk.ms[1] + s_bk.ms[2] + s_bk.ms[3] + s_bk.ms[4], wr_ms_since(s_bk.t_start), s_bk.ms[0], s_ncast,
             s_bk.ms[1], s_bk.ms[2], s_bk.ms[3], s_nsite, s_bk.ms[4]);
    return true;
}

// ---------------------------------------------------------------- queries

float wsm_ground(float x, float z) {
    if (!s_baked) return 1;
    float gx = clampf((x - WT_X0) / SM_CELL - 0.5f, 0, SM_N - 1.001f), gz = clampf((z - WT_X0) / SM_CELL - 0.5f, 0, SM_N - 1.001f);
    int i = (int)gx, j = (int)gz;
    float fx = gx - i, fz = gz - j;
    const u8* px = s_sm.data;
    float a = lerpf(px[sm_tile(i, j)], px[sm_tile(i + 1, j)], fx), b = lerpf(px[sm_tile(i, j + 1)], px[sm_tile(i + 1, j + 1)], fx);
    return lerpf(a, b, fz) * (1.0f / 255);
}

// the map leaves out what a slope turned from the sun already has in its own light: put that back for things on it
float wsm_sun(float x, float z) { return s_baked ? minf(wsm_ground(x, z), grid_vis(s_tvis[world_time()], x, z)) : 1; }

float wsm_face(float x, float z) { return s_baked ? grid_vis(s_face, x, z) : 1; }
float wsm_site_face(int site) { return site >= 0 && site < s_nsite ? s_site[site].face * (1.0f / 255) : 1; }

float wsm_site_shade(int site, float y) {
    if (site < 0 || site >= s_nsite || !s_baked) return 1;
    const Site* s = &s_site[site];
    float t = (y - s->base) / s->h;
    if (t <= 0.12f) return s->s[0] * (1.0f / 255);
    if (t <= 0.55f) return lerpf(s->s[0], s->s[1], (t - 0.12f) / 0.43f) * (1.0f / 255);
    return lerpf(s->s[1], s->s[2], saturate((t - 0.55f) / 0.45f)) * (1.0f / 255);
}

// texture + world-space projection for a tev stage reading the map
void wsm_bind(u8 texmap, u8 texcoord, u32 texmtx) {
    Mtx m = {{1.0f / SM_EXT, 0, 0, -WT_X0 / SM_EXT}, {0, 0, 1.0f / SM_EXT, -WT_X0 / SM_EXT}, {0, 0, 0, 1}};
    GX_LoadTexMtxImm(m, texmtx, GX_MTX2x4);
    GX_SetTexCoordGen(texcoord, GX_TG_MTX2x4, GX_TG_POS, texmtx);
    tex_bind(&s_sm, texmap);
}

// konst for the shadowed end of the map: the terrain's shadow tint relative to its lit tint
float wsm_strength(void) { return minf(1, g_wp.shadow_k * 1.45f); }

// shade is lit by the sky alone: a desaturated cool grey taking a little of the sky's hue, so
// shadows read as missing sunlight (warm light on, cool fill off) rather than a violet wash
static void shade_ratio(float* k) {
    GXColor sky = g_wp.sky_top, l = g_wp.terr_lit;
    float m = maxf(maxf(sky.r, sky.g), maxf(sky.b, 1));
    float cool[3] = {lerpf(1, sky.r / m, 0.55f), lerpf(1, sky.g / m, 0.55f), lerpf(1, sky.b / m, 0.55f)};
    float lit[3] = {l.r / 255.0f, l.g / 255.0f, l.b / 255.0f}, amb = 0.56f * maxf(maxf(lit[0], lit[1]), lit[2]);
    float sk = wsm_strength();
    for (int c = 0; c < 3; c++) k[c] = lerpf(1, minf(amb * cool[c] / maxf(lit[c], 0.05f), 1), sk);
}

GXColor wsm_tint(void) {
    float k[3];
    shade_ratio(k);
    return rgb((u8)(255 * k[0]), (u8)(255 * k[1]), (u8)(255 * k[2]));
}

void wsm_shade_rgb(float sh, float* out) {
    float k[3];
    shade_ratio(k);
    for (int c = 0; c < 3; c++) out[c] = lerpf(k[c], 1, sh);
}

WLight wsm_light(void) {
    WLight w = {.to_sun = v3_scale(v3_norm(g_wp.sun_dir), -1),
                .lit = {g_wp.terr_lit.r / 255.0f, g_wp.terr_lit.g / 255.0f, g_wp.terr_lit.b / 255.0f},
                .away = {g_wp.terr_shadow.r / 255.0f, g_wp.terr_shadow.g / 255.0f, g_wp.terr_shadow.b / 255.0f}};
    shade_ratio(w.shade);
    for (int c = 0; c < 3; c++) w.shade[c] *= w.lit[c];
    return w;
}

void wsm_bake_reset(void) {
    free(s_bk.buf);
    s_bk.buf = NULL;
    s_bk.stage = 0;
    s_bk.idx = 0;
    s_bk.pass = 0;
}
