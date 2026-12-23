// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// bumper bay: sumo on the water. ride a bumper tube on a shrinking pontoon and dash rivals
// into the bay. versus is best-of rounds; a single player gets the challenge ladder.
#include "bumper.h"
#include "../../core/audio.h"
#include "../../core/crowd.h"
#include "../../core/draw2d.h"
#include "../../core/fx.h"
#include "../../core/hud.h"
#include "../../core/input.h"
#include "../../core/labels.h"
#include "../../core/test.h"
#include "../../core/world.h"

#include <stdio.h>

enum { PH_INTRO, PH_CARD, PH_COUNT, PH_PLAY, PH_ROUND_END, PH_WIPE, PH_FINISH, PH_VICTORY };

#define COUNT_DELAY 1.0f
#define LADDER_LIVES 3
#define LADDER_MAX_LIVES 5

static int s_phase;
static float s_pt;
static int s_round;
static int s_target;
static int s_round_winner;
static int s_match_winner;
static float s_go_t;
static float s_wipe_t = -1;
static bool s_awarded, s_ladder_won, s_ladder_over, s_over;
static float s_confetti_t;
static int s_start_stage;
static float s_auto_t[MAX_PLAYERS];    // seconds of play a cpu has covered for each remote

// fun metrics
static int s_winner_seq[32];
static int s_draws, s_rounds_done;
static float s_len_sum;
static int s_kos_total, s_saves_total, s_falls_total, s_sudden_rounds;
static bool s_deciding, s_comeback;
static int s_round_kos0, s_round_saves0;
static int s_lead_changes, s_last_leader = -1;

// test bookkeeping
enum { SH_BONK, SH_COLLAPSE, SH_SPLASH, SH_WAVE, SH_BALL, SH_SAVE, SH_SUDDEN, SH_COUNTER, SH_POWER, SH_GUARD, SH_COUNT_ };
static const char* SHOT_NAMES[SH_COUNT_] = {"first_bonk", "plank_collapse", "splash_out", "wave", "ball", "close_call", "sudden_death",
                                            "counter", "power_dash", "guard_break"};
static int s_shot_wait[SH_COUNT_];
static bool s_shot_done[SH_COUNT_];
static V3 s_prev_pos[MAX_PLAYERS];
static int s_prev_state[MAX_PLAYERS];
static int s_bot_presses[MAX_PLAYERS], s_bot_braces[MAX_PLAYERS];
static bool s_bot_prev_a[MAX_PLAYERS], s_bot_prev_b[MAX_PLAYERS];
static int s_guard_breaks;
static int s_logq;
static int s_play_shots;               // match summary lines still to write, one per frame
static bool s_fz_logged;
// robustness hooks (autotest only)
static bool s_fuzz;
static int s_fuzz_steps, s_fuzz_target, s_fuzz_matches, s_fuzz_events, s_fuzz_rounds;
static float s_ph_k = 1;          // phase timing scale, fast under fuzz
static float s_fz_ev_t = -1;      // the "everybody dash into one spot" event
static bool s_fz_a[MAX_PLAYERS], s_fz_b[MAX_PLAYERS];
static int s_fz_jump[MAX_PLAYERS];
static V3 s_fz_aim[MAX_PLAYERS];
static float s_disc_at, s_reco_at;
static bool s_disc_done, s_reco_done;
static int s_pause_stage, s_pause_draws, s_pause_slot;
static u32 s_updates, s_updates_seen;
static V3 s_pause_pos[MAX_PLAYERS];
static float s_pause_dash;
#define PT(x) ((x) * s_ph_k)

static bool finite_f(float x) {
    union { float f; u32 u; } v = {x};
    return (v.u & 0x7f800000u) != 0x7f800000u;
}

static void upper(char* dst, int n, const char* s) {
    int i = 0;
    for (; i < n - 1 && s[i]; i++) dst[i] = (s[i] >= 'a' && s[i] <= 'z') ? s[i] - 32 : s[i];
    dst[i] = 0;
}

// ---------------------------------------------------------------- setup

// the cast member at k, or the next one along who is not already in one of the first n seats
const Peb* bb_cast_pick(int k, int n) {
    for (int i = 0; i < n; i++)
        if (!strcmp(bb.setup.peb[i].name, peb_sample(k)->name)) k++, i = -1;
    return peb_sample(k);
}

static void setup_ladder_stage(void) {
    const BbStage* st = &BB_STAGES[clampi(bb.stage_idx, 0, BB_STAGE_COUNT - 1)];
    bb.stage = st;
    bb.n = 1 + clampi(st->rivals, 1, 3);
    for (int r = 0; r < 3; r++) {
        int slot = r + 1;
        bb.pers[slot] = st->pers[r];
        bb.skill[slot] = st->skill[r];
        bb.setup.human[slot] = false;
        bb.setup.pad[slot] = slot;
        // a recurring cast: each behaviour keeps its regulars across the ladder
        bb.setup.peb[slot] = *bb_cast_pick(st->pers[r] * 11 + (bb.stage_idx * 5 + r * 3) % 7, slot);
    }
    bb.round_len = st->round_len;
    bb.shrink_at = st->shrink_at;
    bb.ball_every = st->ball_every;
    bb.wave_every = st->wave_every;
}

static void schedule_hazards(void) {
    if (bb.mode == MODE_LADDER) {
        bb.next_ball = bb.ball_every > 0 ? bb.ball_every * rng_range(&bb.rng, 0.6f, 0.9f) : 1e9f;
        bb.next_wave = bb.wave_every > 0 ? bb.wave_every * rng_range(&bb.rng, 0.8f, 1.1f) + 2 : 1e9f;
        return;
    }
    bb.ball_every = 15.0f;
    bb.wave_every = 19.0f;
    bool ball_first = s_round == 1 || rng_f(&bb.rng) < 0.5f;
    bb.next_ball = ball_first ? rng_range(&bb.rng, 7.0f, 11.0f) : rng_range(&bb.rng, 15.0f, 19.0f);
    bb.next_wave = ball_first ? rng_range(&bb.rng, 15.0f, 19.0f) : rng_range(&bb.rng, 7.0f, 11.0f);
}

static void start_round(void) {
    if (bb.mode == MODE_LADDER) setup_ladder_stage();
    bb_raft_reset(bb.mode == MODE_LADDER ? bb.stage->shape : SHAPE_FULL);
    bb_players_spawn();
    bb_ai_reset_round();
    bb.round_t = 0;
    bb.shrink_t = bb.shrink_at;
    bb.sudden = false;
    bb.sudden_t = 0;
    bb.falls_this_round = 0;
    memset(&bb.ball, 0, sizeof bb.ball);
    memset(&bb.wave, 0, sizeof bb.wave);
    memset(bb.call, 0, sizeof bb.call);
    bb.cele_slot = -1;
    bb.timescale = 1;
    bb.hitpause = 0;
    schedule_hazards();
    music_set_tempo(1.0f);
    fx_clear();
    s_awarded = false;
    s_round_kos0 = s_round_saves0 = 0;
    for (int i = 0; i < bb.n; i++) {
        s_round_kos0 += bb.pl[i].kos;
        s_round_saves0 += bb.pl[i].saves;
        s_prev_pos[i] = bb.pl[i].pos;
        s_prev_state[i] = bb.pl[i].state;
    }
    if (bb.mode == MODE_LADDER)
        test_log("stage %d (%s): %d rivals, shape %d, lives %d", bb.stage_idx + 1, bb.stage->name, bb.n - 1, bb.stage->shape, bb.lives);
}

