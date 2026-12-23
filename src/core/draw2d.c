// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "draw2d.h"
#include "mem.h"
#include "test.h"
#include "gen/font_data.h"

#include <stdarg.h>
#include <stdio.h>

#define MAXP 160
static const Texture* s_bound;
static int s_text_mode = -1;
static bool s_safe_exempt;       // the pointer may go anywhere on screen, its badge with it

bool d2_safe_exempt(bool on) { bool was = s_safe_exempt; s_safe_exempt = on; return was; }

static float fx(void) { return UI_W / 640.0f; }   // ui units per efb pixel, horizontally

static void setup_2d_tev(int text_mode) {
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GX_SetNumTevStages(1);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    if (text_mode < 0) {
        GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
        GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_RASC, GX_CC_ZERO);
    } else {
        // text color is the vertex color; the atlas only supplies coverage
        GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, text_mode ? GX_TEV_SWAP1 : GX_TEV_SWAP0);
        GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_RASC);
    }
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    s_text_mode = text_mode;
}

void d2_begin(void) {
    gfx_post();   // the first switch to 2d marks the end of the 3d scene
    Mtx44 ortho;
    Mtx id;
    guOrtho(ortho, 0, UI_H, 0, UI_W, 0, 1);
    GX_LoadProjectionMtx(ortho, GX_ORTHOGRAPHIC);
    guMtxIdentity(id);
    GX_LoadPosMtxImm(id, GX_PNMTX1);
    GX_SetCurrentMtx(GX_PNMTX1);
    gfx_viewport_full();
    GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
    GX_SetCullMode(GX_CULL_NONE);
    GX_SetFog(GX_FOG_NONE, 0, 1, 0.1f, 1, rgb(0, 0, 0));
    gfx_blend(BLEND_ALPHA);
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    setup_2d_tev(-1);
    s_bound = NULL;
}

static void use_tex(const Texture* t) {
    if (s_text_mode != -1) setup_2d_tev(-1);
    if (s_bound != t) { tex_bind(t, GX_TEXMAP0); s_bound = t; }
}

static inline void v(float x, float y, GXColor c, float u, float vv) {
    GX_Position3f32(x, y, -0.5f);
    GX_Color4u8(c.r, c.g, c.b, c.a);
    GX_TexCoord2f32(u, vv);
}

// convex polygon with per-vertex colors and a feathered rim fading to alpha 0
static void convex(const float* xy, const GXColor* cols, int n, float feather) {
    if (n < 3) return;
    use_tex(&g_tex_white);
    float cx = 0, cy = 0;
    int r = 0, g = 0, b = 0, a = 0;
    for (int i = 0; i < n; i++) {
        cx += xy[i * 2]; cy += xy[i * 2 + 1];
        r += cols[i].r; g += cols[i].g; b += cols[i].b; a += cols[i].a;
    }
    cx /= n; cy /= n;
    GXColor cc = rgba(r / n, g / n, b / n, a / n);
    GX_Begin(GX_TRIANGLEFAN, GX_VTXFMT1, n + 2);
    v(cx, cy, cc, 0.5f, 0.5f);
    for (int i = 0; i <= n; i++) v(xy[(i % n) * 2], xy[(i % n) * 2 + 1], cols[i % n], 0.5f, 0.5f);
    GX_End();
    if (feather <= 0) return;

    static float nx[MAXP], ny[MAXP];
    int first = -1, last = -1;
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        float ex = xy[j * 2] - xy[i * 2], ey = xy[j * 2 + 1] - xy[i * 2 + 1];
        float l = sqrtf(ex * ex + ey * ey);
        nx[i] = ny[i] = 0;
        if (l < 1e-3f) continue;
        float ux = ey / l, uy = -ex / l;
        float mx = (xy[i * 2] + xy[j * 2]) * 0.5f - cx, my = (xy[i * 2 + 1] + xy[j * 2 + 1]) * 0.5f - cy;
        if (ux * mx + uy * my < 0) { ux = -ux; uy = -uy; }
        nx[i] = ux; ny[i] = uy;
        if (first < 0) first = i;
        last = i;
    }
    if (last < 0) return;
    // points that share a spot (a square corner) take the edge before them, so they all miter the same way
    static u8 before[MAXP], after[MAXP];
    for (int i = 0, e = last; i < n; i++) {
        before[i] = (u8)e;
        if (nx[i] != 0 || ny[i] != 0) e = i;
    }
    for (int i = n - 1, e = first; i >= 0; i--) {
        if (nx[i] != 0 || ny[i] != 0) e = i;
        after[i] = (u8)e;
    }
    float kx = feather * fx(), ky = feather;
    GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, (n + 1) * 2);
    for (int k = 0; k <= n; k++) {
        int i = k % n, p = before[i], q = after[i];
        float ax = nx[p] + nx[q], ay = ny[p] + ny[q];
        float l = sqrtf(ax * ax + ay * ay);
        if (l < 1e-5f) { ax = nx[q]; ay = ny[q]; l = 1; }
        ax /= l; ay /= l;
        float d = ax * nx[q] + ay * ny[q];
        float miter = d > 0.35f ? 1.0f / d : 2.8f;
        GXColor o = cols[i]; o.a = 0;
        v(xy[i * 2], xy[i * 2 + 1], cols[i], 0.5f, 0.5f);
        v(xy[i * 2] + ax * kx * miter, xy[i * 2 + 1] + ay * ky * miter, o, 0.5f, 0.5f);
    }
    GX_End();
}

