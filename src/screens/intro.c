// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// intro card: game title, way to play, animated how-to rows, the lineup with ready checks
#include "flow.h"

#include <stdio.h>

static bool s_ready[MAX_PLAYERS];
static float s_ready_t[MAX_PLAYERS];
static float s_cpu_at[MAX_PLAYERS];
static float s_go_t;
static UiConfirm s_quit;
static float s_var_t;
static int s_var_dir;
static float s_arrow_hot[2];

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
    s_arrow_hot[0] = s_arrow_hot[1] = 0;
    ui_music(MUS_MENU);
    ui_set_time(venue_time());
}

// a seat whose remote is gone never holds the others up: the match has a cpu cover for it
static bool absent(int i) { return g_flow.setup.human[i] && !g_pad[g_flow.setup.pad[i]].connected; }

// a cpu's seat somebody could take: a remote is on and nobody holds it
static bool room(int i) {
    for (int k = 0; k < g_flow.setup.count; k++) if (absent(k)) return false;
    return i == flow_cpu_seat() && flow_spare(0) >= 0 && s_go_t < 0;
}

static bool all_ready(void) {
    bool someone = false;
    for (int i = 0; i < g_flow.setup.count; i++) {
        if (absent(i)) continue;
        if (!s_ready[i]) return false;
        someone |= g_flow.setup.human[i];
    }
    return someone;
}

static void set_ready(int i, bool on, bool quiet) {
    if (s_ready[i] == on) return;
    s_ready[i] = on;
    s_ready_t[i] = app_time();
    // the last one in gets the confirm cue instead (played once everyone is ready)
    if (quiet || (on && all_ready())) return;
    sfx_play(on ? SFX_UI_TOGGLE : SFX_UI_BACK, 0.6f, on ? 1.0f + 0.06f * i : 1, 0);
}

// ---------------------------------------------------------------- layout

#define BAR_Y UI_SAFE_Y
#define BAR_H 94.0f
#define MODE_H 40.0f

// the way-to-play bar appears when the lineup has a real choice
static bool variant_shown(void) { return game_variant_choices(flow_game(), g_flow.setup.count) >= 2; }

static void variant_rect(float* x, float* y, float* w, float* h) {
    *x = UI_MX; *w = UI_W - 2 * UI_MX; *y = BAR_Y + BAR_H + 12; *h = MODE_H;
}

// -1 or 1 for the arrow at that end, 2 anywhere between them, 0 off the bar
static int over_variant(const Pad* p) {
    float x, y, w, h;
    variant_rect(&x, &y, &w, &h);
    if (!p->ptr_valid || p->px < x || p->px > x + w || p->py < y || p->py > y + h) return 0;
    return p->px < x + 60 ? -1 : p->px > x + w - 60 ? 1 : 2;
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
    sfx_play(SFX_UI_CAROUSEL, 0.6f, 1.0f + 0.05f * dir, 0);
    // a new way to play needs everyone to look again
    for (int k = 0; k < s->count; k++)
        if (s->human[k] && k != who) set_ready(k, false, true);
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
        if (!absent(i) || !flow_step_in(i, BTN_A | BTN_B | BTN_HOME)) continue;
        sfx_play(SFX_UI_TOGGLE, 0.6f, 1.0f + 0.06f * i, 0);
        g_pad[s->pad[i]].down &= ~BTN_A;   // the press that took the seat does not say ready too
        break;
    }
    bool open = t > 0.45f / speed();
    // someone picks up another remote between two games: a cpu makes room
    int seat = flow_cpu_seat();
    if (open && flow_spare(BTN_A) >= 0) {
        if (flow_sit_down(BTN_A)) {
            set_ready(seat, false, true);
            sfx_play(SFX_UI_TOGGLE, 0.6f, 1.0f + 0.06f * seat, 0);
            g_pad[s->pad[seat]].down &= ~BTN_A;
        } else sfx_play(SFX_UI_ERROR, 0.35f, 1, 0);
    }
    for (int i = 0; i < s->count; i++) {
        if (!s->human[i]) {
            if (t > s_cpu_at[i]) set_ready(i, true, false);
            continue;
        }
        const Pad* p = &g_pad[s->pad[i]];
        if (!p->connected) { set_ready(i, false, true); continue; }
        if (p->down & (BTN_B | BTN_HOME)) {
            if (s_ready[i]) { set_ready(i, false, false); continue; }
            if (g_flow.party) {
                ui_confirm_open(&s_quit, "Quit the party?", "Everyone's party points will be lost.", "Quit Party", "Cancel", true);
            } else {
                sfx_play(SFX_UI_BACK, 0.6f, 1, 0);
                app_goto(&scene_freeplay);
            }
            return;
        }
        if (!open || s_ready[i]) continue;
        int on = variant_shown() ? over_variant(p) : 0, dir = 0;
        if (p->down & (BTN_LEFT | BTN_MINUS)) dir = -1;
        else if (p->down & (BTN_RIGHT | BTN_PLUS)) dir = 1;
        else if ((p->down & BTN_A) && on) dir = on < 0 ? -1 : 1;
        if (dir && variant_shown()) variant_step(i, dir);
        else if (p->down & BTN_A) set_ready(i, true, false);
    }
    if (all_ready()) {
        s_go_t = app_time();
        sfx_play(SFX_UI_CONFIRM, 0.8f, 1, 0);
    }
}

