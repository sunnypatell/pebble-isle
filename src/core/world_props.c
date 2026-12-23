// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// props: reusable standalone pieces (palm, rock, bush, flower, crate, buoy) and the island
// dressing (vegetation, street furniture, beach kit) merged into a few region meshes
#include "world_internal.h"
#include <ogc/lwp_watchdog.h>
#include "test.h"

#include <stdlib.h>

static float h01(u32 h) { return (h & 0xffff) / 65535.0f; }

// ---------------------------------------------------------------- builder helpers

void wb_flat_tri(V3 a, V3 b, V3 c, GXColor col) {
    V3 n = v3_norm(v3_cross(v3_sub(b, a), v3_sub(c, a)));
    u16 i = mb_vert(a, n, col), j = mb_vert(b, n, col), k = mb_vert(c, n, col);
    mb_tri(i, j, k);
}

void wb_flat_quad(V3 a, V3 b, V3 c, V3 d, GXColor col) {
    wb_flat_tri(a, b, c, col);
    wb_flat_tri(a, c, d, col);
}

// tapered cylinder, radius r0 at y=0 to r1 at y=1 (local), smooth sides
void wb_frustum(Mtx xf, float r0, float r1, int seg, GXColor c0, GXColor c1, bool cap) {
    Mtx inv, it;
    guMtxInverse(xf, inv);
    guMtxTranspose(inv, it);
    u16 base = mb_count();
    for (int i = 0; i <= seg; i++) {
        float a = TAU_F * i / seg, s = sinf(a), c = cosf(a);
        V3 n = v3_norm(mtx_apply_dir(it, v3_norm(v3(s, r0 - r1, c))));
        mb_vert(mtx_apply(xf, v3(s * r0, 0, c * r0)), n, c0);
        mb_vert(mtx_apply(xf, v3(s * r1, 1, c * r1)), n, c1);
    }
    for (int i = 0; i < seg; i++) {
        u16 a = base + i * 2;
        mb_quad(a, a + 2, a + 3, a + 1);
    }
    if (cap) {
        V3 n = v3_norm(mtx_apply_dir(it, v3(0, 1, 0)));
        u16 ctr = mb_vert(mtx_apply(xf, v3(0, 1, 0)), n, c1);
        u16 rim = mb_count();
        for (int i = 0; i <= seg; i++) {
            float a = TAU_F * i / seg;
            mb_vert(mtx_apply(xf, v3(sinf(a) * r1, 1, cosf(a) * r1)), n, c1);
        }
        for (int i = 0; i < seg; i++) mb_tri(ctr, rim + i, rim + i + 1);
    }
}

// faceted boulder: jittered lattice sphere with a flattened base and per-face color
static bool s_rock_lod, s_emit_xfar;   // far version, and the very far silhouette layer
static bool s_rock_uv;      // emitting the textured near version

// smooth boulder: a lat-long sphere pushed about by low-frequency noise, cut by a couple of
// cleavage planes (broad flat faces), flattened underneath, with shared smoothed normals.
// colour carries mottling, moss on the tops and a damp darker foot; the near version gets uvs
// for the rock detail texture
static void wb_boulder(Mtx xf, u32 seed, GXColor base, int su, int sv, bool uv) {
    enum { MU = 13, MV = 9 };
    V3 p[MV + 1][MU + 1], n[MV + 1][MU + 1];
    float ox = h01(seed) * 40, oz = h01(seed >> 7) * 40;
    V3 cut[2];
    float cut_d[2];
    for (int c = 0; c < 2; c++) {
        float a = TAU_F * h01(seed >> (9 + c * 5)), e = 0.2f + 0.9f * h01(seed >> (13 + c * 3));
        cut[c] = v3(cosf(e) * sinf(a), sinf(e) * 0.6f, cosf(e) * cosf(a));
        cut[c] = v3_norm(cut[c]);
        cut_d[c] = 0.62f + 0.18f * h01(seed >> (17 + c));
    }
    for (int j = 0; j <= sv; j++)
        for (int i = 0; i <= su; i++) {
            float th = PI_F * j / sv, ph = TAU_F * (i % su) / su;
            V3 d = v3(sinf(th) * sinf(ph), cosf(th), sinf(th) * cosf(ph));
            float r = 1 + 0.2f * wt_noise(d.x * 1.5f + ox, d.z * 1.5f + oz) + 0.1f * wt_noise(d.y * 2.6f + oz, (d.x - d.z) * 2.6f + ox);
            V3 q = v3_scale(d, r);
            for (int c = 0; c < 2; c++) {
                float k = v3_dot(q, cut[c]) - cut_d[c];
                if (k > 0) q = v3_sub(q, v3_scale(cut[c], k * 0.85f));
            }
            q.y *= 0.78f;
            if (q.y < -0.32f) q.y = -0.32f - (q.y + 0.32f) * 0.2f;
            p[j][i] = q;
        }
    // smooth normals from the neighbouring grid points
    for (int j = 0; j <= sv; j++)
        for (int i = 0; i <= su; i++) {
            int jn = j == 0 ? 1 : j == sv ? sv - 1 : j + 1, jp = j == 0 ? 0 : j == sv ? sv : j - 1;
            V3 du = v3_sub(p[j][(i + 1) % su], p[j][(i + su - 1) % su]);
            V3 dv = v3_sub(p[jn][i % su], p[jp][i % su]);
            V3 nn = v3_cross(dv, du);
            if (j == 0) nn = v3(0, 1, 0);
            if (j == sv) nn = v3(0, -1, 0);
            n[j][i] = v3_norm(nn);
        }
    Mtx it, inv;
    guMtxInverse(xf, inv);
    guMtxTranspose(inv, it);
    float moss = 0.25f + 0.35f * h01(seed >> 3);
    u16 b0 = mb_count();
    for (int j = 0; j <= sv; j++)
        for (int i = 0; i <= su; i++) {
            V3 q = p[j][i], wn = v3_norm(mtx_apply_dir(it, n[j][i])), w = mtx_apply(xf, q);
            float mott = 0.93f + 0.12f * wt_noise(w.x * 0.9f + ox, w.z * 0.9f + w.y * 0.7f);
            GXColor col = color_scale(base, mott);
            col = color_lerp(col, rgb(112, 138, 84), moss * smoothstep(0.55f, 0.95f, wn.y) * (0.6f + 0.4f * wt_noise(w.x * 1.7f, w.z * 1.7f)));
            // damp foot and shaded creases where the rock meets the ground
            col = color_scale(col, lerpf(0.7f, 1.0f, smoothstep(-0.3f, 0.15f, q.y)));
            if (uv) mb_vert_uv(w, wn, col, (float)i / su * 3.0f, q.y * 1.6f + (float)j * 0.02f);
            else mb_vert(w, wn, col);
        }
    for (int j = 0; j < sv; j++)
        for (int i = 0; i < su; i++) {
            u16 a = b0 + j * (su + 1) + i, b = a + su + 1;
            if (j != 0) mb_tri(a, b, a + 1);
            if (j != sv - 1) mb_tri(a + 1, b, b + 1);
        }
}

// a boulder with a smaller companion or two leaning on it, all part buried at their own angles
static void rock_cluster(V3 pos, float yaw, float s, float stretch, float squash, u32 seed, GXColor base, bool stack) {
    int su = s_rock_lod ? (s_emit_xfar ? 6 : 7) : s < 0.7f ? 7 : 9, sv = s_rock_lod ? (s_emit_xfar ? 3 : 4) : s < 0.7f ? 5 : 6;
    bool uv = s_rock_uv;
    Mtx xf;
    float tx = (h01(seed >> 4) - 0.5f) * (stack ? 0.15f : 0.5f), tz = (h01(seed >> 8) - 0.5f) * (stack ? 0.15f : 0.5f);
    float y = pos.y + s * (stack ? 0.2f : -0.3f);
    for (int k = 0; k < 6 && !stack; k++) {
        // the downhill side must reach the ground too
        float a = TAU_F * k / 6, r = s * 0.8f;
        y = minf(y, wt_height(pos.x + sinf(a) * r, pos.z + cosf(a) * r) + s * 0.12f);
    }
    mtx_trs_local(xf, v3(pos.x, y, pos.z), v3(tx, yaw, tz), v3(s * stretch, s * squash, s * (0.85f + 0.3f * h01(seed >> 5))));
    wb_boulder(xf, seed, base, su, sv, uv);
    if (stack || s < 0.6f || s_rock_lod) return;
    int extra = 1 + (int)(h01(seed >> 11) * 2.2f);
    for (int k = 0; k < extra; k++) {
        u32 h = wt_hash(k, (int)seed);
        float a = yaw + TAU_F * h01(h), d = s * (0.75f + 0.35f * h01(h >> 6)), cs = s * (0.3f + 0.25f * h01(h >> 12));
        V3 c = v3(pos.x + sinf(a) * d, 0, pos.z + cosf(a) * d);
        c.y = wt_height(c.x, c.z) - cs * 0.3f;
        mtx_trs_local(xf, c, v3((h01(h >> 3) - 0.5f) * 0.8f, TAU_F * h01(h >> 9), (h01(h >> 15) - 0.5f) * 0.8f),
                      v3(cs * (1 + 0.3f * h01(h >> 18)), cs * 0.8f, cs));
        wb_boulder(xf, h, wb_vary(base, h, 0.05f), 7, 5, uv);
    }
}


// ---------------------------------------------------------------- baked lighting for static props

// static prop meshes keep their unlit colors and, per vertex, the terrain grid vertex whose
// baked sun visibility they inherit (the prop's base), then get relit for each time of day
typedef struct { Mesh* m; u32* base; u16* ref; u16* site; u8* ao; } Baked;
#define MAX_BAKED 640
static Baked s_baked[MAX_BAKED];
static int s_nbaked;
static u16 *s_vref, *s_vsite;

#define SITE_TOP 0x8000      // shaded as the air above the prop

static u32 s_vmarked;        // how far up the two tables anything is noted

// the vertices of one prop: the grid vertex under it (contact darkening) and its shading site
static void vref_mark(u16 from, u16 to, float x, float z, u16 site) {
    u16 r = (u16)wt_grid_ref(x, z);
    for (u32 v = from; v < to; v++) { s_vref[v] = r; s_vsite[v] = s_vsite[v] == SITE_TOP ? site | SITE_TOP : site; }
    if (to > s_vmarked) s_vmarked = to;
}

// a canopy is lit from above, never dimmed by the shadow it throws itself and only halfway by a palm over it
static void open_air(u16 from) {
    for (u32 v = from; v < mb_count(); v++) s_vsite[v] = SITE_TOP;
    if (mb_count() > s_vmarked) s_vmarked = mb_count();
}

// the inside of a canopy from the pole out to its rim: daylight comes through the cloth or straw
static void lining(V3 mid, V3 a, V3 b, GXColor c) {
    V3 up = v3(0, 1, 0);
    u16 v = mb_vert(mid, up, color_scale(c, 0.66f));
    mb_vert(a, up, color_scale(c, 0.84f));
    mb_vert(b, up, color_scale(c, 0.84f));
    mb_tri(v, v + 1, v + 2);
}

static Mesh* bake_end(void) {
    Mesh* m = mb_end();
    test_expect(!m->nverts || s_nbaked < MAX_BAKED, "baked prop registry full");
    if (m->nverts && s_nbaked < MAX_BAKED) {
        Baked* b = &s_baked[s_nbaked++];
        b->m = m;
        b->base = pi_alloc(m->nverts * 4, 8, "island props");
        b->ref = pi_alloc(m->nverts * 2, 8, "island props");
        b->site = pi_alloc(m->nverts * 2, 8, "island props");
        for (int v = 0; v < m->nverts; v++) {
            const u8* c = &m->clr[v * 4];
            b->base[v] = ((u32)c[0] << 24) | ((u32)c[1] << 16) | ((u32)c[2] << 8) | c[3];
            b->ref[v] = s_vref[v] != 0xffff ? s_vref[v] : (u16)wt_grid_ref(m->pos[v * 3], m->pos[v * 3 + 2]);
            b->site[v] = s_vsite[v];
        }
    }
    memset(s_vref, 0xff, s_vmarked * 2);
    memset(s_vsite, 0xff, s_vmarked * 2);
    s_vmarked = 0;
    return m;
}

// a building or landmark is one shading site, sized from its mesh
static u16 site_from_mesh(const Mesh* m) {
    if (!m || !m->nverts) return 0xffff;
    V3 lo = v3(1e9f, 1e9f, 1e9f), hi = v3(-1e9f, -1e9f, -1e9f);
    for (int v = 0; v < m->nverts; v++) {
        V3 p = v3(m->pos[v * 3], m->pos[v * 3 + 1], m->pos[v * 3 + 2]);
        lo = v3(minf(lo.x, p.x), minf(lo.y, p.y), minf(lo.z, p.z));
        hi = v3(maxf(hi.x, p.x), maxf(hi.y, p.y), maxf(hi.z, p.z));
    }
    float cx = (lo.x + hi.x) * 0.5f, cz = (lo.z + hi.z) * 0.5f;
    return (u16)wsm_site(cx, cz, maxf(lo.y, wt_height(cx, cz)), hi.y - maxf(lo.y, wt_height(cx, cz)));
}

static void site_assign(const Mesh* m, u16 site) {
    for (int i = 0; i < s_nbaked; i++)
        if (s_baked[i].m == m)
            for (int v = 0; v < m->nverts; v++) s_baked[i].site[v] = site;
}

static WLight s_light;   // for one pass over every baked mesh

static void bake_range(Baked* b, int v0, int v1) {
    Mesh* m = b->m;
    // first bake: cache the contact darkening; the grid refs are not needed after that
    if (!b->ao) {
        b->ao = pi_alloc(m->nverts, 8, "island props");
        for (int v = 0; v < m->nverts; v++) {
            int ref = b->ref[v];
            float ground = wt_grid(ref % (WT_N + 1), ref / (WT_N + 1));
            b->ao[v] = (u8)((0.8f + 0.2f * smoothstep(0.0f, 1.4f, m->pos[v * 3 + 1] - ground)) * 255);
        }
        free(b->ref);
        b->ref = NULL;
    }
    for (int v = v0; v < v1; v++) {
        const f32* n = &m->nrm[v * 3];
        u16 st = b->site[v];
        float face = st == 0xffff ? wsm_face(m->pos[v * 3], m->pos[v * 3 + 2]) : wsm_site_face(st & ~SITE_TOP);
        float sh = st == 0xffff ? wsm_sun(m->pos[v * 3], m->pos[v * 3 + 2]) :
                   st & SITE_TOP ? lerpf(0.5f, 1, wsm_site_shade(st & ~SITE_TOP, 1e9f)) : wsm_site_shade(st, m->pos[v * 3 + 1]);
        float l[3], ao = b->ao[v] * (1.0f / 255);
        wsm_lit(&s_light, v3(n[0], n[1], n[2]), sh, face, l);
        u32 c = b->base[v];
        u8* p = &m->clr[v * 4];
        p[0] = (u8)minf(((c >> 24) & 255) * l[0] * ao, 255);
        p[1] = (u8)minf(((c >> 16) & 255) * l[1] * ao, 255);
        p[2] = (u8)minf(((c >> 8) & 255) * l[2] * ao, 255);
    }
}

// tint for instanced foliage: how an upward-facing leaf is lit, dimmed by shadow at the crown
static GXColor foliage_tint(int site) {
    WLight w = wsm_light();
    float l[3];
    wsm_lit_k(&w, smoothstep(-0.3f, 0.6f, w.to_sun.y * 0.7f + 0.3f), 1, wsm_site_shade(site, 1e9f), wsm_site_face(site), l);
    return rgb((u8)minf(l[0] * 255, 255), (u8)minf(l[1] * 255, 255), (u8)minf(l[2] * 255, 255));
}

// ---------------------------------------------------------------- registries

#define MAX_LAMPS 80
static V3 s_lamps[MAX_LAMPS];
static V3 s_lamp_pool[MAX_LAMPS][GLOW_PTS];   // the ground each lamp lights
static bool s_lamp_small[MAX_LAMPS];
static int s_nlamps;
typedef struct { V3 c, size; float yaw; bool small; } Box;
#define MAX_EMIT 96
static Box s_glass_q[MAX_EMIT], s_core_q[MAX_EMIT];
static int s_nglass, s_ncore;
typedef struct { V3 top; float yaw, s, ph; int v; int ref; } Crown;
#define MAX_CROWNS 64
static Crown s_crowns[MAX_CROWNS];
static int s_ncrowns;
typedef struct { V3 top; float yaw, w, h, ph; GXColor c; } Flag;
#define MAX_FLAGS 8
static Flag s_flags[MAX_FLAGS];
static int s_nflags;

void wp_add_lamp(V3 p) {
    if (s_nlamps < MAX_LAMPS) { s_lamps[s_nlamps] = p; s_lamp_small[s_nlamps++] = false; }
}
void wp_add_lamp_small(V3 p) {
    if (s_nlamps < MAX_LAMPS) { s_lamps[s_nlamps] = p; s_lamp_small[s_nlamps++] = true; }
}
void wp_add_glass(V3 c, V3 size, float yaw) { if (s_nglass < MAX_EMIT) s_glass_q[s_nglass++] = (Box){c, size, yaw, false}; }
void wp_add_core(V3 c, V3 size, float yaw) { if (s_ncore < MAX_EMIT) s_core_q[s_ncore++] = (Box){c, size, yaw, size.y < 0.2f}; }
static u16 s_emit_site = 0xffff;
static void add_crown(V3 top, float yaw, float s, int v, float ph, float bx, float bz) {
    (void)bx; (void)bz;
    if (s_ncrowns < MAX_CROWNS) s_crowns[s_ncrowns++] = (Crown){top, yaw, s, ph, v, s_emit_site};
}
static void add_flag(V3 top, float yaw, float w, float h, GXColor c) {
    if (s_nflags < MAX_FLAGS) { s_flags[s_nflags] = (Flag){top, yaw, w, h, s_nflags * 1.7f, c}; s_nflags++; }
}

// ---------------------------------------------------------------- vegetation

static const GXColor BARK_A = {138, 118, 96, 255}, BARK_B = {164, 144, 118, 255};
static const GXColor FROND_A = {58, 104, 56, 255}, FROND_B = {104, 144, 70, 255};

// slender trunk curving along local +x, ringed by its texture near the camera; returns the top point
static V3 palm_trunk(Mtx xf, float height, float bend, bool lod) {
    const int rows = s_emit_xfar ? 2 : lod ? 3 : 6, sides = s_emit_xfar ? 4 : lod ? 5 : 6;
    Mtx it, inv;
    guMtxInverse(xf, inv);
    guMtxTranspose(inv, it);
    u16 b0 = mb_count();
    V3 top = v3(0, 0, 0);
    for (int k = 0; k <= rows; k++) {
        float t = (float)k / rows;
        V3 c = v3(bend * height * t * t, height * t - (k == 0 ? 0.2f : 0), 0);
        V3 tg = v3_norm(v3(2 * bend * height * t, height, 0));
        V3 sx = v3_norm(v3_cross(tg, v3(0, 0, 1))), sz = v3(0, 0, 1);
        float r = 0.25f * (1.0f - 0.36f * t) * (k == 0 ? 1.25f : 1.0f);
        GXColor rc = color_scale(color_lerp(BARK_A, BARK_B, 0.2f + 0.4f * t), lod ? 1.0f : 1.2f);
        for (int i = 0; i <= sides; i++) {
            float a2 = TAU_F * i / sides;
            V3 d = v3_add(v3_scale(sx, cosf(a2)), v3_scale(sz, sinf(a2)));
            V3 p = mtx_apply(xf, v3_add(c, v3_scale(d, r))), n = v3_norm(mtx_apply_dir(it, d));
            if (lod) mb_vert(p, n, rc);
            else mb_vert_uv(p, n, rc, (float)i / sides, height * t);
        }
        top = c;
    }
    for (int k = 0; k < rows; k++)
        for (int i = 0; i < sides; i++) {
            u16 a2 = b0 + k * (sides + 1) + i, b2 = a2 + sides + 1;
            mb_quad(a2, b2, b2 + 1, a2 + 1);
        }
    return mtx_apply(xf, top);
}

static Texture s_tex_frond, s_tex_leaf, s_tex_far, s_tex_bark;

// frond texture: an opaque midrib (u = 0.5) with angled leaflets either side, tip at v = 1
static void build_foliage_textures(void) {
    enum { FW = 32, FH = 128 };
    static u8 px[FW * FH * 4];
    for (int y = 0; y < FH; y++)
        for (int x = 0; x < FW; x++) {
            float u = (x + 0.5f) / FW, v = (y + 0.5f) / FH, d = fabsf(u - 0.5f) * 2;
            float reach = (0.18f + 0.82f * powf(maxf(sinf(PI_F * minf(v * 1.05f, 1.0f)), 0), 0.6f)) * (v < 0.04f ? 0 : 1);
            float stripe = v * 30.0f - d * 3.2f;
            stripe -= floorf(stripe);
            bool leaf = d < reach && stripe < 0.62f && d > 0.05f;
            bool rib = d < 0.09f;
            u8* q = px + (y * FW + x) * 4;
            float in = rib ? 0.85f : 0.62f + 0.38f * (1 - d) + 0.08f * sinf(v * 40);
            q[0] = q[1] = q[2] = (u8)(saturate(in) * 255);
            q[3] = (rib || leaf) ? 255 : 0;
        }
    wr_tex_mip_ia8(&s_tex_frond, FW, FH, px, 5);
}