// banner lead-in before the 3-2-1: a full beat for round 1, shorter once everyone knows the drill
static float count_delay(void) { return bb.mode == MODE_LADDER ? 0 : (s_round == 1 ? COUNT_DELAY : 0.7f); }

static int at_match_point(void) {
    int c = 0;
    for (int i = 0; i < bb.n; i++) c += bb.pl[i].wins == s_target - 1;
    return c;
}

static int leader(void) {
    int best = -1, bw = 0;
    bool tie = false;
    for (int i = 0; i < bb.n; i++) {
        if (bb.pl[i].wins > bw) { bw = bb.pl[i].wins; best = i; tie = false; }
        else if (bb.pl[i].wins == bw && bw > 0) tie = true;
    }
    return tie ? -1 : best;
}

static void init(const MatchSetup* setup) {
    memset(&bb, 0, sizeof bb);
    bb.setup = *setup;
    bb.rng.s = (setup->seed * 2654435761u) ^ 0x5bd1e995u;
    if (!bb.rng.s) bb.rng.s = 1;
    bb.C = world_spot(SPOT_BAY);
    V3 isl = v3_sub(world_spot(SPOT_PLAZA), bb.C);
    isl.y = 0;
    bb.fwd = v3_len(isl) > 1 ? v3_norm(isl) : v3(0, 0, -1);
    bb.right = v3_norm(v3_cross(bb.fwd, v3(0, 1, 0)));
    int stage = test_active() ? test_get_int("stage", 0) : 0;
    bb.mode = (setup->count <= 1 || stage > 0) ? MODE_LADDER : MODE_VERSUS;
    int bot = test_active() ? test_get_int("botskill", setup->cpu_skill) : setup->cpu_skill;
    if (bb.mode == MODE_LADDER) {
        bb.setup.count = 1;
        bb.stage_idx = clampi(stage > 0 ? stage - 1 : 0, 0, BB_STAGE_COUNT - 1);
        s_start_stage = bb.stage_idx;
        bb.cleared = bb.stage_idx;
        bb.lives = LADDER_LIVES;
        bb.skill[0] = clampi(bot, 0, 2);
        bb.pers[0] = PERS_ALLROUND;
        s_target = 1;
    } else {
        bb.n = clampi(setup->count, 2, MAX_PLAYERS);
        int mix = test_active() ? test_get_int("mixskill", 0) : 0;
        int pbase = rng_int(&bb.rng, PERS_COUNT);
        for (int i = 0; i < MAX_PLAYERS; i++) {
            bb.skill[i] = clampi(setup->cpu_skill, 0, 2);
            if (mix) bb.skill[i] = i % 3;
            bb.pers[i] = (pbase + i) % PERS_COUNT;
            if (i < bb.n && setup->human[i]) { bb.skill[i] = clampi(bot, 0, 2); bb.pers[i] = PERS_ALLROUND; }
        }
        s_target = 2;
        bb.round_len = BB_ROUND_LEN;
        bb.shrink_at = 5.0f;
        // test hook: short rounds force sudden death
        int rl = test_active() ? test_get_int("round_len", 0) : 0;
        if (rl > 0) { bb.round_len = (float)rl; bb.shrink_at = minf(bb.shrink_at, rl * 0.5f); }
    }
    s_fuzz = test_active() && test_get_int("fuzz", 0);
    s_fuzz_target = test_get_int("fuzz_steps", 12000);
    s_fuzz_steps = s_fuzz_matches = s_fuzz_events = s_fuzz_rounds = 0;
    s_ph_k = s_fuzz ? 0.15f : 1.0f;
    s_fz_ev_t = -1;
    memset(s_fz_a, 0, sizeof s_fz_a);
    memset(s_fz_b, 0, sizeof s_fz_b);
    memset(s_fz_jump, 0, sizeof s_fz_jump);
    bb_pacifist = test_active() && test_get_int("pacifist", 0);
    s_disc_at = test_active() ? (float)test_get_int("disconnect_at", 0) : 0;
    s_reco_at = test_active() ? (float)test_get_int("reconnect_at", 0) : 0;
    s_disc_done = s_reco_done = false;
    s_pause_stage = test_active() && test_get_int("pausetest", 0) ? 0 : -1;
    s_updates = s_updates_seen = 0;
    world_set_time(TIME_DAY);
    audio_ambience(AMB_BAY, false);
    audio_ambience_volume(0.7f);
    bb_raft_reset(SHAPE_FULL);
    bb_draw_init();
    bb_ai_init();
    s_round = 1;
    s_match_winner = -1;
    s_round_winner = -1;
    s_draws = s_rounds_done = 0;
    s_len_sum = 0;
    s_kos_total = s_saves_total = s_falls_total = s_sudden_rounds = 0;
    s_deciding = s_comeback = s_ladder_won = s_ladder_over = s_over = false;
    s_lead_changes = 0;
    s_last_leader = -1;
    s_guard_breaks = 0;
    s_logq = 0;
    s_play_shots = 0;
    s_fz_logged = false;
    s_wipe_t = -1;
    memset(s_auto_t, 0, sizeof s_auto_t);
    memset(s_shot_wait, 0, sizeof s_shot_wait);
    memset(s_shot_done, 0, sizeof s_shot_done);
    memset(s_bot_presses, 0, sizeof s_bot_presses);
    memset(s_bot_braces, 0, sizeof s_bot_braces);
    start_round();
    bb.cam.dist = 0;
    bb_camera_update(DT, 0, CAM_INTRO);
    s_phase = PH_INTRO;
    s_pt = 0;
    // building the raft and textures is loading work, covered by the scene fade on hardware
    test_exempt_frame();
    if (test_active()) {
        for (int i = 0; i < bb.n; i++)
            if (bb.setup.human[i]) sim_connect(bb.setup.pad[i], true);
        test_log("bumper: mode %s, %d on the raft, target %d", bb.mode == MODE_LADDER ? "ladder" : "versus", bb.n, s_target);
        for (int i = 0; i < bb.n; i++)
            test_log("slot %d: %s %s, %s skill %d", i, bb.setup.peb[i].name, bb.setup.human[i] ? "human(bot)" : "cpu", bb_pers_name(bb.pers[i]), bb.skill[i]);
    }
}

