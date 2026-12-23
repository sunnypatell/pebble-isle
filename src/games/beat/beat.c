// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// bonfire beat: a drum circle round a beach fire at night. notes travel from the fire to each
// drum along the song's own conga line; A plays the centre of the drum, B the rim. players
// trade calls and solos, land the big hits together and share one fire that multiplies
// everyone's points while the group keeps its streak
#include "beat.h"
#include "../../core/app.h"
#include "../../core/crowd.h"
#include "../../core/draw2d.h"
#include "../../core/fx.h"
#include "../../core/hud.h"
#include "../../core/input.h"
#include "../../core/mem.h"
#include "../../core/save.h"
#include "../../core/test.h"
#include "../../core/world.h"
#include "../../core/world_life.h"

#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <stdlib.h>

Beat g_bt;
#define B g_bt

static const int GRADE_PTS[G_COUNT] = {100, 70, 40, 0};
static const int TIER_MULT[4] = {1, 2, 3, 4};
static const float TIER_AT[4] = {0, 0.25f, 0.5f, 0.8f};
#define STREAK_FULL 24             // a player's streak that counts as a full share of the fire

// ---------------------------------------------------------------- the solo ladder

enum { GOAL_ACC, GOAL_COMBO, GOAL_MAXMISS, GOAL_PSOLO };
typedef struct {
    const char* name;
    const char* goal;
    MusicId song;
    u8 density, solo_density, kind;
    int need;
    float tempo;
    u8 sparse;
    bool perfect_solo;
} Stage;

static const Stage STAGES[] = {
    {"First Light", "Land 70% of the beats.", MUS_BEAT_1, 0, 1, GOAL_ACC, 70, 1.0f, 0, false},
    {"Answer the Circle", "Land 80% of the beats.", MUS_BEAT_1, 1, 1, GOAL_ACC, 80, 1.0f, 0, false},
    {"Keep It Burning", "Reach a 32-beat streak.", MUS_BEAT_1, 1, 2, GOAL_COMBO, 32, 1.0f, 0, false},
    {"Night Eyes", "Guides fade early. Land 80%.", MUS_BEAT_1, 2, 2, GOAL_ACC, 80, 1.0f, 1, false},
    {"Tide Line", "Land 85% of the beats.", MUS_BEAT_2, 1, 2, GOAL_ACC, 85, 1.0f, 0, false},
    {"Slap Happy", "Miss no more than 8.", MUS_BEAT_2, 1, 2, GOAL_MAXMISS, 8, 1.0f, 0, false},
    {"Riptide", "Faster. Land 88%.", MUS_BEAT_2, 2, 2, GOAL_ACC, 88, 1.06f, 0, false},
    {"Moonlit Solo", "Only PERFECT hits count in solos. Land 50%.", MUS_BEAT_2, 2, 2, GOAL_PSOLO, 50, 1.0f, 0, true},
    {"Wildfire", "Land 88% of the beats.", MUS_BEAT_3, 1, 2, GOAL_ACC, 88, 1.0f, 0, false},
    {"No Smoke", "Miss no more than 8.", MUS_BEAT_3, 2, 2, GOAL_MAXMISS, 8, 1.0f, 0, false},
    {"Blind Fire", "Guides fade early. Land 90%.", MUS_BEAT_3, 2, 2, GOAL_ACC, 90, 1.0f, 1, false},
    {"Inferno", "Faster. Miss no more than 4.", MUS_BEAT_3, 2, 2, GOAL_MAXMISS, 4, 1.06f, 0, false},
};
#define N_STAGES ARRAY_LEN(STAGES)

// ---------------------------------------------------------------- state

static Rng s_rng;
static Peb s_guest[SEATS + DANCERS];   // drummers filling the circle, then the dancers
static TimeOfDay s_prev_time;
static int s_sync;                 // autotest: perfect bot, logs the clock against the audio
static u32 s_tris_peak, s_draws_peak, s_tris_sum, s_frames;
static float s_prev_beat;
static float s_max_drift, s_drift_sum;
static int s_drift_n, s_jumps, s_holds, s_skipped;
static int s_leader, s_lead_changes;
static int s_fuzz;
static Rng s_fuzz_rng;
static int s_fuzz_mode[SEATS];
static float s_fuzz_t[SEATS];
static bool s_fuzz_off[SEATS];
static int s_disc_at, s_disc_len, s_play_frames;
static bool s_disc_seen;
static float s_notice_t = 99;
static char s_notice[48];
static int s_calib_test;
static int s_shot_bar = -1;
static int s_force_song;
static float s_bot_bias;
static int s_bot_skill;
static int s_fw_bar = -1;
static bool s_cal_shot;
static u32 s_clock_at, s_step_frame;
static int s_resync;               // steps left that take the song's place straight from the speaker
static double s_prof[10];
static int s_prof_n;
static double prof_ms(u64 a, u64 b) { return ticks_to_microsecs(b - a) / 1000.0; }

float beat_spb(void) { return 60.0f / (B.bpm * B.tempo); }
// one displayed frame: input is read once per frame, so a press lands on this grid
static float frame_s(void) { return 1.0f / (float)gfx_refresh_hz(); }
float beat_now(void) { return B.beat - B.offset_s / beat_spb(); }
// a human hears the song (and sees the picture) through the tv, a cpu plays straight to the clock
static float seat_now(int i) { return B.pl[i].human && !B.pl[i].autop ? beat_now() - B.pl[i].lean / beat_spb() : B.beat; }
// a note spends about one and a half seconds on its way, a little less at a slow tempo
float beat_approach(void) { return clampf(1.45f / beat_spb(), 2.4f, 3.6f); }

static const Stage* stage(void) { return B.ladder ? &STAGES[B.stage] : NULL; }

// ---------------------------------------------------------------- per-game save (64 bytes)

typedef struct {
    u32 magic;                     // 'BEAT'
    u8 version;
    u8 calibrated;
    s16 offset_ms;                 // tv lag, -100..250
    u8 best_stage;                 // ladder stages cleared, best run
    u8 reserved[55];
} BeatSave;
typedef char beat_save_fits[sizeof(BeatSave) <= GAME_BLOB_SIZE ? 1 : -1];

static BeatSave* save_area(void) { return (BeatSave*)save_game_blob("beat"); }

static void save_load_offset(void) {
    BeatSave* s = save_area();
    B.offset_s = 0;
    if (s->magic == 0x42454154u && s->version == 1 && s->offset_ms >= -100 && s->offset_ms <= 250) B.offset_s = s->offset_ms * 0.001f;
}

static void save_store(void) {
    BeatSave* s = save_area();
    if (s->magic != 0x42454154u) memset(s, 0, sizeof *s);
    s->magic = 0x42454154u;
    s->version = 1;
    s->calibrated = 1;
    s->offset_ms = (s16)clampi((int)lrintf(B.offset_s * 1000), -100, 250);
    if (B.ladder && B.cleared > s->best_stage) s->best_stage = (u8)B.cleared;
    // autotest never writes the card
    if (!test_active()) save_commit();
}

// ---------------------------------------------------------------- the clock

// the step advances the song by one frame; a phase-locked loop pulls position and rate onto the
// audio clock, so a 50 hz picture, a 59.94 hz display or a drifting sample clock never shows up
// as lag. it never runs backwards: ahead of the audio it waits, far behind it jumps
static void skip_until(float to);

static void clock_update(void) {
    float src = music_current() == B.song ? music_beats() : 0;
    float bps = 1.0f / beat_spb();
    // real time since the last step: a late or a 50 hz picture runs a second step at the same
    // moment as the first, and that one adds no time to the song
    u32 fr = gfx_refreshes();
    float dt = clampf((float)(fr - s_clock_at) / (float)gfx_refresh_hz(), 0, 0.1f);
    s_clock_at = fr;
    if (!B.live) {
        if (src <= 0) return;
        B.live = true;
        B.free_run = false;
        B.beat = src;
        B.rate = 1;
        return;
    }
    if (s_resync > 0 && src > 0) {
        s_resync--;
        B.beat = maxf(B.beat, src);
        B.rate = 1;
        return;
    }
    float pred = B.beat + dt * bps * B.rate;
    if (src <= 0 || B.free_run) {
        // the song has rung out: keep counting on our own
        B.free_run = true;
        B.beat = pred;
        return;
    }
    float err = (src - pred) / bps;
    if (s_sync && s_drift_n < 200 && (s_drift_n % 10) == 0) test_log("beat clk src=%.4f clock=%.4f err=%.2fms rate=%.5f", src, pred, err * 1000, B.rate);
    if (err > 0.25f) {
        // a hitch: the song went on without us
        skip_until(src);
        B.beat = src;
        s_jumps++;
    } else if (err < -0.25f) {
        // ahead of the audio (it stalled): hold still until it catches up
        s_holds++;
    } else {
        // the correction never undoes the step itself, so the clock only ever moves forward
        float step = pred - B.beat;
        B.beat = pred + maxf(err * bps * 0.08f, -0.8f * step);
        B.rate = clampf(B.rate + err * 0.03f, 0.98f, 1.02f);
        float ae = fabsf(err);
        s_max_drift = maxf(s_max_drift, ae);
        s_drift_sum += ae;
        s_drift_n++;
    }
}

// ---------------------------------------------------------------- sound and juice

static float seat_pan(int i) {
    V3 d = g_art.seat[i].drum;
    return clampf(d.x / SEAT_R, -1, 1) * 0.6f;
}

