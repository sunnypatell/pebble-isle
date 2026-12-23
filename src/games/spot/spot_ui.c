// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// 2d for spot on!: a sharp sports-broadcast look. light panels with small radii, skewed
// accent bars, barlow display type for headlines and numbers, one colour per rule.
// also the flashlight darkness, cursors and the menu emblem
#include "spot_internal.h"
#include "../../core/draw2d.h"
#include "../../core/hud.h"

#include <stdio.h>

#define INK rgb(36, 42, 56)
#define TEXT_DIM rgb(108, 116, 132)
#define ACCENT rgb(41, 182, 236)
#define SKEW 12.0f

static void panel(float x, float y, float w, float h, float a) {
    d2_shadow(x, y + 3, w, h, 6, 12, rgba(0, 14, 40, (u8)(60 * a)));
    d2_rrect_grad(x, y, w, h, 5, rgba(255, 255, 255, (u8)(250 * a)), rgba(238, 241, 246, (u8)(250 * a)));
    d2_rrect_outline(x, y, w, h, 5, 1.2f, rgba(20, 30, 50, (u8)(28 * a)));
}

static void display_text(const char* s, float x, float y, float size, int align, GXColor c) {
    text_font(FONT_DISPLAY);
    text_draw(s, x, y, size, align, c, NO_OUTLINE);
    text_font(FONT_UI);
}

static float display_width(const char* s, float size) {
    text_font(FONT_DISPLAY);
    float w = text_width(s, size);
    text_font(FONT_UI);
    return w;
}

static void upper(char* dst, int n, const char* s) {
    int i = 0;
    for (; s[i] && i < n - 1; i++) dst[i] = (s[i] >= 'a' && s[i] <= 'z') ? s[i] - 32 : s[i];
    dst[i] = 0;
}

// ---------------------------------------------------------------- icons (monoline, white)

static void icon_head(float cx, float cy, float s, GXColor c) {
    d2_circle(cx, cy - s * 0.17f, s * 0.14f, c);
    d2_rrect(cx - s * 0.2f, cy + s * 0.01f, s * 0.4f, s * 0.36f, s * 0.1f, c);
}

