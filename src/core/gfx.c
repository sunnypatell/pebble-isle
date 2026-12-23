// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "gfx.h"
#include "mem.h"
#include "strip.h"
#include "test.h"

#include <malloc.h>
#include <stdlib.h>
#include <stdio.h>

#define FIFO_SIZE (512 * 1024)

GXRModeObj* g_rmode;
float UI_W = 854.0f;
Rng g_rng = {0x1234567u};

const GXColor PLAYER_COLORS[MAX_PLAYERS] = {
    {255, 94, 87, 255}, {64, 156, 255, 255}, {255, 196, 41, 255}, {58, 209, 128, 255}};
const GXColor PLAYER_COLORS_DARK[MAX_PLAYERS] = {
    {176, 44, 52, 255}, {28, 88, 180, 255}, {196, 120, 0, 255}, {20, 130, 76, 255}};

Texture g_tex_white, g_tex_dot, g_tex_ramp, g_tex_fade;

static void* s_xfb[3];
static int s_fb = 1;               // the tv starts on the first one, which is black
static bool s_wide;
static GXColor s_clear = {120, 200, 255, 255};
static u32 s_frames, s_tris, s_tris_last, s_draws, s_draws_last;
static vu32 s_refreshes;

static float s_vp[4];              // current viewport in ui units
static Camera s_cam;
static Mtx s_view;
static Mtx44 s_proj;

static V3 s_sun_dir = {-0.4f, -0.8f, -0.45f};
static GXColor s_sun_col = {255, 255, 255, 255}, s_amb = {90, 90, 90, 255};
static bool s_fog_on;
static GXColor s_fog_col;
static float s_fog_start, s_fog_end;

static float s_gloss;              // highlight strength for the following draws, 0 = off
static Texture s_tex_gloss;
static bool s_shadow_pass;         // drawing a caster's silhouette from the sun's side
static float s_bloom;              // glow strength for the frame, 0 = off
static bool s_post_done;

static void shadow_frame_reset(void);
static void post_init(void);

bool gfx_widescreen(void) { return s_wide; }

// consoles whose tv cannot take a 60 hz signal run the display at 50 hz
int gfx_refresh_hz(void) {
    u32 tv = g_rmode->viTVMode >> 2;
    return (tv == VI_PAL || tv == VI_DEBUG_PAL) ? 50 : 60;
}
u32 gfx_frame_count(void) { return s_frames; }
u32 gfx_refreshes(void) { return s_refreshes; }
u32 gfx_tris_last_frame(void) { return s_tris_last; }
u32 gfx_draws_last_frame(void) { return s_draws_last; }
void gfx_count(u32 tris, u32 draws) { s_tris += tris; s_draws += draws; }
void gfx_clear_color(GXColor c) { s_clear = c; }
const Camera* gfx_current_camera(void) { return &s_cam; }
void gfx_view_mtx(Mtx out) { guMtxCopy(s_view, out); }

// ---------------------------------------------------------------- matrices

void mtx_identity(Mtx m) { guMtxIdentity(m); }

void mtx_mul(Mtx out, Mtx a, Mtx b) { guMtxConcat(a, b, out); }

void mtx_trs(Mtx out, V3 pos, float yaw, V3 scale) {
    float c = cosf(yaw), s = sinf(yaw);
    out[0][0] = c * scale.x;  out[0][1] = 0;        out[0][2] = s * scale.z;  out[0][3] = pos.x;
    out[1][0] = 0;            out[1][1] = scale.y;  out[1][2] = 0;            out[1][3] = pos.y;
    out[2][0] = -s * scale.x; out[2][1] = 0;        out[2][2] = c * scale.z;  out[2][3] = pos.z;
}

static void rot_yxz(Mtx t, V3 rot) {
    Mtx ry, rx, rz;
    guMtxRotRad(ry, 'y', rot.y);
    guMtxRotRad(rx, 'x', rot.x);
    guMtxRotRad(rz, 'z', rot.z);
    guMtxConcat(ry, rx, t);
    guMtxConcat(t, rz, t);
}

// rows scaled: the scale acts along the parent's axes, after the rotation. a lot of tuned art
// relies on exactly this, so it stays; mtx_trs_local is the one that sizes a part along its own axes
void mtx_trs_euler(Mtx out, V3 pos, V3 rot, V3 scale) {
    Mtx t;
    rot_yxz(t, rot);
    for (int c = 0; c < 3; c++) {
        out[0][c] = t[0][c] * scale.x;
        out[1][c] = t[1][c] * scale.y;
        out[2][c] = t[2][c] * scale.z;
    }
    out[0][3] = pos.x; out[1][3] = pos.y; out[2][3] = pos.z;
}

void mtx_trs_local(Mtx out, V3 pos, V3 rot, V3 scale) {
    Mtx t;
    rot_yxz(t, rot);
    for (int r = 0; r < 3; r++) {
        out[r][0] = t[r][0] * scale.x;
        out[r][1] = t[r][1] * scale.y;
        out[r][2] = t[r][2] * scale.z;
    }
    out[0][3] = pos.x; out[1][3] = pos.y; out[2][3] = pos.z;
}

V3 mtx_apply(Mtx m, V3 p) {
    return v3(m[0][0] * p.x + m[0][1] * p.y + m[0][2] * p.z + m[0][3],
              m[1][0] * p.x + m[1][1] * p.y + m[1][2] * p.z + m[1][3],
              m[2][0] * p.x + m[2][1] * p.y + m[2][2] * p.z + m[2][3]);
}

V3 mtx_apply_dir(Mtx m, V3 d) {
    return v3(m[0][0] * d.x + m[0][1] * d.y + m[0][2] * d.z,
              m[1][0] * d.x + m[1][1] * d.y + m[1][2] * d.z,
              m[2][0] * d.x + m[2][1] * d.y + m[2][2] * d.z);
}

// ---------------------------------------------------------------- textures

static void* alloc32(u32 size) { return pi_alloc(size, 32, "gpu buffer"); }

static u32 tex_bytes(int w, int h, u8 fmt) {
    switch (fmt) {
        case GX_TF_RGBA8: return w * h * 4;
        case GX_TF_I8: return w * h;
        default: return w * h * 2;
    }
}

// converts linear rgba into the gx tiled layout
static void encode_level(u8* dst, int w, int h, u8 fmt, const u8* rgba);

static void tex_encode(Texture* t, const u8* rgba) {
    encode_level(t->data, t->w, t->h, t->fmt, rgba);
    DCFlushRange(t->data, t->size);
}

// converts linear rgba into the gx tiled layout at dst
static void encode_level(u8* dst, int w, int h, u8 fmt, const u8* rgba) {
    if (fmt == GX_TF_RGBA8) {
        for (int by = 0; by < h; by += 4)
            for (int bx = 0; bx < w; bx += 4) {
                u8* ar = dst; u8* gb = dst + 32;
                for (int y = 0; y < 4; y++)
                    for (int x = 0; x < 4; x++) {
                        const u8* s = rgba + ((by + y) * w + (bx + x)) * 4;
                        *ar++ = s[3]; *ar++ = s[0];
                        *gb++ = s[1]; *gb++ = s[2];
                    }
                dst += 64;
            }
    } else if (fmt == GX_TF_I8) {
        for (int by = 0; by < h; by += 4)
            for (int bx = 0; bx < w; bx += 8)
                for (int y = 0; y < 4; y++)
                    for (int x = 0; x < 8; x++) {
                        const u8* s = rgba + ((by + y) * w + (bx + x)) * 4;
                        *dst++ = s[3];
                    }
    } else {
        for (int by = 0; by < h; by += 4)
            for (int bx = 0; bx < w; bx += 4)
                for (int y = 0; y < 4; y++)
                    for (int x = 0; x < 4; x++) {
                        const u8* s = rgba + ((by + y) * w + (bx + x)) * 4;
                        u16 v;
                        if (fmt == GX_TF_IA8) {
                            v = (s[3] << 8) | s[0];
                        } else if (fmt == GX_TF_RGB565) {
                            v = ((s[0] >> 3) << 11) | ((s[1] >> 2) << 5) | (s[2] >> 3);
                        } else {  // rgb5a3
                            if (s[3] >= 0xe0) v = 0x8000 | ((s[0] >> 3) << 10) | ((s[1] >> 3) << 5) | (s[2] >> 3);
                            else v = ((s[3] >> 5) << 12) | ((s[0] >> 4) << 8) | ((s[1] >> 4) << 4) | (s[2] >> 4);
                        }
                        *dst++ = v >> 8; *dst++ = v & 0xff;
                    }
    }
}

void tex_create(Texture* t, int w, int h, const u8* rgba, u8 fmt, bool repeat, bool bilinear) {
    t->w = w; t->h = h; t->fmt = fmt;
    t->size = tex_bytes(w, h, fmt);
    t->data = alloc32(t->size);
    if (rgba) tex_encode(t, rgba);
    else DCFlushRange(t->data, t->size);
    u8 wrap = repeat ? GX_REPEAT : GX_CLAMP;
    GX_InitTexObj(&t->obj, t->data, w, h, fmt, wrap, wrap, GX_FALSE);
    if (!bilinear) GX_InitTexObjFilterMode(&t->obj, GX_NEAR, GX_NEAR);
}

// box-filters each level from the one above; levels stop at 8 texels so every level fills whole tiles
void tex_create_mip(Texture* t, int w, int h, const u8* rgba, u8 fmt, bool repeat, int levels) {
    int max_levels = 1;
    while (max_levels < levels && (w >> max_levels) >= 8 && (h >> max_levels) >= 8) max_levels++;
    t->w = w; t->h = h; t->fmt = fmt;
    t->size = GX_GetTexBufferSize(w, h, fmt, max_levels > 1 ? GX_TRUE : GX_FALSE, max_levels);
    t->data = alloc32(t->size);
    u8* dst = t->data;
    u8* a = pi_alloc((size_t)(w / 2) * (h / 2) * 4 + 4, 8, "mip level");
    u8* b = pi_alloc((size_t)(w / 4) * (h / 4) * 4 + 4, 8, "mip level");
    const u8* src = rgba;
    int lw = w, lh = h;
    for (int lv = 0; lv < max_levels; lv++) {
        encode_level(dst, lw, lh, fmt, src);
        dst += GX_GetTexBufferSize(lw, lh, fmt, GX_FALSE, 0);
        if (lv + 1 == max_levels) break;
        int nw = lw / 2, nh = lh / 2;
        u8* out = (lv & 1) ? b : a;
        if (lv >= 2) out = (lv & 1) ? b : a;
        for (int y = 0; y < nh; y++)
            for (int x = 0; x < nw; x++)
                for (int c = 0; c < 4; c++) {
                    const u8* p0 = src + ((y * 2) * lw + x * 2) * 4 + c;
                    out[(y * nw + x) * 4 + c] = (u8)((p0[0] + p0[4] + p0[lw * 4] + p0[lw * 4 + 4] + 2) >> 2);
                }
        src = out;
        lw = nw; lh = nh;
    }
    pi_free(a);
    pi_free(b);
    DCFlushRange(t->data, t->size);
    u8 wrap = repeat ? GX_REPEAT : GX_CLAMP;
    GX_InitTexObj(&t->obj, t->data, w, h, fmt, wrap, wrap, max_levels > 1 ? GX_TRUE : GX_FALSE);
    if (max_levels > 1)
        GX_InitTexObjLOD(&t->obj, GX_LIN_MIP_LIN, GX_LINEAR, 0, max_levels - 1, 0, GX_FALSE, GX_TRUE, GX_ANISO_1);
}

