// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// main menu: a stack of angled bars on the left, the beach gang live on the right
#include "stage.h"
#include "studio.h"
#include "../core/version.h"

#include <stdio.h>

enum { M_PARTY, M_FREE, M_STUDIO, M_RECORDS, M_OPTIONS, M_COUNT };
static UiBtn s_btn[M_COUNT];
static UiNav s_nav;
static UiConfirm s_quit, s_notice;
static bool s_notice_done;
static int s_last_focus = M_PARTY;
static float s_info_t;
static int s_info_shown = -1;

static const char* TITLE[M_COUNT] = {"Party Mode", "Free Play", "Peb Studio", "Records", "Options"};
static const char* SUB[M_COUNT] = {
    "Play through every game and crown a champion.",
    "Pick any game and play it on its own.",
    "Create and edit the Pebs you play as.",
    "Medals, stars and best scores.",
    "Sound volume, credits and save data."};

static void layout(void) {
    float x = UI_MX, y0 = 98, h = 52, gap = 10;
    float w = UI_W > 700 ? 330 : 280;
    for (int i = 0; i < M_COUNT; i++) {
        static const char* ids[M_COUNT] = {"menu.party", "menu.freeplay", "menu.studio", "menu.records", "menu.options"};
        ui_btn(&s_btn[i], ids[i], x, y0 + i * (h + gap), w, h, 0.05f + i * 0.04f);
    }
}

static void enter(void) {
    ui_whoosh();
    ui_ambience(AMB_MENU);
    layout();
    ui_nav_init(&s_nav, s_btn, M_COUNT, s_last_focus, -1);
    s_nav.dpad = true;
    s_quit.open = false;
    s_info_shown = -1;
    stage_prebuild();
    ui_set_time(TIME_DAY);
    ui_music(MUS_MENU);
    // storage notices, once per boot
    s_notice.open = false;
    if (!s_notice_done) {
        s_notice_done = true;
        if (!save_available())
            ui_confirm_open(&s_notice, "No SD card found", "You can play as usual, but Pebs, medals and records won't be saved this session.", "OK", NULL, false);
        else if (save_restored_from_backup())
            ui_confirm_open(&s_notice, "Save restored from backup", "Your last save couldn't be read, so the previous copy was loaded.", "OK", NULL, false);
    }
}

static void update(void) {
    if (bot_on()) bot_tick();
    layout();
    if (app_transitioning()) return;
    if (s_notice.open) {
        ui_confirm_update(&s_notice);
        return;
    }
    if (s_quit.open) {
        if (ui_confirm_update(&s_quit) == 1) app_quit();
        return;
    }
    if (input_any_down(BTN_HOME) >= 0) {
        ui_confirm_open(&s_quit, "Quit to the Homebrew Channel?", save_available() ? "Your Pebs, medals and records are saved." : "There is no SD card, so this session's progress will be lost.", "Quit", "Cancel", true);
        return;
    }
    if (ui_back_pressed(-1)) {
        sfx_play(SFX_UI_BACK, 0.6f, 1, 0);
        app_goto(&scene_title);
        return;
    }
    int k = ui_nav(&s_nav);
    if (s_nav.focus >= 0) s_last_focus = s_nav.focus;
    if (s_last_focus != s_info_shown) { s_info_shown = s_last_focus; s_info_t = app_time(); }
    if (k < 0) return;
    life_cheer();
    int pad = s_nav.clicked_pad >= 0 ? s_nav.clicked_pad : 0;
    switch (k) {
        case M_PARTY: flow_begin_session(true, pad); app_goto(&scene_players); break;
        case M_FREE: flow_begin_session(false, pad); app_goto(&scene_players); break;
        case M_STUDIO: studio_open_roster(&scene_menu); break;
        case M_RECORDS: app_goto(&scene_records); break;
        case M_OPTIONS: app_goto(&scene_options); break;
    }
}

static void icon(int i, float cx, float cy, float s, GXColor c) {
    switch (i) {
        case M_PARTY: ui_trophy(cx, cy + 1, s * 1.05f, c.a / 255.0f); break;
        case M_FREE:
            for (int k = 0; k < 4; k++) {
                float ox = (k % 2 ? 0.27f : -0.27f) * s, oy = (k / 2 ? 0.27f : -0.27f) * s;
                d2_rrect(cx + ox - s * 0.2f, cy + oy - s * 0.2f, s * 0.4f, s * 0.4f, 2, c);
            }
            break;
        case M_STUDIO:
            d2_circle(cx, cy - s * 0.18f, s * 0.2f, c);
            d2_rrect(cx - s * 0.32f, cy + s * 0.08f, s * 0.64f, s * 0.36f, s * 0.16f, c);
            break;
        case M_RECORDS: d2_star(cx, cy, s * 0.48f, 0, c); break;
        case M_OPTIONS: ui_gear(cx, cy, s * 0.42f, 0, c, ui_fade(UI_DARK, c.a / 255.0f)); break;
    }
}

