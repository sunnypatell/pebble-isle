// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// party mode: standings between games and the champion ceremony
#include "stage.h"

#include <stdio.h>

// ---------------------------------------------------------------- standings

static int s_old_rank[MAX_PLAYERS], s_new_rank[MAX_PLAYERS];
static UiBtn s_sbtn[1];
static UiNav s_snav;
static bool s_tick[MAX_PLAYERS], s_reorder_sfx, s_told;
static float s_st;              // the standings' own clock: A takes it to the end
static char s_news[64];
static int s_news_of;
static bool s_news_pair;
#define S_END 2.05f

// the table before this game goes by the wins before it
static int wins_at(const int* pts, int i) { return g_flow.wins[i] - (pts == g_flow.prev_points && g_flow.place[i] == 1); }

static bool ahead(const int* pts, int j, int i) {
    return pts[j] > pts[i] || (pts[j] == pts[i] && wins_at(pts, j) > wins_at(pts, i));
}

// row order (unique, stable by seat) and the shown rank (ties share it)
static void rank_by(const int* pts, int* rank_out) {
    int n = g_flow.setup.count;
    for (int i = 0; i < n; i++) {
        int r = 0;
        for (int j = 0; j < n; j++)
            if (ahead(pts, j, i) || (!ahead(pts, i, j) && j < i)) r++;
        rank_out[i] = r;
    }
}

static int shown_rank(const int* pts, int i) {
    int r = 0;
    for (int j = 0; j < g_flow.setup.count; j++) r += ahead(pts, j, i);
    return r;
}

static int leaders(const int* pts, int* first) {
    int k = 0;
    for (int i = g_flow.setup.count - 1; i >= 0; i--) if (shown_rank(pts, i) == 0) { k++; *first = i; }
    return k;
}

// the one thing worth saying about this table
static void news(void) {
    static const char* const place[] = {"first", "second", "third"};
    const int *was = g_flow.prev_points, *now = g_flow.points;
    int n = g_flow.setup.count, a = 0, b = 0, k0 = leaders(was, &b), k = leaders(now, &a), up = 0, who = -1;
    const Peb* peb = g_flow.setup.peb;
    s_news_of = a;
    s_news_pair = k == 2;
    if (k == 2) {
        int c = a + 1;
        while (shown_rank(now, c)) c++;
        snprintf(s_news, sizeof s_news, "%s and %s lead", peb[a].name, peb[c].name);
    } else if (k > 2) {
        snprintf(s_news, sizeof s_news, k == n ? "All tied" : "Three share the lead");
    } else if (shown_rank(was, a) > 0 || !was[a]) {
        snprintf(s_news, sizeof s_news, "%s takes the lead", peb[a].name);
    } else if (k0 > 1) {
        snprintf(s_news, sizeof s_news, "%s pulls ahead", peb[a].name);
    } else {
        for (int i = 0; i < n; i++) {
            int d = shown_rank(was, i) - shown_rank(now, i);
            if (d > up) { up = d; who = i; }
        }
        int lead = 99;
        for (int i = 0; i < n; i++) if (i != a && now[a] - now[i] < lead) lead = now[a] - now[i];
        if (who >= 0) snprintf(s_news, sizeof s_news, "%s climbs to %s", peb[s_news_of = who].name, place[clampi(shown_rank(now, who), 0, 2)]);
        else if (lead > 0) snprintf(s_news, sizeof s_news, "%s leads by %d point%s", peb[a].name, lead, lead == 1 ? "" : "s");
        else snprintf(s_news, sizeof s_news, "%s has more wins", peb[a].name);
    }
}

static int s_round;     // the game these standings follow: the flow moves on while the screen still fades

