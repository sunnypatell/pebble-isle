// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// match runner: init, step until done, pause menu on + (or home), then results
#include "flow.h"
#include "../core/version.h"

#include <stdio.h>

enum { P_RESUME, P_RESTART, P_ABOUT, P_QUIT, P_COUNT };
static const GameDef* s_g;
static bool s_running, s_done, s_paused;
static float s_pause_t;
static int s_pause_pad;
static UiBtn s_btn[P_COUNT];
static UiNav s_nav;
static UiConfirm s_conf;
static int s_conf_kind;
static int s_turbo;
bool g_bot_paused;

static void apply_volume(float music_scale) {
    audio_set_volume(g_save.music_vol / 10.0f * music_scale, g_save.sfx_vol / 10.0f);
}

static void start_game(void) {
    fx_clear();
    music_set_tempo(1);
    s_g->init(&g_flow.setup);
    s_running = true;
    music_play(s_g->music);
}

static void enter(void) {
    s_g = flow_game();
    s_done = s_paused = false;
    s_conf.open = false;
    // autotest only: step games several times per frame so long matches fit the frame budget
    s_turbo = bot_on() ? clampi(test_get_int("turbo", 3), 1, 8) : 1;
    test_log("match: %s (%d players, seed %u, turbo %d)", s_g->id, g_flow.setup.count, (unsigned)g_flow.setup.seed, s_turbo);
    ui_ambience(AMB_NONE);
    start_game();
}

static void leave(void) {
    if (s_running) s_g->shutdown();
    s_running = false;
    music_set_tempo(1);
    apply_volume(1);
    audio_ambience_volume(1);
    g_bot_paused = false;
}

static void layout(void) {
    float w = 300, h = 46, x = UI_W * 0.5f - w * 0.5f + 8, y = UI_H * 0.5f - 182 - 8 + 84;
    ui_btn(&s_btn[P_RESUME], "pause.resume", x, y, w, h, -10);
    ui_btn(&s_btn[P_RESTART], "pause.restart", x, y + 58, w, h, -10);
    ui_btn(&s_btn[P_ABOUT], "pause.about", x, y + 116, w, h, -10);
    ui_btn(&s_btn[P_QUIT], "pause.quit", x, y + 174, w, h, -10);
}

static void pause(int pad) {
    s_paused = true;
    s_pause_t = app_time();
    s_pause_pad = pad;
    ui_nav_init(&s_nav, s_btn, P_COUNT, P_RESUME, -1);
    s_nav.dpad = true;
    layout();
    apply_volume(0.35f);
    audio_ambience_volume(0.35f);
    ui_whoosh();
}

static void resume(void) {
    s_paused = false;
    apply_volume(1);
    audio_ambience_volume(1);
    sfx_play(SFX_UI_BACK, 0.6f, 1.1f, 0);
}

static void finish(void) {
    MatchResult r;
    memset(&r, 0, sizeof r);
    r.record_score = -1;
    s_g->results(&r);
    flow_finish_match(&r);
    for (int i = 0; i < g_flow.setup.count; i++)
        test_expect(g_flow.place[i] >= 1 && g_flow.place[i] <= g_flow.setup.count, "%s slot %d place %d in range", s_g->id, i, g_flow.place[i]);
    s_done = true;
    app_goto(&scene_results);
}

