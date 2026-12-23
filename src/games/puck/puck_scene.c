// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// pier puck scenery round the table: the chalk scoreboard, deck lanterns, gulls and a few
// onlookers. all placed in table space on the pier deck
#include "puck.h"
#include "../../core/audio.h"
#include "../../core/crowd.h"
#include "../../core/draw2d.h"

#define DECK_Y   (-TABLE_H)
#define N_FLY    2
#define CHALK    rgb(236, 234, 224)

typedef struct { Peb peb; PebPose pose; V3 at; float yaw, ph; } Fan;
typedef struct { float ang, speed, r, h, ph; V3 c; } Flyer;

static Mesh *s_m_board, *s_m_stroke, *s_m_dot, *s_m_lantern, *s_m_gull, *s_m_wing, *s_m_legs;
static Fan s_fan[N_FANS];
static Flyer s_fly[N_FLY];
static float s_t, s_cheer, s_peck, s_head;
static Rng s_rng;
static V3 s_board_at, s_gull_at, s_lamp_at[2];
static float s_board_yaw;
static int s_last_count[4];
static float s_stroke_t[4];

static Mtx s_bx;
static f32 (*XF(V3 p, V3 r, V3 sc))[4] {
    mtx_trs_local(s_bx, p, r, sc);
    return s_bx;
}

// the slate's own frame: tilted back on its easel
static void panel_mtx(Mtx out) { mtx_trs_local(out, v3(0, 0.74f, 0.03f), v3(-0.21f, 0, 0), v3(1, 1, 1)); }

static void build_board(void) {
    GXColor wal = rgb(150, 104, 70), slate = rgb(84, 102, 96);
    Mtx P, m;
    panel_mtx(P);
    mb_begin(0);
    // easel legs
    for (int s = -1; s <= 1; s += 2) mb_box(XF(v3(s * 0.34f, 0.55f, 0.02f), v3(-0.12f, 0, 0), v3(0.035f, 1.12f, 0.035f)), wal);
    mb_box(XF(v3(0, 0.47f, -0.235f), v3(0.38f, 0, 0), v3(0.035f, 1.0f, 0.035f)), wal);
    // slate in a walnut frame with a chalk tray
    mtx_trs_local(m, v3(0, 0, 0), v3(0, 0, 0), v3(0.78f, 0.58f, 0.02f));
    mtx_mul(m, P, m);
    mb_box(m, slate);
    static const float fx[4][4] = {{0, 0.29f, 0.8f, 0.035f}, {0, -0.29f, 0.8f, 0.035f}, {0.39f, 0, 0.035f, 0.6f}, {-0.39f, 0, 0.035f, 0.6f}};
    for (int k = 0; k < 4; k++) {
        mtx_trs_local(m, v3(fx[k][0], fx[k][1], 0.005f), v3(0, 0, 0), v3(fx[k][2], fx[k][3], 0.035f));
        mtx_mul(m, P, m);
        mb_box(m, wal);
    }
    mtx_trs_local(m, v3(0, -0.315f, 0.03f), v3(0, 0, 0), v3(0.7f, 0.018f, 0.05f));
    mtx_mul(m, P, m);
    mb_box(m, wal);
    s_m_board = mb_end(0);
    art_bake(s_m_board, MAT_MATTE, NULL);
    mb_begin(0);
    mb_box(NULL, WHITE);
    s_m_stroke = mb_end(0);
    mb_begin(0);
    mb_disc(XF(v3(0, 0, 0), v3(PI_F * 0.5f, 0, 0), v3(1, 1, 1)), 14, WHITE);
    s_m_dot = mb_end(0);
}

// a low iron deck lantern with brass bands and a pale glass globe
static void build_lantern(void) {
    GXColor iron = rgb(40, 40, 44), brass = rgb(214, 168, 84), glass = rgb(214, 226, 230);
    static const float r[] = {0.0f, 0.075f, 0.07f, 0.04f, 0.032f, 0.032f, 0.05f, 0.06f, 0.07f, 0.064f, 0.075f, 0.05f, 0.012f, 0.0f};
    static const float y[] = {0.0f, 0.0f, 0.04f, 0.07f, 0.1f, 0.52f, 0.54f, 0.56f, 0.6f, 0.72f, 0.74f, 0.79f, 0.82f, 0.83f};
    GXColor c[13] = {iron, iron, iron, iron, iron, brass, brass, glass, glass, brass, iron, iron, iron};
    mb_begin(0);
    art_lathe(v3(0, 0, 0), r, y, c, 14, 14);
    s_m_lantern = mb_end(0);
    art_bake(s_m_lantern, MAT_LACQ, NULL);
}