static void s_enter(void) {
    s_round = g_flow.round;
    ui_whoosh();
    ui_ambience(AMB_MENU);
    rank_by(g_flow.prev_points, s_old_rank);
    rank_by(g_flow.points, s_new_rank);
    for (int i = 0; i < MAX_PLAYERS; i++) s_tick[i] = false;
    s_reorder_sfx = s_told = false;
    s_st = 0;
    news();
    ui_btn(&s_sbtn[0], "standings.next", UI_W - UI_MX - UI_BTN_H * 0.24f - 220, UI_BOTTOM - UI_BTN_H, 220, UI_BTN_H, 1.2f);
    ui_nav_init(&s_snav, s_sbtn, 1, 0, -1);
    s_sbtn[0].confirm = true;
    s_snav.fallback = 0;
    ui_music(MUS_MENU);
    int total = 0;
    for (int i = 0; i < g_flow.setup.count; i++) total += g_flow.points[i];
    test_expect(total >= 0, "party points are non-negative");
    test_log("standings after round %d/%d: total points %d", g_flow.round + 1, g_flow.length, total);
}

static void s_update(void) {
    if (bot_on()) bot_tick();
    float t = s_st += DT;
    if (!app_transitioning() && t > 0.25f && t < S_END && input_any_down(BTN_A) >= 0) {
        t = s_st = S_END;
        s_snav.mute = 0xf;
        // one cue for everything it passed
        for (int i = 0; i < g_flow.setup.count; i++) s_tick[i] = true;
        s_reorder_sfx = true;
    }
    for (int i = 0; i < g_flow.setup.count; i++) {
        if (!s_tick[i] && t > 0.45f + s_new_rank[i] * 0.08f && g_flow.gained[i] > 0) {
            s_tick[i] = true;
            sfx_play(SFX_COIN, 0.45f, 1.0f + 0.05f * i, 0);
        }
    }
    if (!s_reorder_sfx && t > 1.1f) {
        s_reorder_sfx = true;
        bool moved = false;
        for (int i = 0; i < g_flow.setup.count; i++) moved |= s_old_rank[i] != s_new_rank[i];
        if (moved) sfx_play(SFX_UI_MOVE, 0.5f, 1, 0);
    }
    if (!s_told && t > S_END) {
        s_told = true;
        sfx_play(SFX_UI_TOAST, 0.45f, 1, 0);
    }
    if (app_transitioning() || app_scene_time() < 1.2f) return;
    if (ui_back_pressed(-1)) sfx_play(SFX_UI_ERROR, 0.35f, 1, 0);
    if (ui_nav(&s_snav) == 0) {
        g_flow.round++;
        flow_play(g_flow.order[g_flow.round]);
    }
}