// old frond bases stacked up a trunk: pale above each ragged lip, in shadow just under the next one
static void build_bark_texture(void) {
    enum { W = 32, H = 64, RING = 16 };
    static u8 px[W * H * 4];
    for (int x = 0; x < W; x++)
        for (int y = 0; y < H; y++) {
            float below = 0, above = RING;
            for (int b = -1; b <= H / RING; b++) {
                int k = b & 3;
                float u = TAU_F * (x + 0.5f) / W, lip = b * RING + 1.7f * sinf(u * 2 + k * 2.1f) + 1.1f * sinf(u * 5 + k * 4.3f) - y - 0.5f;
                if (lip <= 0) below = -lip;
                else { above = lip; break; }
            }
            float fibre = h01(wt_hash(x * 3 + (y / RING) * 57, 6161)) - 0.5f, f = below / (below + above);
            float v = lerpf(1.0f, 0.8f, f) + 0.12f * fibre - 0.36f * smoothstep(3.0f, 0.5f, above) + 0.05f * smoothstep(2.5f, 0.5f, below);
            u8* q = px + (y * W + x) * 4;
            q[0] = q[1] = q[2] = q[3] = (u8)(saturate(v) * 255);   // i8 is encoded from alpha
        }
    tex_create_mip(&s_tex_bark, W, H, px, GX_TF_I8, true, 4);
}

static void build_leaf_texture(void) {
    // leaf cluster: overlapping oval leaves in a round clump; the top-left corner is solid
    enum { S = 64 };
    static u8 lp[S * S * 4];
    memset(lp, 0, sizeof lp);
    for (int i = 0; i < 70; i++) {
        u32 h = wt_hash(i, 8181);
        float a = TAU_F * h01(h), r = 25.0f * sqrtf(h01(h >> 5));
        float cx = 32 + sinf(a) * r, cy = 32 + cosf(a) * r * 0.9f;
        float rot = TAU_F * h01(h >> 11), cr = cosf(rot), sr = sinf(rot), len = 6.0f + 3.5f * h01(h >> 17), wid = 2.6f + 1.2f * h01(h >> 21);
        // sunlit leaves on top, the underside of the clump in its own shade
        float shade = 0.86f - 0.42f * smoothstep(8, 58, cy) + 0.24f * (h01(h >> 25) - 0.3f);
        for (int y = (int)(cy - len - 1); y <= (int)(cy + len + 1); y++)
            for (int x = (int)(cx - len - 1); x <= (int)(cx + len + 1); x++) {
                if (x < 0 || y < 0 || x >= S || y >= S) continue;
                float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                float lx = dx * cr + dy * sr, ly = -dx * sr + dy * cr;
                if ((lx * lx) / (len * len) + (ly * ly) / (wid * wid) > 1) continue;
                u8* q = lp + (y * S + x) * 4;
                q[0] = q[1] = q[2] = (u8)(saturate(shade + 0.1f * (1 - fabsf(ly) / wid)) * 255);
                q[3] = 255;
            }
    }
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) {
            u8* q = lp + (y * S + x) * 4;
            q[0] = q[1] = q[2] = 230;
            q[3] = 255;
        }
    wr_tex_mip_ia8(&s_tex_leaf, S, S, lp, 6);
}

// the distant woods in one sheet: a broadleaf crown and a low bush on the left, a conifer on the right
static void build_far_texture(void) {
    enum { F = 128 };
    u8* px = pi_alloc(F * F * 4, 8, "island props");
    memset(px, 0, F * F * 4);
    // rounded masses of leaves, the far ones first: each lit on top, dark where it tucks under the next
    static const float MASS[2][11][3] = {
        {{16, 34, 13}, {48, 34, 13}, {32, 22, 15}, {11, 42, 9}, {53, 42, 9}, {22, 18, 12}, {43, 19, 12}, {24, 40, 13}, {41, 41, 13}, {32, 30, 13}, {33, 13, 10}},
        {{12, 42, 10}, {52, 42, 10}, {32, 30, 14}, {20, 32, 12}, {45, 33, 12}, {8, 50, 7}, {56, 50, 7}, {24, 45, 13}, {40, 46, 13}, {32, 40, 12}, {30, 24, 9}}};
    for (int k = 0; k < 2; k++)
        for (int i = 0; i < 11; i++) {
            float cx = MASS[k][i][0], cy = MASS[k][i][1], r = MASS[k][i][2];
            for (int y = clampi((int)(cy - r * 1.2f), 1, 62); y < 63 && y < cy + r * 1.2f; y++)
                for (int x = clampi((int)(cx - r * 1.2f), 1, 62); x < 63 && x < cx + r * 1.2f; x++) {
                    float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                    if (dx * dx + dy * dy > r * r * 1.4f) continue;
                    float a = atan2f(dy, dx), rr = r * (1 + 0.09f * sinf(a * 7 + i * 1.7f) + 0.09f * sinf(a * 12 + i * 4.1f)), d = sqrtf(dx * dx + dy * dy) / rr;
                    if (d > 1) continue;
                    float leaf = h01(wt_hash(x / 2 + k * 71, y / 2 + i * 131)) - 0.5f;
                    float up = -dy / rr * 0.75f - dx / rr * 0.2f + sqrtf(1 - d * d) * 0.45f;
                    float lit = lerpf(0.4f, 1.0f, smoothstep(-0.55f, 0.85f, up + leaf * 0.5f)) * lerpf(1, 0.72f, smoothstep(22, 58, y));
                    u8* q = px + ((y + k * 64) * F + x) * 4;
                    q[0] = q[1] = q[2] = (u8)(saturate(lit) * 255);
                    q[3] = d > 0.86f && leaf > 0.24f ? 0 : 255;
                }
        }
    // boughs from the ground up, so each hangs over the one below; tips catch the light
    for (int y = 100; y < 127; y++)
        for (int x = 93; x < 98; x++) { u8* q = px + (y * F + x) * 4; q[0] = q[1] = q[2] = 96; q[3] = 255; }
    for (int i = 0; i < 74; i++) {
        u32 h = wt_hash(i, 5151);
        float v = 1 - (float)i / 74, y0 = 4 + 102 * v + 3 * h01(h), len = (2.5f + 26 * powf(v, 0.85f)) * (0.72f + 0.34f * h01(h >> 7));
        float dir = i % 5 == 4 ? (h01(h >> 14) - 0.5f) * 0.9f : i & 1 ? 1 : -1, tone = 0.8f + 0.2f * h01(h >> 18);
        for (float t = 0; t <= 1; t += 0.5f / maxf(len, 4)) {
            float x = 95.5f + dir * len * t, top = y0 + len * (0.42f * t * t - 0.05f), th = (3.2f + 0.2f * len) * (1 - 0.7f * t) + 1;
            float needle = h01(wt_hash((int)(x * 1.5f), i)) * 2.5f;
            for (int y = (int)top; y < (int)(top + th + needle); y++) {
                if (y < 0 || y > 124 || x < 65 || x > 126) continue;
                u8* q = px + (y * F + (int)x) * 4;
                q[0] = q[1] = q[2] = (u8)(255 * saturate(tone * (0.5f + 0.42f * t + 0.22f * (y - top < 1.5f) - 0.3f * (y - top) / (th + needle))));
                q[3] = 255;
            }
        }
    }
    wr_tex_mip_ia8(&s_tex_far, F, F, px, 6);
    free(px);
}

// upright cards crossed through one middle, lit as a round crown would be
static void far_cards(V3 c, float hw, float hh, float yaw, int n, GXColor col, float u0, float v0, float u1, float v1) {
    for (int k = 0; k < n; k++) {
        float a = yaw + PI_F * k / n;
        V3 d = v3(sinf(a) * hw, 0, cosf(a) * hw), up = v3(0, hh, 0), nr = v3_norm(v3(cosf(a) * 0.25f, 1, -sinf(a) * 0.25f));
        GXColor lo = color_scale(col, 0.8f);
        u16 q0 = mb_vert_uv(v3_sub(v3_sub(c, d), up), nr, lo, u0, v1), q1 = mb_vert_uv(v3_sub(v3_add(c, d), up), nr, lo, u1, v1);
        u16 q2 = mb_vert_uv(v3_add(v3_add(c, d), up), nr, col, u1, v0), q3 = mb_vert_uv(v3_add(v3_sub(c, d), up), nr, col, u0, v0);
        mb_quad(q0, q1, q2, q3);
    }
}

static void fir(V3 p, float yaw, float s, u32 seed, int cards) {
    far_cards(v3_add(p, v3(0, 2.45f * s, 0)), 1.72f * s, 2.5f * s, yaw, cards, wb_vary(rgb(92, 142, 86), seed, 0.12f), 0.504f, 0.004f, 0.996f, 0.996f);
}

static void far_leaves(V3 p, u8 kind, float yaw, float s, u32 seed) {
    if (kind == 0) fir(p, yaw, s, seed, 3);
    else if (kind == 1) {
        GXColor g = wb_vary(rgb(138, 180, 88), seed, 0.14f);
        far_cards(v3_add(p, v3(0, 3.05f * s, 0)), 2.15f * s, 1.85f * s, yaw, 3, g, 0.0f, 0.02f, 0.5f, 0.46f);
        // a lid, so the crown is round from the air too
        V3 c = v3_add(p, v3(0, 3.35f * s, 0));
        float r = 1.5f * s;
        u16 q0 = mb_vert_uv(v3_add(c, v3(-r, 0, r)), v3(0, 1, 0), g, 0.06f, 0.3f), q1 = mb_vert_uv(v3_add(c, v3(r, 0, r)), v3(0, 1, 0), g, 0.44f, 0.3f);
        u16 q2 = mb_vert_uv(v3_add(c, v3(r, 0, -r)), v3(0, 1, 0), g, 0.44f, 0.03f), q3 = mb_vert_uv(v3_add(c, v3(-r, 0, -r)), v3(0, 1, 0), g, 0.06f, 0.03f);
        mb_quad(q0, q1, q2, q3);
    } else far_cards(v3_add(p, v3(0, 0.36f * s, 0)), 0.92f * s, 0.56f * s, yaw, 2, wb_vary(rgb(130, 176, 90), seed, 0.12f), 0.0f, 0.62f, 0.5f, 0.93f);
}

// fronds arch out and droop as textured cards with a folded midrib; coconuts sit on the
// solid midrib texels so the whole crown is one cutout draw
static void palm_crown(int fronds, int st, float len_k, u32 seed, bool nuts) {
    // st == 1 is the very-far crown: one flat, arched card per frond
    if (st == 1) {
        for (int f = 0; f < fronds; f++) {
            u32 h = wt_hash(f, (int)seed);
            float yaw = TAU_F * (f + 0.3f * h01(h)) / fronds;
            float lift = 0.35f + 0.5f * h01(h >> 5), len = (2.9f + 1.0f * h01(h >> 9)) * len_k;
            V3 dir = v3(sinf(yaw), 0, cosf(yaw)), side = v3(cosf(yaw), 0, -sinf(yaw));
            GXColor c0 = wb_vary(FROND_A, h >> 3, 0.08f), c1 = wb_vary(FROND_B, h >> 7, 0.08f);
            V3 n = v3_norm(v3_add(v3(0, 1, 0), v3_scale(dir, -0.4f)));
            u16 b = mb_count();
            for (int k = 0; k < 3; k++) {
                float s = k * 0.5f, w = k == 1 ? 0.7f : 0.12f;
                V3 c = v3_add(v3_scale(dir, len * s), v3(0, lift * s - (1.35f + lift) * s * s, 0));
                GXColor col = color_lerp(c0, c1, s);
                mb_vert_uv(v3_add(c, v3_scale(side, w)), n, col, 0.0f, s);
                mb_vert_uv(v3_sub(c, v3_scale(side, w)), n, col, 1.0f, s);
            }
            mb_quad(b, b + 2, b + 3, b + 1);
            mb_quad(b + 2, b + 4, b + 5, b + 3);
        }
        return;
    }
    for (int f = 0; f < fronds; f++) {
        u32 h = wt_hash(f, (int)seed);
        float yaw = TAU_F * (f + 0.3f * h01(h)) / fronds;
        float lift = 0.35f + 0.5f * h01(h >> 5), len = (2.9f + 1.0f * h01(h >> 9)) * len_k;
        V3 dir = v3(sinf(yaw), 0, cosf(yaw)), side = v3(cosf(yaw), 0, -sinf(yaw));
        GXColor c0 = wb_vary(FROND_A, h >> 3, 0.08f), c1 = wb_vary(FROND_B, h >> 7, 0.08f);
        u16 base = mb_count();
        for (int k = 0; k <= st; k++) {
            float s = (float)k / st;
            float w = 0.75f * sinf(PI_F * powf(s, 0.6f)) + 0.08f;
            float y = lift * s - (1.35f + lift) * s * s;
            V3 c = v3_add(v3_scale(dir, len * s), v3(0, y, 0));
            V3 n = v3_norm(v3_add(v3(0, 1, 0), v3_scale(dir, -0.4f)));
            GXColor col = color_lerp(c0, c1, s);
            mb_vert_uv(v3_add(v3_add(c, v3_scale(side, w)), v3(0, -0.35f * w, 0)), n, color_scale(col, 0.9f), 0.0f, s);
            mb_vert_uv(c, n, col, 0.5f, s);
            mb_vert_uv(v3_add(v3_sub(c, v3_scale(side, w)), v3(0, -0.35f * w, 0)), n, color_scale(col, 0.9f), 1.0f, s);
        }
        for (int k = 0; k < st; k++) {
            u16 a = base + k * 3;
            mb_quad(a, a + 3, a + 4, a + 1);
            mb_quad(a + 1, a + 4, a + 5, a + 2);
        }
    }
    if (!nuts) return;
    for (int c = 0; c < 3; c++) {
        float a = c * 2.1f + 0.4f;
        Mtx m;
        mtx_trs(m, v3(sinf(a) * 0.2f, -0.24f, cosf(a) * 0.2f), 0, v3(0.15f, 0.17f, 0.15f));
        GXColor col = c == 1 ? rgb(118, 128, 62) : rgb(110, 86, 58);
        // a small solid ball on the opaque midrib texels
        for (int j = 0; j < 3; j++)
            for (int i = 0; i < 5; i++) {
                float t0 = PI_F * j / 3, t1 = PI_F * (j + 1) / 3, p0 = TAU_F * i / 5, p1 = TAU_F * (i + 1) / 5;
                V3 q[4] = {v3(sinf(t0) * sinf(p0), cosf(t0), sinf(t0) * cosf(p0)), v3(sinf(t1) * sinf(p0), cosf(t1), sinf(t1) * cosf(p0)),
                           v3(sinf(t1) * sinf(p1), cosf(t1), sinf(t1) * cosf(p1)), v3(sinf(t0) * sinf(p1), cosf(t0), sinf(t0) * cosf(p1))};
                u16 vi[4];
                for (int e = 0; e < 4; e++) vi[e] = mb_vert_uv(mtx_apply(m, q[e]), q[e], col, 0.5f, 0.3f);
                mb_quad(vi[0], vi[1], vi[2], vi[3]);
            }
    }
}

static void bush_geo(Mtx xf, int variant, u32 seed, bool lod) {
    static const GXColor G[4] = {{72, 118, 62, 255}, {90, 134, 70, 255}, {64, 108, 72, 255}, {104, 140, 74, 255}};
    int n = lod ? 2 : 2 + (variant == 1);
    for (int i = 0; i < n; i++) {
        u32 h = wt_hash(i, (int)seed + variant * 7);
        float a = TAU_F * i / n + h01(h) * 0.8f, d = i == 0 ? 0 : 0.36f + 0.12f * h01(h >> 8);
        float s = i == 0 ? 0.56f : 0.38f + 0.12f * h01(h >> 16);
        Mtx l, m;
        mtx_trs(l, v3(sinf(a) * d, s * 0.72f, cosf(a) * d), a, v3(s, s * 0.82f, s));
        mtx_mul(m, xf, l);
        if (lod) mb_sphere(m, 5, 3, G[(i + variant) & 3]);
        else mb_sphere(m, 6, 4, G[(i + variant) & 3]);
    }
    if (variant == 2 && !lod) {
        // flowering shrub: bougainvillea-like clusters on the crown
        for (int i = 0; i < 7; i++) {
            u32 h = wt_hash(i, (int)seed + 55);
            float a = TAU_F * i / 7 + h01(h), d = 0.25f + 0.25f * h01(h >> 4);
            Mtx l, m;
            mtx_trs(l, v3(sinf(a) * d, 0.62f + 0.25f * h01(h >> 8), cosf(a) * d), a, v3(0.17f, 0.12f, 0.17f));
            mtx_mul(m, xf, l);
            mb_sphere(m, 5, 3, (i % 3) ? rgb(204, 82, 130) : rgb(232, 120, 160));
        }
    }
}

// cheap flower for scatter: a stem blade and a five-point head
static void flower_small(V3 p, float s, GXColor petal, u32 h) {
    float a = TAU_F * h01(h), lean = 0.05f * s;
    V3 top = v3(p.x + sinf(a) * lean, p.y + 0.3f * s, p.z + cosf(a) * lean);
    V3 side = v3(cosf(a) * 0.015f * s, 0, -sinf(a) * 0.015f * s);
    GXColor g = rgb(92, 140, 70);
    wb_flat_tri(v3_sub(p, side), v3_add(p, side), top, g);
    u16 ctr = mb_vert(v3_add(top, v3(0, 0.01f, 0)), v3(0, 1, 0), rgb(236, 200, 90));
    u16 rim = mb_count();
    for (int i = 0; i <= 5; i++) {
        float b = a + TAU_F * i / 5;
        mb_vert(v3(top.x + sinf(b) * 0.075f * s, top.y - 0.012f, top.z + cosf(b) * 0.075f * s), v3(0, 1, 0), petal);
    }
    for (int i = 0; i < 5; i++) mb_tri(ctr, rim + i, rim + i + 1);
}

// ---------------------------------------------------------------- street furniture

static const GXColor IRON = {52, 58, 64, 255};

static bool s_emit_lod;

static void lamp_post(V3 base, float yaw) {
    if (s_emit_lod) {
        wb_pole(v3_add(base, v3(0, -0.2f, 0)), v3_add(base, v3(0, 2.54f, 0)), 0.08f, 0.05f, 4, IRON, IRON, false);
        wb_box(v3_add(base, v3(0, 2.54f, 0)), v3(0.27f, 0.05f, 0.27f), yaw, IRON);
        Mtx r;
        mtx_trs(r, v3_add(base, v3(0, 2.95f, 0)), yaw + PI_F * 0.25f, v3(0.27f, 0.22f, 0.27f));
        mb_cone(r, 4, true, IRON);
        return;
    }
    wb_pole(v3_add(base, v3(0, -0.2f, 0)), v3_add(base, v3(0, 0.34f, 0)), 0.15f, 0.11f, 8, IRON, IRON, true);
    wb_pole(v3_add(base, v3(0, 0.3f, 0)), v3_add(base, v3(0, 2.54f, 0)), 0.05f, 0.042f, 6, IRON, IRON, false);
    V3 hc = v3_add(base, v3(0, 2.76f, 0));
    wb_box(v3_add(hc, v3(0, -0.22f, 0)), v3(0.26f, 0.05f, 0.26f), yaw, IRON);
    for (int k = 0; k < 4; k++) {
        float a = yaw + PI_F * 0.25f + k * PI_F * 0.5f;
        wb_box(v3_add(hc, v3(sinf(a) * 0.15f, 0, cosf(a) * 0.15f)), v3(0.03f, 0.42f, 0.03f), a, IRON);
    }
    Mtx m;
    mtx_trs(m, v3_add(hc, v3(0, 0.2f, 0)), yaw + PI_F * 0.25f, v3(0.27f, 0.2f, 0.27f));
    mb_cone(m, 4, true, IRON);
    mtx_trs(m, v3_add(hc, v3(0, 0.43f, 0)), 0, v3(0.04f, 0.04f, 0.04f));
    mb_sphere(m, 5, 3, IRON);
    if (s_emit_lod) return;
    wp_add_core(hc, v3(0.21f, 0.41f, 0.21f), yaw);
    wp_add_lamp(hc);
}

static void bench_geo(V3 p, float yaw) {
    Mtx xf;
    mtx_trs(xf, p, yaw, v3(1, 1, 1));
    GXColor wood = rgb(170, 128, 90);
    for (int i = 0; i < 3; i++) wb_box_xf(xf, v3(0, 0.44f, -0.12f + i * 0.13f), v3(1.6f, 0.045f, 0.11f), 0, wb_vary(wood, i * 31, 0.05f));
    for (int i = 0; i < 2; i++) wb_box_xf(xf, v3(0, 0.66f + i * 0.15f, -0.26f), v3(1.6f, 0.1f, 0.04f), 0, wood);
    for (int s = -1; s <= 1; s += 2) {
        wb_box_xf(xf, v3(s * 0.66f, 0.2f, 0.17f), v3(0.05f, 0.44f, 0.05f), 0, IRON);
        wb_box_xf(xf, v3(s * 0.66f, 0.39f, -0.29f), v3(0.05f, 0.84f, 0.045f), 0, IRON);
        wb_box_xf(xf, v3(s * 0.66f, 0.4f, -0.05f), v3(0.05f, 0.04f, 0.5f), 0, IRON);
        wb_box_xf(xf, v3(s * 0.66f, 0.02f, -0.06f), v3(0.07f, 0.05f, 0.58f), 0, IRON);
        wb_box_xf(xf, v3(s * 0.7f, 0.64f, -0.05f), v3(0.055f, 0.035f, 0.5f), 0, IRON);
        wb_box_xf(xf, v3(s * 0.7f, 0.53f, 0.17f), v3(0.04f, 0.22f, 0.04f), 0, IRON);
    }
}

