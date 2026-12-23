// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// beach bocce hud: the power meter, the shot card, a quiet distance readout, the measuring
// tape's numbers and the chalk slate between ends
#include "bocce.h"

#include "../../core/draw2d.h"
#include "../../core/hud.h"
#include "../../core/input.h"
#include "../../core/labels.h"

#include <stdio.h>

#define C_ACCENT rgb(41, 182, 236)
#define C_INK    rgb(28, 32, 44)
#define C_SUB    rgb(96, 104, 122)
#define C_SLATE  rgb(46, 52, 58)
#define C_CHALK  rgb(238, 234, 222)

#define TALLY_FADE_AT (TALLY_TIME - 0.35f)

static const char* const SHOT_NAME[SHOT_COUNT] = {"ROLL", "LOB", "DRIVE"};

void hud_reset(void) {}

static void panel(float x, float y, float w, float h, float a) {
    d2_shadow(x, y + 4, w, h, 5, 12, rgba(0, 12, 30, (u8)(70 * a)));
    d2_rrect(x, y, w, h, 5, rgba(250, 250, 248, (u8)(244 * a)));
}

static void fmt_cm(char* b, int n, float m, bool fine) {
    if (fine) snprintf(b, n, "%.1f cm", maxf(m, 0) * 100);
    else snprintf(b, n, "%d cm", (int)(maxf(m, 0) * 100 + 0.5f));
}

// ---------------------------------------------------------------- the meter

static void draw_meter(void) {
    Player* P = cur();
    bool live = G.phase == PH_AIM && (P->charging || P->swinging || P->human);
    if (!(G.phase == PH_AIM) && !(G.phase == PH_ROLL && G.pt < 0.9f)) return;
    float a = G.phase == PH_AIM ? 1 : 1 - smoothstep(0.5f, 0.9f, G.pt);
    if (!live && G.phase == PH_AIM && !P->human) a *= 0.85f;
    float w = 26, h = 200, pw = 76, x = UI_W - UI_SAFE_X - pw * 0.5f - w * 0.5f - 2, y = UI_H * 0.5f - h * 0.5f - 34;
    panel(x + w * 0.5f - pw * 0.5f, y - 34, pw, h + 62, a);
    text_font(FONT_DISPLAY);
    text_draw(P->swinging ? "SWING" : "POWER", x + w * 0.5f, y - 18, 15, ALIGN_CENTER, with_alpha(rgb(80, 88, 104), a), NO_OUTLINE);
    text_font(FONT_UI);
    d2_rrect(x, y, w, h, 4, with_alpha(rgb(226, 230, 236), a));
    float m = G.phase == PH_AIM ? P->needle : G.last_m;
    float fy = y + h * (1 - saturate(m));
    d2_rect_grad(x + 3, fy, w - 6, y + h - 3 - fy, with_alpha(color_lerp(PLAYER_COLORS[G.turn], WHITE, 0.2f), a),
                 with_alpha(PLAYER_COLORS_DARK[G.turn], a));
    // the mark: the release point that throws exactly what the ring asks for
    float my = y + h * (1 - G.mark), mw = PERFECT_WIN * h;
    d2_rect(x - 6, my - mw, w + 12, mw * 2, with_alpha(rgb(255, 214, 90), a * 0.9f));
    d2_rect(x - 8, my - 1, w + 16, 2, with_alpha(C_INK, a));
    d2_tri(x - 14, my - 6, x - 14, my + 6, x - 6, my, with_alpha(C_INK, a));
    d2_rect(x - 3, fy - 1.5f, w + 6, 3, with_alpha(WHITE, a));
    d2_rrect_outline(x, y, w, h, 4, 1.5f, with_alpha(rgb(150, 156, 168), a));
    if (G.perfect_t < 1.0f) {
        float k = 1 - G.perfect_t;
        text_font(FONT_DISPLAY);
        text_draw("PERFECT", x + w * 0.5f, y + h + 14, 16, ALIGN_CENTER, with_alpha(rgb(196, 132, 10), a * saturate(k * 2)), NO_OUTLINE);
        text_font(FONT_UI);
    }
}

// ---------------------------------------------------------------- the shot card

