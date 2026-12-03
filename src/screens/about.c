// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// about: a credits-style card over whatever is behind it (options or the paused game)
#include "flow.h"
#include "../core/version.h"

#include <stdio.h>

static bool s_open;
static float s_t0, s_close_t = -1;

void about_open(void) {
    s_open = true;
    s_t0 = app_time();
    s_close_t = -1;
    ui_whoosh();
    test_log("about: open from %s", app_scene()->name);
}

bool about_active(void) { return s_open; }

void about_update(void) {
    if (!s_open) return;
    float t = app_time() - s_t0;
    if (s_close_t >= 0) {
        if (app_time() - s_close_t > 0.2f) s_open = false;
        return;
    }
    if (t > 0.35f && (ui_back_pressed(-1) || input_any_down(BTN_A | BTN_PLUS | BTN_HOME) >= 0)) {
        s_close_t = app_time();
        sfx_play(SFX_UI_BACK, 0.6f, 1, 0);
    }
}

// one line of the reveal: fades up from a few pixels below, in order
static float line_a(float t, int i) { return ease_out_cubic(saturate((t - 0.15f - i * 0.07f) / 0.35f)); }

static void fact(float x, float y, const char* label, const char* value, float a) {
    ui_caps(label, x, y, 10, ALIGN_CENTER, ui_fade(UI_ACCENT_LT, a));
    text_draw(value, x, y + 20, 16, ALIGN_CENTER, ui_fade(WHITE, a), NO_OUTLINE);
}

void about_draw(void) {
    if (!s_open) return;
    float t = app_time() - s_t0;
    float out = s_close_t >= 0 ? saturate((app_time() - s_close_t) / 0.2f) : 0;
    float veil = saturate(t / 0.25f) * (1 - out);
    d2_rect_grad(0, 0, UI_W, UI_H, rgba(12, 22, 40, (u8)(255 * veil)), rgba(4, 8, 18, (u8)(255 * veil)));
    d2_circle_grad(UI_W * 0.5f, 120, 330, rgba(41, 182, 236, (u8)(36 * veil)), rgba(41, 182, 236, 0));
    // two angled light bars sweep across once, broadcast style
    float sw = ease_in_out(saturate(t / 0.9f));
    d2_skew_rect(-260 + sw * (UI_W + 560), 0, 90, UI_H, 140, rgba(41, 182, 236, (u8)(30 * veil)));
    d2_skew_rect(-380 + sw * (UI_W + 560), 0, 30, UI_H, 140, rgba(255, 255, 255, (u8)(22 * veil)));
    float k = 1 - out;
    float cx = UI_W * 0.5f;
    float a0 = line_a(t, 0) * k;
    ui_wordmark(cx, 78 + (1 - a0) * 8, 62, saturate((t - 0.1f) / 0.6f) * k, true);
    float la = line_a(t, 1) * k;
    float lw = 300 * la;
    d2_rect(cx - lw * 0.5f, 120, lw, 2, ui_fade(UI_ACCENT, la));
    float a2 = line_a(t, 2) * k;
    ui_caps("Created by", cx, 146 + (1 - a2) * 6, 12, ALIGN_CENTER, ui_fade(UI_ACCENT_LT, a2));
    float a3 = line_a(t, 3) * k;
    ui_display(PI_AUTHOR, cx, 182 + (1 - a3) * 8, 48, ALIGN_CENTER, ui_fade(WHITE, a3), NO_OUTLINE);
    // build facts
    float a4 = line_a(t, 4) * k;
    // __DATE__ pads single-digit days ("Dec  2 2026")
    char date[24];
    int o = 0;
    for (const char* p = PI_BUILD_DATE; *p && o < (int)sizeof date - 1; p++)
        if (!(*p == ' ' && o > 0 && date[o - 1] == ' ')) date[o++] = *p;
    date[o] = 0;
    float fy = 232 + (1 - a4) * 6, sp = UI_W > 700 ? 170 : 132;
    fact(cx - sp, fy, "Version", PI_VERSION, a4);
    fact(cx, fy, "Build date", date, a4);
    fact(cx + sp, fy, "Commit", PI_GIT, a4);
    // hairline dividers centered between the three columns
    d2_rect(cx - sp * 0.5f - 0.5f, fy - 8, 1, 38, ui_fade(rgba(255, 255, 255, 60), a4));
    d2_rect(cx + sp * 0.5f - 0.5f, fy - 8, 1, 38, ui_fade(rgba(255, 255, 255, 60), a4));
    float a5 = line_a(t, 5) * k;
    text_draw(PI_URL, cx, 290 + (1 - a5) * 6, 15, ALIGN_CENTER, ui_fade(UI_ACCENT_LT, a5), NO_OUTLINE);
    text_draw(PI_COPYRIGHT, cx, 312 + (1 - a5) * 6, 15, ALIGN_CENTER, ui_fade(rgba(255, 255, 255, 220), a5), NO_OUTLINE);
    // third parties, kept quiet
    float a6 = line_a(t, 6) * k;
    float ty = 348 + (1 - a6) * 6;
    ui_caps("Built with", cx, ty, 10, ALIGN_CENTER, ui_fade(UI_ACCENT_LT, a6));
    text_draw("libogc  \xB7  libfat  \xB7  wiiuse  \xB7  lwBT  \xB7  ASND  \xB7  newlib", cx, ty + 20, 14, ALIGN_CENTER, ui_fade(rgba(255, 255, 255, 200), a6), NO_OUTLINE);
    text_draw("Barlow typeface by The Barlow Project Authors, SIL Open Font License 1.1", cx, ty + 39, 13, ALIGN_CENTER, ui_fade(rgba(255, 255, 255, 170), a6), NO_OUTLINE);
    float a7 = line_a(t, 7) * k;
    text_draw("Wii and Wii Remote are trademarks of Nintendo. Pebble Isle is not affiliated with Nintendo.", cx, UI_H - 34, 12, ALIGN_CENTER,
              ui_fade(rgba(255, 255, 255, 140), a7), NO_OUTLINE);
    float hw = hud_glyph_text_width("[B] Back", 15);
    hud_glyph_text("[B] Back", UI_W - UI_MX - hw, UI_SAFE_Y + 12, 15, ALIGN_LEFT, ui_fade(rgba(255, 255, 255, 200), a7), NO_OUTLINE);
}