static void palapa(V3 p, float yaw) {
    GXColor wood = rgb(150, 116, 84), straw = rgb(196, 170, 120), straw2 = rgb(176, 150, 102);
    const float R = 1.75f, Y = 1.92f;
    // thatch, lining and fringe hang from the same points of the eave, so no light shows between them
    int n = s_emit_xfar ? 6 : s_emit_lod ? 8 : 12;
    wb_pole(v3_add(p, v3(0, -0.3f, 0)), v3_add(p, v3(0, 2.62f, 0)), 0.09f, 0.08f, n / 2, wood, wood, false);
    u16 v0 = mb_count();
    Mtx m;
    if (s_emit_xfar) {
        mtx_trs(m, v3_add(p, v3(0, Y, 0)), yaw, v3(R, 1.1f, R));
        mb_cone(m, n, false, straw);
    } else {
        mtx_trs(m, v3_add(p, v3(0, Y, 0)), yaw, v3(R, 0.28f, R));
        wb_frustum(m, 1.0f, 0.86f, n, straw2, straw, false);
        mtx_trs(m, v3_add(p, v3(0, Y + 0.279f, 0)), yaw, v3(R * 0.86f, 0.83f, R * 0.86f));
        mb_cone(m, n, false, straw);
    }
    for (int i = 0; i < n; i++) {
        float a0 = yaw + TAU_F * i / n, a1 = yaw + TAU_F * (i + 1) / n, am = (a0 + a1) * 0.5f, rm = R * 1.03f * cosf(PI_F / n);
        V3 d[3] = {v3(sinf(a0), 0, cosf(a0)), v3(sinf(am), 0, cosf(am)), v3(sinf(a1), 0, cosf(a1))};
        V3 t0 = v3_add(p, v3(d[0].x * R, Y, d[0].z * R)), t1 = v3_add(p, v3(d[2].x * R, Y, d[2].z * R));
        lining(v3_add(p, v3(0, 2.62f, 0)), t1, t0, straw2);
        if (s_emit_xfar) continue;
        // ragged fringe: neighbouring tufts share their corner, the straw between them hangs lower
        float l0 = 0.17f + 0.12f * h01(wt_hash(i, 515)), l1 = 0.17f + 0.12f * h01(wt_hash((i + 1) % n, 515)), lm = 0.3f + 0.14f * h01(wt_hash(i, 77));
        V3 b0 = v3_add(p, v3(d[0].x * R * 1.03f, Y - l0, d[0].z * R * 1.03f)), b1 = v3_add(p, v3(d[2].x * R * 1.03f, Y - l1, d[2].z * R * 1.03f));
        V3 q[5] = {t0, b0, v3_add(p, v3(d[1].x * rm, Y - lm, d[1].z * rm)), b1, t1};
        static const u8 AT[5] = {0, 0, 1, 2, 2};
        GXColor fc = wb_vary(straw2, wt_hash(i, 77), 0.07f);
        for (int in = 0; in < (s_emit_lod ? 1 : 2); in++) {
            u16 v = mb_count();
            for (int k = 0; k < 5; k++) mb_vert(q[k], in ? v3(0, 1, 0) : v3_norm(v3(d[AT[k]].x, 0.35f, d[AT[k]].z)), color_scale(fc, in ? 0.8f : 1));
            if (in) { mb_tri(v, v + 2, v + 1); mb_tri(v, v + 4, v + 2); mb_tri(v + 4, v + 3, v + 2); }
            else { mb_tri(v, v + 1, v + 2); mb_tri(v, v + 2, v + 4); mb_tri(v + 4, v + 2, v + 3); }
        }
    }
    open_air(v0);
}

static void lounger(V3 p, float yaw, GXColor cushion) {
    Mtx xf, l, m;
    mtx_trs(xf, p, yaw, v3(1, 1, 1));
    GXColor frame = rgb(236, 234, 228);
    // the back rises 40 degrees from a hinge at the head of the bed
    const float A = 0.7f, BL = 0.68f, HZ_ = -0.44f, cz = HZ_ - cosf(A) * BL * 0.5f, cy = sinf(A) * BL * 0.5f;
    mtx_trs_local(l, v3(0, 0.34f + cy, cz), v3(A, 0, 0), v3(0.56f, 0.07f, BL));
    mtx_mul(m, xf, l);
    mb_box(m, cushion);
    if (s_emit_lod) {
        wb_box_xf(xf, v3(0, 0.33f, 0.2f), v3(0.6f, 0.12f, 1.3f), 0, cushion);
        for (int e = -1; e <= 1; e += 2) wb_box_xf(xf, v3(0, 0.12f, 0.2f + e * 0.55f), v3(0.56f, 0.26f, 0.05f), 0, frame);
        return;
    }
    mtx_trs_local(l, v3(0, 0.285f + cy, cz + 0.02f), v3(A, 0, 0), v3(0.62f, 0.05f, BL + 0.02f));
    mtx_mul(m, xf, l);
    mb_box(m, frame);
    wb_box_xf(xf, v3(0, 0.28f, 0.2f), v3(0.62f, 0.06f, 1.3f), 0, frame);
    wb_box_xf(xf, v3(0, 0.345f, 0.2f), v3(0.56f, 0.07f, 1.26f), 0, cushion);
    for (int s = -1; s <= 1; s += 2) {
        for (int e = -1; e <= 1; e += 2) wb_box_xf(xf, v3(s * 0.26f, 0.12f, 0.2f + e * 0.55f), v3(0.05f, 0.28f, 0.05f), 0, frame);
        wb_beam(mtx_apply(xf, v3(s * 0.26f, 0.3f + cy, cz)), mtx_apply(xf, v3(s * 0.26f, -0.02f, cz - 0.04f)), 0.035f, 0.035f, frame);
    }
}

static void viewer_geo(V3 p, float yaw) {
    Mtx xf;
    mtx_trs(xf, p, yaw, v3(1, 1, 1));
    GXColor green = rgb(70, 112, 96);
    Mtx l, m;
    mtx_trs(l, v3(0, 0, 0), 0, v3(0.07f, 1.0f, 0.07f)); mtx_mul(m, xf, l);
    mb_cylinder(m, 6, false, IRON);
    wb_box_xf(xf, v3(0, 1.12f, 0), v3(0.34f, 0.3f, 0.4f), 0, green);
    for (int s = -1; s <= 1; s += 2) {
        mtx_trs_euler(l, v3(s * 0.09f, 1.18f, 0.18f), v3(PI_F * 0.5f, 0, 0), v3(0.07f, 0.16f, 0.07f)); mtx_mul(m, xf, l);
        mb_cylinder(m, 8, true, IRON);
    }
    wb_box_xf(xf, v3(0, 0.02f, 0), v3(0.4f, 0.06f, 0.4f), 0, IRON);
}

static void windsock_geo(V3 p) {
    wb_pole(p, v3_add(p, v3(0, 4.2f, 0)), 0.06f, 0.045f, 6, rgb(236, 234, 228), rgb(236, 234, 228), true);
    V3 a = v3_add(p, v3(0.05f, 4.0f, 0));
    for (int i = 0; i < 4; i++) {
        V3 b0 = v3_add(a, v3(i * 0.42f, -i * 0.12f, 0)), b1 = v3_add(a, v3((i + 1) * 0.42f, -(i + 1) * 0.12f, 0));
        float r0 = 0.24f - i * 0.035f, r1 = 0.24f - (i + 1) * 0.035f;
        GXColor c = (i & 1) ? rgb(240, 238, 232) : rgb(226, 112, 60);
        wb_pole(b0, b1, r0, r1, 8, c, c, false);
    }
}

static void fence_arc(V3 c, float r, float a0, float a1, float spacing) {
    GXColor post = rgb(150, 124, 98), rail = rgb(186, 160, 126);
    int n = (int)(fabsf(a1 - a0) * r / spacing) + 1;
    V3 prev = v3(0, 0, 0);
    for (int i = 0; i <= n; i++) {
        float a = lerpf(a0, a1, (float)i / n);
        V3 p = v3(c.x + sinf(a) * r, 0, c.z + cosf(a) * r);
        p.y = world_island_height(p.x, p.z);
        wb_box(v3_add(p, v3(0, 0.4f, 0)), v3(0.11f, 0.9f, 0.11f), a, post);
        if (i > 0) {
            wb_beam(v3_add(prev, v3(0, 0.74f, 0)), v3_add(p, v3(0, 0.74f, 0)), 0.06f, 0.09f, rail);
            wb_beam(v3_add(prev, v3(0, 0.42f, 0)), v3_add(p, v3(0, 0.42f, 0)), 0.06f, 0.09f, rail);
        }
        prev = p;
    }
}

// ---------------------------------------------------------------- standalone props

static Mesh *s_palm_trunk, *s_palm_crown[2], *s_palm_crown_far, *s_palm_crown_xfar, *s_bush[3], *s_flower_base, *s_flower_petals;
static Mesh* s_buoy;
static const float PALM_H = 6.2f, PALM_BEND = 0.12f;
static V3 s_palm_top;

static void flower_base_geo(Mtx xf) {
    Mtx l, m;
    mtx_trs(l, v3(0, 0, 0), 0, v3(0.02f, 0.36f, 0.02f)); mtx_mul(m, xf, l);
    mb_cylinder(m, 5, false, rgb(86, 136, 66));
    mtx_trs_euler(l, v3(0.06f, 0.12f, 0), v3(0, 0, -0.9f), v3(0.06f, 0.01f, 0.03f)); mtx_mul(m, xf, l);
    mb_sphere(m, 5, 3, rgb(96, 148, 72));
    mtx_trs(l, v3(0, 0.37f, 0), 0, v3(0.04f, 0.03f, 0.04f)); mtx_mul(m, xf, l);
    mb_sphere(m, 6, 4, rgb(236, 196, 80));
}

static void flower_petal_geo(Mtx xf) {
    for (int i = 0; i < 5; i++) {
        float a = TAU_F * i / 5;
        Mtx l, m;
        mtx_trs_euler(l, v3(sinf(a) * 0.065f, 0.36f, cosf(a) * 0.065f), v3(0.25f, a, 0), v3(0.05f, 0.014f, 0.065f));
        mtx_mul(m, xf, l);
        mb_sphere(m, 6, 3, WHITE);
    }
}

static void crate_geo(Mtx xf) {
    GXColor wood = rgb(184, 148, 104), dark = rgb(142, 110, 78);
    Mtx l, m;
    mtx_trs(l, v3(0, 0.4f, 0), 0, v3(1, 1, 1)); mtx_mul(m, xf, l);
    mb_rounded_box(m, v3(0.76f, 0.76f, 0.76f), 0.03f, 1, wood);
    for (int a = 0; a < 3; a++)
        for (int s = 0; s < 4; s++) {
            float u = (s & 1) ? 0.37f : -0.37f, v = (s & 2) ? 0.37f : -0.37f;
            V3 c = a == 0 ? v3(0, 0.4f + u, v) : a == 1 ? v3(u, 0.4f, v) : v3(u, 0.4f + v, 0);
            V3 sz = a == 0 ? v3(0.8f, 0.08f, 0.08f) : a == 1 ? v3(0.08f, 0.8f, 0.08f) : v3(0.08f, 0.08f, 0.8f);
            wb_box_xf(xf, c, sz, 0, dark);
        }
}

static void buoy_geo(Mtx xf) {
    GXColor red = rgb(206, 70, 58), white = rgb(240, 238, 232), dark = rgb(58, 62, 72);
    Mtx l, m;
    mtx_trs(l, v3(0, -0.25f, 0), 0, v3(0.55f, 0.5f, 0.55f)); mtx_mul(m, xf, l);
    mb_sphere(m, 12, 7, red);
    mtx_trs(l, v3(0, 0.1f, 0), 0, v3(0.47f, 0.16f, 0.47f)); mtx_mul(m, xf, l);
    mb_cylinder(m, 12, true, white);
    mtx_trs(l, v3(0, 0.26f, 0), 0, v3(0.34f, 0.5f, 0.34f)); mtx_mul(m, xf, l);
    wb_frustum(m, 1.0f, 0.5f, 10, red, red, true);
    mtx_trs(l, v3(0, 0.76f, 0), 0, v3(0.035f, 0.42f, 0.035f)); mtx_mul(m, xf, l);
    mb_cylinder(m, 6, false, dark);
    mtx_trs(l, v3(0, 1.22f, 0), 0, v3(0.1f, 0.1f, 0.1f)); mtx_mul(m, xf, l);
    mb_sphere(m, 8, 6, rgb(236, 206, 96));
}

static void build_standalone(void) {
    Mtx id;
    mtx_identity(id);
    mb_begin(0); s_palm_top = palm_trunk(id, PALM_H, PALM_BEND, false); s_palm_trunk = mb_end();
    for (int v = 0; v < 2; v++) { mb_begin(0); palm_crown(9 + v, 5, 1.0f, 11 + v * 7, true); s_palm_crown[v] = mb_end(); }
    mb_begin(0); palm_crown(6, 2, 1.0f, 11, false); s_palm_crown_far = mb_end();
    mb_begin(0); palm_crown(6, 1, 1.0f, 11, false); s_palm_crown_xfar = mb_end();
    for (int v = 0; v < 3; v++) { mb_begin(0); bush_geo(id, v, 3 + v, false); s_bush[v] = mb_end(); }
    mb_begin(0); flower_base_geo(id); s_flower_base = mb_end();
    mb_begin(0); flower_petal_geo(id); s_flower_petals = mb_end();
    mb_begin(0); buoy_geo(id); s_buoy = mb_end();
}

void world_draw_palm(Mtx xf, float sway) {
    gfx_draw_tex(s_palm_trunk, xf, &s_tex_bark, WHITE, true);
    Mtx l, m;
    mtx_trs_euler(l, s_palm_top, v3(sway, 0, sway * 0.6f - 0.06f), v3(1, 1, 1));
    mtx_mul(m, xf, l);
    gfx_cull(GX_CULL_NONE);
    gfx_alpha_cutout(true);
    gfx_draw_tex(s_palm_crown[0], m, &s_tex_frond, foliage_tint(-1), false);
    gfx_alpha_cutout(false);
    gfx_cull(GX_CULL_BACK);
}

void world_draw_bush(Mtx xf, int variant) { gfx_draw(s_bush[((variant % 3) + 3) % 3], xf, WHITE); }
void world_draw_flower(Mtx xf, GXColor petals) {
    gfx_draw(s_flower_base, xf, WHITE);
    gfx_draw(s_flower_petals, xf, petals);
}
void world_draw_buoy(Mtx xf, float bob) {
    Mtx l, m;
    mtx_trs_euler(l, v3(0, bob * 0.15f, 0), v3(bob * 0.08f, 0, bob * 0.05f), v3(1, 1, 1));
    mtx_mul(m, xf, l);
    gfx_draw(s_buoy, m, WHITE);
}

// ---------------------------------------------------------------- placement

#define REG 11
#define REG_SIZE (-2.0f * WT_X0 / REG)
typedef struct { Mesh* big; Mesh* far; Mesh* xfar; Mesh* small; Mesh* grass; Mesh* canopy; Mesh* rocks; Mesh* rocks_far; Mesh* trunks; Mesh* trees; Mesh* firs; Mesh* core[2]; WBox box, sbox, gbox; f32* cbase; float* cw; float* cph; u32 seen; } Region;
static Texture s_tex_grass_card;
static Region s_reg[REG * REG];

typedef enum { P_PALM, P_ROCK, P_BUSH, P_FLOWERS, P_TUFT, P_LAMP, P_BENCH, P_PALAPA, P_LOUNGER, P_CRATE, P_BARREL,
               P_VIEWER, P_WINDSOCK, P_STACK, P_FLAGPOLE, P_PINE, P_TREE, P_CAFE, P_UMBRELLA, P_TOWEL, P_LIFEGUARD,
               P_BED, P_BOLLARD } PropKind;
typedef struct { u8 kind, small; float x, y, z, yaw, s; u32 seed; float p0; u16 site; } Prop;
#define MAX_PROPS 1400
static Prop* s_props;
static int s_nprops, s_npalms, s_nveg, s_nrocks;
static Rng s_prng = {0x15ad};

static Mesh *s_town_far, *s_lighthouse_far, *s_pier_far, *s_hotel, *s_hotel_far, *s_court, *s_roads, *s_marina, *s_marina_far;
static Mesh *s_town, *s_lighthouse, *s_pier, *s_lh_lamp, *s_beam, *s_sailboat, *s_rowboat;
static Mesh *s_flag_mesh, *s_arch, *s_arch_far, *s_motorboat, *s_buoyline, *s_prints, *s_bridge;
#define MAX_BLD 12
static Mesh *s_bld[MAX_BLD], *s_bld_far[MAX_BLD], *s_bld_xfar[MAX_BLD], *s_bld_roof[MAX_BLD];
static Mesh* s_glass[MAX_BLD + 1];     // window panes of each building, the hotel's last
static int s_glass_end[MAX_BLD + 1];
static WBox s_bld_box[MAX_BLD];
static Mesh *s_hotel_xfar, *s_marina_xfar, *s_lighthouse_xfar, *s_pier_xfar, *s_bridge_far, *s_bridge_xfar;
#define XFAR 70.0f
static int s_nbld;
#define BLD_NEAR 24.0f
static u16 s_bld_site[MAX_BLD], s_hotel_site, s_lh_site, s_pier_site, s_marina_site, s_bridge_site;
static Texture s_tex_tiles;
static V3 s_lh_lamp_pos;

static void stand(Prop* p, float x, float z) {
    u8 k = p->kind;
    float s = p->s;
    p->x = x; p->z = z; p->y = world_island_height(x, z);
    static const float H[] = {[P_PALM] = 6.4f, [P_ROCK] = 1.0f, [P_BUSH] = 1.1f, [P_LAMP] = 3.0f, [P_BENCH] = 0.9f,
                              [P_PALAPA] = 3.0f, [P_LOUNGER] = 0.6f, [P_STACK] = 3.4f, [P_FLAGPOLE] = 6.0f, [P_PINE] = 4.8f,
                              [P_TREE] = 4.2f, [P_CAFE] = 2.3f, [P_UMBRELLA] = 2.4f, [P_LIFEGUARD] = 4.2f, [P_VIEWER] = 1.3f,
                              [P_WINDSOCK] = 3.0f};
    float h = (k < (int)ARRAY_LEN(H) && H[k] > 0 ? H[k] : 0.8f) * (k == P_PALM ? s * (0.85f + 0.4f * p->p0) : k == P_LAMP || k == P_LOUNGER ? 1 : s);
    p->site = (u16)wsm_site(x, z, p->y, h);
}

static void add_prop(PropKind k, float x, float z, float yaw, float s, u32 seed, float p0) {
    if (s_nprops >= MAX_PROPS) return;
    Prop* p = &s_props[s_nprops++];
    p->kind = k; p->yaw = yaw; p->s = s; p->seed = seed; p->p0 = p0;
    p->small = (k == P_FLOWERS || k == P_TUFT);
    stand(p, x, z);
    if (k == P_PALM) s_npalms++;
    if (k == P_BUSH) s_nveg++;
    if (k == P_ROCK) s_nrocks++;
}

// broadleaf: a tapered trunk with two limbs; its canopy is built separately as leaf cards
static void tree_trunk(V3 p, float yaw, float s, bool lod) {
    GXColor bark = rgb(104, 84, 64), bark2 = rgb(122, 100, 76);
    wb_pole(v3_add(p, v3(0, -0.2f, 0)), v3_add(p, v3(0.1f * s, 2.2f * s, 0)), 0.24f * s, 0.13f * s, lod ? s_emit_xfar ? 3 : 5 : 7, bark, bark2, false);
    if (lod) return;
    for (int b = 0; b < 2; b++) {
        float a = yaw + b * PI_F + 0.6f;
        wb_pole(v3_add(p, v3(0.05f * s, 1.7f * s, 0)), v3_add(p, v3(sinf(a) * 0.9f * s, 2.7f * s, cosf(a) * 0.9f * s)), 0.09f * s, 0.05f * s, 5, bark, bark2, false);
    }
}

