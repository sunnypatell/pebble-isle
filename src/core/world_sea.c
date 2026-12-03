// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// the sea: animated near-shore grid, a far ring to the horizon, shoreline foam and sparkles
#include "world_internal.h"
#include <ogc/lwp_watchdog.h>
#include "fx.h"
#include "test.h"

#include <stdlib.h>

#define SN 48                         // near grid cells per side
#define SEA_EXT 128.0f                // near grid half extent
#define SCELL (2 * SEA_EXT / SN)
#define SCH 4                         // chunks per side
#define SCC (SN / SCH)
#define SCV (SCC + 1)
// the far band stops where fog has long since taken it, which keeps texture coordinates small
#define FAR_EXT 1000.0f

typedef struct { Mesh* m; Mesh* lod; Mesh* lod2; int i0, j0; u32* base; float* amp; float* depth; bool live, force; u32 seen; } SeaChunk;
static SeaChunk s_ch[SCH * SCH];
static Mesh *s_far, *s_far_lo;

typedef struct { float kx, kz, a, w; } Wave;
static const Wave WAVES[3] = {
    {0.168f, 0.126f, 0.15f, 1.10f},
    {-0.145f, 0.300f, 0.09f, 1.45f},
    {0.420f, -0.140f, 0.05f, 1.85f},
};
static float s_sx[3][SN + 1], s_cx[3][SN + 1], s_sz[3][SN + 1], s_cz[3][SN + 1];

// foam
typedef struct { float x, z, dx, dz, ph, k; int cell; } FoamPt;
static FoamPt* s_fp;
static int s_nfp;
static Mesh* s_foam;
#define FCH 4
static Mesh* s_foam_ch[FCH * FCH];
static u32 s_foam_seen[FCH * FCH];

// table sine for the per-frame animation loops
static float s_sin[257];
static inline float fsin(float x) {
    float t = x * (256.0f / TAU_F);
    t -= floorf(t * (1.0f / 256.0f)) * 256.0f;
    int i = (int)t;
    return s_sin[i] + (s_sin[i + 1] - s_sin[i]) * (t - i);
}
static Texture s_foam_tex;

static Texture s_glint, s_fresnel, s_ripple, s_spark;
static Mesh *s_river, *s_fall, *s_fall_back;
static Texture s_tex_ripple;
static Texture s_streak;
static V3 s_fall_base, s_fall_top;

// sparkles
#define NSPARK 28
typedef struct { V3 p; float age, life, size; } Spark;
static Spark s_sp[NSPARK];
static Rng s_rng = {0x5eaf00d};

static float grid_x(int i) { return -SEA_EXT + i * SCELL; }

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
    Mesh* l = mb_end(0);
    if (l->nverts && c->m->nverts) {
        free(l->pos); free(l->nrm); free(l->clr);
        l->pos = c->m->pos; l->nrm = c->m->nrm; l->clr = c->m->clr;
        l->center = c->m->center; l->radius = c->m->radius;
    }
    return l;
}

static void build_near_tables(void) {
    for (int w = 0; w < 3; w++)
        for (int i = 0; i <= SN; i++) {
            s_sx[w][i] = sinf(WAVES[w].kx * grid_x(i));
            s_cx[w][i] = cosf(WAVES[w].kx * grid_x(i));
        }
}

