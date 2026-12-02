// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// party mode: standings between games and the champion ceremony
#include "stage.h"

#include <stdio.h>

// ---------------------------------------------------------------- standings

static int s_old_rank[MAX_PLAYERS], s_new_rank[MAX_PLAYERS];
static UiBtn s_sbtn[1];
static UiNav s_snav;
static bool s_tick[MAX_PLAYERS], s_reorder_sfx;

static void rank_by(const int* pts, int* rank_out) {
    int n = g_flow.setup.count;
    for (int i = 0; i < n; i++) {
        int r = 0;
        for (int j = 0; j < n; j++)
            if (pts[j] > pts[i] || (pts[j] == pts[i] && j < i)) r++;
        rank_out[i] = r;
    }
}

static bool last_round(void) { return g_flow.round >= g_flow.length - 1; }

static void s_enter(void) {
    ui_whoosh();
    ui_ambience(AMB_MENU);
    rank_by(g_flow.prev_points, s_old_rank);
    rank_by(g_flow.points, s_new_rank);
    for (int i = 0; i < MAX_PLAYERS; i++) s_tick[i] = false;
    s_reorder_sfx = false;
    ui_btn(&s_sbtn[0], "standings.next", UI_W - (UI_W > 700 ? 40 : 18) - 230, UI_H - 18 - 50, 230, 50, 2.0f);
    ui_nav_init(&s_snav, s_sbtn, 1, 0, -1);
    s_snav.dpad = true;
    s_sbtn[0].confirm = true;
    ui_music(MUS_MENU);
    world_set_time(TIME_DAY);
    int total = 0;
    for (int i = 0; i < g_flow.setup.count; i++) total += g_flow.points[i];
    test_expect(total >= 0, "party points are non-negative");
    test_log("standings after round %d/%d: total points %d", g_flow.round + 1, g_flow.length, total);
}

static void s_update(void) {
    if (bot_on()) bot_tick();
    float t = app_scene_time();
    for (int i = 0; i < g_flow.setup.count; i++) {
        if (!s_tick[i] && t > 0.7f + s_new_rank[i] * 0.1f && g_flow.gained[i] > 0) {
            s_tick[i] = true;
            sfx_play(SFX_COIN, 0.45f, 1.0f + 0.05f * i, 0);
        }
    }
    if (!s_reorder_sfx && t > 1.7f) {
        s_reorder_sfx = true;
        bool moved = false;
        for (int i = 0; i < g_flow.setup.count; i++) moved |= s_old_rank[i] != s_new_rank[i];
        if (moved) sfx_play(SFX_UI_MOVE, 0.5f, 1, 0);
    }
    if (app_transitioning() || t < 2.0f) return;
    if (ui_nav(&s_snav) == 0) {
        if (last_round()) {
            app_goto(&scene_ceremony);
        } else {
            g_flow.round++;
            flow_play(g_flow.order[g_flow.round]);
        }
    }
}