// ---------------------------------------------------------------- how to play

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
        case BTN_GLYPH_POINTER: dx = sinf(t * 1.6f) * 4; break;
        case BTN_GLYPH_SHAKE: dx = ph < 0.5f ? sinf(ph * 40) * 2.5f : 0; break;
        case BTN_GLYPH_TILT: dx = sinf(t * 1.4f) * 3; break;
        case BTN_GLYPH_DPAD: break;
        default:
            if (ph < 0.16f) { float k = sinf(ph / 0.16f * PI_F); sc = 1 - 0.1f * k; dy = 1.5f * k; }
            break;
    }
    d2_button_glyph(g, cx + dx, cy + dy, s * sc);
}

// splits the leading glyphs off a line; returns how many there are
static int split(const char* line, int glyph[3], const char** words) {
    int n = 0, l, g;
    while (n < 3 && (g = parse_glyph(line, &l)) >= 0) {
        glyph[n++] = g;
        line += l;
        while (*line == ' ') line++;
    }
    *words = line;
    return n;
}

void howto_draw(const GameDef* g, float x, float y, float w, float h, float size, float t, float a, bool still) {
    int gl[3], rows = 0, icons = 1;
    const char* words;
    for (int i = 0; i < 4; i++) if (g->howto[i]) { int n = split(g->howto[i], gl, &words); if (n > icons) icons = n; rows++; }
    float col = 30 + icons * 38, room = w - col - 14;
    for (int i = 0; i < 4; i++) {
        if (!g->howto[i]) continue;
        split(g->howto[i], gl, &words);
        float tw = hud_glyph_text_width(words, size);
        if (tw > room) size *= room / tw;
    }
    float rh = h / maxf(1, rows);
    for (int i = 0, r = 0; i < 4; i++) {
        if (!g->howto[i]) continue;
        float ra = saturate((t - r * 0.1f) / 0.25f) * a, dx = (1 - ease_out_cubic(ra)) * -14, cy = y + (r + 0.5f) * rh;
        int n = split(g->howto[i], gl, &words);
        if (ra > 0) {
            float was = d2_glyph_alpha(ra);
            for (int k = 0; k < n; k++) anim_glyph(gl[k], x + 32 + k * 38 + dx, cy, 30, still ? 1 : app_time() + i * 0.5f);
            d2_glyph_alpha(was);
            // a row without a glyph is marked with a short accent dash
            if (!n) d2_rect(x + 25 + dx, cy - 1.5f, 14, 3, ui_fade(UI_ACCENT, ra));
            hud_glyph_text(words, x + col + dx, cy, size, ALIGN_LEFT, ui_fade(UI_INK, ra), NO_OUTLINE);
        }
        if (++r < rows) d2_rect(x + 18, y + r * rh, w - 36, 1, ui_fade(UI_LINE, ra));
    }
}

