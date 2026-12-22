// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// harbor havoc materials: mip-mapped procedural detail maps and the textured toon draw
#include "skiff.h"

V3 g_key_to, g_glint_to;
GXColor g_key_col, g_key_amb;

void key_light_init(void) {
    V3 dir;
    GXColor col, amb;
    gfx_sun_get(&dir, &col, &amb);
    V3 h = v3_norm(v3(-dir.x, 0, -dir.z));
    // same bearing as the sun, raised to 24 degrees; the ambient lifted a touch toward the sky
    g_key_to = v3_norm(v3(h.x * 0.914f, 0.407f, h.z * 0.914f));
    g_glint_to = v3_norm(v3(h.x, 0.12f, h.z));
    g_key_col = color_lerp(col, rgb(255, 226, 196), 0.25f);
    g_key_amb = color_lerp(amb, rgb(90, 70, 80), 0.2f);
}

Texture g_tx_coping, g_tx_wood, g_tx_stone, g_tx_water, g_tx_glint, g_tx_foam, g_tx_ring;

float sk_hash(int x, int y) {
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xffffff) / 16777216.0f;
}

// value noise that tiles with period (px, py) lattice cells
float sk_noise(float x, float y, int px, int py) {
    int x0 = (int)floorf(x), y0 = (int)floorf(y);
    float fx = x - x0, fy = y - y0;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    int xa = ((x0 % px) + px) % px, xb = (xa + 1) % px, ya = ((y0 % py) + py) % py, yb = (ya + 1) % py;
    return lerpf(lerpf(sk_hash(xa, ya), sk_hash(xb, ya), fx), lerpf(sk_hash(xa, yb), sk_hash(xb, yb), fx), fy);
}

// tileable cellular noise: distance to the nearest feature point
static float cells(float u, float v, int n) {
    float x = u * n, y = v * n, best = 9;
    int cx = (int)floorf(x), cy = (int)floorf(y);
    for (int j = -1; j <= 1; j++)
        for (int i = -1; i <= 1; i++) {
            int gx = cx + i, gy = cy + j, wx = ((gx % n) + n) % n, wy = ((gy % n) + n) % n;
            float dx = gx + 0.1f + 0.8f * sk_hash(wx * 7 + 3, wy * 13 + 1) - x, dy = gy + 0.1f + 0.8f * sk_hash(wx * 11 + 5, wy * 3 + 9) - y;
            best = minf(best, dx * dx + dy * dy);
        }
    return sqrtf(best);
}

// short bent wave crests at three scales, a touch longer across than along
static float ripple_height(float u, float v) {
    static const float F[3][4] = {{5, 8, 0.60f, 0}, {11, 17, 0.28f, 5.3f}, {23, 34, 0.12f, 2.7f}};
    float wu = u + 0.07f * (sk_noise(u * 3, v * 4, 3, 4) - 0.5f), wv = v + 0.07f * (sk_noise(u * 4 + 3, v * 3, 4, 3) - 0.5f), r = 0;
    for (int k = 0; k < 3; k++) {
        float n = 2 * sk_noise(wu * F[k][0] + F[k][3], wv * F[k][1] + F[k][3], (int)F[k][0], (int)F[k][1]) - 1;
        r += F[k][2] * (1 - n * n);
    }
    return r;
}

enum { TX_WOOD, TX_STONE, TX_WATER, TX_GLINT, TX_FOAM, TX_COPING, TX_RING };