static void fuzz_inputs(void) {
    Rng* r = &bb.rng;
    bool ev = s_fz_ev_t >= 0;
    for (int i = 0; i < bb.n; i++) {
        BbPlayer* p = &bb.pl[i];
        bool human = bb.setup.human[i] && !p->cpu_hold;
        int pad = bb.setup.pad[i];
        if (ev && p->state == PS_DECK) {
            // everyone fully charged, released together, aimed at the same spot
            V3 aim = v3(0.01f * i, BB_DECK_Y, 0);
            bool a = s_fz_ev_t < 0.85f;
            float x, y;
            if (human && bb_project(aim, &x, &y)) { sim_point(pad, x, y); sim_hold(pad, a ? BTN_A : 0); }
            else if (!human) { p->in.aim = aim; p->in.a = a; p->in.b = p->in.shake = false; }
            continue;
        }
        if (rng_f(r) < 0.03f) {
            s_fz_jump[i] = 10 + rng_int(r, 30);
            s_fz_aim[i] = v3(rng_range(r, -10, 10), BB_DECK_Y, rng_range(r, -10, 10));
        }
        if (rng_f(r) < 0.08f) s_fz_a[i] = !s_fz_a[i];
        if (rng_f(r) < 0.04f) s_fz_b[i] = !s_fz_b[i];
        bool shake = rng_f(r) < 0.015f;
        bool chaos = (i + s_fuzz_matches) % 2 == 0;
        if (human) {
            // pointer jumps (even off screen), button spam and shakes through the real pad
            if (s_fz_jump[i] > 0) sim_point(pad, rng_range(r, -40, UI_W + 40), rng_range(r, -40, UI_H + 40));
            if (chaos) sim_hold(pad, (s_fz_a[i] ? BTN_A : 0) | (s_fz_b[i] ? BTN_B : 0));
            if (shake) sim_shake(pad);
        } else if (chaos) {
            if (s_fz_jump[i] > 0) p->in.aim = s_fz_aim[i];
            p->in.a = s_fz_a[i];
            p->in.b = s_fz_b[i];
            p->in.shake = shake;
        }
        if (s_fz_jump[i] > 0) s_fz_jump[i]--;
    }
}

static void gather_inputs(void) {
    for (int i = 0; i < bb.n; i++) {
        BbPlayer* p = &bb.pl[i];
        if (bb.setup.human[i]) {
            Pad* pd = &g_pad[bb.setup.pad[i]];
            // a remote that drops out hands its slot to a cpu until it comes back
            p->off_t = pd->connected ? 0 : p->off_t + DT;
            bool hold = p->off_t > 0.3f;
            if (hold != p->cpu_hold) {
                p->cpu_hold = hold;
                test_log("slot %d remote %s", i, hold ? "disconnected, cpu takes over" : "reconnected, back to the player");
                bb_callout(i, hold ? "CPU COVERING" : "BACK IN");
            }
            if (hold) {
                if (s_phase == PH_PLAY) s_auto_t[i] += DT;
                bb_ai_think(i, DT, &p->in);
                continue;
            }
            if (test_active()) {
                BbInput want;
                bb_ai_think(i, DT, &want);
                bb_bot_drive(i, &want, 0);
            }
            V3 hit;
            float plane = p->state == PS_SWIM ? 0.0f : BB_DECK_Y;
            if (bb_pick(pd->px, pd->py, plane, &hit)) p->in.aim = hit;
            p->in.a = (pd->held & BTN_A) != 0;
            p->in.b = (pd->held & BTN_B) != 0;
            p->in.shake |= pd->shake || (pd->down & (BTN_DPAD | BTN_1));   // kept through a hit pause
            if (p->in.a && !s_bot_prev_a[i] && p->state == PS_DECK) s_bot_presses[i]++;
            if (p->in.b && !s_bot_prev_b[i] && p->state == PS_DECK) s_bot_braces[i]++;
            s_bot_prev_a[i] = p->in.a;
            s_bot_prev_b[i] = p->in.b;
        } else {
            bb_ai_think(i, DT, &p->in);
        }
    }
    if (s_fuzz) fuzz_inputs();
}

// ---------------------------------------------------------------- rounds

static void log_round(void) {
    int kos = 0, saves = 0;
    for (int i = 0; i < bb.n; i++) { kos += bb.pl[i].kos; saves += bb.pl[i].saves; }
    kos -= s_round_kos0;
    saves -= s_round_saves0;
    s_kos_total += kos;
    s_saves_total += saves;
    s_falls_total += bb.falls_this_round;
    s_len_sum += bb.round_t;
    s_sudden_rounds += bb.sudden;
    test_log("round %d: winner %d (%s) len %.1fs kos %d saves %d falls %d sudden %d wins %d/%d/%d/%d", s_round, s_round_winner,
             s_round_winner >= 0 ? bb.setup.peb[s_round_winner].name : "draw", bb.round_t, kos, saves, bb.falls_this_round, bb.sudden,
             bb.pl[0].wins, bb.pl[1].wins, bb.pl[2].wins, bb.pl[3].wins);
}

static void end_round(void) {
    int alive = -1, c = 0;
    for (int i = 0; i < bb.n; i++)
        if (bb.pl[i].state == PS_DECK) { alive = i; c++; }
    s_round_winner = c == 1 ? alive : -1;
    if (bb.mode == MODE_LADDER) s_round_winner = (bb.pl[0].state == PS_DECK) ? 0 : 1;
    s_phase = PH_ROUND_END;
    s_pt = 0;
    bool decisive = bb.mode == MODE_VERSUS && s_round_winner >= 0 && bb.pl[s_round_winner].wins + 1 >= s_target;
    if (decisive) bb.timescale = 0.4f;
    sfx_play(SFX_WHISTLE, 0.8f, 1.0f, 0);
    music_finish();
}

static void award_versus(void) {
    int w = s_round_winner;
    s_fuzz_rounds++;
    if (at_match_point() >= 2) s_deciding = true;
    if (w >= 0) {
        for (int j = 0; j < bb.n; j++)
            if (j != w && bb.pl[j].wins > bb.pl[w].wins) s_comeback = true;
        bb.pl[w].wins++;
        bb.cele_slot = w;
        BbPlayer* p = &bb.pl[w];
        bb_ping(p->pos, PLAYER_COLORS[w], 3.0f, 0.6f);
        sfx_play(SFX_CHEER, 0.7f, 1.0f, 0);
        sfx_play(SFX_VOICE_YAY, 0.8f, peb_voice(&bb.setup.peb[w]), 0);
        bb_rumble(w, 10);
        bb.cheer_t = 2.5f;
    } else {
        s_draws++;
        sfx_play(SFX_AWW, 0.7f, 1.0f, 0);
    }
    s_winner_seq[clampi(s_rounds_done, 0, 31)] = w;
    s_rounds_done++;
    int ld = leader();
    if (ld >= 0 && ld != s_last_leader) { if (s_last_leader >= 0) s_lead_changes++; s_last_leader = ld; }
    log_round();
    for (int i = 0; i < bb.n; i++)
        if (bb.pl[i].wins >= s_target) s_match_winner = i;
    // someone always gets there once enough rounds have a winner; only a run of no contests ends it on time afloat
    if (s_match_winner < 0 && s_rounds_done >= BB_MAX_ROUNDS) {
        int best = 0;
        for (int i = 1; i < bb.n; i++)
            if (bb.pl[i].wins > bb.pl[best].wins || (bb.pl[i].wins == bb.pl[best].wins && bb.pl[i].survive > bb.pl[best].survive)) best = i;
        s_match_winner = best;
    }
}

