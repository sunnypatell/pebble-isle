// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// spot on!: crowd-spotting rounds with a different rule each time. solo is survival on a
// time bank, versus is a race to point out the answer first
#include "spot_internal.h"
#include "../../core/draw2d.h"
#include "../../core/fx.h"
#include "../../core/hud.h"
#include "../../core/input.h"
#include "../../core/labels.h"
#include "../../core/progress.h"
#include "../../core/test.h"
#include "../../core/world_life.h"

#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <stdlib.h>

SpotGame spot_g;
#define G spot_g

#define BANK_START 40.0f
#define BANK_CAP 45.0f
#define VS_ROUND_LIMIT 25.0f
#define FREEZE_TIME 2.0f

// solo is the challenge ladder: 20 handcrafted stages that each teach or twist a rule,
// then an endless encore. the crowd and answer are fresh every play; the recipe is fixed
typedef struct {
    const char* name;
    RuleId rule;
    VenueId venue;
    u8 n;
    float diff, motion;
} Stage;

static const Stage LADDER[] = {
    // warm-up: learn the basics
    {"Opening Day",     R_WANTED,  V_PLAZA, 12, 0.00f, 0.05f},
    {"Beach Towels",    R_WANTED,  V_BEACH, 18, 0.10f, 0.20f},
    {"Double Take",     R_TWINS,   V_PLAZA, 14, 0.08f, 0.10f},
    {"Morning Jog",     R_SPEED,   V_BEACH,  6, 0.05f, -1},
    // every rule gets its turn
    {"Hat Check",       R_COUNT,   V_PLAZA, 14, 0.12f, 0.20f},
    {"First Dance",     R_OFFBEAT, V_PLAZA, 12, 0.15f, -1},
    {"Merry-Go-Round",  R_WANTED,  V_PLAZA, 26, 0.30f, 0.55f},
    {"Shell Game",      R_SHUFFLE, V_PIER,   6, 0.25f, -1},
    {"Say Cheese",      R_MOOD,    V_HILL,  12, 0.15f, -1},
    {"Pool Party",      R_TWINS,   V_BAY,   24, 0.40f, 0.45f},
    {"Snapshot",        R_SNAP,    V_PLAZA, 14, 0.30f, 0},
    {"Lost & Found",    R_LOST,    V_BEACH, 20, 0.40f, 0.40f},
    // crowds grow and move
    {"Rush Hour",       R_WANTED,  V_PLAZA, 40, 0.55f, 0.85f},
    {"Photo Finish",    R_SPEED,   V_PLAZA, 10, 0.62f, -1},
    {"Late Set",        R_OFFBEAT, V_BEACH, 20, 0.60f, -1},
    // shapes and doubles
    {"Sunset Strip",    R_SHADOW,  V_BEACH, 20, 0.45f, 0.40f},
    {"Hall of Mirrors", R_TWINS,   V_PLAZA, 40, 0.70f, 0.65f},
    // lanterns and flashlights
    {"Night Market",    R_LIGHTS,  V_PLAZA, 24, 0.55f, 0.35f},
    {"Blackout",        R_LIGHTS,  V_BEACH, 34, 0.68f, 0.55f},
    {"Grand Finale",    R_LIGHTS,  V_PLAZA, 46, 0.82f, 0.80f},
};
#define LADDER_N ARRAY_LEN(LADDER)
static Peb s_snap_ref[SPOT_MAX];

static void start_round(void);

// ---------------------------------------------------------------- difficulty

static float solo_diff(int level) {
    if (level <= LADDER_N) return LADDER[level - 1].diff;
    return clampf(0.7f + 0.03f * (level - LADDER_N), 0, 0.97f);
}

static float vs_diff(void) { return clampf(0.16f + 0.1f * G.setup.cpu_skill + 0.035f * G.round_no, 0, 0.75f); }

static float rule_bonus(RuleId r) {
    switch (r) {
        case R_TWINS: case R_MOOD: case R_LIGHTS: case R_SHADOW: case R_LOST: return 1.5f;
        case R_OFFBEAT: case R_SNAP: return 1.0f;
        case R_COUNT: return 0.5f;
        default: return 0;
    }
}

static RuleId parse_rule(const char* s, int len) {
    static const struct { const char* k; RuleId r; } alias[] = {
        {"silhouettes", R_SHADOW}, {"silhouette", R_SHADOW}, {"speedster", R_SPEED}, {"headcount", R_COUNT},
        {"lostfound", R_LOST}, {"lights_out", R_LIGHTS}, {"mood_swing", R_MOOD}, {"offbeat", R_OFFBEAT}, {"snap", R_SNAP}, {"memory", R_SNAP}};
    for (int r = 0; r < R_NUM; r++)
        if ((int)strlen(spot_rule_name((RuleId)r)) == len && !strncmp(s, spot_rule_name((RuleId)r), len)) return (RuleId)r;
    for (int i = 0; i < ARRAY_LEN(alias); i++)
        if ((int)strlen(alias[i].k) == len && !strncmp(s, alias[i].k, len)) return alias[i].r;
    return R_NUM;
}

static RuleId next_rule(void) {
    if (G.forced_n) return (RuleId)G.forced[(G.round_no - 1) % G.forced_n];
    if (G.solo) {
        if (G.level <= LADDER_N) return LADDER[G.level - 1].rule;
        int r;
        do r = rng_int(&G.rng, R_NUM); while (r == G.last_rule);
        return (RuleId)r;
    }
    if (G.round_no == 1) return R_WANTED;
    if (G.deck_i >= G.deck_n) {
        G.deck_n = 0;
        for (int r = 0; r < R_NUM; r++) G.deck[G.deck_n++] = r;
        for (int i = G.deck_n - 1; i > 0; i--) {
            int j = rng_int(&G.rng, i + 1);
            int t = G.deck[i]; G.deck[i] = G.deck[j]; G.deck[j] = t;
        }
        if (G.deck[0] == G.last_rule) { int t = G.deck[0]; G.deck[0] = G.deck[1]; G.deck[1] = t; }
        G.deck_i = 0;
    }
    return (RuleId)G.deck[G.deck_i++];
}

// ---------------------------------------------------------------- invariants

static bool look_eq(const Peb* a, const Peb* b) {
    return a->skin == b->skin && a->outfit == b->outfit && a->body == b->body && a->eyes == b->eyes &&
           a->brows == b->brows && a->mouth == b->mouth && a->hair == b->hair && a->hair_color == b->hair_color &&
           a->hat == b->hat && a->height == b->height && a->width == b->width && a->extra == b->extra;
}

static void check_round(void) {
    const Round* r = &G.r;
    const Member* m = G.m;
    int n = r->n;
    test_expect(n >= 4 && n <= SPOT_MAX, "crowd size %d out of range", n);
    if (r->rule != R_COUNT) test_expect(r->target >= 0 && r->target < n, "round %d: target %d missing", G.round_no, r->target);
    switch (r->rule) {
        case R_WANTED:
        case R_LIGHTS:
        case R_SHADOW: {
            DiffMode mode = r->rule == R_SHADOW ? DIFF_SHAPE : DIFF_PORTRAIT;
            test_expect(look_eq(&m[r->target].look, &r->poster), "round %d: target does not match its poster", G.round_no);
            int clash = 0;
            for (int i = 0; i < n; i++)
                if (i != r->target && spot_look_diff(&m[i].look, &r->poster, mode) < 1.0f) clash++;
            test_expect(clash == 0, "round %d (%s): %d decoys look like the target", G.round_no, spot_rule_name(r->rule), clash);
            break;
        }
        case R_TWINS: {
            int pairs = 0;
            for (int i = 0; i < n; i++)
                for (int j = i + 1; j < n; j++)
                    if (spot_look_diff(&m[i].look, &m[j].look, DIFF_CROWD) < 1.0f) pairs++;
            test_expect(pairs == 1, "round %d: %d look-alike pairs, want exactly 1", G.round_no, pairs);
            test_expect(r->twin >= 0 && look_eq(&m[r->target].look, &m[r->twin].look), "round %d: twins differ", G.round_no);
            break;
        }
        case R_MOOD: {
            int odd = 0;
            for (int i = 0; i < n; i++) odd += m[i].base_face == r->face_odd;
            test_expect(odd == 1 && r->face_odd != r->face_crowd, "round %d: %d odd faces", G.round_no, odd);
            break;
        }
        case R_SPEED:
            for (int i = 0; i < n; i++)
                if (i != r->target) test_expect(m[r->target].spd > m[i].spd * 1.1f, "round %d: runner %d too close to the fastest", G.round_no, i);
            break;
        case R_COUNT: {
            int c = 0;
            for (int i = 0; i < n; i++) c += m[i].role == ROLE_COUNTED;
            int hit = 0;
            for (int b = 0; b < 4; b++) hit += r->opts[b] == r->answer;
            test_expect(c == r->answer && hit == 1, "round %d: count %d answer %d options hit %d", G.round_no, c, r->answer, hit);
            break;
        }
        case R_LOST: {
            int owners = 0, cand = 0;
            for (int i = 0; i < n; i++) {
                Peb p = m[i].look;
                if (!p.hat) { cand++; p.hat = r->lost_look.hat; if (look_eq(&p, &r->lost_look)) owners++; }
            }
            test_expect(owners == 1 && cand >= 2, "round %d: lost hat owners %d candidates %d", G.round_no, owners, cand);
            break;
        }
        case R_SHUFFLE:
            for (int i = 1; i < n; i++) test_expect(look_eq(&m[i].look, &m[0].look), "round %d: shuffle clones differ", G.round_no);
            break;
        default: break;
    }
}

