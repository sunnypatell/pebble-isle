// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// credits: the pier at night, the author's name in the sky and fireworks wherever someone points.
// five secrets are hidden in it; the author gives them away one by one when he is asked
#include "flow.h"
#include "../core/version.h"
#include "../core/world_life.h"

#include <stdio.h>
#include <stdlib.h>

enum { LETTERS = 10, C_MOON = LETTERS, C_SUNNY, C_BACK, C_COUNT };
enum { SEC_NAME, SEC_MOON, SEC_LIGHT, SEC_CODE, SEC_TALK, SEC_COUNT };
static const char* const SECRET[SEC_COUNT] = {"Name in lights", "Moonstruck", "Light writer", "Old school", "Good listener"};

static const char* const LINES[] = {
    "Hi, I'm Sunny. I made this.",
    "Every letter up there plays a note.",
    "Hold [A] and write with light.",
    "Go on, say hello to the moon.",
    "The oldest cheat code still works here.",
    "That's all of them. Thanks for playing!",
};

typedef struct { char ch[2]; float x, y, w; float lit; bool on; } Letter;
static Letter s_let[LETTERS];
static UiBtn s_btn[C_COUNT];
static UiNav s_nav;
static float s_size;

static bool s_found[SEC_COUNT];          // kept for the session
static float s_found_t[SEC_COUNT], s_toast_t;
static int s_toast;
static float s_finale;                   // seconds into the grand finale, < 0 = none
static int s_fin_next;
static int s_say;
static float s_say_t;
static int s_code[MAX_PLAYERS];
static float s_drawn, s_hold[MAX_PLAYERS], s_trail_x[MAX_PLAYERS], s_trail_y[MAX_PLAYERS];
static float s_auto, s_par_x, s_par_y;
static int s_opened;                 // shells of the two that open the show
static Rng s_rng;

static V3 s_eye, s_aim, s_spot;          // the still camera and where the author stands
static Peb s_peb;
static PebPose s_pose;
static float s_act_t, s_yaw, s_face_yaw, s_gaze_t;
static V3 s_gaze;

// ---------------------------------------------------------------- fireworks

// a shell climbs from the water and opens exactly where it was asked to
enum { PEONY, RING, STAR, HEART, WILLOW, FACE, KINDS };
#define N_SHELL 14
#define N_SPARK 72
#define SKY 34.0f                        // metres from the camera to the bursts
typedef struct { V3 p, v; } Spark;
typedef struct { bool on, open; u8 kind; V3 from, at; float t, rise, size, life; GXColor c, c2; Spark s[N_SPARK]; } Shell;
static Shell s_shell[N_SHELL];
static float s_flash;
static GXColor s_flash_c;

#define N_MOTE 220
typedef struct { V3 p, v; float age, life, size; GXColor c; } Mote;
static Mote s_mote[N_MOTE];
static int s_mote_next;

#define N_METEOR 3
typedef struct { bool on; float t; V3 from, dir; } Meteor;
static Meteor s_meteor[N_METEOR];

// deep enough to keep their colour when they add up over a night sky
static const GXColor HUES[] = {{255, 172, 52, 255}, {255, 84, 60, 255}, {64, 214, 160, 255}, {70, 160, 255, 255}, {232, 96, 236, 255}, {255, 232, 200, 255}};
#define GOLD HUES[0]

static V3 sky_point(float ux, float uy, float dist) {
    V3 o, d;
    gfx_unproject(ux, uy, &o, &d);
    return v3_add(o, v3_scale(d, dist));
}

static void view_axes(V3* right, V3* up) {
    V3 f = v3_norm(v3_sub(s_aim, s_eye));
    *right = v3_norm(v3_cross(f, v3(0, 1, 0)));
    *up = v3_cross(*right, f);
}

static void launch_at(V3 at, int kind, float size, GXColor c) {
    for (int i = 0; i < N_SHELL; i++) {
        Shell* s = &s_shell[i];
        if (s->on) continue;
        memset(s, 0, sizeof *s);
        s->on = true;
        s->kind = (u8)kind;
        s->at = at;
        s->from = v3(at.x + rng_range(&s_rng, -2, 2), 0.3f, at.z + rng_range(&s_rng, -2, 2));
        s->rise = 0.5f + 0.012f * at.y;
        s->size = size;
        s->life = kind == WILLOW ? 3.2f : 2.3f;
        s->c = kind == WILLOW ? GOLD : c;
        s->c2 = HUES[rng_int(&s_rng, ARRAY_LEN(HUES))];
        sfx_play(SFX_THROW, 0.16f, 1.7f, 0);
        return;
    }
}

static void launch(float ux, float uy, int kind, float size) {
    launch_at(sky_point(ux, minf(uy, UI_H * 0.52f), SKY), kind, size, HUES[rng_int(&s_rng, ARRAY_LEN(HUES))]);
}

static int any_kind(void) {
    float r = rng_f(&s_rng);
    return r < 0.42f ? PEONY : r < 0.58f ? RING : r < 0.72f ? WILLOW : r < 0.86f ? STAR : HEART;
}