static void s_draw(void) {
    ui_frame_begin();
    const MatchSetup* s = &g_flow.setup;
    float t = s_st;
    ui_backdrop(0.95f);
    char sub[40];
    snprintf(sub, sizeof sub, "After game %d of %d", s_round + 1, g_flow.length);
    ui_header("Standings", sub);
    float m = UI_MX;
    // the news sits at the far end of the title bar, in what room the title leaves
    float room = UI_W - 2 * m - ui_display_width("Standings", 30) - text_width(sub, 16) - 164;
    // two long names don't fit on a 4:3 set
    const char* line = s_news_pair && ui_display_fit(s_news, 21, room) < 13 ? "Two share the lead" : s_news;
    float wsz = ui_display_fit(line, 21, room);
    float wa = saturate((t - S_END) / 0.25f), ww = ui_display_width(line, wsz) + 40, wx = UI_W - m - ww - 8 + (1 - ease_out_cubic(wa)) * 24;
    if (wa > 0 && wsz >= 13) {
        ui_skew_shadow(wx, UI_SAFE_Y + 5, ww, 36, 9, wa);
        d2_skew_rect(wx, UI_SAFE_Y + 5, ww, 36, 9, ui_fade(UI_DARK, wa));
        d2_skew_rect(wx - 14, UI_SAFE_Y + 5, 8, 36, 9, ui_fade(PLAYER_COLORS[s_news_of], wa));
        ui_display(line, wx + ww * 0.5f + 4, UI_SAFE_Y + 23, wsz, ALIGN_CENTER, ui_fade(WHITE, wa), NO_OUTLINE);
    }
    float pw = UI_W - 2 * m, rowh = 66;
    float px = m, py = UI_TOP;
    bool ws = UI_W > 700;
    float pa = ui_appear(0.04f), pe = ease_out_cubic(pa);
    int maxpts = 4 * g_flow.length + 4;
    float grow = ease_in_out(saturate((t - 0.55f) / 0.8f));
    float reorder = ease_in_out(saturate((t - 1.6f) / 0.45f));
    // column heads
    d2_skew_rect_grad(px - 6 + (1 - pe) * 60, py, pw + 6, 30, 7, ui_fade(UI_DARK2, pa), ui_fade(UI_DARK, pa));
    ui_caps("Rank", px + 14 + (1 - pe) * 60, py + 15, 12, ALIGN_LEFT, ui_fade(rgba(255, 255, 255, 210), pa));
    ui_caps("Player", px + 70 + (1 - pe) * 60, py + 15, 12, ALIGN_LEFT, ui_fade(rgba(255, 255, 255, 210), pa));
    ui_caps("Points", px + pw - 16 + (1 - pe) * 60, py + 15, 12, ALIGN_RIGHT, ui_fade(rgba(255, 255, 255, 210), pa));
    const char* names[MAX_PLAYERS] = {NULL};
    for (int i = 0; i < s->count; i++) names[i] = s->peb[i].name;
    float nsize = ui_row_fit(names, s->count, 19, ws ? 160 : 126);
    for (int i = 0; i < s->count; i++) {
        float ra = saturate((t - 0.1f - s_old_rank[i] * 0.06f) / 0.25f);
        if (ra <= 0) continue;
        float re = ease_out_cubic(ra);
        float rank = lerpf((float)s_old_rank[i], (float)s_new_rank[i], reorder);
        float ry = py + 34 + rank * rowh, rx = px + (1 - re) * 50, rw = pw;
        float cy = ry + rowh * 0.5f - 1;
        int shown = shown_rank(reorder > 0.5f ? g_flow.points : g_flow.prev_points, i);
        bool lead = shown == 0 && t > 0.55f;
        bool moving = s_old_rank[i] != s_new_rank[i] && reorder > 0 && reorder < 1;
        d2_shadow(rx, ry + 3, rw, rowh - 4, 2, 10, ui_fade(rgba(0, 16, 40, 40), ra));
        d2_rect(rx, ry, rw, rowh - 4, ui_fade(lead ? rgb(255, 250, 232) : WHITE, ra * 0.97f));
        if (moving) ui_outline(rx, ry, rw, rowh - 4, 2, 2, ui_fade(UI_ACCENT, ra));
        d2_rect(rx, ry, 5, rowh - 4, ui_fade(PLAYER_COLORS[i], ra));
        char rk[4];
        snprintf(rk, sizeof rk, "%d", (shown + 1) % 10);
        ui_display(rk, rx + 32, cy, 38, ALIGN_CENTER, ui_fade(lead ? UI_GOLD_DARK : UI_INK_SOFT, ra), NO_OUTLINE);
        PebFace f = (grow > 0.9f && lead) ? FACE_HAPPY : FACE_AUTO;
        ui_avatar(&s->peb[i], f, rx + 84, cy, 21, PLAYER_COLORS[i], ra);
        // game wins decide equal points, so they are on show beside the seat
        char tag[24];
        int won = g_flow.wins[i] - (reorder <= 0.5f && g_flow.place[i] == 1);
        int o = s->human[i] ? snprintf(tag, sizeof tag, "P%d", i + 1) : snprintf(tag, sizeof tag, "CPU");
        snprintf(tag + o, sizeof tag - o, " \xb7 %d win%s", won, won == 1 ? "" : "s");
        text_draw(names[i], rx + 116, cy - 9, nsize, ALIGN_LEFT, ui_fade(UI_INK, ra), NO_OUTLINE);
        ui_caps(tag, rx + 116, cy + 13, 11, ALIGN_LEFT, ui_fade(PLAYER_COLORS_DARK[i], ra));
        // angled bar chart
        float bx = rx + (ws ? 292 : 254), bw = rw - (bx - rx) - (ws ? 146 : 132), bh = 20;
        float v = lerpf((float)g_flow.prev_points[i], (float)g_flow.points[i], grow);
        d2_skew_rect(bx, cy - bh * 0.5f, bw, bh, 6, ui_fade(UI_FILL, ra));
        if (v > 0) {
            float fw = maxf(10, bw * v / maxf(1, (float)maxpts));
            d2_skew_rect_grad(bx, cy - bh * 0.5f, fw, bh, 6, ui_fade(ui_lighten(PLAYER_COLORS[i], 0.12f), ra), ui_fade(PLAYER_COLORS_DARK[i], ra));
        }
        char pts[12];
        snprintf(pts, sizeof pts, "%d", (int)roundf(v) % 1000);
        ui_display(pts, rx + rw - 16, cy, 38, ALIGN_RIGHT, ui_fade(UI_INK, ra), NO_OUTLINE);
        if (g_flow.gained[i] > 0) {
            float ga = saturate((t - 0.55f - s_new_rank[i] * 0.08f) / 0.22f);
            char gp[8];
            snprintf(gp, sizeof gp, "+%d", g_flow.gained[i] % 100);
            float gx = rx + rw - 112 + (1 - ease_out_cubic(ga)) * 10;
            d2_skew_rect(gx, cy - 13, 40, 26, 6, ui_fade(UI_ACCENT, ga));
            ui_display(gp, gx + 23, cy, 20, ALIGN_CENTER, ui_fade(WHITE, ga), NO_OUTLINE);
        }
    }
    float na = ui_appear(1.0f), ne = ease_out_cubic(na);
    if (na > 0) {
        float nx = m + 8 - (1 - ne) * 60, nh = UI_BTN_H, ny = UI_BOTTOM - nh;
        bool final = s_round + 1 == g_flow.length - 1;
        float nw = UI_W > 700 ? 330 : final ? 306 : 270;
        ui_skew_shadow(nx - 8, ny, nw, nh, 11, na);
        d2_skew_rect_grad(nx - 8, ny, nw, nh, 11, ui_fade(UI_DARK2, na), ui_fade(UI_DARK, na));
        const GameDef* g = g_games[g_flow.order[s_round + 1]];
        d2_rrect(nx + 9, ny + 6, 34, 34, 4, ui_fade(g->color, na));
        if (na > 0.5f) g->draw_icon(nx + 26, ny + nh * 0.5f, 27, app_time());
        if (final) ui_caps("Final game \xb7 double points", nx + 56, ny + 13, 11, ALIGN_LEFT, ui_fade(rgb(255, 214, 84), na));
        else ui_caps("Next", nx + 56, ny + nh * 0.5f, 12, ALIGN_LEFT, ui_fade(UI_ACCENT_LT, na));
        float tx = final ? 56 : 56 + ui_caps_width("Next", 12) + 14, ts = ui_display_fit(g->title, final ? 22 : 26, nw - tx - 16);
        ui_display(g->title, nx + tx, ny + (final ? 31 : nh * 0.5f), ts, ALIGN_LEFT, ui_fade(WHITE, na), NO_OUTLINE);
    }
    ui_button(&s_sbtn[0], "Next Game", UI_PRIMARY, BTN_GLYPH_A, s_snav.focus == 0);
    ui_pointers(-1);
}

