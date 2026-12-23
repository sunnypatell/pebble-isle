// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// results: pebs drop onto a beach podium, a ranked scoreboard, record badge,
// then the medal moment and studio unlocks
#include "stage.h"

#include <stdio.h>

typedef struct { int slot, place; float side, fwd, height, land_t; bool landed; float squash; } Seat;
static Seat s_seat[MAX_PLAYERS];
static int s_n;
static float s_t, s_lo, s_hi, s_reveal_end, s_record_t, s_medal_t, s_unlock_t, s_ready_t;
static UiBtn s_btn[2];
static UiNav s_nav;
static char s_unlock[4][40];
static int s_nunlock;
static bool s_shot_medal;
static bool s_solo, s_proud;    // a solo run is only a feat when it brought a medal or a record

static float seat_height(int place) {
    switch (place) { case 1: return 1.0f; case 2: return 0.72f; case 3: return 0.46f; default: return 0; }
}

static PebAnim seat_anim(int place, int count) {
    if (!s_proud) return PEB_WAVE;
    if (place == 1) return PEB_CELEBRATE;
    if (count > 1 && place == count) return PEB_SAD;
    return place == 2 ? PEB_CHEER : PEB_WAVE;
}

static PebFace seat_face(PebAnim a) {
    return a == PEB_CELEBRATE ? FACE_GRIN : a == PEB_SAD ? FACE_SAD : FACE_HAPPY;
}

// the buttons end flush with the board above them
static void layout_buttons(void) {
    float h = UI_BTN_H, y = UI_BOTTOM - h, r = UI_W - UI_MX - h * 0.24f, w0 = g_flow.party ? 210 : UI_W > 700 ? 170 : 150, w1 = UI_W > 700 ? 190 : 160;
    ui_btn(&s_btn[0], "results.next", g_flow.party ? r - w0 : r - w1 - 18 - w0, y, w0, h, -10);
    ui_btn(&s_btn[1], "results.again", g_flow.party ? -1000 : r - w1, y, w1, h, -10);
}

static const char* unlock_kind(UnlockKind k) {
    static const char* names[UNLOCK_KIND_COUNT] = {"hat", "hairstyle", "favorite color", "pair of eyes", "smile"};
    return names[k];
}