// ---------------------------------------------------------------- drawing

static void draw_variant(float a) {
    const GameDef* g = flow_game();
    const MatchSetup* s = &g_flow.setup;
    const GameVariant* v = &g->variants[clampi(s->variant, 0, 15)];
    float x, y, w, h;
    variant_rect(&x, &y, &w, &h);
    ui_target("intro.mode", x, y, w, h);
    int hot = 0;
    for (int i = 0; i < s->count; i++) {
        int o = s->human[i] && !s_ready[i] ? over_variant(&g_pad[s->pad[i]]) : 0;
        if (o) hot = o;
    }
    for (int k = 0; k < 2; k++) s_arrow_hot[k] = approach(s_arrow_hot[k], hot == (k ? 1 : -1) || (k && hot == 2) ? 1 : 0, 18);
    float sk = 9, dx = (1 - ease_out_cubic(a)) * -30;
    ui_skew_shadow(x + dx, y, w - sk, h, sk, a);
    d2_skew_rect_grad(x + dx, y, w - sk, h, sk, ui_fade(UI_DARK2, a), ui_fade(UI_DARK, a));
    // the arrows step toward the side they were pressed on, and the new name comes in from there
    float k = ease_out_cubic(saturate((app_time() - s_var_t) / 0.24f)), push = (1 - k) * 4 * s_var_dir;
    ui_plate(x + 12 + dx + (s_var_dir < 0 ? push : 0), y + 6, 30, h - 12, UI_PREV, true, true, s_arrow_hot[0], a);
    ui_plate(x + w - 42 + dx + (s_var_dir > 0 ? push : 0), y + 6, 30, h - 12, UI_NEXT, true, true, s_arrow_hot[1], a);
    // every name in one size and the notes in one column, so nothing jumps while stepping through
    const char* names[16];
    int n = 0;
    float nw = 0;
    while (n < 16 && g->variants[n].name) { names[n] = g->variants[n].name; n++; }
    float size = ui_row_display_fit(names, n, 22, w * 0.3f);
    for (int i = 0; i < n; i++) nw = maxf(nw, ui_display_width(names[i], size));
    float nx = x + 58 + dx + (1 - k) * 16 * s_var_dir, tx = nx + nw + 18, room = x + w - 54 - (x + 58 + nw + 18);
    ui_display(v->name, nx, y + h * 0.5f, size, ALIGN_LEFT, ui_fade(WHITE, a * k), NO_OUTLINE);
    d2_skew_rect(x + 58 + dx + nw + 5, y + 10, 2, h - 20, 4, ui_fade(rgba(255, 255, 255, 70), a));
    if (!v->note) return;
    int lines = ui_wrap_count(v->note, 14, room);
    float ts = lines > 2 ? 12 : 14, lh = ts + 2;
    lines = lines > 1 ? 2 : 1;
    ui_wrap_n(v->note, tx, y + h * 0.5f - (lines - 1) * lh * 0.5f, ts, room, lh, ALIGN_LEFT, ui_fade(rgba(255, 255, 255, 215), a * k), 2);
}

