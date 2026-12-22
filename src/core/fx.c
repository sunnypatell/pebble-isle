// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "fx.h"

#include <stdlib.h>

#define MAX_FX 640

typedef struct {
    V3 pos, vel;
    GXColor c;
    float size, life, age, angle, spin;
    u8 kind;
} Particle;

static Particle s_p[MAX_FX];
static int s_n;                // the living are packed at the front, oldest first
Texture g_tex_star;
static Texture s_tex_ring;
static Rng s_rng = {0xfeed};

void fx_init(void) {
    static u8 px[64 * 64 * 4];
    // five-point star with a soft glow, as an i/a texture
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float dx = (x + 0.5f) / 32.0f - 1, dy = (y + 0.5f) / 32.0f - 1;
            float r = sqrtf(dx * dx + dy * dy), a = atan2f(dx, -dy);
            float k = cosf(2.5f * a);
            float edge = 0.48f + 0.36f * (k * k * k * k * (k > 0 ? 1 : 0.2f));
            float star = 1 - smoothstep(edge - 0.05f, edge + 0.03f, r);
            float glow = 0.35f * (1 - smoothstep(0, 1, r));
            u8* p = px + (y * 64 + x) * 4;
            p[0] = p[1] = p[2] = 255;
            p[3] = (u8)(saturate(maxf(star, glow)) * 255);
        }
    tex_create(&g_tex_star, 64, 64, px, GX_TF_IA8, false, true);
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float dx = (x + 0.5f) / 32.0f - 1, dy = (y + 0.5f) / 32.0f - 1;
            float r = sqrtf(dx * dx + dy * dy);
            float a = smoothstep(0.62f, 0.82f, r) * (1 - smoothstep(0.86f, 0.98f, r));
            u8* p = px + (y * 64 + x) * 4;
            p[0] = p[1] = p[2] = 255;
            p[3] = (u8)(a * 255);
        }
    tex_create(&s_tex_ring, 64, 64, px, GX_TF_IA8, false, true);
}

void fx_clear(void) { s_n = 0; }

void fx_spawn(FxKind k, V3 pos, V3 vel, GXColor c, float size, float life) {
    if (s_n >= MAX_FX) return;
    Particle* p = &s_p[s_n++];
    p->pos = pos; p->vel = vel; p->c = c; p->size = size; p->life = life; p->age = 0;
    p->kind = k;
    p->angle = rng_range(&s_rng, 0, TAU_F);
    p->spin = rng_range(&s_rng, -6, 6);
}

void fx_burst(FxKind k, V3 pos, int n, float speed, GXColor c, float size) {
    bool up = k == FX_DROP || k == FX_SPLASH || k == FX_CONFETTI || k == FX_SPARK;
    for (int i = 0; i < n; i++) {
        float th = rng_range(&s_rng, 0, TAU_F);
        float y = up ? rng_range(&s_rng, 0.25f, 1.0f) : rng_range(&s_rng, -1, 1);
        float rr = sqrtf(maxf(0, 1 - y * y));
        float s = speed * rng_range(&s_rng, 0.55f, 1.15f);
        V3 v = v3(cosf(th) * rr * s, y * s, sinf(th) * rr * s);
        float life = k == FX_PUFF ? rng_range(&s_rng, 0.5f, 0.9f) : k == FX_CONFETTI ? rng_range(&s_rng, 1.4f, 2.4f)
                   : k == FX_STAR ? rng_range(&s_rng, 0.5f, 0.9f) : rng_range(&s_rng, 0.45f, 0.8f);
        GXColor cc = c;
        if (k == FX_CONFETTI) {
            static const u32 pal[] = {0xff5e57, 0x409cff, 0xffc429, 0x3ad180, 0xb06cff, 0xff8fc8};
            cc = hexc(pal[rng_int(&s_rng, ARRAY_LEN(pal))]);
        }
        fx_spawn(k, pos, v, cc, size * rng_range(&s_rng, 0.7f, 1.2f), life);
    }
    if (k == FX_DROP || k == FX_SPLASH) fx_spawn(FX_RING, pos, v3(0, 0, 0), c, size * 2.5f, 0.45f);
}