static float seat_vol(int i) {
    Player* P = &B.pl[i];
    // the sync test listens to the perfect bot alone
    if (s_sync && !P->bot) return 0;
    if (P->human && !P->autop) return 1.0f;
    return P->scoring ? 0.42f : 0.3f;
}

static void play_drum(int i, int type, float pow) {
    float v = seat_vol(i) * (0.72f + 0.28f * pow);
    sfx_play(type == HIT_RIM ? SFX_DRUM_RIM : SFX_DRUM_CENTRE, v, 1.0f + 0.04f * (pow - 0.7f), seat_pan(i));
    art_burst(i, type, pow);
    if (B.pl[i].human && pow >= 1.0f) input_rumble(B.pl[i].pad, 2);
}

static void notice(const char* msg) {
    snprintf(s_notice, sizeof s_notice, "%s", msg);
    s_notice_t = 0;
}

// ---------------------------------------------------------------- judging

static void award(int i, int pts) {
    Player* P = &B.pl[i];
    if (!P->scoring) return;
    P->score += pts;
}

static void unison_note(int u, bool ok) {
    if (u < 0 || u >= MAX_UNI || B.uni_done[u]) return;
    if (ok) B.uni_hits[u]++;
    else B.uni_fail[u] = 1;
    if (B.uni_fail[u] || B.uni_hits[u] >= B.n) {
        B.uni_done[u] = 1;
        B.uni_total++;
        bool all = !B.uni_fail[u];
        B.uni_last_ok = all;
        B.uni_t = 0;
        if (all) {
            B.uni_ok++;
            for (int i = 0; i < B.n; i++) {
                award(i, 300 * TIER_MULT[B.tier]);
                B.pl[i].pop_pts = 300 * TIER_MULT[B.tier];
                B.pl[i].pop_t = 0;
                B.pl[i].unison_ok++;
                g_art.seat[i].joy = 1;
            }
            g_art.flare = 1;
            B.heat = minf(1, B.heat + 0.08f);
            B.shake = 0.5f;
            sfx_play(SFX_CLAP, 0.8f, 1.0f, 0);
            world_life_react(LIFE_CHEER);
        }
    }
}

static void judge(int i, int k, int grade, float err) {
    Player* P = &B.pl[i];
    const Note* n = &B.note[i][k];
    P->judged[k] = 1;
    // a perfect-only solo turns everything short of perfect into a miss
    if (B.perfect_solo && (n->flags & NF_SOLO) && grade != G_PERFECT) grade = G_MISS;
    if (n->flags & NF_SOLO) {
        P->solo_notes++;
        if (grade == G_PERFECT) P->solo_perfect++;
    }
    if (n->uni >= 0 && P->scoring) unison_note(n->uni, grade != G_MISS);
    if (!P->scoring) {
        if (grade == G_MISS) brain_missed(&P->brain);
        return;
    }
    P->grade_n[grade]++;
    P->last_grade = grade;
    P->last_err = err;
    P->grade_t = 0;
    P->why = WHY_NONE;
    if (grade == G_MISS) {
        P->combo = 0;
        g_art.seat[i].miss_t = 0;
        brain_missed(&P->brain);
        return;
    }
    P->err_sum += err;
    P->err_n++;
    P->combo++;
    if (P->combo > P->best_combo) P->best_combo = P->combo;
    float pts = (float)GRADE_PTS[grade];
    if (n->flags & (NF_ACCENT | NF_SLAP)) pts *= 1.5f;
    if (n->flags & NF_SOLO) pts *= 2;
    if (P->combo >= 10) pts += 10;
    award(i, (int)pts * TIER_MULT[B.tier]);
}

// notes inside a jump of the clock are let go without a penalty
static void skip_until(float to) {
    float w = W_MISS / beat_spb();
    for (int i = 0; i < SEATS; i++) {
        Player* P = &B.pl[i];
        for (int k = P->next; k < B.nn[i] && B.note[i][k].beat < to + w; k++) {
            if (P->judged[k]) continue;
            P->judged[k] = 2;
            if (B.note[i][k].uni >= 0 && P->scoring) unison_note(B.note[i][k].uni, true);
            s_skipped++;
        }
        P->rolling = false;
        P->roll = -1;
        P->plan_note = -1;
    }
    if (s_skipped) test_log("beat: clock jumped to %.2f, %d notes let go", to, s_skipped);
}

static void start_roll(int i, int k, float b) {
    Player* P = &B.pl[i];
    P->roll = k;
    P->rolling = true;
    const Note* n = &B.note[i][k];
    // ticks on the 16ths after the stroke that started it
    P->roll_tick = n->beat + 0.25f * (floorf((b - n->beat) / 0.25f) + 1);
}

static bool roll_body(int i, float b) {
    Player* P = &B.pl[i];
    float w = W_MISS / beat_spb();
    for (int k = P->next > 0 ? P->next - 1 : 0; k < B.nn[i] && B.note[i][k].beat <= b; k++) {
        const Note* n = &B.note[i][k];
        if (n->kind == NT_ROLL && b > n->beat + w && b <= n->end + 0.05f) {
            if (!P->rolling || P->roll != k) start_roll(i, k, b);
            return true;
        }
    }
    return false;
}

static bool dense_at(int i, int k) {
    const Note* n = &B.note[i][k];
    if (k > 0 && n->beat - B.note[i][k - 1].beat <= 0.26f) return true;
    if (k + 1 < B.nn[i] && B.note[i][k + 1].beat - n->beat <= 0.26f) return true;
    return false;
}

// tv, ears and thumb each add a delay: whoever is late by the same amount every time is judged from there
static void learn(Player* P, float err) {
    P->late += (err + P->lean - P->late) / minf(++P->late_n + 2, 16);
    P->lean = clampf(P->late, -0.08f, 0.2f) * saturate(fabsf(P->late) / 0.02f - 1);
}

// a press: the nearest open note of that stroke inside the window, else the nearest of either
static void press(int i, int type) {
    Player* P = &B.pl[i];
    float b = seat_now(i), w = W_MISS / beat_spb(), spb = beat_spb();
    int best = -1, any = -1;
    float bd = 1e9f, ad = 1e9f;
    float pow = 0.6f;
    for (int k = P->next; k < B.nn[i] && B.note[i][k].beat <= b + w; k++) {
        if (P->judged[k]) continue;
        float d = fabsf(B.note[i][k].beat - b);
        if (d > w) continue;
        bool match = B.note[i][k].type == type || B.note[i][k].kind == NT_ROLL;
        if (match && d < bd) { bd = d; best = k; }
        if (d < ad) { ad = d; any = k; }
    }
    if (best < 0 && any >= 0 && ad <= W_GOOD / spb) {
        // the wrong stroke: that note is lost
        P->wrong++;
        judge(i, any, G_MISS, (b - B.note[i][any].beat) * spb);
        P->why = B.note[i][any].type == HIT_RIM ? WHY_RIM : WHY_CENTER;
    } else if (best >= 0) {
        const Note* n = &B.note[i][best];
        float err = (b - n->beat) * spb;
        if (s_sync) test_log("beat hit seat=%d note=%.3f clock_err=%.1fms audio_err=%.1fms", i, n->beat, err * 1000, (music_beats() - n->beat) * spb * 1000 - B.offset_s * 1000);
        float ae = fabsf(err);
        int g = ae <= W_PERFECT ? G_PERFECT : ae <= W_GREAT ? G_GREAT : ae <= W_GOOD ? G_GOOD : G_MISS;
        judge(i, best, g, err);
        if (P->human && !P->autop && !dense_at(i, best)) learn(P, err);
        pow = (n->flags & (NF_ACCENT | NF_SLAP | NF_UNISON)) ? 1.0f : 0.8f;
        if ((n->flags & (NF_ACCENT | NF_UNISON)) && g <= G_GREAT) g_art.flare = maxf(g_art.flare, 0.7f);
        if (n->kind == NT_ROLL && g != G_MISS) start_roll(i, best, b);
        type = n->kind == NT_ROLL ? HIT_CENTER : type;
    } else if (roll_body(i, b)) {
        // inside a roll's body every stroke keeps it going
        play_drum(i, HIT_CENTER, 0.55f);
        return;
    } else {
        // nothing near: a stray stroke inside your phrase breaks the streak, so mashing never pays;
        // jamming along while you rest costs nothing
        bool phrase = false;
        for (int k = P->next; k < B.nn[i] && B.note[i][k].beat <= b + 0.5f; k++)
            if (!P->judged[k] && fabsf(B.note[i][k].beat - b) <= 0.5f) phrase = true;
        if (P->next > 0 && b - B.note[i][P->next - 1].beat <= 0.5f) phrase = true;
        // so late that the note was already given up
        int k = P->next - 1;
        float late = k >= 0 ? (b - B.note[i][k].beat) * spb : 1;
        if (P->human && !P->autop && P->combo == 0 && P->last_grade == G_MISS && late > W_GOOD && late < 0.25f && !dense_at(i, k)) learn(P, late);
        if (phrase && P->scoring) {
            P->strays++;
            if (P->combo >= 4) {
                P->last_grade = G_STRAY;
                P->grade_t = 0;
            }
            P->combo = 0;
        }
        pow = 0.5f;
    }
    play_drum(i, type, pow);
}

static void sweep(int i) {
    Player* P = &B.pl[i];
    float b = seat_now(i), w = W_MISS / beat_spb();
    while (P->next < B.nn[i] && (P->judged[P->next] || B.note[i][P->next].beat < b - w)) {
        if (!P->judged[P->next]) judge(i, P->next, G_MISS, W_MISS);
        P->next++;
    }
}