// a solo player sees what there is to beat where the others would stand
void goals_draw(const GameDef* g, float x, float y, float w, float rh, float t, int from) {
    Medal md = progress_medal(g->id), next = md >= MEDAL_PLATINUM ? MEDAL_PLATINUM : (Medal)(md + 1);
    // playing alone, the next medal is the first with a target to reach: the others are won in a match
    while (next < MEDAL_PLATINUM && progress_target(g->id, next) < 0) next++;
    int rec = save_record(g->id), target = progress_target(g->id, next);
    char best[24] = "None yet", goal[24], cap[24];
    if (rec >= 0) ui_fmt_record(best, sizeof best, g, rec);
    if (md == next) snprintf(goal, sizeof goal, "All medals");
    else ui_fmt_record(goal, sizeof goal, g, target);
    snprintf(cap, sizeof cap, md == next ? "Complete" : "Next: %s", progress_medal_name(next));
    // the medal beside it says the rest when the card is narrow
    if (md != next && ui_caps_width(cap, 11) > w - 72 - 14) snprintf(cap, sizeof cap, "%s", progress_medal_name(next));
    const char* text[] = {best, goal};
    float size = ui_row_fit(text, 2, 17, w - 72 - 14);
    for (int k = from; k < 2; k++, y += rh) {
        float a = saturate((t - 0.32f - k * 0.07f) / 0.25f), cy = y + rh * 0.5f;
        Medal show = k ? next : md;
        d2_rect(x + 14, y, w - 28, 1, ui_fade(UI_LINE, a));
        if (show == MEDAL_NONE) {
            d2_circle(x + 44, cy, 12, ui_fade(UI_LINE, a));
            d2_star(x + 44, cy, 7, 0, ui_fade(WHITE, a));
        } else if (a > 0.4f) progress_draw_medal(show, x + 44, cy + 4, 25, app_time() * 0.5f + k);
        ui_caps(k ? cap : ui_record_name(g), x + 72, cy - 10, 11, ALIGN_LEFT, ui_fade(UI_INK_SOFT, a));
        text_draw(text[k], x + 72, cy + 8, size, ALIGN_LEFT, ui_fade(UI_INK, a), NO_OUTLINE);
    }
}

static void draw_lineup(float x, float y, float w, float h, float t) {
    const MatchSetup* s = &g_flow.setup;
    bool solo = s->count == 1;
    ui_tag(solo ? "Player" : "Players", x, y + 12, saturate((t - 0.15f) / 0.25f));
    const char* names[MAX_PLAYERS] = {NULL};
    for (int i = 0; i < s->count; i++) names[i] = s->peb[i].name;
    float size = ui_row_fit(names, s->count, 17, w - 72 - 50), top = y + 46, rh = solo ? (h - 46 - 8) / 3 : minf(52, (h - 46 - 8) / s->count);
    if (solo) goals_draw(flow_game(), x, top + rh, w, rh, t, 0);
    for (int i = 0; i < s->count; i++) {
        float ra = saturate((t - 0.25f - i * 0.07f) / 0.25f), cy = top + (i + 0.5f) * rh, rx = x + 14, nx = rx + 58;
        d2_rect(rx, cy - rh * 0.5f + 5, 4, rh - 10, ui_fade(PLAYER_COLORS[i], ra));
        ui_avatar(&s->peb[i], s_ready[i] ? FACE_HAPPY : FACE_AUTO, rx + 30, cy, minf(solo ? 22 : 18, rh * 0.38f), PLAYER_COLORS[i], ra);
        text_draw(names[i], nx, cy - 8, size, ALIGN_LEFT, ui_fade(UI_INK, ra), NO_OUTLINE);
        char tag[16];
        snprintf(tag, sizeof tag, absent(i) ? "P%d \xb7 no remote" : s->human[i] ? "P%d" : "CPU", i + 1);
        if (room(i)) hud_glyph_text("[A] to join", nx, cy + 11, 13, ALIGN_LEFT, ui_fade(UI_INK_SOFT, ra), NO_OUTLINE);
        else ui_caps(tag, nx, cy + 11, 11, ALIGN_LEFT, ui_fade(absent(i) ? UI_RED : s->human[i] ? PLAYER_COLORS_DARK[i] : UI_INK_SOFT, ra));
        float bw = 32, bh = 22, bx = x + w - bw - 18;
        if (s_ready[i]) {
            float k = ease_out_cubic(saturate((app_time() - s_ready_t[i]) / 0.2f));
            d2_skew_rect(bx - (1 - k) * 10, cy - bh * 0.5f, bw, bh, 5, ui_fade(UI_ACCENT, k * ra));
            ui_check(bx + bw * 0.5f + 2 - (1 - k) * 10, cy, 18, ui_fade(WHITE, k * ra));
        } else if (!absent(i)) {
            for (int d = 0; d < 3; d++) {
                float on = 0.5f + 0.5f * sinf(app_time() * 7 - d * 1.1f);
                d2_circle(bx + 9 + d * 9, cy, 2.5f, ui_fade(color_lerp(UI_BORDER, UI_INK_SOFT, on), ra));
            }
        }
    }
}