static void s_draw(void) {
    const MatchSetup* s = &g_flow.setup;
    float t = app_scene_time();
    ui_backdrop(0.95f);
    char sub[40];
    snprintf(sub, sizeof sub, "After game %d of %d", g_flow.round + 1, g_flow.length);
    ui_header("Standings", sub);
    float m = UI_W > 700 ? 40 : 18;
    float pw = UI_W - 2 * m, rowh = 64;
    float px = m, py = 88;
    float pa = ui_appear(0.04f), pe = ease_out_cubic(pa);
    int maxpts = 4 * g_flow.length;
    float grow = ease_in_out(saturate((t - 0.55f) / 0.8f));
    float reorder = ease_in_out(saturate((t - 1.6f) / 0.45f));
    // column heads
    d2_skew_rect_grad(px - 6 + (1 - pe) * 60, py, pw + 6, 30, 7, ui_fade(UI_DARK2, pa), ui_fade(UI_DARK, pa));
    ui_caps("Rank", px + 14 + (1 - pe) * 60, py + 15, 10, ALIGN_LEFT, ui_fade(rgba(255, 255, 255, 200), pa));
    ui_caps("Player", px + 70 + (1 - pe) * 60, py + 15, 10, ALIGN_LEFT, ui_fade(rgba(255, 255, 255, 200), pa));
    ui_caps("Points", px + pw - 16 + (1 - pe) * 60, py + 15, 10, ALIGN_RIGHT, ui_fade(rgba(255, 255, 255, 200), pa));
    for (int i = 0; i < s->count; i++) {
        float ra = saturate((t - 0.1f - s_old_rank[i] * 0.06f) / 0.25f);
        if (ra <= 0) continue;
        float re = ease_out_cubic(ra);
        float rank = lerpf((float)s_old_rank[i], (float)s_new_rank[i], reorder);
        float ry = py + 34 + rank * rowh, rx = px + (1 - re) * 50, rw = pw;
        float cy = ry + rowh * 0.5f - 1;
        int shown = (reorder > 0.5f ? s_new_rank[i] : s_old_rank[i]);
        bool lead = shown == 0 && t > 0.55f;
        bool moving = s_old_rank[i] != s_new_rank[i] && reorder > 0 && reorder < 1;
        d2_shadow(rx, ry + 3, rw, rowh - 4, 2, 10, ui_fade(rgba(0, 16, 40, 40), ra));
        d2_rect(rx, ry, rw, rowh - 4, ui_fade(lead ? rgb(255, 250, 232) : WHITE, ra * 0.97f));
        if (moving) ui_outline(rx, ry, rw, rowh - 4, 2, 2, ui_fade(UI_ACCENT, ra));
        d2_rect(rx, ry, 5, rowh - 4, ui_fade(PLAYER_COLORS[i], ra));
        char rk[4];
        snprintf(rk, sizeof rk, "%d", (shown + 1) % 10);
        ui_display(rk, rx + 32, cy + 1, 38, ALIGN_CENTER, ui_fade(lead ? UI_GOLD_DARK : UI_INK_SOFT, ra), NO_OUTLINE);
        PebFace f = (grow > 0.9f && lead) ? FACE_HAPPY : FACE_AUTO;
        ui_avatar(&s->peb[i], f, rx + 84, cy, 21, PLAYER_COLORS[i], ra);
        char tag[8];
        snprintf(tag, sizeof tag, "P%d", (i + 1) % 10);
        text_draw(s->peb[i].name, rx + 116, cy - 8, ui_fit(s->peb[i].name, 19, 120), ALIGN_LEFT, ui_fade(UI_INK, ra), NO_OUTLINE);
        ui_caps(s->human[i] ? tag : "CPU", rx + 116, cy + 13, 10, ALIGN_LEFT, ui_fade(PLAYER_COLORS_DARK[i], ra));
        // angled bar chart
        float bx = rx + 250, bw = rw - 250 - 160, bh = 20;
        float v = lerpf((float)g_flow.prev_points[i], (float)g_flow.points[i], grow);
        d2_skew_rect(bx, cy - bh * 0.5f, bw, bh, 6, ui_fade(UI_FILL, ra));
        if (v > 0) {
            float fw = maxf(10, bw * v / maxf(1, (float)maxpts));
            d2_skew_rect_grad(bx, cy - bh * 0.5f, fw, bh, 6, ui_fade(ui_lighten(PLAYER_COLORS[i], 0.12f), ra), ui_fade(PLAYER_COLORS_DARK[i], ra));
        }
        char pts[12];
        snprintf(pts, sizeof pts, "%d", (int)roundf(v) % 1000);
        ui_display(pts, rx + rw - 16, cy + 1, 38, ALIGN_RIGHT, ui_fade(UI_INK, ra), NO_OUTLINE);
        if (g_flow.gained[i] > 0) {
            float ga = saturate((t - 0.55f - s_new_rank[i] * 0.08f) / 0.22f);
            char gp[8];
            snprintf(gp, sizeof gp, "+%d", g_flow.gained[i] % 100);
            float gx = rx + rw - 120 + (1 - ease_out_cubic(ga)) * 10;
            d2_skew_rect(gx, cy - 13, 40, 26, 6, ui_fade(UI_ACCENT, ga));
            ui_display(gp, gx + 23, cy + 1, 20, ALIGN_CENTER, ui_fade(WHITE, ga), NO_OUTLINE);
        }
    }
    float na = ui_appear(1.9f), ne = ease_out_cubic(na);
    if (na > 0) {
        float nx = m - (1 - ne) * 60, nh = 50, ny = UI_H - 18 - nh, nw = 330;
        d2_skew_rect(nx - 10, ny, nw, nh, 11, rgba(14, 22, 36, (u8)(225 * na)));
        if (last_round()) {
            ui_trophy(nx + 26, ny + nh * 0.5f, 30, na);
            ui_display("Final results next", nx + 50, ny + nh * 0.5f + 1, 24, ALIGN_LEFT, ui_fade(WHITE, na), NO_OUTLINE);
        } else {
            const GameDef* g = g_games[g_flow.order[g_flow.round + 1]];
            d2_rrect(nx + 8, ny + 7, 36, 36, 4, ui_fade(g->color, na));
            g->draw_icon(nx + 26, ny + nh * 0.5f, 28, app_time());
            ui_caps("Next", nx + 56, ny + nh * 0.5f, 10, ALIGN_LEFT, ui_fade(UI_ACCENT_LT, na));
            ui_display(g->title, nx + 96, ny + nh * 0.5f + 1, ui_display_fit(g->title, 26, nw - 120), ALIGN_LEFT, ui_fade(WHITE, na), NO_OUTLINE);
        }
    }
    ui_button(&s_sbtn[0], last_round() ? "Final Results" : "Next Game", UI_PRIMARY, BTN_GLYPH_A, s_snav.focus == 0);
    ui_pointers(-1);
}

