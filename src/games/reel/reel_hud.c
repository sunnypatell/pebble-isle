// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// the hud: a broadcast-style scorebug, a gauge over each angler (power while loading, line
// tension in a fight), catch cards with the fish's name, length and weight, and the requests
#include "reel.h"
#include "../../core/draw2d.h"
#include "../../core/hud.h"
#include "../../core/input.h"
#include "../../core/labels.h"
#include "../../core/test.h"

#include <stdio.h>

int reel_ann(const char** text, GXColor* col, float* t);
int reel_filled(void);
int reel_leader(void);
int reel_tries(void);
bool reel_first_intro(void);
bool reel_front_view(void);

#define C_PANEL  rgba(252, 252, 250, 240)
#define C_PANEL2 rgba(236, 239, 243, 240)
#define C_SOFT   rgb(96, 104, 120)
#define C_DARK   rgba(18, 24, 40, 220)

// names shrink to fit their plate
static void draw_fit(const char* s, float x, float y, float size, float w, int align, GXColor c) {
    float tw = text_width(s, size);
    text_draw(s, x, y, tw > w ? size * w / tw : size, align, c, NO_OUTLINE);
}

// a sentence broken at its spaces over up to three lines; returns how many it took
static int draw_wrapped(const char* s, float x, float y, float size, float w, float step, GXColor c, bool draw) {
    int lines = 0;
    while (*s && lines < 3) {
        char out[96];
        int cut = 0;
        for (int n = 0; n < (int)sizeof out - 1; n++) {
            out[n] = s[n];
            if (s[n] && s[n] != ' ') continue;
            out[n] = 0;
            if (cut && lines < 2 && text_width(out, size) > w) break;
            cut = n;
            if (!s[n]) break;
            out[n] = ' ';
        }
        if (!cut) break;
        out[cut] = 0;
        if (draw) text_draw(out, x, y + lines * step, size, ALIGN_LEFT, c, NO_OUTLINE);
        lines++;
        s += cut;
        while (*s == ' ') s++;
    }
    return lines;
}

static void fmt_pts(char* out, int n, int pts) {
    if (pts >= 1000) snprintf(out, n, "%d,%03d", pts / 1000, pts % 1000);
    else snprintf(out, n, "%d", pts);
}

static void fmt_weight(char* out, int n, float grams, int decimals) {
    if (grams >= 999.5f) snprintf(out, n, "%.*f kg", decimals, grams * 0.001f);
    else snprintf(out, n, "%d g", (int)(grams + 0.5f));
}

static float safe_x(float x, float w) { return clampf(x, UI_SAFE_X, UI_W - UI_SAFE_X - w); }

// ---------------------------------------------------------------- scorebug

static void draw_scorebug(void) {
    int n = g_nang;
    int nl = (n + 1) / 2, nr = n - nl;
    float gap = 8, y0 = UI_SAFE_Y, inner = 74;
    int lead = reel_leader();
    float avail = UI_W * 0.5f - inner - UI_SAFE_X;
    // two plates a side only fit in a row on a wide screen; on 4:3 they stack
    bool stack = nl > 1 && (avail - gap) / 2 < 140.0f;
    for (int s = 0; s < n; s++) {
        Angler* A = &g_ang[s];
        bool left = s < nl;
        int k = left ? s : s - nl, cnt = left ? nl : nr;
        float w, h, x, y;
        if (stack) {
            w = minf(210.0f, avail);
            h = 30;
            x = left ? UI_W * 0.5f - inner - w : UI_W * 0.5f + inner;
            y = y0 + k * (h + 4);
        } else {
            w = minf(cnt == 1 ? 210.0f : 168.0f, (avail - gap * (cnt - 1)) / cnt);
            h = 44;
            x = left ? UI_W * 0.5f - inner - (cnt - k) * w - (cnt - 1 - k) * gap : UI_W * 0.5f + inner + k * (w + gap);
            y = y0;
        }
        d2_skew_shadow(x, y + 3, w, h, 10, 0, 10, rgba(0, 12, 30, 60));
        d2_skew_rect_grad(x, y, w, h, 10, C_PANEL, C_PANEL2);
        d2_skew_rect(left ? x : x + w - 8, y, 8, h, 10, PLAYER_COLORS[s]);
        text_font(FONT_UI);
        float ts = stack ? 13 : w < 150 ? 13 : 15;
        // the text leans with the plate, so its lower line starts a little further in or out
        float tx = left ? x + 20 : x + w - 14;
        draw_fit(peb_of(s)->name, tx, stack ? y + h * 0.5f : y + h * 0.34f, ts, w - 84, left ? ALIGN_LEFT : ALIGN_RIGHT, rgb(50, 56, 72));
        if (!stack) {
            char sub[32], wt[16];
            fmt_weight(wt, sizeof wt, A->kg * 1000, 1);
            if (A->catches == 0) snprintf(sub, sizeof sub, A->human ? "P%d" : "CPU", s + 1);
            else if (g_variant == VAR_TROPHY) snprintf(sub, sizeof sub, "Best: %d cm", (A->best_len10 + 5) / 10);
            else snprintf(sub, sizeof sub, "%d fish \xb7 %s", A->catches, wt);
            draw_fit(sub, tx - 3.5f, y + h * 0.71f, 11, w - 80, left ? ALIGN_LEFT : ALIGN_RIGHT, C_SOFT);
        }
        text_font(FONT_DISPLAY);
        char sc[12];
        fmt_pts(sc, sizeof sc, g_variant == VAR_TROPHY ? A->best_pts : A->score);
        float px = left ? x + w - 30 : x + 38;
        text_draw(sc, px, y + h * 0.5f + 1, stack ? 20 : sc[3] ? 24 : 28, ALIGN_CENTER, C_INK, NO_OUTLINE);
        text_font(FONT_UI);
        if (lead == s) d2_skew_rect(left ? x + w - 54 : x + 14, y + h - 4, 46, 3, 2, rgb(232, 176, 60));
    }
}

