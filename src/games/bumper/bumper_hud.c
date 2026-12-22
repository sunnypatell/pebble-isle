// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// bumper bay 2d: broadcast-style round box, callouts and tags through labels, ladder cards
#include "bumper.h"
#include "../../core/draw2d.h"
#include "../../core/hud.h"
#include "../../core/labels.h"

#include <stdio.h>

static const GXColor NAVY = {22, 34, 62, 255};
static const GXColor ACCENT = {41, 182, 236, 255};
static const GXColor INK = {40, 46, 60, 255};
static const GXColor PAPER = {248, 249, 251, 255};

static void upper(char* dst, int n, const char* s) {
    int i = 0;
    for (; i < n - 1 && s[i]; i++) dst[i] = (s[i] >= 'a' && s[i] <= 'z') ? s[i] - 32 : s[i];
    dst[i] = 0;
}

// ---------------------------------------------------------------- world-anchored

// ui position just over a player's head, kept where the score chips and the tv edge cannot hide it
static bool over_head(int i, float half, float* x, float* y) {
    const BbPlayer* p = &bb.pl[i];
    float h = p->state == PS_DECK ? BB_RIDER_TOP : 1.0f;
    if (!bb_project(v3(p->pos.x, maxf(p->pos.y, 0) + h, p->pos.z), x, y)) return false;
    *x = clampf(*x, UI_SAFE_X + half, UI_W - UI_SAFE_X - half);
    *y = clampf(*y, UI_SAFE_Y + 52, HUD_CHIPS_TOP - 6);
    return true;
}

// what a player just did, over their own head and in their own colour. it stands in for the name tag
void bb_draw_callouts(void) {
    for (int i = 0; i < bb.n; i++) {
        BbCall* c = &bb.call[i];
        float x, y;
        if (!c->live || !over_head(i, text_width(c->text, 15) * 0.5f + 14, &x, &y)) continue;
        float a = saturate(c->age / 0.08f) * (1 - smoothstep(0.85f, 1.2f, c->age));
        labels_add(i, x, y - 10 * ease_out_cubic(saturate(c->age / 0.4f)), c->text, PLAYER_COLORS_DARK[i], WHITE, 3, a);
    }
}

void bb_draw_tags(float alpha_cpu, float alpha_human) {
    for (int i = 0; i < bb.n; i++) {
        BbPlayer* p = &bb.pl[i];
        if (p->state == PS_UNDER || p->state == PS_FALL || bb.call[i].live) continue;
        bool human = bb.setup.human[i];
        float a = human ? (p->cpu_hold ? 1.0f : alpha_human) : alpha_cpu;
        if (p->state == PS_SWIM) a *= 0.7f;
        if (a <= 0.01f) continue;
        char buf[24];
        if (human && p->cpu_hold) snprintf(buf, sizeof buf, "P%d (CPU)", i + 1);
        else if (human) snprintf(buf, sizeof buf, "P%d", i + 1);
        else snprintf(buf, sizeof buf, "%s", bb.setup.peb[i].name);
        float x, y;
        if (over_head(i, text_width(buf, 15) * 0.5f + 14, &x, &y)) labels_add(i, x, y, buf, PLAYER_COLORS[i], WHITE, human ? 2 : 1, a);
    }
}

void bb_draw_wave_warning(void) {
    BbWave* w = &bb.wave;
    if (w->state != 1 || w->t > 2.5f) return;
    float x, y;
    V3 from = v3_scale(w->dir, -9.5f);
    if (!bb_project(v3(from.x, BB_DECK_Y, from.z), &x, &y)) return;
    bool left = x < UI_W * 0.5f;
    float in = ease_out_cubic(saturate(w->t / 0.25f));
    float pulse = 0.5f + 0.5f * sinf(w->t * 14);
    float bw = 150, bh = 44;
    if (in < 0.3f) return;
    float bx = left ? UI_SAFE_X + 8 : UI_W - UI_SAFE_X - 8 - bw;
    float by = clampf(y, 110, UI_H - 150) - bh * 0.5f;
    d2_skew_shadow(bx, by + 4, bw, bh, 10, 0, 10, rgba(0, 10, 30, 80));
    d2_skew_rect(bx, by, bw, bh, 10, NAVY);
    d2_skew_rect(left ? bx + bw - 14 : bx, by, 14, bh, 10, color_lerp(rgb(255, 196, 41), WHITE, pulse * 0.4f));
    text_font(FONT_DISPLAY);
    text_draw("WAVE", bx + bw * 0.5f - (left ? 6 : -6), by + bh * 0.5f, 30, ALIGN_CENTER, WHITE, NO_OUTLINE);
    text_font(FONT_UI);
    // arrow pointing the way everyone gets shoved
    float ax = left ? bx + bw + 12 : bx - 12, ay = by + bh * 0.5f, dirx = left ? 1 : -1;
    d2_tri(ax + dirx * 16, ay, ax, ay - 11, ax, ay + 11, with_alpha(WHITE, 0.6f + 0.4f * pulse));
}

