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

Texture g_tx_coping, g_tx_wood, g_tx_stone, g_tx_paint, g_tx_water, g_tx_glint, g_tx_foam;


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

// tileable cellular noise: distance to the nearest and second-nearest feature point
static void cells(float u, float v, int n, float* f1, float* f2) {
    float x = u * n, y = v * n;
    int cx = (int)floorf(x), cy = (int)floorf(y);
    float d1 = 9, d2 = 9;
    for (int j = -1; j <= 1; j++)
        for (int i = -1; i <= 1; i++) {
            int gx = cx + i, gy = cy + j;
            int wx = ((gx % n) + n) % n, wy = ((gy % n) + n) % n;
            float px = gx + 0.15f + 0.7f * sk_hash(wx * 7 + 3, wy * 13 + 1), py = gy + 0.15f + 0.7f * sk_hash(wx * 11 + 5, wy * 3 + 9);
            float d = sqrtf((px - x) * (px - x) + (py - y) * (py - y));
            if (d < d1) {
                d2 = d1;
                d1 = d;
            } else if (d < d2) {
                d2 = d;
            }
        }
    *f1 = d1;
    *f2 = d2;
}

enum { TX_WOOD, TX_STONE, TX_PAINT, TX_WATER, TX_GLINT, TX_FOAM, TX_COPING };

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
            // long capping slabs: one course, joints every slab, worn arrises and scuffed tops
            float nb = 5, cu = u * nb;
            int bi = (int)floorf(cu);
            float f = cu - bi;
            float jit = 0.12f * (sk_hash(bi % 5, 17) - 0.5f);
            float joint = smoothstep(0.016f, 0.006f, fminf(fabsf(f - jit), fabsf(f - 1 - jit)) / nb * 5);
            float tone = 0.12f * (sk_hash(bi % 5, 29) - 0.5f);
            float grain = sk_noise(u * 20, v * 20, 20, 20) * 0.5f + sk_noise(u * 70, v * 70, 70, 70) * 0.3f + sk_hash(x, y) * 0.2f;
            float edge = 0.1f * smoothstep(0.12f, 0.02f, fminf(v, 1 - v));
            float scuff = 0.06f * smoothstep(0.6f, 0.85f, sk_noise(u * 12, v * 4, 12, 4));
            return saturate(0.74f + tone + 0.2f * (grain - 0.5f) - edge - scuff - 0.3f * joint);
        }
        case TX_PAINT: {
            // weathered marine paint: long brush streaks and faint mottling
            float streak = sk_noise(u * 3, v * 40, 3, 40);
            float mott = sk_noise(u * 10, v * 10, 10, 10);
            return 0.86f + 0.06f * (streak - 0.5f) - 0.07f * mott + 0.03f * (sk_hash(x, y) - 0.5f);
        }
        case TX_WATER: {
            // soft crossing ripples around mid grey (x2 modulate keeps the base)
            float a = sk_noise(u * 6, v * 6, 6, 6), b = sk_noise(u * 13 + 3.1f, v * 13, 13, 13), c = sk_noise(u * 26, v * 26 + 1.7f, 26, 26);
            float r = 0.5f * a + 0.33f * b + 0.17f * c;
            r = 0.5f + (r - 0.5f) * 1.5f;
            return 0.5f + 0.1f * (r - 0.5f);
        }
        case TX_GLINT: {
            // sparse sharp highlights: small bright flecks where two noise fields peak together
            float f1, f2;
            cells(u, v, 16, &f1, &f2);
            float fleck = smoothstep(0.16f, 0.04f, f1);
            float n = sk_noise(u * 7, v * 7, 7, 7);
            return saturate(fleck * smoothstep(0.62f, 0.85f, n));
        }
        default: {
            // foam lacework: bright cell walls with holes, broken up by noise
            float f1, f2, g1, g2;
            cells(u, v, 7, &f1, &f2);
            cells(u + 0.37f, v + 0.21f, 15, &g1, &g2);
            float lace = smoothstep(0.22f, 0.02f, f2 - f1) * 0.75f + smoothstep(0.16f, 0.0f, g2 - g1) * 0.45f;
            float body = smoothstep(0.35f, 0.75f, sk_noise(u * 5, v * 5, 5, 5));
            return saturate(lace + body * 0.55f);
        }
    }
}

// i8 detail maps through the engine's mip path, so they stay crisp near and calm far away
static void tex_mips(Texture* t, int n, int kind) {
    static u8 px[128 * 128 * 4];
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            u8 l = (u8)clampf(texel(kind, (x + 0.5f) / n, (y + 0.5f) / n, x, y) * 255.0f + 0.5f, 0, 255);
            u8* q = px + (y * n + x) * 4;
            q[0] = q[1] = q[2] = q[3] = l;
        }
    int levels = 0;
    for (int s = n; s >= 8; s >>= 1) levels++;
    tex_create_mip(t, n, n, px, GX_TF_I8, true, levels);
}

void sk_tex_build(void) {
    tex_mips(&g_tx_wood, 128, TX_WOOD);
    tex_mips(&g_tx_stone, 128, TX_STONE);
    tex_mips(&g_tx_coping, 128, TX_COPING);
    tex_mips(&g_tx_paint, 64, TX_PAINT);
    tex_mips(&g_tx_water, 128, TX_WATER);
    tex_mips(&g_tx_glint, 128, TX_GLINT);
    tex_mips(&g_tx_foam, 128, TX_FOAM);
}

void sk_tex_free(void) {
    tex_free(&g_tx_wood);
    tex_free(&g_tx_stone);
    tex_free(&g_tx_coping);
    tex_free(&g_tx_paint);
    tex_free(&g_tx_water);
    tex_free(&g_tx_glint);
    tex_free(&g_tx_foam);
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