const Scene scene_standings = {"standings", s_enter, s_update, s_draw, NULL};

// ---------------------------------------------------------------- ceremony

static int s_champ;
static int s_rank[MAX_PLAYERS];
static float s_burst_t;
static UiBtn s_cbtn[1];
static UiNav s_cnav;

static void c_enter(void) {
    s_champ = flow_champion();
    rank_by(g_flow.points, s_rank);
    // flow_champion breaks ties by wins; keep the ranking consistent with it
    if (s_rank[s_champ] != 0) {
        for (int i = 0; i < g_flow.setup.count; i++) if (s_rank[i] < s_rank[s_champ]) s_rank[i]++;
        s_rank[s_champ] = 0;
    }
    u32 runs_before = g_save.party_runs;
    g_save.party_runs++;
    int src = g_flow.src[s_champ];
    if (g_flow.setup.human[s_champ] && src >= 0 && src < ROSTER_MAX && g_save.trophies[src] < 255) g_save.trophies[src]++;
    save_commit();
    test_expect(g_save.party_runs == runs_before + 1, "party_runs incremented");
    test_log("ceremony: champion slot %d (%s) with %d pts, party_runs=%u", s_champ, g_flow.setup.peb[s_champ].name,
             g_flow.points[s_champ], (unsigned)g_save.party_runs);
    s_burst_t = 0;
    ui_btn(&s_cbtn[0], "ceremony.next", UI_W - 24 - 180, UI_H - 18 - 50, 180, 50, 5.4f);
    ui_nav_init(&s_cnav, s_cbtn, 1, 0, -1);
    s_cnav.dpad = true;
    music_set_tempo(1);
    music_play(MUS_FINALE);
    fx_clear();
    world_set_time(TIME_GOLDEN);
    ui_ambience(AMB_BEACH);
}

static void c_leave(void) { world_set_time(TIME_DAY); }

