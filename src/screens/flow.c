// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "flow.h"

#include <stdio.h>

Flow g_flow;

int flow_lead_pad(void) { return clampi(g_flow.lead_pad, 0, MAX_PLAYERS - 1); }
void flow_set_lead_pad(int pad) { g_flow.lead_pad = clampi(pad, 0, MAX_PLAYERS - 1); }

const GameDef* flow_game(void) { return g_games[clampi(g_flow.game, 0, g_game_count - 1)]; }

const char* flow_goal(void) {
    const GameDef* g = flow_game();
    return g_flow.setup.count == 1 && g->goal_solo ? g->goal_solo : g->goal ? g->goal : g->tagline;
}

void flow_begin_session(bool party, int lead_pad) {
    g_flow.party = party;
    g_flow.lead_pad = clampi(lead_pad, 0, MAX_PLAYERS - 1);
    g_flow.has_result = false;
    g_flow.length = g_flow.round = 0;
    g_flow.solo = g_flow.rematch = false;
}

void flow_made_peb(int slot, int pad) {
    g_flow.made = slot + 1;
    g_flow.made_by = pad >= 0 ? pad : g_flow.lead_pad;
    g_flow.made_peb = g_save.roster[slot];
}

bool flow_game_fits(const GameDef* g, int count) { return count >= g->min_players && count <= g->max_players; }

void flow_freeplay_range(int* lo, int* hi) {
    int a = MAX_PLAYERS, b = 1;
    for (int i = 0; i < g_game_count; i++) {
        a = clampi(g_games[i]->min_players < a ? g_games[i]->min_players : a, 1, MAX_PLAYERS);
        b = clampi(g_games[i]->max_players > b ? g_games[i]->max_players : b, 1, MAX_PLAYERS);
    }
    *lo = a; *hi = b;
}

void flow_party_range(int* lo, int* hi) {
    int a = 2, b = MAX_PLAYERS;
    for (int i = 0; i < g_game_count; i++) {
        if (g_games[i]->min_players > a) a = g_games[i]->min_players;
        if (g_games[i]->max_players < b) b = g_games[i]->max_players;
    }
    if (a > b) a = b;
    *lo = clampi(a, 1, MAX_PLAYERS); *hi = clampi(b, 1, MAX_PLAYERS);
}

// autotest: card=none, restored or full stands in for what the card in the console would do
static bool card_is(const char* what) { return !strcmp(test_get("card", ""), what); }
static bool s_save_open;            // a save whose outcome nobody has asked for yet

bool flow_card(void) { return save_card() && !card_is("none"); }
bool flow_restored(void) { return save_restored_from_backup() || card_is("restored"); }

static bool save_landed(void) { return save_available() && !card_is("full"); }

bool flow_save(void) { return s_save_open = flow_card() && save_commit(); }
bool flow_saving(void) { return s_save_open && save_busy(); }

bool flow_save_failed(void) {
    if (!s_save_open || save_busy()) return false;
    s_save_open = false;
    return !save_landed();
}

const char* flow_quit_note(void) {
    if (!flow_card()) return "There's no SD card or USB drive, so this session's progress will be lost.";
    return save_landed() ? "Your Pebs, medals and records are saved." : "The last save failed, so new progress will be lost.";
}

void flow_play_solo(int gi) {
    if (!g_flow.solo) g_flow.lineup = g_flow.setup;
    g_flow.solo = true;
    MatchSetup* s = &g_flow.setup;
    s->count = 1;
    for (int i = 1; i < MAX_PLAYERS; i++) s->human[i] = false;
    test_log("freeplay: solo challenge on %s", g_games[clampi(gi, 0, g_game_count - 1)]->id);
    flow_play(gi);
}

void flow_end_solo(void) {
    if (!g_flow.solo) return;
    g_flow.setup = g_flow.lineup;
    g_flow.solo = false;
}

int flow_spare(u32 down) {
    const MatchSetup* s = &g_flow.setup;
    for (int c = 0; c < MAX_PLAYERS; c++) {
        bool seated = !g_pad[c].connected || (down && !(g_pad[c].down & down));
        for (int i = 0; i < s->count; i++) seated |= s->human[i] && s->pad[i] == c;
        if (!seated) return c;
    }
    return -1;
}

bool flow_step_in(int seat, u32 down) {
    int c = flow_spare(down);
    if (c < 0) return false;
    input_swap(g_flow.setup.pad[seat], c);
    test_log("flow: a spare remote takes over for P%d", seat + 1);
    return true;
}

int flow_cpu_seat(void) {
    for (int i = 0; i < g_flow.setup.count; i++) if (!g_flow.setup.human[i]) return i;
    return -1;
}

bool flow_sit_down(u32 down) {
    int seat = flow_cpu_seat(), c = flow_spare(down);
    if (seat < 0 || c < 0) return false;
    g_flow.setup.human[seat] = true;
    g_flow.setup.pad[seat] = c;
    g_flow.sat_down |= 1u << seat;
    test_log("flow: remote %d sits down as P%d", c, seat + 1);
    return true;
}