static void glyph(RuleId r, float cx, float cy, float s, float t, GXColor w, GXColor bg) {
    float lw = maxf(1.6f, s * 0.075f);
    switch (r) {
        case R_WANTED:
            d2_ring(cx - s * 0.06f, cy - s * 0.06f, s * 0.21f, lw, 0, TAU_F, w);
            d2_line(cx + s * 0.1f, cy + s * 0.1f, cx + s * 0.3f, cy + s * 0.3f, lw * 1.3f, w);
            break;
        case R_TWINS:
            icon_head(cx - s * 0.14f, cy + s * 0.02f, s * 0.7f, w);
            icon_head(cx + s * 0.14f, cy + s * 0.02f, s * 0.7f, with_alpha(w, 0.7f));
            break;
        case R_OFFBEAT:
            for (int k = 0; k < 4; k++) {
                float x = cx + (k - 1.5f) * s * 0.16f;
                float h = (k == 2 ? 0.12f : 0.3f) * s;
                d2_line(x, cy + s * 0.22f, x, cy + s * 0.22f - h - 0.04f * s * sinf(t * 6 + k), lw, w);
            }
            break;
        case R_MOOD:
            d2_ring(cx, cy, s * 0.27f, lw, 0, TAU_F, w);
            d2_circle(cx - s * 0.09f, cy - s * 0.06f, lw * 0.8f, w);
            d2_circle(cx + s * 0.09f, cy - s * 0.06f, lw * 0.8f, w);
            d2_line(cx - s * 0.09f, cy + s * 0.1f, cx + s * 0.09f, cy + s * 0.08f, lw, w);
            break;
        case R_LIGHTS: {
            float pts[8] = {cx - s * 0.02f, cy - s * 0.07f, cx + s * 0.32f, cy - s * 0.25f, cx + s * 0.32f, cy + s * 0.19f, cx - s * 0.02f, cy + s * 0.05f};
            d2_poly(pts, 4, with_alpha(w, 0.45f));
            d2_rrect(cx - s * 0.32f, cy - s * 0.08f, s * 0.31f, s * 0.14f, s * 0.04f, w);
            break;
        }
        case R_SHADOW:
            icon_head(cx, cy + s * 0.04f, s * 0.9f, w);
            d2_rrect(cx - s * 0.17f, cy - s * 0.34f, s * 0.34f, s * 0.07f, s * 0.03f, w);
            break;
        case R_SPEED:
            for (int k = 0; k < 3; k++) {
                float y = cy + (k - 1) * s * 0.14f;
                d2_line(cx - s * 0.3f + k * s * 0.05f, y, cx + s * 0.06f, y, lw, w);
            }
            d2_line(cx + s * 0.06f, cy - s * 0.2f, cx + s * 0.28f, cy, lw, w);
            d2_line(cx + s * 0.28f, cy, cx + s * 0.06f, cy + s * 0.2f, lw, w);
            break;
        case R_COUNT:
            for (int k = 0; k < 4; k++) d2_line(cx - s * 0.2f + k * s * 0.1f, cy - s * 0.2f, cx - s * 0.2f + k * s * 0.1f, cy + s * 0.2f, lw, w);
            d2_line(cx - s * 0.27f, cy + s * 0.14f, cx + s * 0.22f, cy - s * 0.14f, lw, w);
            break;
        case R_LOST:
            d2_rrect(cx - s * 0.3f, cy + s * 0.06f, s * 0.6f, s * 0.07f, s * 0.03f, w);
            d2_rrect(cx - s * 0.17f, cy - s * 0.2f, s * 0.34f, s * 0.28f, s * 0.08f, w);
            d2_rect(cx - s * 0.17f, cy - s * 0.02f, s * 0.34f, s * 0.04f, bg);
            break;
        case R_SHUFFLE: {
            float a = t * 1.6f;
            d2_ring(cx, cy, s * 0.22f, lw, a, a + 2.3f, w);
            d2_ring(cx, cy, s * 0.22f, lw, a + PI_F, a + PI_F + 2.3f, w);
            for (int k = 0; k < 2; k++) {
                float e = a + 2.3f + k * PI_F;
                float px = cx + sinf(e) * s * 0.22f, py = cy - cosf(e) * s * 0.22f;
                float tx = cosf(e), ty = sinf(e);
                d2_tri(px + tx * s * 0.1f, py + ty * s * 0.1f, px - ty * s * 0.08f, py + tx * s * 0.08f, px + ty * s * 0.08f, py - tx * s * 0.08f, w);
            }
            break;
        }
        case R_SNAP:
            d2_rrect(cx - s * 0.3f, cy - s * 0.16f, s * 0.6f, s * 0.4f, s * 0.06f, w);
            d2_rect(cx - s * 0.12f, cy - s * 0.24f, s * 0.24f, s * 0.1f, w);
            d2_circle(cx, cy + s * 0.04f, s * 0.13f, bg);
            d2_circle(cx, cy + s * 0.04f, s * 0.07f, w);
            break;
        default: break;
    }
}

void spot_ui_rule_icon(RuleId r, float cx, float cy, float size, float t) {
    GXColor col = spot_rule_color(r);
    d2_circle(cx, cy, size * 0.5f, col);
    glyph(r, cx, cy, size, t, WHITE, col);
}

// ---------------------------------------------------------------- shared bits

static bool has_portrait(RuleId r) { return r == R_WANTED || r == R_LIGHTS || r == R_SHADOW || r == R_SHUFFLE || r == R_LOST; }

static void swatch(float cx, float cy, float rad, float a) {
    Peb p;
    memset(&p, 0, sizeof p);
    p.outfit = spot_g.r.count_outfit;
    d2_rrect(cx - rad - 3, cy - rad - 3, rad * 2 + 6, rad * 2 + 6, 6, with_alpha(WHITE, a));
    d2_rrect(cx - rad, cy - rad, rad * 2, rad * 2, 4, with_alpha(peb_favorite_color(&p), a));
    // a white outfit still shows as a square on the white panel
    d2_rrect_outline(cx - rad, cy - rad, rad * 2, rad * 2, 4, 1.5f, rgba(20, 30, 50, (u8)(120 * a)));
}

