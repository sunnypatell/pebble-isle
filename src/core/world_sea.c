// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// the sea: animated near-shore grid, a far ring to the horizon, shoreline foam, the river and its fall
#include "world_internal.h"
#include <ogc/lwp_watchdog.h>
#include "test.h"

#include <malloc.h>
#include <stdlib.h>

#define SN 48                         // near grid cells per side
#define SEA_EXT 128.0f                // near grid half extent
#define SCELL (2 * SEA_EXT / SN)
#define SCH 6                         // chunks per side
#define SCC (SN / SCH)
#define SCV (SCC + 1)
// the far band stops where fog has long since taken it, which keeps texture coordinates small
#define FAR_EXT 1000.0f

// a grid point's place in every wave (a sin, a cos), so a frame's height is six products
typedef struct { f32 v[6], inv; u32 base; } WavePt;
// ord lists the points that move, those of the coarser meshes first: n[lod] of them are enough for a lod
typedef struct {
    Mesh *m, *lod[2];
    WBox box;
    int i0, j0;
    WavePt* pt;
    f32 *amp, *depth;
    u8 ord[SCV * SCV], n[3];
    int done, tinted;                 // points moved for this tick, points with a recent colour
    u32 tick, tint_tick;
    bool live, clear;                 // clear = the bed shows through somewhere
} SeaChunk;
static SeaChunk s_ch[SCH * SCH];
static u32 s_tick;                    // one per update of the sea
static Mesh *s_far[4], *s_far_lo;     // the far band, one mesh per side of the patch
static WBox s_far_box[4];

typedef struct { float kx, kz, a, w; } Wave;
static const Wave WAVES[3] = {
    {0.168f, 0.126f, 0.15f, 1.10f},
    {-0.145f, 0.300f, 0.09f, 1.45f},
    {0.420f, -0.140f, 0.05f, 1.85f},
};
static f32 s_wy[6], s_ws[6];           // this frame's weights: height, and slope toward the sun

// foam
typedef struct { float x, z, dx, dz, ph, k, u, flat, h1, h2; } FoamPt;
static FoamPt* s_fp;                  // while tracing the shore
static int s_nfp;
#define FCH 7
typedef struct { f32 x, z, dx, dz, ph, run, k0, k1, h1, h2; } SurfPt;
// each stretch of shore has its own vertices, the points of its far line (every third) first
typedef struct { Mesh *m, *lo; WBox box; SurfPt* pt; f32* pos; u8* clr; int n, nlo, done; f32 fade; u32 tick, seen, shared; } FoamCell;
static FoamCell s_fc[FCH * FCH];
#define FOAM_M 5.0f                   // metres of shore one foam tile covers
#define FOAM_FAR 110.0f
#define SURF_T 5.4f                   // seconds between waves on the beach
#define SURF_N 160
static f32 s_surf[SURF_N + 1][3];     // over one wave: how far up the wash is, how strong the wash and the next wave are
static Texture s_foam_tex;

static Texture s_depth_tex, s_cover_tex, s_ripple, s_sunpath;
static Mesh *s_river, *s_fall, *s_fall_back;
static Texture s_tex_ripple, s_streak, s_river_map;
static V3 s_fall_base, s_fall_top;

static float grid_x(int i) { return -SEA_EXT + i * SCELL; }

// tileable value noise on a period x period lattice
static float tnoise(float x, float y, int period) {
    static struct { int ix, iy, period; float a, b, c, d; } memo[64];
    int ix = floor_i(x), iy = floor_i(y);
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    typeof(memo[0])* m = &memo[(ix + iy * 7 + period * 3) & 63];
    if (m->ix != ix || m->iy != iy || m->period != period) {
#define TH(a, b) (float)(wt_hash(((a) % period + period) % period, ((b) % period + period) % period + 913) & 1023)
        *m = (typeof(memo[0])){ix, iy, period, TH(ix, iy), TH(ix + 1, iy), TH(ix, iy + 1), TH(ix + 1, iy + 1)};
#undef TH
    }
    return lerpf(lerpf(m->a / 511.5f - 1, m->b / 511.5f - 1, fx), lerpf(m->c / 511.5f - 1, m->d / 511.5f - 1, fx), fy);
}

// ---------------------------------------------------------------- build

// coarse lod over a chunk's vertices: kxk blocks, border blocks keep every edge vertex so
// neighbours at any lod meet without cracks
static Mesh* chunk_lod(SeaChunk* c, int k) {
    mb_begin(0);
    for (int j = 0; j < SCV; j++)
        for (int i = 0; i < SCV; i++) mb_vert(v3(0, 0, 0), v3(0, 1, 0), WHITE);
    const int NB = SCC / k;
    for (int bj = 0; bj < NB; bj++)
        for (int bi = 0; bi < NB; bi++) {
            int i0 = bi * k, j0 = bj * k;
            float x = grid_x(c->i0 + i0), z = grid_x(c->j0 + j0);
            float hmin = 1e9f;
            for (int q = 0; q <= k; q++)
                for (int r = 0; r <= k; r++) hmin = minf(hmin, wt_height(x + r * SCELL, z + q * SCELL));
            if (hmin > 0.8f) continue;
#define SV_(i, j) ((u16)((j0 + (j)) * SCV + i0 + (i)))
            bool border = bi == 0 || bj == 0 || bi == NB - 1 || bj == NB - 1;
            if (!border) { mb_tri(SV_(0, 0), SV_(0, k), SV_(k, k)); mb_tri(SV_(0, 0), SV_(k, k), SV_(k, 0)); continue; }
            u16 per[16];
            int np = 0;
            for (int q = 0; q < k; q++) if (q == 0 || bi == 0) per[np++] = SV_(0, q);
            for (int q = 0; q < k; q++) if (q == 0 || bj == NB - 1) per[np++] = SV_(q, k);
            for (int q = k; q > 0; q--) if (q == k || bi == NB - 1) per[np++] = SV_(k, q);
            for (int q = k; q > 0; q--) if (q == k || bj == 0) per[np++] = SV_(q, 0);
            for (int e = 0; e < np; e++) mb_tri(SV_(k / 2, k / 2), per[e], per[(e + 1) % np]);
#undef SV_
        }
    Mesh* l = mb_end();
    if (l->nverts && c->m->nverts) {
        free(l->pos); free(l->nrm); free(l->clr);
        l->pos = c->m->pos; l->nrm = c->m->nrm; l->clr = c->m->clr;
        l->center = c->m->center; l->radius = c->m->radius;
    }
    return l;
}

// the coarsest mesh of a chunk that has a vertex here, by the rules of chunk_lod
static int point_lod(int i, int j) {
    if (i == 0 || j == 0 || i == SCC || j == SCC) return 2;
    for (int k = 4; k >= 2; k /= 2) {
        int bi = i / k, bj = j / k, last = SCC / k - 1;
        bool rim = bi == 0 || bj == 0 || bi == last || bj == last;
        if ((i % k == 0 && j % k == 0) || (rim && i % k == k / 2 && j % k == k / 2)) return k / 2;
    }
    return 0;
}

static u32 s_near_tris;
static void build_near_chunk(int k) {
    int ci = k % SCH, cj = k / SCH;
        {
            SeaChunk* c = &s_ch[cj * SCH + ci];
            c->i0 = ci * SCC; c->j0 = cj * SCC;
            c->pt = pi_alloc(sizeof(WavePt) * SCV * SCV, 32, "sea");
            c->amp = pi_alloc(sizeof(float) * SCV * SCV, 8, "sea");
            c->depth = pi_alloc(sizeof(float) * SCV * SCV, 8, "sea");
            mb_begin(0);
            for (int j = 0; j < SCV; j++)
                for (int i = 0; i < SCV; i++) {
                    float x = grid_x(c->i0 + i), z = grid_x(c->j0 + j);
                    float d = -wt_height(x, z);
                    c->depth[j * SCV + i] = d;
                    float edge = 1 - smoothstep(SEA_EXT - 26, SEA_EXT - 2, maxf(fabsf(x), fabsf(z)));
                    float amp = smoothstep(0.5f, 5.0f, d) * edge;
                    if (amp <= 0.001f) amp = 0;
                    c->amp[j * SCV + i] = amp;
                    WavePt* p = &c->pt[j * SCV + i];
                    for (int w = 0; w < 3; w++) {
                        float a = WAVES[w].kx * x + WAVES[w].kz * z;
                        p->v[w] = amp * WAVES[w].a * sinf(a);
                        p->v[w + 3] = amp * WAVES[w].a * cosf(a);
                    }
                    p->inv = 1 / (0.6f * ((WAVES[0].a + WAVES[1].a + WAVES[2].a) * amp + 1e-3f));
                    mb_vert(v3(x, 0, z), v3(0, 1, 0), WHITE);
                }
            int n = 0;
            for (int l = 2; l >= 0; l--) {
                for (int q = 0; q < SCV * SCV; q++) if (c->amp[q] > 0 && point_lod(q % SCV, q / SCV) == l) c->ord[n++] = q;
                c->n[l] = n;
            }
            for (int j = 0; j < SCC; j++)
                for (int i = 0; i < SCC; i++) {
                    float x = grid_x(c->i0 + i), z = grid_x(c->j0 + j);
                    float hmin = minf(minf(wt_height(x, z), wt_height(x + SCELL, z)),
                                      minf(wt_height(x, z + SCELL), wt_height(x + SCELL, z + SCELL)));
                    if (hmin > 0.8f) continue;   // fully under land
                    u16 a = j * SCV + i, b = a + SCV;
                    mb_quad(a, b, b + 1, a + 1);
                }
            c->m = mb_end();
            c->live = c->m->ntris > 0;
            c->box = WBOX_EMPTY;
            wr_box_add(&c->box, c->m, 0.4f);
            c->lod[0] = chunk_lod(c, 2);
            c->lod[1] = chunk_lod(c, 4);
            s_near_tris += c->m->ntris;
        }
}

static void build_near_log(void) { test_log("world: sea near grid %u tris", (unsigned)s_near_tris); }

static void far_quad(V3 a, V3 b, V3 c, V3 d) {
    V3 n = v3_cross(v3_sub(b, a), v3_sub(c, a));
    GXColor w = WHITE;
    u16 ia = mb_vert(a, v3(0, 1, 0), w), ib = mb_vert(b, v3(0, 1, 0), w), ic = mb_vert(c, v3(0, 1, 0), w), id = mb_vert(d, v3(0, 1, 0), w);
    if (n.y >= 0) mb_quad(ia, ib, ic, id);
    else mb_quad(ia, id, ic, ib);
}

