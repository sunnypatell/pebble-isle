// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// mode=flow autotest: a scripted menu bot that drives remote 0 like a person
// (eased pointer moves, short button taps) through every screen, takes a shot of
// each state and checks the flow's invariants. matches are played by each game's
// own test bot; this one stays hands-off until the results screen.
#include "flow.h"
#include "studio_ui.h"
#include "../core/storage.h"

#include <stdio.h>
#include <stdlib.h>

typedef enum { B_WAIT_SCENE, B_WAIT, B_SHOT, B_CLICK, B_MOVE, B_PRESS, B_WAIT_COND, B_FP_PICK, B_DRAG, B_CALL, B_LOOP, B_SKIP, B_FINISH,
               B_PAD, B_LINK, B_AIM, B_DRAW, B_MASH, B_SET } BKind;
typedef bool (*BFn)(void);
typedef struct {
    BKind kind;
    const char* s;
    float f;
    u32 btn;
    BFn fn;
    float timeout;
} BStep;

#define MAX_STEPS 512
static BStep s_steps[MAX_STEPS];
static int s_ns, s_pc;
static float s_step_t, s_sub_t;
static int s_sub;
static int s_on = -1;
static bool s_ready;
static u32 s_last_frame = 0xffffffffu;
static char s_names[MAX_STEPS][64];
static int s_loop_at;
// pointer + buttons
static float s_fx, s_fy, s_tx, s_ty, s_dur;
static bool s_moving;
static u32 s_hold;
static int s_hold_frames;
static bool s_release_pending;
static u32 s_plays_before;
static int s_who;                 // remote the script drives

bool bot_on(void) {
    if (s_on < 0) s_on = test_active() && !strcmp(test_get("mode", ""), "flow");
    return s_on == 1;
}

static void add(BKind k, const char* s, float f, u32 btn, BFn fn, float timeout) {
    if (s_ns >= MAX_STEPS) return;
    s_steps[s_ns++] = (BStep){k, s, f, btn, fn, timeout};
}
static const char* name(const char* fmt, const char* a) {
    snprintf(s_names[s_ns], sizeof s_names[0], fmt, a);
    return s_names[s_ns];
}
static void wait_scene(const char* sc, float timeout) { add(B_WAIT_SCENE, sc, 0, 0, NULL, timeout); }
static void wait_s(float t) { add(B_WAIT, NULL, t, 0, NULL, t + 5); }
static void shot(const char* n) { add(B_SHOT, n, 0, 0, NULL, 5); }
static void click(const char* id) { add(B_CLICK, id, 0, 0, NULL, 12); }
static void hover(const char* id) { add(B_MOVE, id, 0, 0, NULL, 12); }
static void press(u32 b) { add(B_PRESS, NULL, 0, b, NULL, 5); }
static void wait_cond(BFn fn, float timeout) { add(B_WAIT_COND, NULL, 0, 0, fn, timeout); }
static void call(BFn fn) { add(B_CALL, NULL, 0, 0, fn, 5); }

// ---------------------------------------------------------------- checks

static bool is_paused(void) { return g_bot_paused; }
static bool not_paused(void) { return !g_bot_paused && !strcmp(app_scene()->name, "match"); }
static bool nudge_open(void) { return g_bot_title_nudge; }
static bool match_running(void) { return !strcmp(app_scene()->name, "match") && app_scene_time() > 0.5f && !app_transitioning(); }
static bool results_ready(void) { float x, y, w, h; return ui_target_find("results.next", &x, &y, &w, &h); }
static bool capture_plays(void) { s_plays_before = g_save.plays; return true; }

static bool check_setup(void) {
    const MatchSetup* s = &g_flow.setup;
    int humans = 0;
    for (int i = 0; i < s->count; i++) humans += s->human[i];
    test_expect(s->count >= 1 && s->count <= MAX_PLAYERS, "setup count %d valid", s->count);
    test_expect(humans == 1 && s->human[0] && s->pad[0] == 0, "P1 is the only human on pad 0 (humans=%d)", humans);
    test_log("bot: setup ok, %d players, skill %d", s->count, s->cpu_skill);
    return true;
}