const Scene scene_standings = {"standings", s_enter, s_update, s_draw, NULL};

// ---------------------------------------------------------------- ceremony

static int s_champ, s_champ_mask, s_nchamp;
static int s_rank[MAX_PLAYERS];
static float s_burst_t, s_ct;    // the ceremony's own clock: A hurries it to its last picture
static float s_land[MAX_PLAYERS], s_squash[MAX_PLAYERS];
static bool s_hurry;
#define C_END 5.2f
#define C_CROWN 0.75f       // the champion lands
#define C_START -4.25f      // the finale's timpani roll ends five seconds in, right on the landing
#define FALL_T 0.4f
static UiBtn s_cbtn[1];
static UiNav s_cnav;

static void c_enter(void) {
    s_champ = flow_champion();
    s_champ_mask = flow_champions();
    s_nchamp = 0;
    for (int i = 0; i < MAX_PLAYERS; i++) s_nchamp += (s_champ_mask >> i) & 1;
    rank_by(g_flow.points, s_rank);
    u32 runs_before = g_save.party_runs;
    g_save.party_runs++;
    // a shared title gives every tied human's peb a trophy
    for (int i = 0; i < g_flow.setup.count; i++) {
        int src = g_flow.src[i];
        if ((s_champ_mask & (1 << i)) && g_flow.setup.human[i] && src >= 0 && src < ROSTER_MAX && g_save.trophies[src] < 255) g_save.trophies[src]++;
    }
    flow_save();
    test_expect(g_save.party_runs == runs_before + 1, "party_runs incremented");
    test_log("ceremony: champion slot %d (%s) with %d pts, party_runs=%u", s_champ, g_flow.setup.peb[s_champ].name,
             g_flow.points[s_champ], (unsigned)g_save.party_runs);
    s_burst_t = 0;
    s_ct = C_START;
    s_hurry = false;
    // the last place arrives first; equals arrive together
    int step[MAX_PLAYERS] = {0}, steps = 0;
    for (int r = g_flow.setup.count - 1; r > 0; r--) {
        bool any = false;
        for (int i = 0; i < g_flow.setup.count; i++)
            if (shown_rank(g_flow.points, i) == r) { step[i] = steps; any = true; }
        steps += any;
    }
    for (int i = 0; i < g_flow.setup.count; i++) {
        s_land[i] = (s_champ_mask & (1 << i)) ? C_CROWN : C_CROWN - 1.6f - (steps - 1 - step[i]) * 0.9f;
        s_squash[i] = 0;
    }
    ui_btn(&s_cbtn[0], "ceremony.next", UI_W - UI_MX - UI_BTN_H * 0.24f - 160, UI_BOTTOM - UI_BTN_H, 160, UI_BTN_H, -10);
    ui_nav_init(&s_cnav, s_cbtn, 1, 0, -1);
    s_cnav.fallback = 0;
    music_set_tempo(1);
    music_play(MUS_FINALE);
    fx_clear();
    ui_set_time(TIME_GOLDEN);
    ui_ambience(AMB_BEACH);
    stage_audience(true);
}