static void build_far(void) {
    float K = FAR_EXT / SEA_EXT;
    for (int side = 0; side < 4; side++) {
        mb_begin(0);
        for (int k = 0; k < SN; k++) {
            float t0 = -SEA_EXT + k * SCELL, t1 = t0 + SCELL;
            V3 a, b;
            switch (side) {
                case 0: a = v3(t0, 0, -SEA_EXT); b = v3(t1, 0, -SEA_EXT); break;
                case 1: a = v3(SEA_EXT, 0, t0); b = v3(SEA_EXT, 0, t1); break;
                case 2: a = v3(t0, 0, SEA_EXT); b = v3(t1, 0, SEA_EXT); break;
                default: a = v3(-SEA_EXT, 0, t0); b = v3(-SEA_EXT, 0, t1); break;
            }
            far_quad(a, b, v3_scale(b, K), v3_scale(a, K));
        }
        s_far[side] = mb_end();
        s_far_box[side] = WBOX_EMPTY;
        wr_box_add(&s_far_box[side], s_far[side], 0.1f);
    }
    // split screens draw a ring of a few big quads: the patch edge is flat, so the long edges line up
    mb_begin(0);
    for (int side = 0; side < 4; side++)
        for (int k = 0; k < 4; k++) {
            float t0 = -SEA_EXT + k * SEA_EXT * 0.5f, t1 = t0 + SEA_EXT * 0.5f;
            V3 a, b;
            switch (side) {
                case 0: a = v3(t0, 0, -SEA_EXT); b = v3(t1, 0, -SEA_EXT); break;
                case 1: a = v3(SEA_EXT, 0, t0); b = v3(SEA_EXT, 0, t1); break;
                case 2: a = v3(t0, 0, SEA_EXT); b = v3(t1, 0, SEA_EXT); break;
                default: a = v3(-SEA_EXT, 0, t0); b = v3(-SEA_EXT, 0, t1); break;
            }
            far_quad(a, b, v3_scale(b, K), v3_scale(a, K));
        }
    s_far_lo = mb_end();
}

// marching triangles over the terrain grid at sea level: one foam point per crossed edge
static int* s_edge_pt;
static int edge_point(int id, int ia, int ja, int ib, int jb) {
    if (s_edge_pt[id] >= 0) return s_edge_pt[id];
    float ha = wt_grid(ia, ja), hb = wt_grid(ib, jb);
    float t = ha / (ha - hb);
    float x = WT_X0 + lerpf(ia, ib, t) * WT_CELL, z = WT_X0 + lerpf(ja, jb, t) * WT_CELL;
    float e = 0.8f;
    float gx = wt_shape(x + e, z) - wt_shape(x - e, z), gz = wt_shape(x, z + e) - wt_shape(x, z - e);
    float gl = sqrtf(gx * gx + gz * gz);
    if (gl < 1e-4f) { gx = 0; gz = 1; gl = 1; }
    FoamPt* p = &s_fp[s_nfp];
    p->x = x; p->z = z; p->dx = -gx / gl; p->dz = -gz / gl;
    // each stretch of shore takes its waves in turn, a little out of step with the next
    p->ph = wt_noise(x * 0.035f, z * 0.035f) * 1.1f + 0.012f * (x + z);
    p->k = 0.6f + 0.4f * wt_noise(x * 0.31f + 7, z * 0.31f);
    // waves run up a beach but only surge against a steep bank
    p->flat = 1 - smoothstep(0.22f, 0.75f, gl / (2 * e));
    p->h1 = maxf(wt_height(x - p->dx * 0.5f, z - p->dz * 0.5f), 0);
    p->h2 = maxf(wt_height(x - p->dx * 1.1f, z - p->dz * 1.1f), 0);
    s_edge_pt[id] = s_nfp;
    return s_nfp++;
}

#define GVN (WT_N + 1)
static int eid_h(int i, int j) { return (j * GVN + i) * 3; }
static int eid_v(int i, int j) { return (j * GVN + i) * 3 + 1; }
static int eid_d(int i, int j) { return (j * GVN + i) * 3 + 2; }

typedef struct { int a, b; } Seg;
static Seg* s_foam_cseg;
static int s_foam_ncseg;
static s16 *s_foam_at, *s_foam_pick;  // scratch per point: its place in the cell being built, and back

static void tri_cross(int vi[3], int vj[3], int eids[3], Seg* segs, int* nseg) {
    // edges: 0 = v0-v1, 1 = v1-v2, 2 = v2-v0
    int pts[2], np = 0;
    for (int e = 0; e < 3 && np < 2; e++) {
        int a = e, b = (e + 1) % 3;
        float ha = wt_grid(vi[a], vj[a]), hb = wt_grid(vi[b], vj[b]);
        if ((ha > 0) != (hb > 0)) pts[np++] = edge_point(eids[e], vi[a], vj[a], vi[b], vj[b]);
    }
    if (np == 2 && *nseg < 4096) { segs[*nseg].a = pts[0]; segs[*nseg].b = pts[1]; (*nseg)++; }
}

#define FOAM_LINES 2
static bool s_foam_again;
static int s_foam_row, s_foam_cell;
static Seg* s_foam_segs;
static int s_foam_nseg;
// the build runs across calls: 0 not started, 1 tracing the shoreline, 2 the shared mesh,
// 3 per-cell display lists, 4 done. each buffer is made once, at stage 0, never re-guarded
// by its own pointer (the edge table is freed halfway through)
static int s_foam_stage;

// distance along every shoreline, so the lace runs with the coast; a closed loop gets a whole number of tiles
static void foam_arcs(Seg* segs, int nseg) {
    int n0 = s_nfp;
    int (*adj)[2] = pi_alloc(sizeof(int) * 2 * n0, 8, "sea");
    u8* seen = pi_alloc(n0, 8, "sea");
    int* order = pi_alloc(sizeof(int) * n0, 8, "sea");
    for (int p = 0; p < n0; p++) adj[p][0] = adj[p][1] = -1;
    for (int s = 0; s < nseg; s++) {
        int e[2] = {segs[s].a, segs[s].b};
        for (int q = 0; q < 2; q++) adj[e[q]][adj[e[q]][0] >= 0] = s;
    }
    for (int pass = 0; pass < 2; pass++)
        for (int start = 0; start < n0; start++) {
            if (seen[start] || (!pass && adj[start][1] >= 0)) continue;
            int p = start, last = -1, n = 0, ring = -1;
            float u = 0;
            for (;;) {
                seen[p] = 1;
                s_fp[p].u = u;
                order[n++] = p;
                int s = adj[p][0] != last ? adj[p][0] : adj[p][1];
                if (s < 0 || s == last) break;
                int q = segs[s].a == p ? segs[s].b : segs[s].a;
                u += sqrtf((s_fp[q].x - s_fp[p].x) * (s_fp[q].x - s_fp[p].x) + (s_fp[q].z - s_fp[p].z) * (s_fp[q].z - s_fp[p].z));
                if (q == start && s_nfp < 8190) {
                    float whole = maxf(1, floorf(u / FOAM_M + 0.5f)) * FOAM_M;
                    for (int k = 0; k < n; k++) s_fp[order[k]].u *= whole / u;
                    s_fp[s_nfp] = s_fp[start];
                    s_fp[s_nfp].u = whole;
                    if (segs[s].a == start) segs[s].a = s_nfp;
                    else segs[s].b = s_nfp;
                    ring = s_nfp++;
                    break;
                }
                if (seen[q]) break;
                last = s;
                p = q;
            }
            int from = order[0];
            for (int k = 3; from >= 0; k += 3) {
                int to = k < n - 1 ? order[k] : ring >= 0 ? ring : order[n - 1];
                if (to != from) s_foam_cseg[s_foam_ncseg++] = (Seg){from, to};
                from = k < n - 1 ? to : -1;
            }
        }
    free(adj); free(seen); free(order);
}

static bool foam_in(const Seg* s, int c) {
    float cell = -2.0f * WT_X0 / FCH, x = (s_fp[s->a].x + s_fp[s->b].x) * 0.5f - WT_X0, z = (s_fp[s->a].z + s_fp[s->b].z) * 0.5f - WT_X0;
    return (int)floorf(x / cell) == c % FCH && (int)floorf(z / cell) == c / FCH;
}

static void foam_cell(const Seg* segs, int nseg, int c) {
    const Seg* set[2] = {s_foam_cseg, segs};
    int ns[2] = {s_foam_ncseg, nseg}, n = 0;
    FoamCell* fc = &s_fc[c];
    fc->box = WBOX_EMPTY;
    for (int p = 0; p < s_nfp; p++) s_foam_at[p] = -1;
    for (int q = 0; q < 2; q++) {
        for (int k = 0; k < ns[q]; k++) {
            const Seg* s = &set[q][k];
            if (!foam_in(s, c)) continue;
            for (int e = 0; e < 2; e++) {
                int p = e ? s->b : s->a;
                if (s_foam_at[p] >= 0) continue;
                s_foam_at[p] = n;
                s_foam_pick[n++] = p;
            }
        }
        if (!q) fc->nlo = n;
    }
    fc->n = n;
    if (!n) return;
    fc->pt = pi_alloc(sizeof(SurfPt) * n, 8, "sea");
    Mesh* m[2];
    for (int q = 1; q >= 0; q--) {
        mb_begin(0);
        for (int k = 0; k < n; k++) {
            const FoamPt* p = &s_fp[s_foam_pick[k]];
            for (int l = 0; l < FOAM_LINES; l++)
                for (int s = 0; s < 2; s++) mb_vert_uv(v3(p->x, 0.05f + 0.01f * l, p->z), v3(0, 1, 0), WHITE, p->u / FOAM_M + l * 0.37f, s);
        }
        for (int k = 0; k < ns[q]; k++) {
            const Seg* s = &set[q][k];
            if (!foam_in(s, c)) continue;
            for (int l = 0; l < FOAM_LINES; l++) {
                u16 a = (s_foam_at[s->a] * FOAM_LINES + l) * 2, b = (s_foam_at[s->b] * FOAM_LINES + l) * 2;
                mb_quad(a, a + 1, b + 1, b);
            }
        }
        m[q] = mb_end();
        wr_box_add(&fc->box, m[q], 4.5f);
        if (!m[q]->nverts) continue;
        if (!fc->pos) { fc->pos = m[q]->pos; fc->clr = m[q]->clr; continue; }
        free(m[q]->pos); free(m[q]->nrm); free(m[q]->clr); free(m[q]->uv);
        m[q]->pos = m[1]->pos; m[q]->nrm = m[1]->nrm; m[q]->clr = m[1]->clr; m[q]->uv = m[1]->uv;
    }
    fc->lo = m[0];
    fc->m = m[1];
    fc->box.lo.y = -0.4f;
    fc->box.hi.y = 1.0f;
    for (int k = 0; k < n; k++) {
        const FoamPt* p = &s_fp[s_foam_pick[k]];
        fc->pt[k] = (SurfPt){p->x, p->z, p->dx, p->dz, p->ph - floorf(p->ph), lerpf(0.12f, 1.05f, p->flat), p->k, p->k * p->flat, p->h1, p->h2};
    }
}