static void enter(void) {
    const MatchSetup* s = &g_flow.setup;
    s_n = s->count;
    int order[MAX_PLAYERS];
    for (int i = 0; i < s_n; i++) order[i] = i;
    for (int i = 0; i < s_n; i++)
        for (int j = i + 1; j < s_n; j++)
            if (g_flow.place[order[j]] < g_flow.place[order[i]]) { int t = order[i]; order[i] = order[j]; order[j] = t; }
    static const float sides[4][4] = {{0}, {0, -1.5f}, {0, -1.5f, 1.5f}, {0, -1.5f, 1.5f, 3.0f}};
    float lo = 1e9f, hi = -1e9f;
    for (int k = 0; k < s_n; k++) {
        Seat* st = &s_seat[k];
        st->slot = order[k];
        st->place = g_flow.place[order[k]];
        st->side = sides[s_n - 1][k];
        st->height = seat_height(s_n == 1 ? 1 : st->place);
        st->fwd = 0;
        // whoever has no block stands down in front, closer in
        if (k == 3 && st->height == 0) { st->side = 2.42f; st->fwd = 1.15f; }
        st->land_t = 0.6f + (s_n - 1 - k) * 0.35f;
        st->landed = false;
        st->squash = 0;
        float half = st->height > 0 ? 0.75f : 0.4f;
        lo = minf(lo, st->side - half); hi = maxf(hi, st->side + half);
    }
    s_lo = lo;
    s_hi = hi;
    float first = 0.6f + (s_n - 1) * 0.35f;
    s_reveal_end = first + 0.3f;
    s_record_t = g_flow.new_record ? first + 0.6f : -1;
    // autotest only (medal_demo=1): stage the medal moment on the first result so its
    // presentation is covered even when the bot loses; nothing is saved
    static bool demo_done;
    bool demo = bot_on() && test_get_int("medal_demo", 0) && !demo_done && g_flow.medal == MEDAL_NONE;
    if (demo) { demo_done = true; g_flow.medal = MEDAL_GOLD; test_log("results: medal demo (presentation only)"); }
    s_solo = s_n == 1;
    s_proud = !s_solo || g_flow.new_record || g_flow.medal != MEDAL_NONE;
    if (!s_proud) s_seat[0].height = 0;
    s_medal_t = g_flow.medal != MEDAL_NONE ? first + (g_flow.new_record ? 1.5f : 0.9f) : -1;
    UnlockKind kinds[8];
    int idx[8];
    s_nunlock = 0;
    int nu = g_flow.medal != MEDAL_NONE ? progress_new_unlocks(kinds, idx, 8) : 0;
    for (int i = 0; i < nu && s_nunlock < 4; i++) {
        // merge repeats into "2 new hats unlocked"
        int same = 1;
        bool dup = false;
        for (int j = 0; j < i; j++) dup |= kinds[j] == kinds[i];
        if (dup) continue;
        for (int j = i + 1; j < nu; j++) same += kinds[j] == kinds[i];
        if (same > 1) snprintf(s_unlock[s_nunlock++], sizeof s_unlock[0], kinds[i] == UNLOCK_EYES ? "%d new pairs of eyes" : "%d new %ss", same, unlock_kind(kinds[i]));
        else snprintf(s_unlock[s_nunlock++], sizeof s_unlock[0], "A new %s", unlock_kind(kinds[i]));
    }
    if (demo) {
        snprintf(s_unlock[0], sizeof s_unlock[0], "A new hat");
        snprintf(s_unlock[1], sizeof s_unlock[1], "2 new hairstyles");
        s_nunlock = 2;
    }
    s_unlock_t = s_nunlock ? s_medal_t + 2.5f : -1;
    s_ready_t = s_reveal_end + 0.15f;
    if (s_record_t > 0) s_ready_t = maxf(s_ready_t, s_record_t + 0.6f);
    if (s_medal_t > 0) s_ready_t = maxf(s_ready_t, s_medal_t + 2.3f);
    if (s_unlock_t > 0) s_ready_t = maxf(s_ready_t, s_unlock_t + 0.5f);
    s_t = 0;
    s_shot_medal = false;
    // outside a party one more round is what most people want next
    ui_nav_init(&s_nav, s_btn, 2, !g_flow.party, -1);
    layout_buttons();
    s_btn[1].confirm = true;
    s_nav.fallback = !g_flow.party;
    music_set_tempo(1);
    music_play(MUS_RESULTS);
    fx_clear();
    ui_set_time(venue_time());
    ui_ambience(AMB_BEACH);
    stage_audience(true);
    test_expect(g_flow.has_result, "results entered with a finished match");
}

static bool crossed(float prev, float now, float at) { return at >= 0 && prev < at && now >= at; }