static V3 ball_dir(int k, int n) {
    float z = 1 - 2 * (k + 0.5f) / n, r = sqrtf(maxf(0, 1 - z * z)), b = k * 2.39996f;
    return v3(r * cosf(b), z, r * sinf(b));
}

// where spark k flies, in the plane of the picture for the shapes that have to be read
static V3 spark_dir(const Shell* s, int k, V3 right, V3 up) {
    float u = (k + 0.5f) / N_SPARK, x = 0, y = 0, a = u * TAU_F;
    switch (s->kind) {
        case RING:
            // a planet: the ring and a small ball in it
            if (k >= 48) return v3_scale(ball_dir(k - 48, N_SPARK - 48), 0.36f);
            a = TAU_F * k / 48; x = sinf(a); y = cosf(a) * 0.36f;
            return v3_add(v3_scale(right, x * 0.96f + y * 0.28f), v3_scale(up, y * 0.96f - x * 0.28f));
        case STAR: {
            float e = u * 10, f = e - (int)e, a0 = (int)e * PI_F / 5, a1 = a0 + PI_F / 5, r0 = (int)e & 1 ? 0.42f : 1.0f, r1 = 1.42f - r0;
            x = lerpf(sinf(a0) * r0, sinf(a1) * r1, f);
            y = lerpf(cosf(a0) * r0, cosf(a1) * r1, f);
            break;
        }
        case HEART: {
            float n = sinf(a);
            x = n * n * n;
            y = (13 * cosf(a) - 5 * cosf(2 * a) - 2 * cosf(3 * a) - cosf(4 * a)) / 16.0f + 0.12f;
            break;
        }
        case FACE:
            // a round head, two eyes and a smile
            if (k < 40) { a = TAU_F * k / 40; x = sinf(a); y = cosf(a); }
            else if (k < 52) { a = TAU_F * (k % 6) / 6; x = (k < 46 ? -0.34f : 0.34f) + 0.05f * sinf(a); y = 0.26f + 0.11f * cosf(a); }
            else { a = lerpf(-1.1f, 1.1f, (k - 52) / 19.0f); x = 0.58f * sinf(a); y = -0.58f * cosf(a) + 0.08f; }
            break;
        default: {
            return v3_scale(ball_dir(k, N_SPARK), rng_range(&s_rng, 0.9f, 1.06f) * (k % 4 == 0 ? 0.5f : 1.0f));
        }
    }
    return v3_add(v3_scale(right, x), v3_scale(up, y));
}

static void burst(Shell* s) {
    V3 right, up;
    view_axes(&right, &up);
    s->open = true;
    s->t = 0;
    float sp = (s->kind == WILLOW ? 7.6f : s->kind == PEONY ? 9.6f : 8.6f) * s->size;
    for (int k = 0; k < N_SPARK; k++) s->s[k] = (Spark){s->at, v3_scale(spark_dir(s, k, right, up), sp)};
    s_flash = maxf(s_flash, 0.55f + 0.35f * s->size);
    s_flash_c = s->c;
    s_gaze = s->at;
    s_gaze_t = 1.5f;
    float ux = UI_W * 0.5f, uy;
    gfx_project(s->at, &ux, &uy);
    float pan = clampf((ux / UI_W - 0.5f) * 1.4f, -0.8f, 0.8f);
    sfx_play(SFX_CANNON, 0.2f + 0.06f * s->size, 1.45f + rng_range(&s_rng, -0.12f, 0.12f), pan);
    if (s->kind == WILLOW || s->kind == STAR) sfx_play(SFX_SPARKLE, 0.16f, 1.25f, pan);
}

static void mote(V3 p, V3 v, float life, float size, GXColor c) {
    s_mote[s_mote_next] = (Mote){p, v, 0, life, size, c};
    s_mote_next = (s_mote_next + 1) % N_MOTE;
}

static void sparkle(float ux, float uy, int n, float dist, GXColor c) {
    V3 p = sky_point(ux, uy, dist);
    for (int i = 0; i < n; i++) {
        V3 v = v3(rng_range(&s_rng, -1, 1), rng_range(&s_rng, -0.6f, 1.2f), rng_range(&s_rng, -1, 1));
        mote(p, v3_scale(v, dist * 0.09f), rng_range(&s_rng, 0.5f, 1.1f), dist * 0.013f, c);
    }
}

static void meteors(void) {
    V3 f = v3_norm(v3_sub(s_aim, s_eye)), right, up;
    view_axes(&right, &up);
    for (int i = 0; i < N_METEOR; i++) {
        V3 from = v3_add(v3_scale(f, 150), v3_add(v3_scale(right, 20 + 26.0f * i), v3_scale(up, 58 - 8.0f * i)));
        s_meteor[i] = (Meteor){true, -0.35f * i, v3_add(s_eye, from), v3_norm(v3_add(v3_scale(right, -1), v3_scale(up, -0.42f)))};
    }
}