static void convex1(const float* xy, int n, GXColor c, float feather) {
    static GXColor cols[MAXP];
    for (int i = 0; i < n; i++) cols[i] = c;
    convex(xy, cols, n, feather);
}

static int rrect_seg(float r) { return clampi((int)(r * 0.35f) + 2, 2, 9); }

static int rrect_pts_seg(float* xy, float x, float y, float w, float h, float r, int seg) {
    r = clampf(r, 0, minf(w, h) * 0.5f);
    const float cxs[4] = {x + w - r, x + w - r, x + r, x + r};
    const float cys[4] = {y + r, y + h - r, y + h - r, y + r};
    int n = 0;
    for (int c = 0; c < 4; c++)
        for (int i = 0; i <= seg; i++) {
            float a = (c * 0.5f + 0.5f * i / seg) * PI_F - 0.5f * PI_F;   // tr, br, bl, tl
            xy[n * 2] = cxs[c] + cosf(a) * r;
            xy[n * 2 + 1] = cys[c] + sinf(a) * r;
            n++;
        }
    return n;
}

static int rrect_pts(float* xy, float x, float y, float w, float h, float r) {
    return rrect_pts_seg(xy, x, y, w, h, r, rrect_seg(clampf(r, 0, minf(w, h) * 0.5f)));
}

void d2_rect(float x, float y, float w, float h, GXColor c) { d2_rect_grad(x, y, w, h, c, c); }

void d2_rect_grad(float x, float y, float w, float h, GXColor top, GXColor bottom) {
    use_tex(&g_tex_white);
    GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
    v(x, y, top, 0, 0);
    v(x + w, y, top, 1, 0);
    v(x + w, y + h, bottom, 1, 1);
    v(x, y + h, bottom, 0, 1);
    GX_End();
}

void d2_rrect_grad(float x, float y, float w, float h, float r, GXColor top, GXColor bottom) {
    static float xy[MAXP * 2];
    static GXColor cols[MAXP];
    int n = rrect_pts(xy, x, y, w, h, r);
    for (int i = 0; i < n; i++) cols[i] = color_lerp(top, bottom, (xy[i * 2 + 1] - y) / h);
    convex(xy, cols, n, 1.0f);
}

void d2_rrect(float x, float y, float w, float h, float r, GXColor c) { d2_rrect_grad(x, y, w, h, r, c, c); }

void d2_rrect_outline(float x, float y, float w, float h, float r, float t, GXColor c) {
    static float o[MAXP * 2], in[MAXP * 2];
    int seg = rrect_seg(clampf(r, 0, minf(w, h) * 0.5f));
    int n = rrect_pts_seg(o, x, y, w, h, r, seg);
    int m = rrect_pts_seg(in, x + t, y + t, w - 2 * t, h - 2 * t, maxf(r - t, 0.5f), seg);
    if (m != n) { d2_rrect(x, y, w, h, r, c); return; }
    use_tex(&g_tex_white);
    GXColor z = c; z.a = 0;
    float kx = fx();
    // band plus a feather on both sides
    GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, (n + 1) * 2);
    for (int k = 0; k <= n; k++) { int i = k % n; v(o[i * 2], o[i * 2 + 1], c, 0, 0); v(in[i * 2], in[i * 2 + 1], c, 0, 0); }
    GX_End();
    float cx = x + w * 0.5f, cy = y + h * 0.5f;
    for (int side = 0; side < 2; side++) {
        float* p = side ? in : o;
        float s = side ? -1.0f : 1.0f;
        GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, (n + 1) * 2);
        for (int k = 0; k <= n; k++) {
            int i = k % n;
            float dx = p[i * 2] - cx, dy = p[i * 2 + 1] - cy, l = sqrtf(dx * dx + dy * dy) + 1e-4f;
            v(p[i * 2], p[i * 2 + 1], c, 0, 0);
            v(p[i * 2] + s * dx / l * kx, p[i * 2 + 1] + s * dy / l, z, 0, 0);
        }
        GX_End();
    }
}