// the request being read out: a card in the middle while the next one sets up
static void draw_request_card(void) {
    bool first = reel_first_intro();
    float t = first ? g_pt - 0.2f : g_pt;
    float end = first ? 4.4f : 2.2f;
    float a = saturate(t / 0.25f) * (1 - smoothstep(end - 0.35f, end, g_pt));
    if (a <= 0 || reel_front_view()) return;
    const Request* R = &REQUESTS[g_stage];
    float w = minf(440, UI_W - UI_SAFE_X * 2), x = UI_W * 0.5f - w * 0.5f;
    int lines = draw_wrapped(R->text, 0, 0, 14, w - 40, 18, WHITE, false);
    float h = 78 + lines * 18, y = first ? UI_H - UI_SAFE_Y - h - 46 : UI_H * 0.5f - h * 0.5f + 40;
    float e = ease_out_cubic(saturate(t / 0.3f));
    y += (1 - e) * 14;
    d2_shadow(x, y + 4, w, h, 6, 14, rgba(0, 12, 30, (u8)(80 * a)));
    d2_rrect(x, y, w, h, 6, rgba(252, 252, 250, (u8)(244 * a)));
    d2_skew_rect(x - 4, y + 12, 150, 24, 6, with_alpha(C_ACCENT, a));
    char t1[32];
    snprintf(t1, sizeof t1, "REQUEST %d OF %d", g_stage + 1, N_REQUESTS);
    text_font(FONT_UI);
    text_draw(t1, x + 12, y + 24, 11, ALIGN_LEFT, with_alpha(WHITE, a), NO_OUTLINE);
    text_font(FONT_DISPLAY);
    text_draw(R->name, x + 20, y + 54, 26, ALIGN_LEFT, with_alpha(C_INK, a), NO_OUTLINE);
    text_font(FONT_UI);
    draw_wrapped(R->text, x + 20, y + 79, 14, w - 40, 18, with_alpha(rgb(70, 76, 92), a), true);
    char tm[16];
    snprintf(tm, sizeof tm, "%d seconds", (int)R->time);
    text_font(FONT_DISPLAY);
    text_draw(tm, x + w - 18, y + 24, 16, ALIGN_RIGHT, with_alpha(C_SOFT, a), NO_OUTLINE);
    text_font(FONT_UI);
}

static void draw_request_panel(void) {
    const Request* R = &REQUESTS[g_stage];
    float w = minf(330, UI_W * 0.5f - 90 - UI_SAFE_X), x = UI_SAFE_X, y = UI_SAFE_Y;
    int lines = draw_wrapped(R->text, 0, 0, 11, w - 36, 13, WHITE, false);
    float h = 49 + lines * 13;
    d2_skew_shadow(x, y + 3, w, h, 8, 0, 10, rgba(0, 12, 30, 60));
    d2_skew_rect_grad(x, y, w, h, 8, C_PANEL, C_PANEL2);
    d2_skew_rect(x, y, 8, h, 8, C_ACCENT);
    char t[48];
    snprintf(t, sizeof t, "REQUEST %d OF %d", g_stage + 1, N_REQUESTS);
    text_font(FONT_UI);
    text_draw(t, x + 20, y + 13, 10, ALIGN_LEFT, C_SOFT, NO_OUTLINE);
    text_font(FONT_DISPLAY);
    text_draw(R->name, x + 20, y + 30, 19, ALIGN_LEFT, C_INK, NO_OUTLINE);
    text_font(FONT_UI);
    draw_wrapped(R->text, x + 20, y + 49, 11, w - 36, 13, rgb(70, 76, 92), true);
    // tries left: small spools of line under the title
    for (int k = 0; k < LADDER_TRIES; k++) {
        float cx = x + w - 18 - (LADDER_TRIES - 1 - k) * 12, cy = y + 13;
        bool on = k < reel_tries();
        d2_ring(cx, cy, 3.5f, 1.6f, 0, TAU_F, on ? rgb(214, 104, 46) : rgba(40, 50, 70, 50));
        if (on) d2_circle(cx, cy, 1.6f, rgb(214, 104, 46));
    }
    // progress pips on the right
    int cnt = R->count;
    for (int k = 0; k < cnt && cnt <= 6; k++) {
        float cx = x + w - 18 - (cnt - 1 - k) * 15, cy = y + 30;
        bool on = k < g_req_progress;
        d2_circle(cx, cy, 6, on ? C_ACCENT : rgba(40, 50, 70, 50));
        if (on) d2_circle(cx, cy, 2.5f, WHITE);
    }
}

// ---------------------------------------------------------------- per angler widgets

static bool head_xy(int i, float* x, float* y) {
    Angler* A = &g_ang[i];
    float h = peb_height(peb_of(i)) * PEB_SCALE;
    return gfx_project(v3(A->at.x, DECK_Y + h + 0.45f, A->at.z), x, y);
}

static void gauge_arc(float cx, float cy, float r, float th, float v0, float v1, GXColor c) {
    // the gauge sweeps across the top from left (-90 deg) to right (+90 deg)
    float a0 = -PI_F * 0.5f + v0 * PI_F, a1 = -PI_F * 0.5f + v1 * PI_F;
    if (a1 > a0) d2_ring(cx, cy, r, th, a0, a1, c);
}