static float texel(int kind, float u, float v, int x, int y) {
    switch (kind) {
        case TX_WOOD: {
            // planks run along u: warped grain, fibres and a dark seam every quarter
            float warp = sk_noise(u * 2, v * 6, 2, 6) * 1.2f + sk_noise(u * 6, v * 12, 6, 12) * 0.3f;
            float ring = 0.5f + 0.5f * sinf((v * 22 + warp) * TAU_F);
            float line = smoothstep(0.75f, 0.98f, ring);
            float fiber = sk_noise(u * 6, v * 96, 6, 96);
            float plank = sk_hash((int)(v * 4), 17) * 0.12f;
            float sv = v * 4 - floorf(v * 4);
            float seam = smoothstep(0.035f, 0.0f, sv) + smoothstep(0.965f, 1.0f, sv);
            float butt = (fabsf(u * 2 - floorf(u * 2) - (sk_hash((int)(v * 4), 3) * 0.8f + 0.1f)) < 0.006f) ? 1 : 0;
            return 0.82f - 0.14f * line - 0.07f * fiber + plank - 0.38f * saturate(seam + butt) + 0.06f * sk_noise(u * 3, v * 3, 3, 3);
        }
        case TX_STONE: {
            // dressed granite in courses of irregular length: tooled faces, pitted grain, rain
            // streaks running down from the cap, and narrow uneven joints
            float rows = 5, rv = v * rows, row = floorf(rv), fv = rv - row;
            int r = (int)row;
            // three or four blocks per course, joints jittered so no two courses line up
            int nb = 3 + (sk_hash(r, 91) > 0.5f);
            float off = sk_hash(r, 7), cu = u * nb + off * nb;
            int bi = (int)floorf(cu);
            float j0 = bi + 0.25f * (sk_hash(r * 13 + ((bi % nb) + nb) % nb, 3) - 0.5f), j1 = bi + 1 + 0.25f * (sk_hash(r * 13 + (((bi + 1) % nb) + nb) % nb, 3) - 0.5f);
            if (cu < j0) bi--, j1 = j0, j0 = bi + 0.25f * (sk_hash(r * 13 + ((bi % nb) + nb) % nb, 3) - 0.5f);
            else if (cu > j1) bi++, j0 = j1, j1 = bi + 1 + 0.25f * (sk_hash(r * 13 + (((bi + 1) % nb) + nb) % nb, 3) - 0.5f);
            float du = fminf(cu - j0, j1 - cu) / nb, dv = fminf(fv, 1 - fv) / rows;
            float jw = 0.006f + 0.004f * sk_noise(u * 40, v * 40, 40, 40);
            float joint = smoothstep(jw + 0.004f, jw, fminf(du, dv));
            int bid = ((bi % nb) + nb) % nb + r * 5;
            float tone = 0.2f * (sk_hash(bid, 5) - 0.5f);
            float grain = sk_noise(u * 24, v * 24, 24, 24) * 0.45f + sk_noise(u * 64, v * 64, 64, 64) * 0.35f + sk_hash(x, y) * 0.2f;
            float bevel = 0.1f * smoothstep(0.02f, 0.004f, fminf(du, dv));
            float streak = 0.14f * smoothstep(0.5f, 0.9f, sk_noise(u * 26, v * 2.5f, 26, 2)) * (0.4f + 0.6f * (1 - v));
            float lichen = 0.08f * smoothstep(0.72f, 0.9f, sk_noise(u * 9 + 3, v * 9, 9, 9));
            return saturate(0.68f + tone + 0.22f * (grain - 0.5f) - bevel - streak - lichen - 0.34f * joint);
        }
        case TX_COPING: {
            // capping slabs, one course deep. the tile covers 6 x 1.44 units, so grain is finer along than across
            float nb = 5, cu = u * nb;
            int bi = (int)floorf(cu);
            float f = cu - bi;
            float jit = 0.12f * (sk_hash(bi % 5, 17) - 0.5f);
            float joint = smoothstep(0.013f, 0.005f, minf(fabsf(f - jit), fabsf(f - 1 - jit)));
            float tone = 0.12f * (sk_hash(bi % 5, 29) - 0.5f);
            float grain = sk_noise(u * 36, v * 9, 36, 9) * 0.35f + sk_noise(u * 110, v * 27, 110, 27) * 0.4f + sk_hash(x, y) * 0.25f;
            float edge = 0.08f * smoothstep(0.09f, 0.01f, minf(v, 1 - v));
            float scuff = 0.07f * smoothstep(0.55f, 0.85f, sk_noise(u * 26, v * 7, 26, 7));
            return saturate(0.76f + tone + 0.22f * (grain - 0.5f) - edge - scuff - 0.3f * joint);
        }
        case TX_WATER: {
            // the ripples' lit and shaded faces around mid grey (x2 modulate keeps the base)
            float e = 1.6f / 128;
            return 0.5f + 0.67f * (ripple_height(u, v) - ripple_height(u + e * 0.35f, v + e));
        }
        case TX_RING: {
            float r = 2 * sqrtf((u - 0.5f) * (u - 0.5f) + (v - 0.5f) * (v - 0.5f));
            return smoothstep(0.80f, 0.85f, r) * (1 - smoothstep(0.93f, 0.98f, r));
        }
        case TX_GLINT: {
            // sparse flat flecks of light, longer across the view than along it
            const int nu = 9, nv = 26;
            float x = u * nu, y = v * nv, best = 0;
            int cx = (int)floorf(x), cy = (int)floorf(y);
            for (int j = -1; j <= 1; j++)
                for (int i = -1; i <= 1; i++) {
                    int gx = cx + i, gy = cy + j, wx = ((gx % nu) + nu) % nu, wy = ((gy % nv) + nv) % nv;
                    if (sk_hash(wx * 5 + 1, wy * 9 + 2) > 0.42f) continue;
                    float dx = (x - gx - 0.2f - 0.6f * sk_hash(wx * 7 + 3, wy * 13 + 1)) / (0.22f + 0.42f * sk_hash(wx + 31, wy + 7));
                    float dy = (y - gy - 0.25f - 0.5f * sk_hash(wx * 11 + 5, wy * 3 + 9)) / (0.2f + 0.16f * sk_hash(wx + 3, wy + 71));
                    best = maxf(best, smoothstep(1.0f, 0.15f, dx * dx + dy * dy) * (0.55f + 0.45f * sk_hash(wx + 77, wy + 5)));
                }
            return best;
        }
        default: {
            // a web with round holes of two sizes, at half scale: the water adds the amount and keeps what passes one half
            float wu = u + 0.035f * (sk_noise(u * 6, v * 6, 6, 6) - 0.5f) + 0.012f * (sk_noise(u * 17, v * 17, 17, 17) - 0.5f);
            float wv = v + 0.035f * (sk_noise(u * 6 + 9, v * 6 + 4, 6, 6) - 0.5f) + 0.012f * (sk_noise(u * 17 + 3, v * 17 + 8, 17, 17) - 0.5f);
            float web = smoothstep(0.22f, 0.70f, cells(wu, wv, 8)) * (0.45f + 0.55f * smoothstep(0.12f, 0.62f, cells(wu + 0.31f, wv + 0.17f, 19)));
            float body = 0.55f + 0.45f * sk_noise(u * 4 + 2, v * 4, 4, 4) + 0.3f * sk_noise(u * 10, v * 10 + 5, 10, 10);
            return 0.5f * (0.16f + 0.84f * saturate(web * body));
        }
    }
}