static void update(void) {
    if (bot_on()) bot_tick();
    float prev = s_t;
    s_t += DT;
    const MatchSetup* s = &g_flow.setup;
    bool skipped = false;
    if (!app_transitioning() && s_t < s_ready_t && input_any_down(BTN_A) >= 0 && s_t > 0.25f) {
        // A jumps to the next beat; a medal shows for at least 0.8 s before it can be skipped
        float to = s_ready_t;
        if (s_t < s_reveal_end) to = s_reveal_end;
        if (s_medal_t > 0 && s_t < s_medal_t) to = minf(to, s_medal_t);
        else if (s_medal_t > 0 && s_t < s_medal_t + 0.8f) to = s_t;
        if (to > s_t) {
            s_t = to;
            skipped = true;
        }
        // this press is spent: it must not also press the button it uncovers
        s_nav.mute = 0xf;
    }
    for (int k = 0; k < s_n; k++) {
        Seat* st = &s_seat[k];
        if (!st->landed && s_t >= st->land_t) {
            st->landed = true;
            st->squash = -0.32f;
            V3 p = stage_point(st->side, STAGE_FLOOR + st->height, st->fwd);
            bool win = st->place == 1 && s_proud, human_win = win && s->human[st->slot];
            if (win) world_life_react(human_win ? LIFE_CHEER : LIFE_APPLAUSE);
            if (human_win) fx_burst(FX_CONFETTI, v3_add(p, v3(0, 2.2f, 0)), 40, 5.0f, WHITE, 0.14f);
            // a skip lands everyone at once: only the winner's cue plays
            if (win) sfx_play(human_win ? SFX_FANFARE : SFX_CHEER, 0.75f, 1, 0);
            else if (!skipped) {
                sfx_play(SFX_LAND, 0.7f, 1.0f + 0.05f * k, 0);
                if (s_n > 1 && st->place == s_n) sfx_play(SFX_AWW, 0.45f, 1, 0);
            }
        }
        st->squash = approach(st->squash, 0, 7.0f);
    }
    // a skip can pass several moments at once: the last one it reaches is the one that sounds
    bool rec = crossed(prev, s_t, s_record_t), med = crossed(prev, s_t, s_medal_t), unl = crossed(prev, s_t, s_unlock_t);
    if (med) sfx_play(SFX_UI_WHOOSH, 0.7f, 1.1f, 0);
    else if (unl) sfx_play(SFX_UI_TOAST, 0.75f, 1, 0);
    else if (rec) { sfx_play(SFX_UI_TOAST, 0.7f, 1, 0); sfx_play(SFX_SPARKLE, 0.6f, 1, 0); }
    else if (skipped && prev >= s_reveal_end) sfx_play(SFX_UI_SELECT, 0.6f, 1, 0);
    if (crossed(prev, s_t, s_medal_t + 0.55f)) {
        sfx_play(SFX_FANFARE, 0.9f, 1.05f, 0);
        sfx_play(SFX_SPARKLE, 0.8f, 1, 0);
        const Camera* c = gfx_current_camera();
        V3 f = v3_norm(v3_sub(c->target, c->eye));
        fx_burst(FX_CONFETTI, v3_add(c->eye, v3_add(v3_scale(f, 3.0f), v3(0, 1.6f, 0))), 70, 4.5f, WHITE, 0.09f);
        world_life_react(LIFE_CHEER);
    }

    if (s_t < s_ready_t || app_transitioning()) return;
    layout_buttons();
    int k = ui_nav(&s_nav);
    if (ui_back_pressed(-1)) {
        // party results only go forward: B just answers with a soft no
        if (g_flow.party) sfx_play(SFX_UI_ERROR, 0.35f, 1, 0);
        else { sfx_play(SFX_UI_BACK, 0.6f, 1, 0); k = 0; }
    }
    if (k == 0) {
        // the last game's points stay a secret until the ceremony hands out the places
        if (g_flow.party) app_goto(flow_last_game() ? &scene_ceremony : &scene_standings);
        else app_goto(&scene_freeplay);
    } else if (k == 1) {
        g_flow.rematch = true;
        flow_play(g_flow.game);
    }
    (void)s;
}

static float board_w(void) { return UI_W > 700 ? 324 : 272; }
static float board_y(void) { return UI_TOP; }
#define ROW_H 54.0f
// a solo run is followed by the best and the next medal. a new record says the best on its badge
static int board_rows(void) { return !s_solo ? s_n : g_flow.new_record ? 2 : 3; }