static u32 s_near_tris;
static void build_near_chunk(int k) {
    int ci = k % SCH, cj = k / SCH;
        {
            SeaChunk* c = &s_ch[cj * SCH + ci];
            c->i0 = ci * SCC; c->j0 = cj * SCC;
            c->base = malloc(sizeof(u32) * SCV * SCV);
            c->amp = malloc(sizeof(float) * SCV * SCV);
            c->depth = malloc(sizeof(float) * SCV * SCV);
            mb_begin(0);
            for (int j = 0; j < SCV; j++)
                for (int i = 0; i < SCV; i++) {
                    float x = grid_x(c->i0 + i), z = grid_x(c->j0 + j);
                    float d = -wt_height(x, z);
                    c->depth[j * SCV + i] = d;
                    float edge = 1 - smoothstep(SEA_EXT - 26, SEA_EXT - 2, maxf(fabsf(x), fabsf(z)));
                    c->amp[j * SCV + i] = smoothstep(0.5f, 5.0f, d) * edge;
                    mb_vert(v3(x, 0, z), v3(0, 1, 0), WHITE);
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
            c->m = mb_end(0);
            c->live = c->m->ntris > 0;
            c->lod = chunk_lod(c, 2);
            c->lod2 = chunk_lod(c, 4);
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
    mb_begin(0);
    float K = FAR_EXT / SEA_EXT;
    for (int side = 0; side < 4; side++)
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
    s_far = mb_end(0);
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
    s_far_lo = mb_end(0);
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
    p->ph = wt_noise(x * 0.05f, z * 0.05f) * 5.0f;
    p->k = 0.55f + 0.45f * (0.5f + 0.5f * wt_noise(x * 0.31f + 7, z * 0.31f));
    {
        float cell = -2.0f * WT_X0 / FCH;
        int cx = clampi((int)((x - WT_X0) / cell), 0, FCH - 1), cz = clampi((int)((z - WT_X0) / cell), 0, FCH - 1);
        p->cell = cz * FCH + cx;
    }
    s_edge_pt[id] = s_nfp;
    return s_nfp++;
}

#define GVN (WT_N + 1)
static int eid_h(int i, int j) { return (j * GVN + i) * 3; }
static int eid_v(int i, int j) { return (j * GVN + i) * 3 + 1; }
static int eid_d(int i, int j) { return (j * GVN + i) * 3 + 2; }

typedef struct { int a, b; } Seg;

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

static void build_foam(void) {
    if (s_foam_stage == 4) return;
    if (s_foam_stage == 0) {
        int ne = GVN * GVN * 3;
        s_edge_pt = malloc(sizeof(int) * ne);
        for (int i = 0; i < ne; i++) s_edge_pt[i] = -1;
        s_fp = malloc(sizeof(FoamPt) * 8192);
        s_foam_segs = malloc(sizeof(Seg) * 4096);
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
    // vertices: per point, per line, inner + outer
    mb_begin(0);
    for (int p = 0; p < s_nfp; p++)
        for (int l = 0; l < FOAM_LINES; l++) {
            mb_vert_uv(v3(s_fp[p].x, 0, s_fp[p].z), v3(0, 1, 0), WHITE, 0.5f, 0.0f);
            mb_vert_uv(v3(s_fp[p].x, 0, s_fp[p].z), v3(0, 1, 0), WHITE, 0.5f, 1.0f);
        }
    for (int s = 0; s < nseg; s++) {
        int a = segs[s].a, b = segs[s].b;
        // orient so the quad faces up
        float ex = s_fp[b].x - s_fp[a].x, ez = s_fp[b].z - s_fp[a].z;
        float cross = ex * s_fp[a].dz - ez * s_fp[a].dx;   // y of (b-a) x seaward
        if (cross > 0) { int t = a; a = b; b = t; }
        for (int l = 0; l < FOAM_LINES; l++) {
            u16 ai = (a * FOAM_LINES + l) * 2, bi = (b * FOAM_LINES + l) * 2;
            mb_quad(ai, ai + 1, bi + 1, bi);
        }
    }
    s_foam = mb_end(0);
    s_foam_again = true;
    return;
    }
    // per-cell display lists over the shared vertex arrays so off-screen shoreline is culled,
    // a few cells per call
    float cell = -2.0f * WT_X0 / FCH;
    for (; s_foam_cell < FCH * FCH && s_foam->nverts; s_foam_cell++) {
        if (wr_ms_since(t0) > 4.0f) { s_foam_again = true; return; }
        int c = s_foam_cell;
        float x0 = WT_X0 + (c % FCH) * cell, z0 = WT_X0 + (c / FCH) * cell;
        mb_begin(0);
        for (int v = 0; v < s_foam->nverts; v++) mb_vert_uv(v3(0, 0, 0), v3(0, 1, 0), WHITE, 0.5f, (v & 1) ? 1.0f : 0.0f);
        V3 lo = v3(1e9f, 0, 1e9f), hi = v3(-1e9f, 0, -1e9f);
        for (int k = 0; k < nseg; k++) {
            int a = segs[k].a, b = segs[k].b;
            float mx = (s_fp[a].x + s_fp[b].x) * 0.5f, mz = (s_fp[a].z + s_fp[b].z) * 0.5f;
            if (mx < x0 || mx >= x0 + cell || mz < z0 || mz >= z0 + cell) continue;
            float ex = s_fp[b].x - s_fp[a].x, ez = s_fp[b].z - s_fp[a].z;
            if (ex * s_fp[a].dz - ez * s_fp[a].dx > 0) { int t = a; a = b; b = t; }
            for (int l = 0; l < FOAM_LINES; l++) {
                u16 ai = (a * FOAM_LINES + l) * 2, bi = (b * FOAM_LINES + l) * 2;
                mb_quad(ai, ai + 1, bi + 1, bi);
            }
            lo = v3(minf(lo.x, mx), 0, minf(lo.z, mz));
            hi = v3(maxf(hi.x, mx), 0, maxf(hi.z, mz));
        }
        Mesh* m = mb_end(0);
        if (m->nverts) {
            free(m->pos); free(m->nrm); free(m->clr); free(m->uv);
            m->pos = s_foam->pos; m->nrm = s_foam->nrm; m->clr = s_foam->clr; m->uv = s_foam->uv;
            m->center = v3_scale(v3_add(lo, hi), 0.5f);
            m->radius = v3_dist(lo, hi) * 0.5f + 5.0f;
        }
        s_foam_ch[c] = m;
    }
    free(segs);
    s_foam_segs = NULL;
    s_foam_stage = 4;
    // every segment lands in exactly one cell, and every point in a valid cell
    u32 cell_tris = 0;
    int bad = 0;
    for (int c = 0; c < FCH * FCH; c++) cell_tris += s_foam_ch[c] ? s_foam_ch[c]->ntris : 0;
    for (int p2 = 0; p2 < s_nfp; p2++) bad += s_fp[p2].cell < 0 || s_fp[p2].cell >= FCH * FCH;
    test_expect(nseg > 0 && cell_tris == s_foam->ntris && bad == 0, "shore foam inconsistent: %d segments, cells %u of %u tris, %d bad cells",
                nseg, (unsigned)cell_tris, (unsigned)s_foam->ntris, bad);
    test_log("world: shore foam %d points, %d segments, %u tris", s_nfp, nseg, (unsigned)s_foam->ntris);

    static u8 px[8 * 32 * 4];
    for (int y = 0; y < 32; y++) {
        float v = (y + 0.5f) / 32.0f;
        float a = powf(sinf(PI_F * v), 0.6f) * (0.75f + 0.25f * smoothstep(0.3f, 0.0f, v));
        for (int x = 0; x < 8; x++) {
            u8* q = px + (y * 8 + x) * 4;
            q[0] = q[1] = q[2] = 255;
            q[3] = (u8)(saturate(a) * 255);
        }
    }
    tex_create(&s_foam_tex, 8, 32, px, GX_TF_I8, false, true);
}

static void build_glint(void) {
    enum { S = 64, C = 5 };
    float px[C * C], pz[C * C];
    for (int i = 0; i < C * C; i++) {
        u32 h = wt_hash(i, 4711);
        px[i] = (h & 1023) / 1023.0f;
        pz[i] = ((h >> 10) & 1023) / 1023.0f;
    }
    u8* img = malloc(S * S);
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            float fx = (x + 0.5f) / S * C, fy = (y + 0.5f) / S * C;
            int cx = (int)fx, cy = (int)fy;
            float f1 = 9, f2 = 9;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    int gx = cx + dx, gy = cy + dy;
                    int wx = (gx % C + C) % C, wy = (gy % C + C) % C;
                    float ox = gx + px[wy * C + wx] - fx, oy = gy + pz[wy * C + wx] - fy;
                    float d = sqrtf(ox * ox + oy * oy);
                    if (d < f1) { f2 = f1; f1 = d; } else if (d < f2) f2 = d;
                }
            float e = f2 - f1;
            img[y * S + x] = (u8)(saturate(1 - e / 0.13f) * 255);
        }
    wr_tex_mip_i8(&s_glint, S, S, img, 7);
    free(img);
}

