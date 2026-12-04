// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// intro card: game title, animated how-to rows, the lineup with ready checks
#include "flow.h"

#include <stdio.h>

static bool s_ready[MAX_PLAYERS];
static float s_ready_t[MAX_PLAYERS];
static float s_cpu_at[MAX_PLAYERS];
static float s_go_t;
static UiConfirm s_quit;
static float s_var_t;
static int s_var_dir;

// party intros are brisker
static float speed(void) { return g_flow.party ? 1.6f : 1.0f; }

static void enter(void) {
    ui_whoosh();
    ui_ambience(AMB_MENU);
    for (int i = 0; i < MAX_PLAYERS; i++) {
        s_ready[i] = false;
        s_ready_t[i] = -10;
        // cpus tick ready inside the first second; on a rematch they are already set
        s_cpu_at[i] = g_flow.rematch ? 0 : 0.3f + 0.14f * i + rng_range(&g_rng, 0, 0.08f);
    }
    g_flow.rematch = false;
    s_go_t = -1;
    s_var_t = -10;
    s_quit.open = false;
    ui_music(MUS_MENU);
    ui_set_time(TIME_DAY);
}

static bool all_ready(void) {
    for (int i = 0; i < g_flow.setup.count; i++)
        if (!s_ready[i]) return false;
    return true;
}

static void set_ready(int i, bool on) {
    if (s_ready[i] == on) return;
    s_ready[i] = on;
    s_ready_t[i] = app_time();
    // the last one in gets the confirm cue instead (played once everyone is ready)
    if (on && all_ready()) return;
    sfx_play(on ? SFX_UI_TOGGLE : SFX_UI_BACK, 0.6f, on ? 1.0f + 0.06f * i : 1, 0);
}

// the way-to-play plate sits beside the ready prompt when the lineup has a real choice
static bool variant_shown(void) { return game_variant_choices(flow_game(), g_flow.setup.count) >= 2; }

#define VAR_W 300.0f
#define PROMPT_Y (26 + 92 + 22 + 236 + 18)
static void variant_rect(float* x, float* y, float* w, float* h) {
    *w = VAR_W; *h = 46; *y = PROMPT_Y;
    *x = UI_W * 0.5f - (VAR_W + 16 + 260) * 0.5f;
}

static bool over_variant(const Pad* p) {
    float x, y, w, h;
    variant_rect(&x, &y, &w, &h);
    return p->ptr_valid && p->px >= x && p->px <= x + w && p->py >= y && p->py <= y + h;
}

static void variant_step(int who, int dir) {
    MatchSetup* s = &g_flow.setup;
    const GameDef* g = flow_game();
    int v = game_variant_next(g, s->variant + dir, dir, s->count);
    if (v < 0 || v == s->variant) return;
    s->variant = v;
    g_flow.variant[g_flow.game & 15] = v;
    s_var_t = app_time();
    s_var_dir = dir;
    sfx_play(SFX_UI_MOVE, 0.7f, 1.0f + 0.05f * dir, 0);
    // a new way to play needs everyone to look again
    for (int k = 0; k < s->count; k++)
        if (s->human[k] && k != who) set_ready(k, false);
    test_log("intro: way to play %s", g->variants[v].name);
}

static void update(void) {
    if (bot_on()) bot_tick();
    float t = app_scene_time();
    const MatchSetup* s = &g_flow.setup;
    if (app_transitioning()) return;
    if (s_quit.open) {
        if (ui_confirm_update(&s_quit) == 1) app_goto(&scene_menu);
        return;
    }
    if (s_go_t >= 0) {
        if (app_time() - s_go_t > 0.45f) app_goto(&scene_match);
        return;
    }
    for (int i = 0; i < s->count; i++) {
        if (!s->human[i]) {
            if (t > s_cpu_at[i]) set_ready(i, true);
            continue;
        }
        Pad* p = &g_pad[s->pad[i]];
        if (!p->connected) continue;
        if (variant_shown() && !s_ready[i] && t > 0.45f / speed()) {
            if (p->down & (BTN_LEFT | BTN_MINUS)) variant_step(i, -1);
            if (p->down & (BTN_RIGHT | BTN_PLUS)) variant_step(i, 1);
            if ((p->down & BTN_A) && over_variant(p)) {
                variant_step(i, 1);
                continue;
            }
        }
        if ((p->down & BTN_A) && t > 0.45f / speed()) set_ready(i, true);
        if (p->down & (BTN_B | BTN_HOME)) {
            if (s_ready[i]) set_ready(i, false);
            else if (s->pad[i] == g_flow.lead_pad || i == 0) {
                sfx_play(SFX_UI_BACK, 0.6f, 1, 0);
                if (g_flow.party) ui_confirm_open(&s_quit, "Quit the party?", "Everyone's party points will be lost.", "Quit Party", "Cancel", true);
                else app_goto(&scene_freeplay);
                return;
            }
        }
    }
    if (all_ready()) {
        s_go_t = app_time();
        sfx_play(SFX_UI_CONFIRM, 0.8f, 1, 0);
    }
}