static void build_gull(void) {
    GXColor white = rgb(240, 240, 236), grey = rgb(150, 158, 166), dark = rgb(40, 40, 44), beak = rgb(232, 186, 60);
    mb_begin(0);
    mb_sphere(XF(v3(0, 0, 0), v3(0, 0, 0), v3(0.045f, 0.042f, 0.11f)), 10, 6, white);
    mb_sphere(XF(v3(0, 0.018f, -0.01f), v3(0, 0, 0), v3(0.04f, 0.03f, 0.09f)), 8, 5, grey);
    mb_sphere(XF(v3(0, 0.045f, 0.09f), v3(0, 0, 0), v3(0.032f, 0.032f, 0.036f)), 8, 6, white);
    mb_cone(XF(v3(0, 0.04f, 0.12f), v3(PI_F * 0.5f, 0, 0), v3(0.009f, 0.04f, 0.009f)), 6, false, beak);
    mb_sphere(XF(v3(0, 0.012f, -0.11f), v3(0, 0, 0), v3(0.022f, 0.01f, 0.04f)), 6, 3, dark);
    s_m_gull = mb_end(0);
    art_bake(s_m_gull, MAT_MATTE, NULL);
    // one wing, shoulder at the origin reaching +x; drawn mirrored for the other side
    mb_begin(0);
    V3 up = v3(0, 1, 0);
    V3 a0 = v3(0, 0, 0.035f), a1 = v3(0, 0, -0.04f), b0 = v3(0.14f, 0.0f, 0.02f), b1 = v3(0.14f, 0.0f, -0.05f), c0 = v3(0.24f, 0, -0.02f), c1 = v3(0.24f, 0, -0.06f);
    u16 i0 = mb_vert(a0, up, grey), i1 = mb_vert(b0, up, grey), i2 = mb_vert(b1, up, grey), i3 = mb_vert(a1, up, grey);
    mb_quad(i0, i3, i2, i1);
    u16 j0 = mb_vert(b0, up, grey), j1 = mb_vert(c0, up, dark), j2 = mb_vert(c1, up, dark), j3 = mb_vert(b1, up, grey);
    mb_quad(j0, j3, j2, j1);
    s_m_wing = mb_end(0);
    art_bake(s_m_wing, MAT_MATTE, NULL);
    mb_begin(0);
    for (int s = -1; s <= 1; s += 2) mb_cylinder(XF(v3(s * 0.015f, 0, 0), v3(0, 0, 0), v3(0.004f, 0.06f, 0.004f)), 5, false, beak);
    s_m_legs = mb_end(0);
}

void scene_init(u32 seed, const Peb* const* fans) {
    s_rng.s = seed * 1103515245u + 12345u;
    s_t = s_cheer = 0;
    s_peck = 2.0f;
    s_head = 0;
    memset(s_last_count, 0, sizeof s_last_count);
    for (int i = 0; i < 4; i++) s_stroke_t[i] = 1;
    build_board();
    build_lantern();
    build_gull();
    float xo = g_ph.t.xo, zo = g_ph.t.zo;
    s_board_at = v3(-(xo + 0.5f), DECK_Y, -(zo + 0.62f));
    s_board_yaw = 0.42f;
    for (int i = 0; i < 2; i++) s_lamp_at[i] = v3((i ? 0.46f : -0.46f) * (xo + 0.6f), DECK_Y, -(zo + 1.35f));
    s_gull_at = v3(0.05f, DECK_Y, -(zo + 1.1f));
    // a few onlookers: one at the far corner, two at the pier rail either side of the players
    static const float fp[N_FANS][3] = {{1.0f, 0.55f, 0.6f}, {-0.64f, 0.85f, -0.25f}, {0.66f, 0.9f, 0.2f}};
    for (int i = 0; i < N_FANS; i++) {
        Fan* f = &s_fan[i];
        f->at = v3(fp[i][0] * (xo + 0.6f), DECK_Y, -(zo + fp[i][1]));
        f->yaw = fp[i][2] + rng_range(&s_rng, -0.15f, 0.15f);
        f->peb = *fans[i];
        pose_reset(&f->pose);
        f->ph = rng_range(&s_rng, 0, 3);
    }
    for (int i = 0; i < N_FLY; i++) {
        Flyer* g = &s_fly[i];
        g->c = v3(i ? -1.4f : 0.9f, DECK_Y - 0.35f - i * 0.15f, -(zo + 2.6f + i * 0.8f));
        g->r = 1.1f + 0.4f * i;
        g->ang = rng_range(&s_rng, 0, TAU_F);
        g->speed = (i ? -0.42f : 0.5f);
        g->ph = rng_range(&s_rng, 0, 5);
    }
}