static bool holding(int i) {
    Player* P = &B.pl[i];
    if (!P->human || P->autop) return P->hold_frames > 0 || P->rolling;
    const Pad* pad = &g_pad[P->pad];
    return (pad->held & (BTN_A | BTN_B)) || pad->shake_power > 1.2f;
}

static void roll_update(int i) {
    Player* P = &B.pl[i];
    if (!P->rolling || P->roll < 0) return;
    const Note* n = &B.note[i][P->roll];
    float b = seat_now(i);
    if (b > n->end + 0.05f) {
        P->rolling = false;
        P->roll = -1;
        return;
    }
    if (!holding(i)) {
        P->rolling = false;
        return;
    }
    while (P->rolling && P->roll_tick <= n->end + 0.01f && b >= P->roll_tick) {
        P->roll_tick += 0.25f;
        if (P->scoring) {
            P->roll_ticks++;
            award(i, 15 * TIER_MULT[B.tier]);
        }
        play_drum(i, HIT_CENTER, 0.5f);
        g_art.seat[i].rolling = 1;
    }
}

// ---------------------------------------------------------------- players

// the bot and the cpus aim at each note with a human spread
static void plan(int i) {
    Player* P = &B.pl[i];
    if (P->plan_note >= 0 && P->plan_note < B.nn[i] && !P->judged[P->plan_note]) return;
    int k = P->next;
    while (k < B.nn[i] && P->judged[k]) k++;
    if (k >= B.nn[i]) {
        P->plan_note = -1;
        return;
    }
    P->plan_note = k;
    bool skip = false, wrong = false;
    float e = brain_error(&P->brain, &B.note[i][k], B.bpm * B.tempo, dense_at(i, k), &skip, &wrong);
    if (s_sync && P->bot) e = 0, skip = wrong = false;
    if (P->bot) e += s_bot_bias;
    P->plan_skip = skip;
    P->plan_wrong = wrong;
    P->plan_beat = B.note[i][k].beat + e / beat_spb();
}

static u32 plan_button(int i) {
    Player* P = &B.pl[i];
    const Note* n = &B.note[i][P->plan_note];
    int t = n->kind == NT_ROLL ? HIT_CENTER : n->type;
    if (P->plan_wrong) t = 1 - t;
    return t == HIT_RIM ? BTN_B : BTN_A;
}

// how long a planned press is held: through a roll, a couple of frames otherwise
static int plan_hold(const Note* n) {
    if (n->kind != NT_ROLL) return 2;
    return (int)((n->end - n->beat) * beat_spb() * 60.0f) + 4;
}

// chaos on top of the bot: button mashing, silence and remote drops
static void fuzz_input(int i, u32* btn) {
    Rng* r = &s_fuzz_rng;
    s_fuzz_t[i] -= DT;
    if (s_fuzz_t[i] <= 0) {
        if (s_fuzz_mode[i] == 3) {
            sim_connect(B.pl[i].pad, true);
            s_fuzz_off[i] = false;
        }
        s_fuzz_mode[i] = rng_int(r, 8) == 0 ? 3 : rng_int(r, 3);
        s_fuzz_t[i] = rng_range(r, 0.6f, 2.5f);
        if (s_fuzz_mode[i] == 3) {
            sim_hold(B.pl[i].pad, 0);
            sim_connect(B.pl[i].pad, false);
            s_fuzz_off[i] = true;
        }
    }
    // one stray press of [1] opens the timing setup once; after that the chaos stays on the drums
    bool one = B.cal_runs == 0 && rng_f(r) < 0.05f;
    if (s_fuzz_mode[i] == 1) *btn = (rng_f(r) < 0.45f ? BTN_A : 0) | (rng_f(r) < 0.35f ? BTN_B : 0) | (one ? BTN_1 : 0);
    if (s_fuzz_mode[i] == 2) *btn = 0;
}

static void human_input(int i) {
    Player* P = &B.pl[i];
    const Pad* pad = &g_pad[P->pad];
    if (pad->down & BTN_A) press(i, HIT_CENTER);
    if (pad->down & BTN_B) press(i, HIT_RIM);
    // a downward flick on a real remote is a centre stroke too
    if (pad->shake && !(pad->down & (BTN_A | BTN_B)) && !P->bot) press(i, HIT_CENTER);
}

static void cpu_play(int i) {
    Player* P = &B.pl[i];
    plan(i);
    if (P->hold_frames > 0) P->hold_frames--;
    if (P->plan_note < 0) return;
    // press on the step nearest the planned moment
    if (B.beat + 0.5f * frame_s() / beat_spb() >= P->plan_beat) {
        int k = P->plan_note;
        P->plan_note = -1;
        if (P->plan_skip) return;
        const Note* n = &B.note[i][k];
        int t = n->kind == NT_ROLL ? HIT_CENTER : n->type;
        if (P->plan_wrong) t = 1 - t;
        press(i, t);
        P->hold_frames = n->kind == NT_ROLL ? plan_hold(n) : 0;
    }
}

static void bot_play(int i) {
    Player* P = &B.pl[i];
    plan(i);
    u32 btn = 0;
    // a simulated press reaches the game on the next input poll, one step later
    bool due = P->plan_note >= 0 && B.beat + 1.5f * frame_s() / beat_spb() >= P->plan_beat;
    if (due && P->hold_frames > 0 && (g_pad[P->pad].held & plan_button(i))) {
        // let go for a frame so the next press is a fresh edge
        P->hold_frames = 0;
    } else if (due) {
        if (!P->plan_skip) {
            btn = P->hold_btn = plan_button(i);
            P->hold_frames = plan_hold(&B.note[i][P->plan_note]) - 1;
        }
        P->plan_note = -1;
    } else if (P->hold_frames > 0) {
        P->hold_frames--;
        btn = P->hold_btn;
    }
    if (s_fuzz && B.phase == PH_PLAY) fuzz_input(i, &btn);
    if (s_fuzz_off[i]) return;
    if (B.phase == PH_PLAY && s_disc_at > 0 && i == 0 && s_play_frames >= s_disc_at && s_play_frames < s_disc_at + s_disc_len) return;
    sim_hold(P->pad, btn);
}

static void watch_remote(int i) {
    Player* P = &B.pl[i];
    if (!P->human) return;
    bool lost = !g_pad[P->pad].connected;
    P->lost_t = lost ? P->lost_t + DT : 0;
    char msg[48];
    if (!P->autop && P->lost_t > 0.5f) {
        P->autop = true;
        P->plan_note = -1;
        snprintf(msg, sizeof msg, "P%d disconnected. CPU is covering.", i + 1);
        notice(msg);
        test_log("beat: %s", msg);
    } else if (P->autop && !lost) {
        P->autop = false;
        P->plan_note = -1;
        P->hold_frames = 0;
        snprintf(msg, sizeof msg, "P%d reconnected", i + 1);
        notice(msg);
        test_log("beat: %s", msg);
    }
    if (P->autop && B.phase == PH_PLAY) P->auto_time += DT;
}

static void control(int i) {
    Player* P = &B.pl[i];
    if (!P->on) return;
    if (B.phase != PH_PLAY && B.phase != PH_OUTRO) {
        if (P->bot && B.phase != PH_CALIB) sim_hold(P->pad, 0);
        return;
    }
    if (P->human && !P->autop) {
        human_input(i);
        if (P->bot) bot_play(i);
    } else {
        if (P->bot) sim_hold(P->pad, 0);
        cpu_play(i);
    }
    roll_update(i);
    sweep(i);
}

// ---------------------------------------------------------------- the shared fire

static void fire_update(void) {
    float sum = 0;
    for (int i = 0; i < B.n; i++) sum += minf((float)B.pl[i].combo, STREAK_FULL) / STREAK_FULL;
    float target = B.n ? sum / B.n : 0;
    // the fire catches slowly and drops fast
    B.heat = approach(B.heat, target, target > B.heat ? 1.0f : 3.5f);
    int t = B.tier;
    while (t < 3 && B.heat >= TIER_AT[t + 1]) t++;
    while (t > 0 && B.heat < TIER_AT[t] - 0.06f) t--;
    B.tier_t += DT;
    if (t != B.tier) {
        B.tier_dir = t > B.tier ? 1 : -1;
        B.tier = t;
        B.tier_t = 0;
        if (B.tier_dir > 0) {
            g_art.flare = 1;
            sfx_play(SFX_BOOST, 0.45f, 0.8f + 0.1f * t, 0);
            world_life_react(LIFE_CHEER);
        } else {
            sfx_play(SFX_AWW, 0.3f, 1.0f, 0);
            world_life_react(LIFE_GASP);
        }
    }
    g_art.heat = 0.22f + 0.78f * B.heat;
    g_art.party = 0.3f + 0.7f * B.heat;
}

// ---------------------------------------------------------------- sections and spotlights

static bool role_has_caption(int role) { return role == SEC_CALL || role == SEC_SOLO || role == SEC_FINALE; }