static void update(void) {
    g_bot_paused = s_paused;
    if (s_done) return;
    if (s_paused) {
        if (bot_on()) bot_tick();
        layout();
        if (about_active()) { about_update(); return; }
        if (s_conf.open) {
            int r = ui_confirm_update(&s_conf);
            if (r == 1) {
                if (s_conf_kind == P_RESTART) {
                    s_g->shutdown();
                    s_running = false;
                    g_flow.setup.seed = rng_u32(&g_rng);
                    start_game();
                    resume();
                    test_log("match: restarted %s", s_g->id);
                } else {
                    s_done = true;
                    test_log("match: quit %s", s_g->id);
                    app_goto(g_flow.party ? &scene_menu : &scene_freeplay);
                }
            }
            return;
        }
        if (app_time() - s_pause_t < 0.2f) { ui_nav(&s_nav); return; }
        if ((s_pause_pad >= 0 && (g_pad[s_pause_pad].down & (BTN_PLUS | BTN_HOME))) || ui_back_pressed(-1)) { resume(); return; }
        int k = ui_nav(&s_nav);
        if (k == P_RESUME) resume();
        if (k == P_ABOUT) about_open();
        if (k == P_RESTART) ui_confirm_open(&s_conf, "Restart this game?", "The match starts over from the countdown.", "Restart", "Cancel", false), s_conf_kind = P_RESTART;
        if (k == P_QUIT) {
            if (g_flow.party) ui_confirm_open(&s_conf, "Quit the party?", "Everyone's party points will be lost.", "Quit Party", "Keep Playing", true);
            else ui_confirm_open(&s_conf, "Quit this game?", "You'll return to game select.", "Quit", "Keep Playing", true);
            s_conf_kind = P_QUIT;
        }
        return;
    }
    for (int i = 0; i < g_flow.setup.count; i++) {
        if (!g_flow.setup.human[i]) continue;
        int pad = g_flow.setup.pad[i];
        if (g_pad[pad].connected && (g_pad[pad].down & (BTN_PLUS | BTN_HOME))) { pause(pad); return; }
    }
    // the autotest fast-forward runs several steps in one frame: keep it out of the cpu budget
    if (s_turbo > 1) test_exempt_frame();
    for (int k = 0; k < s_turbo; k++) {
        if (s_g->update()) { finish(); break; }
        if (k < s_turbo - 1) {
            input_update();
            world_update();
            fx_update();
        }
    }
    if (bot_on() && !s_done) bot_tick();
}

static void draw(void) {
    s_g->draw();
    d2_begin();
    if (!s_paused) return;
    float t = app_time() - s_pause_t;
    float a = saturate(t / 0.12f), e = ease_out_cubic(saturate(t / 0.22f));
    d2_rect(0, 0, UI_W, UI_H, rgba(8, 14, 26, (u8)(150 * a)));
    float w = 360, h = 364;
    float x = UI_W * 0.5f - w * 0.5f, y = UI_H * 0.5f - h * 0.5f - 8;
    ui_panel(x, y + (1 - e) * 14, w, h, UI_R, a);
    float by = y + (1 - e) * 14;
    d2_skew_rect_grad(x - 10 - (1 - e) * 60, by + 18, 210, 44, 11, ui_fade(UI_DARK2, a), ui_fade(UI_DARK, a));
    d2_skew_rect(x + 196 - (1 - e) * 60, by + 18, 9, 44, 11, ui_fade(s_g->color, a));
    ui_display("Paused", x + 20 - (1 - e) * 60, by + 41, 32, ALIGN_LEFT, ui_fade(WHITE, a), NO_OUTLINE);
    ui_caps(s_g->title, x + w - 22, by + 41, 11, ALIGN_RIGHT, ui_fade(UI_INK_SOFT, a));
    if (t > 0.04f) {
        ui_button(&s_btn[P_RESUME], "Resume", UI_PRIMARY, -1, s_nav.focus == P_RESUME);
        ui_button(&s_btn[P_RESTART], "Restart", UI_SECONDARY, -1, s_nav.focus == P_RESTART);
        ui_button(&s_btn[P_ABOUT], "About", UI_SECONDARY, -1, s_nav.focus == P_ABOUT);
        ui_button(&s_btn[P_QUIT], g_flow.party ? "Quit Party" : "Quit Game", UI_SECONDARY, -1, s_nav.focus == P_QUIT);
    }
    float hw = hud_glyph_text_width("[+] Resume", 15);
    hud_glyph_text("[+] Resume", UI_W * 0.5f - hw * 0.5f, by + h - 22, 15, ALIGN_LEFT, ui_fade(UI_INK_SOFT, a), NO_OUTLINE);
    text_draw("© " PI_YEAR " " PI_AUTHOR, 24, UI_H - 22, 13, ALIGN_LEFT, rgba(255, 255, 255, (u8)(170 * a)), NO_OUTLINE);
    ui_confirm_draw(&s_conf);
    about_draw();
    if (s_pause_pad >= 0) {
        int slot = 0;
        for (int i = 0; i < g_flow.setup.count; i++) if (g_flow.setup.human[i] && g_flow.setup.pad[i] == s_pause_pad) slot = i;
        ui_pointer_slot(s_pause_pad, slot);
    }
}

const Scene scene_match = {"match", enter, update, draw, leave};