static void draw_power(int i, float cx, float cy, float a) {
    Angler* A = &g_ang[i];
    float r = 22;
    d2_circle(cx, cy, r + 7, rgba(14, 20, 34, (u8)(150 * a)));
    gauge_arc(cx, cy, r, 6, 0, 1, rgba(255, 255, 255, (u8)(40 * a)));
    GXColor pc = color_lerp(rgb(120, 210, 255), rgb(255, 196, 80), A->power);
    gauge_arc(cx, cy, r, 6, 0, A->power, with_alpha(pc, a));
    // the tick where this aim wants the release
    V3 o = v3(A->at.x, 0, RAIL_Z);
    float d = v3_dist_xz(A->aim, o);
    float ideal = saturate((d - CAST_MIN) / (CAST_MAX - CAST_MIN));
    float ang = -PI_F * 0.5f + ideal * PI_F;
    float sx = sinf(ang), sy = -cosf(ang);
    d2_line(cx + sx * (r - 7), cy + sy * (r - 7), cx + sx * (r + 6), cy + sy * (r + 6), 2.5f, with_alpha(WHITE, a));
    text_font(FONT_DISPLAY);
    char pw[8];
    snprintf(pw, sizeof pw, "%d", (int)(A->power * 100));
    text_draw(pw, cx, cy - 2, 13, ALIGN_CENTER, with_alpha(WHITE, a), NO_OUTLINE);
    text_font(FONT_UI);
}

static void draw_tension(int i, float cx, float cy, float a) {
    Angler* A = &g_ang[i];
    Fish* f = A->fish >= 0 ? &g_fish[A->fish] : NULL;
    // the players' own gauges are full size; a cpu's only shows how its fight goes, out of the way
    float sc = A->human && !A->autop ? 1.0f : 0.6f;
    float r = 26 * sc, th = 8 * sc;
    if (sc < 1) a *= 0.8f, cy += 14;
    d2_circle(cx, cy - 2, r + 9 * sc, rgba(14, 20, 34, (u8)(165 * a)));
    d2_ring(cx, cy - 2, r + 9 * sc, 2, -PI_F * 0.5f, PI_F * 0.5f, with_alpha(PLAYER_COLORS[i], a));
    // zones: slack, the working band, strain, and red where the line goes
    float flash = A->tension > 0.85f ? 0.6f + 0.4f * sinf(g_time * 30) : 1;
    gauge_arc(cx, cy, r, th, 0, 0.09f, rgba(120, 150, 190, (u8)(170 * a)));
    gauge_arc(cx, cy, r, th, 0.09f, 0.55f, rgba(96, 196, 120, (u8)(200 * a)));
    gauge_arc(cx, cy, r, th, 0.55f, 0.75f, rgba(236, 196, 74, (u8)(210 * a)));
    gauge_arc(cx, cy, r, th, 0.75f, 1.0f, rgba(232, 84, 64, (u8)(235 * a * flash)));
    float t = clampf(A->tension / 1.19f, 0, 1);
    float ang = -PI_F * 0.5f + t * PI_F;
    float sx = sinf(ang), sy = -cosf(ang);
    d2_line(cx, cy, cx + sx * (r + 3 * sc), cy + sy * (r + 3 * sc), 3 * sc, with_alpha(WHITE, a));
    d2_circle(cx, cy, 4 * sc, with_alpha(WHITE, a));
    if (!f) return;
    // the fight left in the fish
    float w = 44 * sc, bx = cx - w * 0.5f, by = cy + 9 * sc;
    float bh = 4 * sc;
    d2_rrect(bx, by, w, bh, bh * 0.5f, rgba(255, 255, 255, (u8)(50 * a)));
    if (f->stamina > 0.02f) d2_rrect(bx, by, maxf(bh, w * f->stamina), bh, bh * 0.5f, rgba(255, 220, 140, (u8)(220 * a)));
    if (sc < 1) return;
    // which way to pull the rod: against the run
    V3 foot = v3(A->at.x, 0, RAIL_Z + 0.4f);
    V3 rel = v3_sub(f->p, foot);
    float dl = sqrtf(rel.x * rel.x + rel.z * rel.z) + 1e-4f;
    V3 away = v3(rel.x / dl, 0, rel.z / dl), right = v3(-away.z, 0, away.x);
    V3 run = v3(sinf(f->run_dir), 0, cosf(f->run_dir));
    bool running = f->phase == FP_RUN || f->phase == FP_LAST, dive = f->phase == FP_DIVE;
    float lat = running ? v3_dot(run, right) : 0;
    if (fabsf(lat) > 0.3f) {
        // world +right is screen right here; pull the other way
        float dir = lat > 0 ? -1.0f : 1.0f;
        float ax = cx + dir * (r + 22), ay = cy - 8;
        float p = 0.7f + 0.3f * sinf(g_time * 12);
        d2_tri(ax + dir * 9, ay, ax - dir * 3, ay - 8, ax - dir * 3, ay + 8, rgba(255, 255, 255, (u8)(230 * a * p)));
    }
    const char* cue = f->jump_t > 0 ? "Hold steady" : running ? "Let it run" : dive ? "Turn it" : "[A] Reel";
    GXColor cc = running || dive || f->jump_t > 0 ? rgb(255, 200, 128) : rgb(196, 255, 206);
    // on its own dark plate, so it reads over bright water
    float cw = hud_glyph_text_width(cue, 13) + 16;
    d2_rrect(cx - cw * 0.5f, cy + 15, cw, 19, 5, rgba(14, 20, 34, (u8)(190 * a)));
    hud_glyph_text(cue, cx, cy + 24.5f, 13, ALIGN_CENTER, with_alpha(cc, a), NO_OUTLINE);
}

typedef struct { float x, y, w, h; int i; } Card;

static bool card_lost(const Angler* A) { return A->card_sp <= -2; }
static float card_life(const Angler* A) { return card_lost(A) ? 1.5f : 2.8f; }