static void section_update(void) {
    float b = B.beat;
    int sec = clampi((int)floorf(b / 16.0f), 0, B.ch.nsec - 1);
    B.sec_t += DT;
    if (sec != B.sec) {
        B.sec = sec;
        B.sec_t = 0;
        const Section* S = &B.ch.sec[sec];
        if (S->role == SEC_FINALE) {
            B.fireworks = B.tier >= 3;
            test_log("beat finale: fire x%d, fireworks %s", B.tier + 1, B.fireworks ? "earned" : "not earned");
        }
        if (role_has_caption(S->role)) sfx_play(SFX_UI_WHOOSH, 0.35f, 0.9f, 0);
    }
    int bar_now = (int)floorf(b / 4.0f);
    if (B.fireworks && B.ch.sec[B.sec].role == SEC_FINALE && bar_now != s_fw_bar) {
        s_fw_bar = bar_now;
        art_firework(0.8f);
    }
    const Section* S = &B.ch.sec[B.sec];
    int bar = (int)floorf(b / 4.0f) - S->bar0;
    float in_bar = b / 4.0f - floorf(b / 4.0f);
    for (int i = 0; i < SEATS; i++) {
        float s = 0;
        if (S->role == SEC_SOLO && bar >= 0 && bar < 4 && S->solo[bar] == i) s = 1;
        if (S->role == SEC_CALL && bar >= 0 && bar < 4) {
            bool call = (bar & 1) == 0;
            if (call && S->lead == i) s = 1;
            if (!call && S->lead != i) s = 0.45f;
        }
        // light the next soloist a beat early so they are ready
        if (S->role == SEC_SOLO && bar + 1 < 4 && in_bar > 0.8f && S->solo[bar + 1] == i) s = maxf(s, 0.5f);
        g_art.seat[i].spot = approach(g_art.seat[i].spot, s, 6.0f);
    }
}

// ---------------------------------------------------------------- song and stage flow

static void reset_song_state(void) {
    for (int i = 0; i < SEATS; i++) {
        Player* P = &B.pl[i];
        memset(P->judged, 0, sizeof P->judged);
        P->next = 0;
        P->combo = 0;
        P->last_grade = -1;
        P->grade_t = 99;
        P->plan_note = -1;
        P->hold_frames = 0;
        P->roll = -1;
        P->rolling = false;
        P->pop_t = 99;
        if (B.ladder) {
            memset(P->grade_n, 0, sizeof P->grade_n);
            P->strays = P->wrong = P->roll_ticks = 0;
            P->best_combo = 0;
            P->solo_notes = P->solo_perfect = 0;
        }
    }
    B.heat = 0;
    B.tier = 0;
    B.tier_t = 99;
    memset(B.uni_hits, 0, sizeof B.uni_hits);
    memset(B.uni_fail, 0, sizeof B.uni_fail);
    memset(B.uni_done, 0, sizeof B.uni_done);
    B.uni_t = 99;
    B.sec = -1;
    B.sec_t = 99;
    B.fireworks = false;
    g_art.fireworks = 0;
    B.live = B.free_run = false;
    B.beat = s_prev_beat = 0;
    B.rate = 1;
}

static void start_song(MusicId song, int density, int solo_density, float tempo) {
    B.song = song;
    B.tempo = tempo;
    B.density = density;
    ChartOpts o = {density, solo_density, true, true, B.n > 1 ? (int)(B.set.seed / 3u % (u32)B.n) : 0};
    Note* lists[SEATS];
    for (int s = 0; s < SEATS; s++) lists[s] = B.note[s];
    chart_build(&B.ch, song, B.n, &o, lists, B.nn);
    B.bpm = B.ch.bpm;
    g_art.bpm = B.bpm * tempo;
    reset_song_state();
    music_stop(0);
    music_play(song);
    music_set_tempo(tempo);
    B.phase = PH_WAIT;
    B.pt = 0;
    test_log("beat: song %s (%d) at %.0f bpm x%.2f, density %d, %d bars, %d sections, %d unisons, notes %d/%d/%d/%d", song_title(song), (int)song, B.bpm,
             tempo, density, B.ch.bars, B.ch.nsec, B.ch.nuni, B.nn[0], B.nn[1], B.nn[2], B.nn[3]);
}

// ways to play: the challenge ladder alone, or one of the three songs for anyone
static const GameVariant VARIANTS[] = {
    {"Challenge Ladder", "Twelve stages across all three songs.", 1, 1},
    {"Embers", "96 BPM. A warm groove to find the beat.", 1, 4},
    {"Tide Line", "120 BPM. Many strokes land between the beats.", 1, 4},
    {"Wildfire", "140 BPM. Fast and full, with rolls and a big finish.", 1, 4},
    {NULL, NULL, 0, 0},
};

static MusicId party_song(void) {
    if (B.set.variant >= 1 && B.set.variant <= 3) return (MusicId)(MUS_BEAT_1 + B.set.variant - 1);
    if (s_force_song >= 1 && s_force_song <= 3) return (MusicId)(MUS_BEAT_1 + s_force_song - 1);
    // a lineup the picker never saw (autotest): let the seed choose
    return (MusicId)(MUS_BEAT_1 + (int)(B.set.seed % 3u));
}

static void begin_stage(int n) {
    B.stage = clampi(n, 0, N_STAGES - 1);
    const Stage* st = stage();
    B.sparse = st->sparse;
    B.perfect_solo = st->perfect_solo;
    B.stage_won = B.stage_failed = false;
    B.phase = PH_STAGE;
    B.pt = 0;
    music_stop(0.6f);
    test_log("beat ladder: stage %d %s (%s)", B.stage + 1, st->name, st->goal);
}

static int stage_misses(void) { return B.pl[0].grade_n[G_MISS]; }

static int stage_acc(void) {
    Player* P = &B.pl[0];
    int all = 0;
    for (int g = 0; g < G_COUNT; g++) all += P->grade_n[g];
    return all ? (all - P->grade_n[G_MISS]) * 100 / all : 0;
}

static bool stage_goal_met(void) {
    const Stage* st = stage();
    Player* P = &B.pl[0];
    switch (st->kind) {
        case GOAL_ACC: return stage_acc() >= st->need;
        case GOAL_COMBO: return P->best_combo >= st->need;
        case GOAL_MAXMISS: return stage_misses() <= st->need;
        case GOAL_PSOLO: return P->solo_notes > 0 && P->solo_perfect * 100 >= st->need * P->solo_notes;
    }
    return false;
}

// a progress line for the plate: what the goal needs and where the run stands
void beat_stage_progress(char* out, int size) {
    const Stage* st = stage();
    if (!st) {
        out[0] = 0;
        return;
    }
    Player* P = &B.pl[0];
    switch (st->kind) {
        case GOAL_ACC: snprintf(out, size, "Landed %d%%  (need %d%%)", stage_acc(), st->need); break;
        case GOAL_COMBO: snprintf(out, size, "Best streak %d of %d", P->best_combo, st->need); break;
        case GOAL_MAXMISS: snprintf(out, size, "Misses %d of %d", stage_misses(), st->need); break;
        case GOAL_PSOLO: snprintf(out, size, "Perfect solo hits %d of %d", P->solo_perfect, P->solo_notes); break;
    }
}
const char* beat_stage_name(void) { return stage() ? stage()->name : ""; }
const char* beat_stage_goal(void) { return stage() ? stage()->goal : ""; }
MusicId beat_stage_song(void) { return stage() ? stage()->song : B.song; }
float beat_stage_tempo(void) { return stage() ? stage()->tempo : 1; }
int beat_stage_count(void) { return N_STAGES; }

static void end_stage(bool won) {
    if (B.phase == PH_PLAY) B.out_t = 0;
    B.stage_won = won;
    B.stage_failed = !won;
    B.phase = PH_STAGE_END;
    B.pt = 0;
    if (won) {
        B.cleared++;
        sfx_play(SFX_FANFARE, 0.6f, 1.0f, 0);
        world_life_react(LIFE_APPLAUSE);
    } else {
        B.tries--;
        music_stop(1.2f);
        sfx_play(SFX_AWW, 0.55f, 1.0f, 0);
    }
    test_log("beat ladder: stage %d %s %s (acc %d%%, best streak %d, misses %d, solo perfect %d/%d)", B.stage + 1, STAGES[B.stage].name,
             won ? "cleared" : "failed", stage_acc(), B.pl[0].best_combo, stage_misses(), B.pl[0].solo_perfect, B.pl[0].solo_notes);
}

// ---------------------------------------------------------------- calibration

// tap along to the first song's conga; the median miss is how late the tv delivers the sound
static void calib_begin(void) {
    B.cal_taps = 0;
    B.cal_state = 0;
    B.cal_runs++;
    B.cal_result = 0;
    start_song(MUS_BEAT_1, 2, 2, 1.0f);
    B.phase = PH_CALIB;
    for (int i = 0; i < SEATS; i++) B.pl[i].hold_frames = 0;
    sfx_play(SFX_UI_SELECT, 0.6f, 1.0f, 0);
    test_log("beat calibration: start (offset now %.0f ms)", B.offset_s * 1000);
}

static int cmp_float(const void* a, const void* b) {
    float x = *(const float*)a, y = *(const float*)b;
    return x < y ? -1 : x > y;
}

static void calib_finish(bool keep) {
    if (keep) {
        B.offset_s = B.cal_result;
        for (int i = 0; i < B.n; i++) B.pl[i].late = B.pl[i].lean = 0, B.pl[i].late_n = 0;
        save_store();
        sfx_play(SFX_UI_CONFIRM, 0.7f, 1.0f, 0);
    } else {
        sfx_play(SFX_UI_BACK, 0.6f, 1.0f, 0);
    }
    test_log("beat calibration: %s, offset %.0f ms", keep ? "kept" : "left as it was", B.offset_s * 1000);
    if (B.ladder) {
        begin_stage(B.stage);
    } else {
        int d = B.set.cpu_skill;
        start_song(party_song(), d, d < 2 ? d + 1 : 2, 1.0f);
    }
}

static int calib_pad(void) {
    const Player* who = &B.pl[B.cal_seat];
    if (who->human && !who->autop) return who->pad;
    for (int i = 0; i < B.n; i++)
        if (B.pl[i].human && !B.pl[i].autop) return B.pl[i].pad;
    return -1;
}

