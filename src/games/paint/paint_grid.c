// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// territory grid, the paint floor texture and obstacle-aware navigation
#include "paint.h"
#include "../../core/mem.h"

#include <stdlib.h>

static u8* s_cell;                       // owner code per cell: 0 empty, slot + 1, CELL_PROP, CELL_SOLID
// whose paint a cell shows: covered cells mirror the floor beside them, so paint runs right up to the stone
#define SHOWN 0x8000
static u16 s_show[GRID * GRID];
// that paint as owner codes, with an empty margin so a tile reads its surroundings without range checks
#define MARGIN 2
#define SPAN (GRID + MARGIN * 2)
static u8 s_code[SPAN * SPAN] ATTRIBUTE_ALIGN(32);
static int s_count[MAX_PLAYERS + 1];
static int s_paintable;
static u16 s_reg[REGN * REGN][MAX_PLAYERS + 2];
static int s_texels_last;
static Texture s_tex, s_pgrain[MAX_PLAYERS];
static const Obstacle* s_obs;
static int s_nobs;

// rich enamel tones per slot: deeper than the ui colors so they read as paint on stone
GXColor paint_color(int slot) { return PAINT_COLORS[slot & 3]; }
// a texel's bytes in gx order: alpha, red, green, blue hold the coverage of slots 3, 0, 1, 2
static const u32 LANE[MAX_PLAYERS + 1] = {0, 1 << 16, 1 << 8, 1, 1 << 24};

static inline float cell_cx(int cx) { return -ARENA_HALF + (cx + 0.5f) * CELL; }
static inline int cell_idx(float v) { return clampi((int)floorf((v + ARENA_HALF) / CELL), 0, GRID - 1); }

float arena_sdf(float x, float z) {
    float k = ARENA_HALF - ARENA_CORNER;
    float qx = fabsf(x) - k, qz = fabsf(z) - k;
    float ox = maxf(qx, 0), oz = maxf(qz, 0);
    return sqrtf(ox * ox + oz * oz) + minf(maxf(qx, qz), 0) - ARENA_CORNER;
}

static float ob_sdf(const Obstacle* o, float x, float z) {
    float dx = x - o->x, dz = z - o->z;
    if (o->kind == OB_FOUNTAIN) return sqrtf(dx * dx + dz * dz) - o->r;
    float qx = fabsf(dx) - o->hx, qz = fabsf(dz) - o->hz;
    float ox = maxf(qx, 0), oz = maxf(qz, 0);
    return sqrtf(ox * ox + oz * oz) + minf(maxf(qx, qz), 0) - o->r;
}

float obstacles_sdf(float x, float z) {
    float d = 1e9f;
    for (int i = 0; i < s_nobs; i++) d = minf(d, ob_sdf(&s_obs[i], x, z));
    return d;
}

// pushes a circle of radius r out of obstacles and back inside the arena, killing velocity into walls
void sdf_push(float* x, float* z, float* vx, float* vz, float r) {
    const float e = 0.01f;
    for (int it = 0; it < 3; it++) {
        float d = obstacles_sdf(*x, *z);
        if (d >= r) break;
        float nx = obstacles_sdf(*x + e, *z) - obstacles_sdf(*x - e, *z);
        float nz = obstacles_sdf(*x, *z + e) - obstacles_sdf(*x, *z - e);
        float l = sqrtf(nx * nx + nz * nz);
        if (l < 1e-6f) { nx = 1; nz = 0; } else { nx /= l; nz /= l; }
        *x += nx * (r - d);
        *z += nz * (r - d);
        if (vx && vz) {
            float vn = *vx * nx + *vz * nz;
            if (vn < 0) { *vx -= vn * nx; *vz -= vn * nz; }
        }
    }
    float d = arena_sdf(*x, *z);
    if (d > -r) {
        float nx = arena_sdf(*x + e, *z) - arena_sdf(*x - e, *z);
        float nz = arena_sdf(*x, *z + e) - arena_sdf(*x, *z - e);
        float l = sqrtf(nx * nx + nz * nz);
        if (l > 1e-6f) {
            nx /= l; nz /= l;
            *x -= nx * (d + r);
            *z -= nz * (d + r);
            if (vx && vz) {
                float vn = *vx * nx + *vz * nz;
                if (vn > 0) { *vx -= vn * nx; *vz -= vn * nz; }
            }
        }
    }
}

// ---------------------------------------------------------------- navigation

static u8 s_nav[NAV * NAV];
static float s_g[NAV * NAV], s_f[NAV * NAV];
static s16 s_from[NAV * NAV];
static u8 s_state[NAV * NAV];
static s16 s_heap[NAV * NAV];
static int s_hn;

static inline float nav_cx(int n) { return -ARENA_HALF + (n + 0.5f) * NAVC; }
static inline int nav_idx(float v) { return clampi((int)floorf((v + ARENA_HALF) / NAVC), 0, NAV - 1); }

bool nav_los(float x0, float z0, float x1, float z1, float r) {
    float dx = x1 - x0, dz = z1 - z0, l = sqrtf(dx * dx + dz * dz);
    int n = (int)(l / 0.22f) + 1;
    for (int k = 0; k <= n; k++) {
        float t = (float)k / n, x = x0 + dx * t, z = z0 + dz * t;
        if (obstacles_sdf(x, z) < r || arena_sdf(x, z) > -r) return false;
    }
    return true;
}

bool nav_free_point(float* x, float* z) {
    sdf_push(x, z, NULL, NULL, PEB_R + 0.1f);
    return obstacles_sdf(*x, *z) >= PEB_R && arena_sdf(*x, *z) <= -PEB_R;
}