void tex_update(Texture* t, const u8* rgba) {
    tex_encode(t, rgba);
    GX_InvalidateTexAll();
}

void tex_free(Texture* t) {
    if (!t || !t->data) return;
    GX_InvalidateTexAll();
    pi_free(t->data);
    memset(t, 0, sizeof *t);
}

void tex_bind(const Texture* t, u8 map) { GX_LoadTexObj((GXTexObj*)&t->obj, map); }

// one texture per ramp: rewriting one in place would recolour draws still queued for the gpu
#define RAMPS 4
static struct { Texture tex; GXColor shadow, lit; float soft; } s_ramp[RAMPS];
static int s_ramp_next;

void gfx_toon_ramp(GXColor shadow, GXColor lit, float soft) {
    static u8 px[32 * 4 * 4];
    for (int i = 0; i < RAMPS; i++)
        if (!memcmp(&s_ramp[i].shadow, &shadow, sizeof shadow) && !memcmp(&s_ramp[i].lit, &lit, sizeof lit) && s_ramp[i].soft == soft) {
            g_tex_ramp = s_ramp[i].tex;
            return;
        }
    for (int x = 0; x < 32; x++) {
        float i = x / 31.0f;
        float k = smoothstep(0.42f - soft, 0.42f + soft, i);
        // a faint second step keeps big lit areas from looking flat
        float hi = 0.94f + 0.06f * smoothstep(0.7f, 0.95f, i);
        GXColor c = color_lerp(shadow, lit, k);
        for (int y = 0; y < 4; y++) {
            u8* p = px + (y * 32 + x) * 4;
            p[0] = (u8)clampf(c.r * hi, 0, 255);
            p[1] = (u8)clampf(c.g * hi, 0, 255);
            p[2] = (u8)clampf(c.b * hi, 0, 255);
            p[3] = 255;
        }
    }
    int k = s_ramp_next;
    s_ramp_next = (k + 1) % RAMPS;
    s_ramp[k].shadow = shadow; s_ramp[k].lit = lit; s_ramp[k].soft = soft;
    tex_update(&s_ramp[k].tex, px);
    g_tex_ramp = s_ramp[k].tex;
}

static void build_builtin_textures(void) {
    static u8 white[8 * 8 * 4];
    memset(white, 255, sizeof white);
    tex_create(&g_tex_white, 8, 8, white, GX_TF_I8, false, false);
    // white with alpha, i8 samples as (i,i,i,i) so the dot is a premultiplied-looking soft disc
    static u8 dot[64 * 64 * 4];
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float dx = (x + 0.5f) / 32.0f - 1, dy = (y + 0.5f) / 32.0f - 1;
            float d = sqrtf(dx * dx + dy * dy);
            float a = 1.0f - smoothstep(0.35f, 1.0f, d);
            u8* p = dot + (y * 64 + x) * 4;
            p[0] = p[1] = p[2] = 255;
            p[3] = (u8)(a * 255);
        }
    tex_create(&g_tex_dot, 64, 64, dot, GX_TF_IA8, false, true);
    // white whose alpha eases from full to nothing along s, the edge of every soft shadow in the ui
    static u8 fade[32 * 4 * 4];
    for (int i = 0; i < 32 * 4; i++) {
        fade[i * 4] = fade[i * 4 + 1] = fade[i * 4 + 2] = 255;
        fade[i * 4 + 3] = (u8)(255 * (1 - smoothstep(0, 31, i & 31)) + 0.5f);
    }
    tex_create(&g_tex_fade, 32, 4, fade, GX_TF_IA8, false, true);
    // soft, natural default: a gentle terminator and only a slightly cool shadow
    for (int i = 0; i < RAMPS; i++) tex_create(&s_ramp[i].tex, 32, 4, NULL, GX_TF_RGBA8, false, true);
    gfx_toon_ramp(rgb(168, 176, 204), rgb(255, 252, 246), 0.32f);
    // highlight lobe for glossy materials: a tight core inside a soft halo, black at the rim
    static u8 lobe[64 * 64 * 4];
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float dx = (x + 0.5f) / 32.0f - 1, dy = (y + 0.5f) / 32.0f - 1;
            float r2 = dx * dx + dy * dy;
            float core = expf(-r2 / 0.030f), halo = 0.38f * expf(-r2 / 0.22f);
            float rim = 1.0f - smoothstep(0.72f, 0.97f, sqrtf(r2));
            lobe[(y * 64 + x) * 4 + 3] = (u8)(saturate(core * 0.8f + halo) * rim * 255);
        }
    tex_create(&s_tex_gloss, 64, 64, lobe, GX_TF_I8, false, true);
}

// ---------------------------------------------------------------- state

void gfx_blend(BlendMode m) {
    switch (m) {
        case BLEND_OFF: GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR); break;
        case BLEND_ALPHA: GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR); break;
        case BLEND_ADD: GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE, GX_LO_CLEAR); break;
        case BLEND_MUL: GX_SetBlendMode(GX_BM_BLEND, GX_BL_DSTCLR, GX_BL_ZERO, GX_LO_CLEAR); break;
    }
}

void gfx_depth(bool test, bool write) { GX_SetZMode(test ? GX_TRUE : GX_FALSE, GX_LEQUAL, write ? GX_TRUE : GX_FALSE); }

// builders wind counter-clockwise; mb_end flips to gx's clockwise fronts when compiling
void gfx_cull(u8 mode) { GX_SetCullMode(mode); }

static void apply_fog(void) {
    if (s_fog_on) GX_SetFog(GX_FOG_PERSP_LIN, s_fog_start, s_fog_end, s_cam.znear, s_cam.zfar, s_fog_col);
    else GX_SetFog(GX_FOG_NONE, 0, 1, 0.1f, 1, s_fog_col);
}

void gfx_fog(GXColor color, float start, float end) {
    s_fog_on = end > start; s_fog_col = color; s_fog_start = start; s_fog_end = end;
    apply_fog();
}
void gfx_fog_off(void) { s_fog_on = false; apply_fog(); }

static void apply_light(void) {
    V3 d = v3_norm(s_sun_dir);
    V3 p = v3_scale(d, -100000.0f);
    guVector pv;
    guVecMultiply(s_view, &p, &pv);
    GXLightObj lo;
    GX_InitLightPos(&lo, pv.x, pv.y, pv.z);
    GX_InitLightColor(&lo, s_sun_col);
    GX_InitLightSpot(&lo, 0.0f, GX_SP_OFF);
    GX_InitLightDistAttn(&lo, 0.0f, 1.0f, GX_DA_OFF);
    GX_LoadLightObj(&lo, GX_LIGHT0);

    // glossy highlight: a sphere-map lookup by view-space normal, shifted so the lobe sits where
    // the normal points halfway between the eye and the sun
    V3 l = v3_norm(mtx_apply_dir(s_view, d));
    V3 h = v3(-l.x, -l.y, 1.0f - l.z);
    h = v3_len(h) > 0.05f ? v3_norm(h) : v3(0, 1, 0);
    Mtx post = {{0.5f, 0, 0, 0.5f - 0.5f * h.x}, {0, -0.5f, 0, 0.5f + 0.5f * h.y}, {0, 0, 0, 1}};
    GX_LoadTexMtxImm(post, GX_DTTMTX1, GX_MTX3x4);
}

void gfx_sun_get(V3* dir, GXColor* color, GXColor* ambient) {
    if (dir) *dir = s_sun_dir;
    if (color) *color = s_sun_col;
    if (ambient) *ambient = s_amb;
}

void gfx_sun(V3 dir, GXColor color, GXColor ambient) {
    s_sun_dir = dir; s_sun_col = color; s_amb = ambient;
    apply_light();
}

// ---------------------------------------------------------------- init / frame

static void on_refresh(u32 n) { s_refreshes = n; }