static bool finite_v(V3 v) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z); }

// cheap every-step invariants: staging bounds, no bad overlaps, one answer, freezes expire,
// a sane time bank
static void digest_step(void) {
    test_digest_u32(G.rng.s);
    test_digest_u32((unsigned)G.round_no);
    test_digest_u32((unsigned)G.phase);
    test_digest_u32((unsigned)(G.r.target + 1));
    test_digest_u32((unsigned)(G.r.twin + 1));
    test_digest_u32((unsigned)G.r.answer);
    test_digest_u32((unsigned)G.cleared);
    test_digest_f32(G.bank);
    for (int p = 0; p < G.setup.count; p++) {
        test_digest_u32((unsigned)G.pl[p].points);
        test_digest_u32(G.pl[p].ai.rng.s);
        test_digest_f32(G.pl[p].x);
        test_digest_f32(G.pl[p].y);
        test_digest_f32(G.pl[p].frozen);
    }
    for (int i = 0; i < G.r.n; i++) {
        test_digest_f32(G.m[i].pos.x);
        test_digest_f32(G.m[i].pos.z);
        test_digest_f32(G.m[i].yaw);
        test_digest_u32(G.m[i].role);
    }
}

static void check_step(void) {
    const Round* r = &G.r;
    int answers = 0;
    for (int i = 0; i < r->n; i++) {
        const Member* a = &G.m[i];
        answers += spot_is_answer(i);
        float lim = maxf(r->R, maxf(r->area_x, TRACK_L + TRACK_R)) + 6.0f;
        test_expect(v3_dist_xz(a->pos, r->c) < lim, "round %d: guest %d wandered off stage (%.1f)", G.round_no, i, v3_dist_xz(a->pos, r->c));
        if (a->beh != B_IDLE && a->beh != B_MILL && a->beh != B_SIT) continue;
        for (int j = i + 1; j < r->n; j++) {
            const Member* b = &G.m[j];
            if (b->beh != B_IDLE && b->beh != B_MILL && b->beh != B_SIT) continue;
            test_expect(v3_dist_xz(a->pos, b->pos) > 0.22f, "round %d: guests %d and %d overlap", G.round_no, i, j);
        }
    }
    int want = r->rule == R_TWINS ? 2 : r->rule == R_COUNT ? 0 : 1;
    test_expect(answers == want, "round %d: %d answers, want %d", G.round_no, answers, want);
    for (int p = 0; p < G.setup.count; p++) {
        const Player* pl = &G.pl[p];
        test_expect(pl->frozen <= FREEZE_TIME + DT && pl->frozen_for <= FREEZE_TIME + 0.1f, "slot %d freeze did not expire (%.2f)", p, pl->frozen_for);
    }
    if (G.solo && G.phase == PH_HUNT) test_expect(G.bank > 0 && G.bank <= BANK_CAP + 0.01f, "time bank %.2f out of range mid-hunt", G.bank);
    test_expect(G.found >= -1 && G.found < r->n, "found index %d out of range", G.found);
}

// ---------------------------------------------------------------- feedback

static void popup(int p, float x, float y, const char* s, GXColor c) {
    Player* pl = &G.pl[p];
    snprintf(pl->pop, sizeof pl->pop, "%s", s);
    // it climbs 44 px: from the back row that would end on the clue card, so it starts lower, on the guest's inner side
    if (y < 128) { x += x > UI_W * 0.5f ? -75 : 75; y = 128; }
    pl->pop_t = 0;
    pl->pop_x = x;
    pl->pop_y = y;
    pl->pop_c = c;
}

static float pan_of(float x) { return clampf((x / UI_W) * 2 - 1, -1, 1) * 0.6f; }

static void wrong_pick(int p, int idx, int btn) {
    Player* pl = &G.pl[p];
    sfx_play(SFX_UI_ERROR, 0.75f, 1, pan_of(pl->x));
    if (idx >= 0) {
        spot_react(idx, REACT_SHRUG, 1.3f, 0);
        sfx_play(SFX_VOICE_HUH, 0.55f, peb_voice(&G.m[idx].look), pan_of(pl->x));
    }
    pl->x_t = 0.6f;
    pl->x_x = pl->x;
    pl->x_y = pl->y;
    if (pl->human) input_rumble(pl->pad, 10);
    G.streak = G.solo ? 0 : G.streak;
    if (G.solo) {
        float pen = G.level <= 3 ? 3.0f : 5.0f;
        G.bank -= pen;
        G.bank_delta = -pen;
        G.bank_flash = 1;
        G.bank_shake = 1;
        if (btn >= 0) G.dead_btns |= 1 << btn;
    } else {
        pl->frozen = FREEZE_TIME;
        pl->frozen_for = 0;
        if (G.r.rule == R_COUNT) pl->out = true;
    }
    if (pl->twin_pick >= 0 && G.r.rule == R_TWINS && !G.solo) pl->twin_pick = -1;
    if (test_active() && !G.fuzz)
        test_log("spot wrong round=%d slot=%d pick=%d btn=%d rule=%s t=%.2f", G.round_no, p, idx, btn, spot_rule_name(G.r.rule), G.hunt_t);
    if (test_active() && test_get_int("shots", 1) && !G.r.shuffle_n) {
        static int last_round = -1;
        if (last_round != G.round_no) {
            last_round = G.round_no;
            char nm[48];
            snprintf(nm, sizeof nm, "r%02d_%s_wrong", G.round_no, spot_rule_name(G.r.rule));
            test_shot(nm);
        }
    }
}

static void head_xy(int i, float* x, float* y) {
    const Member* mb = &G.m[i];
    *x = mb->sx;
    *y = mb->hy - 18;
}

static void begin_reveal(int winners, int found) {
    Round* r = &G.r;
    G.phase = PH_REVEAL;
    G.pt = 0;
    G.found = found;
    G.winner_mask = winners;
    G.cam_from = G.cam;
    G.hitstop = winners ? 4 : 0;
    float fx = UI_W * 0.5f, fy = UI_H * 0.4f;
    if (found >= 0) head_xy(found, &fx, &fy);
    V3 at = found >= 0 ? spot_member_center(&G.m[found]) : r->c;
    if (winners) {
        sfx_play(SFX_UI_SELECT, 0.9f, 1, pan_of(fx));
        sfx_play(SFX_SPARKLE, 0.7f, 1, pan_of(fx));
        sfx_play(SFX_CHEER, 0.45f, 1, 0);
        if (found >= 0) {
            sfx_play(SFX_VOICE_YAY, 0.6f, peb_voice(&G.m[found].look), pan_of(fx));
            fx_burst(FX_CONFETTI, v3_add(at, v3(0, 0.6f, 0)), 18, 3.8f, WHITE, 0.17f);
            fx_burst(FX_STAR, v3_add(at, v3(0, 0.4f, 0)), 5, 2.2f, rgb(255, 236, 160), 0.3f);
            fx_spawn(FX_RING, v3(at.x, G.m[found].pos.y, at.z), v3(0, 0, 0), WHITE, 2.2f, 0.6f);
        }
    } else {
        sfx_play(SFX_AWW, 0.6f, 1, 0);
    }
    // the crowd reacts: the answer celebrates, look-alikes deflate, neighbours turn to look
    for (int i = 0; i < r->n; i++) {
        Member* mb = &G.m[i];
        if (spot_is_answer(i)) { spot_react(i, REACT_WIN, 3.0f, 0); continue; }
        if (r->rule == R_COUNT) {
            if (mb->role == ROLE_COUNTED) spot_react_after(i, REACT_CLAP, 2.4f, r->cam_yaw, 0.15f + 0.16f * (i % 12));
            continue;
        }
        float d = v3_dist_xz(mb->pos, at);
        float yaw = atan2f(at.x - mb->pos.x, at.z - mb->pos.z);
        float delay = 0.12f + d * 0.09f;
        if (mb->role == ROLE_NEAR || mb->role == ROLE_CANDIDATE) spot_react_after(i, REACT_SAD, 2.4f, yaw, delay);
        else if (d < 4.5f) spot_react_after(i, (i & 1) ? REACT_CLAP : REACT_GASP, 2.0f + 0.1f * (i % 4), yaw, delay);
    }
    for (int p = 0; p < G.setup.count; p++) {
        Player* pl = &G.pl[p];
        if (!(winners & (1 << p))) continue;
        if (pl->human) input_rumble(pl->pad, 14);
        if (!G.solo) {
            pl->points++;
            popup(p, fx, fy - 10, "+1", PLAYER_COLORS[p]);
        }
    }
    if (G.solo && winners) {
        float d = solo_diff(G.level);
        G.streak++;
        if (G.streak > G.best_streak) G.best_streak = G.streak;
        float bonus = 2.2f + 2.0f * (1 - d) + rule_bonus(r->rule);
        float quick = clampf((4.5f - G.hunt_t) * 0.6f, 0, 2.5f);
        float streak = minf(G.streak - 1, 3) * 0.4f;
        bonus += quick + streak;
        // the encore after the ladder tightens a little every stage so even experts run dry
        if (G.level > LADDER_N) bonus *= maxf(0.55f, 1.0f - 0.025f * (G.level - LADDER_N));
        static char tagbuf[24];
        const char* tag = NULL;
        if (G.bank < 3.0f) { bonus += 2.0f; tag = "Clutch"; G.clutch++; }
        else if (G.streak >= 3) { snprintf(tagbuf, sizeof tagbuf, "Streak %d", G.streak); tag = tagbuf; }
        else if (G.hunt_t < 2.0f) tag = "Quick";
        bonus = roundf(bonus);
        G.bank = minf(BANK_CAP, G.bank + bonus);
        G.bank_delta = bonus;
        G.bank_flash = 1;
        G.cleared++;
        if (G.solves < ARRAY_LEN(G.solve_times)) G.solve_times[G.solves++] = G.hunt_t;
        if (tag && G.cleared % 5) popup(0, fx, fy - 10, tag, rgb(255, 230, 140));
        if (G.cleared % 5 == 0) sfx_play(SFX_FANFARE, 0.8f, 1, 0);
        if (test_active())
            test_log("spot solve level=%d rule=%s t=%.2f bank=%.1f bonus=%.0f diff=%.2f n=%d", G.level, spot_rule_name(r->rule),
                     G.hunt_t, G.bank, bonus, d, r->n);
    }
    if (!G.solo && test_active()) {
        char pts[48];
        int o = 0;
        for (int p = 0; p < G.setup.count; p++) o += snprintf(pts + o, sizeof pts - o, "%s%d", p ? "," : "", G.pl[p].points);
        test_log("spot round=%d rule=%s winners=0x%x t=%.2f points=[%s]", G.round_no, spot_rule_name(r->rule), winners, G.hunt_t, pts);
    }
}