static void award_ladder(void) {
    bool won = s_round_winner == 0;
    s_fuzz_rounds++;
    s_winner_seq[clampi(s_rounds_done, 0, 31)] = won ? 0 : -1;
    s_rounds_done++;
    log_round();
    if (won) {
        bb.cleared = bb.stage_idx + 1;
        bb.cele_slot = 0;
        // milestone stages earn a spare tube, like an extra life
        if ((bb.stage_idx + 1) % 5 == 0 && bb.lives < LADDER_MAX_LIVES) {
            bb.lives++;
            test_log("ladder: bonus tube for clearing stage %d (%d lives)", bb.stage_idx + 1, bb.lives);
        }
        sfx_play(SFX_CHEER, 0.7f, 1.0f, 0);
        sfx_play(SFX_VOICE_YAY, 0.8f, peb_voice(&bb.setup.peb[0]), 0);
        bb.cheer_t = 2.5f;
        test_log("ladder: cleared stage %d", bb.stage_idx + 1);
        if (bb.stage_idx + 1 >= BB_STAGE_COUNT) { s_ladder_won = true; s_match_winner = 0; }
    } else {
        bb.lives--;
        sfx_play(SFX_AWW, 0.7f, 1.0f, 0);
        test_log("ladder: failed stage %d, %d lives left", bb.stage_idx + 1, bb.lives);
        if (bb.lives <= 0) s_ladder_over = true;
    }
}

// one summary line per frame: every test_log is an sd write, and a burst of them in one frame is a cpu spike
static void log_match(int part) {
    char seq[96] = {0};
    int o = 0;
    for (int r = 0; r < s_rounds_done && r < 32 && o < 88; r++) o += snprintf(seq + o, sizeof seq - o, "%s%d", r ? "," : "", s_winner_seq[r]);
    int top = 0, second = 0;
    for (int i = 0; i < bb.n; i++) {
        int w = bb.pl[i].wins;
        if (w > top) { second = top; top = w; }
        else if (w > second) second = w;
    }
    float nr = s_rounds_done > 0 ? (float)s_rounds_done : 1;
    int counters = 0, powers = 0;
    for (int i = 0; i < bb.n; i++) { counters += bb.pl[i].counters; powers += bb.pl[i].powers; }
    if (part == 0)
        test_log("fun: mode=%s winners=%s rounds=%d draws=%d deciding=%d close=%d comeback=%d lead_changes=%d avg_round=%.1fs "
             "kos_per_round=%.2f saves_per_round=%.2f falls_per_round=%.2f sudden_rounds=%d champion=%d skill=%d",
             bb.mode == MODE_LADDER ? "ladder" : "versus", seq, s_rounds_done, s_draws, s_deciding, top - second <= 1, s_comeback,
             s_lead_changes, s_len_sum / nr, s_kos_total / nr, s_saves_total / nr, s_falls_total / nr, s_sudden_rounds, s_match_winner,
             s_match_winner >= 0 ? bb.skill[s_match_winner] : -1);
    if (part == 1)
        test_log("depth: power_dashes=%d counters=%d guard_breaks=%d knockback n=%d avg=%.2f max=%.2f", powers, counters, s_guard_breaks,
                 bb.kb_n, bb.kb_n ? bb.kb_sum / bb.kb_n : 0.0f, bb.kb_max);
    if (part == 2 && bb.mode == MODE_LADDER)
        test_log("ladder: start %d reached stage %d cleared %d lives %d complete %d", s_start_stage + 1, bb.stage_idx + 1, bb.cleared, bb.lives, s_ladder_won);
    if (part == 3) {
        char buf[480];
        int k = 0;
        for (int i = 0; i < bb.n && k < 440; i++)
            k += snprintf(buf + k, sizeof buf - k, "%sslot %d %s %s skill %d: wins %d kos %d saves %d counters %d powers %d survive %.0fs",
                          i ? " | " : "", i, bb.setup.human[i] ? "human(bot)" : "cpu", bb_pers_name(bb.pers[i]), bb.skill[i], bb.pl[i].wins,
                          bb.pl[i].kos, bb.pl[i].saves, bb.pl[i].counters, bb.pl[i].powers, bb.pl[i].survive);
        test_log("slots: %s", buf);
    }
    if (part == 4) {
        char buf[200];
        int k = 0;
        for (int i = 0; i < bb.n && k < 160; i++)
            if (bb.setup.human[i]) k += snprintf(buf + k, sizeof buf - k, "%sslot %d A %d B %d", k ? ", " : "", i, s_bot_presses[i], s_bot_braces[i]);
        if (k) test_log("bot presses: %s", buf);
    }
}

// ---------------------------------------------------------------- test hooks

static void reset_match(void) {
    for (int i = 0; i < MAX_PLAYERS; i++) {
        BbPlayer* p = &bb.pl[i];
        p->wins = p->kos = p->saves = p->counters = p->powers = 0;
        p->survive = 0;
    }
    s_round = 1;
    s_rounds_done = s_draws = 0;
    s_len_sum = 0;
    s_kos_total = s_saves_total = s_falls_total = s_sudden_rounds = 0;
    s_deciding = s_comeback = false;
    s_lead_changes = 0;
    s_last_leader = -1;
    s_match_winner = s_round_winner = -1;
    s_ladder_won = s_ladder_over = s_over = false;
    bb.match_over = false;
    if (bb.mode == MODE_LADDER) { bb.stage_idx = s_start_stage; bb.cleared = s_start_stage; bb.lives = LADDER_LIVES; }
    start_round();
    s_phase = PH_COUNT;
    s_pt = 0;
    s_fuzz_matches++;
}

static void fuzz_log(void) {
    test_log("fuzz: steps=%d matches=%d rounds=%d extreme_events=%d collisions=%d energy_checks=%d energy_violations=%d "
             "max_kick_gain=%.2f max_overlap=%.3f max_speed=%.2f max_ke=%.1f void_frames=%d", s_fuzz_steps, s_fuzz_matches + 1,
             s_fuzz_rounds, s_fuzz_events, bb.n_collisions, bb.energy_checks, bb.energy_viol, bb.max_gain, bb.max_overlap,
             bb.max_speed_seen, bb.max_ke, bb.void_frames);
}

