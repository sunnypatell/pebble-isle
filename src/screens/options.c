// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// options: music and sound volume (live), rumble, a steady camera, the about card and erasing save data
#include "flow.h"

#include <stdio.h>

enum { O_MUSIC, O_SFX, O_RUMBLE, O_STEADY, O_CREDITS, O_ERASE, O_BACK, O_COUNT };
static UiBtn s_btn[O_COUNT];
static UiNav s_nav;
static UiConfirm s_conf;
static bool s_dirty;
static float s_toast_t;
static int s_drag = -1, s_drag_pad = -1;
#define PANEL_H (UI_BOTTOM - UI_BTN_H - 12 - UI_TOP)
#define HEAD_H 41.0f

static float s_pw;
static float track_x1(void) { return UI_MX + s_pw - 26 - 46; }
static float track_x0(void) { return track_x1() - (UI_W > 700 ? 320 : 250); }

// one panel on the shared grid: two headed groups, every row the same height
static void layout(void) {
    s_pw = UI_W - UI_MX * 2;
    float x = UI_MX + 10, w = s_pw - 20, row = (PANEL_H - HEAD_H * 2 - 20) / 6, y = UI_TOP + 6 + HEAD_H, sy = y + row * 2 + 6 + HEAD_H;
    ui_btn(&s_btn[O_MUSIC], "options.music", x, y, w, row, 0.06f);
    ui_btn(&s_btn[O_SFX], "options.sfx", x, y + row, w, row, 0.09f);
    ui_btn(&s_btn[O_RUMBLE], "options.rumble", x, sy, w, row, 0.11f);
    ui_btn(&s_btn[O_STEADY], "options.steady", x, sy + row, w, row, 0.12f);
    ui_btn(&s_btn[O_CREDITS], "options.about", x, sy + row * 2, w, row, 0.13f);
    ui_btn(&s_btn[O_ERASE], "options.erase", x, sy + row * 3, w, row, 0.15f);
    ui_btn(&s_btn[O_BACK], "options.back", UI_MX, UI_BOTTOM - UI_BTN_H, 130, UI_BTN_H, 0.2f);
}

static void apply(void) { audio_set_volume(g_save.music_vol / 10.0f, g_save.sfx_vol / 10.0f); }

static void enter(void) {
    ui_whoosh();
    ui_ambience(AMB_MENU);
    layout();
    ui_nav_init(&s_nav, s_btn, O_COUNT, O_MUSIC, -1);
    s_nav.quiet_click = true;   // every row answers with its own cue
    s_conf.open = false;
    s_dirty = false;
    s_drag = -1;
    s_toast_t = -10;
    ui_music(MUS_MENU);
}

static void leave(void) {
    if (s_dirty) flow_save();
}

static void set_vol(int which, int v) {
    u8* p = which == O_MUSIC ? &g_save.music_vol : &g_save.sfx_vol;
    v = clampi(v, 0, 10);
    if (*p == v) return;
    *p = (u8)v;
    s_dirty = true;
    apply();
    // each step ticks; the sound slider's tick also previews the new level
    sfx_play(SFX_UI_SLIDE, which == O_SFX ? 0.9f : 0.5f, 0.9f + v * 0.03f, 0);
    test_log("options: %s volume %d", which == O_MUSIC ? "music" : "sfx", v);
}

static void erase_save(void) {
    save_reset();
    flow_save();
    apply();
    // the defaults cover the switches and the lineup too: they live outside the save
    input_rumble_enable(g_save.rumble);
    gfx_steady(g_save.steady);
    g_flow.fresh = true;
    g_flow.made = 0;
    g_flow.has_result = false;
    s_dirty = false;
    s_toast_t = app_time();
    sfx_play(SFX_UI_TOAST, 0.7f, 1, 0);
    test_log("options: save data erased (roster %d)", g_save.roster_count);
}

static int vol_from_x(float x) { return clampi((int)roundf((x - track_x0()) / (track_x1() - track_x0()) * 10), 0, 10); }