static void calib_update(void) {
    int pad = calib_pad();
    if (pad < 0) {
        calib_finish(false);
        return;
    }
    Player* P = &B.pl[0];
    u32 down = g_pad[pad].down;
    float b = B.beat;
    if (B.cal_state == 0) {
        // taps from the first conga bar until enough are in
        if (B.live && (down & BTN_A) && b > 15.0f && B.cal_taps < 32) {
            float best = 1e9f;
            for (int k = 0; k < B.nn[0]; k++) {
                float d = (b - B.note[0][k].beat) * beat_spb();
                if (fabsf(d) < fabsf(best)) best = d;
            }
            if (best > -0.15f && best < 0.30f) B.cal_err[B.cal_taps++] = best;
            play_drum(0, HIT_CENTER, 0.8f);
        }
        if (B.live && (B.cal_taps >= CAL_TAPS || b > 52.0f)) {
            if (B.cal_taps >= 8) {
                float tmp[32];
                memcpy(tmp, B.cal_err, sizeof(float) * (size_t)B.cal_taps);
                qsort(tmp, (size_t)B.cal_taps, sizeof(float), cmp_float);
                B.cal_result = clampf(tmp[B.cal_taps / 2], -0.1f, 0.25f);
                B.cal_state = 1;
            } else {
                B.cal_state = 2;
            }
            B.pt = 0;
            music_stop(1.0f);
            sfx_play(SFX_UI_TOAST, 0.6f, 1.0f, 0);
            test_log("beat calibration: %d taps, median %.1f ms", B.cal_taps, B.cal_result * 1000);
        }
        // the test bot taps every conga hit with a known lateness
        if (P->bot && B.live) {
            bool tap = false;
            for (int k = 0; k < B.nn[0]; k++) {
                float t = B.note[0][k].beat + s_bot_bias / beat_spb();
                if (B.note[0][k].beat > 15.5f && B.beat + 1.5f * frame_s() / beat_spb() >= t && B.beat + 0.5f * frame_s() / beat_spb() < t) tap = true;
            }
            sim_hold(P->pad, tap ? BTN_A : 0);
        }
        if (B.pt > 0.5f && (down & BTN_B)) calib_finish(false);
        return;
    }
    if (P->bot) sim_hold(P->pad, B.pt > 1.2f && B.pt < 1.25f ? BTN_A : 0);
    if (B.pt > 0.4f && (down & BTN_A)) {
        if (B.cal_state == 1) calib_finish(true);
        else calib_begin();
    } else if (B.pt > 0.4f && (down & BTN_B)) {
        calib_finish(false);
    }
}

// [1] opens the timing setup before the first note of a song, or on a stage card
static bool calib_requested(void) {
    if (B.phase == PH_WAIT || B.phase == PH_STAGE || (B.phase == PH_PLAY && B.beat < B.ch.lead_in * 4 - beat_approach() - 1)) {
        for (int i = 0; i < B.n; i++)
            if (B.pl[i].human && !B.pl[i].autop && (g_pad[B.pl[i].pad].down & BTN_1)) { B.cal_seat = i; return true; }
    }
    return false;
}

// ---------------------------------------------------------------- drummers

static void pose_update(int i) {
    ArtSeat* S = &g_art.seat[i];
    Player* P = &B.pl[i];
    S->pose.t += DT;
    S->miss_t += DT;
    S->rolling = approach(S->rolling, 0, 8.0f);
    S->joy = approach(S->joy, 0, 1.2f);
    float h = S->hit_t;
    // personalities show in the body too: the show-off throws big strokes, the dragger lingers
    float amp = 1.0f, rec = 0.2f;
    if (!P->human || P->autop) {
        if (P->brain.style == STYLE_SHOWOFF) amp = 1.35f;
        else if (P->brain.style == STYLE_DRAGGER) rec = 0.28f, amp = 0.9f;
        else amp = 0.85f;
    }
    // down fast into the skin, back up slower with a little overshoot: anticipation and follow-through
    float k1 = h / 0.05f, k2 = h / rec;
    float strike = h < 0.6f ? k1 * expf(1 - k1) * S->hit_pow * amp : 0;
    float recoil = h < 1.2f ? -0.35f * k2 * expf(1 - k2) * S->hit_pow : 0;
    // the hands take turns: up beside the head as a note comes in, down hard on it, a small bounce after
    int last = S->hit_side > 0 ? 0 : 1;
    float up[2] = {0, 0};
    if (h < 0.3f) up[last] = 0.24f * S->hit_pow * sinf(saturate((h - 0.05f) / 0.25f) * PI_F);
    if (S->rolling > 0.3f) up[1 - last] = 0.4f;
    if (h < 0.05f) S->lift[last] = 0;
    if (h < 0.05f && S->both) S->lift[0] = S->lift[1] = 0;
    else S->both = false;
    if (B.phase == PH_PLAY || B.phase == PH_CALIB)
        for (int k = 0; k < 2 && P->next + k < B.nn[i]; k++) {
            const Note* n = &B.note[i][P->next + k];
            float db = (n->beat - B.beat) * beat_spb(), fall = 1 - saturate(db / 0.07f);
            if (db > 0.36f || db < -0.2f) break;
            float to = minf((0.36f - db) / 0.2f, 1) * (1 - 0.6f * fall * fall) * minf(amp * (n->flags & (NF_ACCENT | NF_SLAP | NF_UNISON) ? 1 : 0.85f), 1);
            bool both = !k && (n->flags & NF_UNISON);
            int hand = k ? last : 1 - last;
            up[hand] = maxf(up[hand], to);
            if (both) up[1 - hand] = maxf(up[1 - hand], to);
            if (both && h >= 0.05f) S->both = true;
        }
    for (int k = 0; k < 2; k++) S->lift[k] = up[k] > S->lift[k] ? approach(S->lift[k], up[k], 24.0f) : maxf(up[k], S->lift[k] - DT / 0.05f);
    float raised = maxf(S->lift[0], S->lift[1]);
    float bob = 0.5f + 0.5f * cosf(g_art.beat * TAU_F);
    float sway = sinf(g_art.beat * PI_F + i) * 0.025f;
    float roll = S->rolling > 0.05f ? S->rolling * 0.05f * sinf(g_art.t * 38.0f) : 0;
    S->pose.lean = -0.07f + 0.12f * strike + 0.05f * recoil - 0.09f * raised + 0.025f * bob * (0.4f + g_art.party) + sway + roll;
    // centre strokes land mid-head, rim strokes at the near edge, a resting hand just above the skin
    if (S->peb) {
        float ph = peb_height(S->peb), hip = peb_hip_height(S->peb);
        // the skin as the body sees it, bent over the drum
        float pitch = 0.36f + S->pose.lean, c = cosf(pitch), s = sinf(pitch);
        float hy = DRUM_H * S->drum_sy - hip + 0.05f, hz = DRUM_FWD * ph + 0.04f;
        for (int k = 0; k < 2; k++) {
            float side = k ? 1.0f : -1.0f;
            bool stroke = h < 0.6f && (k == last || S->both);
            bool rim = stroke && S->hit_type == HIT_RIM;
            float y = hy + (stroke ? 0.03f : 0.045f), z = hz - (rim ? HEAD_R * 0.72f : 0.05f);
            V3 skin = v3(side * (rim ? 0.06f : 0.05f), y * c + z * s, z * c - y * s);
            S->pose.hand_at[k] = v3_lerp(skin, v3(side * 0.17f * ph, 0.36f * ph, 0.17f * ph), S->lift[k]);
            S->pose.hand_w[k] = 1;
        }
    }
    // the last note has rung out: hands off the skin and up in the air, or down if the stage is lost
    bool over = (B.phase == PH_OUTRO || B.phase == PH_STAGE_END) && B.out_t > 0.9f + 0.13f * i;
    PebAnim anim = !over ? PEB_PUSH : B.phase == PH_STAGE_END && !B.stage_won && P->scoring ? PEB_SAD : PEB_CHEER;
    if (S->pose.anim != anim) {
        S->pose.anim = anim;
        S->pose.t = 0;
    }
    for (int k = 0; k < 2 && over; k++) S->pose.hand_w[k] = 0;
    if (over) S->pose.lean = 0;
    S->pose.squash = -0.05f * strike + 0.025f * raised - 0.015f * bob * g_art.party;
    S->pose.look_y = over ? 0.2f : -0.55f + 0.25f * S->spot + 0.3f * minf(S->lift[0], S->lift[1]);
    S->pose.look_x = 0;
    PebFace f = FACE_AUTO;
    if (S->spot > 0.6f) f = FACE_DETERMINED;
    if (P->scoring && P->combo >= 16 && P->grade_t < 0.6f) f = FACE_HAPPY;
    if (S->joy > 0.4f) f = FACE_GRIN;
    if (S->miss_t < 0.45f) f = FACE_SURPRISED;
    if (over) f = anim == PEB_SAD ? FACE_SAD : FACE_GRIN;
    S->pose.face = f;
}

// ---------------------------------------------------------------- autotest

static int place_of(int i) {
    int p = 1;
    for (int j = 0; j < B.n; j++)
        if (B.pl[j].score > B.pl[i].score) p++;
    return p;
}

