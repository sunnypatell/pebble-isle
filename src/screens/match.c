// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// match runner: init, step until done, pause menu on + (or home), then results
#include "flow.h"

#include <stdio.h>

enum { P_RESUME, P_HOWTO, P_RESTART, P_ABOUT, P_QUIT, P_COUNT };
static const GameDef* s_g;
static bool s_running, s_done, s_paused;
static float s_pause_t;
static int s_pause_pad;
static UiBtn s_btn[P_COUNT];
static UiNav s_nav;
static UiConfirm s_conf;
static int s_conf_kind;
static int s_turbo;
static int s_lost = -1;          // seat whose remote dropped, -1 none
static bool s_howto;
static float s_howto_t;
bool g_bot_paused;

static void apply_volume(float music_scale) {
    audio_set_volume(g_save.music_vol / 10.0f * music_scale, g_save.sfx_vol / 10.0f);
}

static void start_game(void) {
    fx_clear();
    music_set_tempo(1);
    music_pause(false);
    s_g->init(&g_flow.setup);
    s_running = true;
    music_play(s_g->music);
}

static void enter(void) {
    s_g = flow_game();
    s_done = s_paused = false;
    s_conf.open = false;
    s_lost = -1;
    s_howto = false;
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
    music_pause(false);
    apply_volume(1);
    audio_ambience_volume(1);
    g_bot_paused = false;
}

static void layout(void) {
    float w = 300, h = 44, x = UI_W * 0.5f - w * 0.5f + 8, y = UI_H * 0.5f - 200 + 84;
    ui_btn(&s_btn[P_RESUME], "pause.resume", x, y, w, h, -10);
    ui_btn(&s_btn[P_HOWTO], "pause.howto", x, y + 54, w, h, -10);
    ui_btn(&s_btn[P_RESTART], "pause.restart", x, y + 108, w, h, -10);
    ui_btn(&s_btn[P_ABOUT], "pause.about", x, y + 162, w, h, -10);
    ui_btn(&s_btn[P_QUIT], "pause.quit", x, y + 216, w, h, -10);
}

static void pause(int pad) {
    s_paused = true;
    s_howto = false;
    s_pause_t = app_time();
    s_pause_pad = pad;
    ui_nav_init(&s_nav, s_btn, P_COUNT, P_RESUME, -1);
    s_nav.dpad = true;
    // each pause action plays its own cue (back, whoosh, toggle)
    s_nav.quiet_click = true;
    layout();
    apply_volume(0.35f);
    if (s_g->hold_music_on_pause) music_pause(true);
    audio_ambience_volume(0.35f);
    ui_whoosh();
}