// a canopy of crossed leaf cards gathered into clumps around a rounded crown
static void tree_canopy(V3 p, float yaw, float s, u32 seed, float* sway_w, float* sway_ph, int* nv) {
    GXColor g = wb_vary(rgb(84, 124, 58), seed, 0.12f);
    static const float CL[7][3] = {{0, 1.15f, 0}, {1.05f, 0.35f, 0.1f}, {-1.0f, 0.4f, -0.2f}, {0.2f, 0.4f, 1.05f},
                                   {-0.15f, 0.3f, -1.05f}, {0.6f, 0.85f, -0.6f}, {-0.55f, 0.8f, 0.55f}};
    V3 crown = v3_add(p, v3(0, 2.75f * s, 0));
    float ph = h01(seed) * TAU_F;
    for (int c = 0; c < 7; c++) {
        float cy = cosf(yaw), sy = sinf(yaw);
        V3 off = v3((CL[c][0] * cy + CL[c][2] * sy) * s, CL[c][1] * s, (-CL[c][0] * sy + CL[c][2] * cy) * s);
        V3 cc = v3_add(crown, off);
        V3 n = v3_norm(v3_add(off, v3(0, 0.4f * s, 0)));
        float sz = (c == 0 ? 1.15f : 0.95f) * s;
        // form that holds in shade too: a sunny top over a dark heart
        float up = saturate(CL[c][1] / 1.15f);
        GXColor col = color_lerp(color_scale(g, 0.74f), color_lerp(color_scale(g, 1.25f), rgb(168, 186, 92), 0.35f), up);
        for (int q = 0; q < 3; q++) {
            float a = yaw + c * 0.9f + q * PI_F / 3, tilt = (q == 2 ? 0.9f : 0.25f);
            V3 ax = v3(sinf(a) * sz, 0, cosf(a) * sz), ay = v3(-sinf(a) * sz * sinf(tilt) * 0.3f, sz * cosf(tilt * 0.6f), cosf(a) * sz * sinf(tilt) * 0.3f);
            if (q == 2) ay = v3(cosf(a) * sz, 0.25f * sz, -sinf(a) * sz);
            u16 v0 = mb_vert_uv(v3_sub(v3_sub(cc, ax), ay), n, col, 0.08f, 0.98f);
            u16 v1 = mb_vert_uv(v3_sub(v3_add(cc, ax), ay), n, col, 0.98f, 0.98f);
            u16 v2 = mb_vert_uv(v3_add(v3_add(cc, ax), ay), n, color_scale(col, 1.08f), 0.98f, 0.08f);
            u16 v3_ = mb_vert_uv(v3_add(v3_sub(cc, ax), ay), n, color_scale(col, 1.08f), 0.08f, 0.08f);
            mb_quad(v0, v1, v2, v3_);
            for (u16 v = v0; v <= v3_; v++) {
                if (*nv < 65535) { sway_w[v] = saturate((CL[c][1] + 0.4f) / 1.6f) * 0.16f * s; sway_ph[v] = ph; }
            }
        }
    }
    *nv = mb_count();
}

// a shrub: three clumps of the same leaves, every third one in flower
static void bush_canopy(V3 p, float yaw, float s, u32 seed, float* sway_w, float* sway_ph, int* nv) {
    static const float CL[3][4] = {{0, 0.38f, 0, 0.66f}, {0.4f, 0.26f, 0.12f, 0.46f}, {-0.3f, 0.24f, 0.32f, 0.42f}};
    GXColor g = wb_vary(rgb(98, 140, 66), seed, 0.16f);
    float ph = h01(seed) * TAU_F, cy = cosf(yaw), sy = sinf(yaw);
    for (int c = 0; c < 3; c++) {
        V3 cc = v3_add(p, v3((CL[c][0] * cy + CL[c][2] * sy) * s, CL[c][1] * s, (-CL[c][0] * sy + CL[c][2] * cy) * s));
        float sz = CL[c][3] * s;
        GXColor col = color_scale(g, c ? 0.86f : 1.0f);
        for (int q = 0; q < 3; q++) {
            float a = yaw + c * 1.1f + q * PI_F / 3;
            V3 ax = v3(sinf(a) * sz, 0, cosf(a) * sz), ay = q == 2 ? v3(cosf(a) * sz, 0.35f * sz, -sinf(a) * sz) : v3(0, sz * 0.8f, 0);
            V3 n = v3_norm(v3(cosf(a) * 0.3f, 1, -sinf(a) * 0.3f));
            u16 b = mb_vert_uv(v3_sub(v3_sub(cc, ax), ay), n, color_scale(col, 0.8f), 0.08f, 0.98f);
            mb_vert_uv(v3_sub(v3_add(cc, ax), ay), n, color_scale(col, 0.8f), 0.98f, 0.98f);
            mb_vert_uv(v3_add(v3_add(cc, ax), ay), n, col, 0.98f, 0.08f);
            mb_vert_uv(v3_add(v3_sub(cc, ax), ay), n, col, 0.08f, 0.08f);
            mb_quad(b, b + 1, b + 2, b + 3);
        }
    }
    if (seed % 3 == 2)
        for (int i = 0; i < 9; i++) {
            u32 h = wt_hash(i, (int)seed + 55);
            float a = TAU_F * (i + 0.6f * h01(h)) / 9, e = 0.35f + 0.9f * h01(h >> 4), r = (0.06f + 0.03f * h01(h >> 9)) * s;
            V3 n = v3(sinf(a) * cosf(e), sinf(e), cosf(a) * cosf(e)), x = v3(cosf(a) * r, 0, -sinf(a) * r), y = v3_scale(v3_cross(n, v3_norm(x)), r);
            V3 c = v3_add(p, v3(n.x * 0.6f * s, (0.3f + n.y * 0.55f) * s, n.z * 0.6f * s));
            GXColor pk = i % 3 ? rgb(214, 92, 138) : rgb(238, 134, 168);
            // the sheet's solid corner
            u16 b = mb_vert_uv(v3_sub(c, x), n, pk, 0.02f, 0.02f);
            mb_vert_uv(v3_sub(c, y), n, pk, 0.02f, 0.02f);
            mb_vert_uv(v3_add(c, x), n, pk, 0.02f, 0.02f);
            mb_vert_uv(v3_add(c, y), n, pk, 0.02f, 0.02f);
            mb_quad(b, b + 1, b + 2, b + 3);
        }
    for (int v = *nv; v < mb_count(); v++) { sway_w[v] = 0.03f * s; sway_ph[v] = ph; }
    *nv = mb_count();
}

static void cafe_table(V3 p, float yaw, u32 seed) {
    GXColor metal = rgb(70, 74, 80), top = rgb(232, 230, 224), canvas = (seed & 1) ? rgb(58, 96, 140) : rgb(236, 232, 222);
    wb_pole(p, v3_add(p, v3(0, 0.72f, 0)), 0.04f, 0.04f, 5, metal, metal, false);
    Mtx m;
    mtx_trs(m, v3_add(p, v3(0, 0.72f, 0)), 0, v3(0.45f, 0.04f, 0.45f));
    mb_cylinder(m, 10, true, top);
    wb_pole(v3_add(p, v3(0, 0.72f, 0)), v3_add(p, v3(0, 2.44f, 0)), 0.035f, 0.03f, 5, metal, metal, false);
    u16 v0 = mb_count();
    for (int i = 0; i < 8; i++) {
        float a0 = yaw + TAU_F * i / 8, a1 = yaw + TAU_F * (i + 1) / 8;
        V3 apex = v3_add(p, v3(0, 2.45f, 0));
        V3 r0 = v3_add(p, v3(sinf(a0) * 1.15f, 1.98f, cosf(a0) * 1.15f)), r1 = v3_add(p, v3(sinf(a1) * 1.15f, 1.98f, cosf(a1) * 1.15f));
        GXColor c = (i & 1) ? canvas : rgb(240, 238, 232);
        wb_flat_tri(apex, r0, r1, c);
        lining(apex, r1, r0, c);
    }
    open_air(v0);
    for (int k = 0; k < 2; k++) {
        float a = yaw + k * PI_F + 0.5f;
        V3 cp = v3_add(p, v3(sinf(a) * 0.75f, 0, cosf(a) * 0.75f));
        wb_box(v3_add(cp, v3(0, 0.42f, 0)), v3(0.4f, 0.05f, 0.4f), a, metal);
        wb_box(v3_add(cp, v3(sinf(a) * 0.18f, 0.66f, cosf(a) * 0.18f)), v3(0.4f, 0.45f, 0.04f), a, metal);
        wb_box(v3_add(cp, v3(0, 0.21f, 0)), v3(0.05f, 0.42f, 0.05f), a, metal);
    }
}

static void umbrella_geo(V3 p, float yaw, u32 seed) {
    static const GXColor UC[4] = {{58, 96, 140, 255}, {196, 86, 70, 255}, {236, 186, 70, 255}, {64, 140, 120, 255}};
    GXColor c = UC[seed & 3], w = rgb(244, 242, 236);
    V3 top = v3_add(p, v3(0.15f, 2.3f, 0.1f));
    if (s_emit_lod) {
        // distant canopy: four coloured panels over a thin pole
        wb_pole(v3_add(p, v3(0, -0.3f, 0)), top, 0.05f, 0.045f, 3, w, w, false);
        for (int i = 0; i < 4; i++) {
            float a0 = yaw + TAU_F * i / 4, a1 = yaw + TAU_F * (i + 1) / 4;
            V3 r0 = v3_add(top, v3(sinf(a0) * 1.25f, -0.5f, cosf(a0) * 1.25f)), r1 = v3_add(top, v3(sinf(a1) * 1.25f, -0.5f, cosf(a1) * 1.25f));
            wb_flat_tri(v3_add(top, v3(0, 0.06f, 0)), r0, r1, (i & 1) ? w : c);
        }
        return;
    }
    wb_pole(v3_add(p, v3(0, -0.3f, 0)), v3_add(top, v3(0, 0.07f, 0)), 0.04f, 0.035f, 5, w, w, false);
    // eight panels, each a shallow curve: crown, shoulder, then a rim that dips between the ribs
    const int N = 8;
    u16 v0 = mb_count();
    for (int i = 0; i < N; i++) {
        float a0 = yaw + TAU_F * i / N, a1 = yaw + TAU_F * (i + 1) / N, am = (a0 + a1) * 0.5f;
        GXColor col = (i & 1) ? w : c;
        V3 apex = v3_add(top, v3(0, 0.08f, 0));
        V3 s0 = v3_add(top, v3(sinf(a0) * 0.7f, -0.12f, cosf(a0) * 0.7f)), s1 = v3_add(top, v3(sinf(a1) * 0.7f, -0.12f, cosf(a1) * 0.7f));
        V3 r0 = v3_add(top, v3(sinf(a0) * 1.3f, -0.5f, cosf(a0) * 1.3f)), r1 = v3_add(top, v3(sinf(a1) * 1.3f, -0.5f, cosf(a1) * 1.3f));
        V3 rm = v3_add(top, v3(sinf(am) * 1.2f, -0.42f, cosf(am) * 1.2f)), sm = v3_add(top, v3(sinf(am) * 0.66f, -0.1f, cosf(am) * 0.66f));
        V3 n0 = v3_norm(v3(sinf(am) * 0.35f, 1, cosf(am) * 0.35f)), n1 = v3_norm(v3(sinf(am) * 0.7f, 1, cosf(am) * 0.7f));
        u16 q = mb_vert(apex, v3(0, 1, 0), col);
        u16 a_ = mb_vert(s0, n0, col), b_ = mb_vert(sm, n0, col), c_ = mb_vert(s1, n0, col);
        u16 d_ = mb_vert(r0, n1, color_scale(col, 0.95f)), e_ = mb_vert(rm, n1, color_scale(col, 0.95f)), f_ = mb_vert(r1, n1, color_scale(col, 0.95f));
        mb_tri(q, a_, b_); mb_tri(q, b_, c_);
        mb_tri(a_, d_, e_); mb_tri(a_, e_, b_); mb_tri(b_, e_, f_); mb_tri(b_, f_, c_);
        lining(apex, rm, r0, col);
        lining(apex, r1, rm, col);
    }
    open_air(v0);
}

static void towel_geo(V3 p, float yaw, u32 seed) {
    static const GXColor TC[4] = {{214, 92, 80, 255}, {76, 130, 186, 255}, {232, 190, 84, 255}, {84, 160, 136, 255}};
    for (int i = 0; i < 5; i++) {
        float o = (i - 2) * 0.32f;
        wb_box(v3_add(p, v3(sinf(yaw) * o, 0.02f, cosf(yaw) * o)), v3(0.85f, 0.03f, 0.32f), yaw + PI_F * 0.5f, (i & 1) ? rgb(244, 242, 236) : TC[seed & 3]);
    }
}

// a white lifeguard chair on stilts with a striped sunshade, looking out over the water
static void lifeguard_geo(V3 p, float yaw) {
    Mtx xf;
    mtx_trs(xf, p, yaw, v3(1, 1, 1));
    GXColor wood = rgb(240, 238, 232), red = rgb(206, 72, 60);
    if (s_emit_lod) {
        wb_box_xf(xf, v3(0, 1.0f, 0), v3(1.2f, 2.3f, 1.2f), 0, color_scale(wood, 0.9f));
        wb_box_xf(xf, v3(0, 2.6f, 0), v3(1.4f, 0.8f, 1.4f), 0, wood);
        V3 top = mtx_apply(xf, v3(0, 4.1f, -0.1f));
        Mtx m;
        mtx_trs(m, v3_sub(top, v3(0, 0.45f, 0)), yaw, v3(1.2f, 0.5f, 1.2f));
        mb_cone(m, 6, false, red);
        return;
    }
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sz = -1; sz <= 1; sz += 2) {
            V3 a = mtx_apply(xf, v3(sx * 0.75f, -0.3f, sz * 0.75f)), b = mtx_apply(xf, v3(sx * 0.5f, 2.2f, sz * 0.5f));
            wb_beam(a, b, 0.12f, 0.12f, wood);
        }
    wb_box_xf(xf, v3(0, 2.25f, 0), v3(1.4f, 0.12f, 1.4f), 0, wood);
    wb_box_xf(xf, v3(0, 2.75f, -0.55f), v3(1.3f, 0.9f, 0.1f), 0, wood);
    for (int s = -1; s <= 1; s += 2) wb_box_xf(xf, v3(s * 0.65f, 2.6f, 0), v3(0.08f, 0.6f, 1.3f), 0, wood);
    // ladder
    for (int k = 0; k < 6; k++) wb_box_xf(xf, v3(0, 0.3f + k * 0.36f, 1.05f + k * 0.06f), v3(0.7f, 0.06f, 0.1f), 0, wood);
    for (int s = -1; s <= 1; s += 2) wb_beam(mtx_apply(xf, v3(s * 0.35f, -0.2f, 1.1f)), mtx_apply(xf, v3(s * 0.35f, 2.25f, 0.7f)), 0.07f, 0.07f, wood);
    // sunshade
    V3 top = mtx_apply(xf, v3(0, 4.1f, -0.1f));
    wb_pole(mtx_apply(xf, v3(0, 2.3f, -0.5f)), v3_add(top, v3(0, 0.03f, 0)), 0.04f, 0.04f, 5, wood, wood, false);
    u16 v0 = mb_count();
    for (int i = 0; i < 8; i++) {
        float a0 = TAU_F * i / 8, a1 = TAU_F * (i + 1) / 8;
        V3 r0 = v3_add(top, v3(sinf(a0) * 1.2f, -0.45f, cosf(a0) * 1.2f)), r1 = v3_add(top, v3(sinf(a1) * 1.2f, -0.45f, cosf(a1) * 1.2f));
        GXColor col = (i & 1) ? wood : red;
        wb_flat_tri(v3_add(top, v3(0, 0.05f, 0)), r0, r1, col);
        lining(v3_add(top, v3(0, 0.05f, 0)), r1, r0, col);
    }
    open_air(v0);
    // red rescue float hanging on the side
    Mtx m;
    mtx_trs_euler(m, mtx_apply(xf, v3(0.72f, 1.6f, 0.2f)), v3(0, yaw, PI_F * 0.5f), v3(0.6f, 0.6f, 0.6f));
    mb_torus(m, 0.34f, 0.08f, 12, 5, red);
}

// raised stone bed packed with flowers
static void flower_bed(V3 p, float yaw, u32 seed) {
    Mtx xf;
    mtx_trs(xf, p, yaw, v3(1, 1, 1));
    GXColor stone = rgb(196, 188, 174);
    wb_box_xf(xf, v3(0, 0.18f, 0.75f), v3(2.6f, 0.36f, 0.14f), 0, stone);
    wb_box_xf(xf, v3(0, 0.18f, -0.75f), v3(2.6f, 0.36f, 0.14f), 0, stone);
    wb_box_xf(xf, v3(1.23f, 0.18f, 0), v3(0.14f, 0.36f, 1.4f), 0, stone);
    wb_box_xf(xf, v3(-1.23f, 0.18f, 0), v3(0.14f, 0.36f, 1.4f), 0, stone);
    wb_box_xf(xf, v3(0, 0.26f, 0), v3(2.35f, 0.1f, 1.38f), 0, rgb(96, 76, 58));
    static const GXColor PET[5] = {{220, 70, 96, 255}, {244, 240, 230, 255}, {240, 196, 70, 255}, {160, 110, 210, 255}, {236, 130, 80, 255}};
    for (int i = 0; i < 18; i++) {
        u32 h = wt_hash(i, (int)seed);
        V3 q = mtx_apply(xf, v3((h01(h) - 0.5f) * 2.1f, 0.3f, (h01(h >> 8) - 0.5f) * 1.2f));
        flower_small(q, 0.9f + 0.4f * h01(h >> 4), PET[(i + seed) % 5], h);
    }
    for (int i = 0; i < 4; i++) {
        Mtx l, m;
        mtx_trs(l, v3(-0.9f + i * 0.6f, 0.45f, 0), 0, v3(0.26f, 0.2f, 0.26f));
        mtx_mul(m, xf, l);
        mb_sphere(m, 5, 3, rgb(72, 120, 62));
    }
}

static void bollard_geo(V3 p) {
    wb_pole(v3_add(p, v3(0, -0.2f, 0)), v3_add(p, v3(0, 0.75f, 0)), 0.09f, 0.08f, 6, IRON, IRON, false);
    Mtx m;
    mtx_trs(m, v3_add(p, v3(0, 0.75f, 0)), 0, v3(0.13f, 0.08f, 0.13f));
    mb_cylinder(m, 6, true, IRON);
    if (s_emit_lod) return;
    wp_add_core(v3_add(p, v3(0, 0.68f, 0)), v3(0.13f, 0.12f, 0.13f), 0);
    wp_add_lamp_small(v3_add(p, v3(0, 0.7f, 0)));
}

static void barrel_geo(V3 p, float yaw) {
    Mtx xf, l, m;
    mtx_trs(xf, p, yaw, v3(0.36f, 0.86f, 0.36f));
    wb_frustum(xf, 0.9f, 1.0f, 10, rgb(150, 112, 80), rgb(164, 124, 88), false);
    mtx_trs(l, v3(0, 0.5f, 0), 0, v3(1, 0.5f, 1)); mtx_mul(m, xf, l);
    wb_frustum(m, 1.0f, 0.9f, 10, rgb(164, 124, 88), rgb(150, 112, 80), true);
    for (int k = 0; k < 2; k++) {
        mtx_trs(l, v3(0, 0.2f + k * 0.55f, 0), 0, v3(1.02f, 0.06f, 1.02f)); mtx_mul(m, xf, l);
        mb_cylinder(m, 10, false, rgb(78, 80, 88));
    }
}

static void emit_prop(const Prop* p, bool lod) {
    Mtx xf;
    V3 pos = v3(p->x, p->y, p->z);
    s_emit_lod = lod;
    if (lod && p->kind != P_PALM && p->kind != P_ROCK && p->kind != P_STACK && p->kind != P_PALAPA &&
        p->kind != P_TREE && p->kind != P_UMBRELLA && p->kind != P_LOUNGER && p->kind != P_LIFEGUARD &&
        p->kind != P_LAMP && p->kind != P_FLAGPOLE) return;
    switch (p->kind) {
        case P_PALM: {
            mtx_trs(xf, v3_add(pos, v3(0, -0.2f, 0)), p->yaw, v3(p->s, p->s, p->s));
            V3 top = palm_trunk(xf, 5.2f + 2.4f * p->p0, 0.08f + 0.14f * h01(p->seed), lod);
            if (!lod) add_crown(top, p->yaw + p->p0 * 5, p->s, p->seed & 1, p->p0 * 9, p->x, p->z);
            break;
        }
        case P_ROCK: case P_STACK: {
            s_rock_lod = lod;
            static const GXColor RC[4] = {{176, 168, 158, 255}, {164, 158, 150, 255}, {182, 170, 152, 255}, {158, 156, 154, 255}};
            bool stack = p->kind == P_STACK;
            float squash = stack ? 2.3f : 0.95f + 0.3f * h01(p->seed >> 9);
            rock_cluster(pos, p->yaw, p->s, 1 + 0.35f * p->p0, squash, p->seed, RC[p->seed & 3], stack);
            s_rock_lod = false;
            break;
        }
        case P_BUSH: case P_PINE: break;   // leaf cards, in meshes of their own
        case P_FLOWERS: {
            static const GXColor PET[5] = {{236, 118, 136, 255}, {246, 244, 236, 255}, {240, 196, 80, 255}, {170, 128, 214, 255}, {236, 144, 96, 255}};
            for (int i = 0; i < 6; i++) {
                u32 h = wt_hash(i, (int)p->seed);
                float a = TAU_F * h01(h), d = 0.15f + 0.8f * h01(h >> 7);
                float x = p->x + sinf(a) * d, z = p->z + cosf(a) * d;
                flower_small(v3(x, world_island_height(x, z) - 0.02f, z), 0.9f + 0.4f * h01(h >> 3), PET[(p->seed + (i & 1)) % 5], h);
            }
            break;
        }
        case P_TUFT: break;            // a keep-out for the clutter's own grass
        case P_LAMP: lamp_post(pos, p->yaw); break;
        case P_BENCH: bench_geo(pos, p->yaw); break;
        case P_PALAPA: palapa(pos, p->yaw); break;
        case P_LOUNGER: {
            static const GXColor CU[3] = {{96, 150, 172, 255}, {236, 232, 220, 255}, {214, 150, 116, 255}};
            lounger(pos, p->yaw, CU[p->seed % 3]);
            break;
        }
        case P_CRATE:
            mtx_trs(xf, pos, p->yaw, v3(p->s, p->s, p->s));
            crate_geo(xf);
            break;
        case P_BARREL: barrel_geo(pos, p->yaw); break;
        case P_VIEWER: viewer_geo(pos, p->yaw); break;
        case P_WINDSOCK: windsock_geo(pos); break;
        case P_TREE: tree_trunk(pos, p->yaw, p->s, lod); break;
        case P_CAFE: cafe_table(pos, p->yaw, p->seed); break;
        case P_UMBRELLA: umbrella_geo(pos, p->yaw, p->seed); break;
        case P_TOWEL: towel_geo(pos, p->yaw, p->seed); break;
        case P_LIFEGUARD: lifeguard_geo(pos, p->yaw); break;
        case P_BED: flower_bed(pos, p->yaw, p->seed); break;
        case P_BOLLARD: bollard_geo(pos); break;

        case P_FLAGPOLE: {
            GXColor w = rgb(236, 234, 228);
            wb_pole(v3_add(pos, v3(0, -0.2f, 0)), v3_add(pos, v3(0, p->p0 + 0.2f, 0)), 0.07f, 0.05f, 6, w, w, true);
            Mtx m;
            mtx_trs(m, v3_add(pos, v3(0, p->p0 + 0.25f, 0)), 0, v3(0.08f, 0.08f, 0.08f));
            mb_sphere(m, 6, 4, rgb(214, 186, 96));
            wb_pole(v3_add(pos, v3(0, -0.1f, 0)), v3_add(pos, v3(0, 0.25f, 0)), 0.22f, 0.18f, 8, rgb(176, 168, 156), rgb(176, 168, 156), true);
            break;
        }
    }
}