static void portrait_frame(float x, float y, float w, float h, float t, PebFace face, float a) {
    d2_shadow(x, y + 2, w, h, 4, 8, rgba(0, 14, 40, (u8)(50 * a)));
    d2_rrect(x - 2, y - 2, w + 4, h + 4, 5, with_alpha(WHITE, a));
    d2_rrect_grad(x, y, w, h, 4, with_alpha(rgb(208, 226, 240), a), with_alpha(rgb(160, 188, 214), a));
    if (w <= 12 || h <= 12 || a <= 0.5f) return;
    if (spot_g.r.rule == R_LOST) {
        // the hat itself, on its stand
        gfx_inset_begin(x, y, w, h);
        Camera c = {{0, 0.6f, 1.5f}, {0, 0.37f, 0}, {0, 1, 0}, 17, 0.05f, 20};
        gfx_camera(&c);
        gfx_fog_off();
        Mtx m;
        mtx_trs(m, v3(0, 0, 0), 0.6f * sinf(t * 0.9f) + 0.25f, v3(1, 1, 1));
        spot_scene_draw_hat(m);
        gfx_inset_end();
        return;
    }
    peb_portrait(&spot_g.r.poster, face, x, y, w, h, t);
}

static void fit_text(const char* s, float x, float y, float size, float min_size, float max_w, int align, GXColor c) {
    while (text_width(s, size) > max_w && size > min_size) size -= 1;
    text_draw(s, x, y, size, align, c, NO_OUTLINE);
}

// ---------------------------------------------------------------- rule card

static void card(float t);

// the card wipes in and slides out across the left edge; at rest it sits inside the safe area
void spot_ui_card(float t) {
    float len = spot_g.card_len;
    bool was = d2_safe_exempt(true);
    d2_safe_exempt(was || t < 0.4f || t > len - 0.24f);
    card(t);
    d2_safe_exempt(was);
}

static void card(float t) {
    const Round* r = &spot_g.r;
    float len = spot_g.card_len;
    float bar = ease_out_cubic(t / 0.26f);
    float body = ease_out_cubic((t - 0.08f) / 0.3f);
    float out = t > len - 0.24f ? ease_in_cubic((t - (len - 0.24f)) / 0.24f) : 0;
    float a = saturate(bar * 1.5f) * (1 - out);
    if (a <= 0.01f) return;
    d2_rect(0, 0, UI_W, UI_H, rgba(8, 14, 32, (u8)(80 * a)));
    bool port = has_portrait(r->rule);
    bool sw = r->rule == R_COUNT && r->count_kind == COUNT_OUTFIT;
    float W = minf(port || sw ? 620 : 540, UI_W - 70), H = port ? 196 : 150;
    float cx = UI_W * 0.5f - 80 * out, cy = UI_H * 0.42f;
    float x0 = cx - W * 0.5f, y0 = cy - (H + 48) * 0.5f;
    GXColor col = spot_rule_color(r->rule);

    // headline bar wipes in from the left: dark under-bar, then the rule colour
    float bw = (W + 30) * bar;
    d2_skew_rect(x0 - 18, y0 + 4, bw, 44, SKEW, with_alpha(rgb(24, 30, 44), a));
    d2_skew_rect(x0 - 24, y0, bw * 0.985f, 44, SKEW, with_alpha(col, a));
    if (bar > 0.6f) {
        float ta = a * saturate((bar - 0.6f) / 0.3f);
        spot_ui_rule_icon(r->rule, x0 + 6, y0 + 22, 30, spot_g.t);
        d2_circle(x0 + 6, y0 + 22, 15, with_alpha(WHITE, 0));
        char title[40];
        upper(title, sizeof title, spot_rule_title(r->rule));
        display_text(title, x0 + 30, y0 + 23, 30, ALIGN_LEFT, with_alpha(WHITE, ta));
        char tag[64];
        if (spot_g.solo && spot_g.stage_name) {
            char nm[40];
            upper(nm, sizeof nm, spot_g.stage_name);
            snprintf(tag, sizeof tag, "STAGE %d  %s", spot_g.level, nm);
        } else if (spot_g.solo) snprintf(tag, sizeof tag, spot_g.level <= 20 ? "STAGE %d" : "ENCORE %d", spot_g.level);
        else snprintf(tag, sizeof tag, "ROUND %d", spot_g.round_no);
        display_text(tag, x0 + W - 6, y0 + 23, 20, ALIGN_RIGHT, with_alpha(rgba(255, 255, 255, 220), ta));
    }
    if (body <= 0.01f) return;
    // the body card flips in under the bar
    float sx = body, w = W * sx, bx = cx - w * 0.5f, by = y0 + 52;
    float ba = body * (1 - out);
    panel(bx, by, w, H, ba);
    if (sx < 0.8f) return;
    float ta = ba * saturate((sx - 0.8f) / 0.2f);
    float tx = x0 + 28;
    float right = port ? x0 + W - 190 : sw ? x0 + W - 130 : x0 + W - 28;
    float tw = right - tx;
    fit_text(r->ask, tx, by + H * 0.4f, 34, 20, tw, ALIGN_LEFT, with_alpha(INK, ta));
    fit_text(r->sub, tx, by + H * 0.4f + 38, 18, 13, tw, ALIGN_LEFT, with_alpha(TEXT_DIM, ta));
    if (r->rule == R_LOST) fit_text("It waits on the lost & found table.", tx, by + H - 22, 15, 12, tw, ALIGN_LEFT, with_alpha(TEXT_DIM, ta * 0.8f));
    if (spot_g.new_rule) {
        float nw = display_width("NEW RULE", 16) + 26;
        d2_skew_rect(tx - 4, by + 12, nw, 22, 8, with_alpha(ACCENT, ta));
        display_text("NEW RULE", tx + 8, by + 23, 16, ALIGN_LEFT, with_alpha(WHITE, ta));
    }
    if (port) {
        float pw = 132, ph = 132, px = x0 + W - pw - 28, py = by + 14;
        portrait_frame(px, py, pw, ph, spot_g.t, r->rule == R_SHADOW ? FACE_AUTO : FACE_HAPPY, ta);
        display_text(r->rule == R_LOST ? (r->lost_look.hat == 2 ? "Lost beanie" : "Lost cap") : r->poster.name, px + pw * 0.5f, py + ph + 22, 22, ALIGN_CENTER, with_alpha(INK, ta));
    }
    if (sw) swatch(x0 + W - 70, by + H * 0.5f, 34, ta);
    if (!spot_g.solo) {
        bool mp = false;
        for (int p = 0; p < spot_g.setup.count; p++) mp |= spot_g.pl[p].points == spot_g.goal - 1;
        if (mp) {
            float mw = display_width("MATCH POINT", 20) + 34;
            d2_skew_rect(cx - mw * 0.5f, by + H + 12, mw, 30, SKEW, with_alpha(rgb(240, 190, 50), ta));
            display_text("MATCH POINT", cx, by + H + 27, 20, ALIGN_CENTER, with_alpha(rgb(36, 30, 10), ta));
        }
    }
}