// ---------------------------------------------------------------- panels

void bb_hud_round_box(int round, int target, bool sudden) {
    float x = 18, y = 18, w = 172, h = 40;
    d2_skew_shadow(x, y + 3, w, h, 10, 0, 10, rgba(0, 10, 30, 60));
    d2_skew_rect(x, y, w, h, 10, NAVY);
    d2_skew_rect(x, y, 8, h, 10, sudden ? rgb(230, 70, 62) : ACCENT);
    char buf[24];
    text_font(FONT_DISPLAY);
    if (bb.mode == MODE_LADDER) snprintf(buf, sizeof buf, "STAGE %d", bb.stage_idx + 1);
    else snprintf(buf, sizeof buf, "ROUND %d", round);
    text_draw(buf, x + 24, y + h * 0.5f, 28, ALIGN_LEFT, WHITE, NO_OUTLINE);
    text_font(FONT_UI);
    d2_rect(x + 4, y + h, w - 4, 22, PAPER);
    if (bb.mode == MODE_LADDER) snprintf(buf, sizeof buf, "%s", bb.stage ? bb.stage->name : "");
    else snprintf(buf, sizeof buf, "First to %d", target);
    text_draw(buf, x + 14, y + h + 11, 14, ALIGN_LEFT, INK, NO_OUTLINE);
}

// takes the clock's place: slams in oversized, then settles. never over the deck, the planks are already going
void bb_hud_sudden(float t) {
    float in = saturate(t / 0.12f), k = 1 + 0.45f * (1 - ease_out_cubic(saturate((t - 0.35f) / 0.35f)));
    float pulse = 0.5f + 0.5f * sinf(t * 8);
    float w = 250 * k, h = 42 * k, x = UI_W * 0.5f - w * 0.5f - 5, y = 18;
    d2_skew_shadow(x, y + 3, w, h, 10 * k, 0, 10, rgba(40, 0, 10, (u8)(70 * in)));
    d2_skew_rect(x, y, w, h, 10 * k, with_alpha(color_lerp(rgb(206, 44, 52), rgb(236, 72, 66), pulse), in));
    if (t < 0.5f) d2_skew_rect(x, y, w, h, 10 * k, with_alpha(WHITE, in * (1 - smoothstep(0.1f, 0.5f, t))));
    text_font(FONT_DISPLAY);
    text_draw("SUDDEN DEATH", UI_W * 0.5f, y + h * 0.5f + 1, 29 * k, ALIGN_CENTER, with_alpha(WHITE, in), NO_OUTLINE);
    text_font(FONT_UI);
}

void bb_hud_match_point(const char* name, float a) {
    if (a <= 0) return;
    char buf[32];
    snprintf(buf, sizeof buf, "Match point: %s", name);
    float w = text_width(buf, 20) + 52, h = 34, x = UI_W * 0.5f - w * 0.5f, y = UI_H * 0.42f + 66;
    d2_skew_shadow(x, y + 3, w, h, 8, 0, 10, rgba(0, 10, 30, (u8)(70 * a)));
    d2_skew_rect(x, y, w, h, 8, with_alpha(PAPER, a));
    d2_skew_rect(x, y, 7, h, 8, rgba(246, 186, 40, (u8)(255 * a)));
    text_draw(buf, UI_W * 0.5f + 4, y + h * 0.5f, 20, ALIGN_CENTER, with_alpha(INK, a), NO_OUTLINE);
}

// broadcast transition: three angled bars sweep across, the emblem and wordmark sit on the last one
void bb_hud_stinger(float cover) {
    if (cover <= 0) return;
    static const GXColor C[3] = {{248, 249, 251, 255}, {41, 182, 236, 255}, {30, 120, 200, 255}};
    float total = UI_W + 240;
    for (int k = 0; k < 3; k++) {
        float t = saturate((cover - k * 0.12f) / 0.76f);
        d2_skew_rect(-120, 0, total * ease_in_out(t), UI_H, 120, C[k]);
    }
    float a = saturate((cover - 0.7f) / 0.12f);
    if (a <= 0) return;
    bb_draw_icon(UI_W * 0.5f - 150, UI_H * 0.5f, 110 * (0.9f + 0.1f * a), 0);
    text_font(FONT_DISPLAY);
    text_draw("BUMPER BAY", UI_W * 0.5f - 76, UI_H * 0.5f - 6, 62, ALIGN_LEFT, with_alpha(WHITE, a), NO_OUTLINE);
    text_font(FONT_UI);
    d2_rect(UI_W * 0.5f - 74, UI_H * 0.5f + 32, 236, 4, with_alpha(WHITE, a * 0.85f));
}