// soft shadow of a (skewed) rounded rect: a solid core, then one ring that fans round the corners and fades by texture
void d2_skew_shadow(float x, float y, float w, float h, float skew, float r, float blur, GXColor c) {
    if (c.a == 0 || w <= 0 || h <= 0) return;
    enum { ARC = 6 };
    const float full = 0.5f / 32, gone = 31.5f / 32;   // first and last texel of the fade
    float half = minf(blur, minf(w, h)) * 0.5f, slant = sqrtf(1 + skew * skew / (h * h));
    float in = clampf(maxf(r, half), 0, minf(w / slant, h) * 0.5f);
    // the core's corners: tr, br, bl, tl of the outline moved in by the corner radius
    float y0 = y + in, y1 = y + h - in, off = in * slant;
    float s0 = skew * (1 - in / h), s1 = skew * (in / h);
    const float px[4] = {x + w + s0 - off, x + w + s1 - off, x + s1 + off, x + s0 + off}, py[4] = {y0, y1, y1, y0};
    // edge directions, clockwise from the top: up, right, down, left; the sides lean with the skew
    float lean = atan2f(skew, h);
    const float dir[5] = {-0.5f * PI_F, lean, 0.5f * PI_F, PI_F + lean, 1.5f * PI_F};
    float rim[4 * (ARC + 1) + 1][4], ra = in - half, rb = in + half;
    int arc = clampi((int)(blur * 0.25f + r * 0.2f) + 2, 2, ARC), n = 0;
    for (int k = 0; k < 4; k++)
        for (int i = 0; i <= arc; i++, n++) {
            float a = lerpf(dir[k], dir[k + 1], (float)i / arc), ux = cosf(a), uy = sinf(a);
            rim[n][0] = px[k] + ux * ra; rim[n][1] = py[k] + uy * ra;
            rim[n][2] = px[k] + ux * rb; rim[n][3] = py[k] + uy * rb;
        }
    memcpy(rim[n], rim[0], sizeof rim[0]);
    use_tex(&g_tex_fade);
    GX_Begin(GX_TRIANGLEFAN, GX_VTXFMT1, n + 2);
    v(x + (w + skew) * 0.5f, y + h * 0.5f, c, full, 0.5f);
    for (int i = 0; i <= n; i++) v(rim[i][0], rim[i][1], c, full, 0.5f);
    GX_End();
    GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, (n + 1) * 2);
    for (int i = 0; i <= n; i++) {
        v(rim[i][0], rim[i][1], c, full, 0.5f);
        v(rim[i][2], rim[i][3], c, gone, 0.5f);
    }
    GX_End();
}

void d2_shadow(float x, float y, float w, float h, float r, float blur, GXColor c) { d2_skew_shadow(x, y, w, h, 0, r, blur, c); }

static int circle_pts(float* xy, float cx, float cy, float r) {
    int n = clampi((int)(r * 0.6f) + 12, 12, 64);
    for (int i = 0; i < n; i++) {
        float a = TAU_F * i / n;
        xy[i * 2] = cx + sinf(a) * r;
        xy[i * 2 + 1] = cy - cosf(a) * r;
    }
    return n;
}

void d2_circle(float cx, float cy, float r, GXColor c) {
    static float xy[MAXP * 2];
    int n = circle_pts(xy, cx, cy, r);
    convex1(xy, n, c, 1.0f);
}

void d2_circle_grad(float cx, float cy, float r, GXColor inner, GXColor outer) { d2_circle_grad_at(cx, cy, r, cx, cy, inner, outer); }

void d2_circle_grad_at(float cx, float cy, float r, float hx, float hy, GXColor inner, GXColor outer) {
    static float xy[MAXP * 2];
    int n = circle_pts(xy, cx, cy, r);
    use_tex(&g_tex_white);
    GX_Begin(GX_TRIANGLEFAN, GX_VTXFMT1, n + 2);
    v(hx, hy, inner, 0, 0);
    for (int i = 0; i <= n; i++) v(xy[(i % n) * 2], xy[(i % n) * 2 + 1], outer, 0, 0);
    GX_End();
    if (!outer.a) return;
    // the same soft edge every other shape has
    GXColor z = outer; z.a = 0;
    GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, (n + 1) * 2);
    for (int i = 0; i <= n; i++) {
        float x = xy[(i % n) * 2], y = xy[(i % n) * 2 + 1];
        v(x, y, outer, 0, 0);
        v(x + (x - cx) / r * fx(), y + (y - cy) / r, z, 0, 0);
    }
    GX_End();
}

