// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// options: music and sound volume (live), the about card and erasing save data
#include "flow.h"

#include <stdio.h>

enum { O_MUSIC, O_SFX, O_RUMBLE, O_CREDITS, O_ERASE, O_BACK, O_COUNT };
static UiBtn s_btn[O_COUNT];
static UiNav s_nav;
static UiConfirm s_conf;
static bool s_dirty;
static float s_toast_t;
static int s_drag = -1, s_drag_pad = -1;
static float s_px, s_pw;

static float track_x0(void) { return s_px + s_pw - 24 - (UI_W > 700 ? 300 : 250); }
static float track_x1(void) { return s_px + s_pw - 24 - 54; }

static void layout(void) {
    s_pw = minf(UI_W > 700 ? 560 : 500, UI_W - UI_MX * 2 - 160);
    s_px = UI_W > 700 ? UI_W * 0.5f - s_pw * 0.5f + 40 : UI_W - UI_MX - s_pw;
    float y = 132, rh = 50, row = 46;
    ui_btn(&s_btn[O_MUSIC], "options.music", s_px + 8, y, s_pw - 16, rh, 0.06f);
    ui_btn(&s_btn[O_SFX], "options.sfx", s_px + 8, y + rh, s_pw - 16, rh, 0.09f);
    float sy = y + rh * 2 + 32;
    ui_btn(&s_btn[O_RUMBLE], "options.rumble", s_px + 8, sy, s_pw - 16, row, 0.11f);
    ui_btn(&s_btn[O_CREDITS], "options.about", s_px + 8, sy + row, s_pw - 16, row, 0.13f);
    ui_btn(&s_btn[O_ERASE], "options.erase", s_px + 8, sy + row * 2, s_pw - 16, row, 0.15f);
    ui_btn(&s_btn[O_BACK], "options.back", UI_MX, UI_BOTTOM - 46, 140, 46, 0.2f);
}

static void apply(void) { audio_set_volume(g_save.music_vol / 10.0f, g_save.sfx_vol / 10.0f); }

static void enter(void) {
    ui_whoosh();
    ui_ambience(AMB_MENU);
    layout();
    ui_nav_init(&s_nav, s_btn, O_COUNT, O_MUSIC, -1);
    s_nav.dpad = true;
    s_conf.open = false;
    s_dirty = false;
    s_drag = -1;
    s_toast_t = -10;
    ui_music(MUS_MENU);
}

static void leave(void) {
    if (s_dirty) save_commit();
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
    apply();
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
    if (k == O_ERASE) ui_confirm_open(&s_conf, "Erase all save data?", "Your Pebs, medals, records and trophies will be deleted. This can't be undone.", "Erase", "Cancel", true);
    if (k == O_BACK) app_goto(&scene_menu);
}

static void draw_slider(int which, const char* label, int v) {
    UiBtn* b = &s_btn[which];
    UiXf xf = ui_btn_xf(b);
    if (xf.a <= 0.01f) return;
    float cy = b->y + b->h * 0.5f;
    if (b->hover > 0.01f) d2_rect(b->x, b->y + 4, b->w, b->h - 8, ui_fade(rgb(232, 246, 253), b->hover * xf.a));
    if (b->hover > 0.01f) d2_rect(b->x, b->y + 4, 4, b->h - 8, ui_fade(UI_ACCENT, b->hover * xf.a));
    text_draw(label, b->x + 20, cy, 19, ALIGN_LEFT, ui_fade(UI_INK, xf.a), NO_OUTLINE);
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
    if (hot) d2_rect(kx - 1, cy - 14, 2, 28, ui_fade(UI_ACCENT_DK, xf.a));
    char num[4];
    snprintf(num, sizeof num, "%d", v % 100);
    ui_display(num, x1 + 40, cy + 1, 28, ALIGN_RIGHT, ui_fade(UI_INK, xf.a), NO_OUTLINE);
    ui_target(which == O_MUSIC ? "options.music.track" : "options.sfx.track", x0, cy - 12, x1 - x0, 24);
    if (s_nav.focus == which && s_nav.dpad) ui_focus_ring(b->x, b->y + 4, b->w, b->h - 8, 2, b->hover * xf.a);
}

