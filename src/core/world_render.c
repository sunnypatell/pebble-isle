// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// low-level gx helpers for the world: culling, vertex-color hulls, additive passes
#include "world_internal.h"
#include <ogc/lwp_watchdog.h>

#include <malloc.h>
#include <stdlib.h>

static V3 s_eye, s_fwd, s_right, s_up;

int wr_detail(void) { return clampi(world_detail(), 0, 2); }
static float s_ease = 1;
float wr_lod(void) {
    static const float K[3] = {1.0f, 0.6f, 0.4f};
    return K[wr_detail()] * s_ease;
}

// a frame near the console's limit draws every lod distance in a little, and lets it out again slowly
static void ease_lod(void) {
    static u32 frame;
    u32 f = gfx_frame_count(), t = gfx_tris_last_frame();
    if (f == frame) return;
    frame = f;
    u32 hi = wr_detail() < 2 ? 53000 : 49000;      // four small panes turn a corner together
    if (t > hi) s_ease = maxf(s_ease - minf((t - hi) * 1e-5f, 0.05f), 0.5f);
    else if (t < hi - 5000) s_ease = minf(s_ease + 0.002f, 1);
}
static float s_tan_v, s_tan_h, s_zfar;
static V3 s_side[4];                   // inward normals of the view's four sides, all through the eye
static float s_fog_start = 80, s_fog_end = 360;

void wr_begin_view(void) {
    const Camera* c = gfx_current_camera();
    ease_lod();
    s_eye = c->eye;
    s_fwd = v3_norm(v3_sub(c->target, c->eye));
    V3 up0 = (c->up.x == 0 && c->up.y == 0 && c->up.z == 0) ? v3(0, 1, 0) : c->up;
    s_right = v3_norm(v3_cross(s_fwd, up0));
    s_up = v3_cross(s_right, s_fwd);
    s_tan_v = tanf(c->fovy * PI_F / 360.0f);
    s_zfar = c->zfar;
    float vx, vy, vw, vh;
    gfx_viewport_get(&vx, &vy, &vw, &vh);
    float aspect = clampf(vw / maxf(vh, 1.0f), 0.3f, 8.0f);
    s_tan_h = s_tan_v * aspect * 1.04f;
    s_side[0] = v3_add(v3_scale(s_fwd, s_tan_h), s_right);
    s_side[1] = v3_sub(v3_scale(s_fwd, s_tan_h), s_right);
    s_side[2] = v3_add(v3_scale(s_fwd, s_tan_v), s_up);
    s_side[3] = v3_sub(v3_scale(s_fwd, s_tan_v), s_up);
    s_fog_end = minf(g_wp.fog_end, s_zfar * 0.94f);
    s_fog_start = minf(g_wp.fog_start, s_fog_end * 0.55f);
}

bool wr_visible(V3 c, float r) {
    V3 v = v3_sub(c, s_eye);
    float z = v3_dot(v, s_fwd);
    if (z < -r || z > s_zfar + r) return false;
    float x = fabsf(v3_dot(v, s_right)), y = fabsf(v3_dot(v, s_up));
    if (x > z * s_tan_h + r * sqrtf(1 + s_tan_h * s_tan_h)) return false;
    if (y > z * s_tan_v + r * sqrtf(1 + s_tan_v * s_tan_v)) return false;
    return true;
}

void wr_box_add(WBox* b, const Mesh* m, float pad) {
    for (int i = 0; m && i < m->nverts; i++) {
        const f32* p = &m->pos[i * 3];
        b->lo = v3(minf(b->lo.x, p[0] - pad), minf(b->lo.y, p[1] - pad), minf(b->lo.z, p[2] - pad));
        b->hi = v3(maxf(b->hi.x, p[0] + pad), maxf(b->hi.y, p[1] + pad), maxf(b->hi.z, p[2] + pad));
    }
}