static void draw_scoreboard(const GameDef* g) {
    const MatchSetup* s = &g_flow.setup;
    float pw = board_w();
    float px = UI_W - UI_MX - pw, py = board_y();
    float a = saturate((s_t - 0.3f) / 0.25f), e = ease_out_cubic(a);
    px += (1 - e) * 60;
    // a score that would squeeze the names below a readable size goes under them instead
    const char *names[MAX_PLAYERS], *labs[MAX_PLAYERS];
    for (int k = 0; k < s_n; k++) { names[k] = s->peb[s_seat[k].slot].name; labs[k] = g_flow.res.label[s_seat[k].slot]; }
    float in = s_solo ? 24 : 0, room = pw - 96 + in - 16 - (g_flow.party ? 52 : 0), ns = ui_row_fit(names, s_n, 18, room), nw = 0;
    for (int k = 0; k < s_n; k++) nw = maxf(nw, text_width(names[k], ns));
    float vs = ui_row_display_fit(labs, s_n, 28, maxf(1, room - nw - 14));
    bool under = vs < 19;
    if (under) vs = ui_row_display_fit(labs, s_n, 19, room - 38);
    // header strip
    d2_shadow(px, py + 4, pw, 38 + board_rows() * ROW_H, 2, 16, ui_fade(UI_SHADOW, a));
    d2_skew_rect_grad(px - 6, py, pw + 6, 36, 8, ui_fade(UI_DARK2, a), ui_fade(UI_DARK, a));
    d2_skew_rect(px + pw - 8, py, 8, 36, 8, ui_fade(g->color, a));
    ui_display("Results", px + 14, py + 18, 22, ALIGN_LEFT, ui_fade(WHITE, a), NO_OUTLINE);
    if (g_flow.res.stat_name[0]) ui_caps(g_flow.res.stat_name, px + pw - 24, py + 18, 11, ALIGN_RIGHT, ui_fade(rgba(255, 255, 255, 200), a));
    for (int k = 0; k < s_n; k++) {
        Seat* st = &s_seat[k];
        float ra = saturate((s_t - st->land_t) / 0.22f);
        if (ra <= 0) continue;
        float re = ease_out_cubic(ra);
        int i = st->slot;
        float ry = py + 38 + k * ROW_H, rx = px + (1 - re) * 40, rw = pw;
        bool first = st->place == 1;
        // rows slide in from the right, across the edge, for a fifth of a second
        bool was = d2_safe_exempt(true);
        d2_safe_exempt(was || ra < 1 || e < 1);
        d2_rect(rx, ry, rw, ROW_H - 2, ui_fade(first && s_proud ? rgb(255, 250, 232) : WHITE, ra * 0.97f));
        d2_rect(rx, ry, 5, ROW_H - 2, ui_fade(PLAYER_COLORS[i], ra));
        float cy = ry + ROW_H * 0.5f - 1;
        char pn[4];
        snprintf(pn, sizeof pn, "%d", st->place % 10);
        if (!s_solo) ui_display(pn, rx + 28, cy, 34, ALIGN_CENTER, ui_fade(first ? UI_GOLD_DARK : UI_INK_SOFT, ra), NO_OUTLINE);
        ui_avatar(&s->peb[i], FACE_AUTO, rx + (s_solo ? 44 : 70), cy, 17, PLAYER_COLORS[i], ra);
        char tag[8];
        snprintf(tag, sizeof tag, "P%d", (i + 1) % 10);
        float nx = rx + 96 - in, lx = rx + rw - 14;
        text_draw(names[k], nx, cy - 9, ns, ALIGN_LEFT, ui_fade(UI_INK, ra), NO_OUTLINE);
        ui_caps(s->human[i] ? tag : "CPU", nx, cy + 11, 11, ALIGN_LEFT, ui_fade(s->human[i] ? PLAYER_COLORS_DARK[i] : UI_INK_SOFT, ra));
        if (g_flow.party) {
            char gp[8];
            snprintf(gp, sizeof gp, "+%d", g_flow.gained[i] % 100);
            float ga = saturate((s_t - st->land_t - 0.2f) / 0.2f);
            bool got = g_flow.gained[i] > 0;
            float gw = 40, gx = lx - gw;
            d2_skew_rect(gx, cy - 13, gw, 26, 6, ui_fade(got ? UI_ACCENT : UI_FILL, ga));
            ui_display(gp, gx + gw * 0.5f + 3, cy, 20, ALIGN_CENTER, ui_fade(got ? WHITE : UI_INK_SOFT, ga), NO_OUTLINE);
            lx -= gw + 12;
        }
        ui_display(labs[k], lx, under ? cy + 11 : cy, vs, ALIGN_RIGHT, ui_fade(UI_INK, ra), NO_OUTLINE);
        d2_safe_exempt(was);
    }
    if (!s_solo) return;
    // the medal keeps its own moment: the row under it stays blank until then
    int rows = board_rows() - 1;
    float bt = s_t - s_seat[0].land_t, gt = s_medal_t > 0 ? s_t - s_medal_t - 1.9f : bt;
    float ga = saturate(bt / 0.22f), gx = px + (1 - ease_out_cubic(ga)) * 40;
    if (ga <= 0) return;
    bool was = d2_safe_exempt(true);
    d2_safe_exempt(was || ga < 1 || e < 1);
    d2_rect(gx, py + 38 + ROW_H - 2, pw, rows * ROW_H, ui_fade(WHITE, ga * 0.97f));
    if (gt > 0) goals_draw(g, gx, py + 38 + ROW_H - 2, pw, ROW_H, gt + 0.2f, 2 - rows);
    d2_safe_exempt(was);
}

