// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// records: medals per game, best scores, stars and the trophy case
#include "flow.h"

#include <stdio.h>

enum { R_BACK, R_PREV, R_NEXT, R_COUNT };
static UiBtn s_btn[R_COUNT];
static UiNav s_nav;
// six games a page, so the table always fits above the back button
#define REC_ROWS 6
#define ROW_H 39.0f
#define PANEL_H (UI_BOTTOM - UI_BTN_H - 12 - UI_TOP)
static int s_page, s_page_dir;
static float s_page_t = -10;

static int pages(void) { return (g_game_count + REC_ROWS - 1) / REC_ROWS; }
static float table_w(void) { return UI_W > 700 ? 500 : 362; }

static void layout(void) {
    float cx = UI_MX + table_w() * 0.5f, y = UI_TOP + PANEL_H - 31;
    bool paged = pages() > 1;
    ui_btn(&s_btn[R_BACK], "records.back", UI_MX, UI_BOTTOM - UI_BTN_H, 130, UI_BTN_H, 0.25f);
    ui_btn(&s_btn[R_PREV], "records.prev", paged ? cx - 62 : -1000, y, 30, 24, 0.15f);
    ui_btn(&s_btn[R_NEXT], "records.next", paged ? cx + 32 : -1000, y, 30, 24, 0.15f);
}

static void page_step(int d) {
    int n = pages();
    if (n < 2) return;
    s_page = ((s_page + d) % n + n) % n;
    s_page_dir = d;
    s_page_t = app_time() - 2 * DT;   // the first picture already shows the new rows, never a bare panel
    sfx_play(SFX_UI_CAROUSEL, 0.6f, 1.0f + 0.05f * d, 0);
}

static void enter(void) {
    s_page = 0;
    s_page_t = -10;
    ui_whoosh();
    ui_ambience(AMB_MENU);
    ui_nav_init(&s_nav, s_btn, R_COUNT, R_BACK, -1);
    s_nav.quiet_click = true;   // every click here has its own cue
    layout();
    ui_music(MUS_MENU);
}

static void update(void) {
    if (bot_on()) bot_tick();
    layout();
    if (app_transitioning()) return;
    // left and right turn the page from anywhere
    s_nav.ignore = BTN_LEFT | BTN_RIGHT;
    int k = ui_nav(&s_nav);
    if (ui_back_pressed(-1) || k == R_BACK) {
        sfx_play(SFX_UI_BACK, 0.6f, 1, 0);
        app_goto(&scene_menu);
        return;
    }
    if (k == R_PREV || input_any_down(BTN_LEFT) >= 0) page_step(-1);
    else if (k == R_NEXT || input_any_down(BTN_RIGHT) >= 0) page_step(1);
}