static void sky_update(void) {
    s_flash = approach(s_flash, 0, 4.5f);
    s_gaze_t = maxf(s_gaze_t - DT, 0);
    for (int i = 0; i < N_SHELL; i++) {
        Shell* s = &s_shell[i];
        if (!s->on) continue;
        s->t += DT;
        if (!s->open) {
            if (s->t >= s->rise) burst(s);
            continue;
        }
        float drag = 1 - (s->kind == WILLOW ? 1.25f : 1.7f) * DT, fall = (s->kind == PEONY ? 2.6f : s->kind == WILLOW ? 2.2f : 1.0f) * DT;
        for (int k = 0; k < N_SPARK; k++) {
            Spark* q = &s->s[k];
            q->v = v3_scale(q->v, drag);
            q->v.y -= fall;
            q->p = v3_add(q->p, v3_scale(q->v, DT));
        }
        if (s->t > s->life) s->on = false;
    }
    for (int i = 0; i < N_MOTE; i++) {
        Mote* m = &s_mote[i];
        if (m->life <= 0) continue;
        m->age += DT;
        m->v = v3_scale(m->v, 1 - 1.4f * DT);
        m->v.y -= m->size * 3.0f * DT;
        m->p = v3_add(m->p, v3_scale(m->v, DT));
        if (m->age >= m->life) m->life = 0;
    }
    for (int i = 0; i < N_METEOR; i++)
        if (s_meteor[i].on && (s_meteor[i].t += DT) > 1.1f) s_meteor[i].on = false;
}

// the light of p on the water: on the straight line from the eye to its mirror image
static V3 on_water(V3 p, float* k) {
    *k = s_eye.y / maxf(s_eye.y + p.y, 0.1f);
    V3 r = v3_lerp(s_eye, v3(p.x, -p.y, p.z), *k);
    r.y = 0.14f;
    return r;
}

static void sky_draw(void) {
    int nq = 0;
    for (int i = 0; i < N_SHELL; i++) if (s_shell[i].on) nq += s_shell[i].open ? N_SPARK + 2 + N_SPARK / 3 : 2;
    for (int i = 0; i < N_MOTE; i++) nq += s_mote[i].life > 0;
    for (int i = 0; i < N_METEOR; i++) nq += s_meteor[i].on && s_meteor[i].t > 0 ? 3 : 0;
    if (!nq) return;
    Mtx view;
    gfx_view_mtx(view);
    float now = app_time();
    gfx_fog_off();
    gfx_depth(true, false);
    gfx_blend(BLEND_ADD);
    gfx_quads_begin(NULL, nq);
    for (int i = 0; i < N_SHELL; i++) {
        const Shell* s = &s_shell[i];
        if (!s->on) continue;
        if (!s->open) {
            float u = saturate(s->t / s->rise), e = 1 - (1 - u) * (1 - u);
            V3 p = v3_lerp(s->from, s->at, e);
            float fade = 1 - smoothstep(0.85f, 1.0f, u);
            gfx_quad(p, 0.34f, 0.34f, 0, rgba(255, 236, 200, (u8)(255 * fade)));
            gfx_quad(v3_sub(p, v3(0, 0.5f * (1 - u) + 0.1f, 0)), 0.22f, 1.5f * (1 - u) + 0.3f, 0, rgba(255, 186, 110, (u8)(150 * fade)));
            continue;
        }
        float u = s->t / s->life, a = 1 - smoothstep(0.4f, 1.0f, u), flash = 1 - smoothstep(0.0f, 0.3f, u), kw;
        float glow = 17.0f * s->size * (0.5f + u);
        gfx_quad(s->at, glow, glow, 0, with_alpha(s->c, 0.26f * flash));
        V3 w = on_water(s->at, &kw);
        gfx_quad(w, glow * kw * 0.8f, glow * kw * 2.2f, 0, with_alpha(s->c, 0.2f * flash));
        for (int k = 0; k < N_SPARK; k++) {
            // a spark drags a tail as long as it is quick, then hangs and twinkles
            const Spark* q = &s->s[k];
            V3 v = mtx_apply_dir(view, q->v);
            float sp = sqrtf(v.x * v.x + v.y * v.y), tail = sp * (s->kind == WILLOW ? 0.42f : (s->kind == PEONY ? 0.26f : 0.09f) * (1 - smoothstep(0.15f, 0.8f, u)));
            float tw = lerpf(1, 0.55f + 0.45f * sinf(now * (31 + k % 7) + k * 1.7f), smoothstep(0.25f, 0.6f, u));
            GXColor c = color_lerp(rgb(255, 250, 240), s->kind == PEONY && k % 4 == 0 ? s->c2 : s->c, smoothstep(0.0f, 0.07f, u));
            c.a = (u8)(255 * a * tw);
            float sz = 0.52f * (1 - 0.35f * u);
            V3 at = v3_sub(q->p, v3_scale(q->v, tail * 0.5f / maxf(sp, 0.1f)));
            gfx_quad(at, sz + tail, sz * lerpf(1, 0.75f, saturate(tail)), atan2f(v.y, v.x), c);
            if (k % 3 == 0) {
                w = on_water(q->p, &kw);
                c.a = (u8)(c.a * 0.42f);
                gfx_quad(w, sz * kw * 1.3f, sz * kw * 4.0f, 0, c);
            }
        }
    }
    for (int i = 0; i < N_MOTE; i++) {
        const Mote* m = &s_mote[i];
        if (m->life <= 0) continue;
        float u = m->age / m->life, tw = 0.8f + 0.2f * sinf(now * 26 + i * 2.1f), sz = m->size * (1.25f - 0.45f * u);
        gfx_quad(m->p, sz, sz, 0, with_alpha(m->c, (1 - u * u) * tw));
    }
    for (int i = 0; i < N_METEOR; i++) {
        const Meteor* m = &s_meteor[i];
        if (!m->on || m->t <= 0) continue;
        V3 head = v3_add(m->from, v3_scale(m->dir, m->t * 110)), v = mtx_apply_dir(view, m->dir);
        float a = window(m->t, 0, 0.2f, 0.6f, 1.1f), ang = atan2f(v.y, v.x);
        for (int k = 0; k < 3; k++) {
            float len = 3.0f + 14.0f * k;
            gfx_quad(v3_sub(head, v3_scale(m->dir, len * 0.5f)), len, 1.15f - 0.25f * k, ang, rgba(220, 232, 255, (u8)((k ? 110 : 255) * a)));
        }
    }
    gfx_quads_end();
    gfx_blend(BLEND_OFF);
    gfx_depth(true, true);
    world_fog_restore();
}

