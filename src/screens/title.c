// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// title: a slow cinematic glide down onto the beach, the wordmark, "press a"
#include "flow.h"
#include "studio.h"
#include "../core/version.h"

#include <stdio.h>

static float s_press_t;       // app_time() when A was pressed, <0 not yet, huge = handled
static bool s_nudge, s_nudge_seen;
static float s_nudge_t;
static UiBtn s_btn[2];
static UiNav s_nav;
static UiConfirm s_quit;

bool g_bot_title_nudge;

static int s_from_boot = 2;

static void enter(void) {
    if (s_from_boot > 0) s_from_boot--;
    s_press_t = -1;
    s_nudge = false;
    s_quit.open = false;
    ui_set_time(TIME_DAY);
    ui_music(MUS_TITLE);
    ui_ambience(AMB_BEACH);
    fx_clear();
}

static void nudge_layout(float* x, float* y, float* w, float* h) {
    *w = 576; *h = 240;
    *x = UI_W * 0.5f - *w * 0.5f; *y = UI_H * 0.5f - *h * 0.5f;
    // the way out on the left, the action on the right, like every dialog
    float sk = UI_BTN_H * 0.24f, tx = *x + 200, r = *x + *w - 26 - sk, later = 112, by = *y + *h - 26 - UI_BTN_H;
    ui_btn(&s_btn[1], "title.later", tx, by, later, UI_BTN_H, -10);
    ui_btn(&s_btn[0], "title.make", tx + later + 20, by, r - tx - later - 20, UI_BTN_H, -10);
}

static void open_nudge(void) {
    s_nudge = s_nudge_seen = true;
    s_nudge_t = app_time();
    ui_nav_init(&s_nav, s_btn, 2, 0, -1);
    s_btn[0].confirm = true;
    sfx_play(SFX_UI_TOGGLE, 0.6f, 1, 0);
}

static void update(void) {
    if (bot_on()) bot_tick();
    g_bot_title_nudge = s_nudge;
    float t = app_scene_time();
    if (s_quit.open) {
        if (ui_confirm_update(&s_quit) == 1) app_quit();
        return;
    }
    if (s_nudge) {
        float x, y, w, h;
        nudge_layout(&x, &y, &w, &h);
        if (app_time() - s_nudge_t < 0.25f) return;
        int k = ui_nav(&s_nav);
        if (ui_back_pressed(-1)) { sfx_play(SFX_UI_BACK, 0.6f, 1, 0); k = 1; }
        // the panel stays up until the fade has covered it
        if (k == 0) studio_open(-1, &scene_menu);
        else if (k == 1) app_goto(&scene_menu);
        return;
    }
    if (input_any_down(BTN_HOME) >= 0) {
        ui_confirm_open(&s_quit, "Quit to the Homebrew Channel?", flow_quit_note(), "Quit", "Cancel", true);
        return;
    }
    if (s_press_t < 0 && t > 0.8f) {
        int c = input_any_down(BTN_A | BTN_PLUS);
        if (c >= 0) {
            s_press_t = app_time();
            g_flow.lead_pad = c;
            sfx_play(SFX_UI_CONFIRM, 0.85f, 1, 0);
            life_cheer();
        }
    }
    // everyone on the beach gets to cheer before the menu covers them
    if (s_press_t >= 0 && s_press_t < 1e8f && app_time() - s_press_t > 0.85f && !app_transitioning()) {
        s_press_t = 1e9f;
        if (g_save.plays == 0 && !s_nudge_seen) open_nudge();
        else app_goto(&scene_menu);
    }
}

// a crane shot: high over the lagoon, gliding down onto the beach gang with the waterfall
// and the lighthouse headland behind them
static void title_camera(Camera* c, float t) {
    V3 b = life_beach_center(), d = life_sea_dir(), side = v3(-d.z, 0, d.x);
    float k = ease_in_out(saturate(t / 6.0f));
    float sway = 0.22f * sinf(t * 0.06f) * k;
    V3 back = v3(-(d.x * cosf(sway) - side.x * sinf(sway)), 0, -(d.z * cosf(sway) - side.z * sinf(sway)));
    // 4:3 sees less to the sides: step back so the whole gang stays in frame
    float dist = UI_W > 700 ? 6.4f : 8.6f;
    V3 eye_close = v3_add(b, v3_add(v3_add(v3_scale(back, dist), v3_scale(side, 0.5f)), v3(0, UI_W > 700 ? 1.4f : 1.55f, 0)));
    V3 tgt_close = v3_add(b, v3_add(v3_add(v3_scale(d, 1.6f), v3_scale(side, 0.5f)), v3(0, 1.35f, 0)));
    V3 eye_wide = v3_add(b, v3_add(v3_add(v3_scale(d, -17), v3_scale(side, -3)), v3(0, 11, 0)));
    V3 tgt_wide = v3_add(b, v3_add(v3_scale(d, 9), v3(0, 2.5f, 0)));
    c->eye = v3_lerp(eye_wide, eye_close, k);
    c->target = v3_lerp(tgt_wide, tgt_close, k);
    c->eye.y = maxf(c->eye.y, world_island_height(c->eye.x, c->eye.z) + 1.2f);
    c->up = v3(0, 1, 0);
    c->fovy = lerpf(54, 42, k);
    c->znear = 0.2f;
    c->zfar = 600;
}