static void draw(void) {
    ui_frame_begin();
    const GameDef* g = flow_game();
    const MatchSetup* s = &g_flow.setup;
    bool ws = UI_W > 700, modes = variant_shown();
    float t = app_scene_time() * speed(), m = UI_MX;
    // everyone is in: the card clears the view and the camera sets off for the place
    float off = s_go_t < 0 ? 0 : saturate((app_time() - s_go_t - 0.12f) / 0.36f), away = off * off * UI_W;
    venue_push(off * off);
    ui_backdrop(0.95f * (1 - 0.7f * off));
    if (off > 0) d2_safe_exempt(true);
    GXColor c = g->color;

    // title bar in the game's color. in a party the round sits to its right
    float ba = saturate(t / 0.3f), be = ease_out_cubic(ba), by = BAR_Y, bh = BAR_H, bw = UI_W * 0.8f;
    if (g_flow.party) {
        char buf[32];
        bool last = flow_last_game();
        snprintf(buf, sizeof buf, last ? "Final game" : "Game %d of %d", g_flow.round + 1, g_flow.length);
        float cw = ui_display_width(last ? "Double points" : buf, 20) + 34, cx = UI_W - m - cw - 8;
        bw = minf(bw, cx - 40);
        cx += (1 - be) * 60 + away;
        ui_skew_shadow(cx, by + 8, cw, 36, 8, ba);
        d2_skew_rect(cx, by + 8, cw, 36, 8, ui_fade(UI_DARK, ba));
        ui_display(buf, cx + cw * 0.5f + 4, by + 26, 20, ALIGN_CENTER, ui_fade(WHITE, ba), NO_OUTLINE);
        if (last) {
            d2_skew_rect_grad(cx - 8, by + 48, cw, 30, 7, ui_fade(rgb(255, 214, 84), ba), ui_fade(UI_GOLD, ba));
            ui_display("Double points", cx - 8 + cw * 0.5f + 3, by + 63, 20, ALIGN_CENTER, ui_fade(rgb(80, 48, 0), ba), NO_OUTLINE);
        }
    }
    float bx = -30 - (1 - be) * bw - away;
    ui_skew_shadow(bx, by, bw + 30, bh, 22, ba);
    d2_skew_rect_grad(bx, by, bw + 30, bh, 22, ui_fade(ui_lighten(c, 0.08f), ba), ui_fade(ui_darken(c, 0.24f), ba));
    d2_skew_rect(bx + bw + 40, by, 11, bh, 22, ui_fade(WHITE, ba));
    float is = bh - 24, ix = m + (1 - be) * -200 - away, iy = by + 12, tx = ix + is + 18, room = bw - (m + is + 18) - 8;
    d2_rrect(ix, iy, is, is, 5, rgba(255, 255, 255, (u8)(240 * ba)));
    if (ba > 0.5f) g->draw_icon(ix + is * 0.5f, iy + is * 0.5f, is * 0.78f, app_time());
    float ts = 16;
    // game select sells the game; here everyone needs to know what wins it
    const char* pitch = flow_goal();
    int lines = ui_wrap_count(pitch, ts, room);
    ui_display(g->title, tx, by + (lines > 1 ? 30 : 37), ui_display_fit(g->title, lines > 1 ? 42 : 48, room), ALIGN_LEFT, ui_fade(WHITE, ba), NO_OUTLINE);
    ui_wrap_n(pitch, tx + 2, by + (lines > 1 ? 60 : 71), ts, room, 19, ALIGN_LEFT, ui_fade(rgba(255, 255, 255, 240), ba), 2);

    if (modes) draw_variant(saturate((t - 0.1f) / 0.25f) * (1 - saturate(off * 2)));

    // how to play beside the lineup
    float py = by + bh + 12 + (modes ? MODE_H + 11 : 0), ph = UI_BOTTOM - UI_BTN_H - 12 - py, gap = 12;
    float pa = saturate((t - 0.15f) / 0.25f), pe = ease_out_cubic(pa), lw = ws ? 294 : 194, hw = UI_W - 2 * m - gap - lw;
    float hx = m - (1 - pe) * 40 - away, lx = m + hw + gap + (1 - pe) * 40 + away;
    ui_panel(hx, py, hw, ph, UI_R, pa);
    ui_target("intro.howto", hx, py, hw, ph);
    ui_tag("How to play", hx, py + 12, pa);
    howto_draw(g, hx, py + 44, hw, ph - 50, 19, t - 0.3f, 1, false);
    if (lx < UI_W) {
        ui_panel(lx, py, lw, ph, UI_R, pa);
        draw_lineup(lx, py, lw, ph, t);
    }

    // prompt
    float qa = saturate((t - 0.5f) / 0.25f), qe = ease_out_cubic(qa);
    bool go = s_go_t >= 0, waiting = true;
    int gone = -1;
    for (int i = 0; i < s->count; i++) {
        if (absent(i)) gone = i;
        else if (s->human[i] && !s_ready[i]) waiting = false;
    }
    char lost[48];
    snprintf(lost, sizeof lost, flow_spare(0) >= 0 ? "Press [A] to play as P%d" : "Reconnect P%d's Wii Remote", gone + 1);
    const char* msg = waiting ? (gone >= 0 && !go ? lost : "Waiting for players") : "Press [A] when ready";
    float h = UI_BTN_H, w = maxf(250, hud_glyph_text_width(msg, 19) + 60), y = UI_BOTTOM - h, x = UI_W * 0.5f - w * 0.5f - 5 + (1 - qe) * 50;
    ui_skew_shadow(x, y, w, h, 11, qa);
    if (go) d2_skew_rect_grad(x, y, w, h, 11, ui_fade(UI_ACCENT_LT, qa), ui_fade(UI_ACCENT_DK, qa));
    else d2_skew_rect_grad(x, y, w, h, 11, ui_fade(UI_DARK2, qa), ui_fade(UI_DARK, qa));
    float pulse = 0.84f + 0.16f * sinf(app_time() * 3.0f);
    if (go) ui_display("Here we go", x + w * 0.5f + 5, y + h * 0.5f, 26, ALIGN_CENTER, ui_fade(WHITE, qa), NO_OUTLINE);
    else hud_glyph_text(msg, x + w * 0.5f + 5, y + h * 0.5f, 19, ALIGN_CENTER, ui_fade(WHITE, qa * pulse), NO_OUTLINE);
    if (!go) ui_footer(g_flow.party ? "[B] Quit" : "[B] Back");
    ui_confirm_draw(&s_quit);
    ui_remote_overlays();
    for (int i = 0; i < s->count; i++)
        if (s->human[i]) ui_pointer_slot(s->pad[i], i);
    int spare = flow_cpu_seat() < 0 ? -1 : flow_spare(0);
    if (spare >= 0 && g_pad[spare].ptr_valid) d2_pointer(g_pad[spare].px, g_pad[spare].py, spare, 0, 0.45f);
}

const Scene scene_intro = {"intro", enter, update, draw, NULL};