// ---------------------------------------------------------------- secrets

static int found_count(void) {
    int n = 0;
    for (int i = 0; i < SEC_COUNT; i++) n += s_found[i];
    return n;
}

static void find(int i) {
    if (s_found[i]) return;
    s_found[i] = true;
    s_found_t[i] = s_toast_t = app_time();
    s_toast = i;
    sfx_play(SFX_COMBO, 0.55f, 1.0f + 0.06f * found_count(), 0);
    test_log("credits: secret %d '%s' (%d of %d)", i, SECRET[i], found_count(), SEC_COUNT);
}

// when, where across and up the sky, what and how big
static const struct { float t; u8 x, y, kind; float size; } SHOW[] = {
    {0.3f, 50, 24, PEONY, 1.1f}, {0.9f, 34, 34, PEONY, 0.8f}, {1.1f, 66, 32, PEONY, 0.8f}, {1.8f, 82, 22, RING, 1.0f}, {2.1f, 20, 26, RING, 1.0f},
    {2.8f, 50, 20, STAR, 1.3f}, {3.6f, 30, 22, WILLOW, 1.1f}, {3.8f, 72, 20, WILLOW, 1.1f}, {4.7f, 50, 30, HEART, 1.3f}, {5.5f, 14, 34, PEONY, 0.8f},
    {5.65f, 32, 26, PEONY, 0.8f}, {5.8f, 50, 20, PEONY, 0.9f}, {5.95f, 68, 26, PEONY, 0.8f}, {6.1f, 86, 34, PEONY, 0.8f}, {7.1f, 50, 24, FACE, 1.7f},
    {8.6f, 24, 20, WILLOW, 1.3f}, {8.75f, 50, 14, WILLOW, 1.5f}, {8.9f, 76, 20, WILLOW, 1.3f},
};
#define FINALE 12.0f

static void finale_update(void) {
    if (s_finale < 0) return;
    s_finale += DT;
    while (s_fin_next < ARRAY_LEN(SHOW) && s_finale >= SHOW[s_fin_next].t) {
        launch(UI_W * SHOW[s_fin_next].x / 100.0f, UI_H * SHOW[s_fin_next].y / 100.0f, SHOW[s_fin_next].kind, SHOW[s_fin_next].size);
        s_fin_next++;
    }
    if (s_finale > FINALE) {
        // the letters go out again, ready for the next one to try
        s_finale = -1;
        for (int i = 0; i < LETTERS; i++) s_let[i].on = false;
    }
}

static void act(PebAnim a) {
    s_pose.anim = a;
    s_pose.t = 0;
    s_act_t = a == PEB_CELEBRATE ? 3.0f : 1.7f;
}

static void press_letter(int i) {
    // two octaves of the pentatonic scale the title song is written in
    static const s8 STEP[LETTERS] = {-7, -5, -3, 0, 2, 5, 7, 9, 12, 14};
    Letter* l = &s_let[i];
    sfx_play(SFX_NOTE, 0.75f, powf(2, STEP[i] / 12.0f), clampf((l->x / UI_W - 0.5f) * 1.2f, -0.6f, 0.6f));
    sparkle(l->x, l->y, 14, 9, rgb(255, 196, 92));
    if (s_finale >= 0) return;
    l->on = true;
    for (int k = 0; k < LETTERS; k++) if (!s_let[k].on) return;
    s_finale = 0;
    s_fin_next = 0;
    act(PEB_CELEBRATE);
    sfx_play(SFX_CHEER, 0.5f, 1, 0);
    find(SEC_NAME);
    test_log("credits: finale");
}