static void draw_card(const Card* c, float a) {
    Angler* A = &g_ang[c->i];
    float x = c->x, y = c->y, w = c->w, h = c->h;
    y += (1 - ease_out_back(saturate(A->card_t / 0.25f))) * 10;
    d2_shadow(x, y + 3, w, h, 5, 10, rgba(0, 12, 30, (u8)(70 * a)));
    d2_rrect(x, y, w, h, 5, rgba(252, 252, 250, (u8)(242 * a)));
    d2_rrect(x, y, 5, h, 2, with_alpha(PLAYER_COLORS[c->i], a));
    text_font(FONT_UI);
    if (card_lost(A)) {
        static const char* LOST[] = {"Line snapped", "Hook thrown", "Too early", "Too late"};
        text_draw(LOST[clampi(-2 - A->card_sp, 0, 3)], x + w * 0.5f + 2, y + h * 0.5f, 14, ALIGN_CENTER, with_alpha(rgb(176, 64, 52), a), NO_OUTLINE);
        return;
    }
    const Species* s = &SPECIES[A->card_sp];
    draw_fit(s->name, x + 13, y + 13, 13, w - 20, ALIGN_LEFT, with_alpha(C_INK, a));
    if (sp_junk(A->card_sp)) {
        text_draw(g_ladder ? "Does not count" : "No points", x + 13, y + 31, 11, ALIGN_LEFT, with_alpha(C_SOFT, a), NO_OUTLINE);
        return;
    }
    char ln[32], wt[16], pt[16];
    fmt_weight(wt, sizeof wt, A->card_g, 2);
    snprintf(ln, sizeof ln, "%d cm \xb7 %s", (int)(A->card_len + 0.5f), wt);
    // a request counts fish, not points, and a trophy hunt only the best one
    bool trophy = g_variant == VAR_TROPHY, best = !trophy || A->card_pts >= A->best_pts;
    if (!g_ladder) snprintf(pt, sizeof pt, trophy ? "%d" : "+%d", A->card_pts);
    else if (A->card_step > 0) snprintf(pt, sizeof pt, "%d of %d", A->card_step, REQUESTS[g_stage].count);
    else pt[0] = 0;
    text_font(FONT_DISPLAY);
    float pw = pt[0] ? text_width(pt, 17) + 8 : 0;
    text_draw(pt, x + w - 10, y + 30, 17, ALIGN_RIGHT, with_alpha(g_ladder ? rgb(20, 128, 172) : best ? C_INK : rgb(160, 168, 180), a), NO_OUTLINE);
    text_font(FONT_UI);
    draw_fit(ln, x + 13, y + 31, 11, w - 23 - pw, ALIGN_LEFT, with_alpha(C_SOFT, a));
    if (A->card_new || A->card_pb || s->rarity >= RAR_RARE) {
        const char* rib = A->card_new ? "NEW SPECIES" : A->card_pb ? "PERSONAL BEST" : s->rarity == RAR_LEGEND ? "PRIZE FISH" : "RARE";
        float rw = text_width(rib, 10) + 16;
        float shine = 0.85f + 0.15f * sinf(g_time * 6);
        d2_skew_rect(x + w - rw - 6, y - 12, rw, 16, 4, with_alpha(color_scale(rgb(206, 142, 26), shine), a));
        text_draw(rib, x + w - rw * 0.5f - 4, y - 4, 10, ALIGN_CENTER, with_alpha(WHITE, a), NO_OUTLINE);
    }
}

static void draw_cards(void) {
    Card cards[MAX_ANGLERS];
    int n = 0;
    float spacing = UI_W;
    if (g_nang > 1) {
        float x0, y0, x1, y1;
        if (head_xy(0, &x0, &y0) && head_xy(1, &x1, &y1)) spacing = fabsf(x1 - x0);
    }
    float wf = clampf(spacing - 8, 118, 176);
    for (int i = 0; i < g_nang; i++) {
        Angler* A = &g_ang[i];
        if (A->card_sp == -1 || A->card_t > card_life(A)) continue;
        float x, y;
        if (!head_xy(i, &x, &y)) continue;
        // a lost fish gets a tag over the angler, a catch its full card on the deck: the water stays clear
        if (card_lost(A)) cards[n++] = (Card){x - 56, y - 44, 112, 26, i};
        else cards[n++] = (Card){x - wf * 0.5f, UI_H - UI_SAFE_Y - 44, wf, 42, i};
    }
    // keep them apart and inside the safe area
    for (int k = 0; k < n; k++) cards[k].x = safe_x(cards[k].x, cards[k].w);
    for (int k = 1; k < n; k++)
        if (cards[k].x < cards[k - 1].x + cards[k - 1].w + 4) cards[k].x = cards[k - 1].x + cards[k - 1].w + 4;
    for (int k = n - 1; k >= 0; k--) {
        float maxx = UI_W - UI_SAFE_X - cards[k].w;
        if (k < n - 1) maxx = minf(maxx, cards[k + 1].x - 4 - cards[k].w);
        cards[k].x = minf(cards[k].x, maxx);
    }
    for (int k = 0; k < n; k++) {
        Angler* A = &g_ang[cards[k].i];
        float life = card_life(A);
        draw_card(&cards[k], saturate(A->card_t / 0.12f) * (1 - smoothstep(life - 0.35f, life, A->card_t)));
    }
}