static bool check_result(void) {
    const GameDef* g = flow_game();
    const MatchSetup* s = &g_flow.setup;
    test_expect(g_flow.has_result, "%s: result recorded", g->id);
    bool first = false;
    for (int i = 0; i < s->count; i++) {
        test_expect(g_flow.place[i] >= 1 && g_flow.place[i] <= s->count, "%s: place %d in range", g->id, g_flow.place[i]);
        first |= g_flow.place[i] == 1;
    }
    test_expect(first, "%s: someone placed first", g->id);
    test_expect(g_save.plays == s_plays_before + 1, "%s: plays %u -> %u", g->id, (unsigned)s_plays_before, (unsigned)g_save.plays);
    if (g_flow.res.record_score > 0)
        test_expect(save_record(g->id) >= g_flow.res.record_score, "%s: record %d saved (have %d)", g->id, g_flow.res.record_score, save_record(g->id));
    if (g_flow.party) {
        int sum = 0;
        for (int i = 0; i < s->count; i++) sum += g_flow.gained[i];
        test_expect(sum > 0, "%s: party points awarded", g->id);
    }
    return true;
}

static bool check_music3(void) { test_expect(g_save.music_vol == 3, "music volume dragged to 3 (is %d)", g_save.music_vol); return true; }
static bool check_sfx7(void) { test_expect(g_save.sfx_vol == 7, "sfx volume stepped to 7 (is %d)", g_save.sfx_vol); return true; }
static bool check_saved(void) {
    SaveData tmp;
    int n = storage_read("save.dat", &tmp, sizeof tmp);
    test_expect(n == (int)sizeof tmp && tmp.music_vol == 3 && tmp.sfx_vol == 7, "volumes persisted to sd (read %d, %d/%d)", n, tmp.music_vol, tmp.sfx_vol);
    return true;
}
static bool check_party_done(void) {
    test_expect(g_save.party_runs >= 1, "party_runs recorded (%u)", (unsigned)g_save.party_runs);
    return true;
}

// ---------------------------------------------------------------- scripted runs

// do1=, do2=... replace the built-in walk with steps such as "scene:menu click:play shot:name"
static const struct { const char* n; u32 b; } BTNS[] = {
    {"A", BTN_A}, {"B", BTN_B}, {"1", BTN_1}, {"2", BTN_2}, {"+", BTN_PLUS}, {"-", BTN_MINUS}, {"HOME", BTN_HOME},
    {"UP", BTN_UP}, {"DOWN", BTN_DOWN}, {"LEFT", BTN_LEFT}, {"RIGHT", BTN_RIGHT}};

static u32 btn_named(const char* s) {
    for (int i = 0; i < ARRAY_LEN(BTNS); i++) if (!strcmp(BTNS[i].n, s)) return BTNS[i].b;
    return 0;
}

static void build_script(void) {
    for (int i = 1; i < 48; i++) {
        char key[8];
        snprintf(key, sizeof key, "do%d", i);
        for (const char* p = test_get(key, ""); *p;) {
            char tok[64];
            int n = 0;
            while (*p == ' ') p++;
            for (; *p && *p != ' '; p++) if (n < (int)sizeof tok - 1) tok[n++] = *p;
            tok[n] = 0;
            char* arg = strchr(tok, ':');
            if (!arg) continue;
            *arg++ = 0;
            float f = (float)atof(arg);
            const char* comma = strchr(arg, ',');
            const char* s = name("%s", arg);
            if (!strcmp(tok, "scene")) wait_scene(s, 600);
            else if (!strcmp(tok, "wait")) wait_s(f);
            else if (!strcmp(tok, "shot")) shot(s);
            else if (!strcmp(tok, "click")) click(s);
            else if (!strcmp(tok, "hover")) hover(s);
            else if (!strcmp(tok, "press")) press(btn_named(arg));
            else if (!strcmp(tok, "pad")) add(B_PAD, NULL, f, 0, NULL, 5);
            else if (!strcmp(tok, "on")) add(B_LINK, NULL, f, 1, NULL, 5);
            else if (!strcmp(tok, "off")) add(B_LINK, NULL, f, 0, NULL, 5);
            else if (!strcmp(tok, "aim")) add(B_AIM, s, f, 0, NULL, 5);
            else if (!strcmp(tok, "draw")) add(B_DRAW, s, 0, 0, NULL, 5);
            else if (!strcmp(tok, "mash")) add(B_MASH, NULL, f, comma ? btn_named(comma + 1) : 0, NULL, f + 5);
            else { *(arg - 1) = ':'; add(B_SET, name("%s", tok), 0, 0, NULL, 5); }
        }
    }
    add(B_FINISH, NULL, 0, 0, NULL, 5);
    test_log("bot: %d scripted steps", s_ns);
}