static void dots(float x, float y, float t, GXColor c) {
    for (int k = 0; k < 3; k++) {
        float u = 0.5f + 0.5f * sinf(t * 6 - k * 0.9f);
        d2_circle(x + k * 8, y, 2.2f + 0.8f * u, with_alpha(c, 0.35f + 0.6f * u));
    }
}

// a panel fades while the ring is set down behind it
static float step_back(float x, float y, float w, float h) {
    const Player* P = cur();
    float rx, ry;
    if (G.phase != PH_AIM || !gfx_project(cw(v3(P->aim.x, court_h(P->aim.x, P->aim.z), P->aim.z)), &rx, &ry)) return 1;
    return lerpf(0.45f, 1, smoothstep(0, 34, maxf(maxf(x - rx, rx - (x + w)), maxf(y - ry, ry - (y + h)))));
}

static void draw_shot_panel(void) {
    if (G.phase != PH_AIM && G.phase != PH_WALK) return;
    Player* P = cur();
    float a = G.phase == PH_AIM ? 1 : saturate(G.pt / 0.4f);
    bool cpu = !P->human || P->autop;
    // a human's card sits above the line of controls
    float x = UI_SAFE_X + 6, w = 246, h = cpu ? 112 : 88, y = HUD_CHIPS_TOP - h - (cpu ? 14 : 56);
    a *= step_back(x, y, w, h);
    panel(x, y, w, h, a);
    // who is throwing, in their colour
    d2_skew_rect(x, y, 128, 22, 6, with_alpha(PLAYER_COLORS_DARK[G.turn], a));
    text_font(FONT_DISPLAY);
    const char* nm = G.peb[G.turn].name[0] ? G.peb[G.turn].name : "Player";
    text_draw(nm, x + 10, y + 11, 15, ALIGN_LEFT, with_alpha(WHITE, a), NO_OUTLINE);
    text_font(FONT_UI);
    char sub[40];
    if (G.jack_turn) snprintf(sub, sizeof sub, "Jack");
    else if (G.deciding && G.end == G.ends - 1) snprintf(sub, sizeof sub, "Deciding ball");
    else snprintf(sub, sizeof sub, "Ball %d of %d", (G.ladder ? STAGES[G.stage].balls : G.balls_each) - P->left + 1,
                  G.ladder ? STAGES[G.stage].balls : G.balls_each);
    text_draw(sub, x + w - 10, y + 11, 13, ALIGN_RIGHT, with_alpha(C_SUB, a), NO_OUTLINE);
    text_font(FONT_DISPLAY);
    for (int k = 0; k < SHOT_COUNT; k++) {
        float bx = x + 10 + k * 64, by = y + 32, bw = 58, bh = 22;
        bool on = P->shot == k;
        bool locked = G.jack_turn && k != SHOT_ROLL;
        d2_rrect(bx, by, bw, bh, 4, with_alpha(on ? C_SLATE : rgb(232, 235, 240), a * (locked ? 0.4f : 1)));
        text_draw(SHOT_NAME[k], bx + bw * 0.5f, by + bh * 0.5f, 14, ALIGN_CENTER, with_alpha(on ? WHITE : rgb(110, 116, 130), a * (locked ? 0.5f : 1)),
                  NO_OUTLINE);
    }
    text_font(FONT_UI);
    if (a > 0.7f) d2_button_glyph(BTN_GLYPH_DPAD, x + w - 22, y + 43, 20);
    // curl: five ticks, the active one filled, an arrow for the bend
    float cy = y + 70, cx = x + 72;
    text_draw("CURL", x + 12, cy, 13, ALIGN_LEFT, with_alpha(C_SUB, a), NO_OUTLINE);
    float tw = P->swinging ? P->twist * 2 : 0;
    for (int k = -2; k <= 2; k++) {
        float tx = cx + (k + 2) * 18;
        bool on = P->curl == k;
        d2_circle(tx, cy, on ? 6 : 3.5f, with_alpha(on ? PLAYER_COLORS_DARK[G.turn] : rgb(190, 196, 206), a));
    }
    if (tw != 0) d2_circle(cx + (clampf(P->curl + tw, -2, 2) + 2) * 18, cy, 4, with_alpha(C_ACCENT, a));
    if (P->curl != 0) {
        float tx = cx + (P->curl + 2) * 18 + (P->curl > 0 ? 12 : -12);
        float s = P->curl > 0 ? 1.0f : -1.0f;
        d2_tri(tx, cy - 4, tx, cy + 4, tx + s * 6, cy, with_alpha(PLAYER_COLORS_DARK[G.turn], a));
    }
    text_draw(P->curl == 0 ? "Straight" : P->curl < 0 ? "Bends left" : "Bends right", x + w - 12, cy, 12, ALIGN_RIGHT, with_alpha(C_SUB, a), NO_OUTLINE);
    if (cpu) {
        // the cpu's thinking, out loud
        d2_rect(x + 10, y + 86, w - 20, 1, with_alpha(rgb(226, 230, 236), a));
        char line[64];
        snprintf(line, sizeof line, "%s", STYLE_NAME[P->style]);
        text_draw(line, x + 12, y + 100, 12, ALIGN_LEFT, with_alpha(PLAYER_COLORS_DARK[G.turn], a), NO_OUTLINE);
        const char* it = ai_intent(G.turn);
        float lx = x + 14 + text_width(line, 12) + 8;
        if (ai_thinking(G.turn)) {
            dots(lx + 2, y + 100, G.time, C_SUB);
            if (it[0]) text_draw(it, lx + 28, y + 100, 12, ALIGN_LEFT, with_alpha(C_SUB, a * 0.8f), NO_OUTLINE);
        } else if (it[0] && G.phase == PH_AIM) {
            text_draw(it, lx, y + 100, 12, ALIGN_LEFT, with_alpha(C_INK, a), NO_OUTLINE);
        }
    }
}

