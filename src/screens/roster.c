// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// peb studio entry: the player's saved pebs as a grid, plus a "new peb" tile
#include "flow.h"
#include "studio.h"

#include <stdio.h>

#define TILES (ROSTER_MAX + 1)
static UiBtn s_btn[TILES + 1];       // tiles, then back
static UiNav s_nav;
static int s_n;                      // roster tiles + optional new tile
static int s_last;
static const char* TILE_ID[TILES] = {"roster.0", "roster.1", "roster.2", "roster.3", "roster.4", "roster.5", "roster.6",
                                     "roster.7", "roster.8", "roster.9", "roster.10", "roster.11", "roster.new"};
static int s_cols;
static float s_tw, s_th;

static bool has_new(void) { return g_save.roster_count < ROSTER_MAX; }

static void layout(void) {
    s_n = g_save.roster_count + (has_new() ? 1 : 0);
    float m = UI_MX, gap = 14;
    float avail = UI_W - 2 * m;
    s_cols = clampi((int)((avail + gap) / (112 + gap)), 3, 7);
    int rows = (s_n + s_cols - 1) / s_cols;
    s_tw = (avail - (s_cols - 1) * gap) / s_cols;
    if (s_tw > 124) s_tw = 124;
    s_th = minf(152, (UI_H - 96 - 90 - (rows - 1) * gap) / maxf(1, rows));
    float total = s_cols * s_tw + (s_cols - 1) * gap;
    float x0 = UI_W * 0.5f - total * 0.5f, y0 = 92;
    for (int i = 0; i < s_n; i++) {
        int c = i % s_cols, r = i / s_cols;
        bool is_new = i == g_save.roster_count;
        ui_btn(&s_btn[i], is_new ? TILE_ID[ROSTER_MAX] : TILE_ID[i], x0 + c * (s_tw + gap), y0 + r * (s_th + gap), s_tw, s_th, 0.03f + i * 0.025f);
    }
    ui_btn(&s_btn[s_n], "roster.back", m, UI_BOTTOM - 46, 140, 46, 0.2f);
}

static void enter(void) {
    ui_whoosh();
    ui_ambience(AMB_MENU);
    layout();
    ui_nav_init(&s_nav, s_btn, s_n + 1, clampi(s_last, 0, s_n - 1), -1);
    s_nav.dpad = true;
    ui_music(MUS_MENU);
}

static void open_studio(int index) {
    s_last = index < 0 ? g_save.roster_count : index;
    test_log("roster: opening studio on %d", index);
    studio_open(index, &scene_roster);
    if (bot_on()) app_goto(studio_probe(&scene_roster));
}

static void update(void) {
    if (bot_on()) bot_tick();
    layout();
    s_nav.n = s_n + 1;
    if (app_transitioning()) return;
    if (ui_back_pressed(-1)) {
        sfx_play(SFX_UI_BACK, 0.6f, 1, 0);
        app_goto(&scene_menu);
        return;
    }
    int k = ui_nav(&s_nav);
    if (k < 0) return;
    if (k == s_n) app_goto(&scene_menu);
    else if (k == g_save.roster_count) open_studio(-1);
    else open_studio(k);
}

static void draw(void) {
    ui_frame_begin();
    ui_backdrop(0.95f);
    char sub[32];
    snprintf(sub, sizeof sub, "%d of %d Pebs", g_save.roster_count, ROSTER_MAX);
    ui_header("Peb Studio", sub);
    for (int i = 0; i < s_n; i++) {
        UiBtn* b = &s_btn[i];
        UiXf xf = ui_btn_xf(b);
        if (xf.a <= 0.01f) continue;
        float w = b->w * xf.sx, h = b->h * xf.sy, x = xf.cx - w * 0.5f, y = xf.cy - h * 0.5f;
        bool is_new = i == g_save.roster_count;
        if (is_new) {
            bool hot = b->hover > 0.5f;
            d2_rrect(x, y, w, h, UI_R, hot ? ui_fade(UI_ACCENT, xf.a) : rgba(14, 22, 36, (u8)(150 * xf.a)));
            ui_outline(x, y, w, h, UI_R, 1, rgba(255, 255, 255, (u8)(90 * xf.a)));
            float cy = y + h * 0.42f;
            d2_rect(xf.cx - 12, cy - 2, 24, 4, ui_fade(WHITE, xf.a));
            d2_rect(xf.cx - 2, cy - 12, 4, 24, ui_fade(WHITE, xf.a));
            ui_display("New Peb", xf.cx, y + h - 22, 20, ALIGN_CENTER, ui_fade(WHITE, xf.a), NO_OUTLINE);
        } else {
            const Peb* p = &g_save.roster[i];
            ui_panel(x, y, w, h, UI_R, xf.a);
            float pw = w - 10, ph = h - 40;
            GXColor fav = peb_favorite_color(p);
            d2_rrect_grad(x + 5, y + 5, pw, ph, 4, ui_fade(ui_lighten(fav, 0.35f), xf.a), ui_fade(ui_darken(fav, 0.1f), xf.a));
            if (xf.a > 0.9f) {
                float side = minf(pw, ph);
                ui_portrait(p, b->hover > 0.5f ? FACE_HAPPY : FACE_AUTO, x + 5 + (pw - side) * 0.5f, y + 5 + (ph - side), side, side, app_time() + i);
            }
            ui_display(p->name, xf.cx, y + h - 18, ui_display_fit(p->name, 20, w - 14), ALIGN_CENTER, ui_fade(UI_INK, xf.a), NO_OUTLINE);
            if (g_save.trophies[i]) {
                char tr[8];
                snprintf(tr, sizeof tr, "%d", g_save.trophies[i] % 100);
                d2_skew_rect(x + w - 44, y + 9, 40, 22, 5, rgba(14, 22, 36, (u8)(200 * xf.a)));
                ui_trophy(x + w - 30, y + 20, 16, xf.a);
                ui_display(tr, x + w - 12, y + 21, 15, ALIGN_RIGHT, ui_fade(WHITE, xf.a), NO_OUTLINE);
            }
        }
        if (s_nav.focus == i) ui_focus_ring(x, y, w, h, UI_R, b->hover * xf.a);
    }
    ui_button(&s_btn[s_n], "Back", UI_SECONDARY, BTN_GLYPH_B, s_nav.focus == s_n);
    ui_footer("[A] Edit   [B] Back");
    ui_pointers(-1);
}

const Scene scene_roster = {"roster", enter, update, draw, NULL};
