// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// match runner: init, step until done, pause menu on + (or home), then results
#include "flow.h"
#include "../core/world_life.h"

#include <stdio.h>

enum { P_RESUME, P_HOWTO, P_RESTART, P_ABOUT, P_QUIT, P_COUNT };
static const GameDef* s_g;
static bool s_running, s_done, s_paused;
static float s_pause_t, s_card_t, s_resume_t = -10;   // the pause began, the card on it opened, play went on
static UiBtn s_btn[P_COUNT];
static UiNav s_nav;
static UiConfirm s_conf;
static int s_conf_kind;
static int s_turbo;
static int s_lost = -1;          // seat whose remote dropped, -1 none
static u32 s_covered;            // seats the others chose to play on without, until their remote is back
static bool s_howto;
static float s_howto_t, s_howto_end = -10;
#define PANEL_W 348.0f
#define PANEL_H 372.0f
bool g_bot_paused;

static void apply_volume(float music_scale) {
    audio_set_volume(g_save.music_vol / 10.0f * music_scale, g_save.sfx_vol / 10.0f);
}

static void start_game(void) {
    fx_clear();
    music_set_tempo(1);
    music_pause(false);
    world_life_players(g_flow.setup.peb, g_flow.setup.count);
    s_g->init(&g_flow.setup);
    s_running = true;
    if (!s_g->own_music) music_play(s_g->music);
}
static u32 s_through[MAX_PLAYERS];     // buttons down since before the pause
static bool s_resumed;

bool match_resumed(void) { return s_resumed; }

static void enter(void) {
    s_g = flow_game();
    s_done = s_paused = false;
    s_conf.open = false;
    s_lost = -1;
    s_covered = 0;
    s_resumed = false;
    hud_reset();
    s_howto = false;
    s_resume_t = s_howto_end = -10;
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
    audio_ambience_duck(1);
    audio_ambience_volume(1);
    sfx_loops_hold(false);
    g_bot_paused = false;
}

static void layout(void) {
    static const char* ids[P_COUNT] = {"pause.resume", "pause.howto", "pause.restart", "pause.about", "pause.quit"};
    float w = 280, h = 42, x = UI_W * 0.5f - (w + h * 0.24f) * 0.5f, y = UI_H * 0.5f - PANEL_H * 0.5f + 78;
    for (int i = 0; i < P_COUNT; i++) ui_btn(&s_btn[i], ids[i], x, y + i * 52, w, h, -10);
}

static void pause(void) {
    s_paused = true;
    s_howto = false;
    s_pause_t = s_card_t = app_time();
    ui_nav_init(&s_nav, s_btn, P_COUNT, P_RESUME, -1);
    // each pause action plays its own cue (back, whoosh, toggle)
    s_nav.quiet_click = true;
    layout();
    apply_volume(0.35f);
    if (s_g->hold_music_on_pause || music_counting_in()) music_pause(true);
    audio_ambience_duck(0.45f);
    sfx_loops_hold(true);
    for (int i = 0; i < MAX_PLAYERS; i++) s_through[i] = g_pad[i].held;
    ui_whoosh();
}

