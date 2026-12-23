// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "devrun.h"
#include "app.h"
#include "crowd.h"
#include "draw2d.h"
#include "fx.h"
#include "input.h"
#include "mem.h"
#include "test.h"
#include "world.h"

#include <stdio.h>

static const GameDef* s_game;
static MatchSetup s_setup;
static MatchResult s_res;
static int s_place[MAX_PLAYERS];
static bool s_done, s_paused, s_live;
static float s_done_t;
// leakcheck=1: play, shut down, play again, shut down; the heap must come back to the same level
static int s_cycle;
static int s_pause_at, s_pause_for, s_match_frames;
static size_t s_heap_after_first;
static int s_matches_left;       // matches=N: that many in a row, each from the next seed
static int s_fast = 1;           // fast=N: that many steps for every frame drawn, to play many matches

void devrun_default_setup(MatchSetup* s, int count, int humans) {
    memset(s, 0, sizeof *s);
    s->count = clampi(count, 1, MAX_PLAYERS);
    s->cpu_skill = 1;
    s->seed = g_rng.s;
    for (int i = 0; i < s->count; i++) {
        s->human[i] = i < humans;
        s->pad[i] = i;
        // cpu slots come from the built-in cast, like the real menus, so names match what games show
        if (i < humans || peb_sample_count() == 0) peb_random(&s->peb[i], 11 + i * 13);
        else s->peb[i] = *peb_sample((3 + i * 7) % peb_sample_count());
        test_item("names", i, s->peb[i].name, sizeof s->peb[i].name);
    }
}

static void enter(void) {
    s_done = s_paused = false;
    memset(&s_res, 0, sizeof s_res);
    fx_clear();
    test_log("devrun: %s with %d players (%d human)", s_game->id, s_setup.count,
             s_setup.human[0] + s_setup.human[1] + s_setup.human[2] + s_setup.human[3]);
    if (test_get_int("steady", 0)) gfx_steady(true);
    if (test_get_int("colors", 0)) colors_set(test_get_int("colors", 0));
    s_game->init(&s_setup);
    s_live = true;
    s_cycle = 0;
    s_match_frames = 0;
    s_matches_left = test_get_int("matches", 1) - 1;
    s_fast = clampi(test_get_int("fast", 1), 1, 16);
    s_pause_at = test_get_int("pause_at", 0);
    s_pause_for = test_get_int("pause_for", 90);
    if (!s_game->own_music) music_play(s_game->music);
}

static void shutdown_game(void) {
    if (!s_live) return;
    s_game->shutdown();
    s_live = false;
    fx_clear();
}