static void draw_record_badge(const GameDef* g) {
    if (s_record_t < 0 || s_t < s_record_t) return;
    float k = saturate((s_t - s_record_t) / 0.25f), e = ease_out_cubic(k);
    // on 4:3 the medal's caption passes over this spot first
    if (UI_W < 700 && s_medal_t >= 0) k *= 1 - saturate((s_t - s_medal_t) / 0.18f) * (1 - saturate((s_t - s_medal_t - 2.0f) / 0.35f));
    char v[24];
    ui_fmt_record(v, sizeof v, g, g_flow.res.record_score);
    float pw = board_w(), px = UI_W - UI_MX - pw, y = board_y() + 38 + board_rows() * ROW_H + 10;
    float h = 36;
    float x = px + (1 - e) * 50;
    bool was = d2_safe_exempt(true);
    d2_safe_exempt(was || k < 1);   // slides in from the right, across the edge
    ui_skew_shadow(x - 6, y, pw + 6, h, 9, k);
    d2_skew_rect_grad(x - 6, y, pw + 6, h, 9, ui_fade(rgb(255, 214, 84), k), ui_fade(UI_GOLD, k));
    d2_star(x + 22, y + h * 0.5f, 10, 0, ui_fade(WHITE, k));
    float vw = ui_display_width("New record", 23);
    ui_display("New record", x + 40, y + h * 0.5f, 23, ALIGN_LEFT, ui_fade(rgb(80, 48, 0), k), NO_OUTLINE);
    ui_display(v, x + pw - 16, y + h * 0.5f, ui_display_fit(v, 23, pw - 40 - vw - 34), ALIGN_RIGHT, ui_fade(rgb(80, 48, 0), k), NO_OUTLINE);
    d2_safe_exempt(was);
}

// the medal comes to rest on a plate at the far end of the title bar, clear of everything in both aspects
static void medal_plate(const char* name, float* x, float* y, float* w) {
    *w = ui_display_width(name, 21) + 62;
    *x = UI_W - UI_MX - *w - 8;
    *y = UI_SAFE_Y + 5;
}

static void draw_medal_moment(const GameDef* g) {
    if (s_medal_t < 0 || s_t < s_medal_t) return;
    float t = s_t - s_medal_t;
    float t_out = 2.0f;
    char name[32];
    snprintf(name, sizeof name, "%s medal", progress_medal_name(g_flow.medal));
    float mx, my, mw, pa = saturate((t - t_out - 0.12f) / 0.22f);
    medal_plate(name, &mx, &my, &mw);
    float ex = mx + 26, ey = my + 20;
    if (pa > 0) {
        float in = (1 - ease_out_cubic(pa)) * 24;
        ui_skew_shadow(mx + in, my, mw, 36, 9, pa);
        d2_skew_rect(mx + in, my, mw, 36, 9, ui_fade(UI_DARK, pa));
        ui_display(name, mx + 46 + in, my + 18, 21, ALIGN_LEFT, ui_fade(WHITE, pa), NO_OUTLINE);
    }
    if (t < t_out + 0.35f) {
        float a = saturate(t / 0.18f) * (1 - saturate((t - t_out) / 0.35f));
        d2_rect(0, 0, UI_W, UI_H, rgba(8, 14, 26, (u8)(190 * a)));
        float fly = ease_out_cubic(saturate(t / 0.45f));
        float land = saturate((t - 0.42f) / 0.25f);
        float cx = UI_W * 0.5f, cy = lerpf(-90, 190, fly);
        float size = 130 * (1 + 0.06f * sinf(land * PI_F));
        float shrink = ease_in_out(saturate((t - t_out) / 0.35f));
        cx = lerpf(cx, ex, shrink);
        cy = lerpf(cy, ey, shrink);
        size = lerpf(size, 30, shrink);
        if (land > 0) {
            float ra = (1 - shrink) * land;
            float bw = UI_W * ease_out_cubic(land);
            d2_skew_rect_grad(UI_W * 0.5f - bw * 0.5f - 14, 278, bw + 14, 64, 14, ui_fade(UI_ACCENT, ra), ui_fade(UI_ACCENT_DK, ra));
            d2_rect(UI_W * 0.5f - bw * 0.5f, 283, bw, 2, rgba(255, 255, 255, (u8)(130 * ra)));
            d2_rect(UI_W * 0.5f - bw * 0.5f, 335, bw, 2, rgba(255, 255, 255, (u8)(130 * ra)));
        }
        progress_draw_medal(g_flow.medal, cx, cy, size, app_time() * 1.2f);
        if (land > 0 && shrink < 1) {
            float ca = ease_out_cubic(saturate((t - 0.5f) / 0.3f)) * (1 - shrink);
            ui_display(name, UI_W * 0.5f - (1 - ca) * 30, 310, 46, ALIGN_CENTER, ui_fade(WHITE, ca), NO_OUTLINE);
            ui_caps(g->title, UI_W * 0.5f, 362, 13, ALIGN_CENTER, ui_fade(WHITE, ca));
            char st[24];
            snprintf(st, sizeof st, "%d / %d", progress_stars(), progress_max_stars());
            float sw = ui_display_width(st, 22) + 50, sx = UI_W * 0.5f - sw * 0.5f, sy = 382;
            d2_skew_rect(sx, sy, sw, 32, 7, ui_fade(WHITE, ca));
            d2_star(sx + 22, sy + 16, 9, 0, ui_fade(UI_GOLD, ca));
            ui_display(st, sx + 36, sy + 16, 22, ALIGN_LEFT, ui_fade(UI_INK, ca), NO_OUTLINE);
            if (!s_shot_medal && t > 1.0f && bot_on()) { s_shot_medal = true; test_shot("medal_moment"); }
        }
    } else {
        progress_draw_medal(g_flow.medal, ex, ey, 30, app_time() * 0.5f);
    }
}