void d2_ring(float cx, float cy, float r, float t, float a0, float a1, GXColor c) {
    if (a1 < a0) { float tmp = a0; a0 = a1; a1 = tmp; }
    int n = clampi((int)((a1 - a0) / TAU_F * (r * 0.6f + 16)) + 2, 2, 96);
    use_tex(&g_tex_white);
    GXColor z = c; z.a = 0;
    float r0 = r - t * 0.5f, r1 = r + t * 0.5f, k = 1.0f;
    float rads[4] = {r0 - k, r0, r1, r1 + k};
    for (int band = 0; band < 3; band++) {
        GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, (n + 1) * 2);
        for (int i = 0; i <= n; i++) {
            float a = a0 + (a1 - a0) * i / n, s = sinf(a), co = -cosf(a);
            for (int e = 0; e < 2; e++) {
                int ri = band + e;
                GXColor col = (ri == 0 || ri == 3) ? z : c;
                float rr = rads[ri];
                v(cx + s * rr, cy + co * rr, col, 0, 0);
            }
        }
        GX_End();
    }
}

void d2_rrect_rot(float cx, float cy, float w, float h, float r, float angle, GXColor c) {
    static float xy[MAXP * 2];
    int n = rrect_pts(xy, -w * 0.5f, -h * 0.5f, w, h, r);
    float co = cosf(angle), s = sinf(angle);
    for (int i = 0; i < n; i++) {
        float x = xy[i * 2], y = xy[i * 2 + 1];
        xy[i * 2] = cx + x * co - y * s;
        xy[i * 2 + 1] = cy + x * s + y * co;
    }
    convex1(xy, n, c, 1.0f);
}

void d2_line(float x0, float y0, float x1, float y1, float w, GXColor c) {
    float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
    if (l < 1e-4f) return;
    float nx = -dy / l * w * 0.5f, ny = dx / l * w * 0.5f;
    float xy[8] = {x0 + nx, y0 + ny, x1 + nx, y1 + ny, x1 - nx, y1 - ny, x0 - nx, y0 - ny};
    convex1(xy, 4, c, 1.0f);
}

void d2_tri(float x0, float y0, float x1, float y1, float x2, float y2, GXColor c) {
    float xy[6] = {x0, y0, x1, y1, x2, y2};
    convex1(xy, 3, c, 1.0f);
}

void d2_poly(const float* xy, int n, GXColor c) { convex1(xy, n > MAXP ? MAXP : n, c, 1.0f); }

void d2_star(float cx, float cy, float r, float angle, GXColor c) {
    float xy[20];
    for (int i = 0; i < 10; i++) {
        float a = angle + TAU_F * i / 10, rr = (i & 1) ? r * 0.48f : r;
        xy[i * 2] = cx + sinf(a) * rr;
        xy[i * 2 + 1] = cy - cosf(a) * rr;
    }
    convex1(xy, 10, c, 1.0f);
}

void d2_image_uv(const Texture* t, float x, float y, float w, float h, float u0, float v0, float u1, float v1, GXColor tint) {
    use_tex(t);
    GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
    v(x, y, tint, u0, v0);
    v(x + w, y, tint, u1, v0);
    v(x + w, y + h, tint, u1, v1);
    v(x, y + h, tint, u0, v1);
    GX_End();
}

void d2_image(const Texture* t, float x, float y, float w, float h, GXColor tint) {
    d2_image_uv(t, x, y, w, h, 0, 0, 1, 1, tint);
}

void d2_image_rot(const Texture* t, float cx, float cy, float w, float h, float angle, GXColor tint) {
    use_tex(t);
    float c = cosf(angle), s = sinf(angle);
    static const float k[4][2] = {{-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, 0.5f}};
    GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
    for (int i = 0; i < 4; i++) {
        float px = k[i][0] * w, py = k[i][1] * h;
        v(cx + px * c - py * s, cy + px * s + py * c, tint, k[i][0] + 0.5f, k[i][1] + 0.5f);
    }
    GX_End();
}

// ---------------------------------------------------------------- text

typedef struct {
    const FontInfo* info;
    const FontGlyph* glyphs;
    const unsigned char* lz;
    u8 fmt;
    GXTexObj obj;
} Font;