static void heap_push(int i) {
    int k = s_hn++;
    s_heap[k] = (s16)i;
    while (k > 0) {
        int p = (k - 1) >> 1;
        if (s_f[s_heap[p]] <= s_f[s_heap[k]]) break;
        s16 t = s_heap[p]; s_heap[p] = s_heap[k]; s_heap[k] = t;
        k = p;
    }
}

static int heap_pop(void) {
    int top = s_heap[0];
    s_heap[0] = s_heap[--s_hn];
    int k = 0;
    for (;;) {
        int l = k * 2 + 1, r = l + 1, m = k;
        if (l < s_hn && s_f[s_heap[l]] < s_f[s_heap[m]]) m = l;
        if (r < s_hn && s_f[s_heap[r]] < s_f[s_heap[m]]) m = r;
        if (m == k) break;
        s16 t = s_heap[m]; s_heap[m] = s_heap[k]; s_heap[k] = t;
        k = m;
    }
    return top;
}

static int nearest_free_node(int nx, int nz) {
    if (!s_nav[nz * NAV + nx]) return nz * NAV + nx;
    for (int rad = 1; rad < NAV; rad++)
        for (int dz = -rad; dz <= rad; dz++)
            for (int dx = -rad; dx <= rad; dx++) {
                if (abs(dx) != rad && abs(dz) != rad) continue;
                int x = nx + dx, z = nz + dz;
                if (x < 0 || z < 0 || x >= NAV || z >= NAV) continue;
                if (!s_nav[z * NAV + x]) return z * NAV + x;
            }
    return nz * NAV + nx;
}

static inline float octile(int a, int b) {
    float dx = fabsf((float)(a % NAV - b % NAV)), dz = fabsf((float)(a / NAV - b / NAV));
    return (dx + dz + (1.41421f - 2) * minf(dx, dz)) * NAVC;
}

// a* on the coarse grid, then string-pulled with line of sight. returns waypoint count
static int nav_path_impl(float x0, float z0, float x1, float z1, float* out, int max);
int nav_path(float x0, float z0, float x1, float z1, float* out, int max) {
    u64 t0 = prof_now();
    int n = nav_path_impl(x0, z0, x1, z1, out, max);
    prof_add(PF_NAV, t0);
    return n;
}

static int nav_path_impl(float x0, float z0, float x1, float z1, float* out, int max) {
    if (max <= 0) return 0;
    if (nav_los(x0, z0, x1, z1, PEB_R * 0.9f)) {
        out[0] = x1; out[1] = z1;
        return 1;
    }
    int s = nearest_free_node(nav_idx(x0), nav_idx(z0));
    int g = nearest_free_node(nav_idx(x1), nav_idx(z1));
    bool goal_exact = !s_nav[nav_idx(z1) * NAV + nav_idx(x1)];
    memset(s_state, 0, sizeof s_state);
    s_hn = 0;
    s_g[s] = 0;
    s_f[s] = octile(s, g);
    s_from[s] = -1;
    s_state[s] = 1;
    heap_push(s);
    bool found = false;
    while (s_hn > 0) {
        int c = heap_pop();
        if (s_state[c] == 2) continue;
        s_state[c] = 2;
        if (c == g) { found = true; break; }
        int cx = c % NAV, cz = c / NAV;
        for (int dz = -1; dz <= 1; dz++)
            for (int dx = -1; dx <= 1; dx++) {
                if (!dx && !dz) continue;
                int x = cx + dx, z = cz + dz;
                if (x < 0 || z < 0 || x >= NAV || z >= NAV) continue;
                int n = z * NAV + x;
                if (s_nav[n] || s_state[n] == 2) continue;
                if (dx && dz && (s_nav[cz * NAV + x] || s_nav[z * NAV + cx])) continue;
                float ng = s_g[c] + (dx && dz ? 1.41421f : 1.0f) * NAVC;
                if (s_state[n] == 1 && ng >= s_g[n]) continue;
                s_g[n] = ng;
                s_f[n] = ng + octile(n, g);
                s_from[n] = (s16)c;
                s_state[n] = 1;
                if (s_hn < NAV * NAV) heap_push(n);
            }
    }
    if (!found) {
        out[0] = x1; out[1] = z1;
        return 1;
    }
    static s16 chain[NAV * NAV];
    int len = 0;
    for (int c = g; c >= 0 && len < NAV * NAV; c = s_from[c]) chain[len++] = (s16)c;
    // chain runs goal..start; pull the string from the start position
    int cnt = 0;
    float cx = x0, cz = z0;
    int i = len - 1;
    while (i >= 0 && cnt < max) {
        int far = i;
        for (int j = 0; j <= i; j++) {
            int n = chain[j];
            if (nav_los(cx, cz, nav_cx(n % NAV), nav_cx(n / NAV), PEB_R * 0.9f)) { far = j; break; }
        }
        int n = chain[far];
        cx = nav_cx(n % NAV);
        cz = nav_cx(n / NAV);
        out[cnt * 2] = cx; out[cnt * 2 + 1] = cz;
        cnt++;
        if (far == 0) break;
        i = far - 1;
    }
    if (goal_exact && cnt < max && cnt > 0) {
        if (nav_los(cx, cz, x1, z1, PEB_R * 0.9f)) { out[(cnt - 1) * 2] = x1; out[(cnt - 1) * 2 + 1] = z1; }
        else { out[cnt * 2] = x1; out[cnt * 2 + 1] = z1; cnt++; }
    }
    return cnt;
}

// ---------------------------------------------------------------- grid

// dirty tracking in 8x8-cell tiles so spread-out painters don't force a full-texture rebuild
#define TILE 8
#define NT (GRID / TILE)
static u8 s_dirty[NT * NT];
static u8 s_owners[NT * NT];             // a bit per slot whose paint can show in the tile
static int s_scan;