// ---------------------------------------------------------------- picks

static void process_picks(void) {
    int n = G.setup.count;
    int winners = 0, found = -1;
    for (int k = 0; k < n; k++) {
        int p = (k + G.round_no) % n;
        Player* pl = &G.pl[p];
        if (!pl->click || pl->frozen > 0 || pl->out) continue;
        if (G.r.rule == R_COUNT) {
            int b = spot_ui_button_at(pl->x, pl->y);
            if (b < 0 || ((G.dead_btns >> b) & 1)) continue;
            pl->hover_btn = b;
            if (G.r.opts[b] == G.r.answer) winners |= 1 << p;
            else wrong_pick(p, -1, b);
            continue;
        }
        int i = spot_pick(pl->x, pl->y);
        if (i < 0) continue;
        int again = spot_pick(pl->x, pl->y);
        test_expect(again == i, "pick not deterministic: %d vs %d", i, again);
        if (G.r.rule == R_TWINS) {
            if (spot_is_answer(i) && i != pl->twin_pick) {
                if (pl->twin_pick >= 0) { winners |= 1 << p; found = i; }
                else {
                    pl->twin_pick = i;
                    sfx_play(SFX_POP, 0.7f, 1.1f, pan_of(pl->x));
                    spot_react(i, REACT_GASP, 0.8f, G.r.cam_yaw);
                    float hx, hy;
                    head_xy(i, &hx, &hy);
                    popup(p, hx, hy, "1 of 2", PLAYER_COLORS[p]);
                }
            } else if (i != pl->twin_pick) {
                wrong_pick(p, i, -1);
            }
            continue;
        }
        if (spot_is_answer(i)) { winners |= 1 << p; found = i; }
        else wrong_pick(p, i, -1);
    }
    if (winners) {
        if (G.r.rule == R_TWINS && found >= 0) {
            // zoom between both twins
        }
        begin_reveal(winners, found);
    }
}

// ---------------------------------------------------------------- players

// autotest fuzzer: random pointer jumps (members, random spots, off screen, answer buttons)
// and rapid presses through the real input path
static void fuzz_step(int p) {
    Player* pl = &G.pl[p];
    Agent* a = &pl->ai;
    // hold each random target for a few frames: chaotic, but a pointer a hand could produce
    float u = a->dwell > 0 ? 2.0f : rng_f(&a->rng);
    if (a->dwell > 0) a->dwell -= 1;
    else a->dwell = (float)(2 + rng_int(&a->rng, 11));
    if (u < 0.35f && G.r.n > 0) {
        const Member* mb = &G.m[rng_int(&a->rng, G.r.n)];
        a->x = mb->sx + rng_range(&a->rng, -8, 8);
        a->y = mb->sy + rng_range(&a->rng, -12, 12);
    } else if (u < 0.6f) {
        a->x = rng_range(&a->rng, 0, UI_W);
        a->y = rng_range(&a->rng, 0, UI_H);
    } else if (u < 0.7f) {
        a->x = rng_f(&a->rng) < 0.5f ? rng_range(&a->rng, -400, -5) : rng_range(&a->rng, UI_W + 5, UI_W + 400);
        a->y = rng_range(&a->rng, -200, UI_H + 200);
    } else if (u < 0.8f && G.r.rule == R_COUNT) {
        float x, y, w, h;
        spot_ui_button_rect(rng_int(&a->rng, 4), &x, &y, &w, &h);
        a->x = x + w * 0.5f;
        a->y = y + h * 0.5f;
    }
    a->hold = !a->hold && rng_f(&a->rng) < 0.3f;
    sim_point(pl->pad, a->x, a->y);
    sim_hold(pl->pad, a->hold ? BTN_A : 0);
    G.fuzz_steps++;
}

static void read_players(void) {
    bool live = G.phase == PH_HUNT || G.phase == PH_COUNT || G.phase == PH_WATCH;
    for (int p = 0; p < G.setup.count; p++) {
        Player* pl = &G.pl[p];
        bool held = false;
        // a human whose remote dropped hands the slot to a cpu until it comes back
        bool lost = pl->human && !g_pad[pl->pad].connected;
        if (lost != pl->takeover) {
            pl->takeover = lost;
            if (lost) spot_ai_round_start(p);
            snprintf(G.notice, sizeof G.notice, lost ? "P%d disconnected. CPU is covering." : "P%d reconnected", p + 1);
            G.notice_t = 3.0f;
            sfx_play(SFX_UI_TOAST, 0.7f, 1, 0);
            if (test_active()) test_log("spot slot %d remote %s", p, lost ? "lost: cpu takes over" : "back: human again");
        }
        if (pl->human && !pl->takeover) {
            if (pl->fuzz) fuzz_step(p);
            else if (pl->bot) {
                spot_ai_step(p);
                sim_point(pl->pad, pl->ai.x, pl->ai.y);
                sim_hold(pl->pad, (pl->ai.hold ? BTN_A : 0) | (p == 0 && G.pause_state == 1 ? BTN_PLUS : 0));
            }
            const Pad* pad = &g_pad[pl->pad];
            if (pl->frozen <= 0 && (pad->ptr_valid || pl->bot)) {
                pl->x = pad->px;
                pl->y = pad->py;
            }
            pl->click = (pad->down & BTN_A) != 0;
            held = (pad->held & BTN_A) != 0;
        } else {
            bool was = pl->ai.hold;
            if (pl->takeover && pl->skill > 1.0f) pl->skill = 1.0f;
            if (pl->takeover && G.phase == PH_HUNT) pl->auto_time += DT;
            spot_ai_step(p);
            if (pl->frozen <= 0) {
                pl->x = pl->ai.x;
                pl->y = pl->ai.y;
            }
            pl->click = pl->ai.hold && !was;
            held = pl->ai.hold;
        }
        if (!live) pl->click = false;
        pl->press = approach(pl->press, held ? 1.0f : 0.0f, 25);
        if (pl->frozen > 0) { pl->frozen -= DT; pl->frozen_for += DT; }
        else pl->frozen_for = 0;
        if (pl->x_t > 0) pl->x_t -= DT;
        if (pl->pop_t >= 0) pl->pop_t += DT;
        // hover
        int prev = pl->hover;
        pl->hover = -1;
        if (G.phase == PH_HUNT && pl->frozen <= 0 && !pl->out) {
            if (G.r.rule == R_COUNT) pl->hover_btn = spot_ui_button_at(pl->x, pl->y);
            else pl->hover = spot_pick(pl->x, pl->y);
        }
        if (pl->human && pl->hover >= 0 && pl->hover != prev && !pl->bot) sfx_play(SFX_UI_MOVE, 0.12f, 1.3f, pan_of(pl->x));
    }
}

// ---------------------------------------------------------------- camera

static bool fanfare_on(void) { return G.phase == PH_REVEAL && G.solo && G.winner_mask && G.cleared % 5 == 0; }