static bool ok_ground(float x, float z, float hmin, float hmax, float slope_max, float clear) {
    if (wt_in_clearing(x, z, clear)) return false;
    float h = world_island_height(x, z);
    if (h < hmin || h > hmax) return false;
    float e = 0.8f;
    float dx = wt_height(x + e, z) - wt_height(x - e, z), dz = wt_height(x, z + e) - wt_height(x, z - e);
    return sqrtf(dx * dx + dz * dz) / (2 * e) <= slope_max;
}

static const V3 ROWBOAT = {-1.5f, 0, 8.8f};

// keeps scatter off the buildings around the plaza and the lighthouse footing
static bool off_buildings(float x, float z) {
    if (v3_dist_xz(v3(x, 0, z), ROWBOAT) < 2.6f) return false;
    float hr = v3_dist_xz(v3(x, 0, z), g_spot[SPOT_PLAZA]);
    if (hr > 15.5f && hr < 25.0f) return false;
    if (v3_dist_xz(v3(x, 0, z), g_spot[SPOT_HILLTOP]) < 8.9f) return false;
    if (v3_dist_xz(v3(x, 0, z), v3(-62, 0, 8)) < 10.5f || v3_dist_xz(v3(x, 0, z), v3(-46, 0, 30)) < 9.5f) return false;
    if (v3_dist_xz(v3(x, 0, z), v3(-28, 0, 40)) < 12.0f) return false;
    if (v3_dist_xz(v3(x, 0, z), v3(-16, 0, 22)) < 4.0f || v3_dist_xz(v3(x, 0, z), v3(-17.5f, 0, 34)) < 4.5f) return false;
    if (v3_dist_xz(v3(x, 0, z), v3(-38 + sinf(3.2f) * 21.6f, 0, 6 + cosf(3.2f) * 21.6f)) < 4.5f) return false;
    return v3_dist_xz(v3(x, 0, z), g_spot[SPOT_LIGHTHOUSE]) > 9.5f;
}

static bool spaced(float x, float z, float d, u32 kind_mask) {
    for (int i = 0; i < s_nprops; i++) {
        if (!((1u << s_props[i].kind) & kind_mask)) continue;
        float dx = s_props[i].x - x, dz = s_props[i].z - z;
        if (dx * dx + dz * dz < d * d) return false;
    }
    return true;
}

static float bridge_dist(float x, float z) {
    static V3 e[2];
    static int known;
    float rise;
    if (!known) known = wb_bridge_span(&e[0], &e[1], &rise) ? 1 : 2;
    return known == 1 ? minf(v3_dist_xz(v3(x, 0, z), e[0]), v3_dist_xz(v3(x, 0, z), e[1])) : 1e9f;
}

// clear of every boulder by r beyond its own width
static bool off_rocks(float x, float z, float r) {
    for (int i = 0; i < s_nprops; i++) {
        const Prop* p = &s_props[i];
        if (p->kind != P_ROCK) continue;
        float dx = p->x - x, dz = p->z - z, d = p->s * 1.25f + r;
        if (dx * dx + dz * dz < d * d) return false;
    }
    return true;
}

static void place_landmark_props(void) {
    V3 c = g_spot[SPOT_PLAZA];
    // plaza: lamp posts at each path gate, benches facing in, flags by the beach gate
    static const float GATES[] = {0.22f, 1.21f, -2.66f};
    for (int i = 0; i < 3; i++)
        for (int s = -1; s <= 1; s += 2) {
            float a = GATES[i] + s * 0.17f;
            add_prop(P_LAMP, c.x + sinf(a) * 16.0f, c.z + cosf(a) * 16.0f, a, 1, i, 0);
        }
    static const float BENCH_A[] = {-0.1f, -1.12f, -1.75f, 1.62f, 2.25f, 2.87f};
    for (int i = 0; i < ARRAY_LEN(BENCH_A); i++) {
        float a = BENCH_A[i];
        add_prop(P_BENCH, c.x + sinf(a) * 16.1f, c.z + cosf(a) * 16.1f, a + PI_F, 1, i, 0);
    }
    for (int i = 0; i < 3; i++) {
        float a = 3.0f + i * 0.1f;
        float x = c.x + sinf(a) * 17.2f, z = c.z + cosf(a) * 17.2f, y = world_island_height(x, z);
        add_prop(P_FLAGPOLE, x, z, 0, 1, 0, 5.4f);
        add_flag(v3(x + 0.07f, y + 5.4f, z), 0, 1.5f, 0.95f, i == 0 ? rgb(58, 96, 140) : i == 1 ? rgb(238, 236, 230) : rgb(196, 86, 70));
    }
    // cafe tables under parasols in front of the cafe
    for (int i = 0; i < 3; i++) {
        float a = 1.79f + i * 0.14f;
        add_prop(P_CAFE, c.x + sinf(a) * 16.8f, c.z + cosf(a) * 16.8f, a, 1, i, 0);
    }
    // flower beds on the plaza rim
    static const float BEDS[] = {-0.5f, -1.33f, -2.45f};
    for (int i = 0; i < 3; i++) add_prop(P_BED, c.x + sinf(BEDS[i]) * 17.4f, c.z + cosf(BEDS[i]) * 17.4f, BEDS[i] + PI_F * 0.5f, 1, i * 7 + 1, 0);
    // bollard lamps along the trails, alternating sides
    {
        static const float TR[][2] = {{4, 11}, {5, 3}, {9.5f, -10}, {16, -20}, {28, -29}, {40, -35}, {14, 31}, {26, 35.5f}, {40, 38.5f},
                                      {-45, -7.5f}, {-49, -15}};
        for (int i = 0; i < ARRAY_LEN(TR); i++) {
            float x = TR[i][0] + ((i & 1) ? 1.9f : -1.9f), z = TR[i][1] + ((i & 1) ? 0.8f : -0.8f);
            if (world_island_height(x, z) < 0.6f || wt_in_clearing(x, z, 0) || wt_road_dist(x, z) < 2.4f) continue;
            add_prop(P_BOLLARD, x, z, 0, 1, i, 0);
        }
    }
    // hilltop lookout: lamps, bench and viewer facing the west cliffs, fence on the edge, windsock
    V3 h = g_spot[SPOT_HILLTOP];
    for (int i = 0; i < 3; i++) {
        float a = 0.5f + i * 2.0f;
        add_prop(P_LAMP, h.x + sinf(a) * 7.3f, h.z + cosf(a) * 7.3f, a, 1, i, 0);
    }
    add_prop(P_BENCH, h.x - 6.2f, h.z + 2.0f, -PI_F * 0.5f, 1, 0, 0);
    add_prop(P_VIEWER, h.x - 7.4f, h.z - 2.0f, -PI_F * 0.5f, 1, 0, 0);
    add_prop(P_WINDSOCK, h.x + 3.0f, h.z - 7.6f, 0, 1, 0, 0);
    // lighthouse terrace gate
    V3 l = g_spot[SPOT_LIGHTHOUSE];
    for (int s = -1; s <= 1; s += 2) {
        float a = -1.25f + s * 0.22f, r = LH_TERRACE_R + 0.25f;
        add_prop(P_LAMP, l.x + sinf(a) * r, l.z + cosf(a) * r, a, 1, 0, 0);
    }
    add_prop(P_BENCH, l.x + sinf(0.7f) * 7.8f, l.z + cosf(0.7f) * 7.8f, 0.7f, 1, 0, 0);
    // pier: lamps on the deck corners, crates and a barrel in the margins, lamps at the steps
    V3 e = g_spot[SPOT_PIER_END];
    for (int k = 0; k < 4; k++) {
        float sx = (k & 1) ? 1 : -1, sz = (k & 2) ? 1 : -1;
        // the credits look at the first one: in its corner, the rail's post would hide right behind it
        add_prop(P_LAMP, e.x + sx * 6.45f, e.z + (k ? sz * 5.45f : -4.0f), sx > 0 ? PI_F * 0.5f : -PI_F * 0.5f, 1, k, 0);
    }
    add_prop(P_CRATE, e.x + 6.3f, e.z - 3.5f, 0.2f, 0.8f, 0, 0);
    add_prop(P_CRATE, e.x + 6.35f, e.z - 2.7f, -0.1f, 0.62f, 0, 0);
    add_prop(P_BARREL, e.x - 6.3f, e.z + 3.6f, 0, 1, 0, 0);
    add_prop(P_LAMP, g_pier_start.x + 0.6f, g_pier_start.z - PIER_W * 0.5f - 0.5f, 0, 1, 0, 0);
    add_prop(P_LAMP, g_pier_start.x + 0.6f, g_pier_start.z + PIER_W * 0.5f + 0.5f, 0, 1, 0, 0);
    add_prop(P_FLAGPOLE, e.x + 6.45f, e.z, 0, 1, 0, 5.2f);
    add_flag(v3(e.x + 6.52f, PIER_Y + 5.2f, e.z), 0, 1.3f, 0.85f, rgb(58, 96, 140));
    // beach: a lifeguard chair, striped umbrellas with towels, palapas with loungers
    add_prop(P_LIFEGUARD, -9.0f, 33.5f, PI_F * 0.35f, 1, 0, 0);
    {
        V3 bb = g_spot[SPOT_BEACH];
        int nu = 0;
        for (int i = 0; i < 300 && nu < 5; i++) {
            float a = rng_range(&s_prng, -PI_F, PI_F), d = rng_range(&s_prng, 13.6f, 16.5f);
            float x = bb.x + sinf(a) * d, z = bb.z + cosf(a) * d, hh = world_island_height(x, z);
            if (hh < 0.45f || hh > 1.3f || wt_in_clearing(x, z, 1.2f) || !spaced(x, z, 3.5f, (1u << P_UMBRELLA) | (1u << P_PALAPA) | (1u << P_LIFEGUARD))) continue;
            add_prop(P_UMBRELLA, x, z, rng_range(&s_prng, 0, TAU_F), 1, nu, 0);
            add_prop(P_TOWEL, x + 0.9f, z + 0.5f, rng_range(&s_prng, -0.4f, 0.4f), 1, nu + 1, 0);
            nu++;
        }
    }
    // beach: palapas with loungers along the sand around the clearing
    V3 b = g_spot[SPOT_BEACH];
    int placed = 0;
    for (int i = 0; i < 400 && placed < 6; i++) {
        float a = rng_range(&s_prng, -PI_F, PI_F), d = rng_range(&s_prng, 14.5f, 19.0f);
        float x = b.x + sinf(a) * d, z = b.z + cosf(a) * d;
        float hh = world_island_height(x, z);
        if (hh < 0.45f || hh > 1.4f || wt_in_clearing(x, z, 2.5f) || !spaced(x, z, 5.0f, 1u << P_PALAPA)) continue;
        float face = PI_F * 0.5f + rng_range(&s_prng, -0.3f, 0.3f);
        add_prop(P_PALAPA, x, z, face, 1, placed, 0);
        add_prop(P_LOUNGER, x + 0.9f, z + 0.75f, face, 1, placed, 0);
        add_prop(P_LOUNGER, x + 0.9f, z - 0.8f, face, 1, placed + 1, 0);
        placed++;
    }
}

static int s_ntrees;
static void scatter_0(void) {
    Rng* r = &s_prng;
    // palms frame the beaches, the bay shore and the plaza
    for (int i = 0; i < 6000 && s_npalms < 34; i++) {
        float x = rng_range(r, -80, 80), z = rng_range(r, -80, 80);
        float h = world_island_height(x, z);
        float shore = smoothstep(4.0f, 1.0f, h);
        if (rng_f(r) > 0.12f + shore * 0.6f) continue;
        if (!ok_ground(x, z, 0.45f, 9, 0.5f, 1.8f) || !off_buildings(x, z)) continue;
        if (!spaced(x, z, h < 2 ? 4.5f : 9.0f, 1u << P_PALM)) continue;
        if (!spaced(x, z, 3.4f, (1u << P_PALAPA) | (1u << P_UMBRELLA) | (1u << P_LOUNGER) | (1u << P_LIFEGUARD) | (1u << P_CAFE))) continue;
        add_prop(P_PALM, x, z, rng_range(r, 0, TAU_F), rng_range(r, 0.9f, 1.1f), rng_u32(r), rng_f(r));
    }
}

static int s_sc_i, s_sc_k;
static bool s_again;
static u64 s_step_t0;
#define STEP_YIELD() do { if (wr_ms_since(s_step_t0) > 4.0f) { s_again = true; return; } } while (0)

static void scatter_1(void) {
    Rng* r = &s_prng;
    // shrubs in loose clumps, rocks between them
    for (; s_sc_i < 4000 && s_nveg < 85; s_sc_i++) {
        STEP_YIELD();
        float x = rng_range(r, -80, 80), z = rng_range(r, -80, 80);
        float cl = wt_noise(x * 0.05f + 20, z * 0.05f);
        if (cl < 0.0f && rng_f(r) < 0.8f) continue;
        if (!ok_ground(x, z, 1.3f, 20, 0.55f, 1.6f) || !off_buildings(x, z)) continue;
        if (!spaced(x, z, 2.6f, (1u << P_BUSH) | (1u << P_PALM) | (1u << P_ROCK))) continue;
        if (rng_f(r) < 0.8f) add_prop(P_BUSH, x, z, rng_range(r, 0, TAU_F), rng_range(r, 0.85f, 1.5f), rng_u32(r), 0);
        else if (rng_f(r) < 0.5f) add_prop(P_ROCK, x, z, rng_range(r, 0, TAU_F), rng_range(r, 0.5f, 1.0f), rng_u32(r), rng_f(r));
    }
}

static void scatter_2(void) {
    Rng* r = &s_prng;
    s_sc_i = 0;
    // boulders on cliffs and along the waterline
    for (int i = 0; i < 4000 && s_nrocks < 120; i++) {
        float x = rng_range(r, -84, 84), z = rng_range(r, -84, 84);
        float h = wt_height(x, z);
        if (h < -2.0f || h > 7 || wt_in_clearing(x, z, 3)) continue;
        if (v3_dist_xz(v3(x, 0, z), g_spot[SPOT_BAY]) < 27) continue;
        float e = 1.0f;
        float dx = wt_height(x + e, z) - wt_height(x - e, z), dz = wt_height(x, z + e) - wt_height(x, z - e);
        float sl = sqrtf(dx * dx + dz * dz) / (2 * e);
        if (sl < 0.85f) continue;
        if (!spaced(x, z, 3.2f, (1u << P_ROCK) | (1u << P_PALM) | (1u << P_BUSH))) continue;
        add_prop(P_ROCK, x, z, rng_range(r, 0, TAU_F), rng_range(r, 1.0f, 2.3f), rng_u32(r), rng_f(r));
    }
}

// a build step that ran out of time sets s_again and is called again where it left off

static void scatter_3(void) {
    Rng* r = &s_prng;
    // forests: conifers up the mountain, broadleaf on the lower slopes, loosely clumped
    for (; s_sc_k == 0 && s_sc_i < 14000 && s_ntrees < 260; s_sc_i++) {
        STEP_YIELD();
        float x = rng_range(r, -62, 42), z = rng_range(r, -62, 22);
        float h = world_island_height(x, z);
        if (h < 4.0f || h > 34) continue;
        float cl = wt_noise(x * 0.06f - 13, z * 0.06f + 5);
        if (cl < -0.25f && rng_f(r) < 0.8f) continue;
        if (!ok_ground(x, z, 4.0f, 34, 1.25f, 2.0f) || !off_buildings(x, z)) continue;
        if (v3_dist_xz(v3(x, 0, z), g_spot[SPOT_HILLTOP]) < 12.5f) continue;   // the lookout keeps its view
        if (!spaced(x, z, 2.7f, (1u << P_PINE) | (1u << P_TREE) | (1u << P_PALM) | (1u << P_BUSH)) || !off_rocks(x, z, 0.5f)) continue;
        bool pine = h > 11 || rng_f(r) < 0.3f;
        add_prop(pine ? P_PINE : P_TREE, x, z, rng_range(r, 0, TAU_F), rng_range(r, 0.85f, 1.35f), rng_u32(r), 0);
        s_ntrees++;
    }
    if (s_sc_k == 0) { s_sc_k = 1; s_sc_i = 0; }
    for (; s_sc_i < 3000 && s_ntrees < 200; s_sc_i++) {
        STEP_YIELD();
        float x = rng_range(r, -75, 10), z = rng_range(r, -40, 45);
        if (!ok_ground(x, z, 2.0f, 8, 0.4f, 2.5f) || !off_buildings(x, z)) continue;
        if (!spaced(x, z, 6.0f, (1u << P_PINE) | (1u << P_TREE) | (1u << P_PALM)) || !off_rocks(x, z, 0.5f)) continue;
        add_prop(P_TREE, x, z, rng_range(r, 0, TAU_F), rng_range(r, 0.9f, 1.3f), rng_u32(r), 0);
        s_ntrees++;
    }
}

static void scatter_4(void) {
    Rng* r = &s_prng;
    // small stones half buried along the edges of the beaches
    for (int i = 0, n = 0; i < 4000 && n < 40; i++) {
        float x = rng_range(r, -80, 80), z = rng_range(r, -80, 80), h = world_island_height(x, z);
        if (h < 0.15f || h > 1.0f || wt_in_clearing(x, z, 2.0f) || !off_buildings(x, z)) continue;
        if (!spaced(x, z, 2.2f, (1u << P_ROCK) | (1u << P_PALAPA) | (1u << P_UMBRELLA) | (1u << P_LOUNGER))) continue;
        add_prop(P_ROCK, x, z, rng_range(r, 0, TAU_F), rng_range(r, 0.25f, 0.55f), rng_u32(r), rng_f(r));
        n++;
    }
}

static void scatter_5(void) {
    Rng* r = &s_prng;
    // sea stacks off the north and west cliffs
    static const float STACKS[][3] = {{-14, -66, 3.2f}, {-6, -70, 2.2f}, {-82, -32, 2.8f}, {-81, -16, 1.8f}, {52, -56, 2.6f}, {-48, -62, 2.0f}};
    for (int i = 0; i < ARRAY_LEN(STACKS); i++) {
        const float *k = STACKS[i], yaw = rng_range(r, 0, TAU_F);
        u32 seed = rng_u32(r);
        float p0 = rng_f(r);
        // not where only a tip would show above the water
        if (wt_height(k[0], k[1]) + 1.9f * k[2] > 1) add_prop(P_STACK, k[0], k[1], yaw, k[2], seed, p0);
    }
}

static void scatter_6(void) {
    Rng* r = &s_prng;
    // ground cover: flowers and grass tufts near paths and edges, dune grass on dry sand
    if (s_sc_k == 1) { s_sc_k = 2; s_sc_i = 0; }
    for (; s_sc_i < 9000 && s_nprops < MAX_PROPS - 4; s_sc_i++) {
        STEP_YIELD();
        float x = rng_range(r, -82, 82), z = rng_range(r, -82, 82);
        float h = world_island_height(x, z);
        if (h > 0.75f && h < 1.6f && rng_f(r) < 0.12f && ok_ground(x, z, 0.75f, 1.6f, 0.4f, 1.0f)) {
            add_prop(P_TUFT, x, z, rng_range(r, 0, TAU_F), rng_range(r, 0.9f, 1.3f), rng_u32(r), 1.0f);
            continue;
        }
        if (!ok_ground(x, z, 1.5f, 20, 0.5f, 0.5f) || !off_buildings(x, z)) continue;
        float n = wt_noise(x * 0.08f + 40, z * 0.08f), pd = wt_path_dist(x, z);
        if (n > 0.3f && rng_f(r) < 0.3f) add_prop(P_FLOWERS, x, z, 0, 1, rng_u32(r), 0);
        else if ((pd < 4.0f || n < -0.4f) && rng_f(r) < 0.35f) add_prop(P_TUFT, x, z, rng_range(r, 0, TAU_F), rng_range(r, 0.9f, 1.4f), rng_u32(r), 0);
    }
}