// i8 detail maps through the engine's mip path, so they stay crisp near and calm far away
static void tex_mips(Texture* t, int w, int h, int kind) {
    static u8 px[128 * 128 * 4];
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            u8 l = (u8)clampf(texel(kind, (x + 0.5f) / w, (y + 0.5f) / h, x, y) * 255.0f + 0.5f, 0, 255);
            u8* q = px + (y * w + x) * 4;
            q[0] = q[1] = q[2] = q[3] = l;
        }
    int levels = 0;
    for (int s = w < h ? w : h; s >= 8; s >>= 1) levels++;
    tex_create_mip(t, w, h, px, GX_TF_I8, true, levels);
}

void sk_tex_build(void) {
    tex_mips(&g_tx_wood, 128, 128, TX_WOOD);
    tex_mips(&g_tx_stone, 128, 128, TX_STONE);
    tex_mips(&g_tx_coping, 256, 64, TX_COPING);
    tex_mips(&g_tx_water, 128, 128, TX_WATER);
    tex_mips(&g_tx_glint, 128, 128, TX_GLINT);
    tex_mips(&g_tx_foam, 128, 128, TX_FOAM);
    tex_mips(&g_tx_ring, 128, 128, TX_RING);
}

void sk_tex_free(void) {
    tex_free(&g_tx_wood);
    tex_free(&g_tx_stone);
    tex_free(&g_tx_coping);
    tex_free(&g_tx_water);
    tex_free(&g_tx_glint);
    tex_free(&g_tx_foam);
    tex_free(&g_tx_ring);
}