static void press_sunny(void) {
    s_say = s_say_t < 0 ? 0 : (s_say + 1) % ARRAY_LEN(LINES);
    s_say_t = app_time();
    act(s_say == 0 ? PEB_WAVE : s_say == ARRAY_LEN(LINES) - 1 ? PEB_CELEBRATE : PEB_CHEER);
    sfx_play(s_say == 0 ? SFX_VOICE_YAY : SFX_VOICE_HMM, 0.4f, 0.92f, 0.3f);
    if (s_say == ARRAY_LEN(LINES) - 1) find(SEC_TALK);
}

static void press_moon(void) {
    meteors();
    sfx_play(SFX_SPARKLE, 0.45f, 0.8f, 0.3f);
    find(SEC_MOON);
}

static void old_school(void) {
    s_peb.glasses = PEB_GLASSES - 1;
    act(PEB_CELEBRATE);
    sfx_play(SFX_FANFARE, 0.5f, 1, 0);
    for (int i = 0; i < 5; i++) launch(UI_W * (0.18f + 0.16f * i), UI_H * (0.30f - 0.06f * (2 - abs(i - 2))), STAR, 0.8f);
    find(SEC_CODE);
}

// up up down down left right left right b a, on any one remote. true while it wants the next button
static bool code_tick(int c) {
    static const u32 CODE[10] = {BTN_UP, BTN_UP, BTN_DOWN, BTN_DOWN, BTN_LEFT, BTN_RIGHT, BTN_LEFT, BTN_RIGHT, BTN_B, BTN_A};
    u32 d = g_pad[c].down & (BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT | BTN_A | BTN_B);
    if (!d) return false;
    if (d != CODE[s_code[c]]) { s_code[c] = d == BTN_UP ? (s_code[c] == 2 ? 2 : 1) : 0; return false; }
    if (++s_code[c] < 10) return s_code[c] == 9;
    s_code[c] = 0;
    old_school();
    return true;
}

// ---------------------------------------------------------------- scene

static void layout(void) {
    static const char* const ID[LETTERS] = {"credits.1", "credits.2", "credits.3", "credits.4", "credits.5", "credits.6", "credits.7", "credits.8", "credits.9", "credits.10"};
    s_size = UI_W > 700 ? 108 : 94;
    text_font(FONT_DISPLAY);
    float x = UI_MX + 2, y = 98, pitch = s_size * 0.80f;
    int n = 0;
    for (const char* p = PI_AUTHOR; *p && n < LETTERS; p++) {
        if (*p == ' ') { x = UI_MX + 2; y += pitch; continue; }
        Letter* l = &s_let[n];
        l->ch[0] = *p >= 'a' && *p <= 'z' ? *p - 32 : *p;
        l->w = text_width(l->ch, s_size);
        l->x = x + l->w * 0.5f;
        l->y = y;
        x += l->w;
        ui_btn(&s_btn[n], ID[n], l->x - l->w * 0.5f, y - pitch * 0.5f, l->w, pitch, 0.3f + 0.05f * n);
        n++;
    }
    text_font(FONT_UI);
    ui_btn(&s_btn[C_BACK], "credits.back", UI_MX, UI_BOTTOM - UI_BTN_H, 130, UI_BTN_H, 0.3f);
}

static void camera(Camera* c) {
    // a little parallax: the view leans toward the lead pointer
    V3 right, up;
    view_axes(&right, &up);
    float t = app_scene_time(), rise = 1 - ease_out_cubic(saturate(t / 3.5f));
    V3 lean = v3_add(v3_scale(right, 0.22f * s_par_x + 0.05f * sinf(t * 0.21f)), v3(0, 0.08f * s_par_y, 0));
    c->eye = v3_add(s_eye, lean);
    c->target = v3_add(v3_add(s_aim, v3_scale(lean, 0.4f)), v3(0, 9 * rise, 0));
    c->up = v3(0, 1, 0);
    c->fovy = 46;
    c->znear = 0.2f;
    c->zfar = 600;
}