// half the width a thing keeps to itself, 0 for what lies flat or grows between
static float room_of(const Prop* p) {
    switch (p->kind) {
        case P_PALAPA: return 1.9f;
        case P_UMBRELLA: case P_CAFE: return 1.35f;
        case P_LIFEGUARD: return 1.2f;
        case P_LOUNGER: case P_BENCH: case P_BED: return 0.9f;
        case P_PALM: case P_TREE: case P_PINE: case P_LAMP: case P_FLAGPOLE: case P_WINDSOCK: case P_VIEWER: case P_BARREL: return 0.4f;
        case P_ROCK: return 1.2f * p->s;
        default: return 0;
    }
}

// nothing tall stands between the podium and the results and ceremony cameras, nor behind its winners
static bool on_stage(float x, float z, float r) {
    float f = g_spot[SPOT_BEACH].x - x, s = z - g_spot[SPOT_BEACH].z;
    if (f > 0) return f - r < 17 && s + r > -5.8f && s - r < 11;
    return f > -24 && s + r > 0.56f * f - 2.2f && s - r < 1.3f - 0.42f * f;
}

// whether prop i and the n that belong to it could stand at x, z; shade keeps to the open sand south of the rocks
static bool fits(int i, int n, float x, float z) {
    float r = room_of(&s_props[i]), h = world_island_height(x, z);
    bool moved = x != s_props[i].x || z != s_props[i].z;
    if (h < (moved ? 0.56f : 0.45f) || h > 1.4f || on_stage(x, z, r) || wt_in_clearing(x, z, r) || !off_buildings(x, z)) return false;
    if (s_props[i].kind != P_PALM && (z < g_spot[SPOT_BEACH].z - 9 || bridge_dist(x, z) < 6.5f || wt_path_dist(x, z) < r)) return false;
    for (int k = 0; k < s_nprops; k++) {
        const Prop* q = &s_props[k];
        float o = room_of(q);
        if (o <= 0 || (k >= i && k <= i + n)) continue;
        for (int m = 0; m <= n; m++) {
            const Prop* g = &s_props[i + m];
            float dx = q->x - (x + g->x - s_props[i].x), dz = q->z - (z + g->z - s_props[i].z), d = o + maxf(room_of(g), 0.7f) + 0.3f;
            if (dx * dx + dz * dz < d * d) return false;
        }
    }
    return true;
}

// shade that stands in the way moves along the beach with its towel or loungers; boulders give way to what people built
static int s_set_i;
static void settle_props(void) {
    V3 b = g_spot[SPOT_BEACH];
    for (; s_set_i < s_nprops; s_set_i++) {
        STEP_YIELD();
        int i = s_set_i;
        Prop* p = &s_props[i];
        int with = p->kind == P_UMBRELLA ? 1 : p->kind == P_PALAPA ? 2 : p->kind == P_LIFEGUARD ? 0 : p->kind == P_PALM && on_stage(p->x, p->z, 0.4f) ? 0 : -1;
        if (with < 0 || fits(i, with, p->x, p->z)) continue;
        float a = atan2f(p->x - b.x, p->z - b.z), d = v3_dist_xz(v3(p->x, 0, p->z), b);
        for (int k = 2; k < 1000; k++) {
            float q = a + (k & 1 ? 0.03f : -0.03f) * (k / 10), r = d + 1.5f * (k / 2 % 5), x = b.x + sinf(q) * r, z = b.z + cosf(q) * r;
            if (!fits(i, with, x, z)) continue;
            float mx = x - p->x, mz = z - p->z;
            for (int m = 0; m <= with; m++) stand(&s_props[i + m], s_props[i + m].x + mx, s_props[i + m].z + mz);
            break;
        }
    }
    int n = 0;
    for (int i = 0; i < s_nprops; i++) {
        const Prop p = s_props[i];
        bool keep = true;
        for (int k = 0; k < s_nprops && keep && p.kind == P_ROCK; k++) {
            const Prop* q = &s_props[k];
            if (q->kind == P_ROCK || q->kind == P_PALM || q->kind == P_TREE || q->kind == P_PINE || room_of(q) <= 0) continue;
            float dx = q->x - p.x, dz = q->z - p.z, d = room_of(q) + room_of(&p);
            keep = dx * dx + dz * dz > d * d;
        }
        if (keep) s_props[n++] = p;
    }
    s_nprops = n;
}

// grass card texture: tapered blades in alpha, darker toward the roots
static void build_grass_card_tex(void) {
    enum { S = 64 };
    static u8 px[S * S * 4];
    memset(px, 0, sizeof px);
    for (int b = 0; b < 22; b++) {
        u32 h = wt_hash(b, 4242);
        float x0 = 2 + h01(h) * (S - 4), hgt = (0.45f + 0.55f * h01(h >> 7)) * S, lean = (h01(h >> 13) - 0.5f) * 10;
        float w = 1.6f + 1.4f * h01(h >> 3);
        for (int y = 0; y < (int)hgt; y++) {
            float t = (float)y / hgt;
            float cx = x0 + lean * t * t, hw = w * (1 - t);
            for (int x = (int)(cx - hw - 1); x <= (int)(cx + hw + 1); x++) {
                if (x < 0 || x >= S) continue;
                if (fabsf(x + 0.5f - cx) > hw + 0.2f) continue;
                int yy = S - 1 - y;
                u8* p = px + (yy * S + x) * 4;
                u8 v = (u8)(190 + 65 * t);
                p[0] = p[1] = p[2] = v;
                p[3] = 255;
            }
        }
    }
    tex_create(&s_tex_grass_card, S, S, px, GX_TF_IA8, false, true);
}

static void grass_card(V3 p, float yaw, float s, GXColor base) {
    for (int k = 0; k < 3; k++) {
        float a = yaw + k * PI_F / 3;
        V3 d = v3(sinf(a) * 0.5f * s, 0, cosf(a) * 0.5f * s);
        GXColor lo = color_scale(base, 0.82f), hi = color_scale(base, 1.12f);
        u16 i0 = mb_vert_uv(v3_sub(p, d), v3(0, 1, 0), lo, 0.01f, 0.99f);
        u16 i1 = mb_vert_uv(v3_add(p, d), v3(0, 1, 0), lo, 0.99f, 0.99f);
        u16 i2 = mb_vert_uv(v3_add(v3_add(p, d), v3(0, 0.62f * s, 0)), v3(0, 1, 0), hi, 0.99f, 0.01f);
        u16 i3 = mb_vert_uv(v3_add(v3_sub(p, d), v3(0, 0.62f * s, 0)), v3(0, 1, 0), hi, 0.01f, 0.01f);
        mb_quad(i0, i1, i2, i3);
    }
}

static Rng s_grass_rng = {0x9a55};
static u32 s_grass_total;
static void build_grass_region(int reg) {
    Rng r = s_grass_rng;
    u32 total = 0;
    int ri = reg % REG, rj = reg / REG;
        {
            float x0 = WT_X0 + ri * REG_SIZE, z0 = WT_X0 + rj * REG_SIZE;
            mb_begin(0);
            int n = 0;
            for (int i = 0; i < 900 && n < 150; i++) {
                float x = x0 + rng_f(&r) * REG_SIZE, z = z0 + rng_f(&r) * REG_SIZE;
                float h = world_island_height(x, z);
                if (h < 1.4f || h > 26) continue;
                float cl = wt_noise(x * 0.12f + 3, z * 0.12f - 9), pd = wt_path_dist(x, z);
                if (cl < 0.05f && pd > 3.5f) continue;
                if (!ok_ground(x, z, 1.4f, 26, 0.6f, 0.8f) || !off_buildings(x, z)) continue;
                GXColor base = color_lerp(rgb(104, 152, 62), rgb(138, 168, 76), rng_f(&r));
                grass_card(v3(x, h - 0.03f, z), rng_range(&r, 0, TAU_F), rng_range(&r, 0.8f, 1.3f), base);
                n++;
            }
            s_reg[rj * REG + ri].grass = bake_end();
            total += s_reg[rj * REG + ri].grass->ntris;
        }
    s_grass_rng = r;
    s_grass_total += total;
}

static void log_grass(void) {
    test_log("world: grass cards %u tris", (unsigned)s_grass_total);
}

static u32 far_tris(void) {
    u32 t = 0;
    for (int i = 0; i < REG * REG; i++) t += s_reg[i].far ? s_reg[i].far->ntris : 0;
    return t;
}
static u32 xfar_tris(void) {
    u32 t = 0;
    for (int i = 0; i < REG * REG; i++) t += s_reg[i].xfar ? s_reg[i].xfar->ntris : 0;
    return t;
}

static int region_of(float x, float z) {
    return clampi((int)((z - WT_X0) / REG_SIZE), 0, REG - 1) * REG + clampi((int)((x - WT_X0) / REG_SIZE), 0, REG - 1);
}

static u32 s_big_tris, s_small_tris;
static void build_region(int r) {
    int ri = r % REG, rj = r / REG;
        {
            Region* rg = &s_reg[rj * REG + ri];
            float x0 = WT_X0 + ri * REG_SIZE, z0 = WT_X0 + rj * REG_SIZE;
            // layers: 0 near props, 1 ground cover, 2 far, 3 very far, 4 and 5 textured rocks near and far, 6 near palm trunks
            for (int layer = 0; layer < 7; layer++) {
                mb_begin(0);
                V3 h = g_spot[SPOT_HILLTOP];
                if (layer == 0 && h.x >= x0 && h.x < x0 + REG_SIZE && h.z >= z0 && h.z < z0 + REG_SIZE) fence_arc(h, 9.6f, -2.5f, -0.75f, 1.7f);
                for (int i = 0; i < s_nprops; i++) {
                    Prop* p = &s_props[i];
                    if (p->small != (layer == 1)) continue;
                    bool rock = p->kind == P_ROCK || p->kind == P_STACK, palm = p->kind == P_PALM;
                    if (layer >= 4 ? !(layer == 6 ? palm : rock) : (rock && layer != 3) || (palm && !layer)) continue;
                    if (layer == 3 && p->kind != P_PALM && p->kind != P_TREE && p->kind != P_STACK &&
                        p->kind != P_UMBRELLA && p->kind != P_PALAPA && p->kind != P_LIFEGUARD && p->kind != P_FLAGPOLE &&
                        !(p->kind == P_ROCK && p->s > 2.2f)) continue;
                    float px = clampf(p->x, WT_X0, -WT_X0 - 0.01f), pz = clampf(p->z, WT_X0, -WT_X0 - 0.01f);
                    if (px < x0 || px >= x0 + REG_SIZE || pz < z0 || pz >= z0 + REG_SIZE) continue;
                    if (mb_count() > 60000) break;
                    u16 v0 = mb_count();
                    s_emit_xfar = layer == 3;
                    s_emit_site = p->site;
                    s_rock_uv = layer >= 4;
                    emit_prop(p, layer == 2 || layer == 3 || layer == 5);
                    s_rock_uv = false;
                    s_emit_xfar = false;
                    vref_mark(v0, mb_count(), p->x, p->z, p->site);
                }
                s_emit_lod = false;
                Mesh* m = bake_end();
                if (layer == 1) { rg->small = m; s_small_tris += m->ntris; }
                else if (layer == 0) { rg->big = m; s_big_tris += m->ntris; }
                else if (layer == 2) rg->far = m;
                else if (layer == 3) rg->xfar = m;
                else if (layer == 4) rg->rocks = m;
                else if (layer == 5) rg->rocks_far = m;
                else { rg->trunks = m; s_big_tris += m->ntris; }
            }
            // the woods from a distance
            mb_begin(0);
            for (int i = 0; i < s_nprops; i++) {
                Prop* p = &s_props[i];
                if ((p->kind != P_PINE && p->kind != P_TREE && p->kind != P_BUSH) || region_of(p->x, p->z) != r || mb_count() > 60000) continue;
                u16 v0 = mb_count();
                far_leaves(v3(p->x, p->y, p->z), p->kind == P_PINE ? 0 : p->kind == P_TREE ? 1 : 2, p->yaw, p->s, p->seed);
                vref_mark(v0, mb_count(), p->x, p->z, p->site);
            }
            rg->trees = bake_end();
            mb_begin(0);
            for (int i = 0; i < s_nprops; i++) {
                Prop* p = &s_props[i];
                if (p->kind != P_PINE || region_of(p->x, p->z) != r || mb_count() > 60000) continue;
                u16 v0 = mb_count();
                fir(v3(p->x, p->y, p->z), p->yaw, p->s, p->seed, 5);
                vref_mark(v0, mb_count(), p->x, p->z, p->site);
            }
            rg->firs = bake_end();
            // broadleaf canopies and shrubs: cutout leaf cards, swayed per vertex while near the camera
            static float sw[65536], sp[65536];
            mb_begin(0);
            int nv = 0;
            for (int i = 0; i < s_nprops; i++) {
                Prop* p = &s_props[i];
                if (p->kind != P_TREE && p->kind != P_BUSH) continue;
                float px = clampf(p->x, WT_X0, -WT_X0 - 0.01f), pz = clampf(p->z, WT_X0, -WT_X0 - 0.01f);
                if (px < x0 || px >= x0 + REG_SIZE || pz < z0 || pz >= z0 + REG_SIZE) continue;
                if (mb_count() > 60000) break;
                u16 v0 = mb_count();
                (p->kind == P_TREE ? tree_canopy : bush_canopy)(v3(p->x, p->y, p->z), p->yaw, p->s, p->seed, sw, sp, &nv);
                vref_mark(v0, mb_count(), p->x, p->z, p->site);
            }
            rg->canopy = bake_end();
            rg->canopy->radius = 0;
            if (rg->canopy->nverts) {
                int n = rg->canopy->nverts;
                rg->cbase = pi_alloc(n * 12, 8, "island props");
                rg->cw = pi_alloc(n * 4, 8, "island props");
                rg->cph = pi_alloc(n * 4, 8, "island props");
                memcpy(rg->cbase, rg->canopy->pos, n * 12);
                memcpy(rg->cw, sw, n * 4);
                memcpy(rg->cph, sp, n * 4);
            }
        }
}

static void region_boxes(void) {
    for (int i = 0; i < REG * REG; i++) {
        Region* rg = &s_reg[i];
        rg->box = rg->sbox = rg->gbox = WBOX_EMPTY;
        wr_box_add(&rg->box, rg->big, 0.1f);
        wr_box_add(&rg->box, rg->rocks, 0.1f);
        wr_box_add(&rg->box, rg->trunks, 0.1f);
        wr_box_add(&rg->box, rg->trees, 0.1f);
        wr_box_add(&rg->box, rg->canopy, 0.4f);
        wr_box_add(&rg->sbox, rg->small, 0);
        wr_box_add(&rg->gbox, rg->grass, 0);
    }
    for (int i = 0; i < s_nbld; i++) {
        s_bld_box[i] = WBOX_EMPTY;
        wr_box_add(&s_bld_box[i], s_bld[i], 0.1f);
        wr_box_add(&s_bld_box[i], s_bld_roof[i], 0.1f);
    }
}

static void log_regions(void) {
    test_log("world: props %d placed, big %u tris (far stand-ins %u, very far %u), small %u tris, %d palms, %d lamps", s_nprops, (unsigned)s_big_tris,
             (unsigned)far_tris(), (unsigned)xfar_tris(),
             (unsigned)s_small_tris, s_ncrowns, s_nlamps);
}

static float pool_r(int lamp) { return s_lamp_small[lamp] ? 1.7f : 3.4f; }

static V3 pool_pt(V3 p, int spoke, float d) {
    float a = TAU_F * spoke / GLOW_SEG, x = p.x + cosf(a) * d, z = p.z + sinf(a) * d;
    float y = world_island_height(x, z);
    // a deck is flat: light any higher above it would cut across the foot of the post
    return v3(x, y + (y > wt_height(x, z) + 0.3f ? 0.01f : 0.05f), z);
}

static void lay_pools(void) {
    for (int i = 0; i < s_nlamps; i++) {
        V3 p = s_lamps[i];
        float r = pool_r(i), len[GLOW_SEG];
        // the light ends at a lip, at the side of a deck and at a step up
        for (int s = 0; s < GLOW_SEG; s++) {
            float y = pool_pt(p, s, 0).y;
            for (len[s] = 0; len[s] < r; len[s] = minf(len[s] + 0.1f, r)) {
                float h = pool_pt(p, s, len[s] + 0.1f).y;
                if (fabsf(h - y) > 0.08f) break;
                y = h;
            }
        }
        s_lamp_pool[i][0] = pool_pt(p, 0, 0);
        for (int s = 0; s < GLOW_SEG; s++) {
            // no spoke pokes out between its neighbours
            float d = minf(len[s], (len[(s + 1) % GLOW_SEG] + len[(s + GLOW_SEG - 1) % GLOW_SEG]) * 0.5f + 0.2f);
            s_lamp_pool[i][1 + s] = pool_pt(p, s, d * 0.5f);
            s_lamp_pool[i][1 + GLOW_SEG + s] = pool_pt(p, s, d);
        }
    }
}

static void build_emissive(void) {
    for (int b = 0, i = 0; b <= s_nbld; b++) {
        mb_begin(0);
        for (; i < s_glass_end[b]; i++) {
            const Box* g = &s_glass_q[i];
            V3 x = v3(cosf(g->yaw) * g->size.x * 0.5f, 0, -sinf(g->yaw) * g->size.x * 0.5f), y = v3(0, g->size.y * 0.5f, 0);
            V3 n = v3(sinf(g->yaw), 0, cosf(g->yaw)), z = v3_scale(n, g->size.z * 0.5f);
            for (int s = 0; s < 2; s++) {
                V3 c = s ? v3_sub(g->c, z) : v3_add(g->c, z), r = s ? v3_scale(x, -1) : x;
                wb_flat_quad(v3_sub(v3_sub(c, r), y), v3_sub(v3_add(c, r), y), v3_add(v3_add(c, r), y), v3_add(v3_sub(c, r), y), WHITE);
            }
        }
        s_glass[b] = mb_end();
    }
    // lantern glass goes with its region, so it is there exactly as long as its post is
    for (int r = 0; r < REG * REG; r++)
        for (int k = 0; k < 2; k++) {
            mb_begin(0);
            for (int i = 0; i < s_ncore; i++) {
                const Box* b = &s_core_q[i];
                if (b->small != (k == 1) || region_of(b->c.x, b->c.z) != r) continue;
                Mtx m;
                mtx_trs(m, b->c, b->yaw, b->size);
                mb_box(m, WHITE);
            }
            s_reg[r].core[k] = mb_end();
        }
}

// a natural arch off the north-east tip, big enough to glide through: a noisy tube swept along a half ellipse
static void arch(int RINGS, int SIDES) {
    mb_begin(0);
    V3 ring[23][13], from = v3(0, 0, 0);
    float thick = 0;
    for (int k = 0; k <= RINGS; k++) {
        float t = (float)k / RINGS, th = PI_F * t;
        V3 c = v3(80 + 0.9f * sinf(th * 3), -2.5f + 12.5f * sinf(th), -35.5f - 9.5f * cosf(th));
        V3 tg = v3_norm(v3(0.9f * 3 * cosf(th * 3) * 0.2f, 12.5f * cosf(th), 9.5f * sinf(th)));
        V3 nx = v3(1, 0, 0), ny = v3_norm(v3_cross(tg, nx));
        float r = lerpf(3.6f, 2.3f, powf(maxf(sinf(th), 0), 0.7f)), sum = 0;
        for (int i = 0; i <= SIDES; i++) {
            float a2 = TAU_F * (i % SIDES) / SIDES;
            V3 d = v3_add(v3_scale(nx, cosf(a2) * r * 1.35f), v3_scale(ny, sinf(a2) * r)), q = v3_add(c, d);
            float jit = 1 + 0.2f * wt_noise(q.x * 0.35f + q.y * 0.21f, q.z * 0.35f) + 0.14f * wt_noise(q.x * 0.8f + 9, q.z * 0.7f + q.y * 0.9f);
            ring[k][i] = v3_add(c, v3_scale(d, jit));
            if (i) sum += r * jit / SIDES;
        }
        if (k & 1) continue;
        if (k) wo_tube(from, c, thick, sum, 1.35f);
        from = c;
        thick = sum;
    }
    u16 a0 = mb_count();
    for (int k = 0; k <= RINGS; k++)
        for (int i = 0; i <= SIDES; i++) {
            V3 q = ring[k][i], du = v3_sub(ring[k][(i + 1) % SIDES], ring[k][(i + SIDES - 1) % SIDES]);
            V3 dv = v3_sub(ring[k < RINGS ? k + 1 : k][i], ring[k ? k - 1 : 0][i]), n = v3_norm(v3_cross(du, dv));
            float tone = 1 + 0.12f * wt_noise(q.x * 0.5f, q.z * 0.5f + q.y * 0.3f);
            GXColor col = color_lerp(rgb(188, 176, 158), rgb(150, 142, 134), 0.5f + 0.5f * wt_noise(q.y * 0.45f, q.x * 0.1f));
            col = color_lerp(col, rgb(120, 146, 84), 0.8f * smoothstep(0.55f, 0.85f, n.y) * smoothstep(4, 8, q.y));
            // dark and wet where the swell reaches
            col = color_scale(color_lerp(rgb(96, 92, 80), col, smoothstep(0.1f, 1.2f, q.y)), tone);
            mb_vert_uv(q, n, col, i * 6.0f / SIDES, k * 11.0f / RINGS);
        }
    for (int k = 0; k < RINGS; k++)
        for (int i = 0; i < SIDES; i++) {
            u16 a = a0 + k * (SIDES + 1) + i, b = a + SIDES + 1;
            mb_quad(a, a + 1, b + 1, b);
        }
}