static void shot_events(void) {
    if (!test_active()) return;
    if (bb.ev_guard) { s_guard_breaks++; bb.ev_guard = false; s_shot_wait[SH_GUARD] = s_shot_wait[SH_GUARD] ? s_shot_wait[SH_GUARD] : (s_shot_done[SH_GUARD] ? 0 : 3); }
    bool ev[SH_COUNT_] = {bb.ev_first_bonk, bb.ev_collapse, bb.ev_splash, bb.ev_wave, bb.ev_ball, bb.ev_save,
                          bb.sudden, bb.ev_counter, bb.ev_power, false};
    static const int delay[SH_COUNT_] = {2, 18, 5, 70, 75, 3, 40, 3, 4, 3};
    for (int k = 0; k < SH_COUNT_; k++) {
        if (s_shot_done[k]) continue;
        if (ev[k] && !s_shot_wait[k]) s_shot_wait[k] = delay[k];
        if (s_shot_wait[k] > 0 && --s_shot_wait[k] == 0) {
            s_shot_done[k] = true;
            test_shot(SHOT_NAMES[k]);
        }
    }
    bb.ev_counter = bb.ev_power = false;
}

static void invariants(void) {
    if (!test_active()) return;
    float ke = 0;
    for (int i = 0; i < bb.n; i++) {
        BbPlayer* p = &bb.pl[i];
        bool ok = finite_f(p->pos.x) && finite_f(p->pos.y) && finite_f(p->pos.z) && finite_f(p->vel.x) && finite_f(p->vel.y) &&
                  finite_f(p->vel.z) && finite_f(p->twist) && finite_f(p->face) && finite_f(p->lean.x) && finite_f(p->lean.z);
        test_expect(ok, "slot %d has a non-finite state", i);
        float sp = v3_len(v3(p->vel.x, 0, p->vel.z));
        if (p->state == PS_DECK) {
            ke += 0.5f * sp * sp;
            test_expect(sp <= 22.5f, "slot %d deck speed %.1f out of bounds", i, sp);
        }
        test_expect(v3_len(v3(p->pos.x, 0, p->pos.z)) < 40.0f, "slot %d escaped the bay (%.1f, %.1f)", i, p->pos.x, p->pos.z);
    }
    test_expect(ke < 4 * 0.5f * 22.5f * 22.5f, "kinetic energy %.1f unbounded", ke);
    bb.max_ke = maxf(bb.max_ke, ke);
    // nobody stands on planks that dropped away: off the deck you are teetering on the lip (briefly) or falling
    bool live = s_phase == PH_PLAY;
    for (int i = 0; i < bb.n; i++) {
        BbPlayer* p = &bb.pl[i];
        if (p->state != PS_DECK || bb_supported(p->pos.x, p->pos.z)) continue;
        bb.void_frames++;
        if (live) test_expect(p->lip_t > 0 && p->lip_t <= 0.95f, "slot %d on a dropped cell without teetering (lip %.2f)", i, p->lip_t);
    }
    test_expect(finite_f(bb.ball.pos.x) && finite_f(bb.ball.pos.y) && finite_f(bb.ball.pos.z), "ball state non-finite");
    test_expect(finite_f(bb.tilt.x) && finite_f(bb.tilt.z) && finite_f(bb.bob), "raft wobble non-finite");
    for (int a = 0; a < bb.n; a++)
        for (int b = a + 1; b < bb.n; b++) {
            if (bb.pl[a].state != PS_DECK || bb.pl[b].state != PS_DECK || s_prev_state[a] != PS_DECK || s_prev_state[b] != PS_DECK) continue;
            V3 d0 = v3_sub(s_prev_pos[b], s_prev_pos[a]), d1 = v3_sub(bb.pl[b].pos, bb.pl[a].pos);
            d0.y = d1.y = 0;
            float l1 = v3_len(d1);
            test_expect(!(v3_dot(d0, d1) < 0 && v3_len(d0) < 3.0f && l1 < 3.0f), "slots %d and %d tunnelled through each other", a, b);
            bb.max_overlap = maxf(bb.max_overlap, BB_TUBE_R * 2 - l1);
            test_expect(l1 >= BB_TUBE_R * 2 - 0.25f, "slots %d and %d overlap (%.2f apart)", a, b, l1);
        }
    test_expect(bb.round_t <= bb.round_len + 30.0f, "round %d is not terminating (%.1fs)", s_round, bb.round_t);
    test_expect(bb.falls_this_round <= bb.n, "%d falls in a round of %d", bb.falls_this_round, bb.n);
    test_expect(s_phase != PH_PLAY || bb_on_deck_count() + bb.falls_this_round == bb.n, "deck %d + falls %d != %d",
                bb_on_deck_count(), bb.falls_this_round, bb.n);
    if (bb.mode == MODE_VERSUS) {
        int sum = 0;
        for (int i = 0; i < bb.n; i++) {
            sum += bb.pl[i].wins;
            test_expect(bb.pl[i].wins <= s_target, "slot %d has %d wins (target %d)", i, bb.pl[i].wins, s_target);
        }
        test_expect(sum + s_draws == s_rounds_done, "wins %d + draws %d != rounds %d", sum, s_draws, s_rounds_done);
        test_expect(s_round <= BB_MAX_ROUNDS + 1, "too many rounds (%d)", s_round);
    } else {
        test_expect(bb.lives >= 0 && bb.lives <= LADDER_MAX_LIVES, "ladder lives %d out of range", bb.lives);
        test_expect(s_rounds_done <= BB_STAGE_COUNT + LADDER_MAX_LIVES + 2, "ladder ran %d stages", s_rounds_done);
    }
    for (int i = 0; i < bb.n; i++) { s_prev_pos[i] = bb.pl[i].pos; s_prev_state[i] = bb.pl[i].state; }
}

// determinism: everything that steers the simulation goes into the run digest every frame
static void digest_frame(void) {
    if (!test_active()) return;
    for (int i = 0; i < bb.n; i++) {
        const BbPlayer* p = &bb.pl[i];
        test_digest_u32((unsigned)p->state);
        test_digest_f32(p->pos.x); test_digest_f32(p->pos.y); test_digest_f32(p->pos.z);
        test_digest_f32(p->vel.x); test_digest_f32(p->vel.z);
        test_digest_f32(p->charge); test_digest_f32(p->dash_t); test_digest_f32(p->stun); test_digest_f32(p->lip_t);
        test_digest_u32((unsigned)p->brace | ((unsigned)p->charging << 1));
        test_digest_u32((unsigned)p->wins);
    }
    for (int k = 0; k < BB_RINGS; k++)
        for (int s = 0; s < bb.ring[k].n; s++) test_digest_u32(bb.ring[k].seg[s].state);
    test_digest_f32(bb.core_r);
    test_digest_f32(bb.round_t);
    test_digest_f32(bb.ball.pos.x); test_digest_f32(bb.ball.pos.z);
    test_digest_u32((unsigned)s_phase | ((unsigned)s_round << 8) | ((unsigned)bb.stage_idx << 16));
    test_digest_u32(bb.rng.s);
}