void gfx_init(void) {
    VIDEO_Init();
    VIDEO_SetPostRetraceCallback(on_refresh);
    g_rmode = VIDEO_GetPreferredMode(NULL);
    // game logic is a fixed 60 hz step; pal consoles that allow it run at 60 hz too
    if (g_rmode->viTVMode >> 2 == VI_PAL && CONF_GetEuRGB60() > 0)
        g_rmode = ((g_rmode->viTVMode & 3) == VI_PROGRESSIVE) ? &TVEurgb60Hz480Prog : &TVEurgb60Hz480IntDf;
    s_wide = CONF_GetAspectRatio() == CONF_ASPECT_16_9;
    UI_W = s_wide ? 854.0f : 640.0f;
    if (s_wide) {
        g_rmode->viWidth = 678;
        g_rmode->viXOrigin = (VI_MAX_WIDTH_NTSC - 678) / 2;
    }
    VIDEO_Configure(g_rmode);
    for (int i = 0; i < 3; i++) {
        s_xfb[i] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(g_rmode));
        VIDEO_ClearFrameBuffer(g_rmode, s_xfb[i], COLOR_BLACK);
    }
    VIDEO_SetNextFramebuffer(s_xfb[0]);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (g_rmode->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();

    void* fifo = pi_alloc(FIFO_SIZE, 32, "gx fifo");
    GX_Init(fifo, FIFO_SIZE);
    GX_SetCopyClear(s_clear, GX_MAX_Z24);
    GX_SetViewport(0, 0, g_rmode->fbWidth, g_rmode->efbHeight, 0, 1);
    f32 yscale = GX_GetYScaleFactor(g_rmode->efbHeight, g_rmode->xfbHeight);
    u32 xfbh = GX_SetDispCopyYScale(yscale);
    GX_SetScissor(0, 0, g_rmode->fbWidth, g_rmode->efbHeight);
    GX_SetDispCopySrc(0, 0, g_rmode->fbWidth, g_rmode->efbHeight);
    GX_SetDispCopyDst(g_rmode->fbWidth, xfbh);
    GX_SetCopyFilter(g_rmode->aa, g_rmode->sample_pattern, GX_TRUE, g_rmode->vfilter);
    GX_SetFieldMode(g_rmode->field_rendering, (g_rmode->viHeight == 2 * g_rmode->xfbHeight) ? GX_ENABLE : GX_DISABLE);
    GX_SetPixelFmt(g_rmode->aa ? GX_PF_RGB565_Z16 : GX_PF_RGB8_Z24, GX_ZC_LINEAR);
    GX_SetDispCopyGamma(GX_GM_1_0);
    // clears the frame buffer, which still holds the last program's picture
    GX_CopyDisp(s_xfb[s_fb], GX_TRUE);

    // vtxfmt0: indexed meshes, vtxfmt1: direct 2d / billboards
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_NRM, GX_NRM_XYZ, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);

    GX_SetZCompLoc(GX_TRUE);
    GX_SetAlphaCompare(GX_GREATER, 0, GX_AOP_AND, GX_ALWAYS, 0);
    GX_SetColorUpdate(GX_TRUE);
    GX_SetAlphaUpdate(GX_FALSE);
    gfx_cull(GX_CULL_BACK);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
    // swap table 1 routes red into alpha; text uses it to read fill coverage from intensity
    GX_SetTevSwapModeTable(GX_TEV_SWAP0, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_ALPHA);
    GX_SetTevSwapModeTable(GX_TEV_SWAP1, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_RED);

    build_builtin_textures();
    post_init();
    gfx_viewport_full();
    Camera c = {{0, 2, 6}, {0, 0, 0}, {0, 1, 0}, 50, 0.1f, 300};
    gfx_camera(&c);
}

void gfx_frame_begin(void) {
    GX_InvVtxCache();
    GX_InvalidateTexAll();
    s_tris = 0;
    s_draws = 0;
    s_gloss = 0;
    s_post_done = false;
    shadow_frame_reset();
    gfx_viewport_full();
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
    gfx_cull(GX_CULL_BACK);
    gfx_alpha_cutout(false);
}

static void wait_shown(void) {
    while (VIDEO_GetCurrentFramebuffer() != VIDEO_GetNextFramebuffer()) VIDEO_WaitVSync();
}

// a picture that misses its refresh queues while the next is drawn, instead of halving the frame rate
static void present(void) {
    static u32 began;
    static int ahead;
    u32 late = s_refreshes - began;
    wait_shown();
    VIDEO_SetNextFramebuffer(s_xfb[s_fb]);
    VIDEO_Flush();
    // three calm seconds end the queue and its extra frame of lag; a long gap is a loading screen
    if (late > 0 && late < 4) ahead = 180;
    else if (ahead > 0) ahead--;
    if (!ahead) wait_shown();
    began = s_refreshes;
    s_fb = (s_fb + 1) % 3;
}

void gfx_frame_end(void) {
    gfx_post();   // scenes that never switched to 2d still get their glow
    GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
    GX_SetColorUpdate(GX_TRUE);
    GX_SetScissor(0, 0, g_rmode->fbWidth, g_rmode->efbHeight);
    test_capture_efb();
    GX_SetCopyClear(s_clear, GX_MAX_Z24);
    GX_CopyDisp(s_xfb[s_fb], GX_TRUE);
    GX_DrawDone();
    present();
    s_tris_last = s_tris;
    s_draws_last = s_draws;
    s_frames++;
}

static u16 s_fence;
u16 gfx_fence(void) {
    if (!++s_fence) s_fence = 1;
    GX_SetDrawSync(s_fence);
    return s_fence;
}

void gfx_fence_wait(u16 fence) {
    if (!fence) return;
    while ((u16)(s_fence - GX_GetDrawSync()) > (u16)(s_fence - fence)) {}
}

// ---------------------------------------------------------------- camera

void gfx_viewport(float x, float y, float w, float h) {
    s_vp[0] = x; s_vp[1] = y; s_vp[2] = w; s_vp[3] = h;
    float sx = g_rmode->fbWidth / UI_W, sy = g_rmode->efbHeight / UI_H;
    GX_SetViewport(x * sx, y * sy, w * sx, h * sy, 0, 1);
    // a card sliding in or out can hang over the edge; the scissor must not
    int x0 = (int)(x * sx), y0 = (int)(y * sy), x1 = x0 + (int)(w * sx + 0.5f), y1 = y0 + (int)(h * sy + 0.5f), W = g_rmode->fbWidth, H = g_rmode->efbHeight;
    x0 = clampi(x0, 0, W - 1);
    y0 = clampi(y0, 0, H - 1);
    GX_SetScissor(x0, y0, clampi(x1, x0 + 1, W) - x0, clampi(y1, y0 + 1, H) - y0);
}

void gfx_backdrop(bool on) {
    float sx = g_rmode->fbWidth / UI_W, sy = g_rmode->efbHeight / UI_H;
    GX_SetViewport(s_vp[0] * sx, s_vp[1] * sy, s_vp[2] * sx, s_vp[3] * sy, on ? 1 : 0, 1);
}

void gfx_viewport_full(void) { gfx_viewport(0, 0, UI_W, UI_H); }

void gfx_viewport_get(float* x, float* y, float* w, float* h) {
    if (x) *x = s_vp[0];
    if (y) *y = s_vp[1];
    if (w) *w = s_vp[2];
    if (h) *h = s_vp[3];
}

void gfx_camera(const Camera* cam) {
    s_cam = *cam;
    if (s_cam.fovy <= 0) s_cam.fovy = 50;
    if (s_cam.znear <= 0) s_cam.znear = 0.1f;
    if (s_cam.zfar <= s_cam.znear) s_cam.zfar = 300;
    V3 up = (s_cam.up.x == 0 && s_cam.up.y == 0 && s_cam.up.z == 0) ? v3(0, 1, 0) : s_cam.up;
    guLookAt(s_view, &s_cam.eye, &up, &s_cam.target);
    guPerspective(s_proj, s_cam.fovy, s_vp[2] / s_vp[3], s_cam.znear, s_cam.zfar);
    GX_LoadProjectionMtx(s_proj, GX_PERSPECTIVE);
    apply_light();
    apply_fog();
    gfx_depth(true, true);
    gfx_cull(GX_CULL_BACK);
}

bool gfx_project(V3 world, float* ux, float* uy) {
    guVector v;
    guVecMultiply(s_view, &world, &v);
    if (v.z > -s_cam.znear) return false;
    float f = 1.0f / tanf(s_cam.fovy * PI_F / 360.0f);
    float aspect = s_vp[2] / s_vp[3];
    float nx = (f / aspect) * v.x / -v.z, ny = f * v.y / -v.z;
    *ux = s_vp[0] + (nx * 0.5f + 0.5f) * s_vp[2];
    *uy = s_vp[1] + (0.5f - ny * 0.5f) * s_vp[3];
    return true;
}

void gfx_unproject(float ux, float uy, V3* origin, V3* dir) {
    float f = tanf(s_cam.fovy * PI_F / 360.0f);
    float aspect = s_vp[2] / s_vp[3];
    float nx = ((ux - s_vp[0]) / s_vp[2]) * 2 - 1, ny = 1 - ((uy - s_vp[1]) / s_vp[3]) * 2;
    V3 fwd = v3_norm(v3_sub(s_cam.target, s_cam.eye));
    V3 up0 = (s_cam.up.x == 0 && s_cam.up.y == 0 && s_cam.up.z == 0) ? v3(0, 1, 0) : s_cam.up;
    V3 right = v3_norm(v3_cross(fwd, up0));
    V3 up = v3_cross(right, fwd);
    *origin = s_cam.eye;
    *dir = v3_norm(v3_add(fwd, v3_add(v3_scale(right, nx * f * aspect), v3_scale(up, ny * f))));
}

bool gfx_pick_plane(float ux, float uy, float plane_y, V3* hit) {
    V3 o, d;
    gfx_unproject(ux, uy, &o, &d);
    if (fabsf(d.y) < 1e-5f) return false;
    float t = (plane_y - o.y) / d.y;
    if (t <= 0) return false;
    *hit = v3_add(o, v3_scale(d, t));
    return true;
}

// ---------------------------------------------------------------- mesh builder

#define MB_MAX_V 65535
#define MB_MAX_T 131072
typedef struct { V3 p, n; GXColor c; float u, v; } MbVert;
static MbVert* s_mv;
static u16* s_mi;
static int s_nv, s_nt, s_cap_v, s_cap_t, s_mflags;
static bool s_muv, s_overflow;

static void* grown(void* old, u32 used, u32 size, const char* what) {
    void* p = pi_alloc(size, 8, what);
    if (used) memcpy(p, old, used);
    pi_free(old);
    return p;
}

void mb_begin(int flags) { s_nv = s_nt = 0; s_mflags = flags; s_muv = false; s_overflow = false; }

u16 mb_count(void) { return (u16)s_nv; }

u16 mb_vert_uv(V3 p, V3 n, GXColor c, float u, float v) {
    if (s_nv >= MB_MAX_V) {
        if (!s_overflow) test_expect(false, "mesh builder: more than %d vertices in one mesh", MB_MAX_V);
        s_overflow = true;
        return 0;
    }
    if (s_nv == s_cap_v) {
        s_cap_v = clampi(s_cap_v * 2, 2048, MB_MAX_V);
        s_mv = grown(s_mv, sizeof(MbVert) * s_nv, sizeof(MbVert) * s_cap_v, "mesh builder verts");
    }
    MbVert* mv = &s_mv[s_nv];
    mv->p = p; mv->n = n; mv->c = c; mv->u = u; mv->v = v;
    return (u16)s_nv++;
}

u16 mb_vert(V3 p, V3 n, GXColor c) { return mb_vert_uv(p, n, c, 0, 0); }