static void draw_row(int which, const char* label, GXColor ink) {
    UiBtn* b = &s_btn[which];
    UiXf xf = ui_btn_xf(b);
    if (xf.a <= 0.01f) return;
    float cy = b->y + b->h * 0.5f;
    if (b->hover > 0.01f) {
        d2_rect(b->x, b->y + 3, b->w, b->h - 6, ui_fade(rgb(232, 246, 253), b->hover * xf.a));
        d2_rect(b->x, b->y + 3, 4, b->h - 6, ui_fade(UI_ACCENT, b->hover * xf.a));
    }
    text_draw(label, b->x + 20, cy, 19, ALIGN_LEFT, ui_fade(ink, xf.a), NO_OUTLINE);
    ui_chevron(b->x + b->w - 22, cy, 18, 1, 2.5f, ui_fade(UI_INK_SOFT, xf.a));
    if (s_nav.focus == which && s_nav.dpad) ui_focus_ring(b->x, b->y + 3, b->w, b->h - 6, 2, b->hover * xf.a);
}

static void draw(void) {
    ui_frame_begin();
    ui_backdrop(0.95f);
    ui_header("Options", NULL);
    float a = ui_appear(0.03f), e = ease_out_cubic(a);
    float h = s_btn[O_ERASE].y + s_btn[O_ERASE].h + 10 - 96;
    float px = s_px + (1 - e) * 50;
    ui_panel(px, 96, s_pw, h, UI_R, a);
    d2_skew_rect(px - 4, 108, 110, 26, 7, ui_fade(UI_DARK, a));
    ui_display("Sound", px + 12, 121, 19, ALIGN_LEFT, ui_fade(WHITE, a), NO_OUTLINE);
    draw_slider(O_MUSIC, "Music", g_save.music_vol);
    draw_slider(O_SFX, "Sound effects", g_save.sfx_vol);
    d2_skew_rect(px - 4, s_btn[O_RUMBLE].y - 30, 110, 26, 7, ui_fade(UI_DARK, a));
    ui_display("System", px + 12, s_btn[O_RUMBLE].y - 17, 19, ALIGN_LEFT, ui_fade(WHITE, a), NO_OUTLINE);
    draw_row(O_RUMBLE, "Rumble", UI_INK);
    {
        // on/off switch at the row's right edge
        UiBtn* b = &s_btn[O_RUMBLE];
        UiXf xf = ui_btn_xf(b);
        bool on = g_save.rumble;
        float sw = 92, sh = 28, sx = b->x + b->w - 44 - sw, sy2 = b->y + b->h * 0.5f - sh * 0.5f;
        d2_skew_rect(sx, sy2, sw, sh, 6, ui_fade(UI_FILL, xf.a));
        d2_skew_rect(on ? sx + sw * 0.5f : sx, sy2, sw * 0.5f, sh, 6, ui_fade(on ? UI_ACCENT : UI_INK_FAINT, xf.a));
        ui_display("Off", sx + sw * 0.25f + 3, sy2 + sh * 0.5f + 1, 17, ALIGN_CENTER, ui_fade(on ? UI_INK_SOFT : WHITE, xf.a), NO_OUTLINE);
        ui_display("On", sx + sw * 0.75f + 3, sy2 + sh * 0.5f + 1, 17, ALIGN_CENTER, ui_fade(on ? WHITE : UI_INK_SOFT, xf.a), NO_OUTLINE);
    }
    draw_row(O_CREDITS, "About Pebble Isle", UI_INK);
    draw_row(O_ERASE, "Erase save data", UI_RED);
    ui_button(&s_btn[O_BACK], "Back", UI_SECONDARY, BTN_GLYPH_B, s_nav.focus == O_BACK);
    ui_footer("[DPAD] Adjust   [A] Select   [B] Back");
    float ta = app_time() - s_toast_t;
    if (ta < 2.2f) {
        float k = saturate(ta / 0.15f) * (1 - saturate((ta - 1.8f) / 0.4f));
        const char* msg = "Save data erased";
        float w = ui_display_width(msg, 22) + 56, x = UI_W * 0.5f - w * 0.5f, y = 96 + h + 16;
        d2_skew_rect(x, y, w, 40, 9, ui_fade(UI_DARK, k));
        ui_display(msg, UI_W * 0.5f + 4, y + 21, 22, ALIGN_CENTER, ui_fade(WHITE, k), NO_OUTLINE);
    }
    about_draw();
    ui_confirm_draw(&s_conf);
    ui_pointers(-1);
}

const Scene scene_options = {"options", enter, update, draw, leave};