static void enter(void) {
    ui_whoosh();
    ui_set_time(TIME_NIGHT);
    ui_ambience(AMB_PIER);
    ui_music(MUS_TITLE);
    music_set_tempo(0.9f);               // the title song, unhurried
    fx_clear();
    s_rng.s = 0x5a17 + app_steps() * 2654435761u;
    memset(s_let, 0, sizeof s_let);
    memset(s_shell, 0, sizeof s_shell);
    memset(s_mote, 0, sizeof s_mote);
    memset(s_meteor, 0, sizeof s_meteor);
    memset(s_code, 0, sizeof s_code);
    memset(s_hold, 0, sizeof s_hold);
    s_finale = s_say_t = -1;
    s_toast_t = -100;
    s_opened = 0;
    s_drawn = s_auto = s_flash = s_gaze_t = s_par_x = s_par_y = 0;
    // from the seaward end of the pier over the deck to the mountain and the moon, the lighthouse just out of the picture
    V3 e = world_spot(SPOT_PIER_END);
    s_eye = v3(e.x + 3.2f, e.y + 1.0f, e.z + 2.2f);
    // on 4:3 a little further left, or the lamp stands in the text
    s_aim = v3_add(s_eye, v3(-40, 9.6f, UI_W > 700 ? -27.5f : -26));
    V3 f = v3_norm(v3(s_aim.x - s_eye.x, 0, s_aim.z - s_eye.z)), right = v3(-f.z, 0, f.x);
    s_spot = v3_add(s_eye, v3_add(v3_scale(f, 2.9f), v3_scale(right, UI_W > 700 ? 0.82f : 0.42f)));
    s_spot.y = world_island_height(s_spot.x, s_spot.z);
    s_yaw = s_face_yaw = atan2f(s_eye.x - s_spot.x, s_eye.z - s_spot.z);
    world_life_clear(v3_add(s_eye, v3_scale(f, 2)), UI_W > 700 ? 8.0f : 5.0f);
    s_peb = *peb_owner();
    pose_reset(&s_pose);
    s_act_t = 0;
    ui_nav_init(&s_nav, s_btn, C_COUNT, 0, -1);
    s_nav.quiet_click = s_nav.silent = true;
    layout();
    s_btn[C_MOON].x = s_btn[C_SUNNY].x = -1000;
}

static void leave(void) {
    music_set_tempo(1);
    world_life_clear(v3(0, 0, 0), 0);
}

// the moon and the author are buttons too, wherever the camera puts them
static void place_targets(void) {
    float x, y, x1, y1;
    V3 sun;
    gfx_sun_get(&sun, NULL, NULL);
    const Camera* c = gfx_current_camera();
    bool seen = gfx_project(v3_sub(c->eye, v3_scale(sun, 100)), &x, &y);
    ui_btn(&s_btn[C_MOON], "credits.moon", seen ? x - 40 : -1000, y - 40, 80, 80, 0.3f);
    seen = gfx_project(v3_add(s_spot, v3(0, peb_height(&s_peb) + 0.05f, 0)), &x, &y) && gfx_project(s_spot, &x1, &y1);
    ui_btn(&s_btn[C_SUNNY], "credits.sunny", seen ? x - 58 : -1000, y, 116, y1 - y, 0.3f);
}

static void pointers_update(void) {
    for (int c = 0; c < MAX_PLAYERS; c++) {
        const Pad* p = &g_pad[c];
        if (!p->connected || !p->ptr_valid || !(p->held & BTN_A)) { s_hold[c] = 0; continue; }
        if (p->down & BTN_A) {
            bool on_button = false;
            for (int i = 0; i < C_COUNT; i++) on_button |= ui_btn_contains(&s_btn[i], p->px, p->py);
            s_hold[c] = on_button ? -1 : DT;
            s_trail_x[c] = p->px;
            s_trail_y[c] = p->py;
            if (!on_button && ui_pointing()) {
                launch(p->px, p->py, any_kind(), rng_range(&s_rng, 0.8f, 1.15f));
                input_rumble(c, 3);
            }
            continue;
        }
        if (s_hold[c] <= 0) continue;
        // held and moved: a trail of light that hangs in the air for a moment
        s_hold[c] += DT;
        float dx = p->px - s_trail_x[c], dy = p->py - s_trail_y[c], len = sqrtf(dx * dx + dy * dy);
        if (s_hold[c] < 0.15f || len < 5) continue;
        int n = clampi((int)(len / 5), 1, 12);
        GXColor col = color_lerp(PLAYER_COLORS[c], WHITE, 0.2f);
        for (int k = 1; k <= n; k++)
            mote(sky_point(s_trail_x[c] + dx * k / n, s_trail_y[c] + dy * k / n, 6), v3(0, 0, 0), 1.9f, 0.13f, col);
        s_trail_x[c] = p->px;
        s_trail_y[c] = p->py;
        s_drawn += len;
        if (s_drawn > 900) find(SEC_LIGHT);
    }
}

static void sunny_update(void) {
    s_pose.t += DT;
    if (s_act_t > 0 && (s_act_t -= DT) <= 0 && s_finale < 0) { s_pose.anim = PEB_IDLE; s_pose.t = 0; }
    if (s_finale >= 0 && s_act_t <= 0) act(s_finale < 6 ? PEB_CHEER : PEB_CELEBRATE);
    // he follows the newest burst, or whoever is pointing
    V3 at = s_eye;
    int pad = flow_lead_pad();
    if (s_gaze_t > 0) at = s_gaze;
    else if (ui_pointing() && pad >= 0 && g_pad[pad].ptr_valid) at = sky_point(g_pad[pad].px, g_pad[pad].py, 1.3f);
    float want = wrap_pi(atan2f(at.x - s_spot.x, at.z - s_spot.z) - s_yaw);
    if (s_gaze_t > 0) want = clampf(want, -0.7f, 0.7f);
    s_face_yaw = approach_angle(s_face_yaw, s_yaw + 0.45f * want, 4);
    float a = wrap_pi(atan2f(at.x - s_spot.x, at.z - s_spot.z) - s_face_yaw), d = v3_dist_xz(at, s_spot);
    s_pose.look_x = approach(s_pose.look_x, clampf(a / 0.9f, -1, 1), 9);
    s_pose.look_y = approach(s_pose.look_y, clampf((at.y - s_spot.y - 0.85f) / maxf(d, 0.5f), -0.7f, 0.7f), 9);
    s_pose.face = s_act_t > 0 ? FACE_GRIN : s_gaze_t > 0.4f ? FACE_HAPPY : FACE_AUTO;
}