static void update_camera(void) {
    Round* r = &G.r;
    if ((G.phase == PH_REVEAL || G.phase == PH_TIMEUP) && (G.found >= 0 || G.r.rule != R_COUNT)) {
        int f = G.found >= 0 ? G.found : r->target;
        if (f < 0) { G.cam = r->cam; return; }
        V3 fc = spot_member_center(&G.m[f]);
        float dist = 6.0f, drop = 0;
        // the banner of every fifth stage crosses the middle of the picture: the guest stands below it
        if (fanfare_on()) drop = 1.25f;
        else if (r->rule == R_TWINS && r->twin >= 0) {
            V3 o = spot_member_center(&G.m[f == r->target ? r->twin : r->target]);
            float sep = v3_dist(fc, o);
            fc = v3_lerp(fc, o, 0.5f);
            dist = maxf(6.0f, sep * 1.5f + 2.3f);
            drop = -0.05f * dist;   // the nearer twin clears the stage chip at the bottom
        }
        if (G.phase == PH_TIMEUP) drop -= 0.35f;   // the result card lies across the lower half
        fc.y += 0.15f;
        V3 dir = v3_sub(G.cam_from.eye, fc);
        dir.y = 0;
        dir = v3_norm(dir);
        float orbit = 0.12f * G.pt;
        float yaw = atan2f(dir.x, dir.z);
        // the canopy hides a rider on the far side: come round toward the outside of the ring
        if (G.m[f].beh == B_RIDE) yaw += clampf(wrap_pi(atan2f(fc.x - r->c.x, fc.z - r->c.z) - yaw), -1.9f, 1.9f);
        yaw += orbit;
        Camera z = G.cam_from;
        // high enough that pebs in front of the answer don't block the close-up
        // steeper by the water so the close-up background is sand, not a sea of horizon
        float up = (r->venue == V_BEACH || r->venue == V_BAY) ? 0.76f : 0.63f;
        float out = sqrtf(maxf(0.1f, 1.0f - up * up)) * 1.0f;
        z.eye = v3(fc.x + sinf(yaw) * dist * out, fc.y + dist * up, fc.z + cosf(yaw) * dist * out);
        z.target = fc;
        z.eye.y += drop;
        z.target.y += drop;
        float e = ease_in_out(saturate(G.pt / 1.0f));
        G.cam.eye = v3_lerp(G.cam_from.eye, z.eye, e);
        G.cam.target = v3_lerp(G.cam_from.target, z.target, e);
        G.cam.fovy = SPOT_FOV;
        return;
    }
    // the hunt camera breathes very slightly so the scene feels alive
    G.cam = r->cam;
    float sway = G.phase == PH_HUNT ? 0.04f : 0.02f;
    V3 off = v3(sinf(G.t * 0.21f) * sway * r->cam_dist * 0.1f, cosf(G.t * 0.17f) * sway * r->cam_dist * 0.05f, 0);
    G.cam.eye = v3_add(G.cam.eye, off);
}

// ---------------------------------------------------------------- flow

static void log_summary(void) {
    if (!test_active()) return;
    if (G.fuzz) test_log("spot fuzz steps=%d rounds=%d", G.fuzz_steps, G.round_no);
    if (G.solo) {
        float sum = 0, srt[64];
        int n = G.solves;
        for (int i = 0; i < n; i++) { sum += G.solve_times[i]; srt[i] = G.solve_times[i]; }
        for (int i = 0; i < n; i++)
            for (int j = i + 1; j < n; j++)
                if (srt[j] < srt[i]) { float t = srt[i]; srt[i] = srt[j]; srt[j] = t; }
        test_log("spot summary mode=solo cleared=%d level_reached=%d mean_solve=%.2f median_solve=%.2f bank_min=%.1f clutch=%d best_streak=%d bot_skill=%.2f",
                 G.cleared, G.level, n ? sum / n : 0, n ? srt[n / 2] : 0, G.bank_min, G.clutch, G.best_streak, G.pl[0].skill);
    } else {
        int best = 0, second = 0, w = 0;
        for (int p = 0; p < G.setup.count; p++) {
            int s = G.pl[p].points;
            if (s > best) { second = best; best = s; w = p; }
            else if (s > second) second = s;
        }
        test_log("spot summary mode=versus rounds=%d winner=%d best=%d second=%d margin=%d", G.round_no, w, best, second, best - second);
    }
    test_log("spot perf tris_max=%u tris_avg=%u", (unsigned)G.tri_max, (unsigned)(G.tri_frames ? G.tri_sum / G.tri_frames : 0));
}

static bool match_over(void) {
    // fuzzing plays past the point cap until every rule type has been through the grinder
    if (G.fuzz) return G.round_no >= R_NUM + 3;
    if (G.solo) return false;
    for (int p = 0; p < G.setup.count; p++)
        if (G.pl[p].points >= G.goal) return true;
    return G.round_no >= SPOT_MAX_ROUNDS;
}

// a round change is staged over several frames while a wipe covers the screen, so no single
// frame pays for the crowd build, the relight and the setup together
static float s_build_ms;

static void round_build_stage(void) {
    G.round_no++;
    RuleId rule = next_rule();
    G.new_rule = G.solo && !G.seen_rule[rule] && G.level > 1;
    G.seen_rule[rule] = true;
    G.last_rule = rule;
    // the island is lit once per match (relighting re-bakes the whole world). night for lights
    // out comes from the flashlight darkness layer, silhouettes from the fog trick
    RoundSpec spec = {rule, G.solo ? solo_diff(G.level) : vs_diff(), -1, G.daylight, 0, -1};
    G.stage_name = NULL;
    if (G.solo && G.level <= LADDER_N && !G.forced_n) {
        const Stage* st = &LADDER[G.level - 1];
        spec.venue = st->venue;
        spec.n = st->n;
        spec.motion = st->motion;
        G.stage_name = st->name;
    }
    Rng rr = {rng_u32(&G.rng) | 1};
    u64 t0 = gettime();
    spot_round_build(&G.r, G.m, &rr, &spec);
    s_build_ms = ticks_to_microsecs(gettime() - t0) / 1000.0f;
    for (int i = 0; i < G.r.n; i++) s_snap_ref[i] = G.m[i].look;
}

// relighting re-bakes the island (tens of ms), so it happens once, at scene setup
static void relight_stage(void) {
    if ((int)G.r.tod == G.lit_tod || G.lit_tod >= 0) return;
    // already lit for this time (the boot default or the previous game): skip the re-bake
    if (world_time() == G.r.tod) { G.lit_tod = G.r.tod; return; }
    u64 t0 = gettime();
    world_set_time(G.r.tod);
    G.lit_tod = G.r.tod;
    if (test_active()) test_log("spot relight tod=%d ms=%.2f (screen covered)", G.r.tod, ticks_to_microsecs(gettime() - t0) / 1000.0f);
}

static void round_finish_stage(void) {
    u64 t0 = gettime();
    spot_scene_round_setup();
    // passers-by must never be mistaken for the round's crowd
    world_life_clear(G.r.c, G.r.R + 8.0f);
    static const AmbienceId AMB[V_NUM] = {AMB_BEACH, AMB_PLAZA, AMB_PIER, AMB_HILLTOP, AMB_BAY};
    audio_ambience(AMB[G.r.venue % V_NUM], G.r.rule == R_LIGHTS);
    audio_ambience_volume(0.75f);
    G.cam = G.r.cam;
    G.hunt_t = 0;
    G.found = -1;
    G.winner_mask = 0;
    G.dead_btns = 0;
    G.card_len = G.first_round ? (G.setup.party ? 2.2f : 2.6f) : 2.0f;
    G.count_len = G.first_round ? 1.8f : 1.2f;
    for (int p = 0; p < G.setup.count; p++) {
        Player* pl = &G.pl[p];
        pl->hover = pl->hover_btn = pl->twin_pick = -1;
        pl->out = false;
        pl->frozen = 0;
        if (!pl->human || pl->bot || pl->takeover) spot_ai_round_start(p);
    }
    fx_clear();
    sfx_play(SFX_UI_TOGGLE, 0.5f, 0.9f, 0);
    check_round();
    spot_crowd_project(&G.cam);
    if (test_active())
        test_log("spot build_ms=%.2f finish_ms=%.2f", s_build_ms, ticks_to_microsecs(gettime() - t0) / 1000.0f);
    if (test_active())
        test_log("spot round %d level=%d stage='%s' rule=%s venue=%d tod=%d n=%d diff=%.2f motion=%.2f target=%d twin=%d answer=%d cam_dist=%.1f",
                 G.round_no, G.level, G.stage_name ? G.stage_name : "-", spot_rule_name(G.r.rule), G.r.venue, G.r.tod, G.r.n, G.r.diff,
                 G.r.motion, G.r.target, G.r.twin, G.r.answer, G.r.cam_dist);
}

// first round: scene setup, so everything happens at once (the scene-enter fade covers it)
static void start_round(void) {
    round_build_stage();
    relight_stage();
    round_finish_stage();
    G.phase = PH_CARD;
    G.pt = 0;
}

#define WIPE_IN 0.22f
#define WIPE_OUT 0.3f

static void begin_wipe(void) {
    G.phase = PH_WIPE;
    G.pt = 0;
    G.wipe_stage = 0;
    sfx_play(SFX_UI_WHOOSH, 0.55f, 1.0f, 0);
}

static bool wipe_covered(void) { return G.phase == PH_WIPE && G.pt >= WIPE_IN; }