static inline void mark_dirty(int cx, int cz) {
    // a cell feeds texels up to two cells away, two more through a cell that mirrors it
    int r = s_show[cz * GRID + cx] & SHOWN ? 4 : 2;
    int x0 = cx - r < 0 ? 0 : (cx - r) / TILE, x1 = cx + r >= GRID ? NT - 1 : (cx + r) / TILE;
    int z0 = cz - r < 0 ? 0 : (cz - r) / TILE, z1 = cz + r >= GRID ? NT - 1 : (cz + r) / TILE;
    s_dirty[z0 * NT + x0] = s_dirty[z0 * NT + x1] = s_dirty[z1 * NT + x0] = s_dirty[z1 * NT + x1] = 1;
}

// repaints a cell and every covered cell that mirrors it
static void show_code(int cx, int cz, u8 code) {
    s_code[(cz + MARGIN) * SPAN + cx + MARGIN] = code;
    int at = cz * GRID + cx;
    if (!(s_show[at] & SHOWN)) return;
    for (int z = cz < 2 ? 0 : cz - 2; z <= cz + 2 && z < GRID; z++)
        for (int x = cx < 2 ? 0 : cx - 2; x <= cx + 2 && x < GRID; x++)
            if ((s_show[z * GRID + x] & ~SHOWN) == at) s_code[(z + MARGIN) * SPAN + x + MARGIN] = code;
}

// each texel is a radius-2 tent over 4x4 cells. the tent splits into a pass along the rows and one across
// them, and the four owners share a word
static void rebuild_tile(int tix, int tiz) {
    const u32 stride = (TEXN >> 2) * 64;
    u8* data = (u8*)s_tex.data + tiz * (TILE / 2) * stride + tix * (TILE / 2) * 64;
    const u8* win = s_code + tiz * TILE * SPAN + tix * TILE;
    u32 one = win[0] * 0x01010101u, mixed = 0;
    for (int j = 0; j < TILE + 4 && !mixed; j++) {
        const u32* w = (const u32*)(win + j * SPAN);
        mixed = (w[0] ^ one) | (w[1] ^ one) | (w[2] ^ one);
    }
    u32 seen = 0;
    if (!mixed) {
        u32 full = seen = LANE[win[0]] * 255, ar = (full >> 16) * 0x00010001u, gb = (full & 0xffff) * 0x00010001u;
        for (int bz = 0; bz < TILE / 2; bz++) {
            u32* o = (u32*)(data + bz * stride);
            for (int b = 0; b < TILE / 2; b++, o += 16)
                for (int k = 0; k < 8; k++) o[k] = ar, o[k + 8] = gb;
        }
    } else {
        u32 row[TILE + 4][TILE * 2];
        for (int j = 0; j < TILE + 4; j++) {
            const u8* c = win + j * SPAN;
            u32 a = LANE[c[0]], b = LANE[c[1]], d = LANE[c[2]], e = LANE[c[3]];
            for (int i = 0; i < TILE; i++) {
                u32 f = LANE[c[i + 4]];
                row[j][i * 2] = a + 5 * b + 7 * d + 3 * e;
                row[j][i * 2 + 1] = 3 * b + 7 * d + 5 * e + f;
                a = b, b = d, d = e, e = f;
            }
        }
        for (int tz = 0; tz < TILE * 2; tz++) {
            const u32 *a = row[(tz + 1) >> 1], *b = a + TILE * 2, *c = b + TILE * 2, *d = c + TILE * 2;
            u32 wa = tz & 1 ? 3 : 1, wb = tz & 1 ? 7 : 5, wc = tz & 1 ? 5 : 7, wd = tz & 1 ? 1 : 3;
            // gx stores 4x4 blocks: alpha and red pairs, then green and blue
            u16* o = (u16*)(data + (tz >> 2) * stride) + (tz & 3) * 4;
            for (int tx = 0; tx < TILE * 2; tx++) {
                u32 v = wa * a[tx] + wb * b[tx] + wc * c[tx] + wd * d[tx];
                // full coverage is 256 and would carry: it reads 255
                u32 full = a[tx] & b[tx] & c[tx] & d[tx] & 0x10101010u;
                if (full) v = (full << 4) - (full >> 4);
                seen |= v;
                u16* t = o + (tx >> 2) * 32 + (tx & 3);
                t[0] = (u16)(v >> 16);
                t[16] = (u16)v;
            }
        }
    }
    // the contour sits at 64 and a texel next door is at most 64 more, so a tile under 32 stays bare
    u8 owners = 0;
    for (int o = 0; o < MAX_PLAYERS; o++) owners |= (seen & LANE[o + 1] * 0xe0) != 0 ? 1 << o : 0;
    s_owners[tiz * NT + tix] = owners;
    for (int bz = 0; bz < TILE / 2; bz++) DCFlushRange(data + bz * stride, TILE / 2 * 64);
    s_texels_last += TILE * TILE * 4;
}

// each slot's roller leaves its own mark, so a patch has an owner even without its hue: smooth, slanted
// strokes, dots, waves
static int brush_mark(int slot, int x, int y) {
    float amp = colors_sight() == SIGHT_STANDARD ? 9 : 18;
    if (slot == 1) return (int)(amp * sinf((x + y) * TAU_F / 16));
    if (slot == 2) {
        float dx = (x + (y / 8 & 1) * 8) % 16 - 7.5f, dy = y % 8 - 3.5f;
        return (int)(amp * (1 - 2 * smoothstep(2.2f, 4.2f, sqrtf(dx * dx + dy * dy))));
    }
    if (slot == 3) return (int)(amp * sinf((y + 4 * sinf(x * TAU_F / 32)) * TAU_F / 16));
    return 0;
}

static inline void dirty_all(void) { memset(s_dirty, 1, sizeof s_dirty); }