void flow_play(int gi) {
    g_flow.game = clampi(gi, 0, g_game_count - 1);
    g_flow.setup.seed = rng_u32(&g_rng);
    g_flow.setup.party = g_flow.party;
    int v = game_variant_next(g_games[g_flow.game], g_flow.variant[g_flow.game & 15], 1, g_flow.setup.count);
    g_flow.setup.variant = v < 0 ? 0 : v;
    g_flow.has_result = false;
    app_goto(&scene_intro);
}

void flow_party_start(int length) {
    int pool[PARTY_MAX_GAMES], n = 0;
    for (int i = 0; i < g_game_count && n < PARTY_MAX_GAMES; i++)
        if (flow_game_fits(g_games[i], g_flow.setup.count)) pool[n++] = i;
    for (int i = n - 1; i > 0; i--) {
        int j = rng_int(&g_rng, i + 1);
        int t = pool[i]; pool[i] = pool[j]; pool[j] = t;
    }
    g_flow.length = clampi(length, 1, n > 0 ? n : 1);
    for (int i = 0; i < g_flow.length; i++) g_flow.order[i] = n > 0 ? pool[i] : 0;
    g_flow.round = 0;
    memset(g_flow.points, 0, sizeof g_flow.points);
    memset(g_flow.prev_points, 0, sizeof g_flow.prev_points);
    memset(g_flow.wins, 0, sizeof g_flow.wins);
    test_log("party: %d games, %d players", g_flow.length, g_flow.setup.count);
    flow_play(g_flow.order[0]);
}

int flow_party_points(int place, int count) {
    if (place == 1) return 4;
    if (count > 1 && place == count) return 0;
    if (place == 2) return 2;
    if (place == 3) return 1;
    return 0;
}

bool flow_last_game(void) { return g_flow.party && g_flow.round == g_flow.length - 1; }

void flow_finish_match(const MatchResult* r) {
    const GameDef* g = flow_game();
    MatchSetup* s = &g_flow.setup;
    g_flow.res = *r;
    match_places(r, s->count, g_flow.place);
    g_save.plays++;
    g_flow.new_record = r->record_score >= 0 && save_submit_record(g->id, r->record_score);
    g_flow.medal = progress_report(g, s, r);
    for (int i = 0; i < MAX_PLAYERS; i++) {
        g_flow.prev_points[i] = g_flow.points[i];
        g_flow.gained[i] = 0;
    }
    if (g_flow.party) {
        for (int i = 0; i < s->count; i++) {
            g_flow.gained[i] = flow_party_points(g_flow.place[i], s->count) * (flow_last_game() ? 2 : 1);
            g_flow.points[i] += g_flow.gained[i];
            if (g_flow.place[i] == 1) g_flow.wins[i]++;
        }
    }
    flow_save();
    g_flow.has_result = true;
    for (int i = 0; i < s->count; i++)
        test_log("result %s slot %d (%s, %s): place %d score %d label '%s'", g->id, i, s->peb[i].name,
                 s->human[i] ? "human" : "cpu", g_flow.place[i], r->score[i], r->label[i]);
    test_log("match done: plays=%u new_record=%d medal=%d", (unsigned)g_save.plays, g_flow.new_record, g_flow.medal);
}

void flow_keep_run(const MatchResult* r) {
    const GameDef* g = flow_game();
    bool best = save_submit_record(g->id, r->record_score);
    if (progress_report(g, &g_flow.setup, r) != MEDAL_NONE || best) flow_save();
    test_log("run kept: %s record_score=%d best=%d", g->id, r->record_score, best);
}

int flow_champions(void) {
    int n = g_flow.setup.count, mask = 0, bp = -1, bw = -1;
    for (int i = 0; i < n; i++)
        if (g_flow.points[i] > bp || (g_flow.points[i] == bp && g_flow.wins[i] > bw)) { bp = g_flow.points[i]; bw = g_flow.wins[i]; }
    for (int i = 0; i < n; i++)
        if (g_flow.points[i] == bp && g_flow.wins[i] == bw) mask |= 1 << i;
    return mask;
}

int flow_champion(void) {
    int m = flow_champions();
    for (int i = 0; i < MAX_PLAYERS; i++) if (m & (1 << i)) return i;
    return 0;
}

void flow_medal_goal(const GameDef* g, char* out, int n) {
    Medal cur = progress_medal(g->id);
    if (cur >= MEDAL_PLATINUM) { snprintf(out, n, "Every medal earned"); return; }
    Medal next = (Medal)(cur + 1);
    int target = progress_target(g->id, next);
    const char* name = progress_medal_name(next);
    if (target < 0) {
        static const char* lv[] = {"Easy", "Normal", "Hard"};
        snprintf(out, n, "%s: win against %s CPUs", name, lv[clampi(next - 1, 0, 2)]);
        return;
    }
    // reads right whatever units the game prints
    char v[32];
    ui_fmt_record(v, sizeof v, g, target);
    const char* what = ui_record_name(g);
    snprintf(out, n, "%s: %c%s %s", name, what[0] | 32, what + 1, v);
}
