// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "devrun.h"
#include "app.h"
#include "draw2d.h"
#include "fx.h"
#include "input.h"
#include "test.h"

#include <stdio.h>

static const GameDef* s_game;
static MatchSetup s_setup;
static MatchResult s_res;
static int s_place[MAX_PLAYERS];
static bool s_done, s_paused;
static float s_done_t;

void devrun_default_setup(MatchSetup* s, int count, int humans) {
    memset(s, 0, sizeof *s);
    s->count = clampi(count, 1, MAX_PLAYERS);
    s->cpu_skill = 1;
    s->seed = g_rng.s;
    for (int i = 0; i < s->count; i++) {
        s->human[i] = i < humans;
        s->pad[i] = i;
        peb_random(&s->peb[i], 11 + i * 13);
    }
}

static void enter(void) {
    s_done = s_paused = false;
    memset(&s_res, 0, sizeof s_res);
    fx_clear();
    test_log("devrun: %s with %d players (%d human)", s_game->id, s_setup.count,
             s_setup.human[0] + s_setup.human[1] + s_setup.human[2] + s_setup.human[3]);
    s_game->init(&s_setup);
    music_play(s_game->music);
}

static void update(void) {
    if (s_done) {
        s_done_t += DT;
        if (test_active() && s_done_t > 0.6f) {
            test_shot("results");
            test_finish(true, NULL);
        }
        if (test_active()) return;
        if (!test_active() && s_done_t > 1.0f && input_any_down(BTN_A) >= 0) app_goto_instant(app_scene());
        return;
    }
    if (input_any_down(BTN_PLUS) >= 0) s_paused = !s_paused;
    if (s_paused) return;
    if (s_game->update()) {
        s_done = true;
        s_done_t = 0;
        s_game->results(&s_res);
        match_places(&s_res, s_setup.count, s_place);
        for (int i = 0; i < s_setup.count; i++)
            test_log("result slot %d (%s, %s): place %d score %d label '%s'", i, s_setup.peb[i].name,
                     s_setup.human[i] ? "human" : "cpu", s_place[i], s_res.score[i], s_res.label[i]);
        music_play(MUS_RESULTS);
    }
}

static void draw(void) {
    s_game->draw();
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

static void leave(void) { s_game->shutdown(); }

static const Scene scene_devrun = {"devrun", enter, update, draw, leave};

const Scene* devrun_scene(const GameDef* g, const MatchSetup* s) {
    s_game = g;
    s_setup = *s;
    return &scene_devrun;
}

void devrun_start(const GameDef* g, const MatchSetup* s) { app_goto(devrun_scene(g, s)); }