static int ints(const char* s, int* out, int n) {
    int k = 0;
    for (; k < n && *s; k++) {
        out[k] = atoi(s);
        s += strcspn(s, ",");
        if (*s) s++;
    }
    return k;
}

static void given_name(Peb* p, int i) {
    if (test_get_int("wide", 0)) snprintf(p->name, sizeof p->name, "WWWWWWWWWW");
    test_item("names", i, p->name, sizeof p->name);
}

static void lineup(int count, int humans) {
    MatchSetup* s = &g_flow.setup;
    memset(s, 0, sizeof *s);
    s->count = clampi(count, 1, MAX_PLAYERS);
    s->cpu_skill = 1;
    for (int i = 0; i < s->count; i++) {
        s->human[i] = i < humans;
        s->pad[i] = i;
        bool mine = i < humans && i < g_save.roster_count;
        s->peb[i] = test_get_int("same", 0) ? *peb_sample(2) : mine ? g_save.roster[i] : *peb_sample(i * 5 + 2);
        g_flow.src[i] = mine ? i : -1;
        given_name(&s->peb[i], i);
    }
}

// puts the front end into a named state: everything a player could reach, without playing for it
static void run_set(const char* tok) {
    const char *arg = strchr(tok, ':') + 1, *eq = strchr(arg, '=');
    int v[4] = {0}, p[4] = {0};
    ints(arg, v, 4);
    if (eq) ints(eq + 1, p, 4);
    if (!strncmp(tok, "go:", 3)) {
        static const Scene* const all[] = {&scene_title, &scene_menu, &scene_players, &scene_freeplay, &scene_records, &scene_options, &scene_credits};
        for (int i = 0; i < ARRAY_LEN(all); i++) if (!strcmp(all[i]->name, arg)) app_goto(all[i]);
    } else if (!strncmp(tok, "roster", 6)) {
        g_save.roster_count = (u8)clampi(v[0], 0, ROSTER_MAX);
        for (int i = 0; i < g_save.roster_count; i++) {
            if (i) peb_random(&g_save.roster[i], 300 + i * 7);
            given_name(&g_save.roster[i], i);
            g_save.trophies[i] = (u8)(v[1] * (i % 3));
        }
    } else if (!strncmp(tok, "stars", 5)) {
        for (int i = 0; i < g_game_count; i++) {
            snprintf(g_save.medal_id[i], sizeof g_save.medal_id[0], "%s", g_games[i]->id);
            g_save.medal[i] = (u8)clampi(v[0] - i * 4, 0, 4);
            if (v[1]) save_submit_record(g_games[i]->id, v[1]);
        }
    } else if (!strncmp(tok, "with", 4) && eq) {
        char key[16];
        snprintf(key, sizeof key, "%.*s", (int)(eq - arg), arg);
        test_set(key, eq + 1);
    } else if (!strncmp(tok, "best", 4) && eq) {
        char id[12];
        snprintf(id, sizeof id, "%.*s", (int)(eq - arg), arg);
        save_submit_record(id, p[0]);
    } else if (!strncmp(tok, "played", 6)) {
        g_save.plays = (u32)v[0];
        g_save.party_runs = (u32)v[1];
    } else if (!strncmp(tok, "lineup", 6)) {
        lineup(v[0], v[1]);
    } else if (!strncmp(tok, "play", 4) || !strncmp(tok, "result", 6)) {
        char id[16];
        snprintf(id, sizeof id, "%.*s", (int)strcspn(arg, "="), arg);
        for (int i = 0; i < g_game_count; i++) if (!strcmp(g_games[i]->id, id)) g_flow.game = i;
        if (tok[0] == 'p') { flow_play(g_flow.game); return; }
        MatchResult r;
        memset(&r, 0, sizeof r);
        r.record_score = test_get_int("record", -1);
        snprintf(r.stat_name, sizeof r.stat_name, "%s", test_get("stat", "Points"));
        for (int i = 0; i < 4; i++) {
            r.score[i] = p[i];
            if (!test_item("labels", i, r.label[i], sizeof r.label[0])) snprintf(r.label[i], sizeof r.label[0], "%d pts", p[i]);
        }
        flow_finish_match(&r);
        app_goto(&scene_results);
    } else {
        // standings:<round>,<length>=<points before> and ceremony:<points>; with:gain= and with:wins= go along
        bool end = !strncmp(tok, "ceremony", 8);
        const int* pts = end ? v : p;
        g_flow.party = true;
        g_flow.length = end ? 3 : v[1];
        g_flow.round = end ? 2 : v[0] - 1;
        for (int i = 0; i < g_flow.length && i < PARTY_MAX_GAMES; i++) g_flow.order[i] = i % g_game_count;
        for (int i = 0; i < MAX_PLAYERS; i++) {
            static int gain[4], wins[4];
            if (!i) { ints(test_get("gain", "0,1,4,2"), gain, 4); memset(wins, -1, sizeof wins); ints(test_get("wins", ""), wins, 4); }
            g_flow.prev_points[i] = pts[i];
            g_flow.gained[i] = end ? 0 : gain[i];
            g_flow.place[i] = 4 - gain[i] + gain[i] / 4;
            g_flow.points[i] = pts[i] + g_flow.gained[i];
            g_flow.wins[i] = wins[i] >= 0 ? wins[i] : pts[i] / 4;
        }
        app_goto(end ? &scene_ceremony : &scene_standings);
    }
}