void bb_hud_victory(int w, float t, int target) {
    float in = ease_out_cubic(saturate(t / 0.45f));
    float bw = 560, bh = 78;
    float x = UI_SAFE_X + 8 + 24 * (1 - in), y = UI_H - 170;
    if (in < 0.05f) return;
    d2_skew_shadow(x, y + 5, bw, bh, 16, 0, 16, rgba(0, 10, 30, 90));
    d2_skew_rect(x, y, bw, bh, 16, NAVY);
    d2_skew_rect(x, y, 14, bh, 16, PLAYER_COLORS[w]);
    d2_rect(x + 8, y + bh, bw - 24, 34, PAPER);
    char name[16], buf[40], sub[48];
    upper(name, sizeof name, bb.setup.peb[w].name);
    text_font(FONT_DISPLAY);
    if (bb.mode == MODE_LADDER) snprintf(buf, sizeof buf, "LADDER CLEARED");
    else snprintf(buf, sizeof buf, "%s WINS", name);
    text_draw(buf, x + 40, y + bh * 0.5f, 52, ALIGN_LEFT, WHITE, NO_OUTLINE);
    text_font(FONT_UI);
    if (bb.mode == MODE_LADDER) snprintf(sub, sizeof sub, "%s, all %d stages", bb.setup.peb[w].name, BB_STAGE_COUNT);
    else snprintf(sub, sizeof sub, "Bumper Bay champion");
    text_draw(sub, x + 40, y + bh + 17, 18, ALIGN_LEFT, INK, NO_OUTLINE);
    // round pips
    for (int k = 0; k < target && bb.mode != MODE_LADDER; k++) {
        float px = x + bw - 74 - k * 30, py = y + bh + 9;
        d2_skew_rect(px, py, 22, 16, 5, PLAYER_COLORS[w]);
    }
}

void bb_hud_result_card(const char* title, const char* sub, GXColor accent, float t) {
    float in = ease_out_cubic(saturate(t / 0.35f)), a = 1 - smoothstep(1.5f, 1.8f, t);
    if (a <= 0) return;
    // between the winner in the middle of the picture and the score chips
    float w = 480, h = 66;
    float x = UI_W * 0.5f - w * 0.5f, y = HUD_CHIPS_TOP - 14 - h - 30;
    float ww = w * in;
    d2_skew_shadow(x, y + 5, ww, h, 14, 0, 16, rgba(0, 10, 30, (u8)(90 * a)));
    d2_skew_rect(x, y, ww, h, 14, with_alpha(NAVY, a));
    d2_skew_rect(x, y, 12, h, 14, with_alpha(accent, a));
    if (in > 0.7f) {
        d2_rect(x + 8, y + h, ww - 22, 30, with_alpha(PAPER, a));
        text_font(FONT_DISPLAY);
        text_draw(title, x + w * 0.5f + 6, y + h * 0.5f + 1, 46, ALIGN_CENTER, with_alpha(WHITE, a), NO_OUTLINE);
        text_font(FONT_UI);
        if (sub) text_draw(sub, x + w * 0.5f, y + h + 15, 18, ALIGN_CENTER, with_alpha(INK, a), NO_OUTLINE);
    }
}

void bb_hud_hint(const char* line, float alpha, float y) {
    static const char* names[] = {"[A]", "[B]", "[1]", "[2]", "[+]", "[-]", "[HOME]", "[DPAD]", "[PTR]", "[SHAKE]", "[TILT]"};
    if (alpha <= 0.01f) return;
    int g = -1;
    const char* txt = line;
    for (int i = 0; i < ARRAY_LEN(names); i++)
        if (!strncmp(line, names[i], strlen(names[i]))) { g = i; txt = line + strlen(names[i]); break; }
    while (*txt == ' ') txt++;
    float tw = text_width(txt, 20) + (g >= 0 ? 34 : 0);
    float x = UI_W * 0.5f - tw * 0.5f - 16;
    d2_rect(x, y, tw + 32, 34, rgba(14, 22, 44, (u8)(190 * alpha)));
    d2_rect(x, y, 4, 34, with_alpha(ACCENT, alpha));
    if (g >= 0) d2_button_glyph(g, x + 30, y + 17, 24);
    text_draw(txt, x + 16 + (g >= 0 ? 34 : 0), y + 17, 20, ALIGN_LEFT, with_alpha(WHITE, alpha), NO_OUTLINE);
}

