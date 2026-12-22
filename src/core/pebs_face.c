// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// peb faces from shared sprites: every feature (eyes per style and expression, irises per
// colour, brows, mouths, skin details) is rasterized once at boot into a small mipmapped
// texture. the head shader places them with texture matrices, so expressions, blinks, gaze
// and v2 placement never rasterize, upload or allocate anything after boot
#include "pebs_internal.h"
#include "app.h"
#include "draw2d.h"
#include "test.h"

#include <ogc/lwp_watchdog.h>

typedef struct { GXTexObj obj; u16 w, h; u8 ok, line; float cx, cy, hw, hh; } Sprite;

enum { ES_OPEN, ES_HAPPY, ES_WIDE, ES_SAD, ES_DET, ES_SLEEPY, ES_STYLED };
enum { EC_BLINK, EC_ARC, EC_CHEVRON, EC_SPIRAL, EC_COUNT };
enum { MX_HAPPY, MX_GRIN, MX_O, MX_SAD, MX_DET, MX_WAVE, MX_SLEEPY, MX_WINK, MX_SHOUT, MX_COUNT };
enum { XS_BLUSH, XS_FRECKLES, XS_BOTH, XS_LINES, XS_MOLE, XS_NOSE6, XS_NOSE7, XS_COUNT };
#define PUPILS (2 * PEB_EYE_COLORS + 2)
#define NMOUTH (FR_MOUTH_STYLES + MX_COUNT)

static const u8 ES_FACE[ES_STYLED] = {FR_AUTO, FR_HAPPY, FR_SURPRISED, FR_SAD, FR_DETERMINED, FR_SLEEPY};
static const u8 MX_FACE[MX_COUNT] = {FR_HAPPY, FR_GRIN, FR_SURPRISED, FR_SAD, FR_DETERMINED, FR_DIZZY, FR_SLEEPY, FR_WINK, FR_SHOUT};
static const FrColor IRIS[PEB_EYE_COLORS][2] = {
    {{146, 98, 66, 255}, {70, 46, 36, 255}},     // brown
    {{104, 70, 50, 255}, {44, 30, 26, 255}},     // dark brown
    {{156, 126, 72, 255}, {84, 68, 42, 255}},    // hazel
    {{112, 138, 90, 255}, {50, 72, 52, 255}},    // green
    {{104, 138, 170, 255}, {44, 68, 98, 255}},   // blue
    {{134, 142, 150, 255}, {68, 74, 82, 255}},   // grey
    {{178, 124, 58, 255}, {98, 62, 30, 255}},    // amber
    {{66, 50, 44, 255}, {28, 22, 22, 255}},      // near black
};

static Sprite s_eye[FR_EYE_STYLES][ES_STYLED], s_closed[EC_COUNT], s_pupil[PUPILS], s_brow[FR_BROW_STYLES];
static Sprite s_mouth[NMOUTH], s_x[XS_COUNT], s_fh[2][FR_FH_COUNT], s_far, s_empty;   // s_fh: jaw, lip
static u8 *s_rgba, *s_mask, *s_work;
static int s_step;
static u32 s_bytes;
static float s_build_ms;

// ------------------------------------------------------------------ encoding

static void down4(u8* p, int w, int h) {
    int dw = w / 2, dh = h / 2;
    for (int y = 0; y < dh; y++)
        for (int x = 0; x < dw; x++)
            for (int c = 0; c < 4; c++) {
                const u8* s = p + ((y * 2) * w + x * 2) * 4 + c;
                p[(y * dw + x) * 4 + c] = (u8)((s[0] + s[4] + s[w * 4] + s[w * 4 + 4] + 2) >> 2);
            }
}

// clamp sampling must see nothing outside a sprite, at every mip level
static void border0(u8* p, int w, int h) {
    for (int x = 0; x < w; x++) { memset(&p[x * 4], 0, 4); memset(&p[((h - 1) * w + x) * 4], 0, 4); }
    for (int y = 0; y < h; y++) { memset(&p[(y * w) * 4], 0, 4); memset(&p[(y * w + w - 1) * 4], 0, 4); }
}

static void encode(u8* d, const u8* s, int w, int h, u8 fmt) {
    int bw = fmt == GX_TF_RGB5A3 || fmt == GX_TF_RGBA8 || fmt == GX_TF_IA8 ? 4 : 8, bh = fmt == GX_TF_I4 ? 8 : 4;
    for (int by = 0; by < h; by += bh)
        for (int bx = 0; bx < w; bx += bw, d += fmt == GX_TF_RGBA8 ? 64 : 0)
            for (int y = 0; y < bh; y++)
                for (int x = 0; x < bw; x++) {
                    int sx = bx + x < w ? bx + x : w - 1, sy = by + y < h ? by + y : h - 1;
                    const u8* t = s + (sy * w + sx) * 4;
                    if (fmt == GX_TF_RGB5A3) {
                        u16 v;
                        if (t[3] >= 0xe0) v = 0x8000 | ((t[0] >> 3) << 10) | ((t[1] >> 3) << 5) | (t[2] >> 3);
                        else v = ((t[3] >> 5) << 12) | ((t[0] >> 4) << 8) | ((t[1] >> 4) << 4) | (t[2] >> 4);
                        *d++ = v >> 8; *d++ = v & 0xff;
                    } else if (fmt == GX_TF_I8) {
                        *d++ = t[3];
                    } else if (fmt == GX_TF_RGBA8) {
                        u8* q = d + (y * 4 + x) * 2;
                        q[0] = t[3]; q[1] = t[0]; q[32] = t[1]; q[33] = t[2];
                    } else if (fmt == GX_TF_IA8) {
                        // tone without the coverage in it, so blended edges keep the strand's colour
                        *d++ = t[3];
                        *d++ = t[3] ? (u8)(t[0] * 255 / t[3]) : 190;
                    } else if (fmt == GX_TF_IA4) {
                        *d++ = (u8)((t[3] >> 4) << 4 | (t[0] >> 4));    // alpha = white, intensity = ink
                    } else {   // I4: two texels a byte, first in the high nibble
                        if (x & 1) d[-1] |= t[3] >> 4;
                        else *d++ = (u8)((t[3] >> 4) << 4);
                    }
                }
}