static int parse_glyph(const char* p, int* len) {
    static const char* names[] = {"[A]", "[B]", "[1]", "[2]", "[+]", "[-]", "[HOME]", "[DPAD]", "[PTR]", "[SHAKE]", "[TILT]"};
    for (int i = 0; i < ARRAY_LEN(names); i++) {
        int l = strlen(names[i]);
        if (!strncmp(p, names[i], l)) { *len = l; return i; }
    }
    return -1;
}

// each glyph moves the way the action feels: point, press, shake, tilt
static void anim_glyph(int g, float cx, float cy, float s, float t) {
    float dx = 0, dy = 0, sc = 1;
    float ph = fmodf(t, 2.0f);
    switch (g) {
        case BTN_GLYPH_POINTER: dx = sinf(t * 1.6f) * 5; break;
        case BTN_GLYPH_SHAKE: dx = ph < 0.5f ? sinf(ph * 40) * 2.5f : 0; break;
        case BTN_GLYPH_TILT: dx = sinf(t * 1.4f) * 3; break;
        case BTN_GLYPH_DPAD: break;
        default:
            if (ph < 0.16f) { float k = sinf(ph / 0.16f * PI_F); sc = 1 - 0.1f * k; dy = 1.5f * k; }
            break;
    }
    d2_button_glyph(g, cx + dx, cy + dy, s * sc);
}

static void draw_variant(float x, float y, float w, float h, float a) {
    const GameDef* g = flow_game();
    const MatchSetup* s = &g_flow.setup;
    const GameVariant* v = &g->variants[clampi(s->variant, 0, 15)];
    bool hover = false;
    for (int i = 0; i < s->count; i++)
        if (s->human[i] && !s_ready[i] && over_variant(&g_pad[s->pad[i]])) hover = true;
    ui_target("intro.mode", x, y, w, h);
    ui_skew_shadow(x, y, w, h, 10, a);
    d2_skew_rect(x, y, w, h, 10, ui_fade(hover ? ui_lighten(UI_DARK, 0.12f) : UI_DARK, a * 0.92f));
    // the new name slides in from the side it was stepped toward
    float k = ease_out_cubic(saturate((app_time() - s_var_t) / 0.22f));
    float cx = x + w * 0.5f + (1 - k) * 18 * s_var_dir;
    for (int d = -1; d <= 1; d += 2) {
        float ax = x + w * 0.5f + d * (w * 0.5f - 24), nudge = s_var_dir == d ? (1 - k) * 4 * d : 0;
        d2_tri(ax + nudge + d * 6, y + h * 0.5f, ax + nudge - d * 4, y + h * 0.5f - 7, ax + nudge - d * 4, y + h * 0.5f + 7,
               ui_fade(UI_ACCENT, a));
    }
    ui_display(v->name, cx, y + 17, ui_display_fit(v->name, 19, w - 70), ALIGN_CENTER, ui_fade(WHITE, a * k), NO_OUTLINE);
    if (v->note) text_draw(v->note, cx, y + 35, ui_fit(v->note, 12, w - 70), ALIGN_CENTER, ui_fade(rgba(255, 255, 255, 190), a * k), NO_OUTLINE);
}