// ---------------------------------------------------------------- ladder

static void tube_icon(float cx, float cy, float r, GXColor c, float a) {
    d2_ring(cx, cy, r, r * 0.55f, 0, TAU_F, with_alpha(c, a));
    d2_ring(cx, cy, r * 1.25f, r * 0.14f, 0, TAU_F, with_alpha(rgb(36, 38, 44), a));
}

void bb_hud_ladder_bar(void) {
    float x = UI_W - 18 - 200, y = 18, w = 200, h = 40;
    d2_skew_shadow(x, y + 3, w, h, 10, 0, 10, rgba(0, 10, 30, 60));
    d2_skew_rect(x, y, w, h, 10, NAVY);
    text_font(FONT_DISPLAY);
    char buf[16];
    snprintf(buf, sizeof buf, "%d/%d", bb.cleared, BB_STAGE_COUNT);
    text_draw(buf, x + 16, y + h * 0.5f, 24, ALIGN_LEFT, WHITE, NO_OUTLINE);
    text_font(FONT_UI);
    int slots = bb.lives > 3 ? bb.lives : 3;
    for (int k = 0; k < slots; k++) tube_icon(x + w - 26 - k * 26, y + h * 0.5f, 7.5f, PLAYER_COLORS[0], k < bb.lives ? 1.0f : 0.22f);
}

void bb_hud_stage_card(float t) {
    if (!bb.stage) return;
    float in = ease_out_cubic(saturate(t / 0.4f)), out = smoothstep(2.6f, 3.0f, t);
    if (out >= 1) return;
    float w = 600, h = 228;
    float x = UI_W * 0.5f - w * 0.5f, y = UI_H * 0.5f - h * 0.5f - 20;
    float a = in * (1 - out);
    d2_shadow(x, y + 6, w, h, 6, 18, rgba(0, 10, 30, (u8)(90 * a)));
    d2_rect(x, y, w, h, with_alpha(PAPER, a));
    d2_skew_rect(x, y, w * in, 64, 0, NAVY);
    d2_rect(x, y + 64, w * in, 4, ACCENT);
    char buf[48];
    text_font(FONT_DISPLAY);
    snprintf(buf, sizeof buf, "STAGE %d", bb.stage_idx + 1);
    text_draw(buf, x + 24, y + 32, 30, ALIGN_LEFT, with_alpha(ACCENT, a), NO_OUTLINE);
    char name[32];
    upper(name, sizeof name, bb.stage->name);
    text_draw(name, x + 24 + text_width(buf, 30) + 18, y + 32, 36, ALIGN_LEFT, with_alpha(WHITE, a), NO_OUTLINE);
    text_font(FONT_UI);
    text_draw(bb.stage->brief, x + 24, y + 92, 20, ALIGN_LEFT, with_alpha(INK, a), NO_OUTLINE);
    // rivals: color chip, name and how they play
    for (int r = 0; r < bb.stage->rivals; r++) {
        int slot = r + 1;
        float rx = x + 24 + r * 188, ry = y + 156;
        d2_rect(rx, ry - 34, 176, 68, with_alpha(rgb(232, 236, 242), a));
        d2_rect(rx, ry - 34, 5, 68, with_alpha(PLAYER_COLORS[slot], a));
        if (in > 0.95f && out <= 0) peb_portrait(&bb.setup.peb[slot], FACE_DETERMINED, rx + 9, ry - 30, 60, 60, bb.time);
        rx += 62;
        text_draw(bb.setup.peb[slot].name, rx + 14, ry - 8, 20, ALIGN_LEFT, with_alpha(INK, a), NO_OUTLINE);
        static const char* lvl[3] = {"easy", "normal", "hard"};
        snprintf(buf, sizeof buf, "%s, %s", bb_pers_name(bb.pers[slot]), lvl[clampi(bb.skill[slot], 0, 2)]);
        text_draw(buf, rx + 14, ry + 14, 15, ALIGN_LEFT, with_alpha(rgb(100, 110, 130), a), NO_OUTLINE);
    }
}

// ---------------------------------------------------------------- menu emblem