static void draw_unlocks(void) {
    if (s_unlock_t < 0 || s_t < s_unlock_t) return;
    float k = saturate((s_t - s_unlock_t) / 0.25f), e = ease_out_cubic(k);
    // as wide as its longest line, which always fits beside the buttons
    float w = 172, h = 46 + s_nunlock * 22;
    for (int i = 0; i < s_nunlock; i++) w = maxf(w, text_width(s_unlock[i], 15) + 32);
    float x = UI_MX - (1 - e) * 40, y = UI_BOTTOM - h, lh = 22;
    if (s_solo) {
        // the one block stands where the card would go: under the board instead
        if (s_nunlock > 3) { lh = 19; h -= 12; }
        x = UI_W - UI_MX - board_w() + (1 - e) * 40;
        y = UI_BOTTOM - UI_BTN_H - 10 - h;
    }
    d2_safe_exempt(k < 1);   // it slides in from the edge
    ui_panel(x, y, w, h, UI_R, k);
    d2_skew_rect(x - 4, y + 10, 150, 24, 6, ui_fade(UI_ACCENT, k));
    ui_display("New in Peb Studio", x + 11, y + 22, 18, ALIGN_LEFT, ui_fade(WHITE, k), NO_OUTLINE);
    for (int i = 0; i < s_nunlock; i++)
        text_draw(s_unlock[i], x + 16, y + 51 + i * lh, 15, ALIGN_LEFT, ui_fade(UI_INK, k), NO_OUTLINE);
    d2_safe_exempt(false);
}