static void update(void) {
    if (bot_on()) bot_tick();
    layout();
    sky_update();
    finale_update();
    sunny_update();
    for (int i = 0; i < LETTERS; i++) s_let[i].lit = approach(s_let[i].lit, s_let[i].on ? 1 : 0, 8);
    if (app_transitioning()) return;
    int pad = flow_lead_pad();
    if (pad >= 0 && g_pad[pad].ptr_valid) {
        s_par_x = approach(s_par_x, g_pad[pad].px / UI_W * 2 - 1, 2);
        s_par_y = approach(s_par_y, 1 - g_pad[pad].py / UI_H * 2, 2);
    }
    bool taken = false;
    for (int c = 0; c < MAX_PLAYERS; c++)
        if (code_tick(c)) { taken = true; s_nav.mute |= 1u << c; }
    int k = ui_nav(&s_nav);
    if ((!taken && ui_back_pressed(-1)) || k == C_BACK) {
        sfx_play(SFX_UI_BACK, 0.6f, 1, 0);
        app_goto(&scene_menu);
        return;
    }
    if (k >= 0) {
        input_rumble(s_nav.clicked_pad, 3);
        if (k < LETTERS) press_letter(k);
        else if (k == C_MOON) press_moon();
        else press_sunny();
    }
    if (!taken) pointers_update();
    // two shells to open with, and a slow show of its own while nobody touches anything
    s_auto += DT;
    float t = app_scene_time();
    if (s_opened < 2 && t > 1.0f + 0.5f * s_opened) {
        launch(UI_W * (s_opened ? 0.8f : 0.62f), UI_H * 0.3f, PEONY, 1);
        s_opened++;
    }
    if (input_idle_frames() < 480 || s_finale >= 0) s_auto = 0;
    else if (s_auto > 2.4f) {
        s_auto = rng_range(&s_rng, 0, 1.2f);
        launch(UI_W * rng_range(&s_rng, 0.5f, 0.92f), UI_H * rng_range(&s_rng, 0.14f, 0.36f), any_kind(), rng_range(&s_rng, 0.8f, 1.2f));
    }
}

static void draw_letter(int i, bool under) {
    const Letter* l = &s_let[i];
    const UiBtn* b = &s_btn[i];
    float a = saturate((app_scene_time() - 0.3f - 0.06f * i) / 0.3f);
    if (a <= 0) return;
    float since = b->press_t >= 0 ? app_time() - b->press_t : 10, hop = since < 0.45f ? sinf(PI_F * minf(since / 0.45f, 0.999f)) : 0;
    float wave = s_finale >= 0 ? 5 * sinf(app_time() * 6 - i * 0.6f) : 1.5f * l->lit * sinf(app_time() * 2.2f - i * 0.7f);
    float y = l->y - (1 - ease_out_back(a)) * 34 - 5 * b->hover - 20 * hop + wave, s = s_size * (1 + 0.06f * b->hover + 0.1f * hop);
    float x = maxf(l->x, UI_SAFE_X + 3 + l->w * 0.5f * s / s_size);
    if (under) {
        float g = a * (0.62f * l->lit + 0.3f * b->hover + 0.5f * hop);
        if (g > 0.02f) d2_circle_grad(x, y, l->w * 1.1f, rgba(255, 178, 64, (u8)(150 * minf(g, 1))), rgba(255, 150, 40, 0));
        text_draw(l->ch, x, y, s, ALIGN_CENTER, rgba(8, 14, 32, (u8)(170 * a)), rgba(8, 14, 32, (u8)(170 * a)));
        return;
    }
    GXColor c = color_lerp(color_lerp(WHITE, rgb(255, 238, 200), b->hover), rgb(255, 206, 92), l->lit);
    text_draw(l->ch, x, y, s, ALIGN_CENTER, ui_fade(c, a), NO_OUTLINE);
}

static float bubble_a(void) { return s_say_t < 0 ? 0 : window(app_time() - s_say_t, 0, 0.14f, 3.5f, 3.8f); }

static void draw_bubble(void) {
    float t = app_time() - s_say_t, a = bubble_a();
    if (a <= 0 || s_btn[C_SUNNY].x < -500) return;
    const char* line = LINES[s_say];
    float e = ease_out_back(saturate(t / 0.22f)), size = 17;
    float w = hud_glyph_text_width(line, size) + 36, h = 40, cx = s_btn[C_SUNNY].x + 58;
    float x = clampf(cx - w * 0.6f, UI_MX, UI_W - UI_MX - w), y = maxf(s_btn[C_SUNNY].y - h - 20, UI_SAFE_Y) + (1 - e) * 10;
    d2_tri(cx - 9, y + h - 1, cx + 9, y + h - 1, cx + 2, y + h + 11, ui_fade(UI_PANEL_BOT, a));
    ui_panel(x, y, w, h, UI_R, a);
    hud_glyph_text(line, x + 18, y + h * 0.5f, size, ALIGN_LEFT, ui_fade(UI_INK, a), NO_OUTLINE);
}