// what to do next, on the deck under the player's own angler, until they have done it themselves
#define PROMPT_Y (UI_H - UI_SAFE_Y - 23)
static void draw_prompt(int i, float cx, float cy) {
    const Angler* A = &g_ang[i];
    if (!A->human || A->autop || g_phase != PH_PLAY) return;
    const char* s = NULL;
    bool bite = A->st == A_WAIT && A->strike_t > 0 && A->dip < -0.3f;
    if (bite) s = "[A] Strike!";
    else if (A->st == A_READY && (A->casts == 0 || A->st_t > 6)) s = "[A] Hold to cast";
    else if (A->st == A_WAIT && A->st_t > 0.6f && A->card_t > 1.5f) {
        const Request* R = &REQUESTS[g_stage];
        bool hunter = g_ladder && R->sp >= 0 && SPECIES[R->sp].chase > 0.7f;
        if (hunter && g_req_progress == 0) s = "[A] Tap or hold to work the bait";
        else if (A->takes == 0) s = A->st_t < 6 ? "Wait for a bite" : "[B] Try another spot";
    }
    if (!s) return;
    float size = bite ? 17 : 13, w = hud_glyph_text_width(s, size) + 20, h = size + 11;
    float a = saturate((bite ? A->strike_t : A->st_t) / 0.12f), k = bite ? 1.0f + 0.05f * sinf(g_time * 18) : 1.0f;
    w *= k;
    h *= k;
    float x = safe_x(cx - w * 0.5f, w), y = cy - h * 0.5f;
    d2_skew_shadow(x, y + 3, w, h, 5, 0, 8, rgba(0, 10, 30, (u8)(70 * a)));
    d2_skew_rect(x, y, w, h, 5, bite ? with_alpha(color_scale(PLAYER_COLORS[i], 0.62f), 0.95f * a) : rgba(18, 24, 40, (u8)(205 * a)));
    hud_glyph_text(s, x + w * 0.5f + 2, y + h * 0.5f, size * k, ALIGN_CENTER, with_alpha(WHITE, a), NO_OUTLINE);
}

// in the race, how many each regular has landed, on the deck under them
static void draw_rival_counts(void) {
    const Request* R = &REQUESTS[g_stage];
    if (!g_ladder || R->kind != RQ_RACE) return;
    for (int i = 1; i < g_nang; i++) {
        const Angler* A = &g_ang[i];
        float x, y, w = R->count * 15 + 19, h = 22;
        if ((A->card_sp >= 0 && A->card_t < card_life(A)) || !head_xy(i, &x, &y)) continue;
        x = safe_x(x - w * 0.5f, w);
        y = PROMPT_Y;
        d2_skew_rect(x, y - h * 0.5f, w, h, 5, rgba(18, 24, 40, 205));
        for (int k = 0; k < R->count; k++) {
            float cx = x + 19.5f + k * 15;
            d2_circle(cx, y, 5.5f, k < A->catches ? PLAYER_COLORS[i] : rgba(255, 255, 255, 60));
            if (k < A->catches) d2_circle(cx, y, 2.2f, WHITE);
        }
    }
}

static void draw_angler_widgets(void) {
    for (int i = 0; i < g_nang; i++) {
        Angler* A = &g_ang[i];
        float x, y;
        if (!head_xy(i, &x, &y)) continue;
        y -= 18;
        if (A->st == A_CHARGE) draw_power(i, x, y, saturate(A->st_t / 0.1f));
        if (A->st == A_FIGHT) draw_tension(i, x, y - 14, saturate(A->st_t / 0.15f));
        draw_prompt(i, x, PROMPT_Y);
    }
}

// a slim chevron over each float in its angler's color; on a bite it gives way to a loud mark
static void draw_float_markers(void) {
    for (int i = 0; i < g_nang; i++) {
        Angler* A = &g_ang[i];
        if (A->st != A_WAIT) continue;
        float x, y;
        if (!gfx_project(v3(A->lure.x, 0.62f, A->lure.z), &x, &y)) continue;
        if (A->strike_t > 0 && A->dip < -0.3f) {
            bool mine = A->human && !A->autop;
            float k = ease_out_back(saturate(A->strike_t / 0.16f)), r = (mine ? 15 : 8) * k;
            float ring = saturate(A->strike_t / 0.4f);
            if (mine) d2_ring(x, y - 6, 15 + 26 * ease_out_cubic(ring), 3, 0, TAU_F, with_alpha(WHITE, 0.9f * (1 - ring)));
            d2_circle(x, y - 6, r + 2, with_alpha(WHITE, 0.95f));
            d2_circle(x, y - 6, r, PLAYER_COLORS[i]);
            // an exclamation mark
            float u = r * 0.12f;
            d2_poly((float[]){x - u * 1.5f, y - 6 - r * 0.62f, x + u * 1.5f, y - 6 - r * 0.62f, x + u * 0.8f, y - 6 + r * 0.16f, x - u * 0.8f, y - 6 + r * 0.16f}, 4, WHITE);
            d2_circle(x, y - 6 + r * 0.46f, u * 1.35f, WHITE);
        } else {
            GXColor c = with_alpha(PLAYER_COLORS[i], A->human ? 0.9f : 0.6f);
            d2_tri(x - 5.5f, y - 7.5f, x + 5.5f, y - 7.5f, x, y, c);
        }
    }
}

static void draw_aims(void) {
    for (int i = 0; i < g_nang; i++) {
        Angler* A = &g_ang[i];
        if (!A->human || A->autop || !(A->st == A_READY || A->st == A_CHARGE) || g_phase != PH_PLAY) continue;
        V3 o = v3(A->at.x, 0, RAIL_Z);
        V3 d = v3_sub(A->aim, o);
        float len = sqrtf(d.x * d.x + d.z * d.z);
        if (len < 0.1f) continue;
        V3 dir = v3(d.x / len, 0, d.z / len);
        float x, y;
        V3 aim = v3_add(o, v3_scale(dir, clampf(len, CAST_MIN, CAST_MAX)));
        if (gfx_project(aim, &x, &y)) {
            float pulse = 1 + 0.08f * sinf(g_time * 6);
            d2_ring(x, y, 13 * pulse, 2.5f, 0, TAU_F, with_alpha(PLAYER_COLORS[i], 0.9f));
            d2_ring(x, y, 4, 2, 0, TAU_F, rgba(255, 255, 255, 200));
        }
        if (A->st == A_CHARGE) {
            V3 land = v3_add(o, v3_scale(dir, CAST_MIN + A->power * (CAST_MAX - CAST_MIN)));
            // dotted path out to where the cast would drop
            for (int k = 1; k <= 8; k++) {
                V3 p = v3_lerp(o, land, k / 8.0f);
                float px, py;
                if (gfx_project(p, &px, &py)) d2_circle(px, py, 1.6f, rgba(255, 255, 255, 120));
            }
            if (gfx_project(land, &x, &y)) d2_circle(x, y, 5, with_alpha(PLAYER_COLORS[i], 0.95f));
        }
    }
}