static void step(void) {
    if (s_done) {
        s_done_t += DT;
        if (test_active() && s_done_t > 0.6f) {
            if (s_cycle == 0) test_shot("results");
            if (s_matches_left > 0) {
                s_matches_left--;
                shutdown_game();
                test_exempt_frame();
                s_setup.seed++;
                s_game->init(&s_setup);
                world_life_settle();
                s_live = true;
                s_done = false;
                return;
            }
            if (test_get_int("leakcheck", 0) && s_cycle == 0) {
                shutdown_game();
                s_heap_after_first = pi_heap_used();
                test_exempt_frame();   // the replay's init is a loading frame like the first one
                // the replay repeats the first match's shots: keep the run's shot budget for real views
                test_mute_shots(true);
                s_game->init(&s_setup);
                world_life_settle();
                s_live = true;
                s_cycle = 1;
                s_done = false;
                test_log("leakcheck: heap after first shutdown %u bytes; replaying", (unsigned)s_heap_after_first);
                return;
            }
            if (s_cycle == 1) {
                shutdown_game();
                size_t h2 = pi_heap_used();
                long grew = (long)h2 - (long)s_heap_after_first;
                test_log("leakcheck: heap after second shutdown %u bytes (%+ld)", (unsigned)h2, grew);
                test_expect(grew <= 256, "memory leak: %ld bytes not freed by %s shutdown", grew, s_game->id);
            }
            test_finish(true, NULL);
        }
        if (test_active()) return;
        if (s_done_t > 1.0f && input_any_down(BTN_A) >= 0) app_goto_instant(app_scene());
        return;
    }
    if (input_any_down(BTN_PLUS) >= 0) s_paused = !s_paused;
    // scripted pause: pause_at=<frame> pause_for=<frames> freezes the match the way + does
    if (test_active() && s_pause_at > 0) {
        s_match_frames++;
        if (s_match_frames == s_pause_at) { s_paused = true; test_log("devrun: scripted pause"); test_shot("paused"); }
        if (s_match_frames == s_pause_at + s_pause_for) { s_paused = false; test_log("devrun: scripted resume"); }
    }
    static bool held;
    if (s_game->hold_music_on_pause && held != s_paused) { music_pause(s_paused); held = s_paused; }
    if (s_paused) return;
    if (s_game->update()) {
        s_done = true;
        s_done_t = 0;
        s_game->results(&s_res);
        match_places(&s_res, s_setup.count, s_place);
        test_digest(s_res.score, sizeof s_res.score);
        test_digest(s_res.label, sizeof s_res.label);
        for (int i = 0; i < s_setup.count; i++)
            test_log("result slot %d (%s, %s): place %d score %d label '%s'", i, s_setup.peb[i].name,
                     s_setup.human[i] ? "human" : "cpu", s_place[i], s_res.score[i], s_res.label[i]);
        music_play(MUS_RESULTS);
    }
}

static void update(void) {
    for (int i = 0; i < s_fast; i++) {
        if (i) input_update();
        step();
    }
}

static void draw(void) {
    // after a leak check's last shutdown the game owns nothing to draw with
    if (s_live) s_game->draw();
    d2_begin();
    if (s_paused) {
        d2_rect(0, 0, UI_W, UI_H, rgba(10, 20, 50, 140));
        text_draw_shadowed("Paused", UI_W * 0.5f, UI_H * 0.45f, 72, ALIGN_CENTER, WHITE, rgb(40, 60, 140));
    }
    if (s_done) {
        float a = saturate(s_done_t * 3);
        float w = 420, h = 70 + s_setup.count * 48, x = UI_W * 0.5f - w * 0.5f, y = UI_H * 0.5f - h * 0.5f;
        d2_shadow(x, y + 6, w, h, 24, 18, rgba(0, 20, 60, (u8)(90 * a)));
        d2_rrect(x, y, w, h, 24, rgba(255, 255, 255, (u8)(240 * a)));
        text_draw(s_res.stat_name[0] ? s_res.stat_name : "Results", UI_W * 0.5f, y + 34, 32, ALIGN_CENTER, with_alpha(rgb(50, 60, 90), a), NO_OUTLINE);
        for (int i = 0; i < s_setup.count; i++) {
            float ry = y + 80 + i * 48;
            char pl[8];
            snprintf(pl, sizeof pl, "%d.", s_place[i]);
            d2_rrect(x + 20, ry - 20, w - 40, 40, 14, with_alpha(PLAYER_COLORS[i], a));
            text_draw(pl, x + 40, ry, 26, ALIGN_LEFT, with_alpha(WHITE, a), NO_OUTLINE);
            text_draw(s_setup.peb[i].name, x + 84, ry, 26, ALIGN_LEFT, with_alpha(WHITE, a), NO_OUTLINE);
            text_draw(s_res.label[i], x + w - 40, ry, 26, ALIGN_RIGHT, with_alpha(WHITE, a), NO_OUTLINE);
        }
    }
}

static void leave(void) { shutdown_game(); }

static const Scene scene_devrun = {"devrun", enter, update, draw, leave};

const Scene* devrun_scene(const GameDef* g, const MatchSetup* s) {
    s_game = g;
    s_setup = *s;
    return &scene_devrun;
}