// ---------------------------------------------------------------- top bar

void spot_ui_reminder(float a) {
    const Round* r = &spot_g.r;
    if (a <= 0.01f) return;
    bool port = has_portrait(r->rule);
    bool sw = r->rule == R_COUNT && r->count_kind == COUNT_OUTFIT;
    float size = 21;
    float tw = text_width(r->ask, size);
    float w = 58 + tw + 22 + (port ? 52 : sw ? 36 : 0), h = 40;
    float left = spot_g.solo ? 214 : 0;
    float cx = (left + UI_W) * 0.5f;
    float x = cx - w * 0.5f, y = 24 - 6 * (1 - ease_out_cubic(a));
    GXColor col = spot_rule_color(r->rule);
    panel(x + 22, y, w - 22, h, a);
    d2_skew_rect(x - 4, y, 48, h, SKEW, with_alpha(col, a));
    glyph(r->rule, x + 22, y + h * 0.5f, 30, spot_g.t, with_alpha(WHITE, a), col);
    text_draw(r->ask, x + 56, y + h * 0.5f, size, ALIGN_LEFT, with_alpha(INK, a), NO_OUTLINE);
    if (port) portrait_frame(x + w - 46, y + 3, 34, 34, spot_g.t, r->rule == R_SHADOW ? FACE_AUTO : FACE_HAPPY, a);
    if (sw) swatch(x + w - 24, y + h * 0.5f, 10, a);
}

// ---------------------------------------------------------------- solo time bank