static Font s_fonts[FONT_COUNT] = {
    {&g_font_ui_info, g_font_ui_glyphs, g_font_ui_lz, GX_TF_IA8},
    {&g_font_display_info, g_font_display_glyphs, g_font_display_lz, GX_TF_IA8},
};
static Font s_big = {&g_font_big_info, g_font_big_glyphs, g_font_big_lz, GX_TF_I4};
static Font* s_cur = &s_fonts[FONT_UI];

void text_font(FontId f) { s_cur = &s_fonts[f < FONT_COUNT ? f : FONT_UI]; }

// lz4 block format, see tools/gen_font.py
static void unpack(const u8* s, u8* d, const u8* end) {
    for (;;) {
        u32 lits = *s >> 4, run = *s & 15, b;
        s++;
        if (lits == 15) do { b = *s++; lits += b; } while (b == 255);
        memcpy(d, s, lits);
        d += lits; s += lits;
        if (d >= end) return;
        const u8* from = d - (s[0] | s[1] << 8);
        s += 2;
        if (run == 15) do { b = *s++; run += b; } while (b == 255);
        for (run += 4; run; run--) *d++ = *from++;
    }
}

void text_init(void) {
    Font* all[] = {&s_fonts[FONT_UI], &s_fonts[FONT_DISPLAY], &s_big};
    for (int i = 0; i < ARRAY_LEN(all); i++) {
        Font* f = all[i];
        u8* tex = pi_alloc(f->info->bytes, 32, "font");
        unpack(f->lz, tex, tex + f->info->bytes);
        DCFlushRange(tex, f->info->bytes);
        GX_InitTexObj(&f->obj, tex, f->info->tex_w, f->info->tex_h, f->fmt, GX_CLAMP, GX_CLAMP, GX_TRUE);
        GX_InitTexObjLOD(&f->obj, GX_LIN_MIP_LIN, GX_LINEAR, 0, f->info->levels - 1, 0, GX_FALSE, GX_TRUE, GX_ANISO_1);
    }
}

static void font_bind(Font* f) {
    GX_LoadTexObj(&f->obj, GX_TEXMAP0);
    s_bound = NULL;
}

float text_cap_height(float size) { return s_cur->info->cap_height * size / s_cur->info->em; }

// reads one character (ascii, latin-1 byte, or 2-byte utf-8 latin-1) and returns its glyph index
static int next_glyph(const char** sp) {
    const unsigned char* s = (const unsigned char*)*sp;
    int c = *s++;
    if ((c == 0xC2 || c == 0xC3) && (*s & 0xC0) == 0x80) c = ((c & 0x1F) << 6) | (*s++ & 0x3F);
    *sp = (const char*)s;
    if (c >= 32 && c <= 126) return c - 32;
    switch (c) {
        case 0xA9: return 95;   // copyright
        case 0xB7: return 96;   // middle dot
        case 0xB0: return 97;   // degree
        case 0xD7: return 98;   // times
    }
    return '?' - 32;
}

static float line_width(const char* s, float size) {
    float w = 0, k = size / s_cur->info->em;
    while (*s && *s != '\n') w += s_cur->glyphs[next_glyph(&s)].adv * k;
    return w;
}

float text_width(const char* s, float size) {
    float best = 0;
    while (*s) {
        best = maxf(best, line_width(s, size));
        while (*s && *s != '\n') s++;
        if (*s) s++;
    }
    return best;
}

float text_fit(const char* s, float size, float room) {
    float w = text_width(s, size);
    return w > room && w > 0 ? size * room / w : size;
}

static void text_pass(const Font* f, const char* s, float x, float y, float size, int align, GXColor col) {
    const FontInfo* fi = f->info;
    float k = size / fi->em;
    float base = y + fi->cap_height * k * 0.5f;
    float lh = fi->line_height * k * 0.92f;
    const float iw = 1.0f / fi->tex_w, ih = 1.0f / fi->tex_h;
    while (*s) {
        float pen = x - line_width(s, size) * (align * 0.5f);
        while (*s && *s != '\n') {
            const FontGlyph* g = &f->glyphs[next_glyph(&s)];
            if (g->w) {
                float x0 = pen + g->ox * k, y0 = base + g->oy * k;
                GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
                v(x0, y0, col, g->x * iw, g->y * ih);
                v(x0 + g->w * k, y0, col, (g->x + g->w) * iw, g->y * ih);
                v(x0 + g->w * k, y0 + g->h * k, col, (g->x + g->w) * iw, (g->y + g->h) * ih);
                v(x0, y0 + g->h * k, col, g->x * iw, (g->y + g->h) * ih);
                GX_End();
            }
            pen += g->adv * k;
        }
        if (*s == '\n') { s++; base += lh; }
    }
}