enum { SRC_RGBA, SRC_ALPHA, SRC_EYE };

static void store(Sprite* sp, int w, int h, u8 fmt, int src, float cx, float cy, float hw, float hh) {
    for (int i = 0; i < w * h; i++) {
        u8* o = &s_work[i * 4];
        const u8* c = &s_rgba[i * 4];
        if (src == SRC_RGBA) memcpy(o, c, 4);
        else if (src == SRC_ALPHA) o[0] = o[1] = o[2] = o[3] = c[3];
        else { o[0] = c[3]; o[1] = o[2] = 0; o[3] = s_mask[i]; }
    }
    int levels = 1;
    for (int lw = w / 2, lh = h / 2; lw >= 8 && lh >= 8 && levels < 4; lw /= 2, lh /= 2) levels++;
    u32 size = 0;
    for (int l = 0, lw = w, lh = h; l < levels; l++, lw /= 2, lh /= 2) size += GX_GetTexBufferSize(lw, lh, fmt, GX_FALSE, 0);
    u8* data = pebs_alloc(size, 32);
    u8* d = data;
    for (int l = 0, lw = w, lh = h; l < levels; l++) {
        border0(s_work, lw, lh);
        encode(d, s_work, lw, lh, fmt);
        d += GX_GetTexBufferSize(lw, lh, fmt, GX_FALSE, 0);
        if (l + 1 < levels) { down4(s_work, lw, lh); lw /= 2; lh /= 2; }
    }
    DCFlushRange(data, size);
    GX_InitTexObj(&sp->obj, data, w, h, fmt, GX_CLAMP, GX_CLAMP, levels > 1 ? GX_TRUE : GX_FALSE);
    if (levels > 1) GX_InitTexObjLOD(&sp->obj, GX_LIN_MIP_LIN, GX_LINEAR, 0, levels - 1, -0.3f, GX_FALSE, GX_TRUE, GX_ANISO_1);
    sp->w = (u16)w; sp->h = (u16)h; sp->ok = 1;
    sp->cx = cx; sp->cy = cy; sp->hw = hw; sp->hh = hh;
    s_bytes += size;
}

static void target(FaceTarget* t, int w, int h, float cx, float cy, float hw, float hh) {
    memset(t, 0, sizeof *t);
    t->w = w; t->h = h; t->rgba = s_rgba; t->mask = s_mask; t->planar = true;
    t->x0 = cx - hw; t->x1 = cx + hw; t->y0 = cy - hh; t->y1 = cy + hh;
    t->bold = 0.6f;
    fr_clear(t);
}

static void spec0(FaceSpec* f) {
    memset(f, 0, sizeof *f);
    f->brow = (FrColor){255, 255, 255, 255};
}

// ------------------------------------------------------------------ building (sliced)

#define N_EYE (FR_EYE_STYLES * ES_STYLED)
#define N_TOTAL (N_EYE + EC_COUNT + PUPILS + FR_BROW_STYLES + NMOUTH + XS_COUNT + 2 * FR_FH_COUNT + 2)

static bool line_mouth(int i) {
    if (i < FR_MOUTH_STYLES) return i == 0 || i == 2 || i == 3 || (i >= 7 && i <= 10);
    int x = i - FR_MOUTH_STYLES;
    return x == MX_SAD || x == MX_DET || x == MX_WAVE || x == MX_WINK;
}