// soft ripple tile for the open sea: three bent swells with integer frequencies (so it tiles),
// rounded crests, mean exactly mid grey so it only modulates, and low contrast on purpose
// tileable value noise on a period x period lattice
static float tnoise(float x, float y, int period) {
    int ix = (int)floorf(x), iy = (int)floorf(y);
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
#define TH(a, b) ((wt_hash(((a) % period + period) % period, ((b) % period + period) % period + 913) & 1023) / 511.5f - 1)
    float v = lerpf(lerpf(TH(ix, iy), TH(ix + 1, iy), fx), lerpf(TH(ix, iy + 1), TH(ix + 1, iy + 1), fx), fy);
#undef TH
    return v;
}

enum { RIP = 128 };
static float s_rip[RIP * RIP];
static int s_rip_row;
static bool s_rip_done;

static void ripple_row(int y) {
    const int S = RIP;
    float* f = s_rip;
    for (int x = 0; x < S; x++) {
            float u = (float)x / S, v = (float)y / S;
            float a = sinf(TAU_F * (3 * u + 1 * v) + 0.9f * sinf(TAU_F * (1 * u - 2 * v)));
            float b = sinf(TAU_F * (-2 * u + 3 * v) + 0.8f * sinf(TAU_F * (2 * u + 1 * v)));
            float c = sinf(TAU_F * (5 * u + 4 * v) + 0.6f * sinf(TAU_F * (-3 * u + 2 * v)));
            // lattice noise breaks the swells up so the tile never reads as a repeating scale
            float n = tnoise(u * 6, v * 6, 6) * 0.6f + tnoise(u * 12, v * 12, 12) * 0.4f;
            float val = (a * 0.5f + b * 0.38f + c * 0.22f) * (0.65f + 0.35f * n) + n * 0.45f;
            val = val - 0.25f * val * val * val;
            f[y * S + x] = val;
        }
}

static void build_ripple(void) {
    enum { S = RIP };
    const float* f = s_rip;
    float sum = 0, lo = 1e9f, hi = -1e9f;
    for (int i = 0; i < S * S; i++) { sum += f[i]; lo = minf(lo, f[i]); hi = maxf(hi, f[i]); }
    float mean = sum / (S * S), span = maxf(hi - mean, mean - lo);
    u8* img = malloc(S * S);
    for (int i = 0; i < S * S; i++) img[i] = (u8)clampf(128 + (f[i] - mean) / span * 24, 0, 255);
    wr_tex_mip_i8(&s_ripple, S, S, img, 8);
    free(img);
    // sparse pin-points of sun on ripple facets
    enum { P = 64 };
    img = malloc(P * P);
    memset(img, 0, P * P);
    for (int k = 0; k < 14; k++) {
        u32 h = wt_hash(k, 9011);
        float cx = (h & 1023) / 1023.0f * P, cy = ((h >> 10) & 1023) / 1023.0f * P, pk = 0.55f + 0.45f * ((h >> 20) & 255) / 255.0f;
        for (int dy = -2; dy <= 2; dy++)
            for (int dx = -2; dx <= 2; dx++) {
                int x = ((int)cx + dx + P) % P, y = ((int)cy + dy + P) % P;
                float ddx = x + 0.5f - cx, ddy = y + 0.5f - cy;
                if (ddx > P / 2) ddx -= P;
                if (ddx < -P / 2) ddx += P;
                if (ddy > P / 2) ddy -= P;
                if (ddy < -P / 2) ddy += P;
                float v = pk * expf(-(ddx * ddx * 1.4f + ddy * ddy * 0.6f));
                img[y * P + x] = (u8)maxf(img[y * P + x], v * 255);
            }
    }
    wr_tex_mip_i8(&s_spark, P, P, img, 7);
    free(img);
}