static void draw(void) {
    ui_frame_begin();
    const GameDef* g = flow_game();
    const MatchSetup* s = &g_flow.setup;
    float t = app_scene_time() * speed();
    ui_backdrop(0.95f);
    GXColor c = g->color;
    float m = UI_MX;
    // title bar in the game's color
    float ba = saturate(t / 0.3f), be = ease_out_cubic(ba);
    float by = 26, bh = 92, bw = UI_W * 0.74f;
    float bx = -30 - (1 - be) * bw;
    ui_skew_shadow(bx, by, bw + 30, bh, 22, ba);
    d2_skew_rect_grad(bx, by, bw + 30, bh, 22, ui_fade(ui_lighten(c, 0.08f), ba), ui_fade(ui_darken(c, 0.2f), ba));
    d2_skew_rect(bx + bw + 40, by, 12, bh, 22, ui_fade(WHITE, ba));
    float ix = m + (1 - be) * -200, iy = by + 12, is = bh - 24;
    d2_rrect(ix, iy, is, is, 4, rgba(255, 255, 255, (u8)(235 * ba)));
    if (ba > 0.5f) g->draw_icon(ix + is * 0.5f, iy + is * 0.5f, is * 0.78f, app_time());
    float tx = ix + is + 18;
    ui_display(g->title, tx, by + 36, ui_display_fit(g->title, 50, bw - tx - 40), ALIGN_LEFT, ui_fade(WHITE, ba), NO_OUTLINE);
    text_draw(g->tagline, tx + 2, by + 70, ui_fit(g->tagline, 17, bw - tx - 40), ALIGN_LEFT, ui_fade(rgba(255, 255, 255, 235), ba), NO_OUTLINE);
    if (g_flow.party) {
        char buf[32];
        snprintf(buf, sizeof buf, "Game %d of %d", g_flow.round + 1, g_flow.length);
        float cw = ui_display_width(buf, 22) + 36, cx = UI_W - m - cw + (1 - be) * 80;
        d2_skew_rect(cx, by + 26, cw, 40, 9, rgba(14, 22, 36, (u8)(220 * ba)));
        ui_display(buf, cx + cw * 0.5f + 4, by + 47, 22, ALIGN_CENTER, ui_fade(WHITE, ba), NO_OUTLINE);
    }
    // how to play
    float py = by + bh + 22, ph = 236;
    float split = UI_W * 0.58f;
    float pa = saturate((t - 0.15f) / 0.25f), pe = ease_out_cubic(pa);
    float hx = m - (1 - pe) * 40, hw = split - m - 8;
    ui_panel(hx, py, hw, ph, UI_R, pa);
    ui_target("intro.howto", hx, py, hw, ph);
    d2_skew_rect(hx - 4, py + 14, 150, 28, 7, ui_fade(UI_DARK, pa));
    ui_display("How to play", hx + 12, py + 28, 20, ALIGN_LEFT, ui_fade(WHITE, pa), NO_OUTLINE);
    int rows = 0;
    for (int i = 0; i < 4; i++) if (g->howto[i]) rows++;
    float rh = rows > 3 ? 40 : 46;
    for (int i = 0, r = 0; i < 4; i++) {
        const char* line = g->howto[i];
        if (!line) continue;
        float ra = saturate((t - 0.3f - r * 0.1f) / 0.25f);
        float e = ease_out_cubic(ra);
        float ry = py + 74 + r * rh;
        float gx = hx + 40 - (1 - e) * 16;
        const char* p = line;
        int tl, gl, ng = 0;
        while ((gl = parse_glyph(p, &tl)) >= 0 && ng < 3) {
            if (ra > 0) anim_glyph(gl, gx + ng * 38, ry, 30, app_time() + i * 0.5f);
            ng++;
            p += tl;
            while (*p == ' ') p++;
        }
        // rows without a glyph share the text column, marked with a short accent dash
        if (!ng && ra > 0) d2_rect(gx - 6, ry - 1.5f, 12, 3, ui_fade(UI_ACCENT, ra));
        float lx = hx + 40 + (ng ? ng * 38 + 4 : 42) - (1 - e) * 16;
        if (ra > 0) hud_glyph_text(p, lx, ry, 19, ALIGN_LEFT, ui_fade(UI_INK, ra), NO_OUTLINE);
        if (r < rows - 1) d2_rect(hx + 20, ry + rh * 0.5f, hw - 40, 1, ui_fade(UI_LINE, ra));
        r++;
    }
    // lineup with ready checks
    float lx = split + 8 + (1 - pe) * 40, lw = UI_W - m - (split + 8);
    ui_panel(lx, py, lw, ph, UI_R, pa);
    d2_skew_rect(lx - 4, py + 14, 110, 28, 7, ui_fade(UI_DARK, pa));
    ui_display("Players", lx + 12, py + 28, 20, ALIGN_LEFT, ui_fade(WHITE, pa), NO_OUTLINE);
    float rowh = 44, top = py + 54;
    for (int i = 0; i < s->count; i++) {
        float ra = saturate((t - 0.25f - i * 0.07f) / 0.25f);
        float ry = top + i * rowh + rowh * 0.5f;
        float rx = lx + 14;
        d2_rect(rx, ry - rowh * 0.5f + 4, 4, rowh - 8, ui_fade(PLAYER_COLORS[i], ra));
        ui_avatar(&s->peb[i], s_ready[i] ? FACE_HAPPY : FACE_AUTO, rx + 30, ry, 16, PLAYER_COLORS[i], ra);
        char tag[8];
        snprintf(tag, sizeof tag, "P%d", (i + 1) % 10);
        float nx = rx + 56;
        text_draw(s->peb[i].name, nx, ry - 7, ui_fit(s->peb[i].name, 17, lw - (nx - lx) - 80), ALIGN_LEFT, ui_fade(UI_INK, ra), NO_OUTLINE);
        ui_caps(s->human[i] ? tag : "CPU", nx, ry + 11, 9, ALIGN_LEFT, ui_fade(s->human[i] ? PLAYER_COLORS_DARK[i] : UI_INK_SOFT, ra));
        float bx = lx + lw - 46, bw2 = 34, bh2 = 22;
        if (s_ready[i]) {
            float k = ease_out_cubic(saturate((app_time() - s_ready_t[i]) / 0.2f));
            d2_skew_rect(bx - (1 - k) * 10, ry - bh2 * 0.5f, bw2, bh2, 5, ui_fade(UI_ACCENT, k));
            ui_check(bx + bw2 * 0.5f + 2 - (1 - k) * 10, ry, 18, ui_fade(WHITE, k));
        } else {
            for (int d = 0; d < 3; d++) {
                float on = fmodf(app_time() * 2.2f - d * 0.3f, 1.0f) < 0.45f;
                d2_rect(bx + 6 + d * 9, ry - 2, 5, 4, ui_fade(on ? UI_INK_SOFT : UI_INK_FAINT, ra));
            }
        }
    }
    // prompt
    float qa = saturate((t - 0.5f) / 0.25f), qe = ease_out_cubic(qa);
    bool go = s_go_t >= 0;
    bool me_ready = true;
    for (int i = 0; i < s->count; i++) if (s->human[i] && !s_ready[i]) me_ready = false;
    const char* msg = go ? "Here we go" : me_ready ? "Waiting for players" : "Press [A] when ready";
    float s2 = 19, tw = hud_glyph_text_width(msg, s2);
    float w = tw + 70, h = 46, x = UI_W * 0.5f - w * 0.5f + (1 - qe) * 50, y = py + ph + 18;
    if (variant_shown()) {
        float vx, vy, vw, vh;
        variant_rect(&vx, &vy, &vw, &vh);
        draw_variant(vx - (1 - qe) * 50, vy, vw, vh, qa);
        x = vx + vw + 16 + maxf(0, (260 - w) * 0.5f) + (1 - qe) * 50;
    }
    ui_skew_shadow(x, y, w, h, 10, qa);
    if (go) d2_skew_rect_grad(x, y, w, h, 10, ui_fade(UI_ACCENT_LT, qa), ui_fade(UI_ACCENT_DK, qa));
    else d2_skew_rect(x, y, w, h, 10, ui_fade(UI_DARK, qa * 0.92f));
    float pulse = go ? 1 : 0.65f + 0.35f * (0.5f + 0.5f * sinf(app_time() * 3.0f));
    if (go) ui_display("Here we go", x + w * 0.5f + 5, y + h * 0.5f + 1, 26, ALIGN_CENTER, ui_fade(WHITE, qa), NO_OUTLINE);
    else hud_glyph_text(msg, x + 38, y + h * 0.5f, s2, ALIGN_LEFT, ui_fade(WHITE, qa * pulse), NO_OUTLINE);
    ui_confirm_draw(&s_quit);
    for (int i = 0; i < s->count; i++)
        if (s->human[i]) ui_pointer_slot(s->pad[i], i);
}

const Scene scene_intro = {"intro", enter, update, draw, NULL};