// how far a point is from the walls between bubbles, tileable
static float bubble(float u, float v, int cx, int cy, int seed) {
    static struct { int i, j, seed; float x, y; } memo[16][64];   // a few rows of cells, by where they stand
    float fx = u * cx, fy = v * cy, f1 = 9, f2 = 9;
    int gx = floor_i(fx), gy = floor_i(fy);
    for (int j = gy - 1; j <= gy + 1; j++)
        for (int i = gx - 1; i <= gx + 1; i++) {
            typeof(memo[0][0])* m = &memo[(j + seed / 100) & 15][i & 63];
            if (m->i != i || m->j != j || m->seed != seed) {
                u32 h = wt_hash((i % cx + cx) % cx + seed, (j % cy + cy) % cy);
                *m = (typeof(memo[0][0])){i, j, seed, (float)(h & 1023), (float)((h >> 10) & 1023)};
            }
            float ox = i + 0.05f + 0.9f * m->x / 1023.0f - fx, oy = j + 0.05f + 0.9f * m->y / 1023.0f - fy;
            float d = ox * ox + oy * oy;
            if (d < f1) { f2 = f1; f1 = d; } else if (d < f2) f2 = d;
        }
    return sqrtf(f2) - sqrtf(f1);
}

// foam as a strip along the shore (u) from its leading edge (v = 0) back: solid, then froth, then lace
enum { FMW = 256, FMH = 64 };
static u8* s_foam_px;
static int s_foam_y;
static void foam_row(int y) {
    if (!s_foam_px) s_foam_px = pi_alloc(FMW * FMH * 4, 8, "sea");
    for (int x = 0; x < FMW; x++) {
        float u = (x + 0.5f) / FMW, v = (y + 0.5f) / FMH;
        float wu = u + 0.012f * tnoise(u * 16, v * 4, 16), wv = v + 0.07f * tnoise(u * 16 + 5, v * 4 + 9, 16);
        float big = 1 - smoothstep(0.02f, lerpf(0.4f, 0.16f, v), bubble(wu, wv, 22, 5, 100));
        float fine = 1 - smoothstep(0.0f, 0.5f, bubble(wu, wv, 56, 13, 500));
        float patch = saturate(0.55f + 0.9f * tnoise(u * 8 + 3, v * 2, 8));
        float lead = v - 0.045f * tnoise(u * 12, 0.5f, 12) - 0.02f * tnoise(u * 40, 0.5f, 40);
        float edge = 1 - smoothstep(0.1f, 0.3f, lead);
        float froth = fine * (1 - smoothstep(0.15f, 0.62f, lead)) * 0.8f;
        float lace = big * (0.35f + 0.65f * fine) * patch * (1 - smoothstep(0.45f, 0.98f, v)) * 0.75f;
        float a = maxf(edge * (0.72f + 0.28f * fine), maxf(froth, lace)) * smoothstep(0.015f, 0.09f, lead);
        s_foam_px[(y * FMW + x) * 4 + 3] = (u8)(saturate(a) * 255);
    }
}
static void build_foam_tex(void) {
    tex_create_mip(&s_foam_tex, FMW, FMH, s_foam_px, GX_TF_I8, true, 4);
    free(s_foam_px);
    s_foam_px = NULL;
}

static void build_foam(void) {
    if (s_foam_stage == 4) return;
    if (s_foam_stage == 0) {
        int ne = GVN * GVN * 3;
        s_edge_pt = pi_alloc(sizeof(int) * ne, 8, "sea");
        for (int i = 0; i < ne; i++) s_edge_pt[i] = -1;
        s_fp = pi_alloc(sizeof(FoamPt) * 8192, 8, "sea");
        s_foam_segs = pi_alloc(sizeof(Seg) * 4096, 8, "sea");
        s_foam_nseg = 0;
        s_nfp = 0;
        s_foam_row = 0;
        s_foam_cell = 0;
        s_foam_stage = 1;
    }
    Seg* segs = s_foam_segs;
    int nseg = s_foam_nseg;
    u64 t0 = gettime();
    // marching triangles a few rows per call, the meshes once the shoreline is traced
    for (; s_foam_stage == 1 && s_foam_row < WT_N; s_foam_row++) {
        if (wr_ms_since(t0) > 4.0f) { s_foam_nseg = nseg; s_foam_again = true; return; }
        int j = s_foam_row;
        for (int i = 0; i < WT_N && s_nfp < 8000; i++) {
            float h00 = wt_grid(i, j), h10 = wt_grid(i + 1, j), h01 = wt_grid(i, j + 1), h11 = wt_grid(i + 1, j + 1);
            bool any_pos = h00 > 0 || h10 > 0 || h01 > 0 || h11 > 0, any_neg = h00 <= 0 || h10 <= 0 || h01 <= 0 || h11 <= 0;
            if (!any_pos || !any_neg) continue;
            if (((i + j) & 1) == 0) {
                int ai[3] = {i, i, i + 1}, aj[3] = {j, j + 1, j + 1}, ae[3] = {eid_v(i, j), eid_h(i, j + 1), eid_d(i, j)};
                tri_cross(ai, aj, ae, segs, &nseg);
                int bi[3] = {i, i + 1, i + 1}, bj[3] = {j, j + 1, j}, be[3] = {eid_d(i, j), eid_v(i + 1, j), eid_h(i, j)};
                tri_cross(bi, bj, be, segs, &nseg);
            } else {
                int ai[3] = {i, i, i + 1}, aj[3] = {j, j + 1, j}, ae[3] = {eid_v(i, j), eid_d(i, j), eid_h(i, j)};
                tri_cross(ai, aj, ae, segs, &nseg);
                int bi[3] = {i + 1, i, i + 1}, bj[3] = {j, j + 1, j + 1}, be[3] = {eid_d(i, j), eid_h(i, j + 1), eid_v(i + 1, j)};
                tri_cross(bi, bj, be, segs, &nseg);
            }
        }
    }
    if (s_foam_stage == 1) s_foam_stage = 2;
    if (s_foam_stage == 2) {
        s_foam_stage = 3;
        s_foam_nseg = nseg;
        free(s_edge_pt);
        s_edge_pt = NULL;
        s_foam_cseg = pi_alloc(sizeof(Seg) * (s_nfp + 1), 8, "sea");
        s_foam_ncseg = 0;
        foam_arcs(segs, nseg);
        s_foam_at = pi_alloc(sizeof(s16) * s_nfp, 8, "sea");
        s_foam_pick = pi_alloc(sizeof(s16) * s_nfp, 8, "sea");
        s_foam_again = true;
        return;
    }
    // one mesh per cell of shore so what is off screen is neither drawn nor moved, a few cells per call
    for (; s_foam_cell < FCH * FCH; s_foam_cell++) {
        if (wr_ms_since(t0) > 4.0f) { s_foam_again = true; return; }
        foam_cell(segs, nseg, s_foam_cell);
    }
    free(s_foam_cseg);
    free(s_foam_at);
    free(s_foam_pick);
    free(segs);
    free(s_fp);
    s_fp = NULL;
    s_foam_segs = NULL;
    s_foam_stage = 4;
    // every segment lands in exactly one cell
    u32 cell_tris = 0;
    for (int c = 0; c < FCH * FCH; c++) cell_tris += s_fc[c].m ? s_fc[c].m->ntris : 0;
    test_expect(nseg > 0 && cell_tris == (u32)nseg * FOAM_LINES * 2, "shore foam inconsistent: %d segments, %u tris in cells", nseg, (unsigned)cell_tris);
    test_log("world: shore foam %d points, %d segments, %u tris", s_nfp, nseg, (unsigned)cell_tris);
}

// wind ripples on open water: no wave is longer than a sixth of the tile, so nothing stands out and repeats from the air
enum { RIP = 256, RIP_W = 44 };
#define RIP_M 11.0f                   // metres one tile covers
static float *s_rip, *s_rip_sx, *s_rip_cx;
static float s_rip_kz[RIP_W], s_rip_a[RIP_W];
static int s_rip_row;
static bool s_rip_done;

static void ripple_setup(void) {
    s_rip = pi_alloc(sizeof(float) * RIP * RIP, 8, "sea");
    s_rip_sx = pi_alloc(sizeof(float) * RIP_W * RIP * 2, 8, "sea");
    s_rip_cx = s_rip_sx + RIP_W * RIP;
    Rng r = {0x5ea5eed};
    for (int w = 0; w < RIP_W; w++) {
        // short waves spread wider round the wind than long ones
        float t = (w + 0.5f) / RIP_W, k = 6.0f * powf(7.5f, t);
        float th = 0.9f + (rng_f(&r) + rng_f(&r) - 1) * lerpf(0.75f, 1.5f, t), ph = rng_range(&r, 0, TAU_F);
        float kx = floorf(k * cosf(th) + 0.5f);
        s_rip_kz[w] = floorf(k * sinf(th) + 0.5f);
        s_rip_a[w] = powf(k, -0.42f);
        for (int x = 0; x < RIP; x++) {
            s_rip_sx[w * RIP + x] = sinf(TAU_F * kx * x / RIP + ph);
            s_rip_cx[w * RIP + x] = cosf(TAU_F * kx * x / RIP + ph);
        }
    }
}

static void ripple_row(int y) {
    if (y == 0) ripple_setup();
    float* f = &s_rip[y * RIP];
    memset(f, 0, sizeof(float) * RIP);
    for (int w = 0; w < RIP_W; w++) {
        float a = TAU_F * s_rip_kz[w] * y / RIP, c = cosf(a) * s_rip_a[w], s = sinf(a) * s_rip_a[w];
        const float *sx = &s_rip_sx[w * RIP], *cx = &s_rip_cx[w * RIP];
        for (int x = 0; x < RIP; x++) f[x] += sx[x] * c + cx[x] * s;
    }
}

static void build_ripple(void) {
    const int n = RIP * RIP;
    float var = 0, mean = 0;
    for (int w = 0; w < RIP_W; w++) var += 0.5f * s_rip_a[w] * s_rip_a[w];
    float k = 1.0f / sqrtf(var);
    // crests sharper than troughs, and a mean of exactly mid grey so it only modulates
    for (int i = 0; i < n; i++) { float v = s_rip[i] * k; s_rip[i] = v + 0.2f * v * v; mean += s_rip[i]; }
    mean /= n;
    u8* img = pi_alloc(n, 8, "sea");
    for (int i = 0; i < n; i++) img[i] = (u8)clampf(127.5f + (s_rip[i] - mean) * 36, 0, 255);
    wr_tex_mip_i8_fade(&s_ripple, RIP, RIP, img, 8, 0.85f);
    free(img);
    free(s_rip);
    free(s_rip_sx);
    s_rip = s_rip_sx = s_rip_cx = NULL;
}

// ---------------------------------------------------------------- the river and its fall

#define RV_STEPS 4                    // pools between short drops, not one long ramp
#define RV_END 0.95f                  // where the last drop meets the bay
#define RV_MAX 1.22f                  // the stream dissolves into the bay past its last point

