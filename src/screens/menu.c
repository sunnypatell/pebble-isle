// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// main menu: a stack of angled bars on the left, the beach gang live on the right
#include "stage.h"
#include "studio.h"
#include "../core/version.h"

#include <stdio.h>

enum { M_PARTY, M_FREE, M_STUDIO, M_RECORDS, M_OPTIONS, M_CREDITS, M_COUNT };
static UiBtn s_btn[M_COUNT];
static UiNav s_nav;
static UiConfirm s_quit, s_notice;
static bool s_notice_done;
static int s_last_focus = M_PARTY;
static float s_info_t;
static int s_info_shown = -1;

static const char* TITLE[M_COUNT] = {"Party Mode", "Free Play", "Peb Studio", "Records", "Options", "Credits"};
static const char* SUB[M_COUNT] = {
    "Play a run of games and crown a champion.",
    "Pick any game and play it on its own.",
    "Create and edit the Pebs you play as.",
    "Medals, stars and best scores.",
    "Sound, rumble and save data.",
    "Who made this, and a sky full of secrets."};

static void layout(void) {
    float x = UI_MX, y0 = 94, h = 45, gap = 8;
    float w = UI_W > 700 ? 330 : 280;
    for (int i = 0; i < M_COUNT; i++) {
        static const char* ids[M_COUNT] = {"menu.party", "menu.freeplay", "menu.studio", "menu.records", "menu.options", "menu.credits"};
        ui_btn(&s_btn[i], ids[i], x, y0 + i * (h + gap), w, h, 0.05f + i * 0.04f);
    }
}

static void enter(void) {
    ui_whoosh();
    ui_set_time(TIME_DAY);               // first: the ambience asks whether it is night
    ui_ambience(AMB_MENU);
    layout();
    ui_nav_init(&s_nav, s_btn, M_COUNT, s_last_focus, -1);
    s_quit.open = false;
    s_info_shown = -1;
    stage_prebuild();
    ui_music(MUS_MENU);
    // storage notices, once per boot
    s_notice.open = false;
    if (!s_notice_done) {
        s_notice_done = true;
        if (!flow_card())
            ui_confirm_open(&s_notice, "No SD card or USB drive found", "You can play as usual, but Pebs, medals and records won't be saved this session.", "OK", NULL, false);
        else if (flow_restored())
            ui_confirm_open(&s_notice, "Save restored from backup", "Your last save couldn't be read, so the previous copy was loaded.", "OK", NULL, false);
        else if (save_kept_unread())
            ui_confirm_open(&s_notice, "Starting fresh", "Your last save couldn't be read. It's still there, as save.old in the pebble folder.", "OK", NULL, false);
    }
}

static void update(void) {
    if (bot_on()) bot_tick();
    layout();
    if (app_transitioning()) return;
    if (!s_notice.open && !s_quit.open && flow_save_failed())
        ui_confirm_open(&s_notice, "Couldn't save", "The SD card or USB drive is full, locked or was taken out. New Pebs, medals and records are kept only until you quit.", "OK", NULL, true);
    if (s_notice.open) {
        ui_confirm_update(&s_notice);
        return;
    }
    if (s_quit.open) {
        if (ui_confirm_update(&s_quit) == 1) app_quit();
        return;
    }
    if (input_any_down(BTN_HOME) >= 0) {
        ui_confirm_open(&s_quit, "Quit to the Homebrew Channel?", flow_quit_note(), "Quit", "Cancel", true);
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
    flow_set_lead_pad(pad);
    switch (k) {
        case M_PARTY: flow_begin_session(true, pad); app_goto(&scene_players); break;
        case M_FREE: flow_begin_session(false, pad); app_goto(&scene_players); break;
        case M_STUDIO: studio_open_roster(&scene_menu); break;
        case M_RECORDS: app_goto(&scene_records); break;
        case M_OPTIONS: app_goto(&scene_options); break;
        case M_CREDITS: app_goto(&scene_credits); break;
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
        case M_CREDITS:
            // a firework: eight rays round a spark
            for (int k = 0; k < 8; k++) {
                float a = k * PI_F / 4, r = (k & 1 ? 0.4f : 0.5f) * s;
                d2_line(cx + sinf(a) * s * 0.2f, cy - cosf(a) * s * 0.2f, cx + sinf(a) * r, cy - cosf(a) * r, 2.6f, c);
            }
            d2_circle(cx, cy, 2.2f, c);
            break;
    }
}

static void draw_bar(int i) {
    UiBtn* b = &s_btn[i];
    UiXf xf = ui_btn_xf(b);
    if (xf.a <= 0.01f) return;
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
    // light on the upper half, inside the bar's own slant
    d2_skew_rect_grad(x + sk * 0.5f, y, w, h * 0.5f, sk * 0.5f, rgba(255, 255, 255, (u8)(34 * xf.a)), rgba(255, 255, 255, (u8)(8 * xf.a)));
    GXColor ic = color_lerp(rgb(150, 214, 240), WHITE, k);
    icon(i, x + sk * 0.5f + 34, y + h * 0.5f, 26, ui_fade(ic, xf.a));
    ui_display(TITLE[i], x + sk * 0.5f + 62, y + h * 0.5f, 30, ALIGN_LEFT, ui_fade(WHITE, xf.a), NO_OUTLINE);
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
    float sw = tw + 66, sh = 40, sx = UI_W - m - sw - 10 + (1 - ease_out_cubic(a)) * 60, sy = 34;
    ui_skew_shadow(sx, sy, sw, sh, 10, a);
    d2_skew_rect_grad(sx, sy, sw, sh, 10, ui_fade(UI_DARK2, a), ui_fade(UI_DARK, a));
    d2_star(sx + 30, sy + sh * 0.5f, 11, 0, ui_fade(UI_GOLD, a));
    ui_display(buf, sx + 48, sy + sh * 0.5f, 26, ALIGN_LEFT, ui_fade(WHITE, a), NO_OUTLINE);

    for (int i = 0; i < M_COUNT; i++) draw_bar(i);
    // description of the highlighted mode
    int f = s_last_focus;
    float ia = ui_appear(0.3f) * ease_out_cubic(saturate((app_time() - s_info_t) / 0.22f));
    float iy = UI_BOTTOM - 36, room = UI_W > 700 ? 340 : 244;
    int lines = ui_wrap_count(SUB[f], 16, room);
    d2_rect(m, iy, 3, 36, ui_fade(UI_ACCENT, ia));
    ui_wrap(SUB[f], m + 16 - (1 - ia) * 10, iy + 18 - (lines - 1) * 10, 16, room, 20, ALIGN_LEFT, ui_fade(WHITE, ia), NO_OUTLINE);
    ui_footer("[A] Select   [B] Title   [HOME] Quit");
    ui_confirm_draw(&s_quit);
    ui_confirm_draw(&s_notice);
    ui_pointers(-1);
}

const Scene scene_menu = {"menu", enter, update, draw, NULL};