static void resume(void) {
    s_paused = false;
    s_resume_t = app_time();
    music_pause(false);
    apply_volume(1);
    audio_ambience_duck(1);
    sfx_loops_hold(false);
    s_resumed = true;
    // the press that closed the menu is not the game's; one held all along still is
    for (int i = 0; i < MAX_PLAYERS; i++) input_mute(i, g_pad[i].held & ~s_through[i]);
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

// the stages of a solo run that is left early still count
static bool solo_run(MatchResult* r) {
    memset(r, 0, sizeof *r);
    r->record_score = -1;
    if (g_flow.party || g_flow.setup.count != 1) return false;
    s_g->results(r);
    return r->record_score > 0;
}

// a human's remote dropped and nobody has decided to play on without it yet
static int lost_seat(void) {
    int lost = -1;
    for (int i = g_flow.setup.count - 1; i >= 0; i--) {
        if (!g_flow.setup.human[i]) continue;
        if (g_pad[g_flow.setup.pad[i]].connected) s_covered &= ~(1u << i);
        else if (!(s_covered & (1u << i))) lost = i;
    }
    return lost;
}

static void update(void) {
    g_bot_paused = s_paused;
    if (s_done) return;
    if (s_paused) {
        for (int i = 0; i < MAX_PLAYERS; i++) s_through[i] &= g_pad[i].held;
        if (bot_on()) bot_tick();
        layout();
        if (s_lost >= 0) {
            if (app_time() - s_card_t < 0.25f) return;
            if (g_pad[g_flow.setup.pad[s_lost]].connected || input_any_down(BTN_PLUS | BTN_HOME | BTN_B) >= 0) {
                // the ordinary pause menu takes over from here
                s_lost = -1;
                s_card_t = app_time();
                sfx_play(SFX_UI_TOGGLE, 0.6f, 1, 0);
            } else if (flow_step_in(s_lost, BTN_A)) {
                resume();
            } else if (input_any_down(BTN_A) >= 0) {
                s_covered |= 1u << s_lost;
                test_log("match: playing on without P%d", s_lost + 1);
                resume();
            }
            return;
        }
        if (about_active()) { about_update(); return; }
        if (s_howto) {
            if (app_time() - s_howto_t > 0.25f && (ui_back_pressed(-1) || input_any_down(BTN_A | BTN_PLUS) >= 0)) {
                s_howto = false;
                s_howto_end = app_time();
                sfx_play(SFX_UI_BACK, 0.6f, 1, 0);
            }
            return;
        }
        if (s_conf.open) {
            int r = ui_confirm_update(&s_conf);
            if (r == 1) {
                MatchResult run;
                s_done = true;
                if (solo_run(&run)) flow_keep_run(&run);
                if (s_conf_kind == P_RESTART) {
                    // through the fade, so building the game again never shows as a frozen frame
                    g_flow.setup.seed = rng_u32(&g_rng);
                    test_log("match: restarting %s", s_g->id);
                    music_stop(0.5f);
                    app_goto(&scene_match);
                } else {
                    test_log("match: quit %s", s_g->id);
                    app_goto(g_flow.party ? &scene_menu : &scene_freeplay);
                }
            }
            return;
        }
        // the press that opened the menu, or a second one right behind it, does not act on it
        if (app_time() - s_card_t < 0.2f) return;
        if (input_any_down(BTN_PLUS) >= 0 || ui_back_pressed(-1)) { resume(); return; }
        int k = ui_nav(&s_nav);
        if (k == P_RESUME) resume();
        if (k == P_HOWTO) { s_howto = true; s_howto_t = app_time(); ui_whoosh(); }
        if (k == P_ABOUT) about_open();
        MatchResult run;
        const char* kept = k >= 0 && solo_run(&run) ? "What you've cleared so far still counts." : NULL;
        if (k == P_RESTART) ui_confirm_open(&s_conf, "Restart this game?", kept ? kept : "The match starts over from the countdown.", "Restart", "Cancel", false), s_conf_kind = P_RESTART;
        if (k == P_QUIT) {
            if (g_flow.party) ui_confirm_open(&s_conf, "Quit the party?", "Everyone's party points will be lost.", "Quit Party", "Cancel", true);
            else ui_confirm_open(&s_conf, "Quit this game?", kept ? kept : "You'll return to game select.", "Quit Game", "Cancel", true);
            s_conf_kind = P_QUIT;
        }
        return;
    }
    int lost = lost_seat();
    if (lost >= 0) {
        pause();
        s_lost = lost;
        test_log("match: P%d's remote dropped, waiting", lost + 1);
        return;
    }
    for (int i = 0; i < g_flow.setup.count; i++) {
        if (!g_flow.setup.human[i]) continue;
        int pad = g_flow.setup.pad[i];
        if (!g_pad[pad].connected) flow_step_in(i, BTN_PLUS | BTN_HOME);
        if (g_pad[pad].connected && (g_pad[pad].down & (BTN_PLUS | BTN_HOME))) { s_lost = -1; pause(); return; }
    }
    // the autotest fast-forward runs several steps in one frame: keep it out of the cpu budget
    if (s_turbo > 1) test_exempt_frame();
    for (int k = 0; k < s_turbo; k++) {
        bool over = s_g->update();
        s_resumed = false;
        if (over) { finish(); break; }
        if (k < s_turbo - 1) {
            input_update();
            world_update();
            fx_update();
        }
    }
    if (bot_on() && !s_done) bot_tick();
}

// how much of an overlay shows: it eases in after t0 and, once closed at t1, out again
static float shown(bool open, float t0, float t1) {
    float now = app_time();
    return open ? saturate((now - t0) / 0.14f) : 1 - saturate((now - t1) / 0.14f);
}

static void draw_howto(void) {
    float a = shown(s_howto, s_howto_t, s_howto_end), e = ease_out_cubic(a);
    if (a <= 0.01f) return;
    float w = minf(520, UI_W - UI_MX * 2), h = 312, x = UI_W * 0.5f - w * 0.5f, y = UI_H * 0.5f - h * 0.5f + (1 - e) * 12;
    d2_rect(0, 0, UI_W, UI_H, rgba(8, 14, 26, (u8)(130 * a)));
    ui_panel(x, y, w, h, UI_R, a);
    ui_tag("How to play", x, y + 14, a);
    ui_caps(s_g->title, x + w - 18, y + 28, 12, ALIGN_RIGHT, ui_fade(UI_INK_SOFT, a));
    howto_draw(s_g, x, y + 50, w, h - 50 - 40, 19, 10, a, true);
    d2_rect(x + 18, y + h - 38, w - 36, 1, ui_fade(UI_LINE, a));
    hud_glyph_text("[B] Back", x + w - 18, y + h - 19, 15, ALIGN_RIGHT, ui_fade(UI_INK_SOFT, a), NO_OUTLINE);
    text_draw(flow_goal(), x + 18, y + h - 19, ui_fit(flow_goal(), 15, w - 126), ALIGN_LEFT, ui_fade(UI_INK, a), NO_OUTLINE);
}

// a dropped remote: the others can wait for it, play on, or go to the menu and quit; a spare one can take over
static void draw_lost(float a, float e) {
    bool others = false, seated = false, spare = flow_spare(0) >= 0;
    for (int c = 0; c < MAX_PLAYERS; c++) others |= g_pad[c].connected;
    for (int i = 0; i < g_flow.setup.count; i++) seated |= g_flow.setup.human[i] && g_pad[g_flow.setup.pad[i]].connected;
    float w = 500, h = others ? 164 : 124, x = UI_W * 0.5f - w * 0.5f, y = UI_H * 0.5f - h * 0.5f + (1 - e) * 12;
    ui_panel(x, y, w, h, UI_R, a);
    d2_rect(x, y, 6, h, ui_fade(PLAYER_COLORS[s_lost], a));
    char buf[64];
    snprintf(buf, sizeof buf, "Reconnect P%d's Wii Remote", s_lost + 1);
    ui_display(buf, x + w * 0.5f + 3, y + 46, 30, ALIGN_CENTER, ui_fade(UI_INK, a), NO_OUTLINE);
    hud_glyph_text(spare && seated ? "Or press [A] on the spare remote to take over." : "The game is paused until it's back.", x + w * 0.5f + 3, y + 84, 16,
                   ALIGN_CENTER, ui_fade(UI_INK_SOFT, a), NO_OUTLINE);
    if (!others) return;
    d2_rect(x + 24, y + 110, w - 42, 1, ui_fade(UI_LINE, a));
    snprintf(buf, sizeof buf, seated ? "[A] Let a CPU play for P%d     [+] Menu" : "[A] Play as P%d     [+] Menu", s_lost + 1);
    hud_glyph_text(buf, x + w * 0.5f + 3, y + 137, 16, ALIGN_CENTER, ui_fade(UI_INK, a), NO_OUTLINE);
}

static void draw(void) {
    d2_safe_exempt(false);
    s_g->draw();
    d2_begin();
    float dim = shown(s_paused, s_pause_t, s_resume_t), a = shown(s_paused, s_card_t, s_resume_t), e = ease_out_cubic(a);
    if (dim <= 0.01f) return;
    d2_rect(0, 0, UI_W, UI_H, rgba(8, 14, 26, (u8)(150 * dim)));
    if (s_lost >= 0) { draw_lost(a, e); return; }
    float w = PANEL_W, h = PANEL_H, x = UI_W * 0.5f - w * 0.5f, y = UI_H * 0.5f - h * 0.5f, dy = (1 - e) * 12, by = y + dy;
    ui_panel(x, by, w, h, UI_R, a);
    float tw = ui_display_width("Paused", 30) + 44, slide = (1 - e) * -50;
    d2_skew_rect_grad(x - 10 + slide, by + 16, tw, 42, 10, ui_fade(UI_DARK2, a), ui_fade(UI_DARK, a));
    d2_skew_rect(x - 10 + tw + 4 + slide, by + 16, 8, 42, 10, ui_fade(s_g->color, a));
    ui_display("Paused", x + 16 + slide, by + 37, 30, ALIGN_LEFT, ui_fade(WHITE, a), NO_OUTLINE);
    ui_caps(s_g->title, x + w - 18, by + 37, 12, ALIGN_RIGHT, ui_fade(UI_INK_SOFT, a));
    static const char* labels[P_COUNT] = {"Resume", "How to Play", "Restart", "About", NULL};
    for (int i = 0; i < P_COUNT; i++) {
        UiBtn b = s_btn[i];
        b.y += dy;
        b.hide = 1 - a;
        ui_button(&b, labels[i] ? labels[i] : g_flow.party ? "Quit Party" : "Quit Game", i == P_RESUME ? UI_PRIMARY : UI_SECONDARY, -1, s_nav.focus == i);
    }
    hud_glyph_text("[+] Resume", UI_W * 0.5f, by + h - 21, 15, ALIGN_CENTER, ui_fade(UI_INK_SOFT, a), NO_OUTLINE);
    draw_howto();
    ui_confirm_draw(&s_conf);
    about_draw();
    // anyone may steer the menu, so everyone's pointer shows
    if (s_paused) {
        ui_spare_pointers();
        for (int i = MAX_PLAYERS - 1; i >= 0; i--) if (g_flow.setup.human[i]) ui_pointer_slot(g_flow.setup.pad[i], i);
    }
}

const Scene scene_match = {"match", enter, update, draw, leave};