static float river_step(float t, float* f) {
    float x = saturate(t / RV_END) * RV_STEPS, i = floorf(x);
    *f = x - i;
    return i;
}
static float river_y(float t) {
    float f, i = river_step(t, &f), line = saturate(t / RV_END);
    float s = (i + 0.34f * f + 0.66f * smoothstep(0.55f, 1.0f, f)) / RV_STEPS;
    return lerpf(wt_river_level(0), 0.06f, minf(lerpf(s, line, smoothstep(0.45f, 0.9f, line)), 1));
}

static float s_river_len;
static V3 river_at(float t, V3* side) {
    float total = 0, seg[WT_RIVER_N], acc = 0;
    for (int i = 0; i + 1 < WT_RIVER_N; i++) {
        seg[i] = sqrtf((g_river[i + 1].x - g_river[i].x) * (g_river[i + 1].x - g_river[i].x) + (g_river[i + 1].z - g_river[i].z) * (g_river[i + 1].z - g_river[i].z));
        total += seg[i];
    }
    s_river_len = total;
    int i = 0;
    while (i < WT_RIVER_N - 2 && acc + seg[i] < t * total) acc += seg[i++];
    float f = (t * total - acc) / seg[i];
    V3 tg = v3_norm(v3(g_river[i + 1].x - g_river[i].x, 0, g_river[i + 1].z - g_river[i].z));
    // round the corners so the banks do not kink
    if (i + 1 < WT_RIVER_N - 1 && f > 0.5f) tg = v3_norm(v3_lerp(tg, v3_norm(v3(g_river[i + 2].x - g_river[i + 1].x, 0, g_river[i + 2].z - g_river[i + 1].z)), f - 0.5f));
    if (i > 0 && f < 0.5f) tg = v3_norm(v3_lerp(tg, v3_norm(v3(g_river[i].x - g_river[i - 1].x, 0, g_river[i].z - g_river[i - 1].z)), 0.5f - f));
    *side = v3(-tg.z, 0, tg.x);
    return v3(lerpf(g_river[i].x, g_river[i + 1].x, f), river_y(t), lerpf(g_river[i].z, g_river[i + 1].z, f));
}

// a row of the stream: its middle, and how far to either side the bank rises through the surface
static V3 river_row(float t, V3* sd, float d[2]) {
    V3 p = river_at(t, sd);
    float half = wt_river_half(minf(t, 1));
    for (int q = 0; q < 2; q++) {
        float s = q ? 1.0f : -1.0f;
        for (d[q] = 0.8f; d[q] < half + 0.7f; d[q] += 0.08f)
            if (wt_height(p.x + sd->x * d[q] * s, p.z + sd->z * d[q] * s) > p.y + 0.02f) break;
        d[q] += 0.1f;
    }
    return p;
}

// what the water does along the river (v) and from bank to bank (u): i = how much it froths, a = cover
enum { RM_W = 32, RM_H = 128 };
static u8* s_rmap_px;
static int s_rmap_y;
static bool s_rmap_done;
static void river_map_row(int y) {
    const int W = RM_W, H = RM_H;
    if (!s_rmap_px) s_rmap_px = pi_alloc(W * H * 4, 8, "sea");
    float t = (y + 0.5f) / H * RV_MAX, d[2];
    V3 sd, mid = river_row(t, &sd, d);
    for (int x = 0; x < W; x++) {
        float u = (x + 0.5f) / W, o = lerpf(-d[0], d[1], u), bank = minf(u, 1 - u), f;
        float i = river_step(t, &f);
        // a drop runs unevenly from bank to bank, and its froth trails off into the pool below
        float ragged = 0.2f * tnoise(u * 3, i + 2, 64), g = f + ragged;
        float w = 0.5f * (1 - smoothstep(0.02f, 0.12f + 0.05f * tnoise(u * 4, 1, 64), t));
        if (t < RV_END) w = maxf(w, 0.2f * smoothstep(0.6f, 0.92f, g) * smoothstep(1.02f, 0.94f, g));
        if (i > 0) { float q = saturate((t < RV_END ? g : (t - RV_END) * 4) / 0.42f); w = maxf(w, 0.27f * (1 - q) * (1 - q)); }
        w *= 1 + 0.5f * tnoise(u * 5, t * 34, 64);
        w += 0.07f * saturate(tnoise(u * 3, t * 15, 64) + 0.5f * tnoise(u * 7, t * 41, 128) - 0.35f);
        // it covers its bed from bank to bank, and dissolves where the bay already lies over the sand
        float bay = smoothstep(0.03f, -0.2f, wt_height(mid.x + sd.x * o, mid.z + sd.z * o));
        float a = 0.86f * (1 - bay * smoothstep(0.86f, RV_MAX - 0.02f, t)) * (1 - smoothstep(RV_MAX - 0.1f, RV_MAX - 0.02f, t));
        a *= smoothstep(0.0f, lerpf(0.09f, 0.36f, bay * smoothstep(0.74f, 0.98f, t)), bank);
        u8* q = s_rmap_px + (y * W + x) * 4;
        q[0] = q[1] = q[2] = (u8)(saturate(w) * 255);
        q[3] = (u8)(saturate(a) * 255);
    }
}

static void build_river_map(void) {
    tex_create(&s_river_map, RM_W, RM_H, s_rmap_px, GX_TF_IA8, false, true);
    free(s_rmap_px);
    s_rmap_px = NULL;
}

static void build_river(void) {
    static const float ROW[6] = {0.0f, 0.32f, 0.6f, 0.72f, 0.83f, 0.92f};
    static const float ACROSS[5] = {0, 0.2f, 0.5f, 0.8f, 1};
    enum { ROWS = RV_STEPS * 6 + 5 };
    mb_begin(0);
    for (int k = 0; k < ROWS; k++) {
        float t = k < RV_STEPS * 6 ? (k / 6 + ROW[k % 6]) / RV_STEPS * RV_END : lerpf(RV_END, RV_MAX, (k - RV_STEPS * 6) / 4.0f);
        float d[2];
        V3 sd, p = river_row(t, &sd, d);
        u8 c = (u8)(255 * saturate(t / RV_END));
        for (int a = 0; a < 5; a++) {
            float o = lerpf(-d[0], d[1], ACROSS[a]);
            V3 v = v3_add(p, v3_scale(sd, o));
            // where a bank is missing the sheet thins down to the ground instead of hanging over it
            if ((a == 0 || a == 4) && t < 1) v.y = clampf(wt_height(v.x, v.z) + 0.03f, 0.05f, v.y);
            mb_vert_uv(v, v3(0, 1, 0), rgb(c, c, c), ACROSS[a], t / RV_MAX);
        }
    }
    for (int k = 0; k + 1 < ROWS; k++)
        for (int a = 0; a < 4; a++) {
            u16 q = k * 5 + a;
            mb_quad(q, q + 5, q + 6, q + 1);
        }
    s_river = mb_end();
    // waterfall: march back from the pool until the cliff tops out, then hang a ribbon over it
    V3 head = v3(g_river[0].x, 0, g_river[0].z);
    V3 back = v3_norm(v3(g_river[0].x - g_river[1].x, 0, g_river[0].z - g_river[1].z));
    float lip_d = 3, prev = world_island_height(head.x, head.z);
    for (float d = 2.0f; d < 18; d += 0.5f) {
        V3 q = v3_add(head, v3_scale(back, d));
        float h = world_island_height(q.x, q.z);
        if (d > 3 && h - prev < 0.9f) { lip_d = d - 0.5f; break; }
        prev = h;
        lip_d = d;
    }
    V3 top = v3_add(head, v3_scale(back, lip_d));
    top.y = world_island_height(top.x, top.z) + 0.25f;
    V3 base = v3_add(head, v3_scale(back, 1.0f));
    base.y = wt_river_level(0);
    s_fall_top = top;
    s_fall_base = base;
    V3 side = v3(-back.z, 0, back.x);
    for (int layer = 0; layer < 2; layer++) {
        const int M = 14, C = 5;
        static const float COLA[5] = {0.0f, 0.72f, 0.95f, 0.72f, 0.0f}, COLX[5] = {-1, -0.5f, 0, 0.5f, 1};
        float push = layer ? 0.55f : 0.0f, wk = layer ? 0.8f : 1.0f;
        mb_begin(0);
        for (int k = 0; k <= M; k++) {
            float s = (float)k / M;
            V3 p = v3_lerp(top, base, s);
            // the water leaves the lip forward and falls in a gentle curve; the sheet bulges
            // outward in the middle so it reads as falling volume rather than a strip
            p = v3_add(p, v3_scale(back, -sinf(PI_F * s) * 0.9f - 0.4f + push));
            // nearly parallel sides: a flaring sheet read as two wings of spray
            float hw = lerpf(1.2f, 1.5f, s) * wk;
            for (int c = 0; c < C; c++) {
                float bulge = (1 - COLX[c] * COLX[c]) * 0.35f;
                V3 q = v3_add(v3_add(p, v3_scale(side, COLX[c] * hw)), v3_scale(back, -bulge));
                u8 a = (u8)(255 * COLA[c] * lerpf(0.95f, 0.8f, s) * (layer ? 0.7f : 1.0f));
                // rgb is the whitewater amount: a bright lip where it rolls over the edge and churn
                // at the foot; in between the flow shader keeps the hour's tint
                u8 ww = (u8)(255 * maxf(smoothstep(0.14f, 0.0f, s) * 0.85f, smoothstep(0.78f, 1.0f, s) * 0.7f));
                mb_vert_uv(q, v3_scale(back, -1), rgba(ww, ww, ww, a), (float)c / (C - 1), s * (top.y - base.y) / 3.0f);
            }
        }
        for (int k = 0; k < M; k++)
            for (int c = 0; c < C - 1; c++) {
                u16 a = k * C + c;
                mb_quad(a, a + C, a + C + 1, a + 1);
            }
        if (layer) s_fall_back = mb_end();
        else s_fall = mb_end();
    }
    {
        static u8 px[64 * 64 * 4];
        for (int y = 0; y < 64; y++)
            for (int x = 0; x < 64; x++) {
                float dx = (x + 0.5f) / 32.0f - 1, dy = (y + 0.5f) / 32.0f - 1, r = sqrtf(dx * dx + dy * dy);
                float a = smoothstep(0.6f, 0.8f, r) * (1 - smoothstep(0.82f, 0.99f, r));
                u8* q = px + (y * 64 + x) * 4;
                q[0] = q[1] = q[2] = 255;
                q[3] = (u8)(a * 255);
            }
        tex_create(&s_tex_ripple, 64, 64, px, GX_TF_IA8, false, true);
    }
    test_log("world: river %u tris, waterfall %.1f high", (unsigned)s_river->ntris, top.y - base.y);
}