static void log_summary(void) {
    test_exempt_frame();
    int best = -1, second = -1;
    for (int i = 0; i < B.n; i++) {
        Player* P = &B.pl[i];
        int all = 0;
        for (int g = 0; g < G_COUNT; g++) all += P->grade_n[g];
        int acc = all ? (all - P->grade_n[G_MISS]) * 100 / all : 0;
        test_log("beat stats slot %d %s style=%s skill=%d: score=%d acc=%d%% perfect=%d great=%d good=%d miss=%d wrong=%d strays=%d rolls=%d "
                 "best_combo=%d unisons=%d solo=%d/%d mean_err=%.1fms lean=%.0fms place=%d",
                 i, P->human ? "human" : "cpu", STYLE_NAME[P->brain.style], P->brain.skill, P->score, acc, P->grade_n[0], P->grade_n[1], P->grade_n[2],
                 P->grade_n[3], P->wrong, P->strays, P->roll_ticks, P->best_combo, P->unison_ok, P->solo_perfect, P->solo_notes,
                 P->err_n ? P->err_sum / P->err_n * 1000 : 0, P->lean * 1000, place_of(i));
    }
    for (int i = 0; i < B.n; i++)
        if (best < 0 || B.pl[i].score > B.pl[best].score) best = i;
    for (int i = 0; i < B.n; i++)
        if (i != best && (second < 0 || B.pl[i].score > B.pl[second].score)) second = i;
    test_log("beat fun: song=%s players=%d skill=%d winner=%d(%s,%s) margin=%d lead_changes=%d unisons=%d/%d fireworks=%d fire_end=x%d",
             song_title(B.song), B.n, B.set.cpu_skill, best, best >= 0 && B.pl[best].human ? "human" : "cpu",
             best >= 0 ? STYLE_NAME[B.pl[best].brain.style] : "-", second >= 0 ? B.pl[best].score - B.pl[second].score : 0, s_lead_changes, B.uni_ok,
             B.uni_total, B.fireworks, B.tier + 1);
    test_log("beat sync: clock drift max=%.2fms avg=%.2fms jumps=%d holds=%d skipped=%d offset=%.0fms", s_max_drift * 1000,
             s_drift_n ? s_drift_sum / s_drift_n * 1000 : 0, s_jumps, s_holds, s_skipped, B.offset_s * 1000);
    if (s_prof_n) {
        double k = 1.0 / s_prof_n;
        test_log("beat cost ms/frame: shadows=%.2f scene=%.2f sea=%.2f fire_fx=%.2f hud=%.2f update=%.2f (players=%.2f art=%.2f checks=%.2f)", s_prof[0] * k,
                 s_prof[1] * k, s_prof[2] * k, s_prof[3] * k, s_prof[4] * k, s_prof[5] * k, s_prof[6] * k, s_prof[7] * k, s_prof[8] * k);
    }
    test_log("beat budget: tris_peak=%u tris_avg=%u draws_peak=%u", (unsigned)s_tris_peak, (unsigned)(s_frames ? s_tris_sum / s_frames : 0),
             (unsigned)s_draws_peak);
    if (B.ladder) test_log("beat ladder result: cleared=%d reached=%d total=%d", B.cleared, B.stage + 1, B.pl[0].score);
    if (s_disc_at > 0) test_expect(s_disc_seen, "disconnect: the cpu never covered");
}

static void checks(void) {
    if (!test_active()) return;
    u32 tris = gfx_tris_last_frame(), draws = gfx_draws_last_frame();
    if (tris > s_tris_peak) s_tris_peak = tris;
    if (draws > s_draws_peak) s_draws_peak = draws;
    s_tris_sum += tris;
    s_frames++;
    test_expect(isfinite(B.beat) && isfinite(B.heat) && isfinite(B.rate), "beat clock or fire not finite");
    if (B.phase == PH_PLAY || B.phase == PH_OUTRO)
        test_expect(B.beat >= s_prev_beat - 0.0001f, "beat clock went backwards (%.4f -> %.4f)", s_prev_beat, B.beat);
    s_prev_beat = B.beat;
    test_expect(B.heat >= -0.001f && B.heat <= 1.001f && B.tier >= 0 && B.tier <= 3, "fire out of range (%.3f, tier %d)", B.heat, B.tier);
    for (int i = 0; i < SEATS; i++) {
        Player* P = &B.pl[i];
        int judged = 0;
        for (int g = 0; g < G_COUNT; g++) judged += P->grade_n[g];
        test_expect(P->next >= 0 && P->next <= B.nn[i], "seat %d next %d of %d", i, P->next, B.nn[i]);
        test_expect(B.ladder || judged <= B.nn[i], "seat %d judged %d of %d notes", i, judged, B.nn[i]);
        test_expect(P->score >= 0 && P->combo >= 0 && P->combo <= P->best_combo, "seat %d score %d combo %d best %d", i, P->score, P->combo,
                    P->best_combo);
        if (!P->scoring) continue;
        test_digest_u32((u32)P->score);
        test_digest_u32((u32)P->combo);
        test_digest_u32((u32)P->next);
    }
    test_digest_f32(B.beat);
    test_digest_f32(B.heat);
    test_digest_u32((u32)B.phase);
    test_digest_u32(s_rng.s);
    test_digest_u32(art_digest());
    // review shots of the moments between the songs
    bool at = B.pt >= 2.5f && B.pt - DT < 2.5f;
    if (at && B.phase == PH_OUTRO) test_shot(B.fireworks ? "outro_fireworks" : "outro");
    if (at && B.phase == PH_STAGE_END && B.stage < 2) test_shot("stage_end");
    if (B.pt >= 1.2f && B.pt - DT < 1.2f && B.phase == PH_STAGE && B.stage < 2) test_shot("stage_card");
    if (B.phase == PH_CALIB && B.cal_state == 0 && B.cal_taps == 10 && !s_cal_shot) {
        s_cal_shot = true;
        test_shot("calib_taps");
    }
    if (B.pt >= 0.8f && B.pt - DT < 0.8f && B.phase == PH_CALIB && B.cal_state == 1) test_shot("calib_result");
    if (B.phase != PH_PLAY) return;
    s_play_frames++;
    float b = B.beat, spb = beat_spb();
    int bar = (int)floorf(b / 4);
    bool bar_start = b - DT / spb < bar * 4 + 0.5f && b >= bar * 4 + 0.5f;
    if (bar_start) {
        // lead changes, sampled once a bar
        int lead = -1;
        for (int i = 0; i < B.n; i++)
            if (lead < 0 || B.pl[i].score > B.pl[lead].score) lead = i;
        if (B.n > 1 && lead >= 0 && B.pl[lead].score > 0 && lead != s_leader) {
            if (s_leader >= 0) s_lead_changes++;
            s_leader = lead;
        }
        int sec = clampi(bar / 4, 0, B.ch.nsec - 1);
        const Section* S = &B.ch.sec[sec];
        static const char* const RN[] = {"intro", "groove", "call", "solo", "finale"};
        bool want = bar == 1 || bar == 3 || (bar - S->bar0 == 1 && S->role != SEC_INTRO) || bar == B.ch.bars - 1;
        if (s_shot_bar >= 0) want = want || bar == s_shot_bar;
        if (want && !B.ladder) {
            char nm[32];
            snprintf(nm, sizeof nm, "bar%02d_%s", bar, RN[S->role]);
            test_shot(nm);
            test_log("beat bar %d (%s): tris=%u draws=%u score=%d combo=%d fire=x%d heat=%.2f", bar, RN[S->role], (unsigned)tris, (unsigned)draws,
                     B.pl[0].score, B.pl[0].combo, B.tier + 1, B.heat);
        }
        int cu = test_get_int("closeup", -1);
        if (cu >= 0 && (bar == 9 || bar == 21)) g_art.closeup = bar == 9 ? cu : (cu + 2) % 4;
    }
    if (s_disc_at > 0 && B.pl[0].human) {
        if (s_play_frames == s_disc_at) {
            sim_hold(B.pl[0].pad, 0);
            sim_connect(B.pl[0].pad, false);
            test_log("beat disconnect: pad %d dropped", B.pl[0].pad);
        }
        if (s_play_frames == s_disc_at + 60) test_shot("disconnected_cpu_covering");
        if (s_play_frames == s_disc_at + s_disc_len) {
            sim_connect(B.pl[0].pad, true);
            test_log("beat disconnect: pad %d back (cpu covered %.1fs)", B.pl[0].pad, B.pl[0].auto_time);
        }
        if (B.pl[0].autop) s_disc_seen = true;
    }
}

// ---------------------------------------------------------------- init

// the next guest who is neither playing nor already round the fire: nobody meets their twin
static const Peb* new_guest(int* at, int used) {
    int n = peb_guest_count();
    for (int k = 0; k < n; k++) {
        const Peb* p = peb_guest((*at)++ % n);
        bool taken = false;
        for (int i = 0; i < B.n; i++) taken = taken || !strcmp(p->name, B.set.peb[i].name);
        for (int i = 0; i < used; i++) taken = taken || !strcmp(p->name, s_guest[i].name);
        if (!taken) return p;
    }
    return n > 0 ? peb_guest(*at % n) : &B.set.peb[0];
}