static void draw_pointers(void) {
    for (int i = 0; i < g_nang; i++) {
        Angler* A = &g_ang[i];
        if (!A->human || A->autop) continue;
        const Pad* p = &g_pad[A->pad];
        if (!p->connected || !p->ptr_valid) continue;
        if (A->st == A_READY || A->st == A_CHARGE) continue;
        // in a fight it only leans the rod: faint, so it never hides the gauge
        d2_pointer(p->px, p->py, i, (p->held & BTN_A) ? 1.0f : 0.0f, A->st == A_FIGHT ? 0.35f : 0.75f);
    }
}

static void draw_tags(void) {
    float a = saturate((g_pt - 0.25f) * 3) * (1 - smoothstep(1.35f, 1.65f, g_pt));
    if (g_phase != PH_INTRO || a <= 0 || !reel_front_view()) return;
    labels_begin();
    for (int i = 0; i < g_nang; i++) {
        float x, y;
        char tag[40];
        if (g_ang[i].human) snprintf(tag, sizeof tag, "P%d  %s", i + 1, peb_of(i)->name);
        else {
            // labels hold 23 characters: a long name keeps its place and drops the style
            int n = snprintf(tag, sizeof tag, "%s \xb7 %s", peb_of(i)->name, STYLE_NAME[g_ang[i].style]);
            if (n > 23) snprintf(tag, sizeof tag, "%s", peb_of(i)->name);
        }
        if (head_xy(i, &x, &y)) labels_add(i, x, y, tag, PLAYER_COLORS[i], WHITE, 1, a);
    }
    labels_draw();
}

// where a request is best tried, called out over the water once its card is gone, until the first catch
static void draw_landmark(void) {
    static const char* const NAME[HAB_COUNT] = {"Under the pier", "Weed bed", "Sandbar", "Deep channel", NULL};
    if (!g_ladder || reel_front_view()) return;
    int hab = REQUESTS[g_stage].hab;
    if (hab < 0 || !NAME[hab] || g_phase != PH_PLAY || g_req_progress > 0) return;
    float a = saturate(g_clock * 4) * (1.0f - smoothstep(9.0f, 10.0f, g_clock));
    V3 c = habitat_center(hab);
    float x, y;
    if (hab == HAB_PILINGS) c.z += 1.4f;       // the near water, just past the edge of the deck
    if (a <= 0 || !gfx_project(v3(c.x, 0.2f, c.z), &x, &y)) return;
    labels_begin();
    labels_add(120, x, y, NAME[hab], C_ACCENT, WHITE, 1, a);
    labels_draw();
}

static void draw_announce(void) {
    const char* s;
    GXColor c;
    float t;
    if (!reel_ann(&s, &c, &t) || t > 2.6f) return;
    float a = saturate(t / 0.2f) * (1 - smoothstep(2.2f, 2.6f, t));
    float size = 19, w = text_width(s, size) + 56, h = 34;
    float x = UI_W * 0.5f - w * 0.5f, y = UI_SAFE_Y + 76;
    d2_skew_shadow(x, y + 3, w, h, 8, 0, 10, rgba(0, 10, 30, (u8)(70 * a)));
    d2_skew_rect(x, y, w, h, 8, rgba(18, 24, 40, (u8)(215 * a)));
    d2_skew_rect(x - 2, y, 7, h, 8, with_alpha(c, a));
    text_draw(s, x + w * 0.5f + 3, y + h * 0.5f, size, ALIGN_CENTER, with_alpha(WHITE, a), NO_OUTLINE);
}

// ---------------------------------------------------------------- end screens

static void draw_tally(void) {
    float a = saturate((g_pt - 0.5f) / 0.4f);
    if (a <= 0) return;
    int order[MAX_ANGLERS];
    int n = 0;
    for (int p = 1; p <= g_nang; p++)
        for (int i = 0; i < g_nang; i++)
            if (reel_place(i) == p) order[n++] = i;
    // two columns along the bottom, so the anglers holding up their fish stay in view
    int cols = g_nang > 1 ? 2 : 1, rows = (g_nang + 1) / 2;
    float w = minf(cols == 2 ? 600 : 320, UI_W - UI_SAFE_X * 2), rh = 40, h = 14 + rows * rh, x = UI_W * 0.5f - w * 0.5f, y = UI_H - UI_SAFE_Y - h - 4;
    float cw = w / cols;
    d2_shadow(x, y + 4, w, h, 6, 14, rgba(0, 12, 30, (u8)(80 * a)));
    d2_rrect(x, y, w, h, 6, rgba(252, 252, 250, (u8)(244 * a)));
    d2_skew_rect(x - 4, y - 24, 150, 26, 7, with_alpha(C_DARK, a));
    text_font(FONT_DISPLAY);
    text_draw(g_variant == VAR_TROPHY ? "TROPHY FISH" : "THE HAUL", x + 8, y - 11, 17, ALIGN_LEFT, with_alpha(WHITE, a), NO_OUTLINE);
    text_font(FONT_UI);
    if (cols == 2) d2_rect(x + cw, y + 10, 1, h - 20, rgba(40, 50, 70, (u8)(40 * a)));
    for (int r = 0; r < g_nang; r++) {
        int i = order[r];
        Angler* A = &g_ang[i];
        float ry = y + 7 + (r % rows) * rh + rh * 0.5f;
        float e = ease_out_cubic(saturate((g_pt - 0.6f - r * 0.12f) / 0.3f));
        float x0 = x + (r / rows) * cw;
        float rx = x0 + 10 + (1 - e) * 16;
        GXColor ink = with_alpha(C_INK, a * e);
        text_font(FONT_DISPLAY);
        char pl[4];
        snprintf(pl, sizeof pl, "%d", reel_place(i) % 10);
        text_draw(pl, rx + 8, ry, 22, ALIGN_CENTER, ink, NO_OUTLINE);
        text_font(FONT_UI);
        d2_rrect(rx + 22, ry - 12, 5, 24, 2, with_alpha(PLAYER_COLORS[i], a * e));
        draw_fit(peb_of(i)->name, rx + 36, ry - 6, 15, cw - 130, ALIGN_LEFT, ink);
        char best[48];
        if (A->best_sp >= 0) snprintf(best, sizeof best, "%s \xb7 %d cm", SPECIES[A->best_sp].name, (A->best_len10 + 5) / 10);
        else snprintf(best, sizeof best, "No catch");
        draw_fit(best, rx + 36, ry + 9, 11, cw - 120, ALIGN_LEFT, with_alpha(C_SOFT, a * e));
        text_font(FONT_DISPLAY);
        char sc[16];
        fmt_pts(sc, sizeof sc, g_variant == VAR_TROPHY ? A->best_pts : A->score);
        text_draw(sc, x0 + cw - 14, ry, 22, ALIGN_RIGHT, ink, NO_OUTLINE);
        text_font(FONT_UI);
    }
}