// falling water: bright vertical streaks of varying width
static void build_streak(void) {
    enum { S = 64 };
    u8* img = pi_alloc(S * S, 8, "sea");
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            float u = (float)x / S, v = (float)y / S;
            float a = 0;
            for (int k = 0; k < 4; k++) {
                float f = 3 << k;
                a += sinf(TAU_F * (u * f + 0.3f * sinf(TAU_F * v + k))) * (0.6f / (k + 1));
            }
            float n = (wt_hash(x, y / 4 + 900) & 255) / 255.0f - 0.5f;
            img[y * S + x] = (u8)clampf(128 + a * 70 + n * 40, 0, 255);
        }
    wr_tex_mip_i8(&s_streak, S, S, img, 6);
    free(img);
}

// looked up by view depth: i = how much sky the surface reflects (s), a = how much ripple is left (t)
static void build_depth_tex(void) {
    enum { W = 64, H = 32 };
    u8* px = pi_alloc(W * H * 4, 8, "sea");
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float s = (x + 0.5f) / W, t = (y + 0.5f) / H;
            u8* p = px + (y * W + x) * 4;
            p[0] = p[1] = p[2] = (u8)(powf(smoothstep(0.06f, 1.0f, s), 1.3f) * 0.62f * 255);
            p[3] = y == H - 1 ? 0 : (u8)((1 - smoothstep(0.05f, 1.0f, t)) * 255);
        }
    tex_create(&s_depth_tex, W, H, px, GX_TF_IA8, false, true);
    free(px);
}

// looked up by distance over the height of the eye: a flat view goes through metres of water, so it hides the bed
static void build_cover_tex(void) {
    enum { W = 64, H = 4 };
    u8 px[W * H * 4];
    for (int i = 0; i < W * H; i++) px[i * 4 + 3] = (u8)(smoothstep(0.24f, 0.64f, (i % W + 0.5f) / W) * 255);
    tex_create(&s_cover_tex, W, H, px, GX_TF_I8, false, true);
}

static void build_surf(void) {
    for (int i = 0; i <= SURF_N; i++) {
        float c = (float)i / SURF_N;
        // the wash: a quick run up the sand, then a slow slide back while it thins to lace
        s_surf[i][0] = sinf((c < 0.3f ? c / 0.3f : 1 + (c - 0.3f) / 0.7f) * PI_F * 0.5f);
        s_surf[i][1] = c < 0.3f ? lerpf(0.3f, 0.98f, smoothstep(0, 0.16f, c)) : lerpf(0.98f, 0.3f, (c - 0.3f) / 0.7f);
        // the next wave comes in from a few metres out and breaks as the wash starts
        s_surf[i][2] = smoothstep(0.1f, 0.65f, c) * smoothstep(1.0f, 0.9f, c) * 0.85f;
    }
}

static int s_bstep, s_bchunk;
static bool s_foam_drawn;
bool ws_build_step(void) {
    static void (*const STEPS[])(void) = {build_depth_tex, build_cover_tex, build_surf, build_streak, build_foam_tex, build_ripple, build_river_map, build_river, build_near_log,
                                          build_far, build_foam};
    // the foam, ripple and stream maps are computed a few rows per call before their finishing steps
    if (s_bstep == 4 && !s_foam_drawn && !(s_foam_drawn = wr_rows(&s_foam_y, FMH, foam_row))) return false;
    if (s_bstep == 5 && !s_rip_done && !(s_rip_done = wr_rows(&s_rip_row, RIP, ripple_row))) return false;
    if (s_bstep == 6 && !s_rmap_done && !(s_rmap_done = wr_rows(&s_rmap_y, RM_H, river_map_row))) return false;
    // the near grid chunks go one at a time
    if (s_bstep == 8 && s_bchunk < SCH * SCH) { build_near_chunk(s_bchunk++); return false; }
    s_foam_again = false;
    if (s_bstep < (int)ARRAY_LEN(STEPS)) STEPS[s_bstep]();
    if (!s_foam_again) s_bstep++;
    return s_bstep >= (int)ARRAY_LEN(STEPS);
}

// ---------------------------------------------------------------- per time of day

// the sun on a rippled sea: s = how far to its side a point lies, t = how steeply it is seen, over the distance toward it
#define SUN_S 0.6f
#define SUN_T 2.0f
#define SUN_T0 (1.0f / 128)
static void bake_sunpath(void) {
    enum { W = 64, H = 64 };
    static u8 px[W * H * 4];
    V3 sun = v3_scale(g_wp.sun_dir, -1);
    float sy = maxf(sun.y, 0.17f), sf = sqrtf(maxf(1 - sy * sy, 0));
    for (int y = 0; y < H; y++) {
        float vt = maxf(((y + 0.5f) / H - SUN_T0) * SUN_T, 0);
        for (int x = 0; x < W / 2; x++) {
            float vs = (1 - (x + 0.5f) / (W / 2)) * SUN_S, il = 1.0f / sqrtf(1 + vt * vt + vs * vs);
            float hy = sy + vt * il, hx = (sf - il) / hy, hz = vs * il / hy;
            float q = 1 + (hx * hx + hz * hz) * 9.0f;
            float a = x == 0 || y == H - 1 ? 0 : 1.0f / (q * q * q);
            u8 v = (u8)(saturate(a * smoothstep(1.0f, 0.75f, vs / SUN_S)) * 255);
            px[(y * W + x) * 4 + 3] = px[(y * W + W - 1 - x) * 4 + 3] = v;
        }
    }
    if (!s_sunpath.data) tex_create(&s_sunpath, W, H, px, GX_TF_I8, false, true);
    else tex_update(&s_sunpath, px);
}

void ws_bake(void) {
    bake_sunpath();
    GXColor sh = g_wp.sea_shallow, dp = g_wp.sea_deep;
    for (int c = 0; c < SCH * SCH; c++) {
        SeaChunk* ch = &s_ch[c];
        ch->clear = false;
        for (int j = 0; j < SCV; j++)
            for (int i = 0; i < SCV; i++) {
                float d = ch->depth[j * SCV + i], rim = maxf(fabsf(grid_x(ch->i0 + i)), fabsf(grid_x(ch->j0 + j)));
                // the rim matches the far band, which knows only deep water
                float t = maxf(smoothstep(-0.2f, 7.0f, d), smoothstep(SEA_EXT - 34, SEA_EXT - 6, rim));
                t = t * (1.6f - 0.6f * t);
                GXColor col = color_lerp(sh, dp, t);
                // a little of the sky's color reflects off the water, more where it is deep
                GXColor rc = color_lerp(col, g_wp.sky_horizon, 0.08f + 0.12f * t);
                rc.a = col.a;
                col = rc;
                if (d < 1.2f) col = color_lerp(col, g_wp.sea_foam, smoothstep(1.2f, -0.2f, d) * 0.35f);
                // past the terrain grid there is no sea floor under the water to show through
                float open = smoothstep(-WT_X0 - 14, -WT_X0 - 2, rim);
                col.a = (u8)lerpf(col.a, 255, maxf(smoothstep(3.0f, 4.6f, d), open));
                // the bed's colour goes into the water too, or it turns neon where a flat view hides the bed
                GXColor bed = wt_floor_color(-maxf(d, 0));
                bed.a = col.a;
                ch->clear |= col.a < 255;
                col = color_lerp(col, bed, (1 - col.a / 255.0f) * 0.5f);
                // leaves room for a wave to brighten it
                u32 base = ((u32)minf(col.r, 230) << 24) | ((u32)minf(col.g, 230) << 16) | ((u32)minf(col.b, 230) << 8) | col.a;
                ch->pt[j * SCV + i].base = base;
                if (ch->m->nverts) ((u32*)ch->m->clr)[j * SCV + i] = base;
            }
        if (ch->m->nverts) DCFlushRange(ch->m->clr, ch->m->nverts * 4);
        ch->done = ch->tinted = 0;
    }
    for (int c = 0; c < FCH * FCH; c++) {
        FoamCell* fc = &s_fc[c];
        for (int k = 0; k < fc->n * FOAM_LINES * 2; k++) {
            u8* q = &fc->clr[k * 4];
            q[0] = g_wp.sea_foam.r; q[1] = g_wp.sea_foam.g; q[2] = g_wp.sea_foam.b;
        }
        fc->done = 0;
    }
    for (int f = 0; f < 5; f++) {
        Mesh* m = f < 4 ? s_far[f] : s_far_lo;
        GXColor fc = color_lerp(dp, g_wp.sky_horizon, 0.2f);
        for (int i = 0; i < m->nverts; i++) {
            u8* p = &m->clr[i * 4];
            p[0] = fc.r; p[1] = fc.g; p[2] = fc.b; p[3] = 255;
        }
        DCFlushRange(m->clr, m->nverts * 4);
    }
}

// ---------------------------------------------------------------- animation

static inline float wave_sum(const WavePt* p, const f32* w) {
    const f32* v = p->v;
    return v[0] * w[0] + v[1] * w[1] + v[2] * w[2] + v[3] * w[3] + v[4] * w[4] + v[5] * w[5];
}

float ws_wave(float x, float z) {
    float gx = (x + SEA_EXT) / SCELL, gz = (z + SEA_EXT) / SCELL;
    if (!(gx >= 0 && gz >= 0 && gx < SN && gz < SN)) return 0;
    int i = (int)gx, j = (int)gz;
    const SeaChunk* c = &s_ch[(j / SCC) * SCH + i / SCC];
    if (!c->live) return 0;
    float fx = gx - i, fz = gz - j;
    const WavePt* p = &c->pt[(j - c->j0) * SCV + i - c->i0];
    float a = wave_sum(p, s_wy), b = wave_sum(p + SCV, s_wy), d = wave_sum(p + 1, s_wy), e = wave_sum(p + SCV + 1, s_wy);
    // cells are split from corner (0, 0) to corner (1, 1)
    return fz > fx ? a + (b - a) * fz + (e - b) * fx : a + (d - a) * fx + (e - d) * fz;
}

// moves the points a chunk's lod draws, once per tick; a chunk nobody sees costs nothing
static void move_chunk(SeaChunk* ch, int id, int lod) {
    int n = ch->n[lod], from = ch->tick == s_tick ? ch->done : 0;
    if (from >= n) return;
    if (from) GX_InvVtxCache();   // another view has drawn part of it, with old neighbors in the same cache lines
    // colours drift slowly: each chunk renews them every other frame
    bool tint = ch->tinted < n || s_tick - ch->tint_tick > 2 || ((s_tick + id) & 1);
    f32* pos = ch->m->pos;
    u32* clr = (u32*)ch->m->clr;
    u32 frb = ((u32)g_wp.sea_foam.r << 16) | g_wp.sea_foam.b, fg = g_wp.sea_foam.g;
    for (int q = from; q < n; q++) {
        int k = ch->ord[q];
        const WavePt* p = &ch->pt[k];
        float y = wave_sum(p, s_wy);
        pos[k * 3 + 1] = y;
        if (!tint) continue;
        // the sea is drawn unlit: slope toward the sun brightens, a crest whitens
        u32 b = (u32)(256 + clampf(wave_sum(p, s_ws), -0.07f * 256, 0.09f * 256)), a = p->base & 255;
        u32 rb = (((p->base >> 8) & 0xff00ff) * b >> 8) & 0xff00ff, g = ((p->base >> 16) & 255) * b >> 8;
        float e = y * p->inv - 0.35f / 0.6f;
        if (e > 0) {
            e = minf(e, 1);
            u32 w = (u32)(e * e * (3 - 2 * e) * ch->amp[k] * 25.6f);
            rb = ((rb * (256 - w) + frb * w) >> 8) & 0xff00ff;
            g = (g * (256 - w) + fg * w) >> 8;
            a += w * 200 >> 8;
            if (a > 255) a = 255;
        }
        clr[k] = rb << 8 | g << 16 | a;
    }
    DCStoreRange(pos, ch->m->nverts * 12);
    if (tint) {
        DCStoreRange(clr, ch->m->nverts * 4);
        ch->tint_tick = s_tick;
        ch->tinted = n;
    }
    ch->tick = s_tick;
    ch->done = n;
}