void mb_tri(u16 a, u16 b, u16 c) {
    if (s_nt >= MB_MAX_T) {
        if (!s_overflow) test_expect(false, "mesh builder: more than %d triangles in one mesh", MB_MAX_T);
        s_overflow = true;
        return;
    }
    if (s_nt == s_cap_t) {
        s_cap_t = clampi(s_cap_t * 2, 4096, MB_MAX_T);
        s_mi = grown(s_mi, sizeof(u16) * 3 * s_nt, sizeof(u16) * 3 * s_cap_t, "mesh builder indices");
    }
    s_mi[s_nt * 3] = a; s_mi[s_nt * 3 + 1] = b; s_mi[s_nt * 3 + 2] = c;
    s_nt++;
}

void mb_quad(u16 a, u16 b, u16 c, u16 d) { mb_tri(a, b, c); mb_tri(a, c, d); }

static V3 xf_p(Mtx xf, V3 p) { return xf ? mtx_apply(xf, p) : p; }
static V3 xf_n(Mtx xf, V3 n) {
    if (!xf) return n;
    // inverse-transpose for non-uniform scale
    Mtx inv, it;
    guMtxInverse(xf, inv);
    guMtxTranspose(inv, it);
    return v3_norm(mtx_apply_dir(it, n));
}

void mb_sphere(Mtx xf, int su, int sv, GXColor c) {
    Mtx it, inv;
    if (xf) { guMtxInverse(xf, inv); guMtxTranspose(inv, it); }
    u16 base = mb_count();
    for (int j = 0; j <= sv; j++) {
        float th = PI_F * j / sv;
        for (int i = 0; i <= su; i++) {
            float ph = TAU_F * i / su;
            V3 n = v3(sinf(th) * sinf(ph), cosf(th), sinf(th) * cosf(ph));
            V3 p = xf ? mtx_apply(xf, n) : n;
            V3 nn = xf ? v3_norm(mtx_apply_dir(it, n)) : n;
            mb_vert_uv(p, nn, c, (float)i / su, (float)j / sv);
        }
    }
    for (int j = 0; j < sv; j++)
        for (int i = 0; i < su; i++) {
            u16 a = base + j * (su + 1) + i, b = a + su + 1;
            if (j != 0) mb_tri(a, b, a + 1);
            if (j != sv - 1) mb_tri(a + 1, b, b + 1);
        }
}

void mb_hemisphere(Mtx xf, int su, int sv, GXColor c) {
    Mtx it, inv;
    if (xf) { guMtxInverse(xf, inv); guMtxTranspose(inv, it); }
    u16 base = mb_count();
    for (int j = 0; j <= sv; j++) {
        float th = 0.5f * PI_F * j / sv;
        for (int i = 0; i <= su; i++) {
            float ph = TAU_F * i / su;
            V3 n = v3(sinf(th) * sinf(ph), cosf(th), sinf(th) * cosf(ph));
            mb_vert_uv(xf ? mtx_apply(xf, n) : n, xf ? v3_norm(mtx_apply_dir(it, n)) : n, c, (float)i / su, (float)j / sv);
        }
    }
    for (int j = 0; j < sv; j++)
        for (int i = 0; i < su; i++) {
            u16 a = base + j * (su + 1) + i, b = a + su + 1;
            if (j != 0) mb_tri(a, b, a + 1);
            mb_tri(a + 1, b, b + 1);
        }
}

static void face(Mtx xf, V3 o, V3 u, V3 v, V3 n, GXColor c) {
    V3 nn = xf_n(xf, n);
    u16 a = mb_vert_uv(xf_p(xf, o), nn, c, 0, 0);
    u16 b = mb_vert_uv(xf_p(xf, v3_add(o, u)), nn, c, 1, 0);
    u16 cc = mb_vert_uv(xf_p(xf, v3_add(v3_add(o, u), v)), nn, c, 1, 1);
    u16 d = mb_vert_uv(xf_p(xf, v3_add(o, v)), nn, c, 0, 1);
    mb_quad(a, b, cc, d);
}

void mb_box(Mtx xf, GXColor c) {
    float h = 0.5f;
    face(xf, v3(-h, -h, h), v3(1, 0, 0), v3(0, 1, 0), v3(0, 0, 1), c);
    face(xf, v3(h, -h, -h), v3(-1, 0, 0), v3(0, 1, 0), v3(0, 0, -1), c);
    face(xf, v3(h, -h, h), v3(0, 0, -1), v3(0, 1, 0), v3(1, 0, 0), c);
    face(xf, v3(-h, -h, -h), v3(0, 0, 1), v3(0, 1, 0), v3(-1, 0, 0), c);
    face(xf, v3(-h, h, h), v3(1, 0, 0), v3(0, 0, -1), v3(0, 1, 0), c);
    face(xf, v3(-h, -h, -h), v3(1, 0, 0), v3(0, 0, 1), v3(0, -1, 0), c);
}

// a sphere split into octants that are pushed apart to the box corners. quadrant and
// hemisphere boundaries are duplicated so the flat faces between them get real quads
void mb_rounded_box(Mtx xf, V3 size, float r, int seg, GXColor c) {
    int k = seg < 2 ? 2 : seg;
    V3 half = v3(maxf(size.x * 0.5f - r, 0), maxf(size.y * 0.5f - r, 0), maxf(size.z * 0.5f - r, 0));
    static const float qsx[4] = {1, 1, -1, -1}, qsz[4] = {1, -1, -1, 1};
    int cols = 4 * (k + 1), rows = 2 * (k + 1);
    Mtx it, inv;
    if (xf) { guMtxInverse(xf, inv); guMtxTranspose(inv, it); }
    u16 base = mb_count();
    for (int j = 0; j < rows; j++) {
        int hemi = j / (k + 1), jj = j % (k + 1);
        float th = 0.5f * PI_F * (hemi + (float)jj / k);
        float sy = hemi ? -1.0f : 1.0f;
        for (int i = 0; i < cols; i++) {
            int q = i / (k + 1), ii = i % (k + 1);
            float ph = 0.5f * PI_F * (q + (float)ii / k);
            V3 n = v3(sinf(th) * sinf(ph), cosf(th), sinf(th) * cosf(ph));
            V3 p = v3(n.x * r + qsx[q] * half.x, n.y * r + sy * half.y, n.z * r + qsz[q] * half.z);
            mb_vert(xf ? mtx_apply(xf, p) : p, xf ? v3_norm(mtx_apply_dir(it, n)) : n, c);
        }
    }
    for (int j = 0; j < rows - 1; j++)
        for (int i = 0; i < cols; i++) {
            u16 a = base + j * cols + i, b = a + cols;
            u16 a1 = base + j * cols + (i + 1) % cols, b1 = a1 + cols;
            mb_tri(a, b, a1);
            mb_tri(a1, b, b1);
        }
    // the pole rows collapse to one corner per quadrant; the flat caps join those corners
    u16 top[4], bot[4];
    for (int q = 0; q < 4; q++) {
        top[q] = base + q * (k + 1);
        bot[q] = base + (rows - 1) * cols + q * (k + 1);
    }
    mb_quad(top[3], top[0], top[1], top[2]);
    mb_quad(bot[2], bot[1], bot[0], bot[3]);
}

void mb_cylinder(Mtx xf, int seg, bool caps, GXColor c) {
    Mtx it, inv;
    if (xf) { guMtxInverse(xf, inv); guMtxTranspose(inv, it); }
    u16 base = mb_count();
    for (int i = 0; i <= seg; i++) {
        float a = TAU_F * i / seg;
        V3 n = v3(sinf(a), 0, cosf(a));
        V3 nn = xf ? v3_norm(mtx_apply_dir(it, n)) : n;
        mb_vert_uv(xf_p(xf, v3(n.x, 0, n.z)), nn, c, (float)i / seg, 0);
        mb_vert_uv(xf_p(xf, v3(n.x, 1, n.z)), nn, c, (float)i / seg, 1);
    }
    for (int i = 0; i < seg; i++) {
        u16 a = base + i * 2;
        mb_quad(a, a + 2, a + 3, a + 1);
    }
    if (caps) {
        for (int k = 0; k < 2; k++) {
            float y = (float)k;
            V3 n = xf_n(xf, v3(0, k ? 1 : -1, 0));
            u16 ctr = mb_vert(xf_p(xf, v3(0, y, 0)), n, c);
            u16 rim = mb_count();
            for (int i = 0; i <= seg; i++) {
                float a = TAU_F * i / seg;
                mb_vert(xf_p(xf, v3(sinf(a), y, cosf(a))), n, c);
            }
            for (int i = 0; i < seg; i++) {
                if (k) mb_tri(ctr, rim + i, rim + i + 1);
                else mb_tri(ctr, rim + i + 1, rim + i);
            }
        }
    }
}

void mb_cone(Mtx xf, int seg, bool cap, GXColor c) {
    u16 base = mb_count();
    float k = 1.0f / sqrtf(2.0f);
    for (int i = 0; i <= seg; i++) {
        float a = TAU_F * i / seg, am = TAU_F * (i + 0.5f) / seg;
        V3 n = v3(sinf(a) * k, k, cosf(a) * k);
        mb_vert(xf_p(xf, v3(sinf(a), 0, cosf(a))), xf_n(xf, n), c);
        mb_vert(xf_p(xf, v3(0, 1, 0)), xf_n(xf, v3(sinf(am) * k, k, cosf(am) * k)), c);
    }
    for (int i = 0; i < seg; i++) {
        u16 a = base + i * 2;
        mb_tri(a, a + 2, a + 1);
    }
    if (cap) {
        V3 n = xf_n(xf, v3(0, -1, 0));
        u16 ctr = mb_vert(xf_p(xf, v3(0, 0, 0)), n, c);
        u16 rim = mb_count();
        for (int i = 0; i <= seg; i++) {
            float a = TAU_F * i / seg;
            mb_vert(xf_p(xf, v3(sinf(a), 0, cosf(a))), n, c);
        }
        for (int i = 0; i < seg; i++) mb_tri(ctr, rim + i + 1, rim + i);
    }
}

void mb_capsule(Mtx xf, float r, float h, int seg, GXColor c) {
    int sv = seg / 2 * 2 + 2;
    Mtx it, inv;
    if (xf) { guMtxInverse(xf, inv); guMtxTranspose(inv, it); }
    u16 base = mb_count();
    for (int j = 0; j <= sv + 1; j++) {
        int jj = j <= sv / 2 ? j : j - 1;
        float th = PI_F * jj / sv;
        float yoff = j <= sv / 2 ? r + h : r;
        for (int i = 0; i <= seg; i++) {
            float ph = TAU_F * i / seg;
            V3 n = v3(sinf(th) * sinf(ph), cosf(th), sinf(th) * cosf(ph));
            V3 p = v3(n.x * r, n.y * r + yoff, n.z * r);
            mb_vert(xf ? mtx_apply(xf, p) : p, xf ? v3_norm(mtx_apply_dir(it, n)) : n, c);
        }
    }
    for (int j = 0; j <= sv; j++)
        for (int i = 0; i < seg; i++) {
            u16 a = base + j * (seg + 1) + i, b = a + seg + 1;
            if (j != 0) mb_tri(a, b, a + 1);
            if (j != sv) mb_tri(a + 1, b, b + 1);
        }
}