// ---------------------------------------------------------------- top-left: the end and the point

static void draw_status(void) {
    if (G.phase == PH_INTRO || G.phase == PH_FINISH || G.phase == PH_TALLY) return;
    // the stage's own card says the same while it is up
    if (G.phase == PH_BRIEF && G.pt < 2.3f) return;
    float x = UI_SAFE_X + 6, y = UI_SAFE_Y + 6, w = 250, h = 54;
    if (G.ladder) {
        const Stage* S = &STAGES[G.stage];
        h = 58;
        text_font(FONT_UI);
        // the brief sets the card's width, never past the meter on the right
        float bs = 13, maxw = UI_W - 2 * UI_SAFE_X - 120;
        while (bs > 10 && text_width(S->brief, bs) + 24 > maxw) bs -= 0.5f;
        text_font(FONT_DISPLAY);
        w = maxf(text_width(S->name, 15) + 132, 0);
        text_font(FONT_UI);
        w = minf(maxf(w, text_width(S->brief, bs) + 24), maxw);
        panel(x, y, w, h, 1);
        d2_skew_rect(x, y, 108, 22, 6, C_SLATE);
        text_font(FONT_DISPLAY);
        char b[48];
        snprintf(b, sizeof b, "STAGE %d / %d", G.stage + 1, N_STAGES);
        text_draw(b, x + 52, y + 11, 15, ALIGN_CENTER, C_CHALK, NO_OUTLINE);
        text_draw(S->name, x + 118, y + 11, 15, ALIGN_LEFT, C_INK, NO_OUTLINE);
        text_font(FONT_UI);
        text_draw(S->brief, x + 12, y + 38, bs, ALIGN_LEFT, C_SUB, NO_OUTLINE);
        return;
    }
    panel(x, y, w, h, 1);
    d2_skew_rect(x, y, 96, 22, 6, C_SLATE);
    text_font(FONT_DISPLAY);
    char b[48];
    if (G.deciding && G.end == G.ends - 1) snprintf(b, sizeof b, "DECIDER");
    else snprintf(b, sizeof b, "END %d / %d", G.end + 1, G.ends);
    text_draw(b, x + 46, y + 11, 15, ALIGN_CENTER, C_CHALK, NO_OUTLINE);
    text_font(FONT_UI);
    // balls left for everyone: little resin dots in their colours
    float bx = x + 108;
    for (int i = 0; i < G.n; i++) {
        for (int k = 0; k < G.pl[i].left; k++) {
            d2_circle(bx + k * 9, y + 11, 3.6f, color_scale(PLAYER_COLORS[i], 0.9f));
        }
        bx += maxf(1, G.pl[i].left) * 9 + 8;
    }
    // the point is only settled once the balls are: a throw on its way changes nothing yet
    int pts = G.hold_pts, h_ = G.holder;
    if (G.jack_turn) {
        text_draw("Jack to be thrown", x + 12, y + 38, 14, ALIGN_LEFT, C_SUB, NO_OUTLINE);
    } else if (h_ < 0) {
        text_draw("Nobody holds the point", x + 12, y + 38, 14, ALIGN_LEFT, C_SUB, NO_OUTLINE);
    } else {
        d2_circle(x + 18, y + 38, 6, PLAYER_COLORS[h_]);
        snprintf(b, sizeof b, "%s holds %d %s", G.peb[h_].name, pts, pts == 1 ? "point" : "points");
        text_draw(b, x + 30, y + 38, 14, ALIGN_LEFT, C_INK, NO_OUTLINE);
    }
}