void grid_init(const Obstacle* obs, int n) {
    s_obs = obs;
    s_nobs = n;
    if (!s_cell) s_cell = pi_alloc(GRID * GRID, 32, "paint grid");
    memset(s_count, 0, sizeof s_count);
    memset(s_reg, 0, sizeof s_reg);
    memset(s_show, 0, sizeof s_show);
    memset(s_code, 0, sizeof s_code);
    s_paintable = 0;
    // the curb first, then each prop only over its own footprint (keeps stage loads cheap)
    for (int cz = 0; cz < GRID; cz++)
        for (int cx = 0; cx < GRID; cx++) s_cell[cz * GRID + cx] = arena_sdf(cell_cx(cx), cell_cx(cz)) > -0.08f ? CELL_SOLID : 0;
    for (int k = 0; k < n; k++) {
        const Obstacle* o = &obs[k];
        float ex = (o->kind == OB_FOUNTAIN ? o->r : o->hx + o->r) + 0.1f, ez = (o->kind == OB_FOUNTAIN ? o->r : o->hz + o->r) + 0.1f;
        int x0 = cell_idx(o->x - ex), x1 = cell_idx(o->x + ex), z0 = cell_idx(o->z - ez), z1 = cell_idx(o->z + ez);
        for (int cz = z0; cz <= z1; cz++)
            for (int cx = x0; cx <= x1; cx++)
                if (ob_sdf(o, cell_cx(cx), cell_cx(cz)) < 0.03f && s_cell[cz * GRID + cx] != CELL_SOLID) s_cell[cz * GRID + cx] = CELL_PROP;
    }
    for (int cz = 0; cz < GRID; cz++)
        for (int cx = 0; cx < GRID; cx++) {
            if (IS_SOLID(s_cell[cz * GRID + cx])) continue;
            s_paintable++;
            s_count[0]++;
            int r = (cz / REG) * REGN + cx / REG;
            s_reg[r][0]++;
            s_reg[r][MAX_PLAYERS + 1]++;
        }
    for (int cz = 0; cz < GRID; cz++)
        for (int cx = 0; cx < GRID; cx++) {
            int i = cz * GRID + cx, best = 99, at = i;
            u8 c = s_cell[i];
            s_show[i] &= SHOWN;
            // two cells deep under props, one under the curb: any further and it would show past it
            int reach = c == CELL_PROP ? 2 : c == CELL_SOLID ? 1 : 0;
            for (int dz = -reach; dz <= reach; dz++)
                for (int dx = -reach; dx <= reach; dx++) {
                    int x = cx + dx, z = cz + dz, d = dx * dx + dz * dz;
                    if ((unsigned)x >= GRID || (unsigned)z >= GRID || d >= best || IS_SOLID(s_cell[z * GRID + x])) continue;
                    best = d;
                    at = z * GRID + x;
                }
            s_show[i] |= (u16)at;
            if (at != i) s_show[at] |= SHOWN;
        }
    for (int nz = 0; nz < NAV; nz++)
        for (int nx = 0; nx < NAV; nx++) {
            float x = nav_cx(nx), z = nav_cx(nz);
            s_nav[nz * NAV + nx] = (arena_sdf(x, z) > -(PEB_R + 0.05f) || obstacles_sdf(x, z) < PEB_R + 0.12f) ? 1 : 0;
        }
    if (!s_tex.data) tex_create(&s_tex, TEXN, TEXN, NULL, GX_TF_RGBA8, false, true);
    for (int k = 0; k < MAX_PLAYERS; k++) {
        if (s_pgrain[k].data) continue;
        static u8 px[64 * 64 * 4];
        Rng r = {0x9a1e7u};
        for (int i = 0; i < 64 * 64; i++) px[i * 4] = px[i * 4 + 1] = px[i * 4 + 2] = px[i * 4 + 3] = (u8)(128 + rng_int(&r, 15) - 7 + brush_mark(k, i % 64, i / 64));
        tex_create(&s_pgrain[k], 64, 64, px, GX_TF_I8, true, true);
    }
    // the old paint clears through the normal per-frame tile budget (a quick wipe under the stage card)
    dirty_all();
}

void grid_free(void) {
    pi_free(s_cell); s_cell = NULL;
    pi_free(s_tex.data);
    memset(&s_tex, 0, sizeof s_tex);
    for (int k = 0; k < MAX_PLAYERS; k++) pi_free(s_pgrain[k].data);
    memset(s_pgrain, 0, sizeof s_pgrain);
}

static inline void set_cell(int cx, int cz, int code, PaintResult* res) {
    int i = cz * GRID + cx;
    u8 c = s_cell[i];
    if (c > MAX_PLAYERS || c == code) return;   // props and curb sit above the owner codes
    s_count[c]--;
    s_count[code]++;
    int r = (cz / REG) * REGN + cx / REG;
    s_reg[r][c]--;
    s_reg[r][code]++;
    s_cell[i] = (u8)code;
    show_code(cx, cz, (u8)code);
    if (res) {
        res->gained++;
        if (c) { res->stolen++; res->from[c - 1]++; }
    }
    mark_dirty(cx, cz);
}

// does the segment from the splat center to a cell pass through this obstacle? (paint can't fly through props)
static bool seg_hits(const Obstacle* o, float x0, float z0, float x1, float z1) {
    float dx = x1 - x0, dz = z1 - z0;
    if (o->kind == OB_FOUNTAIN) {
        float fx = x0 - o->x, fz = z0 - o->z, l2 = dx * dx + dz * dz;
        float t = l2 > 1e-6f ? saturate(-(fx * dx + fz * dz) / l2) : 0;
        float qx = fx + dx * t, qz = fz + dz * t, r = o->r - 0.05f;
        return qx * qx + qz * qz < r * r;
    }
    // slab test against the box shrunk a touch so paint hugs the edges
    float hx = o->hx + o->r - 0.04f, hz = o->hz + o->r - 0.04f;
    float t0 = 0, t1 = 1;
    float p[4] = {-dx, dx, -dz, dz}, q[4] = {x0 - (o->x - hx), (o->x + hx) - x0, z0 - (o->z - hz), (o->z + hz) - z0};
    for (int k = 0; k < 4; k++) {
        if (fabsf(p[k]) < 1e-6f) {
            if (q[k] < 0) return false;
        } else {
            float t = q[k] / p[k];
            if (p[k] < 0) { if (t > t1) return false; if (t > t0) t0 = t; }
            else { if (t < t0) return false; if (t < t1) t1 = t; }
        }
    }
    return t0 < t1 && t1 > 0 && t0 < 1;
}