// the river surface follows the gorge; v runs downstream so the flow texture can scroll
static void build_river(void) {
    float total = 0, seg[WT_RIVER_N];
    for (int i = 0; i + 1 < WT_RIVER_N; i++) {
        seg[i] = sqrtf((g_river[i + 1].x - g_river[i].x) * (g_river[i + 1].x - g_river[i].x) + (g_river[i + 1].z - g_river[i].z) * (g_river[i + 1].z - g_river[i].z));
        total += seg[i];
    }
    const int N = 44;
    mb_begin(0);
    for (int k = 0; k <= N; k++) {
        float d = total * k / N, acc = 0;
        int i = 0;
        while (i < WT_RIVER_N - 2 && acc + seg[i] < d) acc += seg[i++];
        float f = (d - acc) / seg[i];
        V3 p = v3(lerpf(g_river[i].x, g_river[i + 1].x, f), 0, lerpf(g_river[i].z, g_river[i + 1].z, f));
        V3 tg = v3_norm(v3(g_river[i + 1].x - g_river[i].x, 0, g_river[i + 1].z - g_river[i].z));
        V3 sd = v3(-tg.z, 0, tg.x);
        float t = (float)k / N, hw = wt_river_half(t) + 0.6f;
        p.y = wt_river_level(t);
        float a = (1 - smoothstep(0.82f, 1.0f, t));
        // whitewater where the fall lands
        u8 w = (u8)(255 * smoothstep(0.12f, 0.0f, t));
        GXColor c = rgba(w, w, w, (u8)(a * 230));
        mb_vert_uv(v3_sub(p, v3_scale(sd, hw)), v3(0, 1, 0), c, 0, d / 6.0f);
        mb_vert_uv(v3_add(p, v3_scale(sd, hw)), v3(0, 1, 0), c, 1, d / 6.0f);
    }
    for (int k = 0; k < N; k++) {
        u16 a = k * 2;
        mb_quad(a, a + 2, a + 3, a + 1);
    }
    s_river = mb_end(0);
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
        if (layer) s_fall_back = mb_end(0);
        else s_fall = mb_end(0);
    }
    {
        static u8 px[64 * 64 * 4];
        for (int y = 0; y < 64; y++)
            for (int x = 0; x < 64; x++) {
                float dx = (x + 0.5f) / 32.0f - 1, dy = (y + 0.5f) / 32.0f - 1, r = sqrtf(dx * dx + dy * dy);
                float a = smoothstep(0.7f, 0.86f, r) * (1 - smoothstep(0.88f, 0.99f, r));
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
    u8* img = malloc(S * S);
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

static void build_fresnel(void) {
    static u8 px[64 * 4 * 4];
    for (int x = 0; x < 64; x++) {
        float s = (x + 0.5f) / 64.0f;
        float f = powf(smoothstep(0.06f, 1.0f, s), 1.3f) * 0.62f;
        for (int y = 0; y < 4; y++) {
            u8* p = px + (y * 64 + x) * 4;
            p[0] = p[1] = p[2] = 255;
            p[3] = (u8)(f * 255);
        }
    }
    tex_create(&s_fresnel, 64, 4, px, GX_TF_I8, false, true);
}

// fourth texgen: view depth / D, so farther (more grazing) water leans toward the sky color
static void fresnel_texgen(Mtx model, u8 tc, u32 mtx) {
    Mtx view, mv;
    gfx_view_mtx(view);
    guMtxConcat(view, model, mv);
    const Camera* cam = gfx_current_camera();
    float D = 1.0f / clampf((cam->eye.y - model[1][3]) * 7.0f, 25.0f, 600.0f);
    Mtx t = {{-mv[2][0] * D, -mv[2][1] * D, -mv[2][2] * D, -mv[2][3] * D}, {0, 0, 0, 0.5f}, {0, 0, 0, 1}};
    GX_LoadTexMtxImm(t, mtx, GX_MTX2x4);
    GX_SetTexCoordGen(tc, GX_TG_MTX2x4, GX_TG_POS, mtx);
}

static void fresnel_stage(u8 st, u8 tc, u8 map) {
    GXColor k = g_wp.sky_horizon;
    k.a = 196;
    GX_SetTevKColor(GX_KCOLOR2, k);
    GX_SetTevKColorSel(st, GX_TEV_KCSEL_K2);
    GX_SetTevKAlphaSel(st, GX_TEV_KASEL_K2_A);
    GX_SetTevOrder(st, tc, map, GX_COLORNULL);
    GX_SetTevSwapMode(st, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(st, GX_CC_CPREV, GX_CC_KONST, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevAlphaIn(st, GX_CA_ZERO, GX_CA_TEXA, GX_CA_KONST, GX_CA_APREV);
    GX_SetTevColorOp(st, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(st, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

static void build_tables(void) {
    for (int i = 0; i <= 256; i++) s_sin[i] = sinf(TAU_F * i / 256);
    for (int i = 0; i < NSPARK; i++) s_sp[i].life = 0;
}

static int s_bstep, s_bchunk;
bool ws_build_step(void) {
    static void (*const STEPS[])(void) = {build_fresnel, build_tables, build_streak, build_glint, build_ripple, build_river, build_near_tables,
                                          build_near_log, build_far, build_foam};
    // the ripple tile is computed a few rows per call before its finishing step
    if (s_bstep == 4 && !s_rip_done && !(s_rip_done = wr_rows(&s_rip_row, RIP, ripple_row))) return false;
    // the near grid chunks go one at a time, right after their wave tables
    if (s_bstep == 7 && s_bchunk < SCH * SCH) { build_near_chunk(s_bchunk++); return false; }
    s_foam_again = false;
    if (s_bstep < (int)ARRAY_LEN(STEPS)) STEPS[s_bstep]();
    if (!s_foam_again) s_bstep++;
    return s_bstep >= (int)ARRAY_LEN(STEPS);
}

void ws_build(void) {
    while (!ws_build_step()) {}
}

// ---------------------------------------------------------------- per time of day

void ws_bake(void) {
    GXColor sh = g_wp.sea_shallow, dp = g_wp.sea_deep;
    for (int c = 0; c < SCH * SCH; c++) {
        SeaChunk* ch = &s_ch[c];
        for (int j = 0; j < SCV; j++)
            for (int i = 0; i < SCV; i++) {
                float d = ch->depth[j * SCV + i];
                float t = smoothstep(-0.2f, 7.0f, d);
                t = t * (1.6f - 0.6f * t);
                GXColor col = color_lerp(sh, dp, t);
                // a little of the sky's color reflects off the water, more where it is deep
                GXColor rc = color_lerp(col, g_wp.sky_horizon, 0.08f + 0.12f * t);
                rc.a = col.a;
                col = rc;
                if (d < 1.2f) col = color_lerp(col, g_wp.sea_foam, smoothstep(1.2f, -0.2f, d) * 0.35f);
                // past the terrain grid there is no sea floor under the water to show through
                float gx = grid_x(ch->i0 + i), gz = grid_x(ch->j0 + j);
                float open = smoothstep(-WT_X0 - 14, -WT_X0 - 2, maxf(fabsf(gx), fabsf(gz)));
                // the terrain drops blocks deeper than 4.8 m, so the water must hide them by then
                col.a = (u8)lerpf(col.a, 255, maxf(smoothstep(3.0f, 4.6f, d), open));
                ch->base[j * SCV + i] = ((u32)col.r << 24) | ((u32)col.g << 16) | ((u32)col.b << 8) | col.a;
                if (ch->m->nverts) {
                    u8* q = &ch->m->clr[(j * SCV + i) * 4];
                    q[0] = col.r; q[1] = col.g; q[2] = col.b; q[3] = col.a;
                }
            }
        if (ch->m->nverts) DCFlushRange(ch->m->clr, ch->m->nverts * 4);
        ch->force = true;
    }
    for (int f = 0; f < 2; f++) {
        Mesh* m = f ? s_far_lo : s_far;
        GXColor fc = color_lerp(dp, g_wp.sky_horizon, 0.2f);
        for (int i = 0; i < m->nverts; i++) {
            u8* p = &m->clr[i * 4];
            p[0] = fc.r; p[1] = fc.g; p[2] = fc.b; p[3] = 255;
        }
        DCFlushRange(m->clr, m->nverts * 4);
    }
}

// ---------------------------------------------------------------- animation

float ws_wave(float x, float z) {
    float y = 0;
    for (int w = 0; w < 3; w++) y += WAVES[w].a * sinf(WAVES[w].kx * x + WAVES[w].kz * z + WAVES[w].w * g_wt);
    return y;
}

static void update_near(void) {
    for (int w = 0; w < 3; w++)
        for (int j = 0; j <= SN; j++) {
            float a = WAVES[w].kz * grid_x(j) + WAVES[w].w * g_wt;
            s_sz[w][j] = fsin(a);
            s_cz[w][j] = fsin(a + PI_F * 0.5f);
        }
    V3 L = v3_scale(g_wp.sun_dir, -1);
    float amax = WAVES[0].a + WAVES[1].a + WAVES[2].a;
    u32 now = gfx_frame_count();
    for (int c = 0; c < SCH * SCH; c++) {
        SeaChunk* ch = &s_ch[c];
        // off-screen water keeps its last shape; it is refreshed as soon as a view draws it
        if (!ch->live || (!ch->force && now - ch->seen > 2)) continue;
        ch->force = false;
        Mesh* m = ch->m;
        for (int j = 0; j < SCV; j++) {
            int gj = ch->j0 + j;
            for (int i = 0; i < SCV; i++) {
                int gi = ch->i0 + i, k = j * SCV + i;
                float amp = ch->amp[k];
                if (amp <= 0.001f) continue;
                float y = 0, dx = 0, dz = 0;
                for (int w = 0; w < 3; w++) {
                    float sx = s_sx[w][gi], cx = s_cx[w][gi], sz = s_sz[w][gj], cz = s_cz[w][gj];
                    float co = cx * cz - sx * sz;
                    y += WAVES[w].a * (sx * cz + cx * sz);
                    dx += WAVES[w].a * WAVES[w].kx * co;
                    dz += WAVES[w].a * WAVES[w].kz * co;
                }
                y *= amp;
                m->pos[k * 3 + 1] = y;
                // the sea is drawn unlit: slope toward the sun brightens, a crest whitens
                float b = 1.0f + clampf(-(dx * L.x + dz * L.z) * amp * 3.3f, -0.07f, 0.09f);
                float crest = smoothstep(0.35f, 0.95f, y / (amax * amp + 1e-3f)) * 0.1f * amp;
                u32 base = ch->base[k];
                float r = (base >> 24) & 255, g = (base >> 16) & 255, bl = (base >> 8) & 255;
                u8* p = &m->clr[k * 4];
                p[0] = (u8)clampf(r * b + (255 - r * b) * crest, 0, 255);
                p[1] = (u8)clampf(g * b + (255 - g * b) * crest, 0, 255);
                p[2] = (u8)clampf(bl * b + (255 - bl * b) * crest, 0, 255);
                p[3] = (u8)clampf((base & 255) + crest * 200, 0, 255);
            }
        }
        DCFlushRange(m->pos, m->nverts * 12);
        DCFlushRange(m->clr, m->nverts * 4);
    }
}

static void update_foam(void) {
    Mesh* m = s_foam;
    if (!m || !m->nverts) return;
    GXColor fc = g_wp.sea_foam;
    float t = g_wt;
    u32 now = gfx_frame_count();
    for (int p = 0; p < s_nfp; p++) {
        FoamPt* f = &s_fp[p];
        if (now - s_foam_seen[f->cell] > 2) continue;
        // line 0: the wash lapping at the waterline; line 1: a ripple drifting out and fading
        float wash = 0.5f + 0.5f * fsin(t * 1.25f + f->ph);
        float o0 = -0.25f + 0.45f * wash, w0 = 0.4f + 0.25f * wash;
        float cyc = t * 0.14f + f->ph * 0.16f;
        cyc -= floorf(cyc);
        float o1 = 0.6f + 2.2f * cyc, w1 = 0.35f + 0.5f * cyc;
        float a1 = fsin(PI_F * cyc) * (1 - cyc);
        float alpha[2] = {(0.25f + 0.45f * f->k) * (0.6f + 0.4f * wash), f->k * a1 * 0.35f};
        float off[2][2] = {{o0 - w0 * 0.5f, o0 + w0 * 0.5f}, {o1 - w1 * 0.5f, o1 + w1 * 0.5f}};
        for (int l = 0; l < FOAM_LINES; l++)
            for (int s = 0; s < 2; s++) {
                int v = (p * FOAM_LINES + l) * 2 + s;
                m->pos[v * 3] = f->x + f->dx * off[l][s];
                m->pos[v * 3 + 1] = 0.07f + 0.01f * l;
                m->pos[v * 3 + 2] = f->z + f->dz * off[l][s];
                u8* c = &m->clr[v * 4];
                c[0] = fc.r; c[1] = fc.g; c[2] = fc.b;
                c[3] = (u8)(clampf(alpha[l], 0, 1) * fc.a);
            }
    }
    DCFlushRange(m->pos, m->nverts * 12);
    DCFlushRange(m->clr, m->nverts * 4);
}

static V3 s_last_eye = {0, 20, 60}, s_last_fwd = {0, -0.3f, -1};

static void update_sparks(void) {
    for (int i = 0; i < NSPARK; i++) {
        Spark* s = &s_sp[i];
        s->age += DT;
        if (s->age < s->life) continue;
        // respawn somewhere on open water in front of the last camera
        V3 f = v3_norm(v3(s_last_fwd.x, 0, s_last_fwd.z));
        if (v3_len(f) < 0.1f) f = v3(0, 0, -1);
        V3 r = v3(-f.z, 0, f.x);
        float dist = rng_range(&s_rng, 6, 70), side = rng_range(&s_rng, -0.8f, 0.8f) * dist;
        V3 p = v3_add(v3_add(v3(s_last_eye.x, 0, s_last_eye.z), v3_scale(f, dist)), v3_scale(r, side));
        s->p = p;
        s->age = 0;
        s->life = rng_range(&s_rng, 0.25f, 0.6f);
        s->size = rng_range(&s_rng, 0.25f, 0.5f) * (0.6f + dist * 0.012f);
        if (wt_height(p.x, p.z) > -0.6f) s->life = 0.05f;
    }
}

void ws_update(void) {
    update_near();
    update_foam();
    update_sparks();
}

// ---------------------------------------------------------------- draw

static void draw_foam(Mtx model, float level) {
    Mesh* m = s_foam;
    if (!m || !m->dl_size) return;
    wr_load_model(model);
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    tex_bind(&s_foam_tex, GX_TEXMAP0);
    GX_SetNumTevStages(1);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_RASC);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gfx_cull(GX_CULL_NONE);
    for (int c = 0; c < FCH * FCH; c++) {
        Mesh* f = s_foam_ch[c];
        if (!f || !f->ntris) continue;
        V3 ctr = v3_add(f->center, v3(0, level, 0));
        if (!wr_visible(ctr, f->radius) || wr_dist(ctr) - f->radius > 55 * wr_lod()) continue;
        // neighbours too: segments straddling a cell border use points from both
        int cx = c % FCH, cz = c / FCH;
        for (int dz = -1; dz <= 1; dz++)
            for (int dx = -1; dx <= 1; dx++)
                if (cx + dx >= 0 && cx + dx < FCH && cz + dz >= 0 && cz + dz < FCH) s_foam_seen[(cz + dz) * FCH + cx + dx] = gfx_frame_count();
        wr_bind(f, f->pos, f->clr);
        GX_CallDispList(f->dl, f->dl_size);
        wr_count_tris(f->ntris);
        wr_stat(WS_FOAM, f);
    }
    gfx_cull(GX_CULL_BACK);
}

// sea surface: vertex color x drifting detail, plus the product of two crossing glint
// layers so sparkles appear and vanish as they slide over each other
// open water: vertex colour x two sliding ripple layers (each mid-grey centred, so they only
// modulate), a few fine sun sparkles, then the fresnel sky reflection
static void sea_material(float level) {
    float t = g_wt;
    Mtx t0 = {{1.0f / 3.1f, 0, 0, t * 0.021f}, {0, 0, 1.0f / 3.1f, t * 0.013f}, {0, 0, 0, 1}};
    Mtx t1 = {{0.8f / 2.0f, 0, 0.6f / 2.0f, t * 0.037f}, {-0.6f / 2.0f, 0, 0.8f / 2.0f, -t * 0.019f}, {0, 0, 0, 1}};
    Mtx t2 = {{-0.5f / 1.4f, 0, 0.86f / 1.4f, -t * 0.09f}, {-0.86f / 1.4f, 0, -0.5f / 1.4f, t * 0.07f}, {0, 0, 0, 1}};
    GX_LoadTexMtxImm(t0, GX_TEXMTX0, GX_MTX2x4);
    GX_LoadTexMtxImm(t1, GX_TEXMTX1, GX_MTX2x4);
    GX_LoadTexMtxImm(t2, GX_TEXMTX2, GX_MTX2x4);
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(4);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX0);
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX1);
    GX_SetTexCoordGen(GX_TEXCOORD2, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX2);
    Mtx model;
    mtx_trs(model, v3(0, level, 0), 0, v3(1, 1, 1));
    fresnel_texgen(model, GX_TEXCOORD3, GX_TEXMTX3);
    tex_bind(&s_ripple, GX_TEXMAP0);
    tex_bind(&s_spark, GX_TEXMAP1);
    tex_bind(&s_fresnel, GX_TEXMAP2);
    GX_SetNumTevStages(4);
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
    GX_SetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    // sparkle strength follows the sun: bright at midday, faint in low light
    V3 sun = v3_scale(g_wp.sun_dir, -1);
    GXColor k = color_scale(g_wp.sea_spec, 0.15f + 0.3f * smoothstep(0.05f, 0.7f, sun.y) * (1 - g_wp.moon * 0.6f));
    GX_SetTevKColor(GX_KCOLOR0, k);
    GX_SetTevKColorSel(GX_TEVSTAGE2, GX_TEV_KCSEL_K0);
    GX_SetTevOrder(GX_TEVSTAGE2, GX_TEXCOORD2, GX_TEXMAP1, GX_COLORNULL);
    GX_SetTevSwapMode(GX_TEVSTAGE2, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_KONST, GX_CC_TEXC, GX_CC_CPREV);
    GX_SetTevAlphaIn(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevColorOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    fresnel_stage(GX_TEVSTAGE3, GX_TEXCOORD3, GX_TEXMAP2);
}

// the far band past the detailed patch: vertex colour and the fresnel sky only. at that range
// the ripple layers have mipped down to exactly mid grey, so the two meet without a seam
static void sea_material_far(float level) {
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(1);
    Mtx model;
    mtx_trs(model, v3(0, level, 0), 0, v3(1, 1, 1));
    fresnel_texgen(model, GX_TEXCOORD0, GX_TEXMTX3);
    tex_bind(&s_fresnel, GX_TEXMAP0);
    GX_SetNumTevStages(2);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_RASC);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    fresnel_stage(GX_TEVSTAGE1, GX_TEXCOORD0, GX_TEXMAP0);
}

// low sun (or the moon) lays a glittering path across the water toward the camera: a long
// additive trapezoid on the sea, soft across its width and broken up by the glint layers
static void draw_glitter(const Camera* cam, float level) {
    V3 sun = v3_scale(g_wp.sun_dir, -1);
    float k = g_wp.moon > 0.5f ? 0.45f : smoothstep(0.62f, 0.12f, sun.y);
    // the path only reads from near the water; from high up it would be a slab of light
    k *= smoothstep(45.0f, 8.0f, cam->eye.y - level);
    if (k < 0.02f || sun.y < -0.02f) return;
    V3 az = v3(sun.x, 0, sun.z);
    if (v3_len(az) < 0.05f) return;
    az = v3_norm(az);
    V3 fwd = v3_norm(v3(cam->target.x - cam->eye.x, 0, cam->target.z - cam->eye.z));
    if (v3_dot(fwd, az) < -0.2f) return;
    float R = clampf(cam->zfar * 0.8f, 40, 420);
    V3 side = v3(-az.z, 0, az.x);
    V3 e = v3(cam->eye.x, level + 0.06f, cam->eye.z);
    float n0 = 3.0f, n1 = R * 0.92f, w0 = 2.2f, w1 = R * 0.07f;
    V3 a0 = v3_add(v3_add(e, v3_scale(az, n0)), v3_scale(side, -w0)), a1 = v3_add(v3_add(e, v3_scale(az, n0)), v3_scale(side, w0));
    V3 b0 = v3_add(v3_add(e, v3_scale(az, n1)), v3_scale(side, -w1)), b1 = v3_add(v3_add(e, v3_scale(az, n1)), v3_scale(side, w1));
    GXColor c = g_wp.sea_spec;
    u8 near_a = (u8)(110 * k), far_a = (u8)(220 * k);
    Mtx id, view;
    mtx_identity(id);
    gfx_view_mtx(view);
    GX_LoadPosMtxImm(view, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    // glint texgen matrices were loaded by the sea material this frame
    GX_SetNumTexGens(3);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX1);
    GX_SetTexCoordGen(GX_TEXCOORD2, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX2);
    tex_bind(&g_tex_dot, GX_TEXMAP0);
    tex_bind(&s_ripple, GX_TEXMAP1);
    tex_bind(&s_spark, GX_TEXMAP2);
    GX_SetNumTevStages(3);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_RASC, GX_CC_RASA, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_TEXA);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVREG0);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVREG0);
    GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP1, GX_COLORNULL);
    GX_SetTevSwapMode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_C0, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_A0);
    GX_SetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevKColor(GX_KCOLOR0, rgb(120, 120, 120));
    GX_SetTevKColorSel(GX_TEVSTAGE2, GX_TEV_KCSEL_K0);
    GX_SetTevOrder(GX_TEVSTAGE2, GX_TEXCOORD2, GX_TEXMAP1, GX_COLORNULL);
    GX_SetTevSwapMode(GX_TEVSTAGE2, GX_TEV_SWAP0, GX_TEV_SWAP0);
    // second glint layer adds on top, plus a soft floor of the base glow
    GX_SetTevColorIn(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_C0, GX_CC_TEXC, GX_CC_CPREV);
    GX_SetTevAlphaIn(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevColorOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gfx_blend(BLEND_ADD);
    gfx_depth(true, false);
    gfx_fog_off();
    gfx_cull(GX_CULL_NONE);
    // three rows: faint near the camera, brightest toward the horizon, fading out at the end
    V3 m0 = v3_lerp(a0, b0, 0.7f), m1 = v3_lerp(a1, b1, 0.7f);
    V3 q[8] = {a0, a1, m1, m0, m0, m1, b1, b0};
    float u[8] = {0, 1, 1, 0, 0, 1, 1, 0};
    u8 al[8] = {near_a, near_a, far_a, far_a, far_a, far_a, 0, 0};
    GX_Begin(GX_QUADS, GX_VTXFMT1, 8);
    for (int i = 0; i < 8; i++) {
        GX_Position3f32(q[i].x, q[i].y, q[i].z);
        GX_Color4u8(c.r, c.g, c.b, al[i]);
        GX_TexCoord2f32(u[i], 0.5f);
    }
    GX_End();
    gfx_cull(GX_CULL_BACK);
    wr_count_tris(2);
    (void)id;
}