// ---------------------------------------------------------------- draws

static void load_model(Mtx model) {
    Mtx view, mv, inv, nrm;
    gfx_view_mtx(view);
    guMtxConcat(view, model, mv);
    GX_LoadPosMtxImm(mv, GX_PNMTX0);
    guMtxInverse(mv, inv);
    guMtxTranspose(inv, nrm);
    GX_LoadNrmMtxImm(nrm, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);
}

static void bind(const Mesh* m) {
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_NRM, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_CLR0, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_TEX0, GX_INDEX16);
    GX_SetArray(GX_VA_POS, m->pos, 12);
    GX_SetArray(GX_VA_NRM, m->nrm, 12);
    GX_SetArray(GX_VA_CLR0, m->clr, 4);
    GX_SetArray(GX_VA_TEX0, m->uv, 8);
}

void sk_draw(const Mesh* m, Mtx model, const Texture* detail, GXColor tint) {
    if (!m || !m->dl_size) return;
    if (!detail || !m->has_uv || gfx_in_shadow_pass()) {
        gfx_draw(m, model, tint);
        return;
    }
    load_model(model);
    bind(m);
    GX_SetNumChans(2);
    GX_SetChanCtrl(GX_COLOR0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_COLOR1, GX_ENABLE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT0, GX_DF_CLAMP, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA1, GX_DISABLE, GX_SRC_REG, GX_SRC_REG, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanMatColor(GX_COLOR1A1, WHITE);
    GX_SetChanAmbColor(GX_COLOR1A1, g_key_amb);
    GX_SetNumTexGens(2);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_SRTG, GX_TG_COLOR1, GX_IDENTITY);
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    tex_bind(&g_tex_ramp, GX_TEXMAP0);
    tex_bind(detail, GX_TEXMAP1);
    GX_SetNumTevStages(3);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_RASC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    // detail map: i8 mid grey is neutral after the x2
    GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP1, GX_COLORNULL);
    GX_SetTevSwapMode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_CPREV, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevKColor(GX_KCOLOR0, tint);
    GX_SetTevKColorSel(GX_TEVSTAGE2, GX_TEV_KCSEL_K0);
    GX_SetTevKAlphaSel(GX_TEVSTAGE2, GX_TEV_KASEL_K0_A);
    GX_SetTevOrder(GX_TEVSTAGE2, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLORNULL);
    GX_SetTevColorIn(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_CPREV, GX_CC_KONST, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_APREV, GX_CA_KONST, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_CallDispList(m->dl, m->dl_size);
    gfx_count(m->ntris, 1);
}

void sk_draw_unlit_tex(const Mesh* m, Mtx model, const Texture* tex, GXColor tint) {
    if (!m || !m->dl_size) return;
    gfx_draw_tex(m, model, tex, tint, false);
}

// ---------------------------------------------------------------- builders

void sk_trs(Mtx out, V3 p, V3 r, V3 s) {
    Mtx ry, rx, rz, t;
    guMtxRotRad(ry, 'y', r.y);
    guMtxRotRad(rx, 'x', r.x);
    guMtxRotRad(rz, 'z', r.z);
    guMtxConcat(ry, rx, t);
    guMtxConcat(t, rz, out);
    for (int i = 0; i < 3; i++) {
        out[i][0] *= s.x;
        out[i][1] *= s.y;
        out[i][2] *= s.z;
    }
    out[0][3] = p.x;
    out[1][3] = p.y;
    out[2][3] = p.z;
}