// random presses and pointer jumps on every connected remote: nothing may stick, skip or double up
static void mash(u32 only) {
    static Rng r;
    static u32 held[MAX_PLAYERS];
    if (!r.s) r.s = g_rng.s ^ 77;
    // mostly forward: A and the d-pad four times as often as each of the others
    static const u8 pick[] = {0, 0, 0, 0, 1, 2, 3, 4, 5, 7, 8, 9, 10};
    for (int c = 0; c < MAX_PLAYERS; c++) {
        if (!g_pad[c].connected) continue;
        if (rng_int(&r, 4) == 0) held[c] = held[c] ? 0 : only ? only : BTNS[pick[rng_int(&r, ARRAY_LEN(pick))]].b;
        sim_hold(c, held[c]);
        if (rng_int(&r, 20) == 0) sim_point(c, rng_range(&r, 0, UI_W), rng_range(&r, 0, UI_H));
    }
}

// ---------------------------------------------------------------- script

static void build(void) {
    if (*test_get("do1", "")) { build_script(); return; }
    bool party = test_get_int("party", 0) != 0;
    wait_scene("title", 5);
    wait_s(1.0f); shot("title_intro");
    wait_s(5.6f); shot("title");
    press(BTN_A);
    wait_cond(nudge_open, 4); wait_s(0.5f); shot("title_nudge");
    click("title.later");
    wait_scene("menu", 5);
    wait_s(0.7f); shot("menu");
    if (!party) {
        hover("menu.freeplay"); wait_s(0.4f); shot("menu_hover");
        press(BTN_HOME); wait_s(0.45f); shot("menu_quit_confirm");
        click("confirm.no"); wait_s(0.3f);
        click("menu.freeplay");
    } else {
        click("menu.party");
    }
    wait_scene("players", 5);
    wait_s(0.8f); shot(party ? "party_players" : "players");
    click("players.p0.next"); wait_s(0.35f);
    if (!party) {
        shot("players_pick");
        click("players.minus"); click("players.plus");
        click("players.lvl2"); click("players.lvl1");
        wait_s(0.3f); shot("players_ready");
    } else {
        click("players.more"); wait_s(0.3f); shot("party_players_ready");
    }
    click("players.start");
    if (!party) {
        wait_scene("freeplay", 5);
        call(check_setup);
        wait_s(0.7f); shot("freeplay");
        for (int k = 0; k < g_game_count; k++) {
            const char* id = g_games[k]->id;
            add(B_FP_PICK, NULL, (float)k, 0, NULL, 20);
            wait_s(0.35f); shot(name("freeplay_%s", id));
            // one game runs as a solo challenge so that path is covered too: harbor havoc, whose first
            // mission is short (some ladders run a quarter of an hour)
            bool solo = !strcmp(id, "skiff");
            click(solo ? "fp.solo" : "fp.card");
            wait_scene("intro", 5);
            call(capture_plays);
            wait_s(1.0f); shot(name("intro_%s", id));
            if (!strcmp(id, "puck")) {
                // the way-to-play plate: pointer and A steps forward, the d-pad steps back
                click("intro.mode"); wait_s(0.4f); shot("intro_mode_puck");
                press(BTN_LEFT); wait_s(0.3f);
            }
            hover("intro.howto");
            press(BTN_A); wait_s(0.2f); shot(name("intro_ready_%s", id));
            wait_scene("match", 10);
            if (k == 0) {
                wait_cond(match_running, 20);
                press(BTN_PLUS);
                wait_cond(is_paused, 3); wait_s(0.35f); shot("pause");
                click("pause.howto"); wait_s(0.5f); shot("pause_howto");
                press(BTN_B); wait_s(0.3f);
                click("pause.about"); wait_s(1.4f); shot("about_pause");
                press(BTN_B); wait_s(0.4f);
                click("pause.quit"); wait_s(0.35f); shot("pause_quit_confirm");
                click("confirm.no"); wait_s(0.2f);
                click("pause.resume");
                wait_cond(not_paused, 3);
            }
            wait_scene("results", 900);
            wait_s(1.0f); shot(name("results_%s_reveal", id));
            wait_cond(results_ready, 15); wait_s(0.3f); shot(name("results_%s", id));
            call(check_result);
            if (solo) {
                click("results.again");
                wait_scene("intro", 5);
                wait_s(0.5f);
                press(BTN_B);
                wait_scene("freeplay", 5);
            } else {
                click("results.next");
                wait_scene("freeplay", 5);
            }
        }
        press(BTN_B); wait_scene("players", 5);
        press(BTN_B); wait_scene("menu", 5);
        // options
        click("menu.options"); wait_scene("options", 5);
        wait_s(0.5f); shot("options");
        add(B_DRAG, "options.music.track", 0.3f, 0, NULL, 10);
        call(check_music3);
        press(BTN_DOWN); press(BTN_LEFT); press(BTN_LEFT);
        call(check_sfx7);
        wait_s(0.3f); shot("options_changed");
        click("options.rumble"); wait_s(0.3f); shot("options_rumble");
        click("options.rumble");
        click("options.steady"); wait_s(0.3f); shot("options_steady");
        click("options.steady");
        for (int i = 1; i <= 4; i++) { click("options.colors"); wait_s(0.4f); shot(i == 1 ? "options_protan" : i == 2 ? "options_deutan" : i == 3 ? "options_tritan" : "options_standard"); }
        click("options.about"); wait_s(1.4f); shot("about_options");
        press(BTN_B); wait_s(0.4f);
        click("options.erase"); wait_s(0.4f); shot("options_erase_confirm");
        click("confirm.no"); wait_s(0.2f);
        press(BTN_B); wait_scene("menu", 5);
        call(check_saved);
        // records
        click("menu.records"); wait_scene("records", 5);
        wait_s(0.9f); shot("records");
        press(BTN_RIGHT); wait_s(0.5f); shot("records_page2");
        press(BTN_B); wait_scene("menu", 5);
        // studio: open the first peb, look, back out
        click("menu.studio"); wait_scene("studio", 5);
        wait_s(0.8f); shot("roster");
        click("su.800"); wait_s(0.4f); click("confirm.yes");
        wait_s(1.0f); shot("studio");
        press(BTN_B); wait_s(0.7f); shot("roster_back");
        press(BTN_B); wait_scene("menu", 5);
        wait_s(0.4f);
        add(B_FINISH, NULL, 0, 0, NULL, 5);
    } else {
        s_loop_at = s_ns;
        wait_scene("intro", 8);
        call(capture_plays);
        wait_s(0.8f); shot("party_intro_r{r}");
        hover("intro.howto");
        press(BTN_A);
        wait_scene("match", 10);
        wait_scene("results", 900);
        wait_s(1.0f); shot("party_results_r{r}_reveal");
        wait_cond(results_ready, 15); wait_s(0.3f); shot("party_results_r{r}");
        call(check_result);
        click("results.next");
        add(B_SKIP, "ceremony", 5, 0, NULL, 8);   // the last game goes straight there
        wait_scene("standings", 5);
        wait_s(2.4f); shot("standings_r{r}");
        click("standings.next");
        add(B_LOOP, NULL, (float)s_loop_at, 0, NULL, 8);
        wait_scene("ceremony", 5);
        wait_s(1.4f); shot("ceremony_places");
        wait_s(4.4f); shot("ceremony_banner");
        wait_s(3.0f); shot("ceremony_closeup");
        wait_s(2.0f); shot("ceremony_final");
        call(check_party_done);
        click("ceremony.next");
        wait_scene("menu", 5);
        wait_s(0.8f); shot("menu_after_party");
        click("menu.records"); wait_scene("records", 5);
        wait_s(0.9f); shot("records_after_party");
        press(BTN_B); wait_scene("menu", 5);
        add(B_FINISH, NULL, 0, 0, NULL, 5);
    }
    test_log("bot: %d steps (%s)", s_ns, party ? "party" : "free play");
}

