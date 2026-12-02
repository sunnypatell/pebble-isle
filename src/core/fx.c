// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "fx.h"

#include <stdlib.h>

#define MAX_FX 640

typedef struct {
    V3 pos, vel;
    GXColor c;
    float size, life, age, angle, spin;
    u8 kind, alive;
} Particle;

static Particle s_p[MAX_FX];
static int s_hint;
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

void fx_clear(void) { memset(s_p, 0, sizeof s_p); }

void fx_spawn(FxKind k, V3 pos, V3 vel, GXColor c, float size, float life) {
    for (int n = 0; n < MAX_FX; n++) {
        int i = (s_hint + n) % MAX_FX;
        if (s_p[i].alive) continue;
        Particle* p = &s_p[i];
        p->pos = pos; p->vel = vel; p->c = c; p->size = size; p->life = life; p->age = 0;
        p->kind = k; p->alive = 1;
        p->angle = rng_range(&s_rng, 0, TAU_F);
        p->spin = rng_range(&s_rng, -6, 6);
        s_hint = i + 1;
        return;
    }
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

void fx_update(void) {
    for (int i = 0; i < MAX_FX; i++) {
        Particle* p = &s_p[i];
        if (!p->alive) continue;
        p->age += DT;
        if (p->age >= p->life) { p->alive = 0; continue; }
        float g = 0, drag = 0;
        switch (p->kind) {
            case FX_PUFF: drag = 4.0f; g = -0.8f; break;
            case FX_SPARK: drag = 1.5f; g = 9.0f; break;
            case FX_CONFETTI: drag = 3.2f; g = 2.2f; break;
            case FX_DROP: drag = 0.4f; g = 14.0f; break;
            case FX_STAR: drag = 3.0f; g = -0.5f; break;
            case FX_SPLASH: drag = 0.6f; g = 12.0f; break;
            case FX_RING: break;
        }
        p->vel.y -= g * DT;
        float k = expf(-drag * DT);
        p->vel = v3_scale(p->vel, k);
        if (p->kind == FX_CONFETTI) p->vel.x += sinf(p->age * 7 + i) * 3.0f * DT;
        p->pos = v3_add(p->pos, v3_scale(p->vel, DT));
        p->angle += p->spin * DT;
    }
}

void fx_draw(void) {
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    Mtx view;
    gfx_view_mtx(view);
    for (int i = 0; i < MAX_FX; i++) {
        Particle* p = &s_p[i];
        if (!p->alive) continue;
        float t = p->age / p->life;
        GXColor c = p->c;
        float s = p->size, fade = 1 - smoothstep(0.6f, 1.0f, t);
        switch (p->kind) {
            case FX_PUFF:
                s *= 0.6f + 0.9f * ease_out_cubic(t);
                c.a = (u8)(c.a * 0.8f * (1 - t));
                gfx_billboard(p->pos, s, s, p->angle, c, NULL);
                break;
            case FX_SPARK:
                s *= 1 - t * 0.7f;
                c.a = (u8)(c.a * fade);
                gfx_billboard(p->pos, s, s, p->angle, c, &g_tex_star);
                break;
            case FX_STAR:
                s *= t < 0.2f ? ease_out_back(t / 0.2f) : 1 - 0.3f * t;
                c.a = (u8)(c.a * fade);
                gfx_billboard(p->pos, s, s, p->angle, c, &g_tex_star);
                break;
            case FX_CONFETTI: {
                float flip = cosf(p->age * 11 + i);
                c = color_scale(c, 0.75f + 0.25f * flip);
                c.a = (u8)(255 * fade);
                gfx_billboard(p->pos, s * 0.6f, s * fabsf(flip) + 0.01f, p->angle, c, &g_tex_white);
                break;
            }
            case FX_DROP:
            case FX_SPLASH:
                c.a = (u8)(c.a * fade);
                gfx_billboard(p->pos, s, s * (1 + 0.04f * v3_len(p->vel)), 0, c, NULL);
                break;
            case FX_RING: {
                // flat on the ground: billboard can't do that, so draw a ground quad
                float r = s * (0.3f + ease_out_cubic(t));
                c.a = (u8)(c.a * (1 - t));
                V3 q[4] = {{p->pos.x - r, p->pos.y + 0.04f, p->pos.z - r}, {p->pos.x + r, p->pos.y + 0.04f, p->pos.z - r},
                           {p->pos.x + r, p->pos.y + 0.04f, p->pos.z + r}, {p->pos.x - r, p->pos.y + 0.04f, p->pos.z + r}};
                gfx_billboard(p->pos, 0, 0, 0, c, &s_tex_ring);   // binds texture + direct format
                GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
                for (int k = 0; k < 4; k++) {
                    guVector v;
                    guVecMultiply(view, &q[k], &v);
                    GX_Position3f32(v.x, v.y, v.z);
                    GX_Color4u8(c.r, c.g, c.b, c.a);
                    GX_TexCoord2f32((k == 1 || k == 2) ? 1 : 0, k >= 2 ? 1 : 0);
                }
                GX_End();
                break;
            }
        }
    }
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}