static V3 champ_pos(void) { return stage_point(0, 0.18f + 1.2f, 0); }

static void c_update(void) {
    if (bot_on()) bot_tick();
    float t = app_scene_time();
    if (t > 0.8f && t - s_burst_t > 0.9f && t < 9) {
        s_burst_t = t;
        float side = rng_range(&g_rng, -2.0f, 2.0f);
        fx_burst(FX_CONFETTI, stage_point(side, 4.0f, rng_range(&g_rng, -0.5f, 1.0f)), 34, 3.6f, WHITE, 0.12f);
    }
    if (t > 0.8f && t - DT <= 0.8f) sfx_play(SFX_FANFARE, 0.9f, 1, 0);
    if (t > 1.0f && t - DT <= 1.0f) sfx_play(SFX_CHEER, 0.6f, 1, 0);
    if (app_transitioning() || t < 5.6f) return;
    if (ui_nav(&s_cnav) == 0) app_goto(&scene_menu);
}

static void c_draw(void) {
    const MatchSetup* s = &g_flow.setup;
    float t = app_scene_time();
    // wide on the stage, then a slow push in to the champion
    float push = ease_in_out(saturate((t - 2.0f) / 3.2f));
    V3 cp = champ_pos();
    V3 tw = stage_point(0, 1.2f, 0), tc = v3_add(cp, v3(0.0f, 1.12f, 0));
    Camera c;
    stage_camera(&c, v3_lerp(tw, tc, push), lerpf(8.5f, 4.0f, push), lerpf(1.4f, -0.1f, push),
                 lerpf(-0.3f, 0.1f, push) + 0.03f * sinf(t * 0.3f), lerpf(40, 34, push));
    gfx_camera(&c);
    stage_draw_world();
    stage_draw_block(0, 1.2f, 1);
    stage_draw_trophy(stage_point(0.62f, 0.18f + 1.2f, -0.25f), 0.85f, 0.4f + t * 0.25f);
    static const float ring_side[3] = {-1.9f, 1.9f, -3.1f};
    int k = 0;
    float tx[MAX_PLAYERS], ty[MAX_PLAYERS];
    bool tok[MAX_PLAYERS];
    for (int i = 0; i < s->count; i++) {
        PebPose pose;
        pose_reset(&pose);
        pose.t = t + i * 0.4f;
        V3 p;
        if (i == s_champ) {
            p = cp;
            pose.anim = PEB_CELEBRATE;
            pose.face = FACE_GRIN;
        } else {
            p = stage_point(ring_side[k % 3], 0.18f, 0.4f + (k == 2) * 0.4f);
            bool last = s->count > 2 && s_rank[i] == s->count - 1;
            pose.anim = last ? PEB_IDLE : PEB_CHEER;
            pose.face = last ? FACE_SAD : FACE_HAPPY;
            k++;
        }
        Mtx m;
        float to_champ = atan2f(cp.x - p.x, cp.z - p.z), to_cam = stage_yaw_to_camera(p);
        float yaw = i == s_champ ? to_cam : to_cam + wrap_pi(to_champ - to_cam) * 0.5f;
        mtx_trs(m, p, yaw, v3(1, 1, 1));
        gfx_shadow_blob(p, 0.4f, 0.5f);
        peb_draw(&s->peb[i], &pose, m);
        tok[i] = gfx_project(v3_add(p, v3(0, peb_height(&s->peb[i]) + 0.25f, 0)), &tx[i], &ty[i]);
    }
    world_draw_sea(0);
    fx_draw();
    d2_begin();
    d2_rect_grad(0, 0, UI_W, 210, rgba(6, 16, 36, 130), rgba(6, 16, 36, 0));
    // tags on the runners-up while the shot is wide
    float wide = 1 - saturate((t - 2.0f) / 1.2f);
    labels_begin();
    for (int i = 0; i < s->count; i++) {
        if (!tok[i] || i == s_champ) continue;
        char tg[24];
        if (s->human[i]) snprintf(tg, sizeof tg, "P%d %s", i + 1, s->peb[i].name);
        else snprintf(tg, sizeof tg, "%s", s->peb[i].name);
        labels_add(i, tx[i], ty[i], tg, PLAYER_COLORS_DARK[i], WHITE, 1, wide * saturate((t - 0.6f) / 0.3f));
    }
    labels_draw();
    float ba = saturate((t - 0.7f) / 0.35f), be = ease_out_cubic(ba);
    if (ba > 0) {
        float cy = 70;
        ui_display("Champion", UI_W * 0.5f + 3 - (1 - be) * 80, cy + 4, 78, ALIGN_CENTER, rgba(0, 10, 30, (u8)(90 * ba)), NO_OUTLINE);
        ui_display("Champion", UI_W * 0.5f - (1 - be) * 80, cy, 78, ALIGN_CENTER, ui_fade(WHITE, ba), NO_OUTLINE);
        float la = ease_out_cubic(saturate((t - 1.05f) / 0.35f));
        char line[48];
        snprintf(line, sizeof line, "%s  %d pts", s->peb[s_champ].name, g_flow.points[s_champ]);
        float lw = ui_display_width(line, 26) + 70, lh = 38;
        float lx = UI_W * 0.5f - lw * 0.5f + (1 - la) * 80, ly = cy + 42;
        d2_skew_rect_grad(lx, ly, lw, lh, 9, ui_fade(rgb(255, 214, 84), la), ui_fade(UI_GOLD, la));
        d2_skew_rect(lx - 14, ly, 8, lh, 9, ui_fade(PLAYER_COLORS[s_champ], la));
        ui_display(line, lx + lw * 0.5f + 4, ly + lh * 0.5f + 1, 26, ALIGN_CENTER, ui_fade(rgb(70, 40, 0), la), NO_OUTLINE);
    }
    float fa = ui_appear(5.2f);
    if (fa > 0) {
        float x0 = 24, y0 = UI_H - 18 - 50, gap = 10;
        float avail = UI_W - 24 - 180 - 24 - x0;
        float cw = minf(170, (avail - (s->count - 1) * gap) / s->count);
        for (int r = 0; r < s->count; r++) {
            int i = 0;
            for (int j = 0; j < s->count; j++) if (s_rank[j] == r) i = j;
            float ap = saturate((app_scene_time() - 5.2f - r * 0.06f) / 0.25f), ae = ease_out_cubic(ap);
            float x = x0 + r * (cw + gap) + (1 - ae) * 40;
            d2_shadow(x, y0 + 4, cw, 50, 2, 10, ui_fade(UI_SHADOW, ap));
            d2_rect(x, y0, cw, 50, ui_fade(WHITE, ap * 0.97f));
            d2_rect(x, y0, 4, 50, ui_fade(PLAYER_COLORS[i], ap));
            char rk[4];
            snprintf(rk, sizeof rk, "%d", (r + 1) % 10);
            ui_display(rk, x + 22, y0 + 26, 30, ALIGN_CENTER, ui_fade(r == 0 ? UI_GOLD_DARK : UI_INK_SOFT, ap), NO_OUTLINE);
            text_draw(s->peb[i].name, x + 42, y0 + 17, ui_fit(s->peb[i].name, 15, cw - 50), ALIGN_LEFT, ui_fade(UI_INK, ap), NO_OUTLINE);
            char pts[16];
            snprintf(pts, sizeof pts, "%d pts", g_flow.points[i] % 1000);
            ui_display(pts, x + 42, y0 + 36, 18, ALIGN_LEFT, ui_fade(UI_INK_SOFT, ap), NO_OUTLINE);
        }
        ui_button(&s_cbtn[0], "Finish", UI_PRIMARY, BTN_GLYPH_A, s_cnav.focus == 0);
        ui_pointers(-1);
    }
}

const Scene scene_ceremony = {"ceremony", c_enter, c_update, c_draw, c_leave};