// ---------------------------------------------------------------- runtime

static void begin_move(float tx, float ty) {
    s_fx = g_pad[s_who].px; s_fy = g_pad[s_who].py;
    s_tx = tx; s_ty = ty;
    float d = sqrtf((tx - s_fx) * (tx - s_fx) + (ty - s_fy) * (ty - s_fy));
    s_dur = clampf(0.22f + d / 1500.0f, 0.22f, 0.7f);
    s_moving = true;
}

static bool move_done(void) {
    float u = saturate(s_sub_t / s_dur);
    float e = ease_in_out(u);
    float dx = s_tx - s_fx, dy = s_ty - s_fy;
    float arc = sinf(u * PI_F) * 0.08f;
    float x = s_fx + dx * e - dy * arc, y = s_fy + dy * e + dx * arc;
    sim_point(s_who, x, y);
    if (u >= 1) { s_moving = false; return true; }
    return false;
}

static void tap(u32 b) {
    s_hold = b;
    s_hold_frames = 3;
}

static void expand(char* out, int n, const char* fmt) {
    int o = 0;
    for (const char* p = fmt; *p && o < n - 1; p++) {
        if (!strncmp(p, "{r}", 3)) { o += snprintf(out + o, n - o, "%d", g_flow.round + 1); p += 2; }
        else out[o++] = *p;
    }
    out[o < n ? o : n - 1] = 0;
}