// ---------------------------------------------------------------- distances in the world

static void tag(int id, int ball, const char* t, int prio, float alpha) {
    const Ball* b = &g_ph.ball[ball];
    float x, y;
    if (!gfx_project(cw(v3_add(b->p, v3(0, b->r + 0.04f, 0))), &x, &y)) return;
    // never over the chips or the status card
    if (y > HUD_CHIPS_TOP - 16 || (y < UI_SAFE_Y + 96 && x < UI_SAFE_X + 300) || y < UI_SAFE_Y + 30 || x < UI_SAFE_X + 30 || x > UI_W - UI_SAFE_X - 30) return;
    int o = b->owner < 0 ? 0 : b->owner & 3;
    labels_add(id, x, y - 4, t, PLAYER_COLORS_DARK[o], WHITE, prio, alpha);
}

static void draw_readouts(void) {
    if (G.jack_turn || !g_ph.ball[0].live) return;
    labels_begin();
    text_font(FONT_UI);
    char t[24];
    if (G.phase == PH_MEASURE || (G.phase == PH_LOOK && G.tape_a > 0)) {
        // the tape reads to the millimeter
        int ids[2] = {G.tape_a, G.tape_b};
        for (int k = 0; k < 2; k++) {
            if (ids[k] <= 0 || !g_ph.ball[ids[k]].live) continue;
            float uk = saturate((G.pt - 0.6f - k * 0.55f) / 0.3f);
            fmt_cm(t, sizeof t, ball_dist(&g_ph, ids[k]), true);
            tag(100 + ids[k], ids[k], t, 3 - k, uk * (G.phase == PH_MEASURE ? 1 : 0));
        }
    } else if (G.phase == PH_LOOK && G.thrown > 0 && g_ph.ball[G.thrown].live && g_ph.ball[G.thrown].state == BS_REST && !g_ph.ball[G.thrown].out) {
        fmt_cm(t, sizeof t, ball_dist(&g_ph, G.thrown), false);
        tag(100 + G.thrown, G.thrown, t, 3, saturate(G.pt / 0.25f));
    } else if (G.phase == PH_AIM || G.phase == PH_TALLY) {
        // the ball that holds the point, quietly
        int h = holder_of(&g_ph, NULL, NULL);
        if (h >= 0) {
            int bi = -1;
            float bd = 99;
            for (int i = 1; i < g_ph.nball; i++) {
                const Ball* b = &g_ph.ball[i];
                if (b->live && !b->out && b->owner == h && ball_dist(&g_ph, i) < bd) bd = ball_dist(&g_ph, i), bi = i;
            }
            if (bi > 0 && G.phase == PH_AIM) {
                fmt_cm(t, sizeof t, bd, false);
                tag(100 + bi, bi, t, 2, 0.8f);
            }
        }
    }
    labels_draw();
}

// ---------------------------------------------------------------- the chalk slate

static void chalk_stroke(float x0, float y0, float x1, float y1, u32 seed, float a) {
    float j = ((seed * 2654435761u) >> 24) / 255.0f - 0.5f;
    d2_line(x0 + j, y0, x1 - j, y1, 2.4f, rgba(238, 234, 222, (u8)(225 * a)));
    d2_line(x0 + j + 0.8f, y0 + 1, x1 - j + 0.8f, y1 + 1, 1.0f, rgba(238, 234, 222, (u8)(90 * a)));
}