static void init(const MatchSetup* setup) {
    test_exempt_frame();
    memset(&B, 0, sizeof B);
    memset(&g_art, 0, sizeof g_art);
    B.set = *setup;
    B.n = clampi(setup->count, 1, MAX_PLAYERS);
    s_rng.s = setup->seed * 747796405u + 2891336453u;
    s_tris_peak = s_draws_peak = s_tris_sum = s_frames = 0;
    memset(s_prof, 0, sizeof s_prof);
    s_prof_n = 0;
    s_max_drift = s_drift_sum = 0;
    s_drift_n = s_jumps = s_holds = s_skipped = 0;
    s_leader = -1;
    s_lead_changes = 0;
    s_play_frames = 0;
    s_disc_seen = false;
    s_notice_t = 99;
    s_sync = test_get_int("beat_sync", 0);
    s_fuzz = test_get_int("fuzz", 0);
    s_fuzz_rng.s = setup->seed * 2246822519u + 3266489917u;
    memset(s_fuzz_mode, 0, sizeof s_fuzz_mode);
    memset(s_fuzz_t, 0, sizeof s_fuzz_t);
    memset(s_fuzz_off, 0, sizeof s_fuzz_off);
    s_fw_bar = -1;
    s_cal_shot = false;
    s_resync = 0;
    s_clock_at = gfx_refreshes();
    s_step_frame = gfx_frame_count();
    s_disc_at = test_get_int("disconnect_at", 0);
    s_disc_len = test_get_int("disconnect_for", 300);
    s_calib_test = test_get_int("calib", 0);
    s_shot_bar = test_get_int("shot_bar", -1);
    s_force_song = test_get_int("song", 0);
    s_bot_bias = test_get_int("bot_bias_ms", 0) * 0.001f;
    s_bot_skill = clampi(test_get_int("bot_skill", 1), 0, 2);
    g_art.closeup = -1;
    save_load_offset();
    if (test_active()) B.offset_s = test_get_int("offset_ms", 0) * 0.001f;

    s_prev_time = world_time();
    world_set_time_now(TIME_NIGHT);
    // characters: warm where the fire reaches them, deep blue where only the moon does
    gfx_toon_ramp(rgb(26, 30, 64), rgb(255, 198, 146), 0.36f);
    V3 spot = world_spot(SPOT_BEACH);
    // circle +z faces inland toward the camera; the sea is behind the fire
    mtx_trs(g_circle, spot, world_spot_yaw(SPOT_BEACH) + PI_F, v3(1, 1, 1));
    world_life_focus(spot, 6.0f);

    int gi = (int)(setup->seed % 4096u), used = 0;
    const Peb* dancers[DANCERS];
    for (int i = 0; i < SEATS; i++) {
        Player* P = &B.pl[i];
        ArtSeat* S = &g_art.seat[i];
        P->on = S->on = true;
        P->scoring = S->player = i < B.n;
        int style = (int)((setup->seed + (u32)i * 2u) % STYLE_COUNT);
        if (P->scoring) {
            P->human = setup->human[i];
            P->pad = setup->pad[i];
            P->bot = P->human && test_active();
            S->peb = &B.set.peb[i];
            brain_init(&P->brain, P->human ? STYLE_HUMAN : style, P->bot ? s_bot_skill : P->human ? 1 : setup->cpu_skill, setup->seed + 31u * (u32)i);
        } else {
            s_guest[used] = *new_guest(&gi, used);
            S->peb = &s_guest[used++];
            brain_init(&P->brain, style, 1, setup->seed + 31u * (u32)i);
        }
        S->pose.t = i * 0.7f;
    }
    for (int d = 0; d < DANCERS; d++) {
        s_guest[used] = *new_guest(&gi, used);
        dancers[d] = &s_guest[used++];
    }
    Peb who[SEATS + DANCERS];
    for (int i = 0; i < SEATS + DANCERS; i++) who[i] = i < SEATS ? *g_art.seat[i].peb : *dancers[i - SEATS];
    world_life_players(who, SEATS + DANCERS);
    art_init(setup->seed, dancers);
    hud_sprites_init();
    // near-left, near-right, far-right, far-left round the fire, the near pair seen in profile
    static const float ANG[SEATS] = {-1.18f, 1.18f, 2.30f, -2.30f};
    for (int i = 0; i < SEATS; i++) {
        ArtSeat* S = &g_art.seat[i];
        V3 d = v3(sinf(ANG[i]), 0, cosf(ANG[i]));
        S->seat = v3_scale(d, SEAT_R);
        // they stand to a tall drum: its head sits where the hands rest, so a lean is a stroke
        float ph = S->peb ? peb_height(S->peb) : 1.0f;
        S->drum = v3_scale(d, SEAT_R - DRUM_FWD * ph);
        S->drum_sy = DRUM_SY * ph;
        S->yaw = atan2f(-d.x, -d.z);
        if (B.pl[i].bot) sim_connect(B.pl[i].pad, true);
        pose_reset(&S->pose);
        S->pose.anim = PEB_PUSH;
        S->pose.t = i * 0.7f;
        S->hit_t = 9;
        S->miss_t = 9;
    }
    // the fire at night, the bonfire bed under it
    audio_ambience(AMB_BONFIRE, true);
    audio_ambience_volume(s_sync ? 0 : 0.8f);
    // sync test mixes: 1 = the song alone, 2 = the drums alone (two runs line up sample for sample)
    int mix = test_get_int("beat_mix", 0);
    if (s_sync) audio_set_volume(mix == 2 ? 0.0f : mix == 1 ? 1.0f : 0.25f, mix == 1 ? 0.0f : 1.0f);

    B.ladder = B.n == 1 && setup->variant == 0 && test_get_int("ladder", 1) != 0;
    if (B.ladder) {
        B.stage0 = clampi(test_get_int("stage", 1) - 1, 0, N_STAGES - 1);
        B.cleared = B.stage0;
        B.tries = 3;
        begin_stage(B.stage0);
        music_stop(0);
    } else {
        int d = clampi(test_get_int("density", setup->cpu_skill), 0, 2);
        start_song(party_song(), d, d < 2 ? d + 1 : 2, 1.0f);
    }
    if (s_calib_test && B.pl[0].bot) calib_begin();
    test_log("beat: %d players, seed %u, skill %d, %s, offset %.0f ms", B.n, (unsigned)setup->seed, setup->cpu_skill, B.ladder ? "ladder" : "party",
             B.offset_s * 1000);
}

// ---------------------------------------------------------------- update

static void fireworks_go(void) {
    if (B.fireworks && B.out_t < 5.0f && rng_f(&s_rng) < 0.05f) art_firework(0.7f + 0.3f * rng_f(&s_rng));
}

// anyone at the drums hurrying a card along
static bool pressed_on(void) {
    for (int i = 0; i < B.n; i++)
        if (B.pl[i].human && !B.pl[i].autop && (g_pad[B.pl[i].pad].down & BTN_A)) return true;
    return false;
}

static void outro_or_next(void) {
    if (B.ladder) {
        end_stage(stage_goal_met());
        return;
    }
    B.over = true;
    if (test_active()) log_summary();
}

static bool update_inner(void);
static bool update(void) {
    u64 t0 = gettime();
    bool r = update_inner();
    s_prof[5] += prof_ms(t0, gettime());
    return r;
}

// a pause holds the song. coming back, clicks count the beat in and the song picks up on the next one
static bool count_back_in(void) {
    u32 fr = gfx_frame_count();
    bool was_paused = fr - s_step_frame > 2;
    s_step_frame = fr;
    if (was_paused && B.phase == PH_PLAY && B.live && !B.free_run) {
        B.count_in = true;
        B.count_t = 0;
        B.count_n = -1;
        music_pause(true);
    } else if (was_paused) {
        s_resync = 12;
    }
    if (!B.count_in) return false;
    B.beat = maxf(B.beat, music_beats());
    float spb = beat_spb(), part = B.beat - floorf(B.beat);
    int n = (int)(B.count_t / spb);
    if (n != B.count_n && n < 3) sfx_play(SFX_DRUM_RIM, 0.55f, 1.25f, 0);
    B.count_n = n;
    B.count_t += DT;
    if (B.count_t < (2 + part) * spb) return true;
    B.count_in = false;
    music_pause(false);
    s_resync = 12;
    return false;
}

static bool update_inner(void) {
    B.time += DT;
    s_notice_t += DT;
    if (count_back_in()) {
        for (int i = 0; i < SEATS; i++) pose_update(i);
        art_update();
        checks();
        return false;
    }
    B.pt += DT;
    B.shake = approach(B.shake, 0, 6.0f);
    for (int i = 0; i < B.n; i++) watch_remote(i);
    if (B.phase == PH_WAIT || B.phase == PH_PLAY || B.phase == PH_OUTRO || B.phase == PH_CALIB) {
        // whatever took the music over, the drummers wait for their own song
        if (!B.live && music_current() != B.song && B.pt > 0.05f) {
            music_stop(0);
            music_play(B.song);
            music_set_tempo(B.tempo);
        }
        clock_update();
    }
    g_art.beat = B.beat;
    u64 c0 = gettime();
    for (int i = 0; i < SEATS; i++) {
        B.pl[i].grade_t += DT;
        B.pl[i].pop_t += DT;
        control(i);
    }
    s_prof[6] += prof_ms(c0, gettime());
    if (calib_requested()) calib_begin();
    switch (B.phase) {
        case PH_WAIT:
            if (B.live) {
                B.phase = PH_PLAY;
                B.pt = 0;
            }
            break;
        case PH_PLAY: {
            fire_update();
            section_update();
            B.uni_t += DT;
            float end = (B.ch.bars - 1) * 4 + 1.0f;
            if (B.ladder && stage()->kind == GOAL_MAXMISS && stage_misses() > stage()->need) {
                end_stage(false);
                break;
            }
            if (beat_now() >= end) {
                B.phase = PH_OUTRO;
                B.pt = B.out_t = 0;
                sfx_play(SFX_CHEER, 0.55f, 1.0f, 0);
                world_life_react(LIFE_APPLAUSE);
                if (B.fireworks) {
                    for (int k = 0; k < 4; k++) art_firework(1.0f);
                    g_art.fireworks = 1;
                }
            }
            break;
        }
        case PH_OUTRO:
            fire_update();
            B.uni_t += DT;
            B.out_t += DT;
            fireworks_go();
            if (B.pt >= (B.ladder ? 1.6f : B.fireworks ? 5.5f : 3.6f)) outro_or_next();
            break;
        case PH_CALIB: calib_update(); break;
        case PH_STAGE:
            if (B.pt >= STAGE_CARD_TIME || (B.pt > 0.8f && pressed_on())) {
                const Stage* st = stage();
                start_song(st->song, st->density, st->solo_density, st->tempo);
            }
            break;
        case PH_STAGE_END:
            B.out_t += DT;
            fireworks_go();
            if (B.pt >= STAGE_END_TIME || (B.pt > 1.4f && pressed_on())) {
                if (B.stage_won && B.stage + 1 < (int)N_STAGES) {
                    begin_stage(B.stage + 1);
                } else if (!B.stage_won && B.tries > 0) {
                    begin_stage(B.stage);
                } else {
                    B.over = true;
                    if (B.cleared > save_area()->best_stage) save_store();
                    if (test_active()) log_summary();
                }
            }
            break;
        default: break;
    }
    if (B.phase == PH_CALIB) g_art.heat = approach(g_art.heat, 0.3f, 1.0f);
    for (int i = 0; i < SEATS; i++) pose_update(i);
    u64 c1 = gettime();
    art_update();
    u64 c2 = gettime();
    checks();
    s_prof[7] += prof_ms(c1, c2);
    s_prof[8] += prof_ms(c2, gettime());
    return B.over;
}