bool wr_box_visible(const WBox* b) {
    V3 v = v3_sub(v3_scale(v3_add(b->lo, b->hi), 0.5f), s_eye), h = v3_scale(v3_sub(b->hi, b->lo), 0.5f);
    if (h.x < 0) return false;
#define REACH(n) (h.x * fabsf((n).x) + h.y * fabsf((n).y) + h.z * fabsf((n).z))
    float z = v3_dot(v, s_fwd), rz = REACH(s_fwd);
    if (z < -rz || z > s_zfar + rz) return false;
    for (int k = 0; k < 4; k++) if (v3_dot(v, s_side[k]) < -REACH(s_side[k])) return false;
#undef REACH
    return true;
}

float wr_box_dist(const WBox* b) {
    V3 d = v3(maxf(maxf(b->lo.x - s_eye.x, s_eye.x - b->hi.x), 0), maxf(maxf(b->lo.y - s_eye.y, s_eye.y - b->hi.y), 0),
              maxf(maxf(b->lo.z - s_eye.z, s_eye.z - b->hi.z), 0));
    return v3_len(d);
}

float wr_dist(V3 p) { return v3_dist(p, s_eye); }
V3 wr_eye(void) { return s_eye; }

void wr_fog_apply(GXColor c, float start, float end) { gfx_fog(c, start, end); }
void wr_fog_restore(void) { gfx_fog(g_wp.fog, s_fog_start, s_fog_end); }

void wr_load_model(Mtx model) {
    Mtx view, mv, inv, nrm;
    gfx_view_mtx(view);
    guMtxConcat(view, model, mv);
    GX_LoadPosMtxImm(mv, GX_PNMTX0);
    guMtxInverse(mv, inv);
    guMtxTranspose(inv, nrm);
    GX_LoadNrmMtxImm(nrm, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);
}

void wr_bind(const Mesh* m, const f32* pos, const u8* clr) {
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_NRM, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_CLR0, GX_INDEX16);
    if (m->has_uv) GX_SetVtxDesc(GX_VA_TEX0, GX_INDEX16);
    GX_SetArray(GX_VA_POS, (void*)pos, 12);
    GX_SetArray(GX_VA_NRM, m->nrm, 12);
    GX_SetArray(GX_VA_CLR0, (void*)clr, 4);
    if (m->has_uv) GX_SetArray(GX_VA_TEX0, m->uv, 8);
}