void spot_ui_bank(void) {
    if (!spot_g.solo) return;
    float b = maxf(0, spot_g.bank);
    bool low = b < 10;
    float flash = saturate(spot_g.bank_flash);
    float shake = spot_g.bank_shake > 0 ? sinf(spot_g.t * 70) * 5 * spot_g.bank_shake : 0;
    float beat = low && spot_g.phase == PH_HUNT ? 1 - (b - floorf(b)) : 0;
    float w = 166, h = 50, x = UI_SAFE_X + 6 + shake, y = UI_SAFE_Y;
    panel(x, y, w, h, 1);
    if (low) d2_rrect(x, y, w, h, 5, signal_color(rgba(214, 52, 52, (u8)(215 + 40 * beat))));
    if (spot_g.bank_delta > 0) d2_rrect(x, y, w, h, 5, signal_color(rgba(46, 176, 96, (u8)(200 * flash))));
    if (spot_g.bank_delta < 0) d2_rrect(x, y, w, h, 5, signal_color(rgba(214, 52, 52, (u8)(200 * flash))));
    bool dark = low || flash > 0.35f;
    d2_skew_rect(x - 6, y, 10, h, 6, low ? WHITE : ACCENT);
    text_draw("TIME", x + 18, y + h * 0.5f, 13, ALIGN_LEFT, dark ? rgba(255, 255, 255, 220) : TEXT_DIM, NO_OUTLINE);
    char buf[16];
    if (low) snprintf(buf, sizeof buf, "%.1f", b);
    else snprintf(buf, sizeof buf, "%d:%02d", (int)ceilf(b) / 60, (int)ceilf(b) % 60);
    hud_digits(buf, x + w - 16, y + h * 0.5f + 1, 40 * (1 + 0.05f * beat), ALIGN_RIGHT, dark ? WHITE : INK);
    float fill = saturate(b / 45.0f);
    d2_rect(x, y + h + 5, w, 4, rgba(255, 255, 255, 150));
    d2_rect(x, y + h + 5, maxf(4, w * fill), 4, low ? signal_color(rgb(214, 52, 52)) : ACCENT);
    if (spot_g.streak >= 2 && spot_g.phase != PH_CARD) {
        char s[24];
        snprintf(s, sizeof s, "STREAK %d", spot_g.streak);
        float sw2 = display_width(s, 18) + 24;
        d2_skew_rect(x, y + h + 14, sw2, 24, 8, rgb(30, 36, 52));
        display_text(s, x + 12, y + h + 26, 18, ALIGN_LEFT, rgb(255, 214, 90));
    }
    if (spot_g.bank_delta != 0 && spot_g.bank_flash > 0) {
        char d[16];
        snprintf(d, sizeof d, "%+.0f s", spot_g.bank_delta);
        float age = 1.0f - spot_g.bank_flash;
        text_font(FONT_DISPLAY);
        hud_popup(x + w + 32, y + h + 24, d, spot_g.bank_delta > 0 ? signal_color(rgb(120, 230, 150)) : signal_color(rgb(255, 110, 100)), age);
        text_font(FONT_UI);
    }
}

// ---------------------------------------------------------------- answer column (head count)

void spot_ui_button_rect(int i, float* x, float* y, float* w, float* h) {
    float bw = 104, bh = 64, gap = 10;
    float total = 4 * bh + 3 * gap;
    *x = UI_W - bw - UI_SAFE_X - 4;
    *y = (84 + (UI_H - 96)) * 0.5f - total * 0.5f + i * (bh + gap);
    *w = bw;
    *h = bh;
}

int spot_ui_button_at(float px, float py) {
    for (int i = 0; i < 4; i++) {
        float x, y, w, h;
        spot_ui_button_rect(i, &x, &y, &w, &h);
        if (px >= x - 8 && px <= x + w + 8 && py >= y - 5 && py <= y + h + 5) return i;
    }
    return -1;
}