static void update(void) {
    if (bot_on()) bot_tick();
    layout();
    if (app_transitioning()) return;
    if (s_conf.open) {
        if (ui_confirm_update(&s_conf) == 1) erase_save();
        return;
    }
    if (about_active()) { about_update(); return; }
    // dragging a slider knob with the pointer
    if (s_drag >= 0) {
        Pad* p = &g_pad[s_drag_pad];
        if (!(p->held & BTN_A) || !p->connected) s_drag = -1;
        else if (p->ptr_valid) set_vol(s_drag, vol_from_x(p->px));
        for (int i = 0; i < O_COUNT; i++) ui_target(s_btn[i].id, s_btn[i].x, s_btn[i].y, s_btn[i].w, s_btn[i].h);
        return;
    }
    if (ui_back_pressed(-1)) {
        sfx_play(SFX_UI_BACK, 0.6f, 1, 0);
        app_goto(&scene_menu);
        return;
    }
    // d-pad left/right adjusts the focused slider
    s_nav.ignore = 0;
    if (s_nav.dpad && (s_nav.focus == O_MUSIC || s_nav.focus == O_SFX)) {
        for (int c = 0; c < MAX_PLAYERS; c++) {
            if (!g_pad[c].connected) continue;
            int v = s_nav.focus == O_MUSIC ? g_save.music_vol : g_save.sfx_vol;
            if (g_pad[c].down & BTN_LEFT) set_vol(s_nav.focus, v - 1);
            if (g_pad[c].down & BTN_RIGHT) set_vol(s_nav.focus, v + 1);
        }
        s_nav.ignore = BTN_LEFT | BTN_RIGHT;
    }
    // pointer press on a slider row grabs the knob
    for (int c = 0; c < MAX_PLAYERS; c++) {
        Pad* p = &g_pad[c];
        if (!p->connected || !p->ptr_valid || !(p->down & BTN_A)) continue;
        for (int k = O_MUSIC; k <= O_SFX; k++) {
            UiBtn* b = &s_btn[k];
            if (ui_btn_contains(b, p->px, p->py) && p->px > track_x0() - 30) {
                s_drag = k;
                s_drag_pad = c;
                s_nav.focus = k;
                set_vol(k, vol_from_x(p->px));
                return;
            }
        }
    }
    s_btn[O_MUSIC].enabled = s_btn[O_SFX].enabled = true;
    int k = ui_nav(&s_nav);
    if (k == O_CREDITS) about_open();
    if (k == O_RUMBLE) {
        g_save.rumble = !g_save.rumble;
        input_rumble_enable(g_save.rumble);
        s_dirty = true;
        sfx_play(SFX_UI_TOGGLE, 0.7f, g_save.rumble ? 1.1f : 0.9f, 0);
        // a short buzz so the player feels it switch on
        if (g_save.rumble) input_rumble(s_nav.clicked_pad >= 0 ? s_nav.clicked_pad : 0, 8);
        test_log("options: rumble %s", g_save.rumble ? "on" : "off");
    }
    if (k == O_STEADY) {
        g_save.steady = !g_save.steady;
        gfx_steady(g_save.steady);
        s_dirty = true;
        sfx_play(SFX_UI_TOGGLE, 0.7f, g_save.steady ? 1.1f : 0.9f, 0);
        test_log("options: steady camera %s", g_save.steady ? "on" : "off");
    }
    if (k == O_ERASE) ui_confirm_open(&s_conf, "Erase all save data?", "Your Pebs, medals, records and trophies will be deleted. This can't be undone.", "Erase", "Cancel", true);
    if (k == O_BACK) { sfx_play(SFX_UI_BACK, 0.6f, 1, 0); app_goto(&scene_menu); }
}

// the row under the pointer or the d-pad: a pale plate with an accent edge, the same for every row
static void row_plate(const UiBtn* b, float a) {
    a *= b->hover;
    if (a <= 0.01f) return;
    d2_rrect(b->x, b->y + 2, b->w, b->h - 4, 4, ui_fade(rgb(224, 243, 253), a));
    d2_rrect(b->x, b->y + 2, 5, b->h - 4, 2, ui_fade(UI_ACCENT, a));
    ui_outline(b->x, b->y + 2, b->w, b->h - 4, 4, 1.5f, ui_fade(UI_ACCENT, a * 0.7f));
}

static void draw_slider(int which, const char* label, int v) {
    UiBtn* b = &s_btn[which];
    UiXf xf = ui_btn_xf(b);
    if (xf.a <= 0.01f) return;
    float cy = b->y + b->h * 0.5f;
    row_plate(b, xf.a);
    text_draw(label, b->x + 18, cy, 19, ALIGN_LEFT, ui_fade(UI_INK, xf.a), NO_OUTLINE);
    float x0 = track_x0(), x1 = track_x1();
    // ten angled steps, filled up to the value
    float step = (x1 - x0) / 10.0f;
    for (int i = 0; i < 10; i++) {
        bool on = i < v;
        float sx = x0 + i * step, h = 10 + i * 1.4f;
        d2_skew_rect(sx, cy + 10 - h, step - 4, h, 3, on ? ui_fade(UI_ACCENT, xf.a) : ui_fade(UI_FILL, xf.a));
    }
    bool hot = s_drag == which || b->hover > 0.5f;
    float kx = x0 + step * v - 2;
    if (hot) d2_rrect(kx - 1.5f, cy - 15, 4, 30, 2, ui_fade(UI_ACCENT_DK, xf.a));
    char num[4];
    snprintf(num, sizeof num, "%d", v % 100);
    ui_display(num, UI_MX + s_pw - 26, cy, 28, ALIGN_RIGHT, ui_fade(UI_INK, xf.a), NO_OUTLINE);
    ui_target(which == O_MUSIC ? "options.music.track" : "options.sfx.track", x0, cy - 12, x1 - x0, 24);
}