static void test_phase_shots(void) {
    if (!test_active()) return;
#define AT(ph, t) (s_phase == (ph) && s_pt >= (t) && s_pt - DT < (t))
    if (s_round == 1 && AT(PH_INTRO, 0.6f)) test_shot("intro");
    if (s_round == 1 && AT(PH_CARD, 1.2f)) test_shot("stage_card");
    if (s_round == 1 && AT(PH_COUNT, count_delay() + 0.4f)) test_shot("countdown");
    // round time stands still during hit-pause, so these fire once by flag rather than by time crossing
    if (s_round == 1 && s_phase == PH_PLAY && bb.round_t >= 6.0f && !(s_play_shots & 1)) { s_play_shots |= 1; test_shot("play"); }
    if (s_round == 1 && s_phase == PH_PLAY && bb.round_t >= 22.0f && !(s_play_shots & 2)) { s_play_shots |= 2; test_shot("play_shrinking"); }
    if (s_round == 2 && AT(PH_COUNT, 0.45f)) test_shot("round_banner");
    if (s_rounds_done == 1 && AT(PH_ROUND_END, 1.3f)) test_shot("round_win");
    if (bb.mode == MODE_LADDER && s_rounds_done == 3 && AT(PH_ROUND_END, 1.3f)) test_shot("stage_result");
    if (AT(PH_WIPE, 0.3f) && s_rounds_done == 1) test_shot("stinger");
    if (AT(PH_FINISH, 0.5f)) test_shot("finish");
    if (AT(PH_VICTORY, 1.6f)) test_shot("match_end");
    { int f = (int)(bb.time * 60 + 0.5f), a = test_get_int("dbgshot", 0), e = test_get_int("dbgshot_end", 0), st = test_get_int("dbgshot_step", 30);
      if (a && f >= a && f <= (e ? e : a) && (f - a) % st == 0) { char nm[16]; snprintf(nm, sizeof nm, "f%d", f); test_shot(nm); } }
#undef AT
}

// ---------------------------------------------------------------- update

static bool update(void) {
    s_updates++;
    if (s_pause_stage == 3) {
        // first step after resuming: the world must be exactly where the pause left it
        bool same = true;
        for (int i = 0; i < bb.n; i++) same &= v3_dist(bb.pl[i].pos, s_pause_pos[i]) < 1e-5f;
        test_expect(same, "state changed while paused");
        test_expect(fabsf(bb.pl[s_pause_slot].dash_t - s_pause_dash) < 1e-6f, "dash timer changed while paused");
        test_log("pause: resumed after %d frames, state intact, slot %d still dashing (%.2fs left)", s_pause_draws, s_pause_slot,
                 bb.pl[s_pause_slot].dash_t);
        s_pause_stage = 4;
    }
    if (test_active() && bb.setup.human[0]) {
        if (s_disc_at > 0 && !s_disc_done && bb.time >= s_disc_at) {
            s_disc_done = true;
            sim_connect(bb.setup.pad[0], false);
            test_log("test: pulling remote 0 at %.1fs", bb.time);
        }
        if (s_reco_at > 0 && !s_reco_done && bb.time >= s_reco_at) {
            s_reco_done = true;
            sim_connect(bb.setup.pad[0], true);
            test_log("test: remote 0 back at %.1fs", bb.time);
        }
    }
    bb.time += DT;
    s_pt += DT;
    for (int i = 0; i < MAX_PLAYERS; i++)
        if (bb.call[i].live && (bb.call[i].age += DT) > 1.25f) bb.call[i].live = false;
    bb.cheer_t = maxf(0, bb.cheer_t - DT);
    if (s_wipe_t >= 0 && (s_wipe_t += DT) > 0.5f) s_wipe_t = -1;

    bool live = s_phase == PH_PLAY;
    bb.fx_bonks = 0;
    // a charge let go of in the pause menu is called off, not fired
    if (match_resumed())
        for (int i = 0; i < bb.n; i++)
            if (bb.setup.human[i] && !(g_pad[bb.setup.pad[i]].held & BTN_A)) bb.pl[i].charging = false, bb.pl[i].charge = 0;
    gather_inputs();
    float dt = DT * bb.timescale;
    if (bb.hitpause > 0) {
        bb.hitpause--;
    } else {
        bb_raft_update(dt, live);
        bb_sim_step(dt, live);
        for (int i = 0; i < bb.n; i++) bb.pl[i].in.shake = false;
        bb_hazards_update(dt, live);
        if (live) bb.round_t += dt;
        if (s_fuzz) s_fuzz_steps++;
    }
    if (s_fuzz && live) {
        if (s_fz_ev_t < 0 && s_fuzz_steps % 420 == 0) { s_fz_ev_t = 0; s_fuzz_events++; }
        if (s_fz_ev_t >= 0 && (s_fz_ev_t += DT) > 1.6f) s_fz_ev_t = -1;
    }
    // pause probe: press + on the bot's remote while someone is mid-dash
    if (s_pause_stage == 0 && live && bb.round_t > 2 && bb.setup.human[0]) {
        for (int i = 0; i < bb.n; i++)
            if (bb.pl[i].state == PS_DECK && bb.pl[i].dash_t > 0.1f) {
                s_pause_stage = 1;
                s_pause_slot = i;
                sim_hold(bb.setup.pad[0], g_pad[bb.setup.pad[0]].held | BTN_PLUS);
                test_log("pause: pressing + while slot %d dashes (%.2fs left)", i, bb.pl[i].dash_t);
                break;
            }
    }

    switch (s_phase) {
        case PH_INTRO:
            if (s_pt >= PT(1.2f)) { s_phase = bb.mode == MODE_LADDER ? PH_CARD : PH_COUNT; s_pt = 0; }
            break;
        case PH_CARD:
            if (s_pt >= PT(3.0f)) { s_phase = PH_COUNT; s_pt = 0; }
            break;
        case PH_COUNT: {
            float delay = count_delay();
            if (s_pt >= PT(delay + 3.0f)) { s_phase = PH_PLAY; s_pt = 0; s_go_t = 0; }
            break;
        }
        case PH_PLAY: {
            s_go_t += DT;
            float left = bb.round_len - bb.round_t;
            if (!bb.sudden && left <= 0 && bb_on_deck_count() >= 2) {
                bb.sudden = true;
                bb.sudden_t = 0;
                bb.shrink_t = 1.2f;
                sfx_play(SFX_WHISTLE, 0.9f, 1.2f, 0);
                music_rush(true);
                test_log("sudden death at t=%.1f with %d on deck", bb.round_t, bb_on_deck_count());
            }
            int deck = bb_on_deck_count();
            bool over = deck <= 1;
            if (bb.mode == MODE_LADDER && bb.pl[0].state != PS_DECK) over = true;
            if (over) end_round();
            break;
        }
        case PH_ROUND_END:
            if (s_pt > 0.9f) bb.timescale = 1;
            if (!s_awarded && s_pt >= PT(0.6f)) {
                s_awarded = true;
                if (bb.mode == MODE_LADDER) award_ladder();
                else award_versus();
                if (s_match_winner >= 0 || s_ladder_over) {
                    s_logq = 1;
                    s_phase = PH_FINISH;
                    s_pt = 0;
                    bb.match_over = true;
                    bb.cele_slot = s_match_winner;
                    if (s_match_winner < 0) sfx_play(SFX_TIMEUP, 0.9f, 1.0f, 0);
                }
            }
            if (s_phase == PH_ROUND_END && s_pt >= PT(2.0f)) { s_phase = PH_WIPE; s_pt = 0; }
            break;
        case PH_WIPE:
            if (s_pt >= PT(0.5f)) {
                // a round nobody won is played again
                if (bb.mode == MODE_LADDER || s_round_winner >= 0) s_round++;
                if (bb.mode == MODE_LADDER && s_round_winner == 0) bb.stage_idx++;
                start_round();
                s_phase = bb.mode == MODE_LADDER ? PH_CARD : PH_COUNT;
                s_pt = 0;
                s_wipe_t = 0;
                bb.cam.dist = 0;
            }
            break;
        case PH_FINISH:
            if (s_pt > 0.9f) bb.timescale = 1;
            if (s_match_winner < 0) {
                s_over = s_pt >= PT(2.6f);
            } else if (s_pt >= PT(1.6f)) {
                s_phase = PH_VICTORY;
                s_pt = 0;
                s_confetti_t = 0;
                sfx_play(SFX_FANFARE, 1.0f, 1.0f, 0);
                bb.cheer_t = 6;
            }
            break;
        case PH_VICTORY: {
            BbPlayer* w = &bb.pl[s_match_winner];
            if ((s_confetti_t -= DT) <= 0) {
                s_confetti_t = 0.45f;
                V3 at = w->state == PS_DECK ? w->pos : v3(w->pos.x, 0, w->pos.z);
                fx_burst(FX_CONFETTI, bb_world(v3_add(at, v3(rng_range(&bb.rng, -1, 1), 2.6f, rng_range(&bb.rng, -1, 1)))), 16, 5.0f, WHITE, 0.28f);
            }
            s_over = s_pt >= PT(3.6f);
            break;
        }
        default: break;
    }

    int cam_mode = CAM_PLAY, focus = 0;
    if (s_phase == PH_INTRO) cam_mode = CAM_INTRO;
    if (s_phase == PH_CARD) cam_mode = CAM_CARD;
    if (s_phase == PH_ROUND_END && s_pt > 0.6f && s_round_winner >= 0 && bb.pl[s_round_winner].state == PS_DECK) { cam_mode = CAM_WINNER; focus = s_round_winner; }
    if (s_phase == PH_FINISH && s_pt > 0.5f && s_match_winner >= 0) { cam_mode = CAM_WINNER; focus = s_match_winner; }
    if (s_phase == PH_VICTORY) { cam_mode = CAM_VICTORY; focus = s_match_winner; }
    bb_camera_update(DT, focus, cam_mode);

    shot_events();
    test_phase_shots();
    invariants();
    digest_frame();
    if (s_logq > 0 && s_logq <= 5) log_match(s_logq++ - 1);
    if (s_fuzz && s_over) {
        if (s_fuzz_steps < s_fuzz_target) {
            reset_match();
        } else if (!s_fz_logged) {
            // its own frame, apart from devrun's result lines
            s_fz_logged = true;
            fuzz_log();
            return false;
        }
    }
    return s_over;
}