// titles, countdowns and the logo come from a larger atlas, the everyday one would be blown up
static Font* fill_font(const char* s, float size) {
    if (s_cur != &s_fonts[FONT_DISPLAY] || size < 44) return s_cur;
    while (*s) {
        if (*s == '\n') s++;
        else if (!s_big.glyphs[next_glyph(&s)].adv) return s_cur;
    }
    return &s_big;
}

void text_draw(const char* s, float x, float y, float size, int align, GXColor fill, GXColor outline) {
    if (!s || !*s) return;
    if (test_active() && fill.a > 48) {
        // a tv crops the edge of the picture: readable text has to stay inside the title-safe area
        float w = text_width(s, size), x0 = align == ALIGN_CENTER ? x - w * 0.5f : align == ALIGN_RIGHT ? x - w : x;
        float h = text_cap_height(size) * 0.5f;
        bool offscreen = x0 + w < 0 || x0 > UI_W || y + h < 0 || y - h > UI_H;   // carousels parked off screen
        if (!s_safe_exempt && !offscreen && (x0 < UI_SAFE_X - 1 || x0 + w > UI_W - UI_SAFE_X + 1 || y - h < UI_SAFE_Y - 1 || y + h > UI_H - UI_SAFE_Y + 1))
            test_unsafe_text(s, x0, y, w);
    }
    if (outline.a) {
        setup_2d_tev(0);
        font_bind(s_cur);
        text_pass(s_cur, s, x, y, size, align, outline);
    }
    Font* f = fill_font(s, size);
    setup_2d_tev(1);
    font_bind(f);
    text_pass(f, s, x, y, size, align, fill);
    setup_2d_tev(-1);
}