void spot_ui_buttons(float a) {
    const Round* r = &spot_g.r;
    if (r->rule != R_COUNT || a <= 0.01f) return;
    bool reveal = spot_g.phase == PH_REVEAL || spot_g.phase == PH_TIMEUP;
    float e = ease_out_cubic(a);
    for (int i = 0; i < 4; i++) {
        float x, y, w, h;
        spot_ui_button_rect(i, &x, &y, &w, &h);
        int hov = 0;
        for (int p = 0; p < spot_g.setup.count; p++)
            if (spot_g.pl[p].hover_btn == i && !spot_g.pl[p].out && spot_g.pl[p].frozen <= 0 && spot_g.phase == PH_HUNT) hov |= 1 << p;
        bool dead = (spot_g.dead_btns >> i) & 1;
        x += (1 - ease_out_cubic(saturate(a * 1.4f - i * 0.1f))) * 12 - (hov ? 6 : 0);
        bool right = r->opts[i] == r->answer;
        panel(x, y, w, h, e * (dead ? 0.6f : 1.0f));
        if (reveal && right) d2_rrect(x, y, w, h, 5, signal_color(rgba(46, 176, 96, 240)));
        int k = 0;
        for (int p = 0; p < spot_g.setup.count; p++)
            if (hov & (1 << p)) { d2_skew_rect(x - 10 - k * 9, y, 8, h, 6, PLAYER_COLORS[p]); k++; }
        char buf[8];
        snprintf(buf, sizeof buf, "%d", r->opts[i]);
        display_text(buf, x + w * 0.5f, y + h * 0.5f + 1, 44, ALIGN_CENTER, with_alpha(reveal && right ? WHITE : INK, e * (dead ? 0.35f : 1.0f)));
        for (int p = 0; p < spot_g.setup.count; p++) {
            if (!(spot_g.pl[p].out && spot_g.pl[p].hover_btn == i) && !(dead && spot_g.solo && p == 0)) continue;
            d2_line(x + 26, y + 14, x + w - 26, y + h - 14, 4, with_alpha(signal_color(rgb(214, 52, 52)), 0.85f));
            d2_line(x + w - 26, y + 14, x + 26, y + h - 14, 4, with_alpha(signal_color(rgb(214, 52, 52)), 0.85f));
        }
    }
}

// ---------------------------------------------------------------- flashlight darkness

#define MG_X 109
#define MG_Y 61

// darkness along one row of the grid: only the cells a light reaches are worked out
static void shade_row(u8* row, float y, float cw, const float* bx, const float* by, const float* br, int nb, float base) {
    memset(row, (u8)(base * 255), MG_X);
    for (int b = 0; b < nb; b++) {
        float dy = y - by[b], h2 = br[b] * br[b] - dy * dy;
        if (h2 <= 0) continue;
        float half = sqrtf(h2);
        int i0 = clampi((int)ceilf((bx[b] - half) / cw), 0, MG_X), i1 = clampi((int)floorf((bx[b] + half) / cw), -1, MG_X - 1);
        for (int i = i0; i <= i1; i++) {
            float dx = i * cw - bx[b];
            u8 v = (u8)(base * smoothstep(br[b] * 0.45f, br[b], sqrtf(dx * dx + dy * dy)) * 255);
            if (v < row[i]) row[i] = v;
        }
    }
}

// darkness with soft round holes, drawn as a vertex-coloured grid so several lights can
// overlap. base is the alpha away from every hole
static void shade_grid(const float* bx, const float* by, const float* br, int nb, float base, GXColor col) {
    static u8 rows[2][MG_X];
    static short keep[MG_X];
    const int gx = MG_X, gy = MG_Y;
    tex_bind(&g_tex_white, GX_TEXMAP0);
    float cw = UI_W / (gx - 1), ch = UI_H / (gy - 1);
    shade_row(rows[0], 0, cw, bx, by, br, nb, base);
    for (int j = 0; j < gy - 1; j++) {
        const u8* top = rows[j & 1];
        u8* bot = rows[~j & 1];
        shade_row(bot, (j + 1) * ch, cw, bx, by, br, nb, base);
        // uniform runs need only their end points: rows away from every light become one quad
        int nk = 0;
        for (int i = 0; i < gx; i++) {
            bool edge = i == 0 || i == gx - 1 || top[i] != top[i - 1] || top[i] != top[i + 1] || bot[i] != bot[i - 1] || bot[i] != bot[i + 1];
            if (edge) keep[nk++] = (short)i;
        }
        GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, nk * 2);
        for (int q = 0; q < nk; q++) {
            int i = keep[q];
            float x = i * cw;
            GX_Position3f32(x, j * ch, -0.5f);
            GX_Color4u8(col.r, col.g, col.b, top[i]);
            GX_TexCoord2f32(0.5f, 0.5f);
            GX_Position3f32(x, (j + 1) * ch, -0.5f);
            GX_Color4u8(col.r, col.g, col.b, bot[i]);
            GX_TexCoord2f32(0.5f, 0.5f);
        }
        GX_End();
    }
    d2_begin();
}