// one stage per frame once the screen is fully covered: build, relight, set up, then uncover
static void wipe_step(void) {
    G.pt += DT;
    if (G.pt < WIPE_IN) return;
    switch (G.wipe_stage++) {
        case 0: round_build_stage(); break;
        case 1: relight_stage(); break;
        case 2: round_finish_stage(); break;
        default:
            G.phase = PH_CARD;
            G.pt = 0;
            G.wipe_out = 0;
            break;
    }
}

static void enter_hunt(void) {
    G.phase = PH_HUNT;
    G.pt = 0;
    G.hunt_t = 0;
    sfx_play(SFX_COUNT_GO, 0.7f, 1, 0);
    // the dancers come in on the music's next beat (a fixed half beat in tests, so replays match)
    float now = music_beats();
    G.r.beats = test_active() ? -0.5f : now - floorf(now) - 1.0f;
    if (G.r.rule == R_SNAP && test_active()) {
        int changed = 0, who = -1;
        for (int i = 0; i < G.r.n; i++)
            if (!look_eq(&s_snap_ref[i], &G.m[i].look)) { changed++; who = i; }
        test_expect(changed == 1 && who == G.r.target, "round %d: snapshot changed %d guests (who %d, target %d)", G.round_no, changed, who, G.r.target);
    }
    // the answer must be on screen when the hunt starts
    if (G.r.target >= 0 && test_active()) {
        const Member* tg = &G.m[G.r.target];
        test_expect(tg->vis && tg->sx > 0 && tg->sx < UI_W && tg->sy > 40 && tg->sy < UI_H, "round %d: target off screen at %.0f,%.0f",
                    G.round_no, tg->sx, tg->sy);
    }
}

static void shots(void) {
    if (!test_active() || !test_get_int("shots", 1)) return;
    char nm[48];
    const char* rn = spot_rule_name(G.r.rule);
    float at = G.phase == PH_CARD ? 1.0f : G.phase == PH_HUNT ? 1.6f : G.phase == PH_REVEAL ? 1.0f : G.phase == PH_TIMEUP ? 1.6f : -1;
    if (G.phase == PH_WATCH) at = G.r.rule == R_SNAP ? G.r.snap_t * 0.5f : G.r.shuffle_mark * 0.6f;
    if (at < 0 || G.pt < at || G.pt - DT >= at) return;
    static const char* names[] = {"card", "count", "watch", "hunt", "found", "timeup", "finish", "wipe"};
    snprintf(nm, sizeof nm, "r%02d_%s_%s", G.round_no, rn, names[G.phase]);
    test_shot(nm);
}

static double s_upd_sum, s_drw_sum;
static float s_upd_max, s_drw_max;
static int s_prof_n;
static int s_drw_max_phase, s_drw_max_round;
static float s_sec[7], s_sec_max[7];
static u64 s_sec_t;
static void sec_mark(int i) {
    u64 now = gettime();
    s_sec[i] = ticks_to_microsecs(now - s_sec_t) / 1000.0f;
    s_sec_t = now;
}
static float s_drw_max_pt;
static bool update_inner(void);

static u64 s_frame_t0;
static float s_span_max, s_span_pt;
static int s_span_phase, s_span_round, s_span_rule, s_span_stage;

static bool update(void) {
    u64 t0 = gettime();
    s_frame_t0 = t0;
    bool done = update_inner();
    float ms = ticks_to_microsecs(gettime() - t0) / 1000.0f;
    s_upd_sum += ms;
    s_upd_max = maxf(s_upd_max, G.phase == PH_CARD && G.pt < 2 * DT ? 0 : ms);
    s_prof_n++;
    if (done && test_active())
        test_log("spot cpu update avg=%.2fms max=%.2fms draw avg=%.2fms max=%.2fms at round %d phase %d t=%.2f "
                 "[world %.2f props %.2f crowd %.2f sea %.2f fx %.2f 2d %.2f]",
                 s_upd_sum / s_prof_n, s_upd_max, s_drw_sum / s_prof_n, s_drw_max, s_drw_max_round, s_drw_max_phase, s_drw_max_pt,
                 s_sec_max[0], s_sec_max[1], s_sec_max[2], s_sec_max[3], s_sec_max[5], s_sec_max[4]);
    if (done && test_active())
        test_log("spot worst frame span=%.2fms round %d rule=%s phase %d t=%.2f wipe_stage=%d", s_span_max, s_span_round,
                 spot_rule_name((RuleId)s_span_rule), s_span_phase, s_span_pt, s_span_stage);
    return done;
}

// autotest edge cases: pause_at=<s> presses + on slot 0 mid-hunt (draw() resumes it after
// pause_len frames), disconnect_at=<s> drops slot 0's remote, reconnect_after=<s> brings it back
static void test_hooks(void) {
    float pause_at = (float)atof(test_get("pause_at", "-1"));
    if (pause_at >= 0 && G.pause_state == 0 && G.phase == PH_HUNT && G.t >= pause_at && G.setup.human[0]) {
        G.pause_state = 1;
        G.pause_t_before = G.t;
        test_log("spot pause test: pressing + at t=%.2f round %d", G.t, G.round_no);
    } else if (G.pause_state == 2) {
        // running again: the pause must not have advanced the game clock
        test_expect(fabsf(G.t - G.pause_t_before) < DT * 4, "pause leaked time: %.3f", G.t - G.pause_t_before);
        test_log("spot pause test: resumed after %d paused frames, game clock moved %.3fs", G.paused_frames, G.t - G.pause_t_before);
        G.pause_state = 3;
    }
    float drop = (float)atof(test_get("disconnect_at", "-1"));
    float back = (float)atof(test_get("reconnect_after", "-1"));
    static float dropped_at = -1;
    if (drop >= 0 && dropped_at < 0 && G.t >= drop && G.setup.human[0]) {
        sim_connect(G.setup.pad[0], false);
        dropped_at = G.t;
    }
    if (back >= 0 && dropped_at >= 0 && G.t >= dropped_at + back && !g_pad[G.setup.pad[0]].connected) {
        sim_connect(G.setup.pad[0], true);
        test_log("spot test: reconnecting slot 0 at t=%.2f", G.t);
    }
    if (G.round_no <= 1 && G.t < DT * 2) dropped_at = -1;
}