// ---------------------------------------------------------------- hud

static void draw(void) {
    // pause probe: while devrun is paused update() stops, so release + and later press it again from here
    if (s_pause_stage >= 1 && s_pause_stage <= 2 && s_updates == s_updates_seen) {
        int pad = bb.setup.pad[0];
        if (s_pause_stage == 1) {
            s_pause_stage = 2;
            s_pause_draws = 0;
            for (int i = 0; i < bb.n; i++) s_pause_pos[i] = bb.pl[i].pos;
            s_pause_dash = bb.pl[s_pause_slot].dash_t;
            sim_hold(pad, 0);
        } else if (++s_pause_draws == 90) {
            sim_hold(pad, BTN_PLUS);
            s_pause_stage = 3;
        }
    }
    s_updates_seen = s_updates;
    bb_draw_world();
    d2_begin();

    bool counting = s_phase == PH_COUNT || s_phase == PH_INTRO || s_phase == PH_CARD;
    float cpu_tag = counting ? 1.0f : (s_phase == PH_PLAY ? 1 - smoothstep(1.5f, 2.5f, s_go_t) : 0);
    // humans keep their tag a little longer; after that the numbered pointer and floor ring identify them
    float human_tag = counting ? 1.0f : (s_phase == PH_PLAY ? 1 - smoothstep(3.0f, 4.0f, s_go_t) : 0);
    // the round banner lies across the raft: names wait until it has gone
    float banner_t = s_phase == PH_COUNT && bb.mode == MODE_VERSUS ? s_pt * 2.2f / count_delay() : 9;
    cpu_tag *= smoothstep(2.0f, 2.3f, banner_t);
    human_tag *= smoothstep(2.0f, 2.3f, banner_t);
    bool any_human = false;
    for (int i = 0; i < bb.n; i++) any_human |= bb.setup.human[i];
    bool first = bb.mode == MODE_LADDER ? (bb.stage_idx == s_start_stage && s_rounds_done == 0) : s_round == 1;
    bool hints = first && any_human && (s_phase == PH_COUNT || (s_phase == PH_PLAY && s_go_t < 9.0f));

    labels_begin();
    if (s_phase != PH_VICTORY && s_phase != PH_FINISH && s_phase != PH_CARD) bb_draw_tags(cpu_tag, human_tag, hints, s_phase == PH_COUNT);
    bb_draw_callouts(hints);
    labels_draw();
    if (s_phase == PH_PLAY) bb_draw_wave_warning();

    bool show_top = s_phase != PH_VICTORY && s_phase != PH_CARD && s_phase != PH_INTRO;
    if (show_top) {
        bb_hud_round_box(s_round, s_target, bb.sudden);
        if (bb.mode == MODE_LADDER) bb_hud_ladder_bar();
        if (s_phase == PH_PLAY && bb.sudden) bb_hud_sudden(bb.sudden_t);
        else if (s_phase == PH_PLAY || s_phase == PH_COUNT) hud_timer_aside(bb.round_len - bb.round_t);
    }

    // score chips: wins in versus; who is still dry in the ladder
    const char* labels[MAX_PLAYERS];
    char lb[MAX_PLAYERS][16];
    int best = 0, mask = 0;
    for (int i = 0; i < bb.n; i++) best = bb.pl[i].wins > best ? bb.pl[i].wins : best;
    for (int i = 0; i < bb.n; i++) {
        if (bb.mode == MODE_LADDER) snprintf(lb[i], sizeof lb[i], "%s", bb.pl[i].state == PS_DECK ? "On deck" : "Out");
        else snprintf(lb[i], sizeof lb[i], "%d win%s", bb.pl[i].wins, bb.pl[i].wins == 1 ? "" : "s");
        labels[i] = lb[i];
        if (best > 0 && bb.pl[i].wins == best) mask |= 1 << i;
    }
    MatchSetup chips = bb.setup;
    chips.count = bb.n;
    for (int i = 0; i < bb.n; i++) chips.human[i] = bb.setup.human[i] && !bb.pl[i].cpu_hold;
    if (s_phase != PH_VICTORY && s_phase != PH_CARD && s_phase != PH_INTRO) hud_scores(&chips, labels, mask);
    if (hints) {
        static const char* lines[] = {"[PTR] Point to steer your tube", "[A] Hold, let go in the flash for a power dash",
                                      "[B] Brace right before a hit to counter", "[SHAKE] or [DPAD] Spin through a brace"};
        float t = s_phase == PH_COUNT ? s_pt : 3.0f + s_go_t;
        int k = ((int)(t / 2.4f)) % 4;
        float a = smoothstep(0, 0.2f, fmodf(t, 2.4f)) * (1 - smoothstep(2.15f, 2.4f, fmodf(t, 2.4f)));
        hud_hint_at(lines[k], a, UI_W < 700 ? 88 : 80);
    }

    char buf[40], name[16];
    if (s_phase == PH_CARD) bb_hud_stage_card(s_pt);
    if (s_phase == PH_COUNT) {
        if (bb.mode == MODE_VERSUS) {
            int mp = at_match_point();
            bool last = mp == bb.n;            // whoever takes it, the match is over
            snprintf(buf, sizeof buf, last ? "FINAL ROUND" : "ROUND %d", s_round);
            text_font(FONT_DISPLAY);
            hud_banner(buf, banner_t, last ? rgb(206, 44, 52) : rgb(22, 34, 62));
            text_font(FONT_UI);
            for (int i = 0; i < bb.n && mp == 1; i++)
                if (bb.pl[i].wins == s_target - 1)
                    bb_hud_match_point(bb.setup.peb[i].name, saturate((banner_t - 0.2f) / 0.2f) * (1 - smoothstep(1.7f, 2.0f, banner_t)));
            hud_countdown(s_pt - count_delay());
        } else {
            hud_countdown(s_pt);
        }
    }
    if (s_phase == PH_PLAY && s_go_t < 1.0f) hud_countdown(3.0f + s_go_t);
    if (s_phase == PH_ROUND_END && s_pt >= 0.6f) {
        float bt = s_pt - 0.6f;
        if (bb.mode == MODE_LADDER) {
            if (s_round_winner == 0) {
                snprintf(buf, sizeof buf, "Next: %s", BB_STAGES[clampi(bb.stage_idx + 1, 0, BB_STAGE_COUNT - 1)].name);
                bb_hud_result_card("STAGE CLEAR", buf, signal_color(rgb(60, 200, 120)), bt);
            } else {
                snprintf(buf, sizeof buf, "%d tube%s left", bb.lives, bb.lives == 1 ? "" : "s");
                bb_hud_result_card("SPLASHED", buf, signal_color(rgb(230, 70, 62)), bt);
            }
        } else if (s_round_winner >= 0) {
            upper(name, sizeof name, bb.setup.peb[s_round_winner].name);
            snprintf(buf, sizeof buf, "Takes round %d", s_round);
            bb_hud_result_card(name, buf, PLAYER_COLORS[s_round_winner], bt);
        } else {
            snprintf(buf, sizeof buf, "Nobody stayed dry. Round %d again.", s_round);
            bb_hud_result_card("NO CONTEST", buf, rgb(140, 150, 170), bt);
        }
    }
    if (s_phase == PH_FINISH && s_ladder_over) {
        snprintf(buf, sizeof buf, "Reached stage %d of %d", bb.stage_idx + 1, BB_STAGE_COUNT);
        bb_hud_result_card("LADDER OVER", buf, rgb(230, 70, 62), minf(s_pt, 1.4f));
    }
    if (s_phase == PH_FINISH && s_match_winner >= 0) {
        text_font(FONT_DISPLAY);
        hud_banner("FINISH", s_pt, rgb(22, 34, 62));
        text_font(FONT_UI);
    }
    if (s_phase == PH_VICTORY) bb_hud_victory(s_match_winner, s_pt, s_target);

    if (s_phase == PH_COUNT || s_phase == PH_PLAY)
        for (int i = 0; i < bb.n; i++) {
            if (!bb.setup.human[i] || bb.pl[i].cpu_hold) continue;
            Pad* pd = &g_pad[bb.setup.pad[i]];
            d2_pointer(pd->px, pd->py, i, (pd->held & BTN_A) ? 1.0f : 0.0f, 1.0f);
        }

    if (s_phase == PH_WIPE) bb_hud_stinger(s_pt / 0.5f);
    if (s_wipe_t >= 0) bb_hud_stinger(1 - s_wipe_t / 0.5f);
}