static void draw(void) {
    ui_frame_begin();
    Camera cam;
    camera(&cam);
    Mtx m;
    mtx_trs(m, s_spot, s_face_yaw, v3(1, 1, 1));
    int sh = gfx_shadow_begin(v3_add(s_spot, v3(0, 0.6f, 0)), 0.85f);
    if (sh >= 0) {
        peb_draw_lod(&s_peb, &s_pose, m, 2);
        gfx_shadow_end();
    }
    gfx_camera(&cam);
    place_targets();
    world_draw_sky();
    world_draw_island();
    if (sh >= 0) gfx_shadow_cast(sh, s_spot.y, 0.5f);
    gfx_shadow_blob(s_spot, 0.28f, 0.45f);
    // a warm lamp from the front left, and every burst lights him up for a moment
    V3 dir;
    GXColor sun, amb, lit = with_alpha(s_flash_c, 1);
    gfx_sun_get(&dir, &sun, &amb);
    V3 f = v3_norm(v3_sub(s_spot, s_eye));
    gfx_sun(v3_norm(v3(f.x - 0.75f * f.z, -0.55f, f.z + 0.75f * f.x)), color_lerp(rgb(255, 214, 170), lit, 0.35f * s_flash), color_lerp(rgb(92, 98, 142), lit, 0.4f * s_flash));
    peb_draw_lod(&s_peb, &s_pose, m, 0);
    gfx_sun(dir, sun, amb);
    world_draw_sea(0);
    sky_draw();
    d2_begin();

    float a = ui_appear(0.1f), wide = UI_W > 700;
    d2_shadow(-500, -300, 500 + UI_W * 0.4f, UI_H + 600, 0, UI_W * 0.42f, rgba(4, 10, 26, (u8)(176 * a)));
    ui_caps("Created by", UI_MX + 6, 42, 14, ALIGN_LEFT, ui_fade(UI_ACCENT_LT, a));
    text_font(FONT_DISPLAY);
    for (int i = 0; i < 2 * LETTERS; i++) draw_letter(i % LETTERS, i < LETTERS);
    text_font(FONT_UI);

    // what this is, or the thanks while the finale is on
    float th = s_finale >= 0 ? window(s_finale, 0.2f, 0.7f, FINALE - 0.8f, FINALE - 0.2f) : 0, ta = ui_appear(0.9f) * (1 - th) * (wide ? 1 : 1 - bubble_a());
    float x = UI_MX + 6, y = s_let[LETTERS - 1].y + s_size * 0.40f + 26, w = wide ? 372 : 284;
    ui_display(PI_TITLE, x, y, 26, ALIGN_LEFT, ui_fade(rgb(255, 206, 92), ta), NO_OUTLINE);
    ui_wrap("Eleven games on one sunny island, for one to four players. Written from scratch in C for the Wii, with every face, wave, sound and song made by the console itself.",
            x, y + 28, 16, w, 22, ALIGN_LEFT, ui_fade(rgba(255, 255, 255, 232), ta), NO_OUTLINE);
    if (th > 0) {
        ui_display("Thank you", x, y + 16, 46, ALIGN_LEFT, ui_fade(WHITE, th), NO_OUTLINE);
        ui_display("for playing", x, y + 60, 46, ALIGN_LEFT, ui_fade(WHITE, th), NO_OUTLINE);
    }

    // one star for each secret; the newest one says its name
    float sx = UI_MX + 130 + 44, sy = UI_BOTTOM - UI_BTN_H * 0.5f, sa = ui_appear(0.6f);
    for (int i = 0; i < SEC_COUNT; i++) {
        float pop = s_found[i] ? 1 + 0.9f * (1 - ease_out_cubic(saturate((app_time() - s_found_t[i]) / 0.5f))) : 1;
        d2_star(sx + i * 23, sy, 9 * pop, 0, ui_fade(s_found[i] ? UI_GOLD : rgba(255, 255, 255, 70), sa));
    }
    float na = window(app_time() - s_toast_t, 0, 0.2f, 2.8f, 3.2f);
    if (na > 0) ui_display(SECRET[s_toast], sx - 9, sy - 34, 22, ALIGN_LEFT, ui_fade(UI_GOLD, na), rgba(8, 14, 32, (u8)(170 * na)));

    draw_bubble();
    ui_button(&s_btn[C_BACK], "Back", UI_SECONDARY, BTN_GLYPH_B, s_nav.focus == C_BACK);
    ui_footer("[A] Firework");
    ui_pointers(-1);
}

const Scene scene_credits = {"credits", enter, update, draw, leave};