void spot_ui_dark_mask(void) {
    // the reveal has already brought the light back
    if (spot_g.phase == PH_FINISH || spot_g.phase == PH_WIPE) return;
    float bx[MAX_PLAYERS] = {0}, by[MAX_PLAYERS] = {0}, br[MAX_PLAYERS] = {0};
    int nb = 0;
    bool reveal = spot_g.phase == PH_REVEAL || spot_g.phase == PH_TIMEUP;
    float lift = reveal ? saturate((spot_g.pt - 0.2f) / 0.6f) : 0.0f;
    for (int p = 0; p < spot_g.setup.count; p++) {
        const Player* pl = &spot_g.pl[p];
        bx[nb] = pl->x + 6;
        by[nb] = pl->y + 8;
        br[nb] = pl->frozen > 0 ? 54 + 6 * sinf(spot_g.t * 30) : spot_g.phase == PH_HUNT ? 94 : 70;
        nb++;
    }
    float base = 0.9f * (1 - lift);
    if (base <= 0.01f) return;
    // under the rule card the flashlights are off: one flat layer of night
    if (spot_g.phase == PH_CARD) {
        d2_rect(0, 0, UI_W, UI_H, rgba(4, 6, 20, (u8)(base * 255)));
        return;
    }
    shade_grid(bx, by, br, nb, base, rgb(4, 6, 20));
    gfx_blend(BLEND_ADD);
    for (int b = 0; b < nb; b++) d2_circle_grad(bx[b], by[b], br[b], rgba(255, 232, 170, (u8)(30 * (1 - lift))), rgba(255, 226, 160, 0));
    gfx_blend(BLEND_ALPHA);
}

// the reveal: everything but the found guest settles into a soft shade
void spot_ui_spotlight(float x, float y, float rad, float a) {
    if (a <= 0.01f) return;
    shade_grid(&x, &y, &rad, 1, 0.42f * a, rgb(8, 12, 30));
}

// ---------------------------------------------------------------- cursors

void spot_ui_cursors(void) {
    for (int p = spot_g.setup.count - 1; p >= 0; p--) {
        const Player* pl = &spot_g.pl[p];
        float alpha = pl->out ? 0.4f : 1.0f;
        d2_pointer(pl->x, pl->y, p, pl->press, alpha);
        if (pl->frozen > 0) {
            // dizzy stars while the pointer is locked
            float cx = pl->x + 12, cy = pl->y - 8;
            for (int k = 0; k < 3; k++) {
                float a = spot_g.t * 5 + k * TAU_F / 3;
                d2_star(cx + cosf(a) * 19, cy + sinf(a) * 6, 6, a, rgb(255, 226, 120));
            }
        }
        if (pl->twin_pick >= 0 && spot_g.phase == PH_HUNT) {
            float bx = pl->x + 38, by = pl->y + 4;
            d2_skew_rect(bx - 18, by - 10, 36, 20, 6, PLAYER_COLORS_DARK[p]);
            display_text("1/2", bx, by + 1, 16, ALIGN_CENTER, WHITE);
        }
        if (pl->x_t > 0) {
            float e = ease_out_cubic(1 - pl->x_t / 0.6f) * 13 + 3;
            GXColor c = with_alpha(signal_color(rgb(230, 60, 60)), saturate(pl->x_t / 0.25f));
            d2_line(pl->x_x - e, pl->x_y - e, pl->x_x + e, pl->x_y + e, 5, c);
            d2_line(pl->x_x + e, pl->x_y - e, pl->x_x - e, pl->x_y + e, 5, c);
        }
        if (pl->pop_t >= 0 && pl->pop_t < 1.2f) {
            text_font(FONT_DISPLAY);
            hud_popup(pl->pop_x, pl->pop_y, pl->pop, pl->pop_c, pl->pop_t);
            text_font(FONT_UI);
        }
    }
}

// ---------------------------------------------------------------- versus pips

// matches hud_scores' chip layout
#define CHIP_GAP 12.0f
float spot_ui_chip_w(void) {
    int n = spot_g.setup.count;
    return minf(184, (UI_W - 2 * UI_SAFE_X - CHIP_GAP * (n - 1)) / n);
}