void sk_quad_out(u16 a, u16 b, u16 c, u16 d, V3 pa, V3 pb, V3 pc, V3 out) {
    V3 n = v3_cross(v3_sub(pb, pa), v3_sub(pc, pa));
    if (v3_dot(n, out) >= 0) mb_quad(a, b, c, d);
    else mb_quad(a, d, c, b);
}

void sk_box(V3 c, V3 size, V3 rot, GXColor col) {
    Mtx m;
    sk_trs(m, c, rot, size);
    mb_box(m, col);
}

// box with planar uvs in world units (uv_scale units per texture repeat)
void sk_box_uv(V3 c, V3 size, V3 rot, GXColor col, float uv_scale) {
    Mtx m;
    sk_trs(m, c, rot, v3(1, 1, 1));
    V3 h = v3_scale(size, 0.5f);
    static const int F[6][3] = {{0, 1, 2}, {0, 1, 2}, {1, 2, 0}, {1, 2, 0}, {2, 0, 1}, {2, 0, 1}};
    for (int f = 0; f < 6; f++) {
        int a = F[f][0], b = F[f][1], n = F[f][2];
        float sgn = (f & 1) ? -1.0f : 1.0f;
        float he[3] = {h.x, h.y, h.z};
        V3 corner[4];
        float uvs[4][2];
        for (int k = 0; k < 4; k++) {
            float p[3];
            float ua = (k == 1 || k == 2) ? 1.0f : -1.0f, ub = (k >= 2) ? 1.0f : -1.0f;
            p[a] = ua * he[a];
            p[b] = ub * he[b];
            p[n] = sgn * he[n];
            corner[k] = mtx_apply(m, v3(p[0], p[1], p[2]));
            // keep grain horizontal on vertical faces: u follows the longer horizontal axis
            float ux = p[a], vy = p[b];
            if (n == 0) ux = p[2], vy = p[1];
            else if (n == 2) ux = p[0], vy = p[1];
            else ux = p[0], vy = p[2];
            uvs[k][0] = ux / uv_scale;
            uvs[k][1] = vy / uv_scale;
        }
        float nv[3] = {0, 0, 0};
        nv[n] = sgn;
        V3 nn = mtx_apply_dir(m, v3(nv[0], nv[1], nv[2]));
        // wind so the face points along its normal
        V3 e1 = v3_sub(corner[1], corner[0]), e2 = v3_sub(corner[2], corner[0]);
        bool ccw = v3_dot(v3_cross(e1, e2), nn) > 0;
        u16 i0 = mb_vert_uv(corner[0], nn, col, uvs[0][0], uvs[0][1]);
        u16 i1 = mb_vert_uv(corner[1], nn, col, uvs[1][0], uvs[1][1]);
        u16 i2 = mb_vert_uv(corner[2], nn, col, uvs[2][0], uvs[2][1]);
        u16 i3 = mb_vert_uv(corner[3], nn, col, uvs[3][0], uvs[3][1]);
        if (ccw) mb_quad(i0, i1, i2, i3);
        else mb_quad(i0, i3, i2, i1);
    }
}

void sk_beam(V3 a, V3 b, float w, float h, GXColor col) {
    V3 d = v3_sub(b, a);
    float len = v3_len(d);
    if (len < 1e-4f) return;
    float yaw = atan2f(d.x, d.z), pitch = -asinf(clampf(d.y / len, -1, 1));
    sk_box_uv(v3_lerp(a, b, 0.5f), v3(w, h, len), v3(pitch, yaw, 0), col, 1.0f);
}

void sk_cyl(V3 base, float r, float h, int seg, GXColor col, bool caps) {
    Mtx m;
    sk_trs(m, base, v3(0, 0, 0), v3(r, h, r));
    mb_cylinder(m, seg, caps, col);
}
