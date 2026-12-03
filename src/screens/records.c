// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// records: medals per game, best scores, stars and the trophy case
#include "flow.h"

#include <stdio.h>

static UiBtn s_btn[1];
static UiNav s_nav;

static void enter(void) {
    ui_whoosh();
    ui_ambience(AMB_MENU);
    ui_btn(&s_btn[0], "records.back", UI_MX, UI_BOTTOM - 46, 140, 46, 0.25f);
    ui_nav_init(&s_nav, s_btn, 1, -1, -1);
    s_nav.quiet_click = true;   // the back cue is enough
    ui_music(MUS_MENU);
}

static void update(void) {
    if (bot_on()) bot_tick();
    if (app_transitioning()) return;
    if (ui_back_pressed(-1) || ui_nav(&s_nav) == 0) {
        sfx_play(SFX_UI_BACK, 0.6f, 1, 0);
        app_goto(&scene_menu);
    }
}

static void section(const char* title, float x, float y, float a) {
    float w = ui_display_width(title, 20) + 34;
    d2_skew_rect(x - 4, y, w, 28, 7, ui_fade(UI_DARK, a));
    ui_display(title, x + 12, y + 14, 20, ALIGN_LEFT, ui_fade(WHITE, a), NO_OUTLINE);
}

static void draw(void) {
    ui_frame_begin();
    float t = app_scene_time();
    ui_backdrop(0.95f);
    ui_header("Records", NULL);
    float m = UI_MX;
    float lw = (UI_W - 2 * m - 14) * 0.63f, rx = m + lw + 14, rw = UI_W - m - rx;
    float py = 84;
    float rowh = g_game_count > 5 ? 44 : 50;
    float lh = 50 + g_game_count * rowh + 10;
    float a = ui_appear(0.04f), e = ease_out_cubic(a);
    float lx = m - (1 - e) * 40;
    ui_panel(lx, py, lw, lh, UI_R, a);
    section("Medals", lx, py + 12, a);
    float mx0 = lx + lw * 0.5f, mstep = minf(36, lw * 0.075f);
    // legend: the four medal tiers above their columns
    static const char* tier[4] = {"B", "S", "G", "P"};
    static const u32 tint[4] = {0xc98a55, 0x9aa6b8, 0xe0a920, 0x5fb7d6};
    for (int k = 0; k < 4; k++) ui_caps(tier[k], mx0 + k * mstep, py + 26, 11, ALIGN_CENTER, ui_fade(hexc(tint[k]), a));
    ui_caps("Solo best", lx + lw - 20, py + 26, 10, ALIGN_RIGHT, ui_fade(UI_INK_SOFT, a));
    for (int i = 0; i < g_game_count; i++) {
        const GameDef* g = g_games[i];
        float ra = saturate((t - 0.1f - i * 0.05f) / 0.25f);
        float y = py + 50 + i * rowh, cy = y + rowh * 0.5f;
        if (i > 0) d2_rect(lx + 16, y, lw - 32, 1, ui_fade(UI_LINE, a));
        float is = rowh * 0.72f;
        d2_rrect(lx + 16, cy - is * 0.5f, is, is, 4, ui_fade(g->color, ra));
        g->draw_icon(lx + 16 + is * 0.5f, cy, is * 0.8f, app_time() + i);
        ui_display(g->title, lx + 26 + is, cy + 1, ui_display_fit(g->title, 24, mx0 - lx - is - 50), ALIGN_LEFT, ui_fade(UI_INK, ra), NO_OUTLINE);
        Medal have = progress_medal(g->id);
        for (int k = 0; k < 4; k++) {
            float mx = mx0 + k * mstep;
            Medal md = (Medal)(k + 1);
            if (have >= md) progress_draw_medal(md, mx, cy + 3, rowh * 0.5f, 0);
            else {
                // not earned yet: a faint ring in the tier's own color
                static const u32 ring[4] = {0xc98a55, 0x9aa6b8, 0xe0a920, 0x5fb7d6};
                d2_ring(mx, cy + 3, rowh * 0.18f, 2, 0, TAU_F, ui_fade(with_alpha(hexc(ring[k]), 0.45f), ra));
            }
        }
        int rec = save_record(g->id);
        if (rec >= 0) {
            char v[24];
            ui_fmt_record(v, sizeof v, g, rec);
            ui_display(v, lx + lw - 20, cy + 1, ui_display_fit(v, 26, lw * 0.22f), ALIGN_RIGHT, ui_fade(UI_INK, ra), NO_OUTLINE);
        } else {
            text_draw("Not set yet", lx + lw - 20, cy, 14, ALIGN_RIGHT, ui_fade(UI_INK_SOFT, ra), NO_OUTLINE);
        }
    }

    // totals
    float sa = ui_appear(0.12f), se = ease_out_cubic(sa);
    float sx = rx + (1 - se) * 40, sh = 190;
    ui_panel(sx, py, rw, sh, UI_R, sa);
    section("Totals", sx, py + 12, sa);
    int stars = progress_stars(), maxs = progress_max_stars();
    char buf[32];
    snprintf(buf, sizeof buf, "%d", stars);
    d2_star(sx + 32, py + 70, 15, 0, ui_fade(UI_GOLD, sa));
    ui_display(buf, sx + 54, py + 71, 40, ALIGN_LEFT, ui_fade(UI_INK, sa), NO_OUTLINE);
    snprintf(buf, sizeof buf, "of %d stars", maxs);
    text_draw(buf, sx + 60 + ui_display_width(stars >= 10 ? "00" : "0", 40), py + 74, 15, ALIGN_LEFT, ui_fade(UI_INK_SOFT, sa), NO_OUTLINE);
    float bw = rw - 40, bx = sx + 20, by = py + 96;
    d2_skew_rect(bx, by, bw, 10, 3, ui_fade(UI_FILL, sa));
    float f = maxs ? (float)stars / maxs : 0;
    float fill = bw * f * ease_out_cubic(saturate((t - 0.3f) / 0.7f));
    if (fill > 1) d2_skew_rect(bx, by, maxf(8, fill), 10, 3, ui_fade(UI_GOLD, sa));
    char plays[16], parties[16];
    snprintf(plays, sizeof plays, "%u", (unsigned)g_save.plays);
    snprintf(parties, sizeof parties, "%u", (unsigned)g_save.party_runs);
    d2_rect(sx + 18, py + 122, rw - 36, 1, ui_fade(UI_LINE, sa));
    text_draw("Games played", sx + 20, py + 142, 16, ALIGN_LEFT, ui_fade(UI_INK_SOFT, sa), NO_OUTLINE);
    ui_display(plays, sx + rw - 20, py + 143, 26, ALIGN_RIGHT, ui_fade(UI_INK, sa), NO_OUTLINE);
    text_draw("Parties played", sx + 20, py + 170, 16, ALIGN_LEFT, ui_fade(UI_INK_SOFT, sa), NO_OUTLINE);
    ui_display(parties, sx + rw - 20, py + 171, 26, ALIGN_RIGHT, ui_fade(UI_INK, sa), NO_OUTLINE);

    // trophy case
    float ta = ui_appear(0.2f), te = ease_out_cubic(ta);
    float tx = rx + (1 - te) * 40, ty = py + sh + 12, th = lh - sh - 12;
    ui_panel(tx, ty, rw, th, UI_R, ta);
    section("Trophy case", tx, ty + 12, ta);
    int shown = 0;
    for (int i = 0; i < g_save.roster_count && shown < 4; i++) {
        if (!g_save.trophies[i]) continue;
        float cx = tx + 20 + 26 + shown * ((rw - 40) / 4), cy = ty + 50 + (th - 50) * 0.45f;
        ui_avatar(&g_save.roster[i], FACE_HAPPY, cx, cy, 22, rgba(0, 0, 0, 0), ta);
        snprintf(buf, sizeof buf, "x%d", g_save.trophies[i]);
        ui_trophy(cx + 16, cy + 18, 20, ta);
        ui_display(buf, cx, cy + 36, 16, ALIGN_CENTER, ui_fade(UI_INK, ta), NO_OUTLINE);
        shown++;
    }
    if (!shown) ui_wrap("Win a party with one of your Pebs to earn a trophy.", tx + rw * 0.5f, ty + 64, 15, rw - 40, 19, ALIGN_CENTER, ui_fade(UI_INK_SOFT, ta), NO_OUTLINE);
    ui_button(&s_btn[0], "Back", UI_SECONDARY, BTN_GLYPH_B, s_nav.focus == 0);
    ui_pointers(-1);
}

const Scene scene_records = {"records", enter, update, draw, NULL};