// every building is its own mesh with far stand-ins, so only nearby ones pay for detail.
// built in parts so no single init step runs long
static int s_lm_part;
static void build_landmarks(void) {
    static V3 dummy;
    int part = s_lm_part++;
    if (s_lm_part < 5) s_again = true;
    if (part == 0) {
        s_nbld = wb_town_count();
        if (s_nbld > MAX_BLD) s_nbld = MAX_BLD;
        for (int i = 0; i < s_nbld; i++) {
            mb_begin(0); wb_build_town_one(i); s_bld[i] = bake_end();
            mb_begin(0); wb_build_roofs(); s_bld_roof[i] = bake_end();
            s_glass_end[i] = s_nglass;
        }
        s_town = s_bld[0];
        return;
    }
    if (part == 1) {
    mb_begin(0); wb_build_hotel(); s_hotel = bake_end();
    s_glass_end[s_nbld] = s_nglass;
    mb_begin(0); wb_build_court(); s_court = bake_end();
    mb_begin(0); wb_build_roads(); s_roads = bake_end();
    mb_begin(0); wb_build_marina(); s_marina = bake_end();
    mb_begin(0); wb_build_lighthouse(&s_lh_lamp_pos); s_lighthouse = bake_end();
        return;
    }
    if (part == 2) {
    g_wb_lod = 1;
    for (int i = 0; i < s_nbld; i++) { mb_begin(0); wb_build_town_one(i); s_bld_far[i] = bake_end(); }
    s_town_far = s_bld_far[0];
    mb_begin(0); wb_build_hotel(); s_hotel_far = bake_end();
    mb_begin(0); wb_build_marina(); s_marina_far = bake_end();
    mb_begin(0); wb_build_lighthouse(&dummy); s_lighthouse_far = bake_end();
    mb_begin(0); wb_build_pier(); s_pier_far = bake_end();
    mb_begin(0); wb_build_bridge(); s_bridge_far = bake_end();
    g_wb_lod = 0;
        return;
    }
    if (part == 3) {
    g_wb_lod = 2;
    for (int i = 0; i < s_nbld; i++) { mb_begin(0); wb_build_town_one(i); s_bld_xfar[i] = bake_end(); }
    mb_begin(0); wb_build_hotel(); s_hotel_xfar = bake_end();
    mb_begin(0); wb_build_marina(); s_marina_xfar = bake_end();
    mb_begin(0); wb_build_lighthouse(&dummy); s_lighthouse_xfar = bake_end();
    mb_begin(0); wb_build_pier(); s_pier_xfar = bake_end();
    mb_begin(0); wb_build_bridge(); s_bridge_xfar = bake_end();
    g_wb_lod = 0;
        return;
    }
    mb_begin(0);
    Mtx m;
    mtx_trs(m, v3_add(s_lh_lamp_pos, v3(0, -0.72f, 0)), 0, v3(0.92f, 1.42f, 0.92f));
    mb_cylinder(m, 12, false, WHITE);
    s_lh_lamp = mb_end();
    // the sweeping beam: two long cones fading out along their length
    mb_begin(0);
    for (int s = -1; s <= 1; s += 2) {
        // square falloff: a straight one still shows where the cone ends
        const int seg = 10, rings = 4;
        u16 b = mb_count();
        for (int k = 0; k <= rings; k++)
            for (int i = 0; i <= seg; i++) {
                float a = TAU_F * i / seg, t = (float)k / rings;
                mb_vert(v3(cosf(a) * 2.6f * t, (sinf(a) * 2.6f - 3.0f) * t, s * 55.0f * t), v3(0, 1, 0), rgba(255, 255, 255, (u8)(70 * (1 - t) * (1 - t))));
            }
        for (int k = 0; k < rings; k++)
            for (int i = 0; i < seg; i++) {
                u16 q = b + k * (seg + 1) + i;
                if (k) mb_quad(q, q + seg + 1, q + seg + 2, q + 1);
                else mb_tri(q, q + seg + 1, q + seg + 2);
            }
    }
    s_beam = mb_end();
    mb_begin(0); wb_build_pier(); s_pier = bake_end();
    mb_begin(0); wb_build_bridge(); s_bridge = bake_end();
    // every building shades as one site, whichever lod is drawn
    for (int i = 0; i < s_nbld; i++) {
        s_bld_site[i] = site_from_mesh(s_bld[i]);
        site_assign(s_bld[i], s_bld_site[i]);
        site_assign(s_bld_roof[i], s_bld_site[i]);
        site_assign(s_bld_far[i], s_bld_site[i]);
        site_assign(s_bld_xfar[i], s_bld_site[i]);
    }
    Mesh* sets[][3] = {{s_hotel, s_hotel_far, s_hotel_xfar}, {s_lighthouse, s_lighthouse_far, s_lighthouse_xfar},
                       {s_pier, s_pier_far, s_pier_xfar}, {s_marina, s_marina_far, s_marina_xfar}, {s_bridge, s_bridge_far, s_bridge_xfar}};
    u16* ids[] = {&s_hotel_site, &s_lh_site, &s_pier_site, &s_marina_site, &s_bridge_site};
    for (int k = 0; k < (int)ARRAY_LEN(ids); k++) {
        *ids[k] = site_from_mesh(sets[k][0]);
        for (int q = 0; q < 3; q++) if (sets[k][q]) site_assign(sets[k][q], *ids[k]);
    }
    mb_begin(0); wb_build_sailboat(); s_sailboat = mb_end();
    mb_begin(0); wb_build_rowboat(); s_rowboat = mb_end();
    mb_begin(0); wb_build_motorboat(); s_motorboat = mb_end();
    arch(22, 12);
    s_arch = bake_end();
    g_wb_lod = 1;
    arch(16, 8);
    s_arch_far = bake_end();
    g_wb_lod = 0;
}

// roof tile texture: rounded barrel courses with a dark lap line under each row
static void build_tile_tex(void) {
    enum { S = 64 };
    u8* px = pi_alloc(S * S, 8, "island props");
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            int row = y / 16;
            float u = x / (float)S * 8 + (row & 1) * 0.5f, v = (y % 16) / 16.0f;
            float barrel = cosf(TAU_F * (u - floorf(u) - 0.5f)) * 0.5f + 0.5f;
            float lap = smoothstep(0.75f, 1.0f, v);
            float n = ((wt_hash(x / 3, y / 3 + 55) & 255) / 255.0f - 0.5f) * 0.12f;
            px[y * S + x] = (u8)clampf(128 + (barrel - 0.5f) * 50 - lap * 44 + 14 * (1 - v) + n * 128, 0, 255);
        }
    wr_tex_mip_i8(&s_tex_tiles, S, S, px, 7);
    // the courses are fine, high-contrast lines: lean to the softer mip and filter along the
    // slope so they never shimmer from a distance
    GX_InitTexObjLOD(&s_tex_tiles.obj, GX_LIN_MIP_LIN, GX_LINEAR, 0, 6, 0.8f, GX_TRUE, GX_TRUE, GX_ANISO_2);
    free(px);
}

// a line of floats marking the swimming area off the beach, kept outside the bay's clear water
static void build_buoyline(void) {
    V3 b = g_spot[SPOT_BEACH], bay = g_spot[SPOT_BAY];
    V3 dir = v3_norm(v3_sub(bay, b));
    float base = atan2f(dir.x, dir.z);
    mb_begin(0);
    V3 prev = v3(0, 0, 0);
    bool have = false;
    for (int i = 0; i <= 22; i++) {
        float a = base + (i / 22.0f - 0.5f) * 1.5f;
        V3 p = v3(b.x + sinf(a) * 17.5f, 0.1f, b.z + cosf(a) * 17.5f);
        if (world_island_height(p.x, p.z) > -0.4f || v3_dist_xz(p, bay) < 25.5f) { have = false; continue; }
        Mtx m;
        mtx_trs(m, p, 0, v3(0.16f, 0.13f, 0.16f));
        mb_sphere(m, 6, 4, (i % 3 == 0) ? rgb(232, 196, 70) : (i & 1) ? rgb(214, 74, 64) : rgb(242, 240, 234));
        if (have) wb_beam(v3_add(prev, v3(0, 0.02f, 0)), v3_add(p, v3(0, 0.02f, 0)), 0.03f, 0.03f, rgb(240, 236, 226));
        prev = p;
        have = true;
    }
    s_buoyline = mb_end();
}

// footprints wandering from the lifeguard chair down to the water
static void build_prints(void) {
    mb_begin(0);
    V3 a = v3(-7.5f, 0, 34.0f), b = v3(10.5f, 0, 40.0f);
    for (int i = 0; i < 46; i++) {
        float t = i / 45.0f;
        V3 p = v3_lerp(a, b, t);
        p.z += sinf(t * 7.0f) * 1.2f;
        V3 d = v3_norm(v3_sub(v3_lerp(a, b, t + 0.02f), v3_lerp(a, b, t)));
        V3 sd = v3(-d.z, 0, d.x);
        p = v3_add(p, v3_scale(sd, (i & 1) ? 0.13f : -0.13f));
        float h = world_island_height(p.x, p.z);
        if (h < 0.15f || h > 1.4f) continue;
        p.y = h + 0.03f;
        V3 L = v3_scale(d, 0.16f), W = v3_scale(sd, 0.09f);
        GXColor c = rgba(100, 82, 64, 110);
        u16 v0 = mb_vert_uv(v3_sub(v3_sub(p, L), W), v3(0, 1, 0), c, 0.01f, 0.01f);
        u16 v1 = mb_vert_uv(v3_add(v3_sub(p, L), W), v3(0, 1, 0), c, 0.99f, 0.01f);
        u16 v2 = mb_vert_uv(v3_add(v3_add(p, L), W), v3(0, 1, 0), c, 0.99f, 0.99f);
        u16 v3_ = mb_vert_uv(v3_sub(v3_add(p, L), W), v3(0, 1, 0), c, 0.01f, 0.99f);
        mb_quad(v0, v3_, v2, v1);
    }
    s_prints = mb_end();
}

// a runabout circling offshore with a fading wake behind it
static V3 boat_pos(float t) {
    float a = t * 0.11f;
    return v3(96 + sinf(a) * 20, 0.05f, 12 + cosf(a) * 26);
}

V3 wp_wake_boat(void) { return boat_pos(g_wt); }

static void draw_wake_boat(void) {
    V3 p = boat_pos(g_wt), q = boat_pos(g_wt + 0.1f);
    if (!wr_visible(p, 30) || wr_dist(p) > 220 * wr_lod()) return;
    V3 d = v3_norm(v3_sub(q, p));
    Mtx m;
    mtx_trs_euler(m, v3(p.x, 0.1f + ws_wave(p.x, p.z), p.z), v3(-0.06f, atan2f(d.x, d.z), sinf(g_wt * 2.1f) * 0.04f), v3(1, 1, 1));
    gfx_draw(s_motorboat, m, WHITE);
}

// the wake is a translucent overlay on the water, so it draws after the sea surface
void wp_draw_wake(void) {
    V3 p = boat_pos(g_wt);
    if (!wr_visible(p, 30) || wr_dist(p) > 220 * wr_lod()) return;
    Mtx view;
    gfx_view_mtx(view);
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    gfx_cull(GX_CULL_NONE);
    enum { N = 22 };
    static V3 row[N + 1][6];
    static u8 alpha[N + 1][2];
    // edges spread out behind the hull; the centre churn stays narrow and fades sooner
    for (int k = 0; k <= N; k++) {
        float t = g_wt - k * 0.35f - 0.25f, fade = 1 - (float)k / N, o = 0.35f + k * 0.24f, w = 0.28f + k * 0.03f, wc = 0.35f + k * 0.07f;
        V3 c = boat_pos(t), d = v3_norm(v3_sub(boat_pos(t + 0.1f), c)), s = v3(-d.z, 0, d.x);
        const float OFF[3] = {-o, 0, o}, HALF[3] = {w, wc, w};
        for (int e = 0; e < 3; e++) {
            V3 m = v3_add(c, v3_scale(s, OFF[e]));
            // ride the swell so crests never swallow the foam
            m.y = ws_wave(m.x, m.z) + 0.12f;
            row[k][e * 2] = v3_sub(m, v3_scale(s, HALF[e]));
            row[k][e * 2 + 1] = v3_add(m, v3_scale(s, HALF[e]));
        }
        alpha[k][0] = (u8)(190 * fade);
        alpha[k][1] = (u8)(130 * fade * fade);
    }
    gfx_billboard(p, 0, 0, 0, rgba(0, 0, 0, 0), &g_tex_dot);
    // the strips are in world space, so the view goes where the billboard left an identity
    GX_LoadPosMtxImm(view, GX_PNMTX1);
    GX_SetCurrentMtx(GX_PNMTX1);
    GXColor fc = g_wp.sea_foam;
    for (int e = 0; e < 3; e++) {
        GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, (N + 1) * 2);
        for (int k = 0; k <= N; k++)
            for (int q = 0; q < 2; q++) {
                V3 v = row[k][e * 2 + q];
                GX_Position3f32(v.x, v.y, v.z);
                GX_Color4u8(fc.r, fc.g, fc.b, alpha[k][e == 1]);
                GX_TexCoord2f32(q, 0.5f);
            }
        GX_End();
    }
    wr_count_tris(N * 6);
    gfx_cull(GX_CULL_BACK);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

#define FLAG_X 9
#define FLAG_Y 4
static void build_flags(void) {
    mb_begin(0);
    for (int f = 0; f < s_nflags; f++) {
        u16 b = mb_count();
        for (int j = 0; j < FLAG_Y; j++)
            for (int i = 0; i < FLAG_X; i++)
                mb_vert(v3_add(s_flags[f].top, v3(i * 0.15f, -j * 0.27f, 0)), v3(0, 0, 1), color_scale(s_flags[f].c, 0.96f + 0.04f * (j & 1)));
        for (int j = 0; j < FLAG_Y - 1; j++)
            for (int i = 0; i < FLAG_X - 1; i++) {
                u16 a2 = b + j * FLAG_X + i;
                mb_quad(a2, a2 + FLAG_X, a2 + FLAG_X + 1, a2 + 1);
            }
    }
    s_flag_mesh = mb_end();
    s_flag_mesh->radius = 0;
}

static void build_begin(void) {
    s_vref = pi_alloc(65536 * 2, 8, "island props");
    s_vsite = pi_alloc(65536 * 2, 8, "island props");
    memset(s_vref, 0xff, 65536 * 2);
    memset(s_vsite, 0xff, 65536 * 2);
    s_props = pi_alloc(sizeof(Prop) * MAX_PROPS, 8, "island props");
}

static void build_end(void) {
    // the per-vertex build scratch is only needed while meshes are being made
    free(s_vref);
    free(s_vsite);
    s_vref = s_vsite = NULL;
    u32 town_tris = 0;
    for (int i = 0; i < s_nbld; i++) town_tris += s_bld[i]->ntris + s_bld_roof[i]->ntris;
    test_log("world: town %u tris in %d buildings, lighthouse %u, pier %u, hotel %u, marina %u, court %u, roads %u, bridge %u, %d flags", (unsigned)town_tris, s_nbld,
             (unsigned)s_lighthouse->ntris, (unsigned)s_pier->ntris, (unsigned)s_hotel->ntris, (unsigned)s_marina->ntris, (unsigned)s_court->ntris, (unsigned)s_roads->ntris,
             (unsigned)s_bridge->ntris, s_nflags);
}

static int s_bstep, s_breg, s_bgrass;
bool wp_build_step(void) {
    static void (*const PRE[])(void) = {build_begin, build_foliage_textures, build_bark_texture, build_leaf_texture, build_far_texture, build_standalone, build_landmarks, place_landmark_props, scatter_0, scatter_1, scatter_2, scatter_3, scatter_4, scatter_5, scatter_6, settle_props};
    static void (*const POST[])(void) = {log_regions, build_grass_card_tex, log_grass, lay_pools, build_emissive, build_flags, build_tile_tex, build_buoyline, build_prints, wx_build, region_boxes, build_end};
    int npre = ARRAY_LEN(PRE), npost = ARRAY_LEN(POST);
    s_step_t0 = gettime();
    if (s_bstep < npre) {
        s_again = false;
        PRE[s_bstep]();
        if (!s_again) s_bstep++;
        return false;
    }
    if (s_breg < REG * REG) { build_region(s_breg++); return false; }
    // grass cards go region by region after their texture (the second post step)
    if (s_bstep == npre + 2 && s_bgrass < REG * REG) { build_grass_region(s_bgrass++); return false; }
    if (s_bstep < npre + npost) POST[s_bstep++ - npre]();
    return s_bstep >= npre + npost;
}

static int s_bake_i, s_bake_v;
bool wp_bake_step(void) {
    u64 t0 = gettime();
    if (s_bake_i == 0 && s_bake_v == 0) s_light = wsm_light();
    while (s_bake_i < s_nbaked) {
        Baked* b = &s_baked[s_bake_i];
        int n = b->m->nverts, v1 = n < s_bake_v + 96 ? n : s_bake_v + 96;
        bake_range(b, s_bake_v, v1);
        s_bake_v = v1;
        if (v1 >= n) {
            DCFlushRange(b->m->clr, n * 4);
            s_bake_i++;
            s_bake_v = 0;
        }
        if (wr_ms_since(t0) > g_slice_ms) return false;
    }
    s_bake_i = 0;
    return true;
}

void wp_bake_reset(void) { s_bake_i = s_bake_v = 0; }

static void sway_canopies(void) {
    u32 now = gfx_frame_count();
    for (int r = 0; r < REG * REG; r++) {
        Region* rg = &s_reg[r];
        Mesh* m = rg->canopy;
        if (!m || !m->nverts || now - rg->seen > 2) continue;
        float t = g_wt;
        for (int v = 0; v < m->nverts; v++) {
            float w = rg->cw[v], ph = rg->cph[v];
            m->pos[v * 3] = rg->cbase[v * 3] + sinf(t * 1.25f + ph) * w;
            m->pos[v * 3 + 2] = rg->cbase[v * 3 + 2] + cosf(t * 1.05f + ph * 1.3f) * w * 0.7f;
        }
        DCFlushRange(m->pos, m->nverts * 12);
    }
}

void wp_update(void) {
    sway_canopies();
    Mesh* m = s_flag_mesh;
    if (!m || !m->nverts) return;
    for (int f = 0; f < s_nflags; f++) {
        Flag* fl = &s_flags[f];
        float cy = cosf(fl->yaw), sy = sinf(fl->yaw);
        for (int j = 0; j < FLAG_Y; j++)
            for (int i = 0; i < FLAG_X; i++) {
                int v = f * FLAG_X * FLAG_Y + j * FLAG_X + i;
                float u = i / (float)(FLAG_X - 1), w = j / (float)(FLAG_Y - 1);
                // two travelling waves and a ripple that grows toward the free end, plus a little sag
                float ph = u * 5.0f - g_wt * 5.2f + fl->ph + w * 0.7f;
                float wave = sinf(ph) * 0.2f * u + sinf(u * 9 - g_wt * 8.3f + w) * 0.04f * u;
                float lx = u * fl->w * (1 - 0.06f * u * u), ly = -w * fl->h - u * u * 0.12f, lz = wave;
                m->pos[v * 3] = fl->top.x + lx * cy + lz * sy;
                m->pos[v * 3 + 1] = fl->top.y + ly;
                m->pos[v * 3 + 2] = fl->top.z - lx * sy + lz * cy;
                float d = cosf(ph) * 0.2f * 5.0f * u / fl->w;
                V3 n = v3_norm(v3(-d, 0, 1));
                m->nrm[v * 3] = n.x * cy + n.z * sy;
                m->nrm[v * 3 + 1] = 0;
                m->nrm[v * 3 + 2] = -n.x * sy + n.z * cy;
            }
    }
    DCFlushRange(m->pos, m->nverts * 12);
    DCFlushRange(m->nrm, m->nverts * 12);
}

// ---------------------------------------------------------------- draw

static void draw_static(Mesh* m, Mtx id) {
    if (m && m->ntris && wr_visible(m->center, m->radius)) { gfx_draw_unlit(m, id, WHITE); wr_stat(WS_LANDMARKS, m); }
}

// near, far stand-in and a bare silhouette beyond XFAR
static void draw_lod3(Mesh* near, Mesh* far, Mesh* xfar, float d, Mtx id) {
    if (!near || !near->ntris || !wr_visible(near->center, near->radius)) return;
    float dist = wr_dist(near->center) - near->radius, k = wr_lod();
    Mesh* m = dist > XFAR * k && xfar && xfar->ntris ? xfar : dist > d * k ? far : near;
    gfx_draw_unlit(m, id, WHITE);
    wr_stat(WS_LANDMARKS, m);
}