static void draw(void) {
    ui_frame_begin();
    float t = app_scene_time();
    ui_backdrop(0.95f);
    ui_header("Records", NULL);
    bool ws = UI_W > 700;
    float m = UI_MX, py = UI_TOP, lw = table_w(), lh = PANEL_H, rx = m + lw + 12, rw = UI_W - m - rx;
    float a = ui_appear(0.04f), e = ease_out_cubic(a);
    float lx = m - (1 - e) * 40;
    ui_panel(lx, py, lw, lh, UI_R, a);
    ui_tag("Medals", lx, py + 12, a);
    ui_caps("Best", lx + lw - 16, py + 26, 12, ALIGN_RIGHT, ui_fade(UI_INK_SOFT, a));
    // columns: emblem, title, four medals, the record. one size for every title and every score
    float vw = ws ? 112 : 88, mstep = ws ? 34 : 26, ms = ws ? 21 : 18, mx0 = lx + lw - 16 - vw - 12 - mstep * 3.5f, is = 29;
    const char* titles[32];
    char val[REC_ROWS][24];
    const char* vals[REC_ROWS] = {NULL};
    int first = s_page * REC_ROWS, last = first + REC_ROWS < g_game_count ? first + REC_ROWS : g_game_count;
    for (int i = 0; i < g_game_count && i < 32; i++) titles[i] = g_games[i]->title;
    for (int i = first; i < last; i++) {
        int rec = save_record(g_games[i]->id);
        if (rec < 0) continue;
        ui_fmt_record(val[i - first], sizeof val[0], g_games[i], rec);
        vals[i - first] = val[i - first];
    }
    float tsize = ui_row_display_fit(titles, g_game_count < 32 ? g_game_count : 32, 24, mx0 - mstep * 0.5f - (lx + 16 + is + 10) - 4);
    float vsize = ui_row_display_fit(vals, REC_ROWS, 24, vw);
    // a new page slides its rows in from the side it was turned toward
    float pk = ease_out_cubic(saturate((app_time() - s_page_t) / 0.25f));
    for (int i = first; i < last; i++) {
        const GameDef* g = g_games[i];
        int r = i - first;
        float ra = saturate((t - 0.1f - r * 0.05f) / 0.25f) * pk, dx = (1 - pk) * 30 * s_page_dir;
        float y = py + 43 + r * ROW_H, cy = y + ROW_H * 0.5f;
        if (r > 0) d2_rect(lx + 16, y, lw - 32, 1, ui_fade(UI_LINE, a));
        d2_rrect(lx + 16 + dx, cy - is * 0.5f, is, is, 4, ui_fade(g->color, ra));
        if (ra > 0.4f) g->draw_icon(lx + 16 + is * 0.5f + dx, cy, is * 0.8f, app_time() + i);
        ui_display(g->title, lx + 16 + is + 10 + dx, cy, tsize, ALIGN_LEFT, ui_fade(UI_INK, ra), NO_OUTLINE);
        Medal have = progress_medal(g->id);
        for (int k = 0; k < 4; k++) {
            float mx = mx0 + k * mstep + dx;
            if ((int)have > k) {
                if (ra > 0.4f) progress_draw_medal((Medal)(k + 1), mx, cy + 3, ms, 0);
            } else {
                // not earned yet: a faint ring in the tier's own color
                static const u32 ring[4] = {0xc98a55, 0x9aa6b8, 0xe0a920, 0x5fb7d6};
                d2_ring(mx, cy + 3, ms * 0.4f, 2, 0, TAU_F, ui_fade(with_alpha(hexc(ring[k]), 0.5f), ra));
            }
        }
        if (vals[r]) ui_display(vals[r], lx + lw - 16 + dx, cy, vsize, ALIGN_RIGHT, ui_fade(UI_INK, ra), NO_OUTLINE);
        else text_draw("Not set yet", lx + lw - 16 + dx, cy, 14, ALIGN_RIGHT, ui_fade(UI_INK_SOFT, ra), NO_OUTLINE);
    }
    if (pages() > 1) {
        char pg[24];
        snprintf(pg, sizeof pg, "%d / %d", s_page + 1, pages());
        for (int k = 0; k < 2; k++) {
            const UiBtn* b = &s_btn[R_PREV + k];
            float nudge = s_page_dir == (k ? 1 : -1) ? (1 - pk) * 4 * s_page_dir : 0;
            ui_plate(b->x - (1 - e) * 40 + nudge, b->y, b->w, b->h, k ? UI_NEXT : UI_PREV, false, true, b->hover, a);
        }
        text_draw(pg, lx + lw * 0.5f, s_btn[R_PREV].y + 12, 15, ALIGN_CENTER, ui_fade(UI_INK, a), NO_OUTLINE);
    }

    // totals
    float sa = ui_appear(0.12f), sx = rx + (1 - ease_out_cubic(sa)) * 40, sh = 176;
    ui_panel(sx, py, rw, sh, UI_R, sa);
    ui_tag("Totals", sx, py + 12, sa);
    int stars = progress_stars(), maxs = progress_max_stars();
    char buf[32];
    snprintf(buf, sizeof buf, "%d", stars);
    d2_star(sx + 32, py + 65, 15, 0, ui_fade(UI_GOLD, sa));
    ui_display(buf, sx + 54, py + 65, 38, ALIGN_LEFT, ui_fade(UI_INK, sa), NO_OUTLINE);
    float nw = ui_display_width(buf, 38);
    snprintf(buf, sizeof buf, "of %d stars", maxs);
    text_draw(buf, sx + 54 + nw + 8, py + 70, 15, ALIGN_LEFT, ui_fade(UI_INK_SOFT, sa), NO_OUTLINE);
    float bw = rw - 36, bx = sx + 16, by = py + 90;
    d2_skew_rect(bx, by, bw, 9, 3, ui_fade(UI_FILL, sa));
    float fill = bw * (maxs ? (float)stars / maxs : 0) * ease_out_cubic(saturate((t - 0.3f) / 0.7f));
    if (fill > 1) d2_skew_rect(bx, by, maxf(8, fill), 9, 3, ui_fade(UI_GOLD, sa));
    d2_rect(sx + 16, py + 113, rw - 32, 1, ui_fade(UI_LINE, sa));
    const char* label[2] = {"Games played", "Parties played"};
    unsigned n[2] = {(unsigned)g_save.plays, (unsigned)g_save.party_runs};
    for (int k = 0; k < 2; k++) {
        fmt_int(buf, sizeof buf, (int)(n[k] < 999999 ? n[k] : 999999));
        text_draw(label[k], sx + 18, py + 131 + k * 25, 16, ALIGN_LEFT, ui_fade(UI_INK_SOFT, sa), NO_OUTLINE);
        ui_display(buf, sx + rw - 18, py + 131 + k * 25, 24, ALIGN_RIGHT, ui_fade(UI_INK, sa), NO_OUTLINE);
    }

    // trophy case: the four pebs with the most party wins
    float ta = ui_appear(0.2f), tx = rx + (1 - ease_out_cubic(ta)) * 40, ty = py + sh + 12, th = lh - sh - 12;
    ui_panel(tx, ty, rw, th, UI_R, ta);
    ui_tag("Trophy case", tx, ty + 12, ta);
    int best[4], shown = 0;
    for (int i = 0; i < g_save.roster_count; i++) {
        if (!g_save.trophies[i]) continue;
        int k = shown < 4 ? shown++ : 4;
        for (; k > 0 && g_save.trophies[best[k - 1]] < g_save.trophies[i]; k--) if (k < 4) best[k] = best[k - 1];
        if (k < 4) best[k] = i;
    }
    float pitch = (rw - 32) / 4, r = minf(21, pitch * 0.5f - 3), ns = shown && g_save.trophies[best[0]] > 99 ? 15 : 18;
    for (int k = 0; k < shown; k++) {
        float cx = tx + 16 + (k + 0.5f) * pitch, cy = ty + 66;
        ui_avatar(&g_save.roster[best[k]], FACE_HAPPY, cx, cy, r, rgba(0, 0, 0, 0), ta);
        snprintf(buf, sizeof buf, "%d", g_save.trophies[best[k]]);
        float w = ui_display_width(buf, ns) + 19;
        ui_trophy(cx - w * 0.5f + 7, cy + r + 15, 17, ta);
        ui_display(buf, cx - w * 0.5f + 19, cy + r + 15, ns, ALIGN_LEFT, ui_fade(UI_INK, ta), NO_OUTLINE);
    }
    if (!shown) ui_wrap("Win a party with one of your Pebs to earn a trophy.", tx + rw * 0.5f, ty + 64, 15, rw - 36, 19, ALIGN_CENTER, ui_fade(UI_INK_SOFT, ta), NO_OUTLINE);
    ui_button(&s_btn[R_BACK], "Back", UI_SECONDARY, BTN_GLYPH_B, s_nav.focus == R_BACK);
    ui_pointers(-1);
}

const Scene scene_records = {"records", enter, update, draw, NULL};