// flowing water: vertex color (whitewater) + tint, with the glint texture scrolling along v
static void draw_flow(const Mesh* m, GXColor tint, float speed, float stretch, GXColor spec, const Texture* tex, float uscale) {
    if (!m || !m->dl_size) return;
    Mtx id, tm = {{uscale, 0, 0, 0}, {0, 1.0f / stretch, 0, -g_wt * speed}, {0, 0, 1, 0}};
    mtx_identity(id);
    wr_load_model(id);
    wr_bind(m, m->pos, m->clr);
    GX_LoadTexMtxImm(tm, GX_TEXMTX3, GX_MTX2x4);
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX3);
    tex_bind(tex, GX_TEXMAP0);
    GX_SetNumTevStages(2);
    // stage 0: tint brightened toward white by the vertex whitewater amount
    GX_SetTevKColor(GX_KCOLOR0, tint);
    GX_SetTevKColorSel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_KONST, GX_CC_ONE, GX_CC_RASC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevKColor(GX_KCOLOR1, spec);
    GX_SetTevKColorSel(GX_TEVSTAGE1, GX_TEV_KCSEL_K1);
    GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD0, GX_TEXMAP0, GX_COLORNULL);
    GX_SetTevSwapMode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_CPREV);
    GX_SetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gfx_cull(GX_CULL_NONE);
    GX_CallDispList(m->dl, m->dl_size);
    gfx_cull(GX_CULL_BACK);
    wr_count_tris(m->ntris);
    wr_stat(WS_SEA, m);
}