static void resume(void) {
    s_paused = false;
    s_lost = -1;
    music_pause(false);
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

// a human's remote dropped: pause and wait for it, then show the normal pause menu
static int lost_seat(void) {
    for (int i = 0; i < g_flow.setup.count; i++)
        if (g_flow.setup.human[i] && !g_pad[g_flow.setup.pad[i]].connected) return i;
    return -1;
}

static void update(void) {
    g_bot_paused = s_paused;
    if (s_done) return;
    if (s_paused) {
        if (bot_on()) bot_tick();
        layout();
        if (s_lost >= 0) {
            if (g_pad[g_flow.setup.pad[s_lost]].connected) { s_lost = -1; sfx_play(SFX_UI_CONFIRM, 0.7f, 1, 0); }
            return;
        }
        if (about_active()) { about_update(); return; }
        if (s_howto) {
            if (app_time() - s_howto_t > 0.25f && (ui_back_pressed(-1) || input_any_down(BTN_A | BTN_PLUS) >= 0)) {
                s_howto = false;
                sfx_play(SFX_UI_BACK, 0.6f, 1, 0);
            }
            return;
        }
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
                    flow_end_solo();
                    app_goto(g_flow.party ? &scene_menu : &scene_freeplay);
                }
            }
            return;
        }
        if (app_time() - s_pause_t < 0.2f) { ui_nav(&s_nav); return; }
        if ((s_pause_pad >= 0 && (g_pad[s_pause_pad].down & BTN_PLUS)) || ui_back_pressed(-1)) { resume(); return; }
        int k = ui_nav(&s_nav);
        if (k == P_RESUME) resume();
        if (k == P_HOWTO) { s_howto = true; s_howto_t = app_time(); ui_whoosh(); }
        if (k == P_ABOUT) about_open();
        if (k == P_RESTART) ui_confirm_open(&s_conf, "Restart this game?", "The match starts over from the countdown.", "Restart", "Cancel", false), s_conf_kind = P_RESTART;
        if (k == P_QUIT) {
            if (g_flow.party) ui_confirm_open(&s_conf, "Quit the party?", "Everyone's party points will be lost.", "Quit Party", "Cancel", true);
            else ui_confirm_open(&s_conf, "Quit this game?", "You'll return to game select.", "Quit Game", "Cancel", true);
            s_conf_kind = P_QUIT;
        }
        return;
    }
    int lost = lost_seat();
    if (lost >= 0) {
        pause(g_flow.setup.pad[lost]);
        s_lost = lost;
        test_log("match: P%d's remote dropped, waiting", lost + 1);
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

static int parse_glyph(const char* p, int* len) {
    static const char* names[] = {"[A]", "[B]", "[1]", "[2]", "[+]", "[-]", "[HOME]", "[DPAD]", "[PTR]", "[SHAKE]", "[TILT]"};
    for (int i = 0; i < ARRAY_LEN(names); i++) {
        int l = strlen(names[i]);
        if (!strncmp(p, names[i], l)) { *len = l; return i; }
    }
    return -1;
}

static void draw_howto(float t) {
    float a = saturate(t / 0.15f), e = ease_out_cubic(saturate(t / 0.22f));
    float w = minf(480, UI_W - UI_MX * 2), h = 300, x = UI_W * 0.5f - w * 0.5f, y = UI_H * 0.5f - h * 0.5f + (1 - e) * 12;
    d2_rect(0, 0, UI_W, UI_H, rgba(8, 14, 26, (u8)(90 * a)));
    ui_panel(x, y, w, h, UI_R, a);
    d2_skew_rect(x - 4, y + 16, 160, 30, 7, ui_fade(UI_DARK, a));
    ui_display("How to play", x + 12, y + 31, 21, ALIGN_LEFT, ui_fade(WHITE, a), NO_OUTLINE);
    ui_caps(s_g->title, x + w - 22, y + 31, 11, ALIGN_RIGHT, ui_fade(UI_INK_SOFT, a));
    float ry = y + 86;
    for (int i = 0; i < 4; i++) {
        const char* line = s_g->howto[i];
        if (!line) continue;
        const char* p = line;
        int tl, gl, ng = 0;
        while ((gl = parse_glyph(p, &tl)) >= 0 && ng < 3) {
            d2_button_glyph(gl, x + 44 + ng * 38, ry, 30);
            ng++;
            p += tl;
            while (*p == ' ') p++;
        }
        if (!ng) d2_rect(x + 38, ry - 1.5f, 12, 3, ui_fade(UI_ACCENT, a));
        hud_glyph_text(p, x + 86 + (ng > 1 ? (ng - 1) * 38 : 0), ry, 19, ALIGN_LEFT, ui_fade(UI_INK, a), NO_OUTLINE);
        ry += 46;
    }
    float hw = hud_glyph_text_width("[B] Back", 15);
    hud_glyph_text("[B] Back", x + w - 22 - hw, y + h - 24, 15, ALIGN_LEFT, ui_fade(UI_INK_SOFT, a), NO_OUTLINE);
}

static void draw(void) {
    d2_safe_exempt(false);
    s_g->draw();
    d2_begin();
    if (!s_paused) return;
    float t = app_time() - s_pause_t;
    float a = saturate(t / 0.12f), e = ease_out_cubic(saturate(t / 0.22f));
    d2_rect(0, 0, UI_W, UI_H, rgba(8, 14, 26, (u8)(150 * a)));
    if (s_lost >= 0) {
        // reconnect prompt in the dropped player's color
        float w = minf(460, UI_W - UI_MX * 2), h = 150, x = UI_W * 0.5f - w * 0.5f, y = UI_H * 0.5f - h * 0.5f;
        ui_panel(x, y, w, h, UI_R, a);
        d2_rect(x, y, 6, h, ui_fade(PLAYER_COLORS[s_lost], a));
        char buf[48];
        snprintf(buf, sizeof buf, "Reconnect P%d's Wii Remote", (s_lost + 1) % 10);
        ui_display(buf, x + w * 0.5f, y + 56, 28, ALIGN_CENTER, ui_fade(UI_INK, a), NO_OUTLINE);
        text_draw("The game is paused until it's back.", x + w * 0.5f, y + 96, 16, ALIGN_CENTER, ui_fade(UI_INK_SOFT, a), NO_OUTLINE);
        return;
    }
    float w = 360, h = 400;
    float x = UI_W * 0.5f - w * 0.5f, y = UI_H * 0.5f - h * 0.5f;
    ui_panel(x, y + (1 - e) * 14, w, h, UI_R, a);
    float by = y + (1 - e) * 14;
    d2_skew_rect_grad(x - 10 - (1 - e) * 60, by + 18, 210, 44, 11, ui_fade(UI_DARK2, a), ui_fade(UI_DARK, a));
    d2_skew_rect(x + 196 - (1 - e) * 60, by + 18, 9, 44, 11, ui_fade(s_g->color, a));
    ui_display("Paused", x + 20 - (1 - e) * 60, by + 41, 32, ALIGN_LEFT, ui_fade(WHITE, a), NO_OUTLINE);
    ui_caps(s_g->title, x + w - 22, by + 41, 11, ALIGN_RIGHT, ui_fade(UI_INK_SOFT, a));
    if (t > 0.04f) {
        ui_button(&s_btn[P_RESUME], "Resume", UI_PRIMARY, -1, s_nav.focus == P_RESUME);
        ui_button(&s_btn[P_HOWTO], "How to Play", UI_SECONDARY, -1, s_nav.focus == P_HOWTO);
        ui_button(&s_btn[P_RESTART], "Restart", UI_SECONDARY, -1, s_nav.focus == P_RESTART);
        ui_button(&s_btn[P_ABOUT], "About", UI_SECONDARY, -1, s_nav.focus == P_ABOUT);
        ui_button(&s_btn[P_QUIT], g_flow.party ? "Quit Party" : "Quit Game", UI_SECONDARY, -1, s_nav.focus == P_QUIT);
    }
    float hw = hud_glyph_text_width("[+] Resume", 15);
    hud_glyph_text("[+] Resume", UI_W * 0.5f - hw * 0.5f, by + h - 20, 15, ALIGN_LEFT, ui_fade(UI_INK_SOFT, a), NO_OUTLINE);
    if (s_howto) draw_howto(app_time() - s_howto_t);
    ui_confirm_draw(&s_conf);
    about_draw();
    if (s_pause_pad >= 0) {
        int slot = 0;
        for (int i = 0; i < g_flow.setup.count; i++) if (g_flow.setup.human[i] && g_flow.setup.pad[i] == s_pause_pad) slot = i;
        ui_pointer_slot(s_pause_pad, slot);
    }
}

const Scene scene_match = {"match", enter, update, draw, leave};