static bool update_inner(void) {
    G.t += DT;
    if (test_active()) test_hooks();
    if (G.phase == PH_WIPE) { wipe_step(); return false; }
    if (G.wipe_out < WIPE_OUT) G.wipe_out += DT;
    if (G.hitstop > 0) { G.hitstop--; return false; }
    G.pt += DT;
    if (G.bank_flash > 0) G.bank_flash -= DT * 0.9f;
    if (G.bank_shake > 0) G.bank_shake -= DT * 3;
    if (G.flash > 0) G.flash -= DT * 2.2f;
    if (G.notice_t > 0) G.notice_t -= DT;
    G.draw_frames_since_update = 0;
    if (G.phase == PH_HUNT || G.phase == PH_REVEAL) G.hunt_t += DT;

    update_camera();
    read_players();
    spot_crowd_update(DT);
    spot_crowd_project(&G.cam);
    shots();

    if (G.phase == PH_HUNT || G.phase == PH_COUNT || G.phase == PH_WATCH) {
        u32 tris = gfx_tris_last_frame();
        if (tris > G.tri_max) G.tri_max = tris;
        G.tri_sum += tris;
        G.tri_frames++;
    }
    if (test_active()) {
        bool ok = finite_v(G.cam.eye) && finite_v(G.cam.target);
        for (int i = 0; i < G.r.n; i++) ok &= finite_v(G.m[i].pos) && isfinite(G.m[i].yaw);
        for (int p = 0; p < G.setup.count; p++) ok &= isfinite(G.pl[p].x) && isfinite(G.pl[p].y);
        test_expect(ok, "nan in spot state (round %d phase %d)", G.round_no, G.phase);
        check_step();
        digest_step();
    }

    // music: a touch faster with each level, hurried when the bank runs low or at match point
    if (G.solo) {
        float tempo = 1.0f + 0.005f * minf(G.level, 16);
        if (G.phase == PH_HUNT && G.bank < 10) tempo = 1.13f;
        G.tempo = tempo;
        // the intensity stem comes in late in the ladder and whenever the bank runs low
        music_set_layer(G.phase == PH_HUNT && G.bank < 10 ? 1.0f : saturate((G.level - 12) / 10.0f));
    } else {
        bool mp = false;
        for (int p = 0; p < G.setup.count; p++) mp |= G.pl[p].points == G.goal - 1;
        G.tempo = mp ? 1.07f : 1.0f;
        music_set_layer(mp ? 1.0f : 0.0f);
    }

    music_set_tempo(G.tempo);

    switch (G.phase) {
        case PH_CARD:
            if (G.pt >= G.card_len) {
                G.pt = 0;
                G.phase = G.r.rule == R_SHUFFLE || G.r.rule == R_SNAP ? PH_WATCH : PH_COUNT;
            }
            break;
        case PH_COUNT:
            {
                float step = G.count_len / 3.0f;
                int beat = (int)floorf(G.pt / step), prev = (int)floorf((G.pt - DT) / step);
                if ((beat != prev || G.pt <= DT) && beat < 3) sfx_play(SFX_COUNT_BEEP, 0.55f, 1, 0);
            }
            if (G.pt >= G.count_len) enter_hunt();
            break;
        case PH_WATCH:
            if (G.r.rule == R_SNAP) {
                // memorize, then the camera flash: one guest changes while the screen is white
                if (!G.r.snap_done && G.pt >= G.r.snap_t) {
                    spot_snap_apply();
                    G.flash = 1;
                    sfx_play(SFX_POP, 0.8f, 1.6f, 0);
                    sfx_play(SFX_SPARKLE, 0.4f, 1.4f, 0);
                }
                if (G.r.snap_done && G.pt >= G.r.snap_t + 0.5f) enter_hunt();
            } else if (G.r.shuffle_left == 0 && G.r.sw_n == 0 && G.pt > G.r.shuffle_mark + 0.5f) {
                enter_hunt();
            }
            break;
        case PH_HUNT:
            // light footfalls under the joggers
            if (G.r.rule == R_SPEED && G.r.n > 0 && ((int)(G.hunt_t * 60) % 11) == 0) {
                static Rng step_rng = {0x51ab};
                const Member* mb = &G.m[rng_int(&step_rng, G.r.n)];
                sfx_footstep(G.r.venue == V_BEACH ? SURF_SAND : SURF_STONE, 0.6f, pan_of(mb->sx));
            }
            process_picks();
            if (G.phase != PH_HUNT) break;
            if (G.solo) {
                int before = (int)ceilf(G.bank);
                G.bank -= DT;
                if (G.bank < G.bank_min || G.bank_min == 0) G.bank_min = maxf(0, G.bank);
                int after = (int)ceilf(G.bank);
                if (after != before && after <= 5 && after > 0) sfx_play(SFX_TICK, 0.6f, 1, 0);
                if (test_active() && ((int)(G.hunt_t * 60) % 300) == 0)
                    test_log("spot bank level=%d hunt_t=%.1f bank=%.1f", G.level, G.hunt_t, G.bank);
                if (G.bank <= 0 && G.fuzz && G.round_no < R_NUM + 3) {
                    test_log("spot fuzz: bank ran dry on round %d, refilling", G.round_no);
                    G.bank = BANK_START;
                    begin_reveal(0, G.r.target);
                } else if (G.bank <= 0) {
                    G.bank = 0;
                    G.phase = PH_TIMEUP;
                    G.pt = 0;
                    G.cam_from = G.cam;
                    G.found = G.r.target;
                    sfx_play(SFX_AWW, 0.5f, 1, 0);
                    music_finish();
                    if (G.r.target >= 0) spot_react(G.r.target, REACT_SHRUG, 3.0f, 0);
                    if (test_active()) test_log("spot timeup level=%d rule=%s", G.level, spot_rule_name(G.r.rule));
                }
            } else {
                // one guess each in a head count: once everybody has used theirs there is nothing to wait for
                bool all_out = true;
                for (int p = 0; p < G.setup.count; p++) all_out &= G.pl[p].out;
                if (all_out || G.hunt_t > VS_ROUND_LIMIT) begin_reveal(0, G.r.target);
            }
            break;
        case PH_REVEAL: {
            bool fanfare = G.solo && G.winner_mask && G.cleared % 5 == 0;
            float len = fanfare ? 3.0f : 2.4f;
            if (G.pt >= len) {
                G.first_round = false;
                if (match_over()) {
                    G.phase = PH_FINISH;
                    G.pt = 0;
                    sfx_play(SFX_WHISTLE, 0.8f, 1, 0);
                    music_finish();
                    log_summary();
                } else {
                    if (G.solo) G.level++;
                    if (G.fuzz && G.solo && G.round_no >= R_NUM + 3) { G.phase = PH_FINISH; G.pt = 0; log_summary(); break; }
                    if (G.solo && G.level > 200) { G.phase = PH_FINISH; G.pt = 0; log_summary(); break; }
                    begin_wipe();
                }
            }
            break;
        }
        case PH_TIMEUP:
            if (G.pt >= 3.6f) {
                log_summary();
                return true;
            }
            break;
        case PH_FINISH:
            if (!G.solo && G.pt >= 1.6f && G.pt - DT < 1.6f) sfx_play(SFX_FANFARE, 0.8f, 1, 0);
            if (test_active() && !G.solo && G.pt >= 2.6f && G.pt - DT < 2.6f) test_shot("finish_winner");
            if (G.pt >= (G.solo ? 2.4f : 3.8f)) return true;
            break;
        case PH_WIPE:
            break;   // handled by wipe_step before the phase logic
    }
    return false;
}

// ---------------------------------------------------------------- draw

// every world-anchored tag goes through labels.h so nothing overlaps in a crowd
// world labels stay inside the title-safe area even when their guest is at the edge
static void safe_label(int id, float x, float y, const char* t, GXColor bg, GXColor fg, int prio, float a) {
    float half = text_width(t, 16) * 0.5f + 14;
    labels_add(id, clampf(x, UI_SAFE_X + half, UI_W - UI_SAFE_X - half), maxf(y, UI_SAFE_Y + 40), t, bg, fg, prio, a);
}

static void player_tag(int p, char* out, int n) {
    if (G.setup.human[p]) snprintf(out, n, "P%d", p + 1);
    else snprintf(out, n, "%s", G.setup.peb[p].name);
}

static void draw_world_labels(void) {
    const Round* r = &G.r;
    labels_begin();
    // who has half of the twins
    for (int p = 0; p < G.setup.count; p++) {
        int i = G.pl[p].twin_pick;
        if (i < 0 || G.phase != PH_HUNT || !G.m[i].vis) continue;
        char t[16];
        player_tag(p, t, sizeof t);
        safe_label(p, G.m[i].sx, G.m[i].hy - 4, t, PLAYER_COLORS_DARK[p], WHITE, 5, 1);
    }
    // a puzzled mark over a wrong pick
    for (int i = 0; i < r->n; i++) {
        const Member* mb = &G.m[i];
        if (mb->react != REACT_SHRUG || !mb->vis || G.phase == PH_TIMEUP) continue;
        float a = saturate(mb->react_t / 0.3f) * saturate((1.3f - mb->react_t) / 0.12f);
        safe_label(100 + i, mb->sx, mb->hy - 4, "?", signal_color(rgb(214, 52, 52)), WHITE, 3, a);
    }
    // counting reveal: tally numbers appear over each counted guest in turn
    if (r->rule == R_COUNT && (G.phase == PH_REVEAL || G.phase == PH_TIMEUP)) {
        int k = 0;
        for (int i = 0; i < r->n; i++) {
            const Member* mb = &G.m[i];
            if (mb->role != ROLE_COUNTED || !mb->vis) continue;
            k++;
            float at = 0.15f + k * 0.16f;
            if (G.pt < at) continue;
            char buf[12];
            snprintf(buf, sizeof buf, "%d", k);
            safe_label(200 + i, mb->sx, mb->hy - 4, buf, signal_color(rgb(46, 176, 96)), WHITE, 2, saturate((G.pt - at) / 0.15f));
        }
    }
    // the lost & found crate gets a small sign
    if (r->rule == R_LOST && G.phase != PH_REVEAL) {
        float x, y, z;
        if (spot_project(&G.cam, v3(r->hat_pos.x, r->hat_pos.y + 1.85f, r->hat_pos.z), &x, &y, &z))
            safe_label(300, x, y, "LOST & FOUND", rgb(36, 42, 56), WHITE, 8, 1);
    }
    // winner tags over the found guest
    if (G.phase == PH_REVEAL && G.found >= 0 && G.winner_mask) {
        const Member* mb = &G.m[G.found];
        for (int p = 0; p < G.setup.count; p++) {
            if (!(G.winner_mask & (1 << p))) continue;
            char t[16];
            player_tag(p, t, sizeof t);
            safe_label(p, mb->sx, mb->hy - 4, t, PLAYER_COLORS_DARK[p], WHITE, 9, saturate(G.pt / 0.3f));
        }
    }
    labels_draw();
}

static void draw_quick_count(void) {
    float len = G.count_len, step = len / 3.0f;
    float t = G.phase == PH_COUNT ? G.pt : len + G.hunt_t;
    float cx = UI_W * 0.5f, cy = UI_H * 0.44f;
    text_font(FONT_DISPLAY);
    if (t < len) {
        int idx = (int)floorf(t / step);
        float f = (t - idx * step) / step;
        char buf[12];
        snprintf(buf, sizeof buf, "%d", 3 - idx);
        float a = 1 - smoothstep(0.75f, 1.0f, f);
        d2_ring(cx, cy, 54, 4, 0, TAU_F, rgba(255, 255, 255, (u8)(60 * a)));
        d2_ring(cx, cy, 54, 4, 0, TAU_F * (1 - f), with_alpha(rgb(41, 182, 236), a));
        text_draw(buf, cx, cy + 2, 76, ALIGN_CENTER, with_alpha(WHITE, a), with_alpha(rgb(16, 22, 40), a * 0.55f));
    } else if (t < len + 0.55f) {
        float f = (t - len) / 0.55f;
        float a = 1 - smoothstep(0.45f, 1.0f, f);
        float w = 220 * ease_out_cubic(f * 3);
        d2_skew_rect(cx - w * 0.5f, cy - 34, w, 68, 14, rgba(41, 182, 236, (u8)(230 * a)));
        text_draw("GO!", cx, cy + 2, 70, ALIGN_CENTER, with_alpha(WHITE, a), NO_OUTLINE);
    }
    text_font(FONT_UI);
}