static u16 s_foam_fence;

static void move_foam(FoamCell* fc, int id, bool far, float fade, V3 eye) {
    int n = far ? fc->nlo : fc->n;
    bool again = fc->seen == s_tick;     // another view has drawn it this frame
    fc->seen = s_tick;
    if (again) fc->shared = s_tick;
    // the nearest view of the frame decides how strong it is
    if (fc->tick == s_tick && fc->done >= n && fade <= fc->fade) return;
    // far lace can do with every other frame, unless two views would take turns with it
    if (far && s_tick - fc->tick == 1 && s_tick - fc->shared > 1 && fc->done >= n && ((s_tick + id) & 1)) return;
    if (again) gfx_fence_wait(s_foam_fence);   // that view still draws these points
    GX_InvVtxCache();
    float t = g_wt * (1.0f / SURF_T), ka = fade * g_wp.sea_foam.a;
    t -= floorf(t);
    for (int q = 0; q < n; q++) {
        const SurfPt* f = &fc->pt[q];
        f32* p = &fc->pos[q * FOAM_LINES * 6];
        u8* k = &fc->clr[q * FOAM_LINES * 8];
        float c = t + f->ph;
        if (c >= 1) c -= 1;
        float s = c * SURF_N;
        int i = (int)s;
        const f32 *a = s_surf[i], *b = s_surf[i + 1];
        s -= i;
        // seen small, the wash up the sand is a thin bright line over a wet one, like a kerb: it lies lower there
        float ex = f->x - eye.x, ez = f->z - eye.z, near = 1 / (1 + (ex * ex + ez * ez) * (1.0f / 1600));
        float run = f->run * near * (a[0] + (b[0] - a[0]) * s), up = 0.06f + run;
        float q1 = 0.36f - 0.25f * run, q2 = 3.4f - 3.3f * c, q3 = q2 + 0.35f + 0.5f * c;
        p[0] = f->x - f->dx * up;
        p[1] = 0.05f + (up < 0.5f ? f->h1 * 2 * up : f->h1 + (f->h2 - f->h1) * (up - 0.5f) * (1 / 0.6f));
        p[2] = f->z - f->dz * up;
        p[3] = f->x + f->dx * q1;
        p[5] = f->z + f->dz * q1;
        p[6] = f->x + f->dx * q2;
        p[8] = f->z + f->dz * q2;
        p[9] = f->x + f->dx * q3;
        p[11] = f->z + f->dz * q3;
        k[3] = k[7] = (u8)((a[1] + (b[1] - a[1]) * s) * f->k0 * ka);
        k[11] = k[15] = (u8)((a[2] + (b[2] - a[2]) * s) * f->k1 * ka);
    }
    DCStoreRange(fc->pos, n * FOAM_LINES * 24);
    DCStoreRange(fc->clr, n * FOAM_LINES * 8);
    fc->tick = s_tick;
    fc->done = n;
    fc->fade = fade;
}

// only the weights change with time; chunks and foam move when a view draws them
void ws_update(void) {
    s_tick++;
    for (int w = 0; w < 3; w++) {
        float a = fmodf(WAVES[w].w * g_wt, TAU_F), s = sinf(a), c = cosf(a);
        float k = (WAVES[w].kx * g_wp.sun_dir.x + WAVES[w].kz * g_wp.sun_dir.z) * 3.3f * 256;
        s_wy[w] = c; s_wy[w + 3] = s;
        s_ws[w] = -s * k; s_ws[w + 3] = c * k;
    }
}

// ---------------------------------------------------------------- draw