// one upright a point, centered under the end's number (four balls each, so never a full gate)
static void tally(float cx, float y, int n, u32 seed, float a) {
    for (int k = 0; k < n; k++) {
        float x = cx + (k - (n - 1) * 0.5f) * 6;
        chalk_stroke(x - 0.5f, y - 9, x + 0.5f, y + 9, seed + k, a);
    }
}

static void draw_slate(float a) {
    if (a <= 0.01f) return;
    int n = G.n;
    // it always ends at 234, just above the balls the camera is looking at
    float row = n > 3 ? 28 : n > 2 ? 34 : 40, w = 470, h = 92 + n * row, x = UI_W * 0.5f - w * 0.5f, y = 234 - h;
    d2_shadow(x, y + 6, w, h, 8, 18, rgba(0, 10, 20, (u8)(110 * a)));
    // a pale driftwood frame around dark slate
    d2_rrect_grad(x, y, w, h, 7, with_alpha(rgb(214, 194, 158), a), with_alpha(rgb(176, 150, 112), a));
    d2_rrect_grad(x + 9, y + 9, w - 18, h - 18, 4, with_alpha(rgb(58, 66, 68), a), with_alpha(rgb(40, 46, 48), a));
    // chalk dust where old games were wiped
    for (int k = 0; k < 6; k++) {
        float u = ((k * 97) % 100) / 100.0f, v = ((k * 61 + 17) % 100) / 100.0f;
        d2_circle(x + 30 + u * (w - 60), y + 26 + v * (h - 52), 18 + (k % 3) * 10, rgba(230, 230, 224, (u8)(10 * a)));
    }
    text_font(FONT_DISPLAY);
    char b[40];
    int last = G.phase == PH_FINISH ? G.ends - 1 : G.end;
    if (G.phase == PH_FINISH) snprintf(b, sizeof b, "FINAL");
    else if (G.deciding && G.end == G.ends - 1) snprintf(b, sizeof b, "DECIDING END");
    else snprintf(b, sizeof b, "END %d", G.end + 1);
    text_draw(b, x + 26, y + 32, 24, ALIGN_LEFT, with_alpha(C_CHALK, a), NO_OUTLINE);
    if (G.phase == PH_TALLY) {
        if (G.end_winner >= 0) snprintf(b, sizeof b, "+%d  %s", G.end_points, G.peb[G.end_winner].name);
        else snprintf(b, sizeof b, G.end_void ? "Dead end" : "No score");
        text_draw(b, x + w - 26, y + 32, 22, ALIGN_RIGHT, with_alpha(G.end_winner >= 0 ? color_lerp(PLAYER_COLORS[G.end_winner], WHITE, 0.45f) : C_CHALK, a),
                  NO_OUTLINE);
    }
    d2_line(x + 22, y + 52, x + w - 22, y + 52, 1.5f, rgba(238, 234, 222, (u8)(120 * a)));
    for (int e = 0; e <= last && e < 8; e++) {
        snprintf(b, sizeof b, "%d", e + 1);
        text_draw(b, x + 196 + e * 46, y + 66, 13, ALIGN_CENTER, with_alpha(rgb(190, 196, 190), a), NO_OUTLINE);
    }
    text_draw("TOTAL", x + w - 40, y + 66, 13, ALIGN_CENTER, with_alpha(rgb(190, 196, 190), a), NO_OUTLINE);
    for (int i = 0; i < n; i++) {
        float ry = y + 78 + (i + 0.5f) * row;
        d2_circle(x + 34, ry, 7, with_alpha(PLAYER_COLORS[i], a));
        text_font(FONT_UI);
        text_draw(G.peb[i].name, x + 50, ry, text_fit(G.peb[i].name, 17, 128), ALIGN_LEFT, with_alpha(C_CHALK, a), NO_OUTLINE);
        for (int e = 0; e <= last && e < 8; e++) {
            int p = G.hist[i][e];
            if (p > 0) tally(x + 196 + e * 46, ry, p, (u32)(i * 31 + e * 7), a);
            else if (p == 0) d2_line(x + 190 + e * 46, ry, x + 202 + e * 46, ry, 1.6f, rgba(238, 234, 222, (u8)(80 * a)));
        }
        text_font(FONT_DISPLAY);
        snprintf(b, sizeof b, "%d", G.pl[i].score);
        text_draw(b, x + w - 40, ry, 26, ALIGN_CENTER, with_alpha(C_CHALK, a), NO_OUTLINE);
        if (i < n - 1) d2_line(x + 24, ry + row * 0.5f, x + w - 24, ry + row * 0.5f, 1, rgba(238, 234, 222, (u8)(40 * a)));
    }
    text_font(FONT_UI);
}