void mb_torus(Mtx xf, float R, float r, int su, int sv, GXColor c) {
    Mtx it, inv;
    if (xf) { guMtxInverse(xf, inv); guMtxTranspose(inv, it); }
    u16 base = mb_count();
    for (int j = 0; j <= sv; j++) {
        float b = TAU_F * j / sv;
        for (int i = 0; i <= su; i++) {
            float a = TAU_F * i / su;
            V3 n = v3(cosf(b) * sinf(a), sinf(b), cosf(b) * cosf(a));
            V3 p = v3((R + r * cosf(b)) * sinf(a), r * sinf(b), (R + r * cosf(b)) * cosf(a));
            mb_vert(xf ? mtx_apply(xf, p) : p, xf ? v3_norm(mtx_apply_dir(it, n)) : n, c);
        }
    }
    for (int j = 0; j < sv; j++)
        for (int i = 0; i < su; i++) {
            u16 a = base + j * (su + 1) + i, b = a + su + 1;
            mb_tri(a, a + 1, b);
            mb_tri(a + 1, b + 1, b);
        }
}

void mb_disc(Mtx xf, int seg, GXColor c) {
    V3 n = xf_n(xf, v3(0, 1, 0));
    u16 ctr = mb_vert_uv(xf_p(xf, v3(0, 0, 0)), n, c, 0.5f, 0.5f);
    u16 rim = mb_count();
    for (int i = 0; i <= seg; i++) {
        float a = TAU_F * i / seg;
        mb_vert_uv(xf_p(xf, v3(sinf(a), 0, cosf(a))), n, c, 0.5f + 0.5f * sinf(a), 0.5f + 0.5f * cosf(a));
    }
    for (int i = 0; i < seg; i++) mb_tri(ctr, rim + i, rim + i + 1);
}

void mb_plane(Mtx xf, int nx, int nz, GXColor c) {
    V3 n = xf_n(xf, v3(0, 1, 0));
    u16 base = mb_count();
    for (int j = 0; j <= nz; j++)
        for (int i = 0; i <= nx; i++) {
            float u = (float)i / nx, v = (float)j / nz;
            mb_vert_uv(xf_p(xf, v3(u - 0.5f, 0, v - 0.5f)), n, c, u, v);
        }
    for (int j = 0; j < nz; j++)
        for (int i = 0; i < nx; i++) {
            u16 a = base + j * (nx + 1) + i, b = a + nx + 1;
            mb_quad(a, b, b + 1, a + 1);
        }
}

// a face normal needs its own verts; two halves of a flat quad keep sharing theirs
static void expand_flat(void) {
    int nt = s_nt < MB_MAX_V / 3 ? s_nt : MB_MAX_V / 3, nv = 0;
    int cap = clampi(nt * 3, 2048, MB_MAX_V);
    MbVert* out = pi_alloc(sizeof(MbVert) * cap, 8, "flat expand");
    u16 last[3] = {0, 0, 0};
    for (int t = 0; t < nt; t++) {
        u16 src[3] = {s_mi[t * 3], s_mi[t * 3 + 1], s_mi[t * 3 + 2]};
        MbVert c[3] = {s_mv[src[0]], s_mv[src[1]], s_mv[src[2]]};
        V3 n = v3_norm(v3_cross(v3_sub(c[1].p, c[0].p), v3_sub(c[2].p, c[0].p)));
        const u16* prev = t ? &s_mi[(t - 1) * 3] : NULL;
        for (int k = 0; k < 3; k++) {
            int same = -1;
            for (int q = 0; prev && q < 3; q++)
                if (last[q] == src[k] && v3_dist(out[prev[q]].n, n) < 1e-4f) same = prev[q];
            if (same < 0) { c[k].n = n; out[nv] = c[k]; same = nv++; }
            s_mi[t * 3 + k] = (u16)same;
        }
        memcpy(last, src, sizeof last);
    }
    pi_free(s_mv);
    s_mv = out; s_cap_v = cap;
    s_nv = nv; s_nt = nt;
}

// averaged normals across coincident positions so hard edges don't crack the outline hull
static void hull_normals(V3* out) {
    int cap = 1;
    while (cap < s_nv * 2) cap <<= 1;
    int* table = pi_alloc(sizeof(int) * cap, 8, "hull table");
    int* rep = pi_alloc(sizeof(int) * s_nv, 8, "hull reps");
    for (int i = 0; i < cap; i++) table[i] = -1;
    for (int i = 0; i < s_nv; i++) {
        V3 p = s_mv[i].p;
        s32 qx = (s32)floorf(p.x * 2048), qy = (s32)floorf(p.y * 2048), qz = (s32)floorf(p.z * 2048);
        u32 hsh = ((u32)qx * 73856093u) ^ ((u32)qy * 19349663u) ^ ((u32)qz * 83492791u);
        int slot = hsh & (cap - 1);
        rep[i] = i;
        while (table[slot] >= 0) {
            V3 q = s_mv[table[slot]].p;
            if (fabsf(q.x - p.x) < 1e-4f && fabsf(q.y - p.y) < 1e-4f && fabsf(q.z - p.z) < 1e-4f) { rep[i] = table[slot]; break; }
            slot = (slot + 1) & (cap - 1);
        }
        if (rep[i] == i) table[slot] = i;
        out[i] = v3(0, 0, 0);
    }
    for (int i = 0; i < s_nv; i++) out[rep[i]] = v3_add(out[rep[i]], s_mv[i].n);
    for (int i = 0; i < s_nv; i++) out[i] = v3_norm(out[rep[i]]);
    pi_free(table);
    pi_free(rep);
}

Mesh* mb_end(float outline) {
    if (s_mflags & MB_FLAT) expand_flat();
    Mesh* m = pi_alloc(sizeof(Mesh), 8, "mesh");
    if (s_nv == 0 || s_nt == 0) return m;
    m->nverts = s_nv; m->ntris = s_nt;
    for (int i = 0; i < s_nv && !s_muv; i++) if (s_mv[i].u != 0 || s_mv[i].v != 0) s_muv = true;
    m->has_uv = s_muv;

    V3 lo = s_mv[0].p, hi = lo;
    for (int i = 1; i < s_nv; i++) {
        V3 p = s_mv[i].p;
        lo = v3(minf(lo.x, p.x), minf(lo.y, p.y), minf(lo.z, p.z));
        hi = v3(maxf(hi.x, p.x), maxf(hi.y, p.y), maxf(hi.z, p.z));
    }
    m->center = v3_scale(v3_add(lo, hi), 0.5f);
    for (int i = 0; i < s_nv; i++) m->radius = maxf(m->radius, v3_dist(s_mv[i].p, m->center));

    m->pos = alloc32(s_nv * 12);
    m->nrm = alloc32(s_nv * 12);
    m->clr = alloc32(s_nv * 4);
    if (m->has_uv) m->uv = alloc32(s_nv * 8);
    for (int i = 0; i < s_nv; i++) {
        MbVert* v = &s_mv[i];
        m->pos[i * 3] = v->p.x; m->pos[i * 3 + 1] = v->p.y; m->pos[i * 3 + 2] = v->p.z;
        m->nrm[i * 3] = v->n.x; m->nrm[i * 3 + 1] = v->n.y; m->nrm[i * 3 + 2] = v->n.z;
        m->clr[i * 4] = v->c.r; m->clr[i * 4 + 1] = v->c.g; m->clr[i * 4 + 2] = v->c.b; m->clr[i * 4 + 3] = v->c.a;
        if (m->uv) { m->uv[i * 2] = v->u; m->uv[i * 2 + 1] = v->v; }
    }
    DCFlushRange(m->pos, s_nv * 12);
    DCFlushRange(m->nrm, s_nv * 12);
    DCFlushRange(m->clr, s_nv * 4);
    if (m->uv) DCFlushRange(m->uv, s_nv * 8);

    if (outline > 0) {
        V3* hn = pi_alloc(sizeof(V3) * s_nv, 8, "hull normals");
        hull_normals(hn);
        m->hull = alloc32(s_nv * 12);
        for (int i = 0; i < s_nv; i++) {
            V3 p = v3_add(s_mv[i].p, v3_scale(hn[i], outline));
            m->hull[i * 3] = p.x; m->hull[i * 3 + 1] = p.y; m->hull[i * 3 + 2] = p.z;
        }
        DCFlushRange(m->hull, s_nv * 12);
        pi_free(hn);
    }

    m->dl = strip_dl(s_mi, s_nt, s_nv, m->has_uv ? 4 : 3, GX_VTXFMT0, &m->dl_size);
    return m;
}

void mesh_free(Mesh* m) {
    if (!m) return;
    pi_free(m->dl); pi_free(m->pos); pi_free(m->hull); pi_free(m->nrm); pi_free(m->clr); pi_free(m->uv);
    pi_free(m);
}

// ---------------------------------------------------------------- drawing

void gfx_load_model(Mtx model) {
    Mtx mv, inv, nrm;
    guMtxConcat(s_view, model, mv);
    GX_LoadPosMtxImm(mv, GX_PNMTX0);
    guMtxInverse(mv, inv);
    guMtxTranspose(inv, nrm);
    GX_LoadNrmMtxImm(nrm, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);
    // the gloss lookup needs the view-space normal as a texture coordinate
    if (s_gloss > 0) GX_LoadTexMtxImm(nrm, GX_TEXMTX2, GX_MTX3x4);
}

static void bind_mesh(const Mesh* m, bool hull) {
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_NRM, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_CLR0, GX_INDEX16);
    if (m->has_uv) GX_SetVtxDesc(GX_VA_TEX0, GX_INDEX16);
    GX_SetArray(GX_VA_POS, hull ? m->hull : m->pos, 12);
    GX_SetArray(GX_VA_NRM, m->nrm, 12);
    GX_SetArray(GX_VA_CLR0, m->clr, 4);
    if (m->has_uv) GX_SetArray(GX_VA_TEX0, m->uv, 8);
}