// a click: glide to the target, settle, tap A. returns true when finished
static bool find_target(const char* id, float* x, float* y, float* w, float* h) {
    return strncmp(id, "su.", 3) ? ui_target_find(id, x, y, w, h) : su_rect(atoi(id + 3), x, y, w, h);
}

static bool run_click(const char* id, bool press_it) {
    float x, y, w, h;
    switch (s_sub) {
        case 0:
            if (!find_target(id, &x, &y, &w, &h)) return false;
            // aim a little off-center, the way a hand would
            begin_move(x + w * (0.5f + 0.12f * sinf(s_pc * 1.7f)), y + h * (0.5f + 0.1f * cosf(s_pc * 2.3f)));
            s_sub = 1; s_sub_t = 0;
            return false;
        case 1:
            if (move_done()) { s_sub = 2; s_sub_t = 0; }
            return false;
        case 2:
            if (s_sub_t < 0.12f) return false;
            if (!press_it) return true;
            tap(BTN_A);
            s_sub = 3; s_sub_t = 0;
            return false;
        default:
            return s_hold_frames == 0 && s_sub_t > 0.18f;
    }
}

static bool run_step(BStep* st) {
    const char* sc = app_scene()->name;
    switch (st->kind) {
        case B_WAIT_SCENE:
            if (strcmp(sc, st->s) || app_transitioning() || app_scene_time() < 0.35f) return false;
            if (strcmp(st->s, "match")) sim_hold(s_who, 0);
            return true;
        case B_WAIT: return s_step_t >= st->f;
        case B_SHOT: {
            char n[64];
            expand(n, sizeof n, st->s);
            test_shot_flow(n);
            return true;
        }
        case B_CLICK: return run_click(st->s, true);
        case B_MOVE: return run_click(st->s, false);
        case B_PRESS:
            if (s_sub == 0) { tap(st->btn); s_sub = 1; s_sub_t = 0; return false; }
            return s_hold_frames == 0 && s_sub_t > 0.15f;
        case B_WAIT_COND: return st->fn();
        case B_CALL: st->fn(); return true;
        case B_FP_PICK:
            if (s_sub == 0 && g_bot_freeplay_focus == (int)st->f && !strcmp(sc, "freeplay")) return true;
            if (run_click("fp.next", true)) { s_sub = 0; s_sub_t = 0; }
            return false;
        case B_DRAG: {
            float x, y, w, h;
            if (!ui_target_find(st->s, &x, &y, &w, &h)) return false;
            float cy = y + h * 0.5f;
            if (s_sub == 0) { begin_move(x + w * g_save.music_vol / 10.0f, cy); s_sub = 1; s_sub_t = 0; return false; }
            if (s_sub == 1) { if (move_done()) { s_sub = 2; s_sub_t = 0; } return false; }
            if (s_sub == 2) { if (s_sub_t > 0.1f) { s_hold = BTN_A; s_hold_frames = 1000; begin_move(x + w * st->f, cy); s_sub = 3; s_sub_t = 0; } return false; }
            if (s_sub == 3) { if (move_done()) { s_sub = 4; s_sub_t = 0; } return false; }
            if (s_sub == 4) { if (s_sub_t > 0.1f) { s_hold_frames = 1; s_sub = 5; s_sub_t = 0; } return false; }
            return s_sub_t > 0.2f;
        }
        case B_LOOP:
            if (app_transitioning()) return false;
            if (!strcmp(sc, "intro")) { s_pc = (int)st->f - 1; return true; }
            return !strcmp(sc, "ceremony");
        case B_SKIP:
            if (app_transitioning() || !strcmp(sc, "results")) return false;
            if (!strcmp(sc, st->s)) s_pc += (int)st->f;
            return true;
        case B_FINISH:
            test_log("bot: script complete");
            test_finish(true, NULL);
            return false;
        case B_PAD: s_who = clampi((int)st->f, 0, MAX_PLAYERS - 1); return true;
        case B_LINK: sim_connect(clampi((int)st->f, 0, MAX_PLAYERS - 1), st->btn != 0); return true;
        case B_AIM: {
            int v[2] = {0};
            ints(st->s, v, 2);
            sim_point(s_who, (float)v[0], (float)v[1]);
            return true;
        }
        case B_DRAW: {
            // a held down all the way there: several in a row are one stroke
            int v[2] = {0};
            ints(st->s, v, 2);
            if (!s_sub) { begin_move((float)v[0], (float)v[1]); s_sub = 1; s_sub_t = 0; }
            s_hold = BTN_A;
            s_hold_frames = 3;
            return move_done();
        }
        case B_MASH:
            if (s_step_t < st->f) { mash(st->btn); return false; }
            for (int c = 0; c < MAX_PLAYERS; c++) sim_hold(c, 0);
            return true;
        case B_SET: run_set(st->s); return true;
    }
    return true;
}