// ---------------------------------------------------------------- the ladder's cards

static void draw_brief(void) {
    if (G.phase != PH_BRIEF) return;
    const Stage* S = &STAGES[G.stage];
    float a = saturate(G.pt / 0.3f) * (1 - smoothstep(2.2f, 2.6f, G.pt));
    float w = 440, h = 118, x = UI_W * 0.5f - w * 0.5f, y = 86;
    panel(x, y, w, h, a);
    d2_skew_rect(x, y, 150, 28, 8, with_alpha(C_SLATE, a));
    text_font(FONT_DISPLAY);
    char b[48];
    snprintf(b, sizeof b, "STAGE %d", G.stage + 1);
    text_draw(b, x + 70, y + 14, 19, ALIGN_CENTER, with_alpha(C_CHALK, a), NO_OUTLINE);
    text_draw(S->name, x + w * 0.5f, y + 54, 32, ALIGN_CENTER, with_alpha(C_INK, a), NO_OUTLINE);
    text_font(FONT_UI);
    text_draw(S->brief, x + w * 0.5f, y + 86, 15, ALIGN_CENTER, with_alpha(C_SUB, a), NO_OUTLINE);
    snprintf(b, sizeof b, "%d %s", S->balls, S->balls == 1 ? "ball" : "balls");
    text_draw(b, x + w * 0.5f, y + 106, 13, ALIGN_CENTER, with_alpha(rgb(140, 146, 160), a), NO_OUTLINE);
}

static void draw_stage_result(void) {
    if (G.phase != PH_STAGE) return;
    hud_banner(G.stage_ok ? "CLEARED" : "MISSED", G.pt, G.stage_ok ? rgb(46, 140, 96) : rgb(160, 70, 60));
}

static void draw_ladder_final(float a) {
    if (a <= 0.01f) return;
    float w = 360, h = 132, x = UI_W - UI_SAFE_X - 10 - w, y = 84;
    panel(x, y, w, h, a);
    d2_skew_rect(x, y, 150, 28, 8, with_alpha(C_SLATE, a));
    text_font(FONT_DISPLAY);
    text_draw("THE LADDER", x + 70, y + 14, 19, ALIGN_CENTER, with_alpha(C_CHALK, a), NO_OUTLINE);
    char b[32];
    snprintf(b, sizeof b, "%d of %d", G.cleared, N_STAGES);
    text_draw(b, x + w * 0.5f, y + 70, 44, ALIGN_CENTER, with_alpha(C_INK, a), NO_OUTLINE);
    text_font(FONT_UI);
    text_draw(G.cleared >= N_STAGES ? "Every trick shot on the beach" : "stages cleared", x + w * 0.5f, y + 108, 15, ALIGN_CENTER, with_alpha(C_SUB, a),
              NO_OUTLINE);
}

// ---------------------------------------------------------------- all of it