static void build_one(int k) {
    FaceTarget t;
    FaceSpec f;
    spec0(&f);
    FrEyeMetrics m0;
    fr_eye_metrics(0, &m0);
    if (k < N_EYE) {
        int e = k / ES_STYLED, st = k % ES_STYLED;
        FrEyeMetrics m;
        fr_eye_metrics(e, &m);
        f.eyes = (u8)e;
        f.face = ES_FACE[st];
        target(&t, 64, 32, m.ex, m.ey, 0.28f, 0.15f);
        fr_eye_one(&f, false, &t);
        memset(s_rgba, 0, 64 * 32 * 4);
        fr_eye_one(&f, true, &t);
        store(&s_eye[e][st], 64, 32, GX_TF_IA4, SRC_EYE, m.ex, m.ey, 0.28f, 0.15f);
        return;
    }
    k -= N_EYE;
    if (k < EC_COUNT) {
        static const u8 face[EC_COUNT] = {FR_AUTO, FR_GRIN, FR_SHOUT, FR_DIZZY};
        f.face = face[k];
        f.blink = k == EC_BLINK;
        target(&t, 64, 32, m0.ex, m0.ey, 0.28f, 0.15f);
        fr_eye_one(&f, true, &t);
        memset(s_mask, 0, 64 * 32);
        store(&s_closed[k], 64, 32, GX_TF_IA4, SRC_EYE, m0.ex, m0.ey, 0.28f, 0.15f);
        return;
    }
    k -= EC_COUNT;
    if (k < PUPILS) {
        int kind = k < PEB_EYE_COLORS ? 0 : k < 2 * PEB_EYE_COLORS ? 2 : k == 2 * PEB_EYE_COLORS ? 1 : 3;
        int c = k % PEB_EYE_COLORS;
        target(&t, 32, 32, 0, 0, 0.105f, 0.105f);
        fr_pupil_col(kind, IRIS[c][0], IRIS[c][1], &t);
        store(&s_pupil[k], 32, 32, GX_TF_RGB5A3, SRC_RGBA, 0, 0, 0.105f, 0.105f);
        return;
    }
    k -= PUPILS;
    if (k < FR_BROW_STYLES) {
        float bx, by;
        fr_brow_center(0, &bx, &by);
        f.brows = (u8)k;
        target(&t, 64, 32, bx, by, 0.14f, 0.07f);
        fr_brow_one(&f, &t);
        store(&s_brow[k], 64, 32, GX_TF_I4, SRC_ALPHA, bx, by, 0.14f, 0.07f);
        return;
    }
    k -= FR_BROW_STYLES;
    if (k < NMOUTH) {
        if (k < FR_MOUTH_STYLES) f.mouth = (u8)k;
        else f.face = MX_FACE[k - FR_MOUTH_STYLES];
        bool line = line_mouth(k);
        float hh = line ? 0.075f : 0.16f;
        target(&t, 64, line ? 32 : 64, 0, FR_MOUTH_Y, line ? 0.15f : 0.16f, hh);
        fr_part(2, &f, &t);
        // painted lips are sheer: five bits of colour and three of alpha would speckle them
        bool lips = k == 6 || k == 11;
        store(&s_mouth[k], 64, line ? 32 : 64, line ? GX_TF_I8 : lips ? GX_TF_RGBA8 : GX_TF_RGB5A3, line ? SRC_ALPHA : SRC_RGBA, 0, FR_MOUTH_Y,
              line ? 0.15f : 0.16f, hh);
        s_mouth[k].line = line;
        return;
    }
    k -= NMOUTH;
    if (k < XS_COUNT) {
        Sprite* s = &s_x[k];
        float cy = m0.ey - 0.215f;
        switch (k) {
            case XS_BLUSH: case XS_FRECKLES: case XS_BOTH:
                f.extra = k == XS_BLUSH ? FR_BLUSH : k == XS_FRECKLES ? FR_FRECKLES : FR_BLUSH | FR_FRECKLES;
                target(&t, 128, 32, 0, cy, 0.53f, 0.13f);
                fr_extra(FR_X_CHEEKS, &f, &t);
                store(s, 128, 32, GX_TF_RGB5A3, SRC_RGBA, 0, cy, 0.53f, 0.13f);
                break;
            case XS_LINES:
                target(&t, 128, 64, 0, -0.245f, 0.55f, 0.32f);
                fr_extra(FR_X_LINES, &f, &t);
                store(s, 128, 64, GX_TF_I8, SRC_ALPHA, 0, -0.245f, 0.55f, 0.32f);
                break;
            case XS_MOLE:
                target(&t, 16, 16, 0.27f, FR_MOUTH_Y + 0.12f, 0.03f, 0.03f);
                fr_extra(FR_X_MOLE, &f, &t);
                store(s, 16, 16, GX_TF_I8, SRC_ALPHA, 0.27f, FR_MOUTH_Y + 0.12f, 0.03f, 0.03f);
                break;
            default:
                f.nose = k == XS_NOSE6 ? 6 : 7;
                target(&t, 32, 32, 0, m0.ey - 0.2f, 0.06f, 0.12f);
                fr_extra(FR_X_NOSE, &f, &t);
                store(s, 32, 32, GX_TF_I8, SRC_ALPHA, 0, m0.ey - 0.2f, 0.06f, 0.12f);
                break;
        }
        return;
    }
    k -= XS_COUNT;
    if (k < 2 * FR_FH_COUNT) {
        int lip = k & 1, kind = k >> 1;
        if (lip ? kind == FHS_STRAP : kind == FHS_STACHE) return;
        const FhWindow* w = lip ? &FH_LIP : &FH_JAW[kind == FR_FH_STUBBLE ? FHS_STRAP : kind];
        int tw = w->yaw > 1 ? 128 : 64;
        fr_fhair(kind, lip, tw, 64, w->yaw, w->top, w->bottom, s_rgba);
        store(&s_fh[lip][kind], tw, 64, GX_TF_IA8, SRC_RGBA, 0, 0, 1, 1);
        return;
    }
    k -= 2 * FR_FH_COUNT;
    if (k == 0) {
        // far faces are a few pixels: two dark eyes and a mouth line on one sprite
        f.eyes = 1;
        f.mouth = 3;
        f.bake_pupils = 1;
        target(&t, 32, 32, 0, -0.27f, 0.45f, 0.36f);
        t.bold = 1.0f;
        fr_part(0, &f, &t);
        fr_part(2, &f, &t);
        store(&s_far, 32, 32, GX_TF_RGB5A3, SRC_RGBA, 0, -0.27f, 0.45f, 0.36f);
    } else {
        memset(s_rgba, 0, 8 * 8 * 4);
        store(&s_empty, 8, 8, GX_TF_I4, SRC_ALPHA, 0, 0, 0.01f, 0.01f);
    }
}