static inline float fast_atan2(float y, float x) {
    float ax = fabsf(x), ay = fabsf(y), mx = maxf(ax, ay) + 1e-9f, a = minf(ax, ay) / mx, s = a * a;
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.57079637f - r;
    if (x < 0) r = 3.14159274f - r;
    return y < 0 ? -r : r;
}

typedef struct { float x0, z0, x1, z1, r; } Drip;

// a prop close enough to shade part of a splat: where a cell has to be, from the splat's center, to lie behind it
typedef struct { const Obstacle* o; float rx, rz, hx, hz, lox, hix, loz, hiz; } Shade;

static int find_shades(Shade* out, float x, float z, float ext) {
    int n = 0;
    if (obstacles_sdf(x, z) <= 0) return 0;
    for (int k = 0; k < s_nobs; k++) {
        const Obstacle* o = &s_obs[k];
        if (ob_sdf(o, x, z) >= ext) continue;
        bool round = o->kind == OB_FOUNTAIN;
        float hx = round ? o->r : o->hx + o->r, hz = round ? o->r : o->hz + o->r, rx = o->x - x, rz = o->z - z;
        out[n++] = (Shade){o, rx, rz, hx, hz, rx > hx ? rx - hx : -1e9f, rx < -hx ? rx + hx : 1e9f, rz > hz ? rz - hz : -1e9f, rz < -hz ? rz + hz : 1e9f};
    }
    return n;
}

static inline bool shaded(const Shade* s, int n, float x, float z, float px, float pz) {
    float dx = px - x, dz = pz - z;
    for (int k = 0; k < n; k++, s++) {
        if (dx < s->lox || dx > s->hix || dz < s->loz || dz > s->hiz) continue;
        // most of the rest pass to one side of it, which takes no divide to see
        if (fabsf(dx * s->rz - dz * s->rx) > s->hx * fabsf(dz) + s->hz * fabsf(dx)) continue;
        if (seg_hits(s->o, x, z, px, pz)) return true;
    }
    return false;
}

// organic splat: wobbly rim, radial drips biased along the throw direction and loose droplets
int grid_splat(float x, float z, float r, int owner, u32 seed, float dir, bool los, PaintResult* res) {
    u64 pt0 = prof_now();
    PaintResult local = {0};
    if (!res) res = &local;
    int before = res->gained;
    Rng rg = {seed * 2654435761u + 0x9e3779b9u};
    float p1 = rng_range(&rg, 0, TAU_F), p2 = rng_range(&rg, 0, TAU_F), p3 = rng_range(&rg, 0, TAU_F);
    float a1 = rng_range(&rg, 0.06f, 0.12f), a2 = rng_range(&rg, 0.04f, 0.08f), a3 = rng_range(&rg, 0.02f, 0.04f);
    Drip d[14];
    int nd = 0;
    int ndrips = 5 + rng_int(&rg, 3);
    for (int k = 0; k < ndrips; k++) {
        float ang = rng_f(&rg) < 0.55f ? dir + rng_range(&rg, -1.1f, 1.1f) : rng_range(&rg, 0, TAU_F);
        float l0 = r * 0.8f, l1 = r * rng_range(&rg, 1.12f, 1.45f);
        d[nd++] = (Drip){x + cosf(ang) * l0, z + sinf(ang) * l0, x + cosf(ang) * l1, z + sinf(ang) * l1, r * rng_range(&rg, 0.08f, 0.15f)};
    }
    int ndots = 3 + rng_int(&rg, 4);
    for (int k = 0; k < ndots && nd < 14; k++) {
        float ang = rng_f(&rg) < 0.5f ? dir + rng_range(&rg, -0.9f, 0.9f) : rng_range(&rg, 0, TAU_F);
        float l = r * rng_range(&rg, 1.3f, 1.75f);
        float px = x + cosf(ang) * l, pz = z + sinf(ang) * l;
        d[nd++] = (Drip){px, pz, px, pz, r * rng_range(&rg, 0.06f, 0.12f)};
    }
    float ext = r * 1.85f, rin2 = r * r * 0.62f, rout2 = r * r * 1.3f, rmax2 = ext * ext;
    Shade sh[MAX_OBS];
    int nsh = los ? find_shades(sh, x, z, ext) : 0;
    u8 code = (u8)(owner + 1);
    int cx0 = cell_idx(x - r * 1.15f), cx1 = cell_idx(x + r * 1.15f), cz0 = cell_idx(z - r * 1.15f), cz1 = cell_idx(z + r * 1.15f);
    for (int cz = cz0; cz <= cz1; cz++) {
        float pz = cell_cx(cz), dz = pz - z;
        const u8* row = s_cell + cz * GRID;
        for (int cx = cx0; cx <= cx1; cx++) {
            if (row[cx] == code || IS_SOLID(row[cx])) continue;
            float px = cell_cx(cx), dx = px - x, d2 = dx * dx + dz * dz;
            if (d2 >= rout2) continue;
            if (d2 >= rin2) {
                float th = fast_atan2(dz, dx);
                float re = r * (1 + a1 * sinf(3 * th + p1) + a2 * sinf(5 * th + p2) + a3 * sinf(11 * th + p3));
                if (d2 >= re * re) continue;
            }
            if (!shaded(sh, nsh, x, z, px, pz)) set_cell(cx, cz, code, res);
        }
    }
    for (const Drip* p = d; p < d + nd; p++) {
        float m = p->r * 1.35f, sx = p->x1 - p->x0, sz = p->z1 - p->z0, l2 = sx * sx + sz * sz;
        cx0 = cell_idx(minf(p->x0, p->x1) - m), cx1 = cell_idx(maxf(p->x0, p->x1) + m);
        cz0 = cell_idx(minf(p->z0, p->z1) - m), cz1 = cell_idx(maxf(p->z0, p->z1) + m);
        for (int cz = cz0; cz <= cz1; cz++) {
            float pz = cell_cx(cz), dz = pz - z;
            const u8* row = s_cell + cz * GRID;
            for (int cx = cx0; cx <= cx1; cx++) {
                if (row[cx] == code || IS_SOLID(row[cx])) continue;
                float px = cell_cx(cx), dx = px - x;
                if (dx * dx + dz * dz > rmax2) continue;
                float t = l2 > 1e-6f ? saturate(((px - p->x0) * sx + (pz - p->z0) * sz) / l2) : 0;
                float qx = px - (p->x0 + sx * t), qz = pz - (p->z0 + sz * t);
                // drips swell into a round bead at the tip
                float rr = p->r * (l2 > 1e-6f ? 0.75f + 0.55f * t * t : 1.0f);
                if (qx * qx + qz * qz < rr * rr && !shaded(sh, nsh, x, z, px, pz)) set_cell(cx, cz, code, res);
            }
        }
    }
    prof_add(PF_SPLAT, pt0);
    return res->gained - before;
}