void hud_draw_all(void) {
    d2_begin();
    draw_readouts();
    draw_status();
    draw_shot_panel();
    draw_meter();
    // chips along the bottom: points, and a crown for the leader
    char lab[MAX_PLAYERS][16];
    const char* labels[MAX_PLAYERS] = {0};
    int top = 0, lead = 0;
    for (int i = 0; i < G.n; i++) top = G.pl[i].score > top ? G.pl[i].score : top;
    for (int i = 0; i < G.n; i++) {
        if (G.ladder) snprintf(lab[i], sizeof lab[i], i == 0 ? "%d cleared" : "Champion", G.cleared);
        else snprintf(lab[i], sizeof lab[i], "%d", G.pl[i].score);
        labels[i] = lab[i];
        if (top > 0 && G.pl[i].score == top) lead |= 1 << i;
    }
    hud_scores(&G.set, labels, G.ladder ? 0 : lead);
    // end banners
    if (G.phase == PH_INTRO) hud_banner(G.ladder ? "THE LADDER" : "END 1", G.pt - 0.6f, rgb(46, 112, 140));
    else if (G.banner_t < 1.2f) {
        char t[16];
        snprintf(t, sizeof t, "END %d", (G.end + 1) % 10);
        const char* s = G.deciding && G.end == G.ends - 1 ? "DECIDING END" : G.end == G.ends - 1 ? "LAST END" : t;
        // a shorter hold than the shared banner's, over the walk to the line
        hud_banner(s, G.banner_t < 0.72f ? G.banner_t : G.banner_t + 1.0f, rgb(46, 112, 140));
    }
    draw_brief();
    draw_stage_result();
    if (G.phase == PH_TALLY) draw_slate(saturate((G.pt - 0.2f) / 0.35f) * (1 - smoothstep(TALLY_FADE_AT, TALLY_FADE_AT + 0.3f, G.pt)));
    if (G.phase == PH_FINISH) {
        // a match's totals were on the last slate: the finish is the banner, then the picture
        if (G.ladder) draw_ladder_final(saturate((G.pt - 1.6f) / 0.3f));
        if (G.pt < 2.0f) hud_banner(G.ladder ? (G.cleared >= N_STAGES ? "LADDER CLEAR" : "LADDER OVER") : "FINISH", G.pt, rgb(214, 150, 88));
    }
    if (G.phase == PH_AIM && cur()->human && !cur()->autop) {
        const char* h = cur()->charging   ? "Release [A] on the mark"
                        : cur()->swinging ? "Swing through, let go of [B]"
                        : G.jack_turn     ? "[PTR] Place the jack   [A] Hold to throw   [1] View"
                                          : "[PTR] Ring   [A] Hold to throw   [DPAD] Shot, curl   [1] View";
        float w = hud_glyph_text_width(h, 18) + 44;
        hud_hint(h, saturate(G.pt / 0.3f) * step_back(UI_W * 0.5f - w * 0.5f, HUD_CHIPS_TOP - 44, w, 34));
    }
    if (G.phase == PH_ROLL && G.pt > 0.4f && !G.ff) {
        bool any = false;
        for (int i = 0; i < G.n; i++) any = any || (G.pl[i].human && !G.pl[i].autop);
        if (any) hud_hint("[A] Skip", saturate((G.pt - 0.4f) / 0.3f) * 0.8f);
    }
    if (G.msg_t < 2.4f && G.msg[0]) {
        float a = saturate(G.msg_t / 0.2f) * (1 - smoothstep(2.0f, 2.4f, G.msg_t));
        text_font(FONT_UI);
        float w = text_width(G.msg, 17) + 48, x = UI_W * 0.5f - w * 0.5f, y = UI_SAFE_Y + 76;
        d2_skew_rect(x, y, w, 32, 8, rgba(18, 24, 40, (u8)(215 * a)));
        d2_skew_rect(x - 2, y, 6, 32, 8, with_alpha(C_ACCENT, a));
        text_draw(G.msg, x + w * 0.5f + 3, y + 16, 17, ALIGN_CENTER, with_alpha(WHITE, a), NO_OUTLINE);
    }
    // the pointer, only while there is something to point at
    Player* P = cur();
    if (G.phase == PH_AIM && P->human && !P->autop) d2_pointer(g_pad[P->pad].px, g_pad[P->pad].py, G.turn, P->charging ? 1.0f : 0.0f, 0.9f);
    else if (G.phase == PH_AIM) {
        // a cpu's hand is shown too: watching it weigh the options is half the drama
        float px, py;
        ai_pointer(G.turn, &px, &py);
        d2_pointer(px, py, G.turn, P->charging ? 1.0f : 0.0f, 0.7f * saturate(G.pt / 0.3f));
    }
    text_font(FONT_UI);
}