static void draw(void) {
    ui_frame_begin();
    const GameDef* g = flow_game();
    const MatchSetup* s = &g_flow.setup;
    float intro = ease_out_cubic(saturate(s_t / 1.2f)), center = (s_lo + s_hi) * 0.5f;
    // the podium fills what the board leaves free. a wider lens on 4:3, not more distance: further back
    // the camera stands under the parasols
    float x0 = UI_MX * 0.8f, x1 = UI_W - UI_MX - board_w() - 16, fov = UI_W > 700 ? 36 : 49.5f;
    float ppu = minf((x1 - x0) / (s_hi - s_lo + 0.2f), 104);
    float dist = (UI_H * 0.5f) / (ppu * tanf(fov * PI_F / 360.0f));
    V3 target = stage_point(center + (UI_W - x0 - x1) * 0.5f / ppu, STAGE_FLOOR + 112 / ppu, 0);
    PebPose poses[MAX_PLAYERS];
    V3 feet[MAX_PLAYERS];
    bool here[MAX_PLAYERS];
    for (int k = 0; k < s_n; k++) {
        Seat* st = &s_seat[k];
        PebPose* pose = &poses[k];
        float drop0 = st->land_t - 0.4f;
        here[k] = s_t >= drop0;
        pose_reset(pose);
        feet[k] = stage_point(st->side, STAGE_FLOOR + st->height, st->fwd);
        if (!st->landed) {
            float u = saturate((s_t - drop0) / 0.4f);
            feet[k].y += 3.2f * (1 - u * u);
            pose->anim = PEB_FALL;
            pose->t = s_t - drop0;
        } else {
            pose->anim = seat_anim(st->place, s_n);
            pose->t = s_t - st->land_t;
            if (st->place == 1 && s_proud) {
                float since = s_t - st->land_t, ph = fmodf(since, 1.6f);
                float hop = since < 1.8f ? 0.2f * fabsf(sinf(since * 5.2f)) * (1 - since / 1.8f) : (ph < 0.42f ? 0.13f * sinf(ph / 0.42f * PI_F) : 0);
                feet[k].y += hop;
            }
            pose->face = seat_face(pose->anim);
            pose->squash = st->squash;
        }
    }
    stage_shadow_begin(center, 1.75f + (s_n - 1) * 0.6f);
    for (int k = 0; k < s_n; k++) {
        stage_draw_block(s_seat[k].side, s_seat[k].height, s_n == 1 ? 1 : s_seat[k].place);
        if (here[k]) stage_draw_figure(feet[k]);
    }
    stage_shadow_end();
    Camera c;
    // it settles, then leans in on the winner
    float won = ease_in_out(saturate((s_t - s_reveal_end + 0.2f) / 1.6f));
    stage_camera(&c, target, dist * (lerpf(1.24f, 1.05f, intro) - 0.05f * won), lerpf(2.6f, 0.2f, intro),
                 lerpf(0.4f, 0, intro) + 0.02f * sinf(app_time() * 0.25f), fov);
    gfx_camera(&c);
    stage_draw_world();
    for (int k = 0; k < s_n; k++) stage_draw_block(s_seat[k].side, s_seat[k].height, s_n == 1 ? 1 : s_seat[k].place);
    float tag_x[MAX_PLAYERS], tag_y[MAX_PLAYERS];
    bool tag_ok[MAX_PLAYERS];
    for (int k = 0; k < s_n; k++) {
        Seat* st = &s_seat[k];
        tag_ok[k] = false;
        if (!here[k]) continue;
        V3 base = stage_point(st->side, STAGE_FLOOR + st->height, st->fwd), p = feet[k];
        const PebPose* pose = &poses[k];
        Mtx m;
        mtx_trs(m, p, stage_yaw_to_camera(p) + (pose->anim == PEB_SAD ? 0.3f : 0), v3(1, 1, 1));
        gfx_shadow_blob(base, 0.4f, 0.5f * (1 - saturate((p.y - base.y) / 3.2f)));
        peb_draw(&s->peb[st->slot], pose, m);
        if (st->landed) tag_ok[k] = gfx_project(v3_add(base, v3(0, peb_height(&s->peb[st->slot]) + 0.25f, 0)), &tag_x[k], &tag_y[k]);
    }
    world_draw_sea(0);
    fx_draw();
    d2_begin();
    // who is who on the podium
    labels_begin();
    for (int k = 0; k < s_n; k++) {
        if (!tag_ok[k]) continue;
        int i = s_seat[k].slot;
        char t[24];
        // the board spells out long names; up here they would only cover each other
        if (s->human[i]) snprintf(t, sizeof t, text_width(s->peb[i].name, 15) > (UI_W < 700 && s_seat[k].side > 2 ? 42 : 80) ? "P%d" : "P%d %s", i + 1, s->peb[i].name);
        else snprintf(t, sizeof t, "%s", s->peb[i].name);
        float la = saturate((s_t - s_seat[k].land_t - 0.15f) / 0.25f);
        labels_add(i, tag_x[k], tag_y[k], t, s->human[i] ? PLAYER_COLORS_DARK[i] : rgb(60, 70, 88), WHITE, s_seat[k].place == 1 ? 2 : 1, la);
    }
    labels_draw();
    ui_header(g->title, "Results");
    draw_scoreboard(g);
    draw_record_badge(g);
    if (s_t >= s_ready_t) {
        s_btn[0].hide = s_btn[1].hide = 1 - saturate((s_t - s_ready_t) / 0.2f);
        if (g_flow.party) ui_button(&s_btn[0], flow_last_game() ? "Final Results" : "Continue", UI_PRIMARY, BTN_GLYPH_A, s_nav.focus == 0);
        else {
            ui_button(&s_btn[0], "Games", UI_SECONDARY, BTN_GLYPH_B, s_nav.focus == 0);
            ui_button(&s_btn[1], "Play Again", UI_PRIMARY, BTN_GLYPH_A, s_nav.focus == 1);
        }
    }
    draw_unlocks();
    draw_medal_moment(g);
    if (s_t >= s_ready_t) ui_pointers(-1);
}

static void leave(void) {
    fx_clear();
    stage_audience(false);
}

const Scene scene_results = {"results", enter, update, draw, leave};