static void draw_river(void) {
    if (!s_river || !wr_visible(s_river->center, s_river->radius + 2)) return;
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, true);
    GXColor tint = color_lerp(color_lerp(g_wp.sea_shallow, g_wp.sea_deep, 0.5f), g_wp.sky_horizon, 0.2f);
    draw_flow(s_river, tint, 0.55f, 2.0f, color_scale(g_wp.sea_spec, 0.22f), &s_ripple, 0.6f);
    if (wr_visible(v3_lerp(s_fall_top, s_fall_base, 0.5f), (s_fall_top.y - s_fall_base.y) * 0.6f + 2)) {
        // falling water takes the light of the hour: bright by day, moonlit at night
        GXColor lit = g_wp.terr_lit, ft = color_lerp(rgb(214, 232, 240), g_wp.sky_horizon, 0.2f);
        ft = rgb((u8)(ft.r * lit.r / 255), (u8)(ft.g * lit.g / 255), (u8)(ft.b * lit.b / 255));
        draw_flow(s_fall_back, color_scale(ft, 0.6f), 1.1f, 7.0f, rgb(70, 70, 70), &s_streak, 1.2f);
        draw_flow(s_fall, color_scale(ft, 0.8f), 1.7f, 9.0f, rgb(115, 115, 115), &s_streak, 1.6f);
        gfx_depth(true, false);
        GXColor mist = color_lerp(WHITE, g_wp.sky_horizon, 0.3f);
        mist = rgb((u8)(mist.r * lit.r / 255), (u8)(mist.g * lit.g / 255), (u8)(mist.b * lit.b / 255));
        // white water boiling over the lip
        for (int i = 0; i < 4; i++) {
            float ph = g_wt * 2.2f + i * 1.7f;
            V3 p = v3_add(s_fall_top, v3((i - 1.5f) * 0.6f, 0.1f + 0.12f * sinf(ph), 0));
            gfx_billboard(p, 1.3f + 0.2f * sinf(ph * 1.3f), 0.9f, ph * 0.2f, with_alpha(mist, 0.55f), NULL);
        }
        // ripples spreading across the plunge pool
        for (int i = 0; i < 4; i++) {
            float ph = fmodf(g_wt * 0.45f + i * 0.25f, 1.0f);
            V3 c = v3(s_fall_base.x, s_fall_base.y + 0.05f, s_fall_base.z);
            wr_ground_tex(c, 0.8f + ph * 3.4f, with_alpha(mist, 0.5f * (1 - ph)), &s_tex_ripple);
        }
        // a mist plume climbing the cliff face
        for (int i = 0; i < 11; i++) {
            float ph = fmodf(g_wt * 0.28f + i * 0.0909f, 1.0f);
            float a = i * 2.39f;
            V3 p = v3_add(s_fall_base, v3(sinf(a) * 0.9f * ph, 0.4f + ph * 4.0f, cosf(a) * 0.9f * ph));
            float sz = 1.8f + ph * 3.4f;
            gfx_billboard(p, sz, sz, a, with_alpha(mist, 0.34f * sinf(PI_F * ph)), NULL);
        }
        gfx_depth(true, true);
    }
}