static void c_leave(void) {
    ui_set_time(TIME_DAY);
    fx_clear();
    stage_audience(false);
}

#define BLOCK_H 1.2f
#define CUP_H 1.52f       // the cup stands high enough for its plaque to clear the final table

// a title shared by three or four fills two blocks set side by side
static float champ_side(int i) {
    int at = 0;
    for (int j = 0; j < i; j++) at += (s_champ_mask >> j) & 1;
    return (at - (s_nchamp - 1) * 0.5f) * (s_nchamp > 2 ? 0.68f : 0.44f);
}

static void draw_blocks(void) {
    if (s_nchamp > 2) {
        stage_draw_block(-0.69f, BLOCK_H, 1);
        stage_draw_block(0.69f, BLOCK_H, 1);
    } else stage_draw_block(0, BLOCK_H, 1);
}

static void c_update(void) {
    if (bot_on()) bot_tick();
    float was = s_ct, t = s_ct += DT * (s_hurry && s_ct > 1.6f && s_ct < C_END ? 5 : 1);
    if (!app_transitioning() && t < C_END && input_any_down(BTN_A) >= 0) {
        // the first press brings the champion on, the next one the final table
        if (t < C_CROWN - FALL_T) t = s_ct = C_CROWN - FALL_T;
        else if (t > C_CROWN) s_hurry = true;
        s_cnav.mute = 0xf;
    }
    bool thud = false;
    for (int i = 0; i < g_flow.setup.count; i++) {
        s_squash[i] = approach(s_squash[i], 0, 7.0f);
        if (was >= s_land[i] || t < s_land[i]) continue;
        s_squash[i] = -0.32f;
        thud = true;
    }
    if (thud) sfx_play(SFX_LAND, 0.7f, 1, 0);
    if (t > 0.8f && t - s_burst_t > 0.9f && t < 9) {
        s_burst_t = t;
        float side = rng_range(&g_rng, -2.0f, 2.0f);
        fx_burst(FX_CONFETTI, stage_point(side, 4.0f, rng_range(&g_rng, -0.5f, 1.0f)), 34, 3.6f, WHITE, 0.12f);
    }
    if (t > 0.8f && was <= 0.8f) sfx_play(SFX_FANFARE, 0.9f, 1, 0);
    if (t > 1.0f && was <= 1.0f) sfx_play(SFX_CHEER, 0.6f, 1, 0);
    for (float at = 0.9f; at < 9; at += 2.7f) if (t > at && was <= at) world_life_react(LIFE_CHEER);
    if (app_transitioning() || t < C_END + 0.2f) return;
    if (ui_back_pressed(-1)) sfx_play(SFX_UI_ERROR, 0.35f, 1, 0);
    if (ui_nav(&s_cnav) == 0) app_goto(&scene_menu);
}