static void tev_konst_stage(u8 stage, GXColor tint) {
    GX_SetTevKColor(GX_KCOLOR0, tint);
    GX_SetTevKColorSel(stage, GX_TEV_KCSEL_K0);
    GX_SetTevKAlphaSel(stage, GX_TEV_KASEL_K0_A);
    GX_SetTevOrder(stage, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLORNULL);
    GX_SetTevColorIn(stage, GX_CC_ZERO, GX_CC_CPREV, GX_CC_KONST, GX_CC_ZERO);
    GX_SetTevAlphaIn(stage, GX_CA_ZERO, GX_CA_APREV, GX_CA_KONST, GX_CA_ZERO);
    GX_SetTevColorOp(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

// a white tint changes nothing and every stage costs fill time; toon draws keep theirs, characters retint it
static u8 tint_stage(u8 stage, GXColor tint) {
    if ((tint.r & tint.g & tint.b & tint.a) == 255) return stage;
    tev_konst_stage(stage, tint);
    return stage + 1;
}

static void tev_modulate_stage(u8 stage, u8 coord, u8 map, u8 chan) {
    GX_SetTevOrder(stage, coord, map, chan);
    GX_SetTevSwapMode(stage, GX_TEV_SWAP0, GX_TEV_SWAP0);
    if (map == GX_TEXMAP_NULL) {
        GX_SetTevColorIn(stage, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_RASC);
        GX_SetTevAlphaIn(stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
    } else {
        GX_SetTevColorIn(stage, GX_CC_ZERO, GX_CC_TEXC, GX_CC_RASC, GX_CC_ZERO);
        GX_SetTevAlphaIn(stage, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
    }
    GX_SetTevColorOp(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

static void chan_unlit(u8 chan) {
    GX_SetChanCtrl(chan == GX_COLOR0A0 ? GX_COLOR0 : GX_COLOR1, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(chan == GX_COLOR0A0 ? GX_ALPHA0 : GX_ALPHA1, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
}

static void chan_lambert(void) {
    GX_SetChanCtrl(GX_COLOR0, GX_ENABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHT0, GX_DF_CLAMP, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanAmbColor(GX_COLOR0A0, s_amb);
}

// adds the highlight on top of whatever the first `stages` tev stages produced
static void gloss_stage(u8 stages, u8 coord) {
    u8 st = GX_TEVSTAGE0 + stages, tc = GX_TEXCOORD0 + coord;
    GX_SetTexCoordGen2(tc, GX_TG_MTX3x4, GX_TG_NRM, GX_TEXMTX2, GX_TRUE, GX_DTTMTX1);
    tex_bind(&s_tex_gloss, GX_TEXMAP7);
    // the lobe takes the sun's colour, so highlights warm up at golden hour and dim at night
    GXColor k = color_scale(s_sun_col, s_gloss);
    GX_SetTevKColor(GX_KCOLOR1, k);
    GX_SetTevKColorSel(st, GX_TEV_KCSEL_K1);
    GX_SetTevOrder(st, tc, GX_TEXMAP7, GX_COLORNULL);
    GX_SetTevSwapMode(st, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(st, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_CPREV);
    GX_SetTevAlphaIn(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevColorOp(st, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(st, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

// every material ends here: `stages` and `coords` are what it set up itself
static void finish_material(u8 stages, u8 coords) {
    if (s_gloss > 0) { gloss_stage(stages, coords); stages++; coords++; }
    GX_SetNumTexGens(coords);
    GX_SetNumTevStages(stages);
}

static void setup_toon(GXColor tint) {
    GX_SetNumChans(2);
    chan_unlit(GX_COLOR0A0);
    GX_SetChanCtrl(GX_COLOR1, GX_ENABLE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT0, GX_DF_CLAMP, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA1, GX_DISABLE, GX_SRC_REG, GX_SRC_REG, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanMatColor(GX_COLOR1A1, WHITE);
    GX_SetChanAmbColor(GX_COLOR1A1, s_amb);
    // colour-driven coords have to come after matrix-driven ones, so gloss takes slot 0 when on
    bool gl = s_gloss > 0;
    u8 ramp = gl ? GX_TEXCOORD1 : GX_TEXCOORD0;
    GX_SetTexCoordGen(ramp, GX_TG_SRTG, GX_TG_COLOR1, GX_IDENTITY);
    tex_bind(&g_tex_ramp, GX_TEXMAP0);
    tev_modulate_stage(GX_TEVSTAGE0, ramp, GX_TEXMAP0, GX_COLOR0A0);
    tev_konst_stage(GX_TEVSTAGE1, tint);
    if (gl) gloss_stage(2, 0);
    GX_SetNumTexGens(gl ? 2 : 1);
    GX_SetNumTevStages(gl ? 3 : 2);
}

static void draw_dl(const Mesh* m) {
    GX_CallDispList(m->dl, m->dl_size);
    s_tris += m->ntris;
    s_draws++;
}

// shadow pass: whatever the caller meant to draw becomes a flat white silhouette
static void draw_silhouette(const Mesh* m, Mtx model) {
    gfx_load_model(model);
    bind_mesh(m, false);
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0, GX_DISABLE, GX_SRC_REG, GX_SRC_REG, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_REG, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanMatColor(GX_COLOR0A0, WHITE);
    GX_SetNumTexGens(0);
    GX_SetNumTevStages(1);
    tev_modulate_stage(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    draw_dl(m);
}

void gfx_draw(const Mesh* m, Mtx model, GXColor tint) {
    if (!m || !m->dl_size) return;
    if (s_shadow_pass) { draw_silhouette(m, model); return; }
    gfx_load_model(model);
    bind_mesh(m, false);
    setup_toon(tint);
    draw_dl(m);
}

void gfx_draw_outlined(const Mesh* m, Mtx model, GXColor tint, GXColor outline) {
    if (!m || !m->dl_size) return;
    gfx_draw(m, model, tint);
    if (!m->hull || s_shadow_pass) return;
    bind_mesh(m, true);
    GX_SetNumChans(1);
    chan_unlit(GX_COLOR0A0);
    GX_SetNumTexGens(0);
    GX_SetNumTevStages(1);
    GX_SetTevKColor(GX_KCOLOR0, outline);
    GX_SetTevKColorSel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    GX_SetTevKAlphaSel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_KONST);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gfx_cull(GX_CULL_FRONT);
    draw_dl(m);
    gfx_cull(GX_CULL_BACK);
}

void gfx_draw_soft(const Mesh* m, Mtx model, GXColor tint) {
    if (!m || !m->dl_size) return;
    if (s_shadow_pass) { draw_silhouette(m, model); return; }
    gfx_load_model(model);
    bind_mesh(m, false);
    GX_SetNumChans(1);
    chan_lambert();
    tev_modulate_stage(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    finish_material(tint_stage(GX_TEVSTAGE1, tint), 0);
    draw_dl(m);
}

void gfx_draw_unlit(const Mesh* m, Mtx model, GXColor tint) {
    if (!m || !m->dl_size) return;
    if (s_shadow_pass) { draw_silhouette(m, model); return; }
    gfx_load_model(model);
    bind_mesh(m, false);
    GX_SetNumChans(1);
    chan_unlit(GX_COLOR0A0);
    tev_modulate_stage(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    finish_material(tint_stage(GX_TEVSTAGE1, tint), 0);
    draw_dl(m);
}

// base * detail * 2, so a mid-grey detail texel leaves the base unchanged. the detail layer
// repeats detail_scale times faster: texture up close without visible tiling far away
void gfx_draw_tex2(const Mesh* m, Mtx model, const Texture* base, const Texture* detail, float detail_scale,
                   GXColor tint, bool lit) {
    if (!m || !m->dl_size || !m->has_uv) return;
    if (s_shadow_pass) { draw_silhouette(m, model); return; }
    gfx_load_model(model);
    bind_mesh(m, false);
    GX_SetNumChans(1);
    if (lit) chan_lambert();
    else chan_unlit(GX_COLOR0A0);
    Mtx sc;
    guMtxScale(sc, detail_scale, detail_scale, 1.0f);
    GX_LoadTexMtxImm(sc, GX_TEXMTX0, GX_MTX2x4);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0);
    tex_bind(base, GX_TEXMAP0);
    tex_bind(detail, GX_TEXMAP1);
    tev_modulate_stage(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP1, GX_COLORNULL);
    GX_SetTevSwapMode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_CPREV, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    finish_material(tint_stage(GX_TEVSTAGE2, tint), 2);
    draw_dl(m);
}

// cutouts need the depth test after texturing so discarded texels don't write depth
void gfx_alpha_cutout(bool on) {
    GX_SetZCompLoc(on ? GX_FALSE : GX_TRUE);
    GX_SetAlphaCompare(GX_GREATER, on ? 127 : 0, GX_AOP_AND, GX_ALWAYS, 0);
}

void gfx_draw_tex(const Mesh* m, Mtx model, const Texture* t, GXColor tint, bool lit) {
    if (!m || !m->dl_size || !m->has_uv) return;
    if (s_shadow_pass) { draw_silhouette(m, model); return; }
    gfx_load_model(model);
    bind_mesh(m, false);
    GX_SetNumChans(1);
    if (lit) chan_lambert();
    else chan_unlit(GX_COLOR0A0);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    tex_bind(t, GX_TEXMAP0);
    tev_modulate_stage(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    finish_material(tint_stage(GX_TEVSTAGE1, tint), 1);
    draw_dl(m);
}

// direct-mode textured quads in view space share this setup
static void setup_direct_tex(const Texture* t) {
    s_draws++;
    Mtx id;
    guMtxIdentity(id);
    GX_LoadPosMtxImm(id, GX_PNMTX1);
    GX_SetCurrentMtx(GX_PNMTX1);
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GX_SetNumChans(1);
    chan_unlit(GX_COLOR0A0);
    GX_SetNumTexGens(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    tex_bind(t, GX_TEXMAP0);
    GX_SetNumTevStages(1);
    tev_modulate_stage(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
}

static void vtx(V3 p, GXColor c, float u, float v) {
    GX_Position3f32(p.x, p.y, p.z);
    GX_Color4u8(c.r, c.g, c.b, c.a);
    GX_TexCoord2f32(u, v);
}

void gfx_shadow_blob(V3 pos, float radius, float alpha) {
    if (alpha <= 0.01f || s_shadow_pass) return;
    setup_direct_tex(&g_tex_dot);
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    GXColor c = rgba(20, 24, 60, (u8)(saturate(alpha) * 150));
    float y = pos.y + 0.03f;
    V3 q[4] = {{pos.x - radius, y, pos.z - radius}, {pos.x + radius, y, pos.z - radius},
               {pos.x + radius, y, pos.z + radius}, {pos.x - radius, y, pos.z + radius}};
    GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
    for (int i = 0; i < 4; i++) {
        guVector v;
        guVecMultiply(s_view, &q[i], &v);
        vtx(v, c, (i == 1 || i == 2) ? 1 : 0, (i >= 2) ? 1 : 0);
    }
    GX_End();
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

void gfx_billboard(V3 pos, float w, float h, float angle, GXColor c, const Texture* tex) {
    if (s_shadow_pass) return;
    setup_direct_tex(tex ? tex : &g_tex_dot);
    guVector v;
    guVecMultiply(s_view, &pos, &v);
    float cs = cosf(angle), sn = sinf(angle), hw = w * 0.5f, hh = h * 0.5f;
    static const float corner[4][2] = {{-1, 1}, {1, 1}, {1, -1}, {-1, -1}};
    GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
    for (int i = 0; i < 4; i++) {
        float x = corner[i][0] * hw, y = corner[i][1] * hh;
        V3 p = v3(v.x + x * cs - y * sn, v.y + x * sn + y * cs, v.z);
        vtx(p, c, corner[i][0] > 0 ? 1 : 0, corner[i][1] > 0 ? 0 : 1);
    }
    GX_End();
}

// many quads sharing one texture in a single draw: particles, decals, crowds of sprites
static int s_quads_left;

void gfx_quads_begin(const Texture* tex, int count) {
    s_quads_left = 0;
    if (count <= 0 || s_shadow_pass) return;
    if (count > 16383) count = 16383;
    setup_direct_tex(tex ? tex : &g_tex_dot);
    GX_Begin(GX_QUADS, GX_VTXFMT1, count * 4);
    s_quads_left = count;
    s_tris += count * 2;
}

void gfx_quad(V3 pos, float w, float h, float angle, GXColor c) {
    if (s_quads_left <= 0) return;
    s_quads_left--;
    guVector v;
    guVecMultiply(s_view, &pos, &v);
    float cs = cosf(angle), sn = sinf(angle), hw = w * 0.5f, hh = h * 0.5f;
    static const float corner[4][2] = {{-1, 1}, {1, 1}, {1, -1}, {-1, -1}};
    for (int i = 0; i < 4; i++) {
        float x = corner[i][0] * hw, y = corner[i][1] * hh;
        vtx(v3(v.x + x * cs - y * sn, v.y + x * sn + y * cs, v.z), c, corner[i][0] > 0 ? 1 : 0, corner[i][1] > 0 ? 0 : 1);
    }
}

void gfx_quad_ground(V3 pos, float rx, float rz, GXColor c) {
    if (s_quads_left <= 0) return;
    s_quads_left--;
    V3 q[4] = {{pos.x - rx, pos.y, pos.z - rz}, {pos.x + rx, pos.y, pos.z - rz},
               {pos.x + rx, pos.y, pos.z + rz}, {pos.x - rx, pos.y, pos.z + rz}};
    for (int i = 0; i < 4; i++) {
        guVector v;
        guVecMultiply(s_view, &q[i], &v);
        vtx(v, c, (i == 1 || i == 2) ? 1 : 0, (i >= 2) ? 1 : 0);
    }
}

void gfx_quads_end(void) {
    // gx needs exactly the promised vertex count; pad with degenerate quads if the caller came up short
    for (; s_quads_left > 0; s_quads_left--)
        for (int i = 0; i < 4; i++) vtx(v3(0, 0, 0), rgba(0, 0, 0, 0), 0, 0);
    GX_End();
}

// ---------------------------------------------------------------- render targets

// a texture the gpu writes by copying part of the frame buffer
static void target_create(Texture* t, int w, int h, u8 fmt, bool bilinear) {
    t->w = w; t->h = h; t->fmt = fmt;
    t->size = GX_GetTexBufferSize(w, h, fmt, GX_FALSE, 0);
    t->data = alloc32(t->size);
    DCFlushRange(t->data, t->size);
    GX_InitTexObj(&t->obj, t->data, w, h, fmt, GX_CLAMP, GX_CLAMP, GX_FALSE);
    if (!bilinear) GX_InitTexObjFilterMode(&t->obj, GX_NEAR, GX_NEAR);
}

// copies the top-left sw x sh pixels of the frame buffer into t (at half size when halve is set).
// copy_fmt is usually t's own format; intensity copies go through video-range luma (black
// arrives as 16), so coverage masks copy the red channel instead
static void target_grab(Texture* t, u32 copy_fmt, int sw, int sh, bool halve, bool clear) {
    // the copy's clear honours the write masks, and the deflicker filter would blur the result
    GX_SetZMode(GX_TRUE, GX_ALWAYS, GX_TRUE);
    GX_SetColorUpdate(GX_TRUE);
    GX_SetCopyFilter(GX_FALSE, g_rmode->sample_pattern, GX_FALSE, g_rmode->vfilter);
    GX_SetTexCopySrc(0, 0, sw, sh);
    GX_SetTexCopyDst(halve ? sw / 2 : sw, halve ? sh / 2 : sh, copy_fmt, halve ? GX_TRUE : GX_FALSE);
    GX_SetCopyClear(s_clear, GX_MAX_Z24);
    GX_CopyTex(t->data, clear ? GX_TRUE : GX_FALSE);
    GX_PixModeSync();
    GX_InvalidateTexAll();
    GX_SetCopyFilter(g_rmode->aa, g_rmode->sample_pattern, GX_TRUE, g_rmode->vfilter);
}

// pixel-space 2d over the whole frame buffer, for full-screen passes
static void pixel_space_begin(void) {
    int W = g_rmode->fbWidth, H = g_rmode->efbHeight;
    Mtx44 o;
    Mtx id;
    guOrtho(o, 0, H, 0, W, 0, 1);
    GX_LoadProjectionMtx(o, GX_ORTHOGRAPHIC);
    guMtxIdentity(id);
    GX_LoadPosMtxImm(id, GX_PNMTX1);
    GX_SetCurrentMtx(GX_PNMTX1);
    GX_SetViewport(0, 0, W, H, 0, 1);
    GX_SetScissor(0, 0, W, H);
    GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
    GX_SetCullMode(GX_CULL_NONE);
    GX_SetFog(GX_FOG_NONE, 0, 1, 0.1f, 1, BLACK);
    GX_SetZCompLoc(GX_TRUE);
    GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    gfx_blend(BLEND_OFF);
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GX_SetNumChans(1);
    chan_unlit(GX_COLOR0A0);
}

static void pixel_quad(float x, float y, float w, float h, GXColor c) {
    GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
    vtx(v3(x, y, -0.5f), c, 0, 0);
    vtx(v3(x + w, y, -0.5f), c, 1, 0);
    vtx(v3(x + w, y + h, -0.5f), c, 1, 1);
    vtx(v3(x, y + h, -0.5f), c, 0, 1);
    GX_End();
    s_draws++;
}

// one plain textured stage: texture times vertex colour
static void pixel_tex(const Texture* t) {
    GX_SetNumTexGens(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    tex_bind(t, GX_TEXMAP0);
    GX_SetNumTevStages(1);
    tev_modulate_stage(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
}

// ---------------------------------------------------------------- real shadows

// each caster is drawn as a silhouette from the sun's side into a corner of the frame buffer,
// copied to a small texture, and that texture is projected onto the ground along the sun ray
#define SHADOW_PX 64
typedef struct { V3 c, right, up, dir; float r; } ShadowSlot;
static Texture s_shadow_tex[GFX_SHADOW_SLOTS];
static ShadowSlot s_shadow[GFX_SHADOW_SLOTS];
static int s_shadow_count, s_shadow_cur = -1;
static Camera s_shadow_saved_cam;
static float s_shadow_saved_vp[4];

static void shadow_frame_reset(void) { s_shadow_count = 0; s_shadow_cur = -1; s_shadow_pass = false; }

bool gfx_in_shadow_pass(void) { return s_shadow_pass; }

// a low sun would throw shadows across the whole arena; cap their length at about the caster's height
static V3 shadow_dir(void) {
    V3 d = v3_norm(s_sun_dir);
    float flat = sqrtf(d.x * d.x + d.z * d.z);
    if (d.y > -0.85f * flat) d.y = -0.85f * flat;
    if (flat < 1e-4f && d.y > -1e-4f) d = v3(0, -1, 0);
    return v3_norm(d);
}

int gfx_shadow_begin(V3 center, float radius) {
    if (s_shadow_pass || s_shadow_count >= GFX_SHADOW_SLOTS || radius <= 0) return -1;
    int slot = s_shadow_count++;
    ShadowSlot* sh = &s_shadow[slot];
    s_shadow_cur = slot;
    s_shadow_saved_cam = s_cam;
    memcpy(s_shadow_saved_vp, s_vp, sizeof s_vp);

    sh->dir = shadow_dir();
    sh->c = center;
    sh->r = radius * 1.12f;   // margin so the silhouette never touches the texture edge
    V3 up0 = fabsf(sh->dir.y) > 0.95f ? v3(0, 0, 1) : v3(0, 1, 0);
    V3 eye = v3_sub(center, v3_scale(sh->dir, sh->r * 4));
    guLookAt(s_view, &eye, &up0, &center);
    sh->right = v3(s_view[0][0], s_view[0][1], s_view[0][2]);
    sh->up = v3(s_view[1][0], s_view[1][1], s_view[1][2]);
    Mtx44 o;
    guOrtho(o, sh->r, -sh->r, -sh->r, sh->r, 0.05f, sh->r * 8);
    GX_LoadProjectionMtx(o, GX_ORTHOGRAPHIC);
    GX_SetViewport(0, 0, SHADOW_PX, SHADOW_PX, 0, 1);
    GX_SetScissor(0, 0, SHADOW_PX, SHADOW_PX);
    GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
    GX_SetFog(GX_FOG_NONE, 0, 1, 0.1f, 1, BLACK);
    gfx_blend(BLEND_OFF);
    gfx_cull(GX_CULL_NONE);
    gfx_alpha_cutout(false);

    // black backdrop, drawn in view space right in front of the light camera
    setup_direct_tex(&g_tex_white);
    float z = -sh->r * 2, r = sh->r;
    GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
    vtx(v3(-r, -r, z), BLACK, 0, 0);
    vtx(v3(r, -r, z), BLACK, 1, 0);
    vtx(v3(r, r, z), BLACK, 1, 1);
    vtx(v3(-r, r, z), BLACK, 0, 1);
    GX_End();
    s_shadow_pass = true;
    return slot;
}

void gfx_shadow_end(void) {
    if (!s_shadow_pass) return;
    s_shadow_pass = false;
    target_grab(&s_shadow_tex[s_shadow_cur], GX_CTF_R8, SHADOW_PX, SHADOW_PX, false, true);
    s_shadow_cur = -1;
    gfx_viewport(s_shadow_saved_vp[0], s_shadow_saved_vp[1], s_shadow_saved_vp[2], s_shadow_saved_vp[3]);
    gfx_camera(&s_shadow_saved_cam);
}

void gfx_shadow_cast(int slot, float ground_y, float strength) {
    if (slot < 0 || slot >= s_shadow_count || strength <= 0.01f || s_shadow_pass) return;
    const ShadowSlot* sh = &s_shadow[slot];
    if (sh->dir.y > -1e-3f) return;
    setup_direct_tex(&s_shadow_tex[slot]);
    // colour is the shadow tint alone; the silhouette only supplies coverage
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_RASC);
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    gfx_cull(GX_CULL_NONE);
    GXColor c = rgba(18, 22, 52, (u8)(saturate(strength) * 255));
    static const float uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    float y = ground_y + 0.03f;
    GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
    for (int i = 0; i < 4; i++) {
        float a = (2 * uv[i][0] - 1) * sh->r, b = (1 - 2 * uv[i][1]) * sh->r;
        V3 p = v3_add(sh->c, v3_add(v3_scale(sh->right, a), v3_scale(sh->up, b)));
        float t = (y - p.y) / sh->dir.y;
        V3 g = v3_add(p, v3_scale(sh->dir, t));
        guVector v;
        guVecMultiply(s_view, &g, &v);
        vtx(v, c, uv[i][0], uv[i][1]);
    }
    GX_End();
    s_tris += 2;
    gfx_cull(GX_CULL_BACK);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

// ---------------------------------------------------------------- glow

// bright parts of the finished 3d scene bleed light into their surroundings. the scene is copied
// at half size, thresholded and blurred in a corner of the frame buffer (saved and put back
// afterwards), then laid over the frame with a screen blend
static Texture s_bl_half, s_bl_save, s_bl_a, s_bl_b;

static void post_init(void) {
    int W = g_rmode->fbWidth, H = 528;   // tallest frame buffer any video mode uses
    target_create(&s_bl_half, W / 2, H / 2, GX_TF_RGB565, true);
    target_create(&s_bl_save, W / 4, H / 4, GX_TF_RGBA8, false);
    target_create(&s_bl_a, W / 8, H / 8, GX_TF_RGB565, true);
    target_create(&s_bl_b, W / 8, H / 8, GX_TF_RGB565, true);
    for (int i = 0; i < GFX_SHADOW_SLOTS; i++) target_create(&s_shadow_tex[i], SHADOW_PX, SHADOW_PX, GX_TF_I8, true);
}

void gfx_gloss(float amount) { s_gloss = saturate(amount); }
void gfx_bloom(float amount) { s_bloom = saturate(amount); }

// four diagonal taps, each already a bilinear average of four texels
static void blur_into_corner(const Texture* src, float spread, float w, float h) {
    static const float sx[4] = {-1, 1, -1, 1}, sy[4] = {-1, -1, 1, 1};
    tex_bind(src, GX_TEXMAP0);
    GX_SetNumTexGens(4);
    GX_SetNumTevStages(4);
    for (int i = 0; i < 4; i++) {
        Mtx m;
        guMtxIdentity(m);
        m[0][3] = sx[i] * spread / src->w;
        m[1][3] = sy[i] * spread / src->h;
        GX_LoadTexMtxImm(m, GX_TEXMTX0 + i * 3, GX_MTX2x4);
        GX_SetTexCoordGen(GX_TEXCOORD0 + i, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0 + i * 3);
        u8 st = GX_TEVSTAGE0 + i;
        GX_SetTevOrder(st, GX_TEXCOORD0 + i, GX_TEXMAP0, GX_COLORNULL);
        GX_SetTevSwapMode(st, GX_TEV_SWAP0, GX_TEV_SWAP0);
        GX_SetTevKColorSel(st, GX_TEV_KCSEL_1_4);
        GX_SetTevKAlphaSel(st, GX_TEV_KASEL_1);
        GX_SetTevColorIn(st, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, i ? GX_CC_CPREV : GX_CC_ZERO);
        GX_SetTevAlphaIn(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
        GX_SetTevColorOp(st, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        GX_SetTevAlphaOp(st, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    }
    pixel_quad(0, 0, w, h, WHITE);
}

void gfx_post(void) {
    if (s_post_done) return;
    s_post_done = true;
    if (s_bloom <= 0.01f || s_tris == 0 || s_shadow_pass) return;
    int W = g_rmode->fbWidth, H = g_rmode->efbHeight;
    int qw = W / 4, qh = H / 4, ew = W / 8, eh = H / 8;
    // the targets were sized for the tallest mode; tell gx the size this mode really copies
    GX_InitTexObj(&s_bl_half.obj, s_bl_half.data, W / 2, H / 2, GX_TF_RGB565, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObj(&s_bl_save.obj, s_bl_save.data, qw, qh, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObjFilterMode(&s_bl_save.obj, GX_NEAR, GX_NEAR);
    GX_InitTexObj(&s_bl_a.obj, s_bl_a.data, ew, eh, GX_TF_RGB565, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObj(&s_bl_b.obj, s_bl_b.data, ew, eh, GX_TF_RGB565, GX_CLAMP, GX_CLAMP, GX_FALSE);
    s_bl_a.w = s_bl_b.w = ew; s_bl_a.h = s_bl_b.h = eh;

    target_grab(&s_bl_half, GX_TF_RGB565, W, H, true, false);
    target_grab(&s_bl_save, GX_TF_RGBA8, qw, qh, false, false);
    pixel_space_begin();

    // bright pass at quarter size: (scene - threshold) * 2
    pixel_tex(&s_bl_half);
    GX_SetTevKColor(GX_KCOLOR2, rgb(170, 170, 170));
    GX_SetTevKColorSel(GX_TEVSTAGE0, GX_TEV_KCSEL_K2);
    GX_SetTevKAlphaSel(GX_TEVSTAGE0, GX_TEV_KASEL_1);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_KONST, GX_CC_ZERO, GX_CC_ZERO, GX_CC_TEXC);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_SUB, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    pixel_quad(0, 0, qw, qh, WHITE);
    target_grab(&s_bl_a, GX_TF_RGB565, qw, qh, true, false);
    pixel_space_begin();

    // two blur passes at an eighth of the frame, widening the kernel
    blur_into_corner(&s_bl_a, 1.5f, ew, eh);
    target_grab(&s_bl_b, GX_TF_RGB565, ew, eh, false, false);
    pixel_space_begin();
    blur_into_corner(&s_bl_b, 2.5f, ew, eh);
    target_grab(&s_bl_a, GX_TF_RGB565, ew, eh, false, false);
    pixel_space_begin();

    // put the borrowed corner back exactly, then lay the glow over the whole frame
    pixel_tex(&s_bl_save);
    pixel_quad(0, 0, qw, qh, WHITE);
    pixel_tex(&s_bl_a);
    GX_SetBlendMode(GX_BM_BLEND, GX_BL_INVDSTCLR, GX_BL_ONE, GX_LO_CLEAR);
    u8 k = (u8)(s_bloom * 255);
    pixel_quad(0, 0, W, H, rgba(k, k, k, 255));

    gfx_blend(BLEND_OFF);
    gfx_alpha_cutout(false);
    gfx_viewport_full();
    gfx_depth(true, true);
    gfx_cull(GX_CULL_BACK);
}

// ---------------------------------------------------------------- insets

void d2_begin(void);

static void inset_open(float x, float y, float w, float h, bool round) {
    gfx_viewport(x, y, w, h);
    float sx = g_rmode->fbWidth / UI_W, sy = g_rmode->efbHeight / UI_H;
    Mtx44 ortho;
    guOrtho(ortho, 0, 1, 0, 1, 0, 1);
    GX_LoadProjectionMtx(ortho, GX_ORTHOGRAPHIC);
    setup_direct_tex(&g_tex_white);
    GX_SetZMode(GX_TRUE, GX_ALWAYS, GX_TRUE);
    GX_SetColorUpdate(GX_FALSE);
    // a pinned depth range resets z in this rect only: a round one goes near first, then its disc far
    if (round) GX_SetViewport(x * sx, y * sy, w * sx, h * sy, 0.0f, 0.0f);
    for (int k = round ? 0 : 1; k < 2; k++) {
        if (k) GX_SetViewport(x * sx, y * sy, w * sx, h * sy, 1.0f, 1.0f);
        if (k && round) {
            enum { SEG = 32 };
            GX_Begin(GX_TRIANGLEFAN, GX_VTXFMT1, SEG + 2);
            vtx(v3(0.5f, 0.5f, -0.5f), WHITE, 0, 0);
            for (int i = 0; i <= SEG; i++) {
                float a = TAU_F * (i % SEG) / SEG;
                vtx(v3(0.5f + 0.5f * sinf(a), 0.5f + 0.5f * cosf(a), -0.5f), WHITE, 0, 0);
            }
            GX_End();
            break;
        }
        GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
        vtx(v3(0, 0, -0.5f), WHITE, 0, 0);
        vtx(v3(1, 0, -0.5f), WHITE, 1, 0);
        vtx(v3(1, 1, -0.5f), WHITE, 1, 1);
        vtx(v3(0, 1, -0.5f), WHITE, 0, 1);
        GX_End();
    }
    GX_SetColorUpdate(GX_TRUE);
    gfx_viewport(x, y, w, h);
    gfx_depth(true, true);
    gfx_cull(GX_CULL_BACK);
    gfx_blend(BLEND_OFF);
}

void gfx_inset_begin(float x, float y, float w, float h) { inset_open(x, y, w, h, false); }
void gfx_inset_round(float cx, float cy, float r) { inset_open(cx - r, cy - r, r * 2, r * 2, true); }

void gfx_inset_end(void) {
    gfx_viewport_full();
    d2_begin();
}