void wp_draw(void) {
    Mtx id;
    mtx_identity(id);
    GXColor core = color_lerp(rgb(236, 232, 214), color_scale(g_wp.lamp_col, 1.1f), g_wp.lamps);
    for (int i = 0; i < REG * REG; i++) {
        Region* rg = &s_reg[i];
        if (wr_box_visible(&rg->box)) {
            float rd = wr_box_dist(&rg->box), lk = wr_lod();
            bool far = rd > 22 * lk;
            bool xfar = rd > (wr_detail() >= 1 ? 60 : 90) * lk;
            Mesh* pm = !far ? rg->big : xfar ? rg->xfar : rg->far;
            if (pm->ntris) {
                gfx_draw_unlit(pm, id, WHITE);
                wr_stat(far ? WS_PROPS_FAR : WS_PROPS, pm);
            }
            Mesh* woods = far ? rg->trees : rg->firs;
            if (woods->ntris) {
                gfx_alpha_cutout(true);
                gfx_cull(GX_CULL_NONE);
                gfx_draw_tex(woods, id, &s_tex_far, WHITE, false);
                gfx_cull(GX_CULL_BACK);
                gfx_alpha_cutout(false);
                wr_stat(far ? WS_PROPS_FAR : WS_PROPS, woods);
            }
            for (int k = 0; k < 2 && !xfar; k++)
                if ((!k || !far) && rg->core[k]->ntris) {
                    gfx_draw_unlit(rg->core[k], id, core);
                    wr_stat(WS_EMISSIVE, rg->core[k]);
                }
            Mesh* rk = far ? rg->rocks_far : rg->rocks;
            if (!xfar && rk->ntris) {
                gfx_draw_tex(rk, id, wt_boulder_tex(), WHITE, false);
                wr_stat(far ? WS_PROPS_FAR : WS_PROPS, rk);
            }
            if (!far && rg->trunks->ntris) {
                gfx_draw_tex(rg->trunks, id, &s_tex_bark, WHITE, false);
                wr_stat(WS_PROPS, rg->trunks);
            }
            Mesh* c = rg->canopy;
            if (!far && c && c->ntris) {
                rg->seen = gfx_frame_count();
                gfx_alpha_cutout(true);
                gfx_cull(GX_CULL_NONE);
                gfx_draw_tex(c, id, &s_tex_leaf, WHITE, false);
                gfx_cull(GX_CULL_BACK);
                gfx_alpha_cutout(false);
                wr_stat(WS_CROWNS, c);
            }
        }
        Mesh* m = rg->small;
        if (m->ntris && wr_detail() < 2 && wr_box_dist(&rg->sbox) < 44 * wr_lod() && wr_box_visible(&rg->sbox)) {
            gfx_cull(GX_CULL_NONE);
            gfx_draw_unlit(m, id, WHITE);
            gfx_cull(GX_CULL_BACK);
            wr_stat(WS_SMALL, m);
        }
    }
    for (int i = 0; i < s_nbld; i++) {
        Mesh* nm = s_bld[i];
        if (!nm || !nm->ntris || !wr_box_visible(&s_bld_box[i])) continue;
        float bd = wr_box_dist(&s_bld_box[i]);
        if (bd > BLD_NEAR * wr_lod()) {
            Mesh* fm = bd > XFAR * wr_lod() ? s_bld_xfar[i] : s_bld_far[i];
            gfx_draw_unlit(fm, id, WHITE);
            wr_stat(WS_LANDMARKS, fm);
            continue;
        }
        gfx_draw_unlit(nm, id, WHITE);
        wr_stat(WS_LANDMARKS, nm);
        Mesh* r = s_bld_roof[i];
        if (!r || !r->ntris) continue;
        // baked vertex color x tile texture (mid grey = neutral)
        wr_load_model(id);
        wr_bind(r, r->pos, r->clr);
        GX_SetNumChans(1);
        GX_SetChanCtrl(GX_COLOR0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
        GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
        GX_SetNumTexGens(1);
        GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
        tex_bind(&s_tex_tiles, GX_TEXMAP0);
        GX_SetNumTevStages(1);
        GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
        GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
        GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_RASC, GX_CC_TEXC, GX_CC_ZERO);
        GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
        GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
        GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        GX_CallDispList(r->dl, r->dl_size);
        wr_count_tris(r->ntris);
        wr_stat(WS_LANDMARKS, r);
    }
    if (s_prints->ntris && wr_visible(s_prints->center, s_prints->radius) && wr_dist(s_prints->center) < 45) {
        gfx_blend(BLEND_ALPHA);
        gfx_depth(true, false);
        gfx_draw_tex(s_prints, id, &g_tex_dot, WHITE, false);
        gfx_depth(true, true);
        gfx_blend(BLEND_OFF);
    }
    wx_draw();
    if (s_buoyline->ntris && wr_visible(s_buoyline->center, s_buoyline->radius + 1) && wr_dist(s_buoyline->center) < 90 * wr_lod()) {
        Mtx bm;
        mtx_trs(bm, v3(0, sinf(g_wt * 1.4f) * 0.05f, 0), 0, v3(1, 1, 1));
        gfx_draw(s_buoyline, bm, WHITE);
    }
    draw_wake_boat();
    draw_lod3(s_hotel, s_hotel_far, s_hotel_xfar, 32, id);
    draw_lod3(s_marina, s_marina_far, s_marina_xfar, 40, id);
    if (wr_visible(s_court->center, s_court->radius) && wr_dist(s_court->center) < 90) draw_static(s_court, id);
    if (wr_visible(s_roads->center, s_roads->radius) && wr_dist(s_roads->center) - s_roads->radius < 60) draw_static(s_roads, id);
    draw_lod3(s_lighthouse, s_lighthouse_far, s_lighthouse_xfar, 45, id);
    draw_lod3(s_bridge, s_bridge_far, s_bridge_xfar, 18, id);
    draw_lod3(s_pier, s_pier_far, s_pier_xfar, 45, id);
    if (wr_visible(s_arch->center, s_arch->radius)) {
        Mesh* am = wr_dist(s_arch->center) > 60 * wr_lod() ? s_arch_far : s_arch;
        gfx_draw_tex(am, id, wt_boulder_tex(), WHITE, false);
        wr_stat(WS_LANDMARKS, am);
    }
    // grass cards: crisp alpha-tested blades, only close to the camera
    gfx_alpha_cutout(true);
    gfx_cull(GX_CULL_NONE);
    for (int i = 0; i < REG * REG; i++) {
        Mesh* m = s_reg[i].grass;
        const WBox* gb = &s_reg[i].gbox;
        if (!m || !m->ntris || wr_detail() >= 2 || wr_box_dist(gb) > 24 * wr_lod() || !wr_box_visible(gb)) continue;
        gfx_draw_tex(m, id, &s_tex_grass_card, WHITE, false);
        wr_stat(WS_SMALL, m);
    }
    gfx_cull(GX_CULL_BACK);
    gfx_alpha_cutout(false);
    gfx_cull(GX_CULL_NONE);
    if (s_nflags) gfx_draw(s_flag_mesh, id, WHITE);
    gfx_cull(GX_CULL_BACK);
    // moored sailboat beside the pier, a rowboat pulled up on the beach
    V3 e = g_spot[SPOT_PIER_END];
    V3 bp = v3(e.x - 3.0f, 0.06f + ws_wave(e.x - 3, e.z - 9) * 0.7f, e.z - 9.0f);
    // seen from the end deck the hull is under the edge, and only a bare mast would stand there
    V3 eye = wr_eye();
    bool on_deck = fabsf(eye.x - e.x) < 7 && fabsf(eye.z - e.z) < 6 && eye.y < e.y + 1.6f;
    if (!on_deck && wr_visible(bp, 7) && wr_dist(bp) < 90 * wr_lod()) {
        Mtx m;
        mtx_trs_euler(m, bp, v3(sinf(g_wt * 1.1f) * 0.035f, PI_F * 0.5f + 0.1f, sinf(g_wt * 0.9f + 1) * 0.05f), v3(1, 1, 1));
        gfx_draw(s_sailboat, m, WHITE);
    }
    // marina berths
    static const float BERTHS[][4] = {{-31.6f, 38.0f, 0.12f, 0}, {-24.4f, 39.5f, -0.1f, 1}, {-31.8f, 43.5f, 0.05f, 2}, {-24.2f, 45.0f, 0.1f, 0}};
    for (int i = 0; i < ARRAY_LEN(BERTHS); i++) {
        V3 p = v3(BERTHS[i][0], 0.05f + ws_wave(BERTHS[i][0], BERTHS[i][1]) * 0.5f, BERTHS[i][1]);
        if (!wr_visible(p, 7) || wr_dist(p) > 80 * wr_lod()) continue;
        Mtx m;
        float yaw = (p.x < -28 ? -PI_F * 0.5f : PI_F * 0.5f) + BERTHS[i][2];
        mtx_trs_euler(m, p, v3(sinf(g_wt * 1.2f + i) * 0.03f, yaw, sinf(g_wt * 0.9f + i * 2) * 0.04f), v3(0.9f, 0.9f, 0.9f));
        Mesh* b = BERTHS[i][3] == 0 ? s_sailboat : BERTHS[i][3] == 1 ? s_motorboat : s_rowboat;
        gfx_draw(b, m, WHITE);
    }
    V3 rb = ROWBOAT;
    rb.y = world_island_height(rb.x, rb.z) - 0.05f;
    if (wr_visible(rb, 2) && wr_dist(rb) < 50 * wr_lod()) {
        Mtx m;
        mtx_trs_euler(m, rb, v3(0.03f, 1.2f, 0.1f), v3(1, 1, 1));
        gfx_draw(s_rowboat, m, WHITE);
    }
    // palm crowns sway individually, with a cheaper crown in the distance
    gfx_cull(GX_CULL_NONE);
    gfx_alpha_cutout(true);
    for (int i = 0; i < s_ncrowns; i++) {
        Crown* c = &s_crowns[i];
        if (!wr_visible(c->top, 3.8f * c->s)) continue;
        float sw = sinf(g_wt * 1.1f + c->ph) * 0.04f + sinf(g_wt * 2.3f + c->ph * 1.7f) * 0.012f;
        Mtx m;
        mtx_trs_euler(m, c->top, v3(sw, c->yaw, sw * 0.7f - 0.05f), v3(c->s, c->s, c->s));
        float cd = wr_dist(c->top);
        Mesh* cm = cd < 24 * wr_lod() ? s_palm_crown[c->v] : cd < XFAR * wr_lod() ? s_palm_crown_far : s_palm_crown_xfar;
        gfx_draw_tex(cm, m, &s_tex_frond, foliage_tint(c->ref), false);
        wr_stat(WS_CROWNS, cm);
    }
    gfx_alpha_cutout(false);
    gfx_cull(GX_CULL_BACK);
    // window and lantern glass: a near building shows its own, far ones carry dark panes by day and lit ones at night
    for (int i = 0; i <= s_nbld; i++) {
        const Mesh* g = s_glass[i];
        if (!g->ntris || !wr_visible(g->center, g->radius)) continue;
        if (g_wp.lamps <= 0.1f && (i < s_nbld ? wr_box_dist(&s_bld_box[i]) > BLD_NEAR * wr_lod() : wr_dist(s_hotel->center) - s_hotel->radius > 32 * wr_lod())) continue;
        gfx_draw_unlit(g, id, g_wp.window_col);
        wr_stat(WS_EMISSIVE, g);
    }
    GXColor lh = color_lerp(rgb(200, 214, 220), rgb(255, 236, 180), saturate(g_wp.lamps * 1.3f));
    if (wr_visible(s_lh_lamp->center, s_lh_lamp->radius)) gfx_draw_unlit(s_lh_lamp, id, lh);
}

void wp_draw_night(void) {
    if (g_wp.lamps <= 0.05f) return;
    wr_additive_begin();
    float k = g_wp.lamps;
    for (int i = 0; i < s_nlamps; i++) {
        V3 p = s_lamps[i];
        if (!wr_visible(p, 6)) continue;
        GXColor c = g_wp.lamp_col;
        // just behind the lantern, so its halo never covers one of the bars
        p = v3_add(p, v3_scale(v3_norm(v3_sub(p, wr_eye())), 0.2f));
        if (s_lamp_small[i]) {
            if (wr_dist(p) > 50 * wr_lod() || wr_detail() >= 2) continue;
            gfx_billboard(p, 0.9f, 0.9f, 0, with_alpha(c, 0.55f * k), NULL);
            wr_ground_glow(s_lamp_pool[i], pool_r(i), with_alpha(c, 0.28f * k));
            continue;
        }
        gfx_billboard(p, 2.0f, 2.0f, 0, with_alpha(c, 0.5f * k), NULL);
        gfx_billboard(p, 0.6f, 0.6f, 0, with_alpha(rgb(255, 240, 214), 0.75f * k), NULL);
        wr_ground_glow(s_lamp_pool[i], pool_r(i), with_alpha(c, 0.3f * k));
    }
    gfx_billboard(s_lh_lamp_pos, 5, 5, 0, with_alpha(rgb(255, 236, 180), 0.55f * k), NULL);
    // the beam only sweeps once it is properly dusk
    float bk = smoothstep(0.6f, 1.0f, k);
    if (bk > 0.01f) {
        Mtx m;
        mtx_trs(m, s_lh_lamp_pos, g_wt * 0.6f, v3(1, 1, 1));
        gfx_cull(GX_CULL_NONE);
        gfx_draw_unlit(s_beam, m, with_alpha(rgb(255, 242, 210), bk * 0.45f));
        gfx_cull(GX_CULL_BACK);
    }
    wr_additive_end();
}

int wp_props_in_circle(float x, float z, float r) {
    int n = 0;
    for (int i = 0; i < s_nprops; i++) {
        float dx = s_props[i].x - x, dz = s_props[i].z - z;
        if (dx * dx + dz * dz < r * r) n++;
    }
    return n;
}

int wp_props_near(float x, float z, float r, V3* out, int max) {
    int n = 0;
    for (int i = 0; i < s_nprops && n < max; i++) {
        float dx = s_props[i].x - x, dz = s_props[i].z - z;
        if (dx * dx + dz * dz < r * r) out[n++] = v3(s_props[i].x, 0, s_props[i].z);
    }
    return n;
}

void wp_solids(void) {
    for (int i = 0; i < s_nprops; i++) {
        const Prop* p = &s_props[i];
        float s = p->s;
        V3 at = v3(p->x, p->y, p->z);
        if (p->kind == P_STACK) wo_tube(v3_add(at, v3(0, -s, 0)), v3_add(at, v3(0, 1.1f * s, 0)), 0.9f * s, 0.75f * s, 1);
        else if (p->kind == P_ROCK && s > 1.6f) wo_tube(v3_add(at, v3(0, -2 * s, 0)), at, 0.8f * s, 0.8f * s, 1);
    }
}

int wp_casters(WCaster* o, int max) {
    int n = 0;
#define ELL(x_, y_, z_, r_, ry_, op_, s_) do { if (n < max) o[n++] = (WCaster){v3(x_, y_, z_), r_, ry_, 0, 0, 0, 0, 0, op_, WC_ELLIPSOID, s_}; } while (0)
#define CYL(x_, z_, r_, y0_, y1_, op_, s_) do { if (n < max) o[n++] = (WCaster){v3(x_, 0, z_), r_, 0, y0_, y1_, 0, 0, 0, op_, WC_CYLINDER, s_}; } while (0)
#define BOX(x_, z_, hx_, hz_, yaw_, y0_, y1_, op_, s_) do { if (n < max) o[n++] = (WCaster){v3(x_, 0, z_), 0, 0, y0_, y1_, hx_, hz_, yaw_, op_, WC_BOX, s_}; } while (0)
    for (int i = 0; i < s_ncrowns; i++) {
        Crown* c = &s_crowns[i];
        ELL(c->top.x, c->top.y - 0.45f, c->top.z, 2.3f * c->s, 0.9f * c->s, 0.72f, (u16)c->ref);
    }
    for (int i = 0; i < s_nprops; i++) {
        Prop* p = &s_props[i];
        float s = p->s, y = p->y;
        u16 st = p->site;
        switch (p->kind) {
            case P_PALM: {
                // the trunk, stood halfway toward where the crown leans
                const Crown* c = NULL;
                for (int k = 0; k < s_ncrowns && !c; k++) if (s_crowns[k].ref == st) c = &s_crowns[k];
                float tx = c ? (p->x + c->top.x) * 0.5f : p->x, tz = c ? (p->z + c->top.z) * 0.5f : p->z, ty = c ? c->top.y : y + 6 * s;
                CYL(tx, tz, 0.2f * s, y - 0.3f, ty - 0.4f, 0.95f, st);
                break;
            }
            case P_BUSH: ELL(p->x, y + 0.5f * s, p->z, 0.8f * s, 0.6f * s, 0.85f, st); break;
            case P_ROCK: if (s > 0.6f) ELL(p->x, y + 0.2f * s, p->z, 0.75f * s, 0.55f * s, 1.0f, st); break;
            case P_STACK: CYL(p->x, p->z, 0.9f * s, -3, y + 1.9f * s, 1.0f, st); break;
            case P_PALAPA:
                ELL(p->x, y + 2.25f, p->z, 1.75f, 0.5f, 0.92f, st);
                CYL(p->x, p->z, 0.1f, y, y + 2.2f, 1.0f, st);
                break;
            case P_PINE:
                ELL(p->x, y + 2.5f * s, p->z, 1.15f * s, 2.0f * s, 0.85f, st);
                CYL(p->x, p->z, 0.14f * s, y, y + 1.0f * s, 1.0f, st);
                break;
            case P_TREE:
                ELL(p->x, y + 2.8f * s, p->z, 1.6f * s, 1.3f * s, 0.8f, st);
                CYL(p->x, p->z, 0.2f * s, y, y + 2.2f * s, 1.0f, st);
                break;
            case P_CAFE:
                ELL(p->x, y + 2.1f, p->z, 1.1f, 0.3f, 0.9f, st);
                CYL(p->x, p->z, 0.05f, y, y + 2.1f, 1.0f, st);
                break;
            case P_UMBRELLA:
                ELL(p->x + 0.15f, y + 2.05f, p->z + 0.1f, 1.25f, 0.3f, 0.9f, st);
                CYL(p->x, p->z, 0.05f, y, y + 2.2f, 1.0f, st);
                break;
            case P_LAMP:
                CYL(p->x, p->z, 0.08f, y, y + 2.6f, 1.0f, st);
                ELL(p->x, y + 2.8f, p->z, 0.18f, 0.25f, 1.0f, st);
                break;
            case P_FLAGPOLE: CYL(p->x, p->z, 0.06f, y, y + p->p0, 1.0f, st); break;
            case P_WINDSOCK: CYL(p->x, p->z, 0.05f, y, y + 3.0f, 1.0f, st); break;
            case P_VIEWER: CYL(p->x, p->z, 0.18f, y, y + 1.3f, 1.0f, st); break;
            case P_BOLLARD: CYL(p->x, p->z, 0.15f, y, y + 0.5f, 1.0f, st); break;
            case P_BARREL: CYL(p->x, p->z, 0.3f, y, y + 0.9f, 1.0f, st); break;
            case P_CRATE: BOX(p->x, p->z, 0.45f * s, 0.45f * s, p->yaw, y, y + 0.9f * s, 1.0f, st); break;
            case P_BENCH: BOX(p->x, p->z, 0.8f, 0.25f, p->yaw, y + 0.4f, y + 0.85f, 0.75f, st); break;
            case P_LOUNGER: BOX(p->x, p->z, 0.3f, 0.75f, p->yaw, y + 0.1f, y + 0.5f, 0.9f, st); break;
            case P_LIFEGUARD:
                BOX(p->x, p->z, 0.7f, 0.7f, p->yaw, y + 2.0f, y + 3.2f, 0.9f, st);
                ELL(p->x, y + 3.8f, p->z, 1.2f, 0.3f, 0.9f, st);
                break;
            default: break;
        }
    }
    V3 l = g_spot[SPOT_LIGHTHOUSE];
    CYL(l.x, l.z, 1.9f, l.y - 1, l.y + 14.5f, 1.0f, s_lh_site);
    BOX(-46.0f, 30.0f, 6.0f, 3.4f, PI_F * 0.5f, 2.0f, 3.1f + 11.0f, 1.0f, s_hotel_site);
    // pier deck and end platform throw their shadow on the sand and the shallows beneath
    {
        V3 s0 = g_pier_start, e = g_spot[SPOT_PIER_END];
        float x1 = e.x - PIER_END_X * 0.5f;
        BOX((s0.x + x1) * 0.5f, s0.z, (x1 - s0.x) * 0.5f, PIER_W * 0.5f, 0, PIER_Y - 0.2f, PIER_Y, 1.0f, s_pier_site);
        BOX(e.x, e.z, PIER_END_X * 0.5f, PIER_END_Z * 0.5f, 0, PIER_Y - 0.2f, PIER_Y, 1.0f, s_pier_site);
    }
    n += wb_town_casters(o + n, max - n, s_bld_site);
#undef ELL
#undef CYL
#undef BOX
    return n;
}