static void c_draw(void) {
    ui_frame_begin();
    const MatchSetup* s = &g_flow.setup;
    float t = s_ct;
    // wide on the stage, then a slow push in to the champion
    float push = ease_in_out(saturate((t - 2.0f) / 3.2f));
    V3 cp = stage_point(0, STAGE_FLOOR + BLOCK_H, 0);
    float cup = s_nchamp > 2 ? 1.86f : 1.16f, back = s_nchamp > 2 ? 1.3f : 0;
    static const float ring_side[3] = {-1.9f, 2.1f, -3.1f};
    V3 feet[MAX_PLAYERS];
    for (int i = 0, k = 0; i < s->count; i++) {
        if (s_champ_mask & (1 << i)) feet[i] = stage_point(champ_side(i), STAGE_FLOOR + BLOCK_H, 0);
        else { feet[i] = stage_point(ring_side[k % 3], STAGE_FLOOR, 0.4f + (k == 2) * 0.4f); k++; }
        float u = saturate((t - s_land[i]) / FALL_T + 1);
        feet[i].y += 3.2f * (1 - u * u);
    }
    stage_shadow_begin(-0.3f, 3.1f);
    draw_blocks();
    stage_draw_trophy(cup, 0, CUP_H, 0.9f, 0, NULL);
    for (int i = 0; i < s->count; i++) if (t > s_land[i] - FALL_T) stage_draw_figure(feet[i]);
    stage_shadow_end();
    V3 tw = stage_point(0, 1.62f, 0), tc = v3_add(cp, v3_add(v3(0, 0.66f, 0), v3_scale(stage_side(), cup * 0.3f)));
    Camera c;
    stage_camera(&c, v3_lerp(tw, tc, push), lerpf(8.4f, 4.6f + back, push), lerpf(1.0f, -0.1f, push),
                 lerpf(-0.3f, 0.1f, push) + 0.03f * sinf(t * 0.3f), lerpf(40, 34, push));
    gfx_camera(&c);
    stage_draw_world();
    draw_blocks();
    stage_draw_trophy(cup, 0, CUP_H, 0.9f, 0.12f + 0.3f * sinf(t * 0.6f), t < C_CROWN ? NULL : s_nchamp > 1 ? "Champions" : s->peb[s_champ].name);
    float tx[MAX_PLAYERS], ty[MAX_PLAYERS];
    bool tok[MAX_PLAYERS];
    for (int i = 0; i < s->count; i++) {
        PebPose pose;
        pose_reset(&pose);
        pose.t = t - C_START + i * 0.4f;
        pose.squash = s_squash[i];
        V3 p = feet[i];
        tok[i] = t > s_land[i];
        if (t < s_land[i] - FALL_T) continue;
        if (!tok[i]) {
            pose.anim = PEB_FALL;
        } else if (t < C_CROWN) {
            pose.anim = PEB_IDLE;
        } else if (s_champ_mask & (1 << i)) {
            pose.anim = PEB_CELEBRATE;
            pose.face = FACE_GRIN;
        } else {
            bool last = s->count > 2 && shown_rank(g_flow.points, i) == s->count - 1;   // alone at the bottom
            pose.anim = last ? PEB_IDLE : PEB_CHEER;
            pose.face = last ? FACE_SAD : FACE_HAPPY;
        }
        Mtx m;
        float to_champ = atan2f(cp.x - p.x, cp.z - p.z), to_cam = stage_yaw_to_camera(p);
        float yaw = (s_champ_mask & (1 << i)) ? to_cam : to_cam + wrap_pi(to_champ - to_cam) * 0.5f;
        mtx_trs(m, p, yaw, v3(1, 1, 1));
        gfx_shadow_blob(v3(p.x, (s_champ_mask & (1 << i)) ? cp.y : stage_point(0, STAGE_FLOOR, 0).y, p.z), 0.4f, 0.5f * (1 - saturate((s_land[i] - t) / FALL_T)));
        peb_draw(&s->peb[i], &pose, m);
        if (tok[i]) tok[i] = gfx_project(v3_add(p, v3(0, peb_height(&s->peb[i]) + 0.25f, 0)), &tx[i], &ty[i]);
    }
    world_draw_sea(0);
    fx_draw();
    d2_begin();
    d2_rect_grad(0, 0, UI_W, 210, rgba(6, 16, 36, 130), rgba(6, 16, 36, 0));
    // tags on the runners-up while the shot is wide
    float wide = 1 - saturate((t - 2.0f) / 1.2f);
    labels_begin();
    for (int i = 0; i < s->count; i++) {
        if (!tok[i] || (s_champ_mask & (1 << i))) continue;
        char tg[24];
        if (s->human[i]) snprintf(tg, sizeof tg, "P%d %s", i + 1, s->peb[i].name);
        else snprintf(tg, sizeof tg, "%s", s->peb[i].name);
        labels_add(i, tx[i], ty[i], tg, PLAYER_COLORS_DARK[i], WHITE, 1, wide * saturate((t - s_land[i] - 0.1f) / 0.3f));
    }
    labels_draw();
    float ba = saturate((t - 0.7f) / 0.35f), be = ease_out_cubic(ba);
    if (ba > 0) {
        float cy = 70;
        const char* head = s_nchamp > 1 ? "Champions" : "Champion";
        ui_display(head, UI_W * 0.5f + 3 - (1 - be) * 80, cy + 4, 78, ALIGN_CENTER, rgba(0, 10, 30, (u8)(90 * ba)), NO_OUTLINE);
        ui_display(head, UI_W * 0.5f - (1 - be) * 80, cy, 78, ALIGN_CENTER, ui_fade(WHITE, ba), NO_OUTLINE);
        float la = ease_out_cubic(saturate((t - 1.05f) / 0.35f));
        char line[64] = "";
        for (int i = 0, k2 = 0; i < s->count; i++) {
            if (!(s_champ_mask & (1 << i))) continue;
            char part[24];
            snprintf(part, sizeof part, "%s%s", !k2 ? "" : k2 == s_nchamp - 1 ? " & " : ", ", s->peb[i].name);
            strncat(line, part, sizeof line - strlen(line) - 1);
            k2++;
        }
        char pts[32];
        int o = snprintf(pts, sizeof pts, " \xb7 %d pts", g_flow.points[s_champ] % 1000), won = g_flow.wins[s_champ] % 100;
        // someone level on points lost the title on wins: say so
        for (int i = 0; i < s->count; i++)
            if (!(s_champ_mask & (1 << i)) && g_flow.points[i] == g_flow.points[s_champ]) snprintf(pts + o, sizeof pts - o, ", %d win%s", won, won == 1 ? "" : "s");
        strncat(line, pts, sizeof line - strlen(line) - 1);
        // four champions with full-width names still have to fit between the margins
        float lsize = ui_display_fit(line, 26, UI_W - 2 * UI_MX - 90), lw = ui_display_width(line, lsize) + 62, lh = 38;
        float lx = UI_W * 0.5f - lw * 0.5f + (1 - la) * minf(80, (UI_W - lw) * 0.5f - UI_MX), ly = cy + 42;
        d2_skew_rect_grad(lx, ly, lw, lh, 9, ui_fade(rgb(255, 214, 84), la), ui_fade(UI_GOLD, la));
        d2_skew_rect(lx - 14, ly, 8, lh, 9, ui_fade(PLAYER_COLORS[s_champ], la));
        ui_display(line, lx + lw * 0.5f + 4, ly + lh * 0.5f, lsize, ALIGN_CENTER, ui_fade(rgb(70, 40, 0), la), NO_OUTLINE);
    }
    float fa = saturate((t - C_END) / 0.3f);
    if (fa > 0) {
        // the final table: two columns of single-line rows, so names keep their size on any screen
        int rows = (s->count + 1) / 2;
        float gap = 8, h = 34, avail = s_cbtn[0].x - 20 - UI_MX, cw = minf(300, (avail - gap) * 0.5f);
        const char* names[MAX_PLAYERS] = {NULL};
        char pts[MAX_PLAYERS][16];
        float pw = 0;
        for (int i = 0; i < s->count; i++) {
            names[i] = s->peb[i].name;
            snprintf(pts[i], sizeof pts[i], "%d pt%s", g_flow.points[i] % 1000, g_flow.points[i] == 1 ? "" : "s");
            pw = maxf(pw, ui_display_width(pts[i], 20));
        }
        float size = ui_row_fit(names, s->count, 17, cw - 40 - pw - 24);
        for (int r = 0; r < s->count; r++) {
            int i = 0;
            for (int j = 0; j < s->count; j++) if (s_rank[j] == r) i = j;
            float ap = saturate((t - C_END - r * 0.06f) / 0.25f), x = UI_MX + (r / rows) * (cw + gap) + (1 - ease_out_cubic(ap)) * 40;
            float y = UI_BOTTOM - (rows - r % rows) * (h + gap) + gap, cy = y + h * 0.5f;
            d2_shadow(x, y + 3, cw, h, 2, 9, ui_fade(UI_SHADOW, ap));
            d2_rect(x, y, cw, h, ui_fade(WHITE, ap * 0.97f));
            d2_rect(x, y, 5, h, ui_fade(PLAYER_COLORS[i], ap));
            char rk[4];
            int sr = shown_rank(g_flow.points, i);
            snprintf(rk, sizeof rk, "%d", (sr + 1) % 10);
            ui_display(rk, x + 22, cy, 25, ALIGN_CENTER, ui_fade(sr == 0 ? UI_GOLD_DARK : UI_INK_SOFT, ap), NO_OUTLINE);
            text_draw(names[i], x + 40, cy, size, ALIGN_LEFT, ui_fade(UI_INK, ap), NO_OUTLINE);
            ui_display(pts[i], x + cw - 12, cy, 20, ALIGN_RIGHT, ui_fade(UI_INK_SOFT, ap), NO_OUTLINE);
        }
        s_cbtn[0].hide = 1 - fa;
        ui_button(&s_cbtn[0], "Finish", UI_PRIMARY, BTN_GLYPH_A, s_cnav.focus == 0);
    }
    if (t >= C_END) ui_pointers(-1);
}

const Scene scene_ceremony = {"ceremony", c_enter, c_update, c_draw, c_leave};