int grid_capsule(float x0, float z0, float x1, float z1, float r, int owner, PaintResult* res) {
    PaintResult local = {0};
    if (!res) res = &local;
    int before = res->gained;
    int cx0 = cell_idx(minf(x0, x1) - r), cx1 = cell_idx(maxf(x0, x1) + r);
    int cz0 = cell_idx(minf(z0, z1) - r), cz1 = cell_idx(maxf(z0, z1) + r);
    float sx = x1 - x0, sz = z1 - z0, l2 = sx * sx + sz * sz;
    for (int cz = cz0; cz <= cz1; cz++) {
        float pz = cell_cx(cz);
        for (int cx = cx0; cx <= cx1; cx++) {
            float px = cell_cx(cx);
            float t = l2 > 1e-6f ? saturate(((px - x0) * sx + (pz - z0) * sz) / l2) : 0;
            float qx = px - (x0 + sx * t), qz = pz - (z0 + sz * t);
            if (qx * qx + qz * qz < r * r) set_cell(cx, cz, owner + 1, res);
        }
    }
    return res->gained - before;
}

// a run of floor along a row that isn't the owner's. runs that touch join under the first of them, their pocket
typedef struct { u8 x0, x1, z; bool open, rival; u16 up; int cells, own, wall; } Run;
#define WIN 22
static Run s_run[(WIN + 1) * (WIN * 2 + 1)];

static inline bool claimable(u8 c, u8 code) { return c != code && !IS_SOLID(c); }

static int run_root(int i) {
    while (s_run[i].up != i) i = s_run[i].up = s_run[s_run[i].up].up;
    return i;
}

// only the curb counts against a loop: props inside or along it are fine
static inline void run_edge(Run* pocket, u8 code, bool inside, const u8* beside) {
    if (!inside || *beside == CELL_SOLID) pocket->wall++;
    else if (*beside == code) pocket->own++;
}