void scene_free(void) {
    Mesh** all[] = {&s_m_board, &s_m_stroke, &s_m_dot, &s_m_lantern, &s_m_gull, &s_m_wing, &s_m_legs};
    for (int i = 0; i < ARRAY_LEN(all); i++) {
        mesh_free(*all[i]);
        *all[i] = NULL;
    }
}

void scene_cheer(float secs) { s_cheer = maxf(s_cheer, secs); }

void scene_update(bool tally) {
    s_t += DT;
    for (int i = 0; i < N_FANS; i++) {
        Fan* f = &s_fan[i];
        f->ph += DT;
        bool cheer = (s_cheer > 0 && f->ph > 0.15f * i) || tally;
        PebAnim a = cheer ? PEB_CHEER : ((int)(f->ph * 0.2f + i) % 9 == 0 ? PEB_WAVE : PEB_IDLE);
        if (a != f->pose.anim) {
            f->pose.anim = a;
            f->pose.t = 0;
        }
        f->pose.t += DT;
        f->pose.face = cheer ? FACE_HAPPY : FACE_AUTO;
    }
    s_cheer -= DT;
    for (int i = 0; i < N_FLY; i++) s_fly[i].ang += s_fly[i].speed * DT;
    // the deck gull pecks and looks about, and now and then calls
    s_peck -= DT;
    if (s_peck <= 0) {
        s_peck = rng_range(&s_rng, 1.5f, 4.0f);
        s_head = rng_range(&s_rng, -0.9f, 0.9f);
        if (rng_f(&s_rng) < 0.25f) sfx_play(SFX_GULL, 0.25f, rng_range(&s_rng, 0.9f, 1.1f), 0.6f);
    }
    for (int i = 0; i < 4; i++) s_stroke_t[i] = minf(1, s_stroke_t[i] + DT * 2.5f);
}

static void draw_at(const Mesh* m, Mtx base, V3 p, V3 r, V3 sc, GXColor tint) {
    Mtx l, w;
    mtx_trs_local(l, p, r, sc);
    mtx_mul(w, base, l);
    gfx_draw_unlit(m, w, tint);
}

static void chalk_text(Mtx board, const char* s, float x, float y, float size, float room, int align) {
    Mtx l, w;
    mtx_trs(l, v3(x, y, 0.014f), 0, v3(1, 1, 1));
    mtx_mul(w, board, l);
    text_in_world(s, w, size * minf(1, room / text_width(s, size)), align, with_alpha(CHALK, 0.9f));
}

// one row per side: who, then a stroke per goal in bundles of five
static void draw_board(const int* score, int nside, const GXColor* col, const char (*name)[24]) {
    Mtx b, P, BP;
    mtx_trs(b, s_board_at, s_board_yaw, v3(1, 1, 1));
    mtx_mul(b, g_tbl, b);
    gfx_draw_unlit(s_m_board, b, WHITE);
    panel_mtx(P);
    mtx_mul(BP, b, P);
    text_font(FONT_DISPLAY);
    chalk_text(BP, "PIER PUCK", 0, 0.214f, 0.075f, 0.6f, ALIGN_CENTER);
    draw_at(s_m_stroke, BP, v3(0, 0.163f, 0.014f), v3(0, 0, 0.008f), v3(0.62f, 0.007f, 0.003f), CHALK);
    // two sides have room for the strokes under the name, more put them beside it
    const bool two = nside <= 2;
    const float span = 0.4f / maxf((float)nside, 2.0f), pitch = two ? 0.036f : 0.027f, tall = two ? 0.085f : 0.07f, thick = two ? 0.014f : 0.012f;
    for (int r = 0; r < nside; r++) {
        if (score[r] > s_last_count[r]) s_stroke_t[r] = 0;
        s_last_count[r] = score[r];
        float mid = 0.148f - (r + 0.5f) * span, yn = two ? mid + 0.046f : mid, ys = two ? mid - 0.042f : mid;
        draw_at(s_m_dot, BP, v3(-0.328f, yn, 0.013f), v3(0, 0, 0), v3(0.02f, 0.02f, 1), col[r]);
        if (g_mode == MODE_TEAMS) draw_at(s_m_dot, BP, v3(-0.303f, yn, 0.014f), v3(0, 0, 0), v3(0.02f, 0.02f, 1), PLAYER_COLORS[r + 2]);
        chalk_text(BP, name[r], g_mode == MODE_TEAMS ? -0.265f : -0.29f, yn, two ? 0.075f : 0.066f, two ? 0.6f : 0.27f, ALIGN_LEFT);
        int n = clampi(score[r], 0, two ? 15 : 10);
        for (int k = 0; k < n; k++) {
            int g = k / 5, idx = k % 5;
            float grow = k == n - 1 ? ease_out_cubic(s_stroke_t[r]) : 1, x0 = (two ? -0.3f : 0.03f) + g * pitch * 5.2f;
            // hand-drawn: a little lean and length variation per stroke
            float lean = 0.06f * ((k * 7919) % 5 - 2) / 2.0f, h = tall * (1 + 0.12f * ((k * 104729) % 3));
            if (idx < 4) draw_at(s_m_stroke, BP, v3(x0 + idx * pitch, ys, 0.014f), v3(0, 0, lean), v3(thick, h * grow, 0.003f), CHALK);
            else draw_at(s_m_stroke, BP, v3(x0 + 1.5f * pitch, ys, 0.016f), v3(0, 0, -1.05f), v3(thick, 4.6f * pitch * grow, 0.003f), CHALK);
        }
    }
    text_font(FONT_UI);
}