static void draw_scores(void) {
    static char lab[MAX_PLAYERS][24];
    const char* labels[MAX_PLAYERS] = {0};
    int lead = 0, best = 0;
    for (int p = 0; p < G.setup.count; p++) best = G.pl[p].points > best ? G.pl[p].points : best;
    for (int p = 0; p < G.setup.count; p++) {
        if (G.solo) snprintf(lab[p], sizeof lab[p], "Stage %d", G.level);
        else if (spot_ui_chip_w() < SPOT_CHIP_TIGHT) snprintf(lab[p], sizeof lab[p], "%d", G.pl[p].points);
        else snprintf(lab[p], sizeof lab[p], "%d %s", G.pl[p].points, G.pl[p].points == 1 ? "pt" : "pts");
        labels[p] = lab[p];
        if (!G.solo && best > 0 && G.pl[p].points == best) lead |= 1 << p;
    }
    hud_scores(&G.setup, labels, lead);
    spot_ui_pips();
}

static void draw_timeup_note(void) {
    if (G.phase != PH_TIMEUP || G.pt < 1.6f) return;
    float a = saturate((G.pt - 1.6f) / 0.3f);
    char line[64], hint[64];
    snprintf(line, sizeof line, "%d %s CLEARED", G.cleared, G.cleared == 1 ? "STAGE" : "STAGES");
    hint[0] = 0;
    for (int m = MEDAL_BRONZE; m <= MEDAL_PLATINUM; m++) {
        int tgt = progress_target("spot", (Medal)m);
        if (tgt > G.cleared) {
            int need = tgt - G.cleared;
            snprintf(hint, sizeof hint, "%d more for %s", need, progress_medal_name((Medal)m));
            break;
        }
    }
    float w = 400, h = hint[0] ? 92 : 62, x = UI_W * 0.5f - w * 0.5f, y = UI_H * 0.6f;
    d2_shadow(x, y + 4, w, h, 6, 14, rgba(0, 14, 40, (u8)(60 * a)));
    d2_rrect_grad(x, y, w, h, 5, rgba(255, 255, 255, (u8)(250 * a)), rgba(238, 241, 246, (u8)(250 * a)));
    d2_skew_rect(x - 8, y, 12, h, 6, with_alpha(rgb(41, 182, 236), a));
    text_font(FONT_DISPLAY);
    text_draw(line, UI_W * 0.5f, y + 31, 34, ALIGN_CENTER, with_alpha(rgb(36, 42, 56), a), NO_OUTLINE);
    text_font(FONT_UI);
    if (hint[0]) text_draw(hint, UI_W * 0.5f, y + 66, 18, ALIGN_CENTER, with_alpha(rgb(30, 140, 196), a), NO_OUTLINE);
}

// versus finish: a lower-third with the winner's portrait and the final score
static void draw_winner(float t) {
    if (t <= 0) return;
    int w = 0, best = -1, ties = 0;
    for (int p = 0; p < G.setup.count; p++) {
        if (G.pl[p].points > best) { best = G.pl[p].points; w = p; ties = 0; }
        else if (G.pl[p].points == best) ties++;
    }
    float e = ease_out_cubic(t / 0.35f), a = saturate(t / 0.2f);
    float W = 460, H = 96, x = UI_W * 0.5f - W * 0.5f + (1 - e) * -60, y = UI_H * 0.62f;
    d2_shadow(x, y + 4, W, H, 6, 14, rgba(0, 14, 40, (u8)(70 * a)));
    d2_rrect_grad(x, y, W, H, 5, rgba(255, 255, 255, (u8)(250 * a)), rgba(238, 241, 246, (u8)(250 * a)));
    d2_skew_rect(x - 14, y, 26, H, 10, with_alpha(ties ? SPOT_PURPLE : PLAYER_COLORS[w], a));
    // a shared win shows everyone who shares it
    for (int p = 0, k = 0; p < G.setup.count && a > 0.6f; p++) {
        if (ties ? G.pl[p].points != best : p != w) continue;
        float s = ties ? 42 : 80;
        peb_portrait(&G.setup.peb[p], FACE_GRIN, x + (ties ? 20 : 22) + (k & 1) * s, y + (ties == 1 ? 27 : ties ? 6 + (k >> 1) * s : 8), s, s, G.t);
        k++;
    }
    text_font(FONT_DISPLAY);
    text_draw(ties ? "TIE GAME" : "WINNER", x + 118, y + 30, 22, ALIGN_LEFT, with_alpha(ties ? SPOT_PURPLE : PLAYER_COLORS_DARK[w], a), NO_OUTLINE);
    char sc[16];
    snprintf(sc, sizeof sc, best == 1 ? "%d PT" : "%d PTS", best);
    const char* line = ties ? "Shared first place" : G.setup.peb[w].name;
    text_draw(line, x + 118, y + 64, text_fit(line, 36, W - 118 - 34 - text_width(sc, 30)), ALIGN_LEFT, with_alpha(rgb(36, 42, 56), a), NO_OUTLINE);
    text_draw(sc, x + W - 20, y + 64, 30, ALIGN_RIGHT, with_alpha(rgb(108, 116, 132), a), NO_OUTLINE);
    text_font(FONT_UI);
}

static void draw_inner(void);

static void draw(void) {
    u64 t0 = gettime();
    draw_inner();
    float ms = ticks_to_microsecs(gettime() - t0) / 1000.0f;
    s_drw_sum += ms;
    float span = ticks_to_microsecs(gettime() - s_frame_t0) / 1000.0f;
    if (span > s_span_max && s_frame_t0) {
        s_span_max = span; s_span_pt = G.pt; s_span_phase = G.phase; s_span_round = G.round_no; s_span_rule = G.r.rule;
        s_span_stage = G.wipe_stage;
    }
    if (ms > s_drw_max) {
        s_drw_max = ms; s_drw_max_phase = G.phase; s_drw_max_pt = G.pt; s_drw_max_round = G.round_no;
        memcpy(s_sec_max, s_sec, sizeof s_sec);
    }
}

// while devrun is paused only draw runs: release and press + again to resume (autotest)
static void pause_driver(void) {
    if (!test_active() || G.pause_state == 0 || G.pause_state >= 3) return;
    G.draw_frames_since_update++;
    if (G.draw_frames_since_update < 2) return;
    if (G.pause_state == 1) { G.pause_state = 2; test_shot("paused"); }
    G.paused_frames++;
    int pad = G.setup.pad[0];
    int len = test_get_int("pause_len", 90);
    if (G.paused_frames == len) sim_hold(pad, 0);
    if (G.paused_frames == len + 2) sim_hold(pad, BTN_PLUS);
}

// broadcast wipe: a dark skewed panel with a cyan edge sweeps across, then off to the right
static void draw_wipe(void) {
    float cover;
    if (G.phase == PH_WIPE) cover = G.pt < WIPE_IN ? ease_in_out(G.pt / WIPE_IN) : 1.0f;
    else if (G.wipe_out < WIPE_OUT) cover = 1.0f + ease_in_out(G.wipe_out / WIPE_OUT);
    else return;
    float sk = 140, w = UI_W + sk + 40;
    // 0..1 slides in from the left, 1..2 slides out to the right
    float x = cover <= 1 ? -w + cover * (w - 20) : (cover - 1) * (w + 20) - 20;
    d2_skew_rect(x - 18, 0, w, UI_H, sk, rgb(41, 182, 236));
    d2_skew_rect(x, 0, w, UI_H, sk, rgb(18, 24, 42));
    if (cover > 0.85f && cover < 1.15f) spot_ui_emblem(x + w * 0.5f + sk * 0.25f, UI_H * 0.45f, 90, G.t);
}