// finds every pocket of floor that isn't the owner's; small ones walled in mostly by the
// owner's own paint (not just by props and the curb) and holding no rival get claimed
int grid_encircle(int owner, const float* rivals_xz, int nrivals, int max_cells, PaintResult* res, float* ocx, float* ocz) {
    u64 t0 = prof_now();
    u8 code = (u8)(owner + 1);
    // search a window around the closure: pockets that carry on past its edge are open, not enclosed
    int wx = cell_idx(*ocx), wz = cell_idx(*ocz), rx[MAX_PLAYERS], rz[MAX_PLAYERS];
    for (int k = 0; k < nrivals; k++) rx[k] = cell_idx(rivals_xz[k * 2]), rz[k] = cell_idx(rivals_xz[k * 2 + 1]);
    int x0 = clampi(wx - WIN, 0, GRID - 1), x1 = clampi(wx + WIN, 0, GRID - 1), z0 = clampi(wz - WIN, 0, GRID - 1), z1 = clampi(wz + WIN, 0, GRID - 1);
    int n = 0, above = 0;
    for (int z = z0; z <= z1; z++) {
        const u8 *row = s_cell + z * GRID, *past = z == z0 && z > 0 ? row - GRID : z == z1 && z < GRID - 1 ? row + GRID : NULL;
        int first = n;
        for (int x = x0; x <= x1; x++) {
            if (!claimable(row[x], code)) continue;
            Run* r = &s_run[n];
            *r = (Run){.x0 = (u8)x, .z = (u8)z, .up = (u16)n};
            while (x < x1 && claimable(row[x + 1], code)) x++;
            r->x1 = (u8)x;
            r->cells = x - r->x0 + 1;
            r->open = (r->x0 == x0 && x0 > 0 && claimable(row[x0 - 1], code)) || (x == x1 && x1 < GRID - 1 && claimable(row[x1 + 1], code));
            for (int k = r->x0; past && k <= x && !r->open; k++) r->open = claimable(past[k], code);
            for (int k = 0; k < nrivals; k++) r->rival |= rz[k] == z && rx[k] >= r->x0 && rx[k] <= x;
            while (above < first && s_run[above].x1 < r->x0) above++;
            for (int k = above; k < first && s_run[k].x0 <= x; k++) {
                int a = run_root(k), b = run_root(n);
                if (a < b) s_run[b].up = (u16)a;
                else s_run[a].up = (u16)b;
            }
            n++;
        }
        above = first;
    }
    for (int i = 0; i < n; i++) {
        Run *r = &s_run[i], *p = &s_run[r->up = s_run[r->up].up];
        if (p == r) continue;
        p->cells += r->cells;
        p->open |= r->open;
        p->rival |= r->rival;
    }
    for (int i = 0; i < n; i++) {
        const Run* r = &s_run[i];
        Run* p = &s_run[r->up];
        if (p->open || p->rival || p->cells > max_cells) continue;
        const u8* row = s_cell + r->z * GRID;
        run_edge(p, code, r->x0 > 0, row + r->x0 - 1);
        run_edge(p, code, r->x1 < GRID - 1, row + r->x1 + 1);
        for (int x = r->x0; x <= r->x1; x++) {
            run_edge(p, code, r->z > 0, row + x - GRID);
            run_edge(p, code, r->z < GRID - 1, row + x + GRID);
        }
    }
    int claimed = 0, best = 0;
    for (int i = 0; i < n; i++) {
        const Run* p = &s_run[i];
        // a real loop: mostly walled by our own paint (curb and props alone don't count) and
        // capped per check so claims can't cascade across the plaza
        if (p->up != i || p->open || p->rival || p->cells > max_cells || p->own < 6 || p->own < p->wall * 3 || claimed + p->cells > max_cells + 40) continue;
        float sx = 0, sz = 0;
        for (int k = i, left = p->cells; left > 0; k++) {
            if (s_run[k].up != i) continue;
            for (int x = s_run[k].x0; x <= s_run[k].x1; x++, left--) {
                set_cell(x, s_run[k].z, code, res);
                sx += x;
                sz += s_run[k].z;
            }
        }
        claimed += p->cells;
        if (p->cells > best) {
            best = p->cells;
            *ocx = -ARENA_HALF + (sx / best + 0.5f) * CELL;
            *ocz = -ARENA_HALF + (sz / best + 0.5f) * CELL;
        }
    }
    prof_add(PF_LOOP, t0);
    return claimed;
}

int grid_owner_at(float x, float z) {
    int cx = (int)floorf((x + ARENA_HALF) / CELL), cz = (int)floorf((z + ARENA_HALF) / CELL);
    if (cx < 0 || cz < 0 || cx >= GRID || cz >= GRID) return -2;
    u8 c = s_cell[cz * GRID + cx];
    return IS_SOLID(c) ? -2 : (int)c - 1;
}

bool grid_selfcheck(void) {
    int count[MAX_PLAYERS + 1] = {0}, reg = 0;
    for (int i = 0; i < GRID * GRID; i++) {
        u8 c = s_cell[i];
        if (IS_SOLID(c)) continue;
        if (c > MAX_PLAYERS) return false;
        count[c]++;
    }
    for (int k = 0; k <= MAX_PLAYERS; k++)
        if (count[k] != s_count[k]) return false;
    for (int r = 0; r < REGN * REGN; r++) {
        int sum = 0;
        for (int k = 0; k <= MAX_PLAYERS; k++) sum += s_reg[r][k];
        if (sum != s_reg[r][MAX_PLAYERS + 1]) return false;
        reg += sum;
    }
    return reg == s_paintable;
}

int grid_count(int slot) { return s_count[slot + 1]; }
int grid_paintable(void) { return s_paintable; }
float grid_pct(int slot) { return s_paintable ? 100.0f * s_count[slot + 1] / s_paintable : 0; }

float grid_splat_value(float x, float z, float r, int me, float w_enemy, int bounty) {
    int cx0 = cell_idx(x - r), cx1 = cell_idx(x + r), cz0 = cell_idx(z - r), cz1 = cell_idx(z + r);
    float v = 0;
    for (int cz = cz0; cz <= cz1; cz += 2) {
        float dz = cell_cx(cz) - z;
        for (int cx = cx0; cx <= cx1; cx += 2) {
            float dx = cell_cx(cx) - x;
            if (dx * dx + dz * dz > r * r) continue;
            u8 c = s_cell[cz * GRID + cx];
            if (IS_SOLID(c) || c == me + 1) continue;
            v += c == 0 ? 1.0f : (c - 1 == bounty ? w_enemy * 1.5f : w_enemy);
        }
    }
    return v * 4;
}

void grid_region(int rx, int rz, int out[6]) {
    const u16* r = s_reg[rz * REGN + rx];
    for (int i = 0; i < 6; i++) out[i] = r[i];
}

int grid_texels_last(void) { return s_texels_last; }

// rebuilds dirty tiles, at most `budget` per call (big splats finish over a few frames)
static void upload(int budget) {
    s_texels_last = 0;
    int done = 0;
    for (int k = 0; k < NT * NT && done < budget; k++) {
        int i = (s_scan + k) % (NT * NT);
        if (!s_dirty[i]) continue;
        s_dirty[i] = 0;
        rebuild_tile(i % NT, i / NT);
        done++;
        if (done == budget) s_scan = i + 1;
    }
    if (done) GX_InvalidateTexAll();
}

void grid_upload(void) { upload(8); }