static void draw_row(int which, const char* label, GXColor ink, bool leads) {
    UiBtn* b = &s_btn[which];
    UiXf xf = ui_btn_xf(b);
    if (xf.a <= 0.01f) return;
    float cy = b->y + b->h * 0.5f;
    row_plate(b, xf.a);
    text_draw(label, b->x + 18, cy, 19, ALIGN_LEFT, ui_fade(ink, xf.a), NO_OUTLINE);
    if (leads) ui_chevron(b->x + b->w - 21, cy, 18, 1, 2.5f, ui_fade(UI_INK_SOFT, xf.a));
}

// a row with an on/off switch at its right edge
static void draw_switch(int which, const char* label, bool on, float* k) {
    draw_row(which, label, UI_INK, false);
    UiBtn* b = &s_btn[which];
    UiXf xf = ui_btn_xf(b);
    *k = *k < 0 ? on : approach(*k, on ? 1 : 0, 18);
    float w = 96, h = 28, x = UI_MX + s_pw - 26 - w - 6, y = b->y + b->h * 0.5f - h * 0.5f;
    d2_skew_rect(x, y, w, h, 6, ui_fade(UI_FILL, xf.a));
    d2_skew_rect(x + w * 0.5f * *k, y, w * 0.5f, h, 6, ui_fade(color_lerp(rgb(132, 142, 158), UI_ACCENT, *k), xf.a));
    ui_display("Off", x + w * 0.25f + 3, y + h * 0.5f, 17, ALIGN_CENTER, ui_fade(on ? UI_INK_SOFT : WHITE, xf.a), NO_OUTLINE);
    ui_display("On", x + w * 0.75f + 3, y + h * 0.5f, 17, ALIGN_CENTER, ui_fade(on ? WHITE : UI_INK_SOFT, xf.a), NO_OUTLINE);
}

static void draw(void) {
    ui_frame_begin();
    ui_backdrop(0.95f);
    ui_header("Options", NULL);
    float a = ui_appear(0.03f), e = ease_out_cubic(a);
    float px = UI_MX - (1 - e) * 40;
    ui_panel(px, UI_TOP, s_pw, PANEL_H, UI_R, a);
    ui_tag("Sound", px, UI_TOP + 12, a);
    draw_slider(O_MUSIC, "Music", g_save.music_vol);
    draw_slider(O_SFX, "Sound effects", g_save.sfx_vol);
    ui_tag("System", px, s_btn[O_RUMBLE].y - HEAD_H + 6, a);
    static float rumble_k = -1, steady_k = -1;
    draw_switch(O_RUMBLE, "Rumble", g_save.rumble, &rumble_k);
    draw_switch(O_STEADY, "Steady camera", g_save.steady, &steady_k);
    draw_row(O_CREDITS, "About Pebble Isle", UI_INK, true);
    draw_row(O_ERASE, "Erase save data", UI_RED, true);
    ui_button(&s_btn[O_BACK], "Back", UI_SECONDARY, BTN_GLYPH_B, s_nav.focus == O_BACK);
    ui_footer("[DPAD] Adjust   [A] Select");
    float ta = app_time() - s_toast_t;
    if (ta < 2.2f) {
        float k = saturate(ta / 0.15f) * (1 - saturate((ta - 1.8f) / 0.4f));
        const char* msg = "Save data erased";
        float w = ui_display_width(msg, 21) + 52, x = UI_W - UI_MX - w - 9, y = UI_SAFE_Y + 4;
        ui_skew_shadow(x, y, w, 38, 9, k);
        d2_skew_rect(x, y, w, 38, 9, ui_fade(UI_DARK, k));
        d2_skew_rect(x - 10, y, 6, 38, 9, ui_fade(UI_ACCENT, k));
        ui_display(msg, x + w * 0.5f + 4, y + 19, 21, ALIGN_CENTER, ui_fade(WHITE, k), NO_OUTLINE);
    }
    about_draw();
    ui_confirm_draw(&s_conf);
    ui_pointers(-1);
}

const Scene scene_options = {"options", enter, update, draw, leave};