static void draw_bar(int i) {
    UiBtn* b = &s_btn[i];
    UiXf xf = ui_btn_xf(b);
    if (xf.a <= 0.01f) return;
    bool on = s_nav.focus == i;
    float k = b->hover;
    float h = b->h, w = b->w + 16 * k, x = b->x + xf.slide + 10 * k, y = b->y;
    float pc = b->press_t >= 0 ? saturate(1 - (app_time() - b->press_t) / 0.25f) : 0;
    x += 4 * pc;
    float sk = h * 0.26f;
    ui_skew_shadow(x, y, w, h, sk, xf.a);
    d2_skew_rect_grad(x, y, w, h, sk, ui_fade(rgba(30, 40, 58, 236), xf.a), ui_fade(rgba(18, 25, 38, 236), xf.a));
    if (k > 0.01f) {
        d2_skew_rect_grad(x, y, w * (0.35f + 0.65f * ease_out_cubic(k)), h, sk, ui_fade(UI_ACCENT_LT, xf.a * k), ui_fade(UI_ACCENT_DK, xf.a * k));
        d2_skew_rect(x + w + 8, y, 8, h, sk, ui_fade(WHITE, xf.a * k));
    }
    d2_skew_rect(x + 2, y + 2, w - 4, h * 0.3f, sk * 0.3f, rgba(255, 255, 255, (u8)(20 * xf.a)));
    GXColor ic = on ? WHITE : rgba(150, 214, 240, 255);
    icon(i, x + sk * 0.5f + 34, y + h * 0.5f, 26, ui_fade(ic, xf.a));
    ui_display(TITLE[i], x + sk * 0.5f + 62, y + h * 0.5f + 1, 30, ALIGN_LEFT, ui_fade(WHITE, xf.a), NO_OUTLINE);
    (void)on;
}

static void draw(void) {
    ui_frame_begin();
    float t = app_time();
    Camera c;
    life_menu_camera(&c, t);
    life_cast_shadows();
    gfx_camera(&c);
    world_draw_sky();
    world_draw_island();
    life_draw();
    world_draw_sea(0);
    fx_draw();
    d2_begin();
    // broadcast grade: darker on the left where the menu sits
    d2_rect_grad(0, 0, UI_W, UI_H, rgba(6, 14, 30, 30), rgba(6, 14, 30, 100));
    d2_shadow(-500, -300, 500 + UI_W * 0.42f, UI_H + 600, 0, UI_W * 0.5f, rgba(6, 14, 30, 170));
    float a = ui_appear(0);
    float m = UI_MX;
    text_font(FONT_DISPLAY);
    float wm = text_width(PI_TITLE, 46);
    text_font(FONT_UI);
    ui_wordmark(m + 6 + wm * 0.5f, 54, 46, a, true);
    // star tally
    char buf[24];
    snprintf(buf, sizeof buf, "%d / %d", progress_stars(), progress_max_stars());
    text_font(FONT_DISPLAY);
    float tw = text_width(buf, 26);
    text_font(FONT_UI);
    float sw = tw + 64, sh = 40, sx = UI_W - m - sw + (1 - ease_out_cubic(a)) * 60, sy = 34;
    d2_skew_rect(sx, sy, sw, sh, 10, rgba(20, 27, 40, (u8)(220 * a)));
    d2_star(sx + 30, sy + sh * 0.5f, 11, 0, ui_fade(UI_GOLD, a));
    ui_display(buf, sx + 48, sy + sh * 0.5f + 1, 26, ALIGN_LEFT, ui_fade(WHITE, a), NO_OUTLINE);
    ui_caps("Stars", sx + sw - 4, sy + sh + 13, 11, ALIGN_RIGHT, ui_fade(WHITE, a * 0.8f));

    for (int i = 0; i < M_COUNT; i++) draw_bar(i);
    // description of the highlighted mode
    int f = s_last_focus;
    float ia = ui_appear(0.3f) * ease_out_cubic(saturate((app_time() - s_info_t) / 0.22f));
    float iy = s_btn[M_COUNT - 1].y + s_btn[M_COUNT - 1].h + 20;
    d2_rect(m, iy, 3, 42, ui_fade(UI_ACCENT, ia));
    ui_wrap(SUB[f], m + 16 - (1 - ia) * 10, iy + 11, 16, UI_W > 700 ? 340 : 260, 20, ALIGN_LEFT, ui_fade(WHITE, ia), NO_OUTLINE);
    ui_footer("[A] Select   [B] Title   [HOME] Quit");
    ui_confirm_draw(&s_quit);
    ui_confirm_draw(&s_notice);
    ui_pointers(-1);
}

const Scene scene_menu = {"menu", enter, update, draw, NULL};
