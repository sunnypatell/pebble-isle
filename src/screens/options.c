// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// options: music and sound volume (live), rumble, a steady camera, seat colors for every kind of color
// vision (live), the about card and erasing save data
#include "flow.h"

#include <stdio.h>

enum { O_MUSIC, O_SFX, O_RUMBLE, O_STEADY, O_COLORS, O_CREDITS, O_ERASE, O_BACK, O_COUNT };
static UiBtn s_btn[O_COUNT];
static UiNav s_nav;
static UiConfirm s_conf;
static bool s_dirty;
static float s_toast_t, s_step_t = -10;
static int s_drag = -1, s_drag_pad = -1;
#define PANEL_H (UI_BOTTOM - UI_BTN_H - 12 - UI_TOP)
#define HEAD_H 37.0f

static float s_pw;
static float track_x1(void) { return UI_MX + s_pw - 26 - 46; }
static float track_x0(void) { return track_x1() - (UI_W > 700 ? 320 : 250); }

#define STEP_W (UI_W > 700 ? 214.0f : 184.0f)
static float step_x(void) { return UI_MX + s_pw - 32 - STEP_W; }

// one panel on the shared grid: two headed groups, then the two rows that lead elsewhere side by side
static void layout(void) {
    s_pw = UI_W - UI_MX * 2;
    float x = UI_MX + 10, w = s_pw - 20, row = 34, tall = 56, y = UI_TOP + 4 + HEAD_H, sy = y + row * 2 + 4 + HEAD_H, ly = UI_TOP + PANEL_H - row - 5;
    ui_btn(&s_btn[O_MUSIC], "options.music", x, y, w, row, 0.06f);
    ui_btn(&s_btn[O_SFX], "options.sfx", x, y + row, w, row, 0.09f);
    ui_btn(&s_btn[O_RUMBLE], "options.rumble", x, sy, w, row, 0.11f);
    ui_btn(&s_btn[O_STEADY], "options.steady", x, sy + row, w, row, 0.12f);
    ui_btn(&s_btn[O_COLORS], "options.colors", x, sy + row * 2, w, tall, 0.13f);
    ui_btn(&s_btn[O_CREDITS], "options.about", x, ly, w * 0.5f - 4, row, 0.14f);
    ui_btn(&s_btn[O_ERASE], "options.erase", x + w * 0.5f + 4, ly, w * 0.5f - 4, row, 0.15f);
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

static const struct { const char *name, *hint; } SIGHT[SIGHT_COUNT] = {
    {"Standard", "For most eyes"},
    {"Protanopia", "Red looks dark"},
    {"Deuteranopia", "Red and green look alike"},
    {"Tritanopia", "Blue and green look alike"},
};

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

static void set_rumble(bool on, int pad) {
    if (on == g_save.rumble) return;
    g_save.rumble = on;
    input_rumble_enable(on);
    s_dirty = true;
    sfx_play(SFX_UI_TOGGLE, 0.7f, on ? 1.1f : 0.9f, 0);
    // a short buzz so the player feels it switch on
    if (on) input_rumble(pad, 8);
    test_log("options: rumble %s", on ? "on" : "off");
}

static void set_steady(bool on) {
    if (on == g_save.steady) return;
    g_save.steady = on;
    gfx_steady(on);
    s_dirty = true;
    sfx_play(SFX_UI_TOGGLE, 0.7f, on ? 1.1f : 0.9f, 0);
    test_log("options: steady camera %s", on ? "on" : "off");
}

static void step_colors(int d) {
    g_save.colors = (u8)((g_save.colors + SIGHT_COUNT + d) % SIGHT_COUNT);
    colors_set(g_save.colors);
    s_step_t = app_time();
    s_dirty = true;
    sfx_play(SFX_UI_CAROUSEL, 0.5f, d < 0 ? 0.96f : 1.04f, 0);
    test_log("options: colors %s", SIGHT[g_save.colors].name);
}

static void erase_save(void) {
    save_reset();
    flow_save();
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
    // d-pad left/right changes the focused setting
    s_nav.ignore = 0;
    if (s_nav.dpad && s_nav.focus >= O_MUSIC && s_nav.focus <= O_COLORS) {
        for (int c = 0; c < MAX_PLAYERS; c++) {
            int d = !g_pad[c].connected ? 0 : g_pad[c].down & BTN_LEFT ? -1 : g_pad[c].down & BTN_RIGHT ? 1 : 0;
            if (!d) continue;
            if (s_nav.focus == O_RUMBLE) set_rumble(d > 0, c);
            else if (s_nav.focus == O_STEADY) set_steady(d > 0);
            else if (s_nav.focus == O_COLORS) step_colors(d);
            else set_vol(s_nav.focus, (s_nav.focus == O_MUSIC ? g_save.music_vol : g_save.sfx_vol) + d);
        }
        s_nav.ignore = BTN_LEFT | BTN_RIGHT;
    }
    // the pair at the foot: the wide row above them is nearer than either is to the other
    if (s_nav.dpad && (s_nav.focus == O_CREDITS || s_nav.focus == O_ERASE)) {
        for (int c = 0; c < MAX_PLAYERS; c++) {
            u32 d = g_pad[c].connected ? g_pad[c].down & (BTN_LEFT | BTN_RIGHT) : 0;
            int to = d & BTN_RIGHT ? O_ERASE : O_CREDITS;
            if (!d || to == s_nav.focus) continue;
            s_nav.focus = to;
            sfx_play(SFX_UI_MOVE, 0.45f, 1, 0);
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
    int by = maxf(0, s_nav.clicked_pad);
    if (k == O_RUMBLE) set_rumble(!g_save.rumble, by);
    if (k == O_STEADY) set_steady(!g_save.steady);
    if (k == O_COLORS) step_colors(s_nav.clicked_aim && g_pad[by].px < step_x() + STEP_W * 0.5f && g_pad[by].px > step_x() - 8 ? -1 : 1);
    if (k == O_ERASE) ui_confirm_open(&s_conf, "Erase all save data?", "Your Pebs, medals, records and trophies will be deleted. Your options stay. This can't be undone.", "Erase", "Cancel", true);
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

// the kind of sight with its plain hint, the four seats as they will look, and the choice itself
static void draw_colors(void) {
    UiBtn* b = &s_btn[O_COLORS];
    UiXf xf = ui_btn_xf(b);
    if (xf.a <= 0.01f) return;
    float cy = b->y + b->h * 0.5f, x = step_x(), pop = saturate((app_time() - s_step_t) / 0.2f), hot = b->hover;
    row_plate(b, xf.a);
    text_draw("Colors", b->x + 18, cy - 11, 19, ALIGN_LEFT, ui_fade(UI_INK, xf.a), NO_OUTLINE);
    text_draw(SIGHT[g_save.colors].hint, b->x + 18, cy + 12, 15, ALIGN_LEFT, ui_fade(UI_INK_SOFT, xf.a), NO_OUTLINE);
    float w = UI_W > 700 ? 44 : 28, cx = x - 16 - 4 * (w + 4);
    for (int i = 0; i < MAX_PLAYERS; i++, cx += w + 4) {
        float grow = 2 * (1 - ease_out_cubic(saturate(pop * 1.6f - i * 0.2f)));
        d2_skew_rect(cx, cy - 16 - grow, w, 25 + grow, 5, ui_fade(PLAYER_COLORS[i], xf.a));
        d2_skew_rect(cx - 2, cy + 9, w, 8, 2, ui_fade(PLAYER_COLORS_DARK[i], xf.a));
        char tag[4] = {'P', (char)('1' + i), 0};
        ui_display(tag, cx + w * 0.5f + 2, cy - 3, 18, ALIGN_CENTER, ui_fade(ink_on(PLAYER_COLORS[i]), xf.a), NO_OUTLINE);
    }
    ui_plate(x, cy - 15, 30, 30, UI_PREV, false, true, hot, xf.a);
    ui_plate(x + STEP_W - 30, cy - 15, 30, 30, UI_NEXT, false, true, hot, xf.a);
    ui_display(SIGHT[g_save.colors].name, x + STEP_W * 0.5f, cy, 21, ALIGN_CENTER, ui_fade(UI_INK, xf.a), NO_OUTLINE);
}

static void draw(void) {
    ui_frame_begin();
    ui_backdrop(0.95f);
    ui_header("Options", NULL);
    float a = ui_appear(0.03f), e = ease_out_cubic(a);
    float px = UI_MX - (1 - e) * 40;
    ui_panel(px, UI_TOP, s_pw, PANEL_H, UI_R, a);
    ui_tag("Sound", px, UI_TOP + 9, a);
    draw_slider(O_MUSIC, "Music", g_save.music_vol);
    draw_slider(O_SFX, "Sound effects", g_save.sfx_vol);
    ui_tag("Play", px, s_btn[O_RUMBLE].y - HEAD_H + 5, a);
    static float rumble_k = -1, steady_k = -1;
    draw_switch(O_RUMBLE, "Rumble", g_save.rumble, &rumble_k);
    draw_switch(O_STEADY, "Steady camera", g_save.steady, &steady_k);
    draw_colors();
    d2_rect(px + 16, s_btn[O_CREDITS].y - 5, s_pw - 32, 1.5f, ui_fade(UI_LINE, a));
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