void text_in_world(const char* s, Mtx model, float size, int align, GXColor c) {
    if (!s || !*s || gfx_in_shadow_pass()) return;
    Mtx view, mv, page, m;
    gfx_view_mtx(view);
    guMtxConcat(view, model, mv);
    // text runs down its page at z -0.5
    guMtxScale(page, 1, -1, 1);
    page[2][3] = 0.5f;
    guMtxConcat(mv, page, m);
    GX_LoadPosMtxImm(m, GX_PNMTX1);
    GX_SetCurrentMtx(GX_PNMTX1);
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    gfx_cull(GX_CULL_NONE);
    setup_2d_tev(1);
    font_bind(s_cur);
    text_pass(s_cur, s, 0, 0, size, align, c);
    setup_2d_tev(-1);
    gfx_count(2 * (u32)strlen(s), 1);
    gfx_cull(GX_CULL_BACK);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

// parallelogram: the top edge is shifted right by skew (broadcast-style banners and bars)
void d2_skew_rect_grad(float x, float y, float w, float h, float skew, GXColor top, GXColor bottom) {
    float xy[8] = {x + skew, y, x + w + skew, y, x + w, y + h, x, y + h};
    GXColor cols[4] = {top, top, bottom, bottom};
    convex(xy, cols, 4, 1.0f);
}

void d2_skew_rect(float x, float y, float w, float h, float skew, GXColor c) { d2_skew_rect_grad(x, y, w, h, skew, c, c); }

void text_draw_shadowed(const char* s, float x, float y, float size, int align, GXColor fill, GXColor outline) {
    GXColor sh = rgba(10, 20, 50, (u8)(fill.a * 0.35f));
    text_draw(s, x, y + size * 0.07f, size, align, sh, outline.a ? sh : NO_OUTLINE);
    text_draw(s, x, y, size, align, fill, outline);
}

void text_drawf(float x, float y, float size, int align, GXColor fill, GXColor outline, const char* fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    text_draw(buf, x, y, size, align, fill, outline);
}

// ---------------------------------------------------------------- glyphs & pointers

void d2_button_glyph(int glyph, float cx, float cy, float s) { d2_button_glyph_ex(glyph, cx, cy, s, false); }

static float s_glyph_alpha = 1;
float d2_glyph_alpha(float a) { float was = s_glyph_alpha; s_glyph_alpha = saturate(a); return was; }

// a small remote seen from above, turned by ang: d-pad, the big button, two small ones
static void remote_glyph(float cx, float cy, float s, float ang, GXColor rim, GXColor body, GXColor ink, GXColor drop) {
    float h = s, w = s * 0.4f, co = cosf(ang), si = sinf(ang);
    d2_rrect_rot(cx, cy + s * 0.05f, w, h, w * 0.3f, ang, drop);
    d2_rrect_rot(cx, cy, w, h, w * 0.3f, ang, rim);
    d2_rrect_rot(cx, cy, w - s * 0.13f, h - s * 0.13f, w * 0.2f, ang, body);
    // marks along the length, from the end that points away
    #define AT(d) cx + si * (d) * h, cy - co * (d) * h
    d2_rrect_rot(AT(0.27f), s * 0.17f, s * 0.055f, 0, ang, ink);
    d2_rrect_rot(AT(0.27f), s * 0.055f, s * 0.17f, 0, ang, ink);
    d2_circle(AT(0.06f), s * 0.06f, ink);
    d2_circle(AT(-0.2f), s * 0.035f, ink);
    d2_circle(AT(-0.31f), s * 0.035f, ink);
    #undef AT
}

void d2_button_glyph_ex(int glyph, float cx, float cy, float s, bool on_dark) {
    Font* saved = s_cur;
    text_font(FONT_UI);
    float ga = s_glyph_alpha;
    // "dark" is the stroke colour: on a dark backdrop it flips to near-white so line glyphs stay visible
    GXColor ink = rgba(52, 58, 78, (u8)(255 * ga));
    GXColor dark = on_dark ? rgba(236, 240, 248, (u8)(255 * ga)) : ink, light = rgba(250, 250, 252, (u8)(255 * ga)),
            mid = rgba(205, 210, 222, (u8)(255 * ga)), drop = rgba(0, 0, 0, (u8)(60 * ga));
    float r = s * 0.5f;
    switch (glyph) {
        case BTN_GLYPH_A:
        case BTN_GLYPH_1:
        case BTN_GLYPH_2:
        case BTN_GLYPH_PLUS:
        case BTN_GLYPH_MINUS:
        case BTN_GLYPH_HOME: {
            const char* lbl = glyph == BTN_GLYPH_A ? "A" : glyph == BTN_GLYPH_1 ? "1" : glyph == BTN_GLYPH_2 ? "2"
                            : glyph == BTN_GLYPH_PLUS ? "+" : glyph == BTN_GLYPH_MINUS ? "-" : "";
            d2_circle(cx, cy + s * 0.06f, r, drop);
            d2_circle(cx, cy, r, dark);
            d2_circle_grad(cx, cy - r * 0.1f, r * 0.82f, light, mid);
            if (glyph == BTN_GLYPH_HOME) {
                d2_tri(cx - r * 0.45f, cy, cx, cy - r * 0.45f, cx + r * 0.45f, cy, ink);
                d2_rect(cx - r * 0.3f, cy, r * 0.6f, r * 0.38f, ink);
            } else {
                // legends sit on the light button face, so they stay dark on any backdrop
                text_draw(lbl, cx, cy, s * 0.72f, ALIGN_CENTER, ink, NO_OUTLINE);
            }
            break;
        }
        case BTN_GLYPH_B:
            d2_rrect(cx - r * 0.75f, cy - r + s * 0.06f, r * 1.5f, s, r * 0.5f, drop);
            d2_rrect(cx - r * 0.75f, cy - r, r * 1.5f, s, r * 0.5f, dark);
            d2_rrect_grad(cx - r * 0.6f, cy - r * 0.85f, r * 1.2f, s * 0.85f, r * 0.4f, light, mid);
            text_draw("B", cx, cy, s * 0.66f, ALIGN_CENTER, ink, NO_OUTLINE);
            break;
        case BTN_GLYPH_DPAD:
            d2_rrect(cx - r, cy - r * 0.34f, s, r * 0.68f, r * 0.15f, dark);
            d2_rrect(cx - r * 0.34f, cy - r, r * 0.68f, s, r * 0.15f, dark);
            d2_circle(cx, cy, r * 0.16f, mid);
            break;
        case BTN_GLYPH_POINTER:
        case BTN_GLYPH_SHAKE:
        case BTN_GLYPH_TILT: {
            // what the hand does with it is drawn around it in the accent color
            GXColor move = rgba(41, 182, 236, (u8)(255 * ga)), rim = on_dark ? light : ink;
            float th = s * 0.085f;
            if (glyph == BTN_GLYPH_POINTER) {
                // two waves off the tip, toward the screen
                float ang = -0.3f, tx = cx + sinf(ang) * s * 0.2f, ty = cy - cosf(ang) * s * 0.16f;
                remote_glyph(cx + s * 0.05f, cy + s * 0.16f, s * 0.74f, ang, rim, light, ink, drop);
                d2_ring(tx, ty, s * 0.24f, th, ang - 0.62f, ang + 0.62f, move);
                d2_ring(tx, ty, s * 0.4f, th, ang - 0.55f, ang + 0.55f, move);
            } else if (glyph == BTN_GLYPH_SHAKE) {
                remote_glyph(cx, cy, s * 0.86f, 0, rim, light, ink, drop);
                for (int i = -1; i <= 1; i += 2) {
                    d2_ring(cx, cy, s * 0.32f, th, i * PI_F * 0.5f - 0.62f, i * PI_F * 0.5f + 0.62f, move);
                    d2_ring(cx, cy, s * 0.48f, th, i * PI_F * 0.5f - 0.55f, i * PI_F * 0.5f + 0.55f, move);
                }
            } else {
                // it leans one way under an arrow that swings both
                float by = cy + s * 0.5f, r = s * 0.88f, a1 = 0.52f;
                remote_glyph(cx + sinf(0.28f) * s * 0.28f - s * 0.05f, cy + s * 0.16f, s * 0.74f, 0.28f, rim, light, ink, drop);
                d2_ring(cx, by, r, th, -a1 + 0.12f, a1 - 0.12f, move);
                for (int i = -1; i <= 1; i += 2) {
                    float ax = cx + i * sinf(a1) * r, ay = by - cosf(a1) * r, dx = i * cosf(a1), dy = sinf(a1), k = s * 0.16f;
                    d2_tri(ax + dx * k, ay + dy * k, ax - dx * k * 0.5f - dy * k, ay - dy * k * 0.5f + dx * k, ax - dx * k * 0.5f + dy * k, ay - dy * k * 0.5f - dx * k, move);
                }
            }
            break;
        }
    }
    s_cur = saved;
}

void d2_pointer(float x, float y, int player, float press, float alpha) {
    if (alpha <= 0.01f) return;
    float s = 1.0f - 0.15f * saturate(press);
    GXColor col = with_alpha(PLAYER_COLORS[player & 3], alpha), dark = with_alpha(PLAYER_COLORS_DARK[player & 3], alpha);
    GXColor white = with_alpha(WHITE, alpha), shadow = rgba(0, 10, 40, (u8)(70 * alpha));
    // arrow head + tail, tip at (x, y)
    float head[6] = {0, 0, 0, 30, 22, 21};
    float tail[8] = {8, 20, 15, 17, 22, 32, 15, 35};
    for (int pass = 0; pass < 3; pass++) {
        float grow = pass == 2 ? 0.0f : 3.2f;
        float ox = pass == 0 ? 2.0f : 0, oy = pass == 0 ? 4.0f : 0;
        GXColor c = pass == 0 ? shadow : pass == 1 ? white : col;
        float h[6], t[8];
        for (int i = 0; i < 3; i++) {
            float dx = head[i * 2] - 7, dy = head[i * 2 + 1] - 17, l = sqrtf(dx * dx + dy * dy) + 1e-3f;
            h[i * 2] = x + ox + (head[i * 2] + dx / l * grow) * s;
            h[i * 2 + 1] = y + oy + (head[i * 2 + 1] + dy / l * grow) * s;
        }
        for (int i = 0; i < 4; i++) {
            float dx = tail[i * 2] - 15, dy = tail[i * 2 + 1] - 26, l = sqrtf(dx * dx + dy * dy) + 1e-3f;
            t[i * 2] = x + ox + (tail[i * 2] + dx / l * grow) * s;
            t[i * 2 + 1] = y + oy + (tail[i * 2 + 1] + dy / l * grow) * s;
        }
        d2_poly(t, 4, c);
        d2_poly(h, 3, c);
    }
    // glossy highlight and player number badge
    d2_tri(x + 3 * s, y + 7 * s, x + 3 * s, y + 18 * s, x + 10 * s, y + 13 * s, with_alpha(WHITE, alpha * 0.45f));
    float bx = x + 27 * s, by = y + 30 * s;
    d2_circle(bx, by + 1.5f, 9.5f, shadow);
    d2_circle(bx, by, 9.5f, white);
    d2_circle(bx, by, 7.5f, dark);
    char n[2] = {(char)('1' + (player & 3)), 0};
    bool was = d2_safe_exempt(true);
    text_draw(n, bx, by, 15, ALIGN_CENTER, white, NO_OUTLINE);
    d2_safe_exempt(was);
}