// a small side-on emblem of a species: its silhouette, coloured once it is in the log
static void fish_icon(int sp, float cx, float cy, float len, GXColor body, GXColor fin) {
    static const float HR[SH_COUNT] = {0.17f, 0.34f, 0.44f, 0.24f, 0.40f, 0.42f, 0.09f, 0.38f, 0.62f, 0.38f, 0.14f};
    int shape = SPECIES[sp].shape;
    float hl = len * 0.5f, hh = len * HR[shape < SH_COUNT ? shape : 1] * 0.5f;
    if (shape == SH_RAY) {
        float pts[] = {cx - hl * 0.7f, cy, cx - hl * 0.1f, cy - hh * 1.4f, cx + hl * 0.5f, cy, cx - hl * 0.1f, cy + hh * 1.4f};
        d2_poly(pts, 4, body);
        d2_line(cx - hl * 0.7f, cy, cx - hl * 1.2f, cy, 1.5f, fin);
        return;
    }
    float pts[20];
    for (int k = 0; k < 10; k++) {
        float a = k * TAU_F / 10;
        float x = cosf(a), y = sinf(a);
        // a blunter head at +x and a slimmer tail end
        float sx = x > 0 ? hl * 0.95f : hl * 0.8f;
        pts[k * 2] = cx + 4 + x * sx;
        pts[k * 2 + 1] = cy + y * hh * (x < 0 ? 1.0f + x * 0.45f : 1.0f);
    }
    d2_poly(pts, 10, body);
    float tx = cx + 4 - hl * 0.8f;
    d2_tri(tx + 2, cy, tx - hl * 0.32f, cy - hh * 0.95f - 1, tx - hl * 0.32f, cy + hh * 0.95f + 1, fin);
    d2_circle(cx + 4 + hl * 0.62f, cy - hh * 0.25f, maxf(1.2f, len * 0.035f), rgba(20, 20, 24, body.a));
}

// the fish log: every species, coloured with its best size once caught, a dark shape until then
static void draw_fish_log(float x, float y, float w, float a) {
    int cols = 6;
    float cw = w / cols, ch = 38;
    for (int k = 0; k < N_REAL; k++) {
        float cx = x + (k % cols) * cw + cw * 0.5f, cy = y + (k / cols) * ch + 12;
        bool have = g_log.count[k] > 0;
        const Species* s = &SPECIES[k];
        GXColor body = have ? hexc(s->side) : rgb(60, 66, 80), fin = have ? hexc(s->back) : rgb(60, 66, 80);
        fish_icon(k, cx, cy, minf(cw * 0.78f, 44), with_alpha(body, a * (have ? 1.0f : 0.35f)), with_alpha(fin, a * (have ? 1.0f : 0.35f)));
        char t[12];
        if (have) snprintf(t, sizeof t, "%d cm", g_log.best_cm[k]);
        else snprintf(t, sizeof t, "?");
        text_draw(t, cx, cy + 17, 10, ALIGN_CENTER, with_alpha(have ? C_SOFT : rgb(150, 156, 170), a), NO_OUTLINE);
    }
}

static void draw_ladder_tally(void) {
    float a = saturate((g_pt - 0.5f) / 0.4f);
    if (a <= 0) return;
    // the panel takes the right side; the angler holds up the best fish on the left
    float w = minf(360, UI_W * 0.56f - UI_SAFE_X), h = 300, x = UI_W - UI_SAFE_X - w, y = UI_H - UI_SAFE_Y - h - 6;
    d2_shadow(x, y + 4, w, h, 6, 14, rgba(0, 12, 30, (u8)(80 * a)));
    d2_rrect(x, y, w, h, 6, rgba(252, 252, 250, (u8)(244 * a)));
    d2_skew_rect(x - 4, y + 10, 180, 28, 7, with_alpha(C_DARK, a));
    text_font(FONT_DISPLAY);
    text_draw("THE REQUESTS", x + 10, y + 24, 19, ALIGN_LEFT, with_alpha(WHITE, a), NO_OUTLINE);
    char t[48];
    snprintf(t, sizeof t, "%d of %d filled", reel_filled(), N_REQUESTS);
    text_draw(t, x + 18, y + 62, 28, ALIGN_LEFT, with_alpha(C_INK, a), NO_OUTLINE);
    text_font(FONT_UI);
    for (int k = 0; k < N_REQUESTS; k++) {
        float cx = x + 24 + k * ((w - 48) / (N_REQUESTS - 1)), cy = y + 90;
        bool on = k < reel_filled();
        d2_circle(cx, cy, 5.5f, on ? with_alpha(C_ACCENT, a) : rgba(40, 50, 70, (u8)(50 * a)));
    }
    d2_rect(x + 16, y + 106, w - 32, 1, rgba(40, 50, 70, (u8)(40 * a)));
    snprintf(t, sizeof t, "FISH LOG  %d OF %d", log_species_count(), N_REAL);
    text_draw(t, x + 18, y + 122, 11, ALIGN_LEFT, with_alpha(C_SOFT, a), NO_OUTLINE);
    draw_fish_log(x + 8, y + 138, w - 16, a);
}