// ---------------------------------------------------------------- camera and drawing

float beat_intro_end(void) { return maxf(4, B.ch.lead_in * 4 - 5); }

static V3 cam_eye(void) { return v3(0, 2.75f, 4.35f); }
static V3 cam_tgt(void) { return v3(0, 0.12f, -0.55f); }

static void camera_for_frame(void) {
    V3 eye = cam_eye(), tgt = cam_tgt();
    float fov = 49;
    if (g_art.closeup >= 0) {
        // from beside the fire, looking at a drummer's face and hands
        ArtSeat* S = &g_art.seat[g_art.closeup];
        V3 d = v3_norm(S->seat), side = v3(-d.z, 0, d.x);
        Camera c = {circ_w(v3_add(v3_add(v3_scale(d, 0.85f), v3_scale(side, 0.6f)), v3(0, 0.72f, 0))), circ_w(v3_add(v3_scale(d, SEAT_R - 0.3f), v3(0, 0.45f, 0))),
                    {0, 1, 0}, 40, 0.1f, 600.0f};
        gfx_camera(&c);
        return;
    }
    float intro_end = beat_intro_end();
    if (B.phase == PH_STAGE || B.phase == PH_CALIB || B.phase == PH_WAIT || (B.phase == PH_PLAY && B.beat < intro_end)) {
        // the intro: down by the stones, looking through the flames at the far drummers and the sea,
        // then up and back until all four are in the picture
        float u = B.phase == PH_PLAY ? ease_in_out(saturate(B.beat / intro_end)) : 0;
        if (B.phase == PH_CALIB && UI_W < 800) u = 0.15f;
        eye = v3_lerp(v3(0.5f + 0.1f * sinf(B.time * 0.3f), 0.85f, 3.0f), eye, u);
        tgt = v3_lerp(v3(0, 0.66f, 0), tgt, u);
        fov = lerpf(44, fov, u);
    }
    if (B.phase == PH_OUTRO || B.phase == PH_STAGE_END) {
        // the song rings out: down low behind the circle, looking up past the fire to the sea and
        // the sky, where the fireworks go up if the group earned them
        float u = ease_in_out(saturate(B.out_t / 3.5f));
        V3 e1 = B.fireworks ? v3(0.5f, 1.6f, 7.4f) : v3(0.4f, 1.9f, 5.6f);
        V3 t1 = B.fireworks ? v3(0, 3.0f, -10.0f) : v3(0, 1.3f, -6.0f);
        eye = v3_lerp(eye, e1, u);
        tgt = v3_lerp(tgt, t1, u);
    }
    // wider on a 4:3 screen so the circle still fits
    float k = maxf(1.0f, (16.0f / 9.0f) / (UI_W / 480.0f));
    eye = v3_add(tgt, v3_scale(v3_sub(eye, tgt), k));
    if (B.shake > 0.01f) {
        float s = B.shake * 0.025f * gfx_sway();
        eye = v3_add(eye, v3(s * sinf(B.time * 61), s * sinf(B.time * 47), 0));
    }
    Camera c = {circ_w(eye), circ_w(tgt), {0, 1, 0}, fov, 0.2f, 600.0f};
    gfx_camera(&c);
}

static void draw(void) {
    u64 t0 = gettime();
    // the pause menu lets the song go as it closes: hold on to it until the count-in is over
    if (gfx_frame_count() != s_step_frame && B.phase == PH_PLAY && B.live) music_pause(true);
    gfx_bloom(0.9f);
    art_draw_shadow_casters();
    u64 t1 = gettime();
    camera_for_frame();
    art_draw_scene();
    u64 t2 = gettime();
    world_draw_sea(0);
    u64 t3 = gettime();
    art_draw_fire_fx();
    fx_draw();
    d2_begin();
    u64 t4 = gettime();
    if (g_art.closeup >= 0) {
        if (test_active()) test_shot(g_art.closeup == test_get_int("closeup", 0) ? "closeup_a" : "closeup_b");
        g_art.closeup = -1;
        return;
    }
    hud_draw_all();
    u64 t5 = gettime();
    if (test_active()) {
        s_prof[0] += prof_ms(t0, t1); s_prof[1] += prof_ms(t1, t2); s_prof[2] += prof_ms(t2, t3); s_prof[3] += prof_ms(t3, t4); s_prof[4] += prof_ms(t4, t5);
        s_prof_n++;
    }
    if (s_notice_t < 3.0f) {
        float a = saturate(s_notice_t * 4) * (1 - smoothstep(2.4f, 3.0f, s_notice_t));
        hud_hint(s_notice, a);
    }
}

static void results(MatchResult* r) {
    snprintf(r->stat_name, sizeof r->stat_name, B.ladder ? "Stages" : "Points");
    for (int i = 0; i < B.n; i++) {
        r->score[i] = B.pl[i].score;
        char p[16];
        fmt_int(p, sizeof p, B.pl[i].score);
        if (B.ladder) snprintf(r->label[i], sizeof r->label[i], "%d of %d", B.cleared, (int)N_STAGES);
        else snprintf(r->label[i], sizeof r->label[i], "%s pts", p);
    }
    r->record_score = -1;
    if (B.ladder && B.set.human[0] && B.pl[0].auto_time < 3.0f) r->record_score = B.cleared;
}

static void format_score(int score, char* out, int out_size) { snprintf(out, out_size, "%d of %d", score, (int)N_STAGES); }

static void shutdown(void) {
    test_exempt_frame();
    art_free();
    hud_sprites_free();
    music_set_tempo(1.0f);
    if (s_sync) audio_set_volume(1.0f, 1.0f);
    audio_ambience_volume(1);
    audio_ambience(AMB_NONE, false);
    world_life_focus(v3(0, 0, 0), 0);
    world_set_time(s_prev_time);
    for (int i = 0; i < B.n; i++)
        if (B.pl[i].bot) sim_hold(B.pl[i].pad, 0);
}

// emblem: a goblet drum in front of a fire, on a dark roundel
static void icon(float cx, float cy, float size, float t) {
    float s = size / 100.0f;
    d2_circle(cx, cy, 48 * s, rgb(196, 150, 92));
    d2_circle_grad(cx, cy, 45 * s, rgb(52, 40, 58), rgb(22, 20, 34));
    float fl = 1 + 0.06f * sinf(t * 9);
    d2_circle(cx, cy + 4 * s, 26 * s, rgba(255, 140, 50, 60));
    d2_tri(cx - 18 * s, cy + 6 * s, cx + 18 * s, cy + 6 * s, cx + 2 * s, cy - 34 * s * fl, rgb(236, 104, 36));
    d2_tri(cx - 10 * s, cy + 6 * s, cx + 10 * s, cy + 6 * s, cx - 1 * s, cy - 20 * s * fl, rgb(255, 196, 90));
    // the drum: bowl, waist, foot
    d2_rrect(cx - 15 * s, cy + 2 * s, 30 * s, 13 * s, 5 * s, rgb(128, 70, 40));
    d2_rect(cx - 6 * s, cy + 14 * s, 12 * s, 10 * s, rgb(106, 58, 34));
    d2_rrect(cx - 11 * s, cy + 23 * s, 22 * s, 6 * s, 2 * s, rgb(92, 50, 30));
    d2_rrect(cx - 17 * s, cy - 1 * s, 34 * s, 5 * s, 2.5f * s, rgb(236, 214, 172));
}

const GameDef game_beat = {
    "beat",
    "Bonfire Beat",
    "Drum around the fire and keep it burning.",
    {"[A] Center stroke   [B] Rim stroke", "Strike as each beat reaches your drum", "Hold [A] through a roll", "[1] Timing setup before the song"},
    {232, 120, 48, 255},
    MUS_BEAT_1,
    1,
    4,
    init,
    update,
    draw,
    results,
    shutdown,
    icon,
    format_score,
    VARIANTS,
    true,
    .own_music = true,
    .goal = "Strike right on the beat. The closer you are, the more it scores.",
};