// each owner's tiles in turn: tev sharpens that owner's filtered coverage into a smooth contour (no cell
// staircase), darkens the rim, adds a wet sheen and stays a hair translucent so grout reads through
void grid_draw(V3 org) {
    Mtx view, id, sc;
    gfx_view_mtx(view);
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
    Mtx sh;
    guMtxScale(sc, 5.0f, 5.0f, 1.0f);
    GX_LoadTexMtxImm(sc, GX_TEXMTX1, GX_MTX2x4);
    // the coverage again, a texel and a bit toward the light (screen top-left = -u, -v)
    guMtxTrans(sh, -1.4f / TEXN, -1.4f / TEXN, 0);
    GX_LoadTexMtxImm(sh, GX_TEXMTX2, GX_MTX2x4);
    GX_SetNumTexGens(3);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX1);
    GX_SetTexCoordGen(GX_TEXCOORD2, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX2);
    tex_bind(&s_tex, GX_TEXMAP0);
    // swap tables that route a single coverage channel into alpha
    GX_SetTevSwapModeTable(GX_TEV_SWAP2, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_GREEN);
    GX_SetTevSwapModeTable(GX_TEV_SWAP3, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_BLUE);
    static const u8 SWAP_FOR[MAX_PLAYERS] = {GX_TEV_SWAP1, GX_TEV_SWAP2, GX_TEV_SWAP3, GX_TEV_SWAP0};
    GX_SetNumTevStages(6);
    // stage 0: color = lerp(rim, base, coverage), alpha = coverage
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevKColorSel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_KONST, GX_CC_C0, GX_CC_TEXA, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_TEXA);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    // stage 1: x2 stone grain (mid grey is neutral)
    GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP1, GX_COLORNULL);
    GX_SetTevSwapMode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_CPREV, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    // stage 2: a1 = coverage here minus coverage toward the light (> 0 on light-facing edges)
    GX_SetTevOrder(GX_TEVSTAGE2, GX_TEXCOORD2, GX_TEXMAP0, GX_COLORNULL);
    GX_SetTevColorIn(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_CPREV);
    GX_SetTevAlphaIn(GX_TEVSTAGE2, GX_CA_TEXA, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevColorOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE2, GX_TEV_SUB, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVREG1);
    // stage 3: a wet sheen along those edges; alpha keeps the coverage
    GX_SetTevOrder(GX_TEVSTAGE3, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLORNULL);
    GX_SetTevSwapMode(GX_TEVSTAGE3, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevKColorSel(GX_TEVSTAGE3, GX_TEV_KCSEL_K1);
    GX_SetTevColorIn(GX_TEVSTAGE3, GX_CC_ZERO, GX_CC_KONST, GX_CC_A1, GX_CC_CPREV);
    GX_SetTevAlphaIn(GX_TEVSTAGE3, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevColorOp(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    // stage 4: alpha = (coverage - 1/4) * 4: an antialiased contour at 0.375 that closes seams
    GX_SetTevOrder(GX_TEVSTAGE4, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLORNULL);
    GX_SetTevSwapMode(GX_TEVSTAGE4, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevKAlphaSel(GX_TEVSTAGE4, GX_TEV_KASEL_1_4);
    GX_SetTevColorIn(GX_TEVSTAGE4, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_CPREV);
    GX_SetTevAlphaIn(GX_TEVSTAGE4, GX_CA_KONST, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevColorOp(GX_TEVSTAGE4, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE4, GX_TEV_SUB, GX_TB_ZERO, GX_CS_SCALE_4, GX_TRUE, GX_TEVPREV);
    // stage 5: sunlight tint from the vertex color, and 7/8 opacity
    GX_SetTevOrder(GX_TEVSTAGE5, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE5, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevKAlphaSel(GX_TEVSTAGE5, GX_TEV_KASEL_7_8);
    GX_SetTevColorIn(GX_TEVSTAGE5, GX_CC_ZERO, GX_CC_CPREV, GX_CC_RASC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE5, GX_CA_ZERO, GX_CA_APREV, GX_CA_KONST, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE5, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE5, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevKColor(GX_KCOLOR1, rgb(200, 200, 196));
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    const float H = ARENA_HALF, y = 0.014f;
    V3 q[3] = {arena_to_world(org, -H, y, -H), arena_to_world(org, H, y, -H), arena_to_world(org, -H, y, H)};
    guVector v[3];
    for (int i = 0; i < 3; i++) guVecMultiply(view, &q[i], &v[i]);
    V3 du = v3_scale(v3_sub(v[1], v[0]), 1.0f / NT), dv = v3_scale(v3_sub(v[2], v[0]), 1.0f / NT), at[NT + 1][NT + 1];
    for (int z = 0; z <= NT; z++)
        for (int x = 0; x <= NT; x++) at[z][x] = v3_add(v[0], v3_add(v3_scale(du, x), v3_scale(dv, z)));
    for (int o = 0; o < MAX_PLAYERS; o++) {
        int tiles = 0;
        for (int t = 0; t < NT * NT; t++) tiles += s_owners[t] >> o & 1;
        if (!tiles) continue;
        GXColor c = paint_color(o);
        // the edge (coverage 0.5) lands at 62% of the base when rim = 0.24 * base
        GX_SetTevKColor(GX_KCOLOR0, rgb(c.r * 61 / 256, c.g * 61 / 256, c.b * 61 / 256));
        GX_SetTevColor(GX_TEVREG0, c);
        GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, SWAP_FOR[o]);
        GX_SetTevSwapMode(GX_TEVSTAGE2, GX_TEV_SWAP0, SWAP_FOR[o]);
        tex_bind(&s_pgrain[o], GX_TEXMAP1);
        GX_Begin(GX_QUADS, GX_VTXFMT1, tiles * 4);
        for (int t = 0; t < NT * NT; t++) {
            if (!(s_owners[t] >> o & 1)) continue;
            for (int i = 0; i < 4; i++) {
                int x = t % NT + (i == 1 || i == 2), z = t / NT + (i > 1);
                GX_Position3f32(at[z][x].x, at[z][x].y, at[z][x].z);
                GX_Color4u8(248, 245, 238, 255);
                GX_TexCoord2f32((float)x / NT, (float)z / NT);
            }
        }
        GX_End();
    }
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}