// ---------------------------------------------------------------- frame

// the controls at a glance while the count runs, low on the deck so the anglers stay in view
static void draw_hint(void) {
    const char* line = "[PTR] Aim   [A] Hold to load, release to cast   [A] Strike   [B] Bring the bait in";
    float a = saturate((g_pt - 0.4f) / 0.25f) * (1 - smoothstep(4.3f, 4.6f, g_pt));
    if (g_phase != PH_INTRO || a <= 0) return;
    float s = 16, room = UI_W - 2 * UI_SAFE_X - 54, tw = hud_glyph_text_width(line, s);
    if (tw > room) {
        s *= room / tw;
        tw = room;
    }
    float h = 34, w = tw + 44, x = UI_W * 0.5f - w * 0.5f, y = UI_H - UI_SAFE_Y - h - 4;
    d2_skew_shadow(x - 9, y + 3, w + 9, h, 8, 0, 10, rgba(0, 16, 40, (u8)(64 * a)));
    d2_skew_rect(x, y, w, h, 8, rgba(255, 255, 255, (u8)(240 * a)));
    d2_skew_rect(x - 9, y, 6, h, 8, with_alpha(C_ACCENT, a));
    hud_glyph_text(line, x + 24, y + h * 0.5f, s, ALIGN_LEFT, with_alpha(C_INK, a), NO_OUTLINE);
}

void hud_draw_play(void) {
    d2_begin();
    draw_tags();
    bool first = reel_first_intro();
    if (g_phase == PH_PLAY || g_phase == PH_FINISH || g_phase == PH_CLEAR || g_phase == PH_RETRY) {
        draw_landmark();
        draw_float_markers();
        draw_aims();
        draw_pointers();
        draw_angler_widgets();
        draw_rival_counts();
        draw_cards();
    }
    if (g_phase != PH_TALLY && !reel_front_view()) {
        if (g_ladder) draw_request_panel();
        else draw_scorebug();
        // a clock stopped in its last seconds would keep shaking behind the banner
        float left = g_phase == PH_INTRO ? match_limit() : time_left();
        if (g_phase == PH_PLAY || g_phase == PH_INTRO || left <= 0 || left > 10) hud_timer(left);
    }
    draw_announce();
    if (g_ladder && g_phase == PH_INTRO) {
        draw_landmark();
        draw_request_card();
    }
    if (g_phase == PH_INTRO && first && g_pt >= 1.7f) hud_countdown(g_pt - 1.7f);
    else if (g_phase == PH_PLAY && g_pt < 1.2f && g_clock < 1.3f && first) hud_countdown(3.0f + g_pt);
    if (g_phase == PH_FINISH) hud_banner(!g_ladder ? "TIME UP" : reel_filled() >= N_REQUESTS ? "ALL FILLED" : "OUT OF TRIES", g_pt, rgb(214, 104, 46));
    if (g_phase == PH_CLEAR) hud_banner("REQUEST FILLED", g_pt, rgb(36, 116, 118));
    if (g_phase == PH_RETRY) hud_banner("TRY AGAIN", g_pt, rgb(214, 104, 46));
    if (g_phase == PH_TALLY) {
        if (g_ladder) draw_ladder_tally();
        else draw_tally();
    }
    // the card reads a request out where the hint would be, so alone on the pier the prompts teach instead
    if (!g_ladder) draw_hint();
}

// ---------------------------------------------------------------- menu emblem

// a float riding a ring of water with a fish turning beneath it
void hud_draw_icon(float cx, float cy, float size, float t) {
    float s = size / 100.0f;
    d2_circle(cx, cy, 48 * s, rgb(232, 226, 210));
    d2_circle_grad(cx, cy, 45 * s, rgb(52, 158, 168), rgb(20, 84, 112));
    // the fish: a dark shape curving under the surface
    float fx = cx - 6 * s + sinf(t * 1.3f) * 3 * s, fy = cy + 14 * s;
    float body[] = {fx - 22 * s, fy, fx - 6 * s, fy - 8 * s, fx + 14 * s, fy - 4 * s, fx + 20 * s, fy, fx + 14 * s, fy + 5 * s, fx - 6 * s, fy + 7 * s};
    d2_poly(body, 6, rgba(10, 40, 56, 200));
    d2_tri(fx - 20 * s, fy, fx - 32 * s, fy - 8 * s, fx - 32 * s, fy + 8 * s, rgba(10, 40, 56, 200));
    // rings round the float
    for (int k = 0; k < 2; k++) {
        float u = fmodf(t * 0.6f + k * 0.5f, 1.0f);
        d2_ring(cx + 8 * s, cy - 6 * s, (8 + 22 * u) * s, 1.6f * s, 0, TAU_F, rgba(255, 255, 255, (u8)(150 * (1 - u))));
    }
    float bob = sinf(t * 2.4f) * 1.5f * s;
    float bx = cx + 8 * s, by = cy - 10 * s + bob;
    d2_line(bx, by - 26 * s, bx - 28 * s, cy - 44 * s, 1.2f * s, rgba(255, 255, 255, 200));
    d2_circle(bx, by + 4 * s, 8 * s, rgb(248, 248, 244));
    d2_circle(bx, by - 1 * s, 8 * s, rgb(220, 72, 56));
    d2_rect(bx - 8 * s, by + 1 * s, 16 * s, 2 * s, rgb(248, 248, 244));
    d2_line(bx, by - 8 * s, bx, by - 18 * s, 2 * s, rgb(248, 248, 244));
}