// builds sprites for up to budget_us; true once every sprite exists
bool face_init_step(u32 budget_us) {
    if (s_step >= N_TOTAL) return true;
    if (!s_rgba) {
        s_rgba = pebs_alloc(128 * 64 * 4, 32);
        s_mask = pebs_alloc(128 * 64, 32);
        s_work = pebs_alloc(128 * 64 * 4, 32);
    }
    u64 t0 = gettime();
    while (s_step < N_TOTAL && ticks_to_microsecs(gettime() - t0) < budget_us) build_one(s_step++);
    s_build_ms += ticks_to_microsecs(gettime() - t0) / 1000.0f;
    if (s_step < N_TOTAL) return false;
    pebs_free(s_rgba, 128 * 64 * 4);
    pebs_free(s_mask, 128 * 64);
    pebs_free(s_work, 128 * 64 * 4);
    s_rgba = s_mask = s_work = NULL;
    GX_InvalidateTexAll();
    test_log("pebs: %d face sprites, %u KB, built in %.1f ms", N_TOTAL, (unsigned)(s_bytes / 1024), s_build_ms);
    return true;
}

void face_init(void) {
    while (!face_init_step(8000)) {}
}

// ------------------------------------------------------------------ placement

static void tev(u8 st, u8 tc, u8 map, u8 chan) {
    GX_SetTevDirect(st);
    GX_SetTevSwapMode(st, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevOrder(st, tc, map, chan);
}
static void cin(u8 st, u8 a, u8 b, u8 c, u8 d, u8 dst) {
    GX_SetTevColorIn(st, a, b, c, d);
    GX_SetTevColorOp(st, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, dst);
}
static void ain(u8 st, u8 a, u8 b, u8 c, u8 d, u8 dst) {
    GX_SetTevAlphaIn(st, a, b, c, d);
    GX_SetTevAlphaOp(st, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, dst);
}

// head uv -> sprite st for a sprite centred at (cx, cy) in face units, half size hw x hh,
// turned by th; m = -1 mirrors it (the right-hand copy of a left eye or brow)
static void place(u32 id, float cx, float cy, float hw, float hh, float th, float m) {
    float cosE = cosf(cy);
    float Au = 2 * FR_YAW_SPAN * cosE, Bu = -FR_YAW_SPAN * cosE, Av = -2 * FR_PITCH_SPAN, Bv = FR_PITCH_SPAN;
    float c = cosf(th), s = sinf(th), ox = Bu - cx, oy = Bv - cy;
    Mtx tm;
    memset(tm, 0, sizeof tm);
    tm[0][0] = c * m * Au / (2 * hw);
    tm[0][1] = s * Av / (2 * hw);
    tm[0][3] = 0.5f + (c * m * ox + s * oy) / (2 * hw);
    tm[1][0] = s * m * Au / (2 * hh);
    tm[1][1] = -c * Av / (2 * hh);
    tm[1][3] = 0.5f - (-s * m * ox + c * oy) / (2 * hh);
    GX_LoadTexMtxImm(tm, id, GX_MTX2x4);
}

static void place_sprite(u32 id, const Sprite* sp, float cx, float cy, float kx, float ky, float th, float m) {
    place(id, cx, cy, sp->hw * kx, sp->hh * ky, th, m);
}

static bool blink_now(const Peb* p, PebFace face) {
    if (face != FACE_AUTO && face != FACE_HAPPY && face != FACE_SAD && face != FACE_DETERMINED && face != FACE_SLEEPY)
        return false;
    u32 h = peb_hash(p);
    float period = face == FACE_SLEEPY ? 4.5f : 3.3f;
    float t = app_time() + (h % 1000) * 0.0137f;
    int k = (int)floorf(t / period);
    u32 r = (u32)k * 2654435761u ^ h;
    r ^= r >> 13; r *= 0x5bd1e995u; r ^= r >> 15;
    float off = (r & 0xffff) / 65535.0f * (period - 0.5f);
    float d = t - k * period - off;
    float len = face == FACE_SLEEPY ? 0.3f : 0.12f;
    if (d >= 0 && d < len) return true;
    if ((r >> 16) % 5 == 0 && d >= 0.22f && d < 0.22f + len) return true;
    return false;
}

// the sprite for one eye in this expression; closed shapes come from style 0, sized to fit
static const Sprite* eye_sprite(int style, PebFace face, int side, bool blink, float* kx) {
    *kx = 1;
    int st = ES_OPEN, cl = -1;
    switch (face) {
        case FACE_HAPPY: st = ES_HAPPY; break;
        case FACE_GRIN: cl = EC_ARC; break;
        case FACE_SURPRISED: st = ES_WIDE; break;
        case FACE_SAD: st = ES_SAD; break;
        case FACE_DETERMINED: st = ES_DET; break;
        case FACE_DIZZY: cl = EC_SPIRAL; break;
        case FACE_SLEEPY: st = ES_SLEEPY; break;
        case FACE_WINK: if (side > 0) cl = EC_ARC; else st = ES_HAPPY; break;
        case FACE_SHOUT: cl = EC_CHEVRON; break;
        default: break;
    }
    if (blink && cl < 0) cl = EC_BLINK;
    if (cl < 0) return &s_eye[style][st];
    FrEyeMetrics m, m0;
    fr_eye_metrics(style, &m);
    fr_eye_metrics(0, &m0);
    *kx = fmaxf(m.rx, 0.07f) / fmaxf(m0.rx, 0.07f);
    return &s_closed[cl];
}

static const Sprite* mouth_sprite(const Peb* p, PebFace face) {
    static const s8 MAP[FACE_COUNT] = {-1, MX_HAPPY, MX_GRIN, MX_O, MX_SAD, MX_DET, MX_WAVE, MX_SLEEPY, MX_WINK, MX_SHOUT};
    int x = face < FACE_COUNT ? MAP[face] : -1;
    return x < 0 ? &s_mouth[p->mouth % FR_MOUTH_STYLES] : &s_mouth[FR_MOUTH_STYLES + x];
}

static int pupil_index(const Peb* p, int kind) {
    int c = p->eye_color % PEB_EYE_COLORS;
    return kind == 0 ? c : kind == 2 ? PEB_EYE_COLORS + c : kind == 1 ? 2 * PEB_EYE_COLORS : 2 * PEB_EYE_COLORS + 1;
}

// loads every feature matrix and texture for pass 1 (eyes, pupils, brows, mouth)
typedef struct { bool white, line; } Feat;
static Feat features(const Peb* p, const Rig* r, PebFace face, bool blink, int mask) {
    int es = p->eyes % FR_EYE_STYLES;
    FrEyeMetrics m;
    fr_eye_metrics(es, &m);
    float esz = 1 + 0.045f * p->eye_size, ex = m.ex + 0.011f * p->eye_gap, ey = m.ey + 0.012f * p->eye_y;
    float tilt = 0.045f * p->eye_tilt;
    Feat ft = {m.white, false};
    for (int i = 0; i < 2; i++) {
        int side = i ? -1 : 1;
        float kx;
        const Sprite* e = (mask & 1) ? eye_sprite(es, face, side, blink, &kx) : (kx = 1, &s_empty);
        place_sprite(i ? GX_TEXMTX1 : GX_TEXMTX0, e, side * ex, ey, esz * kx, esz, tilt, (float)side);
        GX_LoadTexObj((GXTexObj*)&e->obj, i ? GX_TEXMAP2 : GX_TEXMAP1);
    }
    const Sprite* pu = &s_pupil[pupil_index(p, m.kind)];
    float lx = r ? clampf(r->look_x, -1, 1) * m.range_x * esz : 0, ly = r ? clampf(r->look_y, -1, 1) * m.range_y * esz : 0;
    float kx = m.prx / FR_PUPIL_RX * esz, ky = m.pry / FR_PUPIL_RY * esz;
    place_sprite(GX_TEXMTX3, pu, ex + lx, ey + ly, kx, ky, 0, 1);
    place_sprite(GX_TEXMTX4, pu, -ex + lx, ey + ly, kx, ky, 0, 1);
    GX_LoadTexObj((GXTexObj*)&pu->obj, GX_TEXMAP3);
    float bx, by;
    fr_brow_center(es, &bx, &by);
    bx += 0.011f * p->brow_gap;
    by += 0.012f * p->brow_y;
    float bsz = 1 + 0.05f * p->brow_size;
    const Sprite* b = (mask & 2) ? &s_brow[p->brows % FR_BROW_STYLES] : &s_empty;
    for (int i = 0; i < 2; i++) {
        int side = i ? -1 : 1;
        float dy, rot, arch;
        fr_brow_pose(face, side, &dy, &rot, &arch);
        place_sprite(i ? GX_TEXMTX6 : GX_TEXMTX5, b, side * bx, by + dy, bsz, bsz * (1 + arch * 8), -rot + 0.05f * p->brow_tilt, (float)side);
    }
    GX_LoadTexObj((GXTexObj*)&b->obj, GX_TEXMAP4);
    const Sprite* mo = (mask & 4) ? mouth_sprite(p, face) : &s_empty;
    float msz = 1 + 0.05f * p->mouth_size;
    place_sprite(GX_TEXMTX7, mo, mo->cx, mo->cy + 0.012f * p->mouth_y, msz, msz, 0, 1);
    GX_LoadTexObj((GXTexObj*)&mo->obj, GX_TEXMAP5);
    ft.line = mo->line;
    return ft;
}

// tev for pass 1: skin, then per eye white / clipped pupil / ink, two brows, the mouth.
// returns the next free stage
static u8 features_tev(const Feat* ft, GXColor skin, GXColor brow) {
    GX_SetTevKColor(GX_KCOLOR0, skin);
    GX_SetTevKColor(GX_KCOLOR1, rgb(52, 40, 44));
    GX_SetTevKColor(GX_KCOLOR2, brow);
    GX_SetTevKColor(GX_KCOLOR3, rgb(110, 52, 54));
    u8 st = GX_TEVSTAGE0;
    for (int i = 0; i < 2; i++) {
        u8 tce = i ? GX_TEXCOORD1 : GX_TEXCOORD0, map = i ? GX_TEXMAP2 : GX_TEXMAP1, tcp = i ? GX_TEXCOORD3 : GX_TEXCOORD2;
        // the white (dot styles keep skin), its coverage kept in a0 for the pupil
        tev(st, tce, map, GX_COLORNULL);
        GX_SetTevKColorSel(st, GX_TEV_KCSEL_K0);
        cin(st, i ? GX_CC_CPREV : GX_CC_KONST, ft->white ? GX_CC_ONE : GX_CC_KONST, GX_CC_TEXA, GX_CC_ZERO, GX_TEVPREV);
        ain(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_TEXA, GX_TEVREG0);
        st++;
        tev(st, tcp, GX_TEXMAP3, GX_COLORNULL);
        cin(st, GX_CC_ZERO, GX_CC_TEXC, GX_CC_A0, GX_CC_ZERO, GX_TEVREG1);
        ain(st, GX_CA_ZERO, GX_CA_TEXA, GX_CA_A0, GX_CA_ZERO, GX_TEVREG1);
        st++;
        tev(st, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLORNULL);
        cin(st, GX_CC_CPREV, GX_CC_ZERO, GX_CC_A1, GX_CC_C1, GX_TEVPREV);
        ain(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_TEVPREV);
        st++;
        tev(st, tce, map, GX_COLORNULL);
        GX_SetTevKColorSel(st, GX_TEV_KCSEL_K1);
        cin(st, GX_CC_CPREV, GX_CC_KONST, GX_CC_TEXC, GX_CC_ZERO, GX_TEVPREV);
        ain(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_TEVPREV);
        st++;
    }
    for (int i = 0; i < 2; i++) {
        tev(st, i ? GX_TEXCOORD5 : GX_TEXCOORD4, GX_TEXMAP4, GX_COLORNULL);
        GX_SetTevKColorSel(st, GX_TEV_KCSEL_K2);
        cin(st, GX_CC_CPREV, GX_CC_KONST, GX_CC_TEXA, GX_CC_ZERO, GX_TEVPREV);
        ain(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_TEVPREV);
        st++;
    }
    tev(st, GX_TEXCOORD6, GX_TEXMAP5, GX_COLORNULL);
    GX_SetTevKColorSel(st, GX_TEV_KCSEL_K3);
    if (ft->line) cin(st, GX_CC_CPREV, GX_CC_KONST, GX_CC_TEXA, GX_CC_ZERO, GX_TEVPREV);
    else cin(st, GX_CC_CPREV, GX_CC_ZERO, GX_CC_TEXA, GX_CC_TEXC, GX_TEVPREV);
    ain(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_TEVPREV);
    return st + 1;
}

static void feature_texgens(void) {
    static const u32 MTX[7] = {GX_TEXMTX0, GX_TEXMTX1, GX_TEXMTX3, GX_TEXMTX4, GX_TEXMTX5, GX_TEXMTX6, GX_TEXMTX7};
    for (int i = 0; i < 7; i++) GX_SetTexCoordGen(GX_TEXCOORD0 + i, GX_TG_MTX2x4, GX_TG_TEX0, MTX[i]);
}

// lighting: the shared toon ramp, then vertex shading with opaque alpha
static u8 light_tev(u8 st, u8 ramp_tc, bool opaque) {
    tev(st, ramp_tc, GX_TEXMAP0, GX_COLOR0A0);
    cin(st, GX_CC_ZERO, GX_CC_CPREV, GX_CC_TEXC, GX_CC_ZERO, GX_TEVPREV);
    ain(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV, GX_TEVPREV);
    st++;
    tev(st, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    cin(st, GX_CC_ZERO, GX_CC_CPREV, GX_CC_RASC, GX_CC_ZERO, GX_TEVPREV);
    ain(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, opaque ? GX_CA_RASA : GX_CA_APREV, GX_TEVPREV);
    return st + 1;
}

static void bind_head(const Mesh* m) {
    lean_dirty();
    lean_bind(m);
}

static void draw_head_dl(const Mesh* m) {
    GX_CallDispList(m->dl, m->dl_size);
    gfx_count(m->ntris, 1);
}

// skin details for pass 2, in draw order
typedef struct { const Sprite* s; GXColor k; } Layer2;
static int detail_layers(const Peb* p, Layer2* L) {
    int n = 0;
    u8 e = p->extra;
    if (e & (PEB_EXTRA_BLUSH | PEB_EXTRA_FRECKLES)) {
        int k = (e & PEB_EXTRA_BLUSH) && (e & PEB_EXTRA_FRECKLES) ? XS_BOTH : (e & PEB_EXTRA_BLUSH) ? XS_BLUSH : XS_FRECKLES;
        L[n++] = (Layer2){&s_x[k], WHITE};
    }
    if (e & PEB_EXTRA_LINES) L[n++] = (Layer2){&s_x[XS_LINES], rgb(120, 70, 56)};
    if ((p->flags & PEB_FLAG_MOLE) && n < 6) L[n++] = (Layer2){&s_x[XS_MOLE], rgb(92, 58, 48)};
    int ns = peb_nose_style(p);
    if (ns >= 6 && n < 6) L[n++] = (Layer2){&s_x[ns == 6 ? XS_NOSE6 : XS_NOSE7], rgb(132, 76, 62)};
    return n;
}

// pass 2: skin details composited premultiplied, lit, plus the sun-following gloss, blended
// over pass 1 on the same surface
static void detail_pass(const Peb* p, const Mesh* m, Mtx head_mtx) {
    Layer2 L[6];
    int n = detail_layers(p, L);
    // a hair larger than the first pass: another mesh over the same surface has to win the depth test
    Mtx k, big;
    guMtxScale(k, 1.0015f, 1.0015f, 1.0015f);
    mtx_mul(big, head_mtx, k);
    gfx_gloss(0.25f);
    gfx_draw(g_pm.dummy, big, WHITE);   // loads the gloss lookup, its texture and colour
    bind_head(m);
    static const u32 MTX[6] = {GX_TEXMTX0, GX_TEXMTX1, GX_TEXMTX3, GX_TEXMTX4, GX_TEXMTX5, GX_TEXMTX6};
    GX_SetTexCoordGen2(GX_TEXCOORD0, GX_TG_MTX3x4, GX_TG_NRM, GX_TEXMTX2, GX_TRUE, GX_DTTMTX1);
    u8 st = GX_TEVSTAGE0;
    tev(st, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLORNULL);
    cin(st, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_TEVPREV);
    ain(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_TEVPREV);
    st++;
    static const u8 KSEL[3] = {GX_TEV_KCSEL_K0, GX_TEV_KCSEL_K2, GX_TEV_KCSEL_K3};
    static const u8 KREG[3] = {GX_KCOLOR0, GX_KCOLOR2, GX_KCOLOR3};
    int nk = 0;
    GXColor kc[3];
    for (int i = 0; i < n; i++) {
        const Sprite* s = L[i].s;
        u8 tc = GX_TEXCOORD1 + i, map = GX_TEXMAP1 + i;
        GX_SetTexCoordGen(tc, GX_TG_MTX2x4, GX_TG_TEX0, MTX[i]);
        place_sprite(MTX[i], s, s->cx, s->cy, 1, 1, 0, 1);
        GX_LoadTexObj((GXTexObj*)&s->obj, map);
        tev(st, tc, map, GX_COLORNULL);
        GX_SetTevKAlphaSel(st, GX_TEV_KASEL_1);
        bool rgba = L[i].k.r == 255 && L[i].k.g == 255 && L[i].k.b == 255;
        int ki = -1;
        // layers in the same colour share one konst register
        for (int j = 0; j < nk; j++)
            if (!memcmp(&kc[j], &L[i].k, sizeof(GXColor))) ki = j;
        if (!rgba && ki < 0 && nk < 3) {
            ki = nk++;
            kc[ki] = L[i].k;
            GX_SetTevKColor(KREG[ki], L[i].k);
        }
        if (rgba || ki < 0) {
            cin(st, GX_CC_CPREV, GX_CC_ZERO, GX_CC_TEXA, GX_CC_TEXC, GX_TEVPREV);
        } else {
            GX_SetTevKColorSel(st, KSEL[ki]);
            cin(st, GX_CC_CPREV, GX_CC_KONST, GX_CC_TEXA, GX_CC_ZERO, GX_TEVPREV);
        }
        ain(st, GX_CA_APREV, GX_CA_KONST, GX_CA_TEXA, GX_CA_ZERO, GX_TEVPREV);
        st++;
    }
    u8 ramp = GX_TEXCOORD1 + n;
    GX_SetTexCoordGen(ramp, GX_TG_SRTG, GX_TG_COLOR1, GX_IDENTITY);
    tex_bind(&g_tex_ramp, GX_TEXMAP0);
    st = light_tev(st, ramp, false);
    // the gloss lobe on top, in the sun's colour (gfx primed k1 and map 7)
    tev(st, GX_TEXCOORD0, GX_TEXMAP7, GX_COLORNULL);
    GX_SetTevKColorSel(st, GX_TEV_KCSEL_K1);
    cin(st, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_CPREV, GX_TEVPREV);
    ain(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV, GX_TEVPREV);
    st++;
    GX_SetNumTexGens(2 + n);
    GX_SetNumTevStages(st - GX_TEVSTAGE0);
    GX_SetBlendMode(GX_BM_BLEND, GX_BL_ONE, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
    draw_head_dl(m);
    gfx_blend(BLEND_OFF);
    gfx_depth(true, true);
    gfx_gloss(0);
}

// ------------------------------------------------------------------ head draw

void face_draw_head(const Peb* p, const Rig* r, const Mesh* m, const Mesh* second, int lod, Mtx head_mtx, GXColor skin) {
    if (!m || !m->dl_size) return;
    if (gfx_in_shadow_pass()) { lean_draw(m, head_mtx, WHITE); return; }
    lean_load(head_mtx);
    bind_head(m);
    tex_bind(&g_tex_ramp, GX_TEXMAP0);
    if (lod == PL_FAR) {
        // a few pixels tall: one shared sprite for both eyes and the mouth
        place_sprite(GX_TEXMTX0, &s_far, 0, s_far.cy + 0.012f * p->eye_y, 1 + 0.03f * p->eye_gap, 1, 0, 1);
        GX_LoadTexObj(&s_far.obj, GX_TEXMAP1);
        GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0);
        GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_SRTG, GX_TG_COLOR1, GX_IDENTITY);
        GX_SetTevKColor(GX_KCOLOR0, skin);
        tev(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP1, GX_COLORNULL);
        GX_SetTevKColorSel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
        cin(GX_TEVSTAGE0, GX_CC_KONST, GX_CC_ZERO, GX_CC_TEXA, GX_CC_TEXC, GX_TEVPREV);
        ain(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_TEVPREV);
        u8 st = light_tev(GX_TEVSTAGE1, GX_TEXCOORD1, true);
        GX_SetNumTexGens(2);
        GX_SetNumTevStages(st - GX_TEVSTAGE0);
        draw_head_dl(m);
        return;
    }
    PebFace face = r->face;
    Feat ft = features(p, r, face, blink_now(p, face), 7);
    feature_texgens();
    GX_SetTexCoordGen(GX_TEXCOORD7, GX_TG_SRTG, GX_TG_COLOR1, GX_IDENTITY);
    u8 st = features_tev(&ft, skin, peb_brow_color(p));
    st = light_tev(st, GX_TEXCOORD7, true);
    GX_SetNumTexGens(8);
    GX_SetNumTevStages(st - GX_TEVSTAGE0);
    draw_head_dl(m);
    if (lod <= PL_FULL) detail_pass(p, second, head_mtx);
}

// ------------------------------------------------------------------ facial hair

// how far an open mouth takes the chin's hair down with it, in radians
static float jaw_drop(const Peb* p, PebFace face) {
    switch (face) {
        case FACE_HAPPY: return 0.02f;
        case FACE_GRIN: return 0.055f;
        case FACE_SURPRISED: return 0.045f;
        case FACE_SHOUT: return 0.115f;
        case FACE_AUTO: { int m = p->mouth % FR_MOUTH_STYLES; return m == 4 ? 0.035f : m == 1 ? 0.015f : 0; }
        default: return 0;
    }
}

static void fh_layer(const Mesh* m, Mtx head_mtx, const Sprite* s, float du, float dv, float ku, GXColor tint) {
    if (!m || !s->ok) return;
    Mtx t;
    memset(t, 0, sizeof t);
    t[0][0] = ku; t[0][3] = 0.5f - 0.5f * ku + du;
    t[1][1] = 1; t[1][3] = dv;
    GX_LoadTexMtxImm(t, GX_TEXMTX0, GX_MTX2x4);
    GX_LoadTexObj((GXTexObj*)&s->obj, GX_TEXMAP1);
    lean_draw(m, head_mtx, tint);
}

// blended over the finished face: strand tone * hair colour * light, outline in the alpha
void facial_hair_draw(const Peb* p, PebFace face, int lod, Mtx head_mtx, GXColor tint) {
    int fh = peb_facial_hair(p), k = fh_shell(fh), shape = peb_face_shape(p);
    bool stubble = k < 0 && (fh == 3 || (p->extra & PEB_EXTRA_STUBBLE));
    if ((k < 0 && !stubble) || gfx_in_shadow_pass()) return;
    lean_dirty();
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0);
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_SRTG, GX_TG_COLOR1, GX_IDENTITY);
    tex_bind(&g_tex_ramp, GX_TEXMAP0);
    tev(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP1, GX_COLORNULL);
    GX_SetTevKColorSel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    cin(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_ZERO, GX_TEVPREV);
    ain(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_TEXA, GX_TEVPREV);
    u8 st = light_tev(GX_TEVSTAGE1, GX_TEXCOORD1, false);
    GX_SetNumTexGens(2);
    GX_SetNumTevStages(st - GX_TEVSTAGE0);
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    float my = 0.012f * p->mouth_y, wide = maxf(1.0f, 1 + 0.035f * p->mouth_size);
    if (stubble) {
        // a natural shadow whatever the hair colour, on the meshes that lie flat on the skin
        GXColor dark = color_lerp(tint, rgb(51, 41, 36), 0.6f);
        const FhWindow* w = &FH_JAW[FHS_STRAP];
        fh_layer(g_pm.fhair[FHS_STRAP][shape][lod], head_mtx, &s_fh[0][FR_FH_STUBBLE], 0, -jaw_drop(p, face) / (w->top - w->bottom), 1, dark);
        fh_layer(g_pm.lip[FHS_CHIN][shape][lod], head_mtx, &s_fh[1][FR_FH_STUBBLE], 0, my / (FH_LIP.top - FH_LIP.bottom), 1 / wide, dark);
        k = -1;
    }
    const FhWindow* j = &FH_JAW[k < 0 ? 0 : k];
    if (k >= 0 && k != FHS_STACHE) fh_layer(g_pm.fhair[k][shape][lod], head_mtx, &s_fh[0][k], 0, (minf(my, 0.02f) - jaw_drop(p, face)) / (j->top - j->bottom), 1, tint);
    if (k >= 0 && k != FHS_STRAP) fh_layer(g_pm.lip[k][shape][lod], head_mtx, &s_fh[1][k], 0, my / (FH_LIP.top - FH_LIP.bottom), 1 / wide, tint);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