static void draw_inner(void) {
    pause_driver();
    if (wipe_covered()) {
        // the next round is being built and lit under the wipe: draw only the cover
        d2_begin();
        draw_wipe();
        return;
    }
    s_sec_t = gettime();
    gfx_camera(&G.cam);
    world_draw_sky();
    spot_scene_fog();
    world_draw_island();
    sec_mark(0);
    spot_scene_draw_props(G.t);
    sec_mark(1);
    spot_scene_draw_crowd();
    spot_scene_draw_marks();
    sec_mark(2);
    if (test_active() && s_sec[2] > 6.0f) {
        test_log("spot slow crowd frame %.2fms phase=%d t=%.2f lod0=%d lod1=%d lod2=%d", s_sec[2], G.phase, G.pt,
                 spot_lod_count[0], spot_lod_count[1], spot_lod_count[2]);
    }
    world_draw_sea(0);
    sec_mark(3);
    fx_draw();
    sec_mark(5);

    d2_begin();
    if (G.r.rule == R_LIGHTS) {
        spot_ui_dark_mask();
        spot_scene_draw_glows();
    }
    if ((G.phase == PH_REVEAL || G.phase == PH_TIMEUP) && G.found >= 0 && G.m[G.found].vis && G.r.rule != R_TWINS) {
        const Member* fm = &G.m[G.found];
        float a = saturate((G.pt - 0.35f) / 0.5f) * (1 - saturate((G.pt - 2.0f) / 0.4f));
        spot_ui_spotlight(fm->sx, fm->sy, maxf(120, fm->px_h * 1.3f), a);
    }
    draw_world_labels();
    if (G.phase == PH_HUNT || G.phase == PH_COUNT || G.phase == PH_REVEAL)
        spot_ui_reminder(G.phase == PH_COUNT ? saturate(G.pt / 0.3f) : G.phase == PH_REVEAL ? 1 - saturate((G.pt - 1.6f) / 0.4f) : 1);
    spot_ui_shuffle_hint();
    float btn_a = G.phase == PH_HUNT ? 1 : G.phase == PH_COUNT ? saturate(G.pt / 0.4f) : G.phase == PH_REVEAL ? 1 - saturate((G.pt - (fanfare_on() ? 0.2f : 1.8f)) / 0.4f) : 0;
    spot_ui_buttons(btn_a);
    draw_scores();
    spot_ui_bank();
    if (G.phase == PH_COUNT || (G.phase == PH_HUNT && G.hunt_t < 1.0f)) draw_quick_count();
    if (G.phase == PH_CARD) spot_ui_card(G.pt);
    if (G.phase == PH_REVEAL) {
        if (!G.winner_mask) {
            float a = saturate(G.pt / 0.25f) * (1 - saturate((G.pt - 1.8f) / 0.4f));
            float w = 280;
            d2_shadow(UI_W * 0.5f - w * 0.5f, 77, w, 40, 5, 12, rgba(0, 14, 40, (u8)(55 * a)));
            d2_rrect(UI_W * 0.5f - w * 0.5f, 74, w, 40, 5, rgba(255, 255, 255, (u8)(248 * a)));
            text_draw("Nobody found it", UI_W * 0.5f, 94, 21, ALIGN_CENTER, with_alpha(rgb(36, 42, 56), a), NO_OUTLINE);
        }
        if (G.solo && G.winner_mask && G.cleared % 5 == 0 && G.pt > 0.5f) {
            char b[24];
            snprintf(b, sizeof b, "STAGE %d CLEAR", G.cleared);
            hud_banner(b, G.pt - 0.5f, SPOT_PURPLE);
        }
    }
    if (G.phase == PH_TIMEUP) {
        hud_banner("TIME UP", G.pt, rgb(214, 70, 70));
        draw_timeup_note();
    }
    if (G.phase == PH_FINISH) {
        hud_banner("FINISH", G.pt, SPOT_PURPLE);
        if (!G.solo) draw_winner(G.pt - 1.6f);
    }
    if (G.phase != PH_CARD && G.phase != PH_FINISH) spot_ui_cursors();
    if (G.flash > 0) d2_rect(0, 0, UI_W, UI_H, rgba(255, 255, 255, (u8)(255 * saturate(G.flash * 1.4f))));
    draw_wipe();
    sec_mark(4);
    if (G.notice_t > 0) {
        float a = saturate(G.notice_t / 0.3f) * saturate((3.0f - G.notice_t) / 0.2f);
        float w = text_width(G.notice, 17) + 40, x = UI_W * 0.5f - w * 0.5f, y = 66;
        d2_shadow(x, y + 3, w, 30, 4, 10, rgba(0, 14, 40, (u8)(60 * a)));
        d2_rrect(x, y, w, 30, 4, rgba(36, 42, 56, (u8)(235 * a)));
        d2_skew_rect(x - 6, y, 10, 30, 6, with_alpha(rgb(240, 190, 50), a));
        text_draw(G.notice, UI_W * 0.5f, y + 15, 17, ALIGN_CENTER, with_alpha(WHITE, a), NO_OUTLINE);
    }
}

// ---------------------------------------------------------------- lifecycle

static void init(const MatchSetup* s) {
    memset(&G, 0, sizeof G);
    G.setup = *s;
    // four share the rounds between them: at five each would take seventeen to be sure of a winner
    G.goal = s->count > 3 ? 4 : 5;
    G.solo = s->count == 1;
    G.rng.s = s->seed ? s->seed : 1;
    spot_scene_init();
    float bot_skill = 1.0f;
    if (test_active()) bot_skill = clampf((float)atof(test_get("bot_skill", "1")), 0, 2);
    for (int p = 0; p < s->count; p++) {
        Player* pl = &G.pl[p];
        pl->human = s->human[p];
        pl->pad = s->pad[p];
        pl->bot = pl->human && test_active();
        pl->fuzz = pl->bot && test_get_int("fuzz", 0);
        // cpus get a touch of personality around their skill, dealt by the match and not by the seat
        Rng lot = {(s->seed ^ 0x9e3779b9u) * 2654435761u + 40503u * (u32)(p + 1)};
        for (int k = 0; k < 4; k++) rng_u32(&lot);
        pl->skill = pl->human ? bot_skill : clampf(s->cpu_skill + rng_range(&lot, -0.12f, 0.12f), 0, 2);
        pl->ai.rng.s = (s->seed + 977u * (p + 1)) | 1;
        pl->ai.style = pl->human ? STYLE_NEUTRAL : 1 + (int)((p + s->seed) % 3);
        pl->x = pl->ai.x = UI_W * (0.3f + 0.13f * p);
        pl->y = pl->ai.y = UI_H * 0.7f;
        pl->pop_t = -1;
        if (pl->bot) {
            sim_connect(pl->pad, true);
            sim_point(pl->pad, pl->x, pl->y);
        }
    }
    G.level = 1;
    if (test_active() && G.solo) {
        G.level = clampi(test_get_int("stage", test_get_int("level", 1)), 1, 60);
        G.cleared = G.level - 1;
        for (int l = 1; l < G.level && l <= LADDER_N; l++) G.seen_rule[LADDER[l - 1].rule] = true;
    }
    G.bank = BANK_START;
    G.tempo = 1;
    G.last_rule = -1;
    if (test_active()) {
        const char* list = test_get("rules", "");
        while (*list && G.forced_n < ARRAY_LEN(G.forced)) {
            const char* e = strchr(list, ',');
            int len = e ? (int)(e - list) : (int)strlen(list);
            RuleId r = parse_rule(list, len);
            if (r < R_NUM) G.forced[G.forced_n++] = r;
            else test_log("spot: unknown rule '%.*s'", len, list);
            if (!e) break;
            list = e + 1;
        }
    }
    if (test_active() && test_get_int("fuzz", 0) && !G.forced_n) {
        for (int r = 0; r < R_NUM; r++) G.forced[G.forced_n++] = r;
    }
    G.fuzz = test_active() && test_get_int("fuzz", 0);
    G.first_round = true;
    G.r.venue = V_NUM;
    G.lit_tod = -1;
    {
        // one look per match: solo plays in clear daylight; versus varies it between matches
        static const TimeOfDay days[] = {TIME_DAY, TIME_DAY, TIME_DAY, TIME_GOLDEN, TIME_GOLDEN, TIME_MORNING};
        G.daylight = G.solo ? TIME_DAY : days[rng_int(&G.rng, ARRAY_LEN(days))];
    }
    G.wipe_out = WIPE_OUT;
    start_round();
}

static void results(MatchResult* out) {
    snprintf(out->stat_name, sizeof out->stat_name, "%s", G.solo ? "Stages" : "Points");
    for (int p = 0; p < G.setup.count; p++) {
        out->score[p] = G.solo ? G.cleared : G.pl[p].points;
        if (G.solo) snprintf(out->label[p], sizeof out->label[p], G.cleared <= LADDER_N ? "%d of %d stages" : "%d stages", G.cleared, LADDER_N);
        else snprintf(out->label[p], sizeof out->label[p], "%d %s", G.pl[p].points, G.pl[p].points == 1 ? "pt" : "pts");
    }
    out->record_score = G.solo && G.setup.human[0] && G.pl[0].auto_time < 3.0f ? G.cleared : -1;
}

static void shutdown(void) {
    world_life_clear(v3(0, 0, 0), 0);
    spot_scene_free();
    audio_ambience(AMB_NONE, false);
    music_set_tempo(1.0f);
}

static void icon(float cx, float cy, float size, float t) { spot_ui_emblem(cx, cy, size, t); }

static void format_score(int score, char* out, int out_size) { snprintf(out, out_size, score <= LADDER_N ? "%d of %d" : "%d stages", score, LADDER_N); }

const GameDef game_spot = {
    "spot", "Spot On!", "A new clue every round. Be first to find them in the crowd.",
    {"[PTR] Search the crowd", "[A] Pick", "Wrong picks cost you time", NULL},
    {176, 108, 255, 255}, MUS_SPOT, 1, 4,
    init, update, draw, results, shutdown, icon, format_score,
    .goal = "Be first to spot the right Peb. Five points win, or four with four players.",
    .goal_solo = "Twenty crowds against one clock. Every find wins back some time.",
};