void spot_ui_pips(void) {
    if (spot_g.solo) return;
    int n = spot_g.setup.count;
    float gap = CHIP_GAP, cw = spot_ui_chip_w();
    float total = n * cw + (n - 1) * gap;
    // from just past the widest score to the panel's slanted edge
    bool tight = cw < SPOT_CHIP_TIGHT;
    float left = (tight ? 45 : 52) + display_width(tight ? "0" : "0 pts", 28) + 7, right = cw - 13;
    float pitch = minf(14, (right - left + 4) / spot_g.goal), pw = pitch - 4;
    float x0 = UI_W * 0.5f - total * 0.5f, y = HUD_CHIPS_TOP;
    for (int i = 0; i < n; i++) {
        float end = x0 + i * (cw + gap) + right;
        for (int k = 0; k < spot_g.goal; k++) {
            bool on = k < spot_g.pl[i].points;
            d2_skew_rect(end - pw - (spot_g.goal - 1 - k) * pitch, y + 30, pw, 8, 3, on ? PLAYER_COLORS_DARK[i] : rgba(20, 30, 50, 45));
        }
    }
}

// ---------------------------------------------------------------- watch hint (keep track, snapshot)

void spot_ui_shuffle_hint(void) {
    const Round* r = &spot_g.r;
    if (spot_g.phase != PH_WATCH) return;
    const char* s;
    float prog = -1;
    if (r->rule == R_SHUFFLE) s = spot_g.pt < r->shuffle_mark ? r->sub : "Shuffling";
    else if (r->rule == R_SNAP) { s = "Memorize the crowd"; prog = saturate(spot_g.pt / maxf(0.1f, r->snap_t)); }
    else return;
    float a = saturate(spot_g.pt / 0.2f);
    float w = text_width(s, 21) + 80 + (prog >= 0 ? 40 : 0);
    float x = UI_W * 0.5f - w * 0.5f, y = 18, h = 40;
    GXColor col = spot_rule_color(r->rule);
    panel(x + 22, y, w - 22, h, a);
    d2_skew_rect(x - 4, y, 48, h, SKEW, with_alpha(col, a));
    glyph(r->rule, x + 22, y + h * 0.5f, 30, spot_g.t, with_alpha(WHITE, a), col);
    text_draw(s, x + 56, y + h * 0.5f, 21, ALIGN_LEFT, with_alpha(INK, a), NO_OUTLINE);
    if (prog >= 0) {
        float cx = x + w - 24, cy = y + h * 0.5f;
        d2_ring(cx, cy, 11, 4, 0, TAU_F, rgba(20, 30, 50, 40));
        d2_ring(cx, cy, 11, 4, 0, TAU_F * (1 - prog), col);
    }
}

// ---------------------------------------------------------------- menu emblem

void spot_ui_emblem(float cx, float cy, float size, float t) {
    float s = size;
    d2_circle_grad(cx, cy, s * 0.5f, rgb(150, 96, 236), rgb(96, 52, 180));
    // a crowd of small standing figures, adult proportions
    for (int row = 0; row < 3; row++) {
        int cols = row == 1 ? 4 : 5;
        float yy = cy + s * (-0.06f + row * 0.15f);
        for (int c = 0; c < cols; c++) {
            float xx = cx + s * (c - (cols - 1) * 0.5f) * 0.15f;
            if (hypotf(xx - cx, yy - cy + s * 0.02f) > s * 0.38f) continue;
            float hr = s * 0.032f;
            GXColor tone = rgba(255, 255, 255, (u8)(row == 2 ? 200 : row == 1 ? 150 : 110));
            d2_rrect(xx - hr * 1.25f, yy + hr * 1.1f, hr * 2.5f, hr * 3.4f, hr * 0.9f, tone);
            d2_circle(xx, yy, hr, tone);
        }
    }
    // magnifier sweeping across, one figure lit up inside the lens
    float gx = cx - s * 0.05f + sinf(t * 1.2f) * s * 0.07f, gy = cy - s * 0.04f + cosf(t * 0.9f) * s * 0.025f;
    float lr = s * 0.19f;
    d2_line(gx + lr * 0.72f, gy + lr * 0.72f, gx + lr * 1.7f, gy + lr * 1.7f, s * 0.06f, WHITE);
    d2_circle(gx, gy, lr, rgba(250, 252, 255, 240));
    float hr = lr * 0.2f;
    d2_rrect(gx - hr * 1.3f, gy - hr * 0.1f, hr * 2.6f, hr * 3.0f, hr, ACCENT);
    d2_circle(gx, gy - hr * 1.3f, hr, ACCENT);
    d2_ring(gx, gy, lr, s * 0.035f, 0, TAU_F, WHITE);
}