void bot_tick(void) {
    if (!bot_on()) return;
    u32 f = gfx_frame_count();
    if (f == s_last_frame) return;
    s_last_frame = f;
    static int last_music = -2;
    if ((int)music_current() != last_music) {
        last_music = (int)music_current();
        test_log("music: %d in %s", last_music, app_scene()->name);
    }
    // per-scene render cost, so budget regressions point at a screen
    static const Scene* cost_scene;
    static u32 cost_tris, cost_draws;
    if (app_scene() != cost_scene) {
        if (cost_scene) test_log("cost: %s max tris %u draws %u", cost_scene->name, (unsigned)cost_tris, (unsigned)cost_draws);
        cost_scene = app_scene();
        cost_tris = cost_draws = 0;
    }
    if (app_scene_time() > 0.1f) {
        if (gfx_tris_last_frame() > cost_tris) cost_tris = gfx_tris_last_frame();
        if (gfx_draws_last_frame() > cost_draws) cost_draws = gfx_draws_last_frame();
    }
    if (!s_ready) {
        s_ready = true;
        sim_connect(0, true);
        sim_point(0, UI_W * 0.5f, UI_H * 0.62f);
        build();
    }
    if (s_pc < s_ns) {
        BStep* st = &s_steps[s_pc];
        if (run_step(st)) {
            s_pc++;
            s_sub = 0;
            s_sub_t = 0;
            s_step_t = 0;
        } else {
            s_step_t += DT;
            s_sub_t += DT;
            if (s_step_t > st->timeout) {
                char why[160];
                snprintf(why, sizeof why, "bot stuck at step %d (kind %d, '%s') in scene %s", s_pc, st->kind, st->s ? st->s : "",
                         app_scene()->name);
                test_shot_flow("stuck");
                test_finish(false, why);
                s_pc = s_ns;
            }
        }
    }
    // buttons: a few frames down, then one release so the game bots get the pad back
    if (s_hold_frames > 0) {
        sim_hold(s_who, s_hold);
        s_hold_frames--;
        s_release_pending = true;
    } else if (s_release_pending) {
        sim_hold(s_who, 0);
        s_release_pending = false;
    }
}