void ws_draw(float level) {
    const Camera* cam = gfx_current_camera();
    s_last_eye = cam->eye;
    s_last_fwd = v3_sub(cam->target, cam->eye);
    Mtx model;
    mtx_trs(model, v3(0, level, 0), 0, v3(1, 1, 1));
    gfx_blend(BLEND_OFF);
    gfx_depth(true, true);
    sea_material_far(level);
    wr_load_model(model);
    Mesh* fr = wr_detail() >= 2 ? s_far_lo : s_far;
    wr_bind(fr, fr->pos, fr->clr);
    GX_CallDispList(fr->dl, fr->dl_size);
    wr_count_tris(fr->ntris);
    wr_stat(WS_SEA, fr);
    sea_material(level);
    gfx_blend(BLEND_ALPHA);
    wr_load_model(model);
    for (int c = 0; c < SCH * SCH; c++) {
        SeaChunk* ch = &s_ch[c];
        V3 cc = v3_add(ch->m->center, v3(0, level, 0));
        if (!ch->live || !wr_visible(cc, ch->m->radius + 1)) continue;
        ch->seen = gfx_frame_count();
        float cd = wr_dist(cc) - ch->m->radius;
        static const float S1[3] = {45, 27, 8}, S2[3] = {1e9f, 1e9f, 26};
        int dt = wr_detail();
        Mesh* m = (cd > S1[dt] && ch->lod->ntris) ? ch->lod : ch->m;
        if (cd > S2[dt] && ch->lod2->ntris) m = ch->lod2;
        wr_bind(m, m->pos, m->clr);
        GX_CallDispList(m->dl, m->dl_size);
        wr_count_tris(m->ntris);
        wr_stat(WS_SEA, m);
    }
    draw_river();
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    draw_glitter(cam, level);
    wr_fog_restore();
    gfx_blend(BLEND_ALPHA);
    if (wr_detail() < 2) draw_foam(model, level);
    // sparkles where the sun reflects toward the camera
    wr_additive_begin();
    V3 L = v3_scale(g_wp.sun_dir, -1);
    for (int i = 0; i < NSPARK && wr_detail() == 0; i++) {
        Spark* s = &s_sp[i];
        if (s->age >= s->life) continue;
        V3 p = v3(s->p.x, level + 0.12f + ws_wave(s->p.x, s->p.z), s->p.z);
        V3 v = v3_norm(v3_sub(p, cam->eye));
        V3 r = v3(v.x, -v.y, v.z);
        float k = smoothstep(0.82f, 0.985f, v3_dot(r, L));
        float tw = sinf(PI_F * s->age / s->life);
        float a = k * tw;
        if (a < 0.02f) continue;
        GXColor c = g_wp.sea_spec;
        c.a = (u8)(clampf(a, 0, 1) * 255);
        gfx_billboard(p, s->size * 1.6f, s->size * 0.7f, 0, c, NULL);
    }
    wr_additive_end();
    gfx_blend(BLEND_OFF);
    gfx_depth(true, true);
}