static void tev_vc_konst(GXColor k) {
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(0);
    GX_SetNumTevStages(1);
    GX_SetTevKColor(GX_KCOLOR0, k);
    GX_SetTevKColorSel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    GX_SetTevKAlphaSel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_RASC, GX_CC_KONST, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_RASA, GX_CA_KONST, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

static u32 s_wtris, s_wtris_last, s_wdraws, s_wdraws_last, s_wframe;

static void roll(void) {
    if (gfx_frame_count() == s_wframe) return;
    // a frame with no custom draws leaves the previous totals stale; that is fine for logging
    s_wtris_last = s_wtris; s_wdraws_last = s_wdraws;
    s_wtris = s_wdraws = 0;
    s_wframe = gfx_frame_count();
}

void wr_count_tris(u32 n) {
    roll();
    s_wtris += n;
    s_wdraws++;
    gfx_count(n, 1);
}

u32 wr_tris_last(void) { return gfx_frame_count() != s_wframe ? s_wtris : s_wtris_last; }
u32 wr_draws_last(void) { return gfx_frame_count() != s_wframe ? s_wdraws : s_wdraws_last; }

void wr_draw_unlit_arrays(const Mesh* m, Mtx model, const f32* pos, const u8* clr, GXColor tint) {
    if (!m || !m->dl_size) return;
    wr_load_model(model);
    wr_bind(m, pos, clr);
    tev_vc_konst(tint);
    GX_CallDispList(m->dl, m->dl_size);
    wr_count_tris(m->ntris);
}

void wr_additive_begin(void) {
    gfx_blend(BLEND_ADD);
    gfx_depth(true, false);
    gfx_fog(BLACK, s_fog_start, s_fog_end);
}

void wr_additive_end(void) {
    gfx_blend(BLEND_OFF);
    gfx_depth(true, true);
    wr_fog_restore();
}

static void setup_direct(const Texture* t) {
    Mtx id;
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
    GX_SetNumTexGens(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    tex_bind(t, GX_TEXMAP0);
    GX_SetNumTevStages(1);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_RASC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

void wr_ground_glow(V3 p, float r, GXColor c) {
    Mtx view;
    gfx_view_mtx(view);
    setup_direct(&g_tex_dot);
    V3 q[4] = {{p.x - r, p.y, p.z - r}, {p.x + r, p.y, p.z - r}, {p.x + r, p.y, p.z + r}, {p.x - r, p.y, p.z + r}};
    GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
    for (int k = 0; k < 4; k++) {
        guVector v;
        guVecMultiply(view, &q[k], &v);
        GX_Position3f32(v.x, v.y, v.z);
        GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_TexCoord2f32((k == 1 || k == 2) ? 1 : 0, k >= 2 ? 1 : 0);
    }
    GX_End();
}

// flat textured quad on the ground (or water), e.g. ripples; uses the current blend
void wr_ground_tex(V3 p, float r, GXColor c, const Texture* t) {
    Mtx view;
    gfx_view_mtx(view);
    setup_direct(t);
    V3 q[4] = {{p.x - r, p.y, p.z - r}, {p.x + r, p.y, p.z - r}, {p.x + r, p.y, p.z + r}, {p.x - r, p.y, p.z + r}};
    GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
    for (int k = 0; k < 4; k++) {
        guVector v;
        guVecMultiply(view, &q[k], &v);
        GX_Position3f32(v.x, v.y, v.z);
        GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_TexCoord2f32((k == 1 || k == 2) ? 1 : 0, k >= 2 ? 1 : 0);
    }
    GX_End();
    wr_count_tris(2);
}

// mipmapped textures have power-of-two sides, so wrapping is a mask.
// ia8 texture (rgba input: r = intensity, a = alpha) with an alpha-weighted mip chain so
// cutout foliage keeps its color at a distance; tiled 4x4 per level
void wr_tex_mip_ia8(Texture* t, int w, int h, const u8* rgba, int levels) {
    u32 total = 0;
    for (int l = 0; l < levels; l++) {
        int lw = maxf(w >> l, 1), lh = maxf(h >> l, 1);
        total += ((lw + 3) & ~3) * ((lh + 3) & ~3) * 2;
    }
    t->w = w; t->h = h; t->fmt = GX_TF_IA8; t->size = total;
    t->data = memalign(32, (total + 31) & ~31u);
    memset(t->data, 0, total);
    u8* I = malloc(w * h);
    u8* A = malloc(w * h);
    u8* nI = malloc(w * h);
    u8* nA = malloc(w * h);
    u32 sum = 0, n = 1;
    for (int i = 0; i < w * h; i++) { I[i] = rgba[i * 4]; A[i] = rgba[i * 4 + 3]; if (A[i]) { sum += I[i]; n++; } }
    // clear texels take the mean tone: filtering at a cut edge must not pull in black
    for (int i = 0; i < w * h; i++) if (!A[i]) I[i] = (u8)(sum / n);
    u8* dst = t->data;
    int lw = w, lh = h;
    for (int l = 0; l < levels; l++) {
        int pw = (lw + 3) & ~3, ph = (lh + 3) & ~3;
        for (int by = 0; by < ph; by += 4)
            for (int bx = 0; bx < pw; bx += 4)
                for (int y = 0; y < 4; y++)
                    for (int x = 0; x < 4; x++) {
                        int sx = (bx + x) & (lw - 1), sy = (by + y) & (lh - 1);
                        *dst++ = A[sy * lw + sx];
                        *dst++ = I[sy * lw + sx];
                    }
        int nw = lw > 1 ? lw / 2 : 1, nh = lh > 1 ? lh / 2 : 1;
        for (int y = 0; y < nh; y++)
            for (int x = 0; x < nw; x++) {
                int xs[2] = {x * 2 & (lw - 1), (x * 2 + 1) & (lw - 1)}, ys[2] = {y * 2 & (lh - 1), (y * 2 + 1) & (lh - 1)};
                int sa = 0, si = 0, sw = 0;
                for (int q = 0; q < 4; q++) {
                    int k = ys[q >> 1] * lw + xs[q & 1];
                    sa += A[k];
                    si += I[k] * (A[k] + 1);
                    sw += A[k] + 1;
                }
                nA[y * nw + x] = (u8)(sa / 4);
                nI[y * nw + x] = (u8)(si / sw);
            }
        u8* t1 = I; I = nI; nI = t1;
        u8* t2 = A; A = nA; nA = t2;
        lw = nw; lh = nh;
    }
    free(I); free(A); free(nI); free(nA);
    DCFlushRange(t->data, total);
    GX_InitTexObj(&t->obj, t->data, w, h, GX_TF_IA8, GX_CLAMP, GX_CLAMP, levels > 1 ? GX_TRUE : GX_FALSE);
    if (levels > 1) GX_InitTexObjLOD(&t->obj, GX_LIN_MIP_LIN, GX_LINEAR, 0, levels - 1, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
}

// i8 texture with a box-filtered mip chain, tiled 8x4 per level
void wr_tex_mip_i8_fade(Texture* t, int w, int h, const u8* inten, int levels, float keep) {
    u32 total = 0;
    for (int l = 0; l < levels; l++) {
        int lw = maxf(w >> l, 1), lh = maxf(h >> l, 1);
        total += ((lw + 7) & ~7) * ((lh + 3) & ~3);
    }
    t->w = w; t->h = h; t->fmt = GX_TF_I8; t->size = total;
    t->data = memalign(32, (total + 31) & ~31u);
    memset(t->data, 0, total);
    u8* lvl = malloc(w * h);
    u8* nxt = malloc(w * h);
    memcpy(lvl, inten, w * h);
    u8* dst = t->data;
    int lw = w, lh = h;
    float gain = 1;
    for (int l = 0; l < levels; l++, gain *= keep) {
        int pw = (lw + 7) & ~7, ph = (lh + 3) & ~3;
        for (int by = 0; by < ph; by += 4)
            for (int bx = 0; bx < pw; bx += 8)
                for (int y = 0; y < 4; y++)
                    for (int x = 0; x < 8; x++) {
                        int sx = (bx + x) & (lw - 1), sy = (by + y) & (lh - 1);
                        *dst++ = keep < 1 ? (u8)(127.5f + (lvl[sy * lw + sx] - 127.5f) * gain + 0.5f) : lvl[sy * lw + sx];
                    }
        int nw = lw > 1 ? lw / 2 : 1, nh = lh > 1 ? lh / 2 : 1;
        for (int y = 0; y < nh; y++)
            for (int x = 0; x < nw; x++) {
                int x0 = x * 2 & (lw - 1), x1 = (x * 2 + 1) & (lw - 1), y0 = y * 2 & (lh - 1), y1 = (y * 2 + 1) & (lh - 1);
                nxt[y * nw + x] = (lvl[y0 * lw + x0] + lvl[y0 * lw + x1] + lvl[y1 * lw + x0] + lvl[y1 * lw + x1] + 2) / 4;
            }
        u8* tmp = lvl; lvl = nxt; nxt = tmp;
        lw = nw; lh = nh;
    }
    free(lvl);
    free(nxt);
    DCFlushRange(t->data, total);
    GX_InitTexObj(&t->obj, t->data, w, h, GX_TF_I8, GX_REPEAT, GX_REPEAT, levels > 1 ? GX_TRUE : GX_FALSE);
    if (levels > 1) GX_InitTexObjLOD(&t->obj, GX_LIN_MIP_LIN, GX_LINEAR, 0, levels - 1, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
}

void wr_tex_mip_i8(Texture* t, int w, int h, const u8* inten, int levels) { wr_tex_mip_i8_fade(t, w, h, inten, levels, 1); }

static u32 s_stats[WS_COUNT];
void wr_stat(int cat, const Mesh* m) { if (m) s_stats[cat] += m->ntris; }
void wr_stats_reset(void) { memset(s_stats, 0, sizeof s_stats); }
const u32* wr_stats(void) { return s_stats; }

float wr_ms_since(u64 t) { return ticks_to_microsecs(gettime() - t) / 1000.0f; }

float g_slice_ms = 2.0f;

bool wr_rows(int* next, int n, void (*fn)(int)) {
    u64 t0 = gettime();
    while (*next < n) {
        fn((*next)++);
        if (wr_ms_since(t0) > 2.0f) break;
    }
    if (*next < n) return false;
    *next = 0;
    return true;
}