// ring band between two ellipses, rotated: a tube seen in perspective
static void ell_band(float cx, float cy, float rx, float ry, float th, float rot, float a0, float a1, GXColor c) {
    const int N = 28;
    float cr = cosf(rot), sr = sinf(rot), k = ry / rx;
    for (int i = 0; i < N; i++) {
        float p0 = a0 + (a1 - a0) * i / N, p1 = a0 + (a1 - a0) * (i + 1) / N;
        float ro = rx + th * 0.5f, ri = rx - th * 0.5f;
        float xy[8] = {ri * cosf(p0), ri * k * sinf(p0), ro * cosf(p0), ro * k * sinf(p0),
                       ro * cosf(p1), ro * k * sinf(p1), ri * cosf(p1), ri * k * sinf(p1)};
        for (int q = 0; q < 4; q++) {
            float x = xy[q * 2], y = xy[q * 2 + 1];
            xy[q * 2] = cx + x * cr - y * sr;
            xy[q * 2 + 1] = cy + x * sr + y * cr;
        }
        d2_poly(xy, 4, c);
    }
}

static void emblem_tube(float cx, float cy, float rx, float rot, GXColor c, GXColor dark) {
    float ry = rx * 0.56f, th = rx * 0.5f;
    ell_band(cx + rx * 0.04f, cy + rx * 0.16f, rx, ry, th * 1.05f, rot, 0, TAU_F, rgba(0, 20, 50, 70));
    ell_band(cx, cy, rx, ry, th, rot, 0, TAU_F, c);
    ell_band(cx, cy + th * 0.18f, rx, ry, th * 0.55f, rot, 0.1f, PI_F - 0.1f, dark);
    ell_band(cx, cy, rx + th * 0.46f, ry + th * 0.26f, th * 0.16f, rot, 0, TAU_F, rgb(30, 32, 38));
    ell_band(cx, cy - th * 0.12f, rx * 0.98f, ry, th * 0.18f, rot, PI_F + 0.5f, PI_F + 1.6f, rgba(255, 255, 255, 150));
}

void bb_draw_icon(float cx, float cy, float size, float t) {
    float R = size * 0.5f, rr = R * 0.22f;
    float bob = sinf(t * 2.2f) * R * 0.015f;
    d2_shadow(cx - R, cy - R + 3, R * 2, R * 2, rr, 8, rgba(0, 10, 30, 80));
    d2_rrect_grad(cx - R, cy - R, R * 2, R * 2, rr, rgb(132, 214, 248), rgb(34, 140, 210));
    // water: deeper below a crisp horizon
    float hz = cy - R * 0.08f;
    d2_rrect_grad(cx - R, hz, R * 2, cy + R - hz, rr, rgb(26, 118, 196), rgb(12, 62, 128));
    d2_rect(cx - R, hz, R * 2, R * 0.12f, rgb(26, 118, 196));
    d2_rect(cx - R * 0.98f, hz, R * 1.96f, R * 0.025f, rgba(255, 255, 255, 120));
    // speed lines behind the dasher
    for (int k = 0; k < 3; k++) {
        float y = cy - R * 0.06f + k * R * 0.13f + bob;
        d2_line(cx - R * 0.95f, y + R * 0.1f, cx - R * (0.72f - k * 0.05f), y, R * 0.04f, rgba(255, 255, 255, 180 - k * 30));
    }
    emblem_tube(cx - R * 0.33f, cy + R * 0.1f + bob, R * 0.41f, -0.22f, PLAYER_COLORS[0], PLAYER_COLORS_DARK[0]);
    emblem_tube(cx + R * 0.38f, cy + R * 0.3f - bob, R * 0.41f, 0.18f, PLAYER_COLORS[1], PLAYER_COLORS_DARK[1]);
    // impact spray at the contact point
    float ix = cx + R * 0.04f, iy = cy + R * 0.08f;
    float pulse = 0.5f + 0.5f * sinf(t * 4.0f);
    for (int k = 0; k < 7; k++) {
        float a = -PI_F * 0.5f + (k - 3) * 0.3f;
        float r0 = R * 0.12f, r1 = R * (0.3f + 0.06f * pulse) * (k % 2 ? 0.8f : 1.0f);
        d2_line(ix + cosf(a) * r0, iy + sinf(a) * r0, ix + cosf(a) * r1, iy + sinf(a) * r1, R * 0.04f, rgba(255, 255, 255, 235));
    }
    for (int k = 0; k < 5; k++) {
        float a = -PI_F * 0.5f + (k - 2) * 0.55f, d = R * (0.4f + 0.04f * k);
        d2_circle(ix + cosf(a) * d, iy + sinf(a) * d * 0.8f, R * (0.035f - 0.004f * k), rgba(255, 255, 255, 220));
    }
    d2_rrect_outline(cx - R, cy - R, R * 2, R * 2, rr, R * 0.035f, rgba(255, 255, 255, 140));
}