static void tev_in(u8 st, u8 a, u8 b, u8 c, u8 d) {
    GX_SetTevSwapMode(st, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(st, a, b, c, d);
}
static void tev_out(u8 st, u8 bias, u8 scale, bool clamp, u8 reg) {
    GX_SetTevColorOp(st, GX_TEV_ADD, bias, scale, clamp ? GX_TRUE : GX_FALSE, reg);
}
// alpha = a * b + d, always into the previous-stage register
static void tev_alpha(u8 st, u8 b, u8 c, u8 d) {
    GX_SetTevAlphaIn(st, GX_CA_ZERO, b, c, d);
    GX_SetTevAlphaOp(st, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}
static void chan_vertex(void) {
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
}

static WBox at_level(WBox b, float level) {
    b.lo.y += level;
    b.hi.y += level;
    return b;
}

static void draw_foam(Mtx model, float level) {
    // a hair nearer along the line of sight, or the coarser shore of the distance swallows pieces of it
    V3 eye = wr_eye();
    Mtx pull, m;
    guMtxScale(pull, 0.99f, 0.99f, 0.99f);
    guMtxTransApply(pull, pull, eye.x * 0.01f, eye.y * 0.01f, eye.z * 0.01f);
    guMtxConcat(pull, model, m);
    wr_load_model(m);
    chan_vertex();
    GX_SetNumTexGens(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    tex_bind(&s_foam_tex, GX_TEXMAP0);
    GX_SetNumTevStages(1);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    tev_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_RASC);
    tev_out(GX_TEVSTAGE0, GX_TB_ZERO, GX_CS_SCALE_1, true, GX_TEVPREV);
    tev_alpha(GX_TEVSTAGE0, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
    gfx_cull(GX_CULL_NONE);
    float reach = FOAM_FAR * wr_lod();
    for (int c = 0; c < FCH * FCH; c++) {
        FoamCell* fc = &s_fc[c];
        if (!fc->n) continue;
        WBox b = at_level(fc->box, level);
        float d = wr_box_dist(&b);
        if (d > reach || !wr_box_visible(&b)) continue;
        bool far = d > 34 * wr_lod();
        Mesh* f = far ? fc->lo : fc->m;
        if (!f->ntris) continue;
        // comes up with distance instead of switching on
        move_foam(fc, c, far, smoothstep(reach, reach * 0.7f, d), eye);
        wr_bind(f, f->pos, f->clr);
        GX_CallDispList(f->dl, f->dl_size);
        wr_count_tris(f->ntris);
        wr_stat(WS_FOAM, f);
    }
    s_foam_fence = gfx_fence();
    gfx_cull(GX_CULL_BACK);
}

// how far ripples carry before they melt into flat colour
static float ripple_reach(float height) { return clampf(80 + height * 2.4f, 80, 320); }

#define GLINT_K 0.41f                 // ripple height (0..1) above which a facet catches the sun
static GXColor s_glint;
static float s_glint_k;
static V3 s_sun_az;                   // where the sun stands, along the water

// texture matrices every sea draw shares: two ripple layers, view depth and the direction to the sun
static void sea_coords(float level) {
    const Camera* cam = gfx_current_camera();
    float h = maxf(cam->eye.y - level, 0.05f);
    Mtx a = {{1.0f / RIP_M, 0, 0, wr_scroll(0.019f)}, {0, 0, 1.0f / RIP_M, wr_scroll(0.028f)}, {0, 0, 0, 1}};
    // the second layer at another scale and heading, so the pair never lines up into a pattern
    Mtx b = {{0.809f / 4.7f, 0, 0.588f / 4.7f, -wr_scroll(0.055f)}, {-0.588f / 4.7f, 0, 0.809f / 4.7f, wr_scroll(0.071f)}, {0, 0, 0, 1}};
    GX_LoadTexMtxImm(a, GX_TEXMTX0, GX_MTX2x4);
    GX_LoadTexMtxImm(b, GX_TEXMTX1, GX_MTX2x4);
    Mtx view, model, mv;
    gfx_view_mtx(view);
    mtx_trs(model, v3(0, level, 0), 0, v3(1, 1, 1));
    guMtxConcat(view, model, mv);
    // farther (more grazing) water leans toward the sky colour
    float D = 1.0f / clampf(h * 7.0f, 25.0f, 600.0f), R = 1.0f / ripple_reach(h);
    Mtx d = {{-mv[2][0] * D, -mv[2][1] * D, -mv[2][2] * D, -mv[2][3] * D}, {-mv[2][0] * R, -mv[2][1] * R, -mv[2][2] * R, -mv[2][3] * R}, {0, 0, 0, 1}};
    GX_LoadTexMtxImm(d, GX_TEXMTX2, GX_MTX2x4);
    float C = 1.0f / (h * 8.0f);
    Mtx g = {{-mv[2][0] * C, -mv[2][1] * C, -mv[2][2] * C, -mv[2][3] * C}, {0, 0, 0, 0.5f}, {0, 0, 0, 1}};
    GX_LoadTexMtxImm(g, GX_TEXMTX4, GX_MTX2x4);
    V3 az = v3_norm(v3(-g_wp.sun_dir.x, 0, -g_wp.sun_dir.z)), sd = v3(-az.z, 0, az.x), e = cam->eye;
    s_sun_az = az;
    float fe = -(e.x * az.x + e.z * az.z), le = -(e.x * sd.x + e.z * sd.z), S = 0.5f / SUN_S;
    Mtx sun = {{sd.x * S + az.x * 0.5f, 0, sd.z * S + az.z * 0.5f, le * S + fe * 0.5f},
               {az.x * SUN_T0, -1.0f / SUN_T, az.z * SUN_T0, h / SUN_T + fe * SUN_T0},
               {az.x, 0, az.z, fe}};
    GX_LoadTexMtxImm(sun, GX_TEXMTX3, GX_MTX3x4);
    // behind the viewer the lookup mirrors, so the glitter goes out as the camera turns from the sun
    V3 f = v3_norm(v3(cam->target.x - e.x, 0, cam->target.z - e.z));
    static const float K[TIME_COUNT] = {0.8f, 0.5f, 1.0f, 1.0f, 0.75f};
    s_glint_k = K[world_time()] * smoothstep(-0.35f, 0.15f, v3_dot(f, az));
    s_glint = color_scale(g_wp.sea_spec, s_glint_k);
}

// the sky as the water mirrors it from here: waves tilt the reflection up off the horizon
static GXColor sea_sky(void) {
    const Camera* cam = gfx_current_camera();
    V3 f = v3_norm(v3(cam->target.x - cam->eye.x, 0, cam->target.z - cam->eye.z));
    GXColor c = wk_sky_color(v3(f.x * 0.977f, 0.212f, f.z * 0.977f));
    c.a = 196;
    return c;
}

static void sky_stage(u8 st, u8 tc, u8 map, bool cover) {
    GX_SetTevKColor(GX_KCOLOR0, sea_sky());
    GX_SetTevKColorSel(st, GX_TEV_KCSEL_K0);
    GX_SetTevKAlphaSel(st, GX_TEV_KASEL_K0_A);
    GX_SetTevOrder(st, tc, map, GX_COLORNULL);
    tev_in(st, GX_CC_CPREV, GX_CC_KONST, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevSwapMode(st, GX_TEV_SWAP0, GX_TEV_SWAP1);   // the reflectivity sits in red
    tev_out(st, GX_TB_ZERO, GX_CS_SCALE_1, true, GX_TEVPREV);
    // clear shallows turn opaque as they start to mirror
    tev_alpha(st, cover ? GX_CA_TEXA : GX_CA_ZERO, GX_CA_KONST, GX_CA_APREV);
}

// does any of the box lie in the wedge the sun's path takes, before or behind the eye
static bool in_sun_path(const WBox* b) {
    if (!(s_glint.r | s_glint.g | s_glint.b)) return false;
    V3 e = wr_eye();
    int left = 0, right = 0;
    for (int k = 0; k < 4; k++) {
        float x = (k & 1 ? b->hi.x : b->lo.x) - e.x, z = (k & 2 ? b->hi.z : b->lo.z) - e.z;
        float side = z * s_sun_az.x - x * s_sun_az.z, reach = SUN_S * fabsf(x * s_sun_az.x + z * s_sun_az.z);
        left += side < -reach;
        right += side > reach;
    }
    return left < 4 && right < 4;
}

// vertex colour x two sliding ripple layers, the sky's reflection, then sun glints off the crests.
// clear water and the sun's path cost passes of their own, so only the parts that have them pay
static void sea_material(bool clear, bool sun) {
    u8 n = 3, st = GX_TEVSTAGE0;
    chan_vertex();
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX0);
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX1);
    GX_SetTexCoordGen(GX_TEXCOORD2, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX2);
    tex_bind(&s_ripple, GX_TEXMAP0);
    tex_bind(&s_depth_tex, GX_TEXMAP1);
    GX_SetTevOrder(st, GX_TEXCOORD0, GX_TEXMAP0, GX_COLORNULL);
    tev_in(st, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_TEXC);
    tev_out(st, GX_TB_ZERO, GX_CS_SCALE_1, true, GX_TEVREG2);
    tev_alpha(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
    st++;
    GX_SetTevOrder(st, GX_TEXCOORD1, GX_TEXMAP0, GX_COLORNULL);
    tev_in(st, GX_CC_C2, GX_CC_TEXC, GX_CC_HALF, GX_CC_ZERO);
    tev_out(st, GX_TB_ZERO, GX_CS_SCALE_1, true, GX_TEVREG2);
    tev_alpha(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
    st++;
    if (clear) {
        // the clearer the water, the calmer it lies
        GX_SetTevOrder(st, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
        tev_in(st, GX_CC_HALF, GX_CC_C2, GX_CC_RASA, GX_CC_ZERO);
        tev_out(st, GX_TB_ZERO, GX_CS_SCALE_1, true, GX_TEVREG2);
        tev_alpha(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
        st++;
    }
    GX_SetTevOrder(st, GX_TEXCOORD2, GX_TEXMAP1, GX_COLORNULL);
    tev_in(st, GX_CC_HALF, GX_CC_C2, GX_CC_TEXA, GX_CC_ZERO);
    tev_out(st, GX_TB_ZERO, GX_CS_SCALE_1, true, GX_TEVREG2);
    tev_alpha(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
    st++;
    tev_in(st, GX_CC_ZERO, GX_CC_RASC, GX_CC_C2, GX_CC_ZERO);
    tev_out(st, GX_TB_ZERO, GX_CS_SCALE_2, true, GX_TEVPREV);
    if (clear) {
        GX_SetTexCoordGen(GX_TEXCOORD0 + n, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX4);
        tex_bind(&s_cover_tex, GX_TEXMAP3);
        GX_SetTevOrder(st, GX_TEXCOORD0 + n++, GX_TEXMAP3, GX_COLOR0A0);
        GX_SetTevKAlphaSel(st, GX_TEV_KASEL_1);
        tev_alpha(st, GX_CA_TEXA, GX_CA_KONST, GX_CA_RASA);
    } else {
        GX_SetTevOrder(st, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
        tev_alpha(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
    }
    st++;
    sky_stage(st++, GX_TEXCOORD2, GX_TEXMAP1, true);
    if (sun) {
        // (ripple - threshold) x 4 in the sun's colour: the threshold rides in as a negative constant
        GX_SetTexCoordGen(GX_TEXCOORD0 + n, GX_TG_MTX3x4, GX_TG_POS, GX_TEXMTX3);
        tex_bind(&s_sunpath, GX_TEXMAP2);
        GX_SetTevKColor(GX_KCOLOR1, s_glint);
        GX_SetTevColorS10(GX_TEVREG0, (GXColorS10){(s16)(-GLINT_K * s_glint.r), (s16)(-GLINT_K * s_glint.g), (s16)(-GLINT_K * s_glint.b), 0});
        GX_SetTevKColorSel(st, GX_TEV_KCSEL_K1);
        GX_SetTevOrder(st, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLORNULL);
        tev_in(st, GX_CC_ZERO, GX_CC_KONST, GX_CC_C2, GX_CC_C0);
        tev_out(st, GX_TB_ZERO, GX_CS_SCALE_4, true, GX_TEVREG1);
        tev_alpha(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
        st++;
        GX_SetTevOrder(st, GX_TEXCOORD0 + n++, GX_TEXMAP2, GX_COLORNULL);
        tev_in(st, GX_CC_ZERO, GX_CC_C1, GX_CC_TEXC, GX_CC_CPREV);
        tev_out(st, GX_TB_ZERO, GX_CS_SCALE_1, true, GX_TEVPREV);
        tev_alpha(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
        st++;
    }
    GX_SetNumTexGens(n);
    GX_SetNumTevStages(st - GX_TEVSTAGE0);
}

// the same surface where no ripple is left to see: colour, sky and the sun path at its average
static void sea_material_far(void) {
    chan_vertex();
    GX_SetNumTexGens(2);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX2);
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX3x4, GX_TG_POS, GX_TEXMTX3);
    tex_bind(&s_depth_tex, GX_TEXMAP0);
    tex_bind(&s_sunpath, GX_TEXMAP1);
    GX_SetNumTevStages(3);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    tev_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_RASC);
    tev_out(GX_TEVSTAGE0, GX_TB_ZERO, GX_CS_SCALE_1, true, GX_TEVPREV);
    tev_alpha(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
    sky_stage(GX_TEVSTAGE1, GX_TEXCOORD0, GX_TEXMAP0, true);
    GX_SetTevKColor(GX_KCOLOR1, color_scale(s_glint, (0.5f - GLINT_K) * 4));
    GX_SetTevKColorSel(GX_TEVSTAGE2, GX_TEV_KCSEL_K1);
    GX_SetTevOrder(GX_TEVSTAGE2, GX_TEXCOORD1, GX_TEXMAP1, GX_COLORNULL);
    tev_in(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_KONST, GX_CC_TEXC, GX_CC_CPREV);
    tev_out(GX_TEVSTAGE2, GX_TB_ZERO, GX_CS_SCALE_1, true, GX_TEVPREV);
    tev_alpha(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
}

// falling water: vertex color (whitewater) + tint, with the streak texture scrolling along v
static void draw_flow(const Mesh* m, GXColor tint, float speed, float stretch, GXColor spec, const Texture* tex, float uscale) {
    if (!m || !m->dl_size) return;
    Mtx id, tm = {{uscale, 0, 0, 0}, {0, 1.0f / stretch, 0, -wr_scroll(speed)}, {0, 0, 1, 0}};
    mtx_identity(id);
    wr_load_model(id);
    wr_bind(m, m->pos, m->clr);
    GX_LoadTexMtxImm(tm, GX_TEXMTX3, GX_MTX2x4);
    chan_vertex();
    GX_SetNumTexGens(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX3);
    tex_bind(tex, GX_TEXMAP0);
    GX_SetNumTevStages(2);
    // stage 0: tint brightened toward white by the vertex whitewater amount
    GX_SetTevKColor(GX_KCOLOR0, tint);
    GX_SetTevKColorSel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    tev_in(GX_TEVSTAGE0, GX_CC_KONST, GX_CC_ONE, GX_CC_RASC, GX_CC_ZERO);
    tev_out(GX_TEVSTAGE0, GX_TB_ZERO, GX_CS_SCALE_1, true, GX_TEVPREV);
    tev_alpha(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
    GX_SetTevKColor(GX_KCOLOR1, spec);
    GX_SetTevKColorSel(GX_TEVSTAGE1, GX_TEV_KCSEL_K1);
    GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD0, GX_TEXMAP0, GX_COLORNULL);
    tev_in(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_CPREV);
    tev_out(GX_TEVSTAGE1, GX_TB_ZERO, GX_CS_SCALE_1, true, GX_TEVPREV);
    tev_alpha(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    gfx_cull(GX_CULL_NONE);
    GX_CallDispList(m->dl, m->dl_size);
    gfx_cull(GX_CULL_BACK);
    wr_count_tris(m->ntris);
    wr_stat(WS_SEA, m);
}

// two ripple layers rushing downstream over the bed's colour, the sky in them as in the bay, then the froth
static void draw_stream(GXColor head, GXColor mouth, GXColor foam) {
    const Mesh* m = s_river;
    if (!m || !m->dl_size) return;
    const float W = 7.0f, L = s_river_len * RV_MAX;
    Mtx id, a = {{W / 3.4f, 0, 0, 0}, {0, L / 9.0f, 0, -wr_scroll(0.16f)}, {0, 0, 1, 0}};
    Mtx b = {{W / 5.3f, 0, 0, 0.31f}, {0, L / 6.1f, 0, -wr_scroll(0.33f)}, {0, 0, 1, 0}};
    mtx_identity(id);
    wr_load_model(id);
    wr_bind(m, m->pos, m->clr);
    GX_LoadTexMtxImm(a, GX_TEXMTX0, GX_MTX2x4);
    GX_LoadTexMtxImm(b, GX_TEXMTX1, GX_MTX2x4);
    chan_vertex();
    GX_SetNumTexGens(4);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0);
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX1);
    GX_SetTexCoordGen(GX_TEXCOORD2, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GX_SetTexCoordGen(GX_TEXCOORD3, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX2);
    tex_bind(&s_ripple, GX_TEXMAP0);
    tex_bind(&s_river_map, GX_TEXMAP1);
    tex_bind(&s_depth_tex, GX_TEXMAP2);
    GX_SetNumTevStages(8);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLORNULL);
    tev_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_TEXC);
    tev_out(GX_TEVSTAGE0, GX_TB_ZERO, GX_CS_SCALE_1, true, GX_TEVREG2);
    tev_alpha(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
    GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP0, GX_COLORNULL);
    tev_in(GX_TEVSTAGE1, GX_CC_C2, GX_CC_TEXC, GX_CC_HALF, GX_CC_ZERO);
    tev_out(GX_TEVSTAGE1, GX_TB_ZERO, GX_CS_SCALE_1, true, GX_TEVREG2);
    tev_alpha(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
    GX_SetTevColor(GX_TEVREG0, head);
    GX_SetTevKColor(GX_KCOLOR2, mouth);
    GX_SetTevKColorSel(GX_TEVSTAGE2, GX_TEV_KCSEL_K2);
    GX_SetTevOrder(GX_TEVSTAGE2, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    tev_in(GX_TEVSTAGE2, GX_CC_C0, GX_CC_KONST, GX_CC_RASC, GX_CC_ZERO);
    tev_out(GX_TEVSTAGE2, GX_TB_ZERO, GX_CS_SCALE_1, true, GX_TEVPREV);
    tev_alpha(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
    // froth gathers on the crests of the same ripples; the map's alpha is the stream's cover
    GX_SetTevOrder(GX_TEVSTAGE3, GX_TEXCOORD2, GX_TEXMAP1, GX_COLORNULL);
    tev_in(GX_TEVSTAGE3, GX_CC_ZERO, GX_CC_TEXC, GX_CC_C2, GX_CC_ZERO);
    tev_out(GX_TEVSTAGE3, GX_TB_ZERO, GX_CS_SCALE_4, true, GX_TEVREG1);
    tev_alpha(GX_TEVSTAGE3, GX_CA_ZERO, GX_CA_ZERO, GX_CA_TEXA);
    GX_SetTevKColorSel(GX_TEVSTAGE4, GX_TEV_KCSEL_1_2);
    GX_SetTevOrder(GX_TEVSTAGE4, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLORNULL);
    tev_in(GX_TEVSTAGE4, GX_CC_HALF, GX_CC_C2, GX_CC_KONST, GX_CC_ZERO);
    tev_out(GX_TEVSTAGE4, GX_TB_ZERO, GX_CS_SCALE_1, true, GX_TEVREG2);
    tev_alpha(GX_TEVSTAGE4, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevOrder(GX_TEVSTAGE5, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLORNULL);
    tev_in(GX_TEVSTAGE5, GX_CC_ZERO, GX_CC_CPREV, GX_CC_C2, GX_CC_ZERO);
    tev_out(GX_TEVSTAGE5, GX_TB_ZERO, GX_CS_SCALE_2, true, GX_TEVPREV);
    tev_alpha(GX_TEVSTAGE5, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    sky_stage(GX_TEVSTAGE6, GX_TEXCOORD3, GX_TEXMAP2, false);
    GX_SetTevKColor(GX_KCOLOR1, foam);
    GX_SetTevKColorSel(GX_TEVSTAGE7, GX_TEV_KCSEL_K1);
    GX_SetTevOrder(GX_TEVSTAGE7, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLORNULL);
    tev_in(GX_TEVSTAGE7, GX_CC_CPREV, GX_CC_KONST, GX_CC_C1, GX_CC_ZERO);
    tev_out(GX_TEVSTAGE7, GX_TB_ZERO, GX_CS_SCALE_1, true, GX_TEVPREV);
    tev_alpha(GX_TEVSTAGE7, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    gfx_cull(GX_CULL_NONE);
    GX_CallDispList(m->dl, m->dl_size);
    gfx_cull(GX_CULL_BACK);
    GX_SetTevSwapMode(GX_TEVSTAGE6, GX_TEV_SWAP0, GX_TEV_SWAP0);
    wr_count_tris(m->ntris);
    wr_stat(WS_SEA, m);
}

static GXColor lit_by(GXColor c, const float* k) { return rgb((u8)(c.r * k[0]), (u8)(c.g * k[1]), (u8)(c.b * k[2])); }

static void draw_river(void) {
    if (!s_river || !wr_visible(s_river->center, s_river->radius + 2)) return;
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, true);
    // the gorge takes the light of the hour, and its own shade when the sun is behind the mountain
    float k[3], kf[3], lit[3] = {g_wp.terr_lit.r / 255.0f, g_wp.terr_lit.g / 255.0f, g_wp.terr_lit.b / 255.0f};
    V3 mid = s_river->center, foot = v3_lerp(s_fall_base, v3(g_river[1].x, 0, g_river[1].z), 0.5f);
    wsm_shade_rgb(wsm_ground(mid.x, mid.z), k);
    wsm_shade_rgb(wsm_ground(foot.x, foot.z), kf);
    for (int c = 0; c < 3; c++) { k[c] *= lit[c]; kf[c] *= lit[c]; }
    GXColor head = lit_by(rgb(74, 122, 120), k);
    // at the mouth it takes the colour of the bay over sand, so the two meet without a line
    GXColor mouth = color_lerp(wt_floor_color(-0.9f), color_lerp(g_wp.sea_shallow, g_wp.sky_horizon, 0.12f), 0.36f);
    draw_stream(head, mouth, lit_by(rgb(214, 226, 224), k));
    if (wr_visible(v3_lerp(s_fall_top, s_fall_base, 0.5f), (s_fall_top.y - s_fall_base.y) * 0.6f + 2)) {
        GXColor ft = lit_by(color_lerp(rgb(214, 232, 240), g_wp.sky_horizon, 0.2f), kf);
        draw_flow(s_fall_back, color_scale(ft, 0.6f), 1.1f, 7.0f, lit_by(rgb(84, 84, 84), kf), &s_streak, 1.2f);
        draw_flow(s_fall, color_scale(ft, 0.8f), 1.7f, 9.0f, lit_by(rgb(130, 130, 130), kf), &s_streak, 1.6f);
        gfx_depth(true, false);
        GXColor mist = lit_by(color_lerp(WHITE, g_wp.sky_horizon, 0.3f), kf);
        // sprites stand off toward the eye by their own size, so rock and water never slice them
        V3 eye = wr_eye();
        for (int i = 0; i < 4; i++) {
            float ph = g_wt * 2.2f + i * 1.7f;
            V3 p = v3_add(s_fall_top, v3((i - 1.5f) * 0.6f, 0.1f + 0.12f * sinf(ph), 0));
            p = v3_add(p, v3_scale(v3_norm(v3_sub(eye, p)), 0.6f));
            gfx_billboard(p, 1.3f + 0.2f * sinf(ph * 1.3f), 0.9f, ph * 0.2f, with_alpha(mist, 0.55f), NULL);
        }
        // ripples spreading across the plunge pool
        for (int i = 0; i < 4; i++) {
            float ph = fmodf(g_wt * 0.45f + i * 0.25f, 1.0f);
            V3 c = v3(s_fall_base.x, s_fall_base.y + 0.05f, s_fall_base.z);
            wr_ground_tex(c, 0.8f + ph * 3.0f, with_alpha(mist, 0.4f * (1 - ph)), &s_tex_ripple);
        }
        // a mist plume climbing the cliff face
        for (int i = 0; i < 11; i++) {
            float ph = fmodf(g_wt * 0.28f + i * 0.0909f, 1.0f);
            float a = i * 2.39f, sz = 1.8f + ph * 3.4f;
            V3 p = v3_add(s_fall_base, v3(sinf(a) * 0.9f * ph, 0.5f * sz + ph * 3.2f, cosf(a) * 0.9f * ph));
            p = v3_add(p, v3_scale(v3_norm(v3_sub(eye, p)), sz * 0.55f + 0.6f));
            gfx_billboard(p, sz, sz, a, with_alpha(mist, 0.34f * sinf(PI_F * ph)), NULL);
        }
        gfx_depth(true, true);
    }
}

void ws_draw(float level) {
    V3 eye = gfx_current_camera()->eye;
    Mtx model;
    mtx_trs(model, v3(0, level, 0), 0, v3(1, 1, 1));
    gfx_blend(BLEND_OFF);
    gfx_depth(true, true);
    sea_coords(level);
    // where ripples can still be seen past the detailed patch, the far band wears them too
    bool near_edge = SEA_EXT - maxf(fabsf(eye.x), fabsf(eye.z)) < ripple_reach(eye.y - level);
    if (near_edge) sea_material(false, true);
    else sea_material_far();
    wr_load_model(model);
    for (int side = 0; side < 4; side++) {
        bool lo = wr_detail() >= 2;
        Mesh* fr = lo ? s_far_lo : s_far[side];
        WBox b = at_level(s_far_box[side], level);
        if (lo ? side > 0 : !wr_box_visible(&b)) continue;
        wr_bind(fr, fr->pos, fr->clr);
        GX_CallDispList(fr->dl, fr->dl_size);
        wr_count_tris(fr->ntris);
        wr_stat(WS_SEA, fr);
    }
    gfx_blend(BLEND_ALPHA);
    u8 kind[SCH * SCH];
    for (int c = 0; c < SCH * SCH; c++) {
        WBox b = at_level(s_ch[c].box, level);
        kind[c] = !s_ch[c].live || !wr_box_visible(&b) ? 0xff : s_ch[c].clear | (in_sun_path(&b) ? 2 : 0);
    }
    for (int k = 0; k < 4; k++) {
        bool set = false;
        for (int c = 0; c < SCH * SCH; c++) {
            if (kind[c] != k) continue;
            if (!set) { sea_material(k & 1, k & 2); wr_load_model(model); }
            set = true;
            SeaChunk* ch = &s_ch[c];
            WBox b = at_level(ch->box, level);
            float cd = wr_box_dist(&b);
            static const float S1[3] = {36, 22, 8}, S2[3] = {110, 70, 26};
            int dt = wr_detail(), l = cd > S2[dt] ? 2 : cd > S1[dt] ? 1 : 0;
            Mesh* m = l ? ch->lod[l - 1] : ch->m;
            move_chunk(ch, c, l);
            wr_bind(m, m->pos, m->clr);
            GX_CallDispList(m->dl, m->dl_size);
            wr_count_tris(m->ntris);
            wr_stat(WS_SEA, m);
        }
    }
    // the sky passes read another channel: nobody after the sea expects that
    static const u8 SKY[3] = {GX_TEVSTAGE1, GX_TEVSTAGE4, GX_TEVSTAGE5};
    for (int k = 0; k < 3; k++) GX_SetTevSwapMode(SKY[k], GX_TEV_SWAP0, GX_TEV_SWAP0);
    draw_river();
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    if (wr_detail() < 2) draw_foam(model, level);
    gfx_blend(BLEND_OFF);
    gfx_depth(true, true);
}