static void draw(void) {
    ui_frame_begin();
    float t = app_scene_time();
    Camera c;
    title_camera(&c, t);
    life_cast_shadows();
    gfx_camera(&c);
    world_draw_sky();
    world_draw_island();
    life_draw();
    world_draw_sea(0);
    fx_draw();
    d2_begin();
    // footage: the crane shot alone, without type or pointers (title_clean=1)
    if (test_active() && test_get_int("title_clean", 0)) return;
    // cinematic grade: letterbox-soft top and bottom so white type reads on any sky
    d2_rect_grad(0, 0, UI_W, 230, rgba(6, 16, 36, 110), rgba(6, 16, 36, 0));
    d2_rect_grad(0, UI_H - 150, UI_W, 150, rgba(6, 16, 36, 0), rgba(6, 16, 36, 130));

    // the first entry follows the boot splash: the island rises out of its dark backdrop
    if (s_from_boot > 0) {
        float v = 1 - smoothstep(0.1f, 1.8f, t);
        if (v > 0) d2_rect(0, 0, UI_W, UI_H, rgba(7, 11, 22, (u8)(255 * v)));
    }
    float appear = saturate((t - 0.25f) / 1.0f);
    // a card on top would cut through it: the small line steps back for the question, all of it for the welcome
    float asked = !s_quit.title ? 0 : s_quit.open ? saturate((app_time() - s_quit.t0) / 0.14f) : 1 - saturate((app_time() - s_quit.t1) / 0.14f);
    float mark = s_nudge ? 1 - saturate((app_time() - s_nudge_t) / 0.15f) : lerpf(1, 0.35f, asked);
    if (mark > 0) ui_wordmark(UI_W * 0.5f, 120, 96, minf(appear, mark), true);

    float pa = saturate((t - 2.0f) / 0.4f);
    if (pa > 0 && !s_nudge) {
        bool pressed = s_press_t >= 0;
        float pulse = pressed ? 1 : 0.55f + 0.45f * (0.5f + 0.5f * sinf(app_time() * 3.0f));
        const char* msg = "Press [A] to start";
        float s = 20, tw = hud_glyph_text_width(msg, s);
        float w = tw + 64, h = 44, x = UI_W * 0.5f - w * 0.5f, y = UI_H - 92;
        float e = ease_out_cubic(pa);
        if (pressed) pa *= 1 - saturate((app_time() - s_press_t - 0.25f) / 0.25f);
        d2_skew_rect(x - (1 - e) * 40, y, w, h, 10, rgba(14, 22, 36, (u8)(200 * pa)));
        if (pressed) {
            float f = 1 - saturate((app_time() - s_press_t) / 0.35f);
            d2_skew_rect(x, y, w, h, 10, ui_fade(UI_ACCENT, f));
        }
        hud_glyph_text(msg, x + 34 - (1 - e) * 40, y + h * 0.5f, s, ALIGN_LEFT, ui_fade(WHITE, pa * pulse), NO_OUTLINE);
    }
    float fa = saturate((t - 1.0f) / 0.6f);
    text_draw("\xA9 " PI_YEAR " " PI_AUTHOR, UI_MX, UI_BOTTOM - 10, 14, ALIGN_LEFT, rgba(255, 255, 255, (u8)(190 * fa)), NO_OUTLINE);
    text_draw("v" PI_VERSION, UI_W - UI_MX, UI_BOTTOM - 10, 14, ALIGN_RIGHT, rgba(255, 255, 255, (u8)(150 * fa)), NO_OUTLINE);

    if (s_nudge) {
        float x, y, w, h;
        nudge_layout(&x, &y, &w, &h);
        float nt = app_time() - s_nudge_t;
        float a = saturate(nt / 0.15f), e = ease_out_cubic(saturate(nt / 0.24f));
        d2_rect(0, 0, UI_W, UI_H, rgba(8, 14, 26, (u8)(140 * a)));
        float yy = y + (1 - e) * 16;
        ui_panel(x, yy, w, h, UI_R, a);
        d2_rect(x, yy, 5, h, ui_fade(UI_ACCENT, a));
        d2_rrect_grad(x + 26, yy + 26, 150, h - 52, 4, ui_fade(UI_ACCENT_LT, a), ui_fade(UI_ACCENT_DK, a));
        if (e > 0.9f) peb_portrait(peb_owner(), FACE_HAPPY, x + 27, yy + h - 26 - 164, 148, 164, app_time());
        float tx = x + 200;
        ui_display("Welcome to Pebble Isle", tx, yy + 44, 30, ALIGN_LEFT, ui_fade(UI_INK, a), NO_OUTLINE);
        ui_wrap("Create your own Peb to play as, or jump straight in with the guest cast. You can make Pebs any time in Peb Studio.", tx, yy + 80, 16,
                x + w - 26 - tx, 22, ALIGN_LEFT, ui_fade(UI_INK_SOFT, a), NO_OUTLINE);
        for (int i = 1; i >= 0; i--) {
            UiBtn b = s_btn[i];
            b.y += yy - y;
            b.hide = 1 - a;
            ui_button(&b, i ? "Later" : "Create a Peb", i ? UI_SECONDARY : UI_PRIMARY, -1, s_nav.focus == i);
        }
    }
    ui_confirm_draw(&s_quit);
    ui_pointers(-1);
}

const Scene scene_title = {"title", enter, update, draw, NULL};