// ------------------------------------------------------------------ studio icons

// one feature group (0 eyes, 1 brows, 2 mouth) on skin in a 2d rect, straight from the sprites
void face_icon_draw(int kind, const Peb* p, float x, float y, float w, float h, GXColor tint) {
    FrEyeMetrics m;
    fr_eye_metrics(p->eyes % FR_EYE_STYLES, &m);
    float bx, by;
    fr_brow_center(p->eyes % FR_EYE_STYLES, &bx, &by);
    float cy = kind == 0 ? m.ey : kind == 1 ? by : FR_MOUTH_Y;
    float hx = kind == 2 ? 0.26f : 0.5f, hy = hx * h / w;
    float cosE = cosf(cy);
    float u0 = 0.5f - hx / (2 * FR_YAW_SPAN * cosE), u1 = 0.5f + hx / (2 * FR_YAW_SPAN * cosE);
    float v0 = 0.5f - (cy + hy) / (2 * FR_PITCH_SPAN), v1 = 0.5f - (cy - hy) / (2 * FR_PITCH_SPAN);
    Feat ft = features(p, NULL, FACE_AUTO, false, 1 << kind);
    feature_texgens();
    u8 st = features_tev(&ft, peb_skin(p), peb_brow_color(p));
    tev(st, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    cin(st, GX_CC_ZERO, GX_CC_CPREV, GX_CC_RASC, GX_CC_ZERO, GX_TEVPREV);
    ain(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA, GX_TEVPREV);
    st++;
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(7);
    GX_SetNumTevStages(st - GX_TEVSTAGE0);
    GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
    GX_Position3f32(x, y, -0.5f); GX_Color4u8(tint.r, tint.g, tint.b, tint.a); GX_TexCoord2f32(u0, v0);
    GX_Position3f32(x + w, y, -0.5f); GX_Color4u8(tint.r, tint.g, tint.b, tint.a); GX_TexCoord2f32(u1, v0);
    GX_Position3f32(x + w, y + h, -0.5f); GX_Color4u8(tint.r, tint.g, tint.b, tint.a); GX_TexCoord2f32(u1, v1);
    GX_Position3f32(x, y + h, -0.5f); GX_Color4u8(tint.r, tint.g, tint.b, tint.a); GX_TexCoord2f32(u0, v1);
    GX_End();
    d2_begin();
}

// ------------------------------------------------------------------ checks

u32 face_tris_last_frame(void) { return 0; }
u32 face_rasters_last_frame(void) { return 0; }
u32 face_sprite_bytes(void) { return s_bytes; }

// the sprite set is fixed at boot: drawing every expression of many faces allocates nothing
void face_cache_selftest(void) {
    u32 before = pebs_mem_used();
    test_expect(s_step >= N_TOTAL, "face sprites: built at boot (%d of %d)", s_step, N_TOTAL);
    test_expect(pebs_mem_used() == before, "face sprites: no allocation after boot");
    test_log("face sprites: %u KB, fixed", (unsigned)(s_bytes / 1024));
}