static void results(MatchResult* r) {
    memset(r, 0, sizeof *r);
    r->record_score = -1;
    if (bb.mode == MODE_LADDER) {
        snprintf(r->stat_name, sizeof r->stat_name, "Stages");
        r->score[0] = bb.cleared * 1000 + clampi((int)bb.pl[0].survive, 0, 999);
        snprintf(r->label[0], sizeof r->label[0], "%d of %d", bb.cleared, BB_STAGE_COUNT);
        // 200 per stage cleared: the full ladder is the 3000 platinum line
        if (bb.setup.human[0] && s_auto_t[0] < 3.0f) r->record_score = bb.cleared * 200;
    } else {
        snprintf(r->stat_name, sizeof r->stat_name, "Rounds");
        for (int i = 0; i < bb.n; i++) {
            BbPlayer* p = &bb.pl[i];
            // equal wins share a place: that is all the players were shown. the champion stands alone
            r->score[i] = p->wins * 10 + (i == s_match_winner);
            snprintf(r->label[i], sizeof r->label[i], "%d win%s", p->wins, p->wins == 1 ? "" : "s");
        }
    }
    test_log("record_score=%d (mode %s, champion %d)", r->record_score, bb.mode == MODE_LADDER ? "ladder" : "versus", s_match_winner);
}

// the save keeps 200 a stage
static void format_score(int score, char* out, int out_size) { snprintf(out, out_size, "%d of %d", score / 200, BB_STAGE_COUNT); }

static void shutdown(void) {
    bb_draw_free();
    audio_ambience_volume(1.0f);
    audio_ambience(AMB_NONE, false);
    music_set_tempo(1.0f);
}

const GameDef game_bumper = {
    "bumper",
    "Bumper Bay",
    "Sumo on the water. Dash rivals off a crumbling raft.",
    {"[PTR] Point to steer", "[A] Hold to charge, release to dash", "[B] Brace", "[SHAKE] or [DPAD] Spin bump"},
    {41, 182, 236, 255},
    MUS_BUMPER,
    1,
    4,
    init,
    update,
    draw,
    results,
    shutdown,
    bb_draw_icon,
    format_score,
    .goal = "Last one dry takes the round. First to two rounds wins.",
    .goal_solo = "Stay dry through fifteen stages. You start with three tubes.",
};