// gravity, and how much speed air leaves after one step: e^(-drag / 60)
static const struct { float fall, keep; } AIR[] = {
    [FX_PUFF] = {-0.8f, 0.93551f}, [FX_SPARK] = {9.0f, 0.97531f}, [FX_CONFETTI] = {2.2f, 0.94806f},
    [FX_DROP] = {14.0f, 0.99336f}, [FX_STAR] = {-0.5f, 0.95123f}, [FX_SPLASH] = {12.0f, 0.99005f},
    [FX_RING] = {0, 1},
};

void fx_update(void) {
    int n = 0;
    for (int i = 0; i < s_n; i++) {
        Particle* p = &s_p[i];
        p->age += DT;
        if (p->age >= p->life) continue;
        p->vel.y -= AIR[p->kind].fall * DT;
        p->vel = v3_scale(p->vel, AIR[p->kind].keep);
        // the random spin doubles as a phase, so no two flutter alike
        if (p->kind == FX_CONFETTI) p->vel.x += sinf(p->age * 7 + p->spin) * 3.0f * DT;
        p->pos = v3_add(p->pos, v3_scale(p->vel, DT));
        p->angle += p->spin * DT;
        if (n != i) s_p[n] = *p;
        n++;
    }
    s_n = n;
}

// which texture a particle kind draws with; one batch (one draw call) per texture
enum { TEX_DOT, TEX_STAR, TEX_WHITE, TEX_RING, TEX_KINDS };

static int tex_of(int kind) {
    switch (kind) {
        case FX_SPARK:
        case FX_STAR: return TEX_STAR;
        case FX_CONFETTI: return TEX_WHITE;
        case FX_RING: return TEX_RING;
        default: return TEX_DOT;
    }
}

static void emit(const Particle* p) {
    float t = p->age / p->life;
    GXColor c = p->c;
    float s = p->size, fade = 1 - smoothstep(0.6f, 1.0f, t);
    switch (p->kind) {
        case FX_PUFF:
            s *= 0.6f + 0.9f * ease_out_cubic(t);
            c.a = (u8)(c.a * 0.8f * (1 - t));
            gfx_quad(p->pos, s, s, p->angle, c);
            break;
        case FX_SPARK:
            s *= 1 - t * 0.7f;
            c.a = (u8)(c.a * fade);
            gfx_quad(p->pos, s, s, p->angle, c);
            break;
        case FX_STAR:
            s *= t < 0.2f ? ease_out_back(t / 0.2f) : 1 - 0.3f * t;
            c.a = (u8)(c.a * fade);
            gfx_quad(p->pos, s, s, p->angle, c);
            break;
        case FX_CONFETTI: {
            float flip = cosf(p->age * 11 + p->spin);
            c = color_scale(c, 0.75f + 0.25f * flip);
            c.a = (u8)(255 * fade);
            gfx_quad(p->pos, s * 0.6f, s * fabsf(flip) + 0.01f, p->angle, c);
            break;
        }
        case FX_DROP:
        case FX_SPLASH:
            c.a = (u8)(c.a * fade);
            gfx_quad(p->pos, s, s * (1 + 0.04f * v3_len(p->vel)), 0, c);
            break;
        case FX_RING: {
            float r = s * (0.3f + ease_out_cubic(t));
            c.a = (u8)(c.a * (1 - t));
            gfx_quad_ground(v3(p->pos.x, p->pos.y + 0.04f, p->pos.z), r, r, c);
            break;
        }
    }
}

void fx_draw(void) {
    if (!s_n) return;
    int count[TEX_KINDS] = {0};
    for (int i = 0; i < s_n; i++) count[tex_of(s_p[i].kind)]++;
    const Texture* tex[TEX_KINDS] = {NULL, &g_tex_star, &g_tex_white, &s_tex_ring};
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    for (int k = 0; k < TEX_KINDS; k++) {
        if (!count[k]) continue;
        gfx_quads_begin(tex[k], count[k]);
        for (int i = 0; i < s_n; i++)
            if (tex_of(s_p[i].kind) == k) emit(&s_p[i]);
        gfx_quads_end();
    }
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}