void scene_draw(const int* score, int nside, const GXColor* col, const char (*name)[24]) {
    draw_board(score, nside, col, name);
    Mtx l, w;
    gfx_gloss(0.6f);
    for (int i = 0; i < 2; i++) {
        mtx_trs(l, s_lamp_at[i], 0, v3(1, 1, 1));
        mtx_mul(w, g_tbl, l);
        gfx_draw_unlit(s_m_lantern, w, WHITE);
    }
    gfx_gloss(0);
    // the deck gull: a peck dips the body, the head turns between pecks
    float peck = s_peck < 0.25f ? sinf(s_peck / 0.25f * PI_F) : 0;
    mtx_trs_local(l, v3_add(s_gull_at, v3(0, 0.06f, 0)), v3(0.5f * peck, 0.6f + s_head * 0.3f, 0), v3(1, 1, 1));
    mtx_mul(w, g_tbl, l);
    gfx_draw_unlit(s_m_gull, w, WHITE);
    mtx_trs(l, s_gull_at, 0.6f, v3(1, 1, 1));
    mtx_mul(w, g_tbl, l);
    gfx_draw_unlit(s_m_legs, w, WHITE);
    gfx_shadow_blob(tbl_w(v3(s_gull_at.x, DECK_Y - 0.026f, s_gull_at.z)), 0.08f, 0.4f);
    // gulls riding the breeze beyond the end of the pier, flapping in short bursts
    gfx_cull(GX_CULL_NONE);
    for (int i = 0; i < N_FLY; i++) {
        Flyer* g = &s_fly[i];
        V3 p = v3(g->c.x + cosf(g->ang) * g->r, g->c.y + sinf(g->ang * 2 + g->ph) * 0.08f, g->c.z + sinf(g->ang) * g->r * 0.6f);
        float dx = -sinf(g->ang) * g->r * g->speed, dz = cosf(g->ang) * g->r * 0.6f * g->speed;
        float yaw = atan2f(dx, dz), bank = g->speed > 0 ? -0.35f : 0.35f;
        float cyc = fmodf(s_t * 0.5f + g->ph, 3.0f);
        float flap = cyc < 1.0f ? sinf(s_t * 10 + g->ph) * 0.55f : 0.12f;
        Mtx base;
        mtx_trs_local(l, p, v3(0, yaw, bank), v3(1, 1, 1));
        mtx_mul(base, g_tbl, l);
        gfx_draw_unlit(s_m_gull, base, WHITE);
        draw_at(s_m_wing, base, v3(0.03f, 0.02f, 0), v3(0, 0, flap), v3(1, 1, 1), WHITE);
        draw_at(s_m_wing, base, v3(-0.03f, 0.02f, 0), v3(0, 0, -flap), v3(-1, 1, 1), WHITE);
    }
    gfx_cull(GX_CULL_BACK);
    for (int i = 0; i < N_FANS; i++) {
        Fan* f = &s_fan[i];
        mtx_trs(l, f->at, f->yaw, v3(FAN_SCALE, FAN_SCALE, FAN_SCALE));
        mtx_mul(w, g_tbl, l);
        peb_draw_lod(&f->peb, &f->pose, w, peb_lod_for(tbl_w(f->at)));
        gfx_shadow_blob(tbl_w(v3(f->at.x, DECK_Y - 0.025f, f->at.z)), 0.4f, 0.4f);
    }
    gfx_shadow_blob(tbl_w(v3(s_board_at.x, DECK_Y - 0.025f, s_board_at.z - 0.08f)), 0.5f, 0.35f);
    for (int i = 0; i < 2; i++) gfx_shadow_blob(tbl_w(v3(s_lamp_at[i].x, DECK_Y - 0.025f, s_lamp_at[i].z)), 0.14f, 0.45f);
}
