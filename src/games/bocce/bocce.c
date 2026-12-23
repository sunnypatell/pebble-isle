// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// beach bocce: a game of bocce on the sand at golden hour. point to place the
// target ring, hold A and release on the mark (or swing the remote underarm with B), choose a
// low roll, a high lob or a hard drive, add curl. closest to the jack scores; solo, a ladder of
// fifteen trick shots
#include "bocce.h"

#include "../../core/app.h"
#include "../../core/audio.h"
#include "../../core/draw2d.h"
#include "../../core/fx.h"
#include "../../core/hud.h"
#include "../../core/input.h"
#include "../../core/mem.h"
#include "../../core/test.h"
#include "../../core/world.h"
#include "../../core/world_life.h"

#include <stdio.h>

// ---------------------------------------------------------------- tuning

#define POWER_SLOPE   0.6f      // fractional speed error per meter unit off the mark
#define SWING_FULL    2.6f      // excess g at the bottom of a full underarm swing
#define WALK_TIME     0.25f     // the last steps up to the line
#define WALK_AGAIN    0.15f     // nobody new steps up
#define WALK_OPEN     1.0f      // an end's first throw, under its banner
#define LOOK_TIME     0.36f
#define SLOW_TIME     0.55f     // slow motion: just before a strike that can turn the end, and just after
#define PACE_HEAD     1.2f      // the sand runs a touch quicker than life
#define PACE_RUN      1.95f     // and quicker still on the long way up the court
#define ARM_TIME      0.09f     // from letting go of the button to the ball leaving the hand
#define TAP_MIN       0.12f     // a needle let go below this never meant a throw
#define SKIP_GUARD    0.3f
#define MEASURE_TIME  2.3f
#define FINISH_TIME   3.0f

Game G;
const char* const STYLE_NAME[STYLE_COUNT] = {"Roller", "Bomber", "Blocker", "Gambler"};

static TimeOfDay s_prev_time;
static int s_roll_loop = -1;
static u32 s_cpu_prev[MAX_PLAYERS];
static int s_prev_holder;
static float s_slow_hold;
static bool s_slow_used;
static bool s_look_measure;
static float s_look_extra;

// ---- test harness
static bool s_fuzz;
static Rng s_fuzz_rng;
static int s_fuzz_mode[MAX_PLAYERS];
static float s_fuzz_t[MAX_PLAYERS];
static V3 s_fuzz_p[MAX_PLAYERS];
static bool s_bot_offline[MAX_PLAYERS];
static int s_shots_taken;
static u32 s_tris_peak, s_draws_peak;
static float s_prev_time_total;
static int s_prev_phase_seen;
static int s_bad_rest, s_bad_overlap;
static int s_pause_at, s_pause_step, s_pause_n;
static u32 s_upd_frame;
static int s_disc_at, s_disc_len;
static bool s_disc_auto_seen;
static int s_play_frames;
static int s_throws_total, s_slowmo_n, s_tapes_n, s_kisses_n, s_swings;
static float s_frames_per_throw;

// ---------------------------------------------------------------- helpers

static bool bad_f(float f) {
    union { float f; u32 u; } v = {f};
    return (v.u & 0x7f800000u) == 0x7f800000u;
}
static bool bad_v(V3 v) { return bad_f(v.x) || bad_f(v.y) || bad_f(v.z); }
float pan_x(V3 local) { return clampf(-local.x / 3.0f, -1, 1) * 0.6f; }

void game_say(const char* m) {
    snprintf(G.msg, sizeof G.msg, "%s", m);
    G.msg_t = 0;
}

float meter_mark(float v) { return 0.24f + 0.66f * sqrtf(saturate(v / 13.0f)); }

V3 thrower_spot(float aim_x) { return v3(clampf(aim_x * 0.4f, -1.1f, 1.1f), 0, -0.42f); }

void plan_power(Player* P) {
    V3 rel = shot_release(P->shot, P->at, P->yaw);
    float d = v3_dist_xz(rel, P->aim);
    if (P->shot == SHOT_DRIVE) d = minf(d + DRIVE_OVER, shot_max_dist(SHOT_DRIVE) - 0.2f);
    G.plan_v = shot_speed_for(P->shot, d);
    G.mark = meter_mark(G.plan_v);
}

int holder_of(const Phys* P, int* pts, float* margin) {
    float best[MAX_PLAYERS];
    for (int i = 0; i < MAX_PLAYERS; i++) best[i] = 99;
    if (pts) *pts = 0;
    if (margin) *margin = 0;
    const Ball* j = &P->ball[0];
    if (!j->live || j->out) return -1;
    for (int i = 1; i < P->nball; i++) {
        const Ball* b = &P->ball[i];
        if (!b->live || b->out || b->owner < 0) continue;
        best[b->owner & 3] = minf(best[b->owner & 3], ball_dist(P, i));
    }
    int h = -1;
    for (int i = 0; i < MAX_PLAYERS; i++)
        if (best[i] < 99 && (h < 0 || best[i] < best[h])) h = i;
    if (h < 0) return -1;
    float second = 99;
    for (int i = 0; i < MAX_PLAYERS; i++)
        if (i != h) second = minf(second, best[i]);
    // a dead heat to the millimetre holds nothing
    if (second - best[h] < 0.001f) return -1;
    int n = 0;
    for (int i = 1; i < P->nball; i++) {
        const Ball* b = &P->ball[i];
        if (b->live && !b->out && b->owner == h && ball_dist(P, i) < second) n++;
    }
    if (pts) *pts = n;
    if (margin) *margin = second - best[h];
    return h;
}

static float best_of(int slot) {
    float best = 99;
    for (int i = 1; i < g_ph.nball; i++) {
        const Ball* b = &g_ph.ball[i];
        if (b->live && !b->out && b->owner == slot) best = minf(best, ball_dist(&g_ph, i));
    }
    return best;
}

// the closest ball of a rival to ball i's owner, for the tape and the readouts
static int rival_best_ball(int owner) {
    int bi = -1;
    float bd = 99;
    for (int i = 1; i < g_ph.nball; i++) {
        const Ball* b = &g_ph.ball[i];
        if (!b->live || b->out || b->owner < 0 || b->owner == owner) continue;
        float d = ball_dist(&g_ph, i);
        if (d < bd) bd = d, bi = i;
    }
    return bi;
}

static int own_best_ball(int owner) {
    int bi = -1;
    float bd = 99;
    for (int i = 1; i < g_ph.nball; i++) {
        const Ball* b = &g_ph.ball[i];
        if (!b->live || b->out || b->owner != owner) continue;
        float d = ball_dist(&g_ph, i);
        if (d < bd) bd = d, bi = i;
    }
    return bi;
}

// ---------------------------------------------------------------- turns

static void reset_throw_state(Player* P) {
    P->charging = P->swinging = false;
    P->needle = 0;
    P->hold_t = 0;
    P->swing_peak = 0;
    P->set_t = 0;
}

static void start_turn(int slot) {
    bool ready = slot == G.next_up, again = slot == G.turn;
    G.turn = slot;
    G.next_up = -1;
    Player* P = cur();
    reset_throw_state(P);
    s_cpu_prev[slot] = 0;
    if (G.jack_turn) {
        P->shot = SHOT_ROLL;
        P->aim = v3(0, 0, 9.0f);
    } else {
        const Ball* j = &g_ph.ball[0];
        P->aim = v3(j->p.x, 0, j->p.z - 0.05f);
        if (P->shot == SHOT_DRIVE) P->shot = SHOT_ROLL;
    }
    P->curl = 0;
    // the jack wants the whole court; a ball wants the head up close
    P->view = G.jack_turn ? VIEW_LINE : VIEW_HEAD;
    G.phase = PH_WALK;
    G.pt = 0;
    // a clean cut to the line, the thrower a few steps short of it
    bool opening = G.jack_turn && G.jack_tries == 0 && !G.ladder && G.end > 0;
    G.walk_t = opening ? WALK_OPEN : again ? WALK_AGAIN : WALK_TIME;
    if (opening) G.banner_t = 0;
    V3 spot = thrower_spot(P->aim.x), off = v3_norm(v3(P->home.x - spot.x, 0, P->home.z - spot.z));
    P->at = v3_add(spot, v3_scale(off, WALK_SPEED * G.walk_t));
    P->yaw = atan2f(-off.x, -off.z);
    P->yaw_goal = atan2f(P->aim.x - spot.x, P->aim.z - spot.z);
    scene_camera_snap();
    // a cpu that knew it was next has been reading the sand since the last ball stopped
    if (!ready) ai_turn_begin(slot);
}

static void end_begin(void) {
    phys_reset();
    if (G.ladder) ladder_setup(G.stage);
    for (int i = 0; i < G.n; i++) G.pl[i].left = G.ladder ? STAGES[G.stage].balls : G.balls_each, G.pl[i].end_pts = 0;
    if (G.deciding && G.end == G.ends - 1) {
        // sudden death: one ball each for those level at the top, the rest look on
        int top = 0;
        for (int i = 0; i < G.n; i++) top = G.pl[i].score > top ? G.pl[i].score : top;
        for (int i = 0; i < G.n; i++) G.pl[i].left = G.pl[i].score == top ? 1 : 0;
    }
    G.jack_turn = !G.ladder || STAGES[G.stage].goal == GOAL_END;
    G.jack_tries = 0;
    G.holder = -1;
    G.hold_pts = 0;
    G.end_void = false;
    G.end_winner = -1;
    G.end_points = 0;
    G.tape_a = G.tape_b = -1;
    G.tape_t = 0;
    s_prev_holder = -1;
    if (G.ladder && STAGES[G.stage].goal == GOAL_END) {
        G.pl[1].left = STAGES[G.stage].balls;
        G.jack_from = 0;
    }
    phys_mark();
}

static void begin_end_flow(void) {
    end_begin();
    if (G.ladder) {
        G.phase = PH_BRIEF;
        G.pt = 0;
        return;
    }
    start_turn(G.jack_from);
}

static void finish_match(void) {
    G.phase = PH_FINISH;
    G.pt = 0;
    music_finish();
    int w = 0;
    for (int i = 1; i < G.n; i++)
        if (G.pl[i].score > G.pl[w].score) w = i;
    if (!G.ladder) {
        for (int i = 0; i < G.n; i++) {
            G.pl[i].mood_anim = G.pl[i].score == G.pl[w].score ? PEB_CELEBRATE : PEB_IDLE;
            G.pl[i].mood_face = G.pl[i].score == G.pl[w].score ? FACE_GRIN : FACE_AUTO;
            G.pl[i].mood_t = FINISH_TIME;
        }
        fx_burst(FX_CONFETTI, cw(v3(G.pl[w].at.x, 1.4f, G.pl[w].at.z)), 40, 2.2f, PLAYER_COLORS[w], 0.05f);
    }
    sfx_play(SFX_APPLAUSE, 0.6f, 1.0f, 0);
    scene_react(LIFE_APPLAUSE);
}

static void tally_done(void) {
    // the match goes on, or it is decided
    if (G.end + 1 < G.ends) {
        G.end++;
        if (G.end == G.ends - 1) {
            // the last end: the music lifts
            music_set_layer(0.7f);
            music_set_tempo(1.05f);
        }
        begin_end_flow();
        return;
    }
    int top = -1, ntop = 0;
    for (int i = 0; i < G.n; i++) {
        if (top < 0 || G.pl[i].score > top) top = G.pl[i].score, ntop = 1;
        else if (G.pl[i].score == top) ntop++;
    }
    if (ntop > 1 && !G.deciding && G.n > 1) {
        G.deciding = true;
        G.end++;
        G.ends++;
        game_say("Tied at the top. One ball each to decide it.");
        begin_end_flow();
        return;
    }
    finish_match();
}

static void score_end(void) {
    int pts = 0;
    float margin = 0;
    const Ball* j = &g_ph.ball[0];
    G.end_void = !j->live || j->out;
    int h = G.end_void ? -1 : holder_of(&g_ph, &pts, &margin);
    G.end_winner = h;
    G.end_points = h >= 0 ? pts : 0;
    if (G.end < 8)
        for (int i = 0; i < G.n; i++) G.hist[i][G.end] = (s8)(i == h ? pts : 0);
    if (h >= 0) {
        G.pl[h].score += pts;
        G.pl[h].end_pts = pts;
        G.jack_from = h;
        G.pl[h].mood_anim = PEB_CHEER;
        G.pl[h].mood_face = FACE_HAPPY;
        G.pl[h].mood_t = 2.0f;
    }
    int lead = -1;
    bool uniq = true;
    for (int i = 0; i < G.n; i++) {
        if (lead < 0 || G.pl[i].score > G.pl[lead].score) lead = i, uniq = true;
        else if (G.pl[i].score == G.pl[lead].score) uniq = false;
    }
    if (uniq && lead != G.leader) {
        if (G.leader >= 0) G.lead_changes++;
        G.leader = lead;
    }
    test_log("bocce end %d: winner=%d points=%d margin=%.3f void=%d scores=%d,%d,%d,%d", G.end + 1, h, G.end_points, margin, G.end_void,
             G.pl[0].score, G.pl[1].score, G.pl[2].score, G.pl[3].score);
}

static void stage_result(bool ok);

static void to_tally(void) {
    if (G.ladder) {
        // the ladder's last stage is one end against a hard cpu
        stage_result(G.end_winner == 0);
        return;
    }
    G.phase = PH_TALLY;
    G.pt = 0;
    sfx_play(G.end_points >= 2 ? SFX_APPLAUSE : SFX_CHEER, 0.55f, 1.0f, 0);
    scene_react(G.end_points >= 2 ? LIFE_APPLAUSE : LIFE_CHEER);
}

static void end_of_end(void) {
    if (G.ladder && STAGES[G.stage].goal != GOAL_END) return;
    score_end();
    // two rivals within a few centimetres: out comes the tape before the slate
    int a = G.end_winner >= 0 ? own_best_ball(G.end_winner) : -1;
    int b = G.end_winner >= 0 ? rival_best_ball(G.end_winner) : -1;
    if (a > 0 && b > 0 && fabsf(ball_dist(&g_ph, b) - ball_dist(&g_ph, a)) < 0.04f) {
        G.tape_a = a;
        G.tape_b = b;
        G.tape_t = 0;
        G.phase = PH_MEASURE;
        G.pt = 0;
        s_tapes_n++;
        sfx_play(SFX_TAPE, 0.55f, 1.0f, 0);
        return;
    }
    to_tally();
}

static void void_end(const char* why) {
    game_say(why);
    G.end_void = true;
    G.end_winner = -1;
    G.end_points = 0;
    if (G.end < 8)
        for (int i = 0; i < G.n; i++) G.hist[i][G.end] = 0;
    to_tally();
}

static int next_thrower(void) {
    int h = holder_of(&g_ph, NULL, NULL);
    int pick = -1;
    float worst = -1;
    // whoever is not holding throws: no ball in play first, then the farthest, in turn order
    for (int k = 0; k < G.n; k++) {
        int i = (G.jack_from + k) % G.n;
        if (i == h || G.pl[i].left <= 0) continue;
        float d = best_of(i);
        if (d > worst + 1e-4f) worst = d, pick = i;
    }
    if (pick >= 0) return pick;
    if (h >= 0 && G.pl[h].left > 0) return h;
    return -1;
}

// lifts dead balls off the sand (they fade out)
static void clear_out_balls(void) {
    for (int i = 1; i < g_ph.nball; i++) {
        Ball* b = &g_ph.ball[i];
        if (b->live && b->out) {
            b->live = false;
            b->state = BS_OFF;
        }
    }
}

static void next_turn(void) {
    if (G.jack_turn) {
        const Ball* j = &g_ph.ball[0];
        bool good = j->live && !j->out && j->p.z >= JACK_MIN_Z && j->p.z <= JACK_MAX_Z && fabsf(j->p.x) <= COURT_HW - 0.15f;
        if (!good) {
            g_ph.ball[0].live = false;
            g_ph.ball[0].state = BS_OFF;
            if (++G.jack_tries >= 2) {
                game_say("Jack placed at nine meters");
                phys_place(-1, 0, 9.0f);
            } else {
                game_say("The jack must stop between the marks. Try again.");
                start_turn(G.turn);
                return;
            }
        }
        G.jack_turn = false;
        phys_mark();
        // whoever set the jack bowls first, unless they sit out a sudden death
        start_turn(G.pl[G.jack_from].left > 0 ? G.jack_from : next_thrower());
        return;
    }
    clear_out_balls();
    if (G.ladder && STAGES[G.stage].goal != GOAL_END) {
        int r = ladder_check(&g_ph, G.pl[0].left <= 0);
        if (r > 0) {
            stage_result(true);
            return;
        }
        if (r < 0 || G.pl[0].left <= 0) {
            stage_result(false);
            return;
        }
        phys_mark();
        start_turn(0);
        return;
    }
    Ball* j = &g_ph.ball[0];
    if (j->live && j->out) {
        // a jack knocked off the court is set back on the rope where it left: the end plays on
        j->out = false;
        j->p.x = clampf(j->p.x, -COURT_HW + 0.06f, COURT_HW - 0.06f);
        j->p.z = clampf(j->p.z, SHORT_Z + 0.4f, LOG_Z - LOG_R - 0.2f);
        for (int k = 0; k < 8; k++) {
            bool clear = true;
            for (int i = 1; i < g_ph.nball; i++) {
                const Ball* b = &g_ph.ball[i];
                if (b->live && v3_dist_xz(b->p, j->p) < b->r + j->r + 0.01f) clear = false;
            }
            if (clear) break;
            j->p.z -= 0.08f;
        }
        j->p.y = court_h(j->p.x, j->p.z) + j->r - SINK;
        j->v = v3(0, 0, 0);
        j->state = BS_REST;
        G.next_up = -1;
        game_say("The jack is put back where it left the court.");
        test_log("bocce jack replaced at (%.2f, %.2f)", j->p.x, j->p.z);
    }
    if (!j->live) {
        void_end("The jack is lost. Nobody scores this round.");
        return;
    }
    int nx = next_thrower();
    if (nx < 0) {
        end_of_end();
        return;
    }
    G.holder = holder_of(&g_ph, &G.hold_pts, NULL);
    phys_mark();
    start_turn(nx);
}

// ---------------------------------------------------------------- the ladder

static void stage_result(bool ok) {
    G.stage_ok = ok;
    G.phase = PH_STAGE;
    G.pt = 0;
    if (ok) {
        G.cleared++;
        sfx_play(SFX_FANFARE, 0.5f, 1.15f, 0);
        scene_react(LIFE_APPLAUSE);
        sfx_play(SFX_APPLAUSE, 0.5f, 1.0f, 0);
        G.pl[0].mood_anim = PEB_CHEER;
        G.pl[0].mood_face = FACE_HAPPY;
    } else {
        sfx_play(SFX_AWW, 0.6f, 1.0f, 0);
        scene_react(LIFE_GASP);
        G.pl[0].mood_anim = PEB_SAD;
        G.pl[0].mood_face = FACE_SAD;
    }
    G.pl[0].mood_t = 2.0f;
    test_log("bocce ladder: stage %d %s %s", G.stage + 1, STAGES[G.stage].name, ok ? "cleared" : "missed");
}

static void stage_next(void) {
    if (G.stage_ok && G.stage + 1 < N_STAGES && !test_get_int("ladder_one", 0)) {
        G.stage++;
        int prev_n = G.n;
        G.n = STAGES[G.stage].goal == GOAL_END ? 2 : 1;
        if (G.n != prev_n) G.set.count = G.n;
        begin_end_flow();
        return;
    }
    finish_match();
}

// ---------------------------------------------------------------- the throw

static void release(Player* P, float m, float twist) {
    float err = m - G.mark;
    G.last_m = m;
    G.last_perfect = fabsf(err) <= PERFECT_WIN;
    // a lob is the hardest to weigh: it pays twice for a late or early release
    float slope = P->shot == SHOT_LOB ? POWER_SLOPE * 1.8f : POWER_SLOPE;
    float v = G.last_perfect ? G.plan_v : G.plan_v * maxf(0.2f, 1 + slope * err);
    // a mistimed release also pulls the line: barely on a gentle roll, badly on a drive
    float yaw = P->yaw + (G.last_perfect ? 0 : err * (P->shot == SHOT_DRIVE ? 0.5f : P->shot == SHOT_LOB ? 0.18f : 0.06f));
    V3 rel = shot_release(P->shot, P->at, P->yaw);
    V3 vel = shot_velocity(P->shot, yaw, v);
    float spin = P->curl * CURL_SPIN + twist;
    phys_mark();
    // the arm needs a moment to come through: the ball leaves the hand at the bottom of the swing
    G.arm_t = ARM_TIME;
    G.rel = rel;
    G.vel = vel;
    G.launch_spin = spin;
    G.thrown = -1;
    if (!G.jack_turn) P->left--;
    P->throws++;
    if (P->shot == SHOT_DRIVE) P->drives++;
    s_throws_total++;
    if (G.last_perfect) {
        P->perfects++;
        G.perfect_t = 0;
        sfx_play(SFX_SPARKLE, 0.35f, 1.2f, pan_x(rel));
    }
    sfx_play(SFX_THROW, 0.3f + 0.3f * saturate(v / 9), P->shot == SHOT_DRIVE ? 0.95f : 0.8f, pan_x(rel));
    if (P->human && !P->autop) input_rumble(P->pad, 6);
    P->follow = 1;
    scene_camera_snap();
    G.phase = PH_ROLL;
    G.pt = 0;
    G.skipped = G.ff = false;
    G.slow = 1;
    G.slow_acc = 0;
    s_slow_hold = 0;
    s_slow_used = false;
    s_prev_holder = holder_of(&g_ph, NULL, NULL);
    test_log("bocce throw slot %d %s shot=%d curl=%d aim=(%.2f,%.2f) mark=%.3f m=%.3f%s v=%.2f/%.2f twist=%.2f", G.turn, G.jack_turn ? "jack" : "ball",
             P->shot, P->curl, P->aim.x, P->aim.z, G.mark, m, G.last_perfect ? " PERFECT" : "", v, G.plan_v, twist);
}

static void set_view(Player* P, int view) {
    P->view = view;
    aim_view_of(P, view, &g_vaim);
}

static void aim_input(Player* P, const Pad* pad) {
    if (G.pt < AIM_SETTLE) return;
    if (!P->charging && !P->swinging) {
        V3 hit;
        if (pad->ptr_valid && pick_court(&g_vaim, pad->px, pad->py, &hit)) {
            hit.x = clampf(hit.x, -COURT_HW - 0.4f, COURT_HW + 0.4f);
            hit.z = clampf(hit.z, 1.6f, LOG_Z + 0.3f);
            P->aim = hit;
        }
        if (!G.jack_turn && (pad->down & (BTN_UP | BTN_DOWN))) {
            int s = clampi(P->shot + ((pad->down & BTN_UP) ? 1 : -1), 0, SHOT_COUNT - 1);
            if (s != P->shot) sfx_play(SFX_UI_TOGGLE, 0.4f, 0.95f + 0.1f * s, 0);
            P->shot = s;
        }
        if (pad->down & (BTN_LEFT | BTN_RIGHT)) {
            int c = clampi(P->curl + ((pad->down & BTN_RIGHT) ? 1 : -1), -2, 2);
            if (c != P->curl) sfx_play(SFX_UI_MOVE, 0.35f, 1.0f + c * 0.06f, c * 0.3f);
            P->curl = c;
        }
        if (pad->down & BTN_1) {
            set_view(P, P->view ^ 1);
            sfx_play(SFX_UI_WHOOSH, 0.3f, 1.1f, 0);
        }
    }
    // stand square to the line of the throw
    V3 spot = thrower_spot(P->aim.x);
    P->at.x = approach(P->at.x, spot.x, 6.0f);
    P->at.z = spot.z;
    P->yaw_goal = atan2f(P->aim.x - P->at.x, P->aim.z - P->at.z);
    P->yaw = approach_angle(P->yaw, P->yaw_goal, 10.0f);
    plan_power(P);
    if (!pad->connected) {
        // a remote that drops out mid-swing has not let go of the ball
        reset_throw_state(P);
        return;
    }
    bool a = (pad->held & BTN_A) != 0, b = (pad->held & BTN_B) != 0;
    // A: hold to run the needle up and back, release on the mark
    if (!P->swinging && !P->charging && (pad->down & BTN_A)) {
        P->charging = true;
        P->needle = 0;
        P->needle_dir = 1;
        P->hold_t = 0;
        sfx_play(SFX_UI_SLIDE, 0.25f, 0.8f, 0);
    }
    if (P->charging) {
        P->hold_t += DT;
        P->needle += P->needle_dir * NEEDLE_RATE * DT;
        if (P->needle >= 1) {
            P->needle = 2 - P->needle;
            P->needle_dir = -1;
        }
        if (P->needle <= 0 && P->needle_dir < 0) {
            // ran all the way back down: the throw is called off
            P->charging = false;
            P->needle = 0;
            sfx_play(SFX_UI_BACK, 0.35f, 1, 0);
        } else if (!a) {
            P->charging = false;
            // judged where the picture had it, not where it got to while the picture was on its way
            P->needle -= P->needle_dir * NEEDLE_RATE * input_lag();
            if (P->needle > 1) P->needle = 2 - P->needle;
            if (P->needle < TAP_MIN) {
                // a tap, or let go at the very bottom: call it off instead of dribbling the ball away
                P->needle = 0;
                sfx_play(SFX_UI_BACK, 0.35f, 1, 0);
                return;
            }
            release(P, P->needle, 0);
            return;
        }
    }
    // B: the physical underarm swing on a real remote (power from the swing, curl from the twist)
    if (!P->charging && !P->swinging && (pad->down & BTN_B)) {
        P->swinging = true;
        P->swing_peak = 0;
        P->swing_t = 0;
        P->swing_roll0 = pad->roll;
    }
    if (P->swinging) {
        P->swing_t += DT;
        float g = sqrtf(pad->gx * pad->gx + pad->gy * pad->gy + pad->gz * pad->gz) - 1;
        // the forward swing's peak, held briefly so a release just past the bottom still counts
        P->swing_peak = maxf(P->swing_peak * expf(-1.5f * DT), g);
        float raw = clampf(P->swing_peak / SWING_FULL, 0, 1), e = raw - G.mark;
        // a little magnetism near the mark keeps a physical swing as repeatable as a timed press
        e *= 0.5f + 0.5f * smoothstep(0.08f, 0.2f, fabsf(e));
        P->needle = P->swing_peak > 0.05f ? clampf(G.mark + e, 0, 1) : 0;
        P->twist = clampf((pad->roll - P->swing_roll0) / 0.7f, -1, 1);
        if (fabsf(P->twist) < 0.12f) P->twist = 0;
        if (!b || P->swing_t > 5.0f) {
            P->swinging = false;
            if (b || P->swing_peak < 0.25f) P->needle = 0;
            else release(P, P->needle, P->twist * 2 * CURL_SPIN);
        }
    }
}

// a human whose remote drops out is covered by the cpu brain until it reconnects
static void watch_remote(int i) {
    Player* P = &G.pl[i];
    if (!P->human) return;
    bool lost = !g_pad[P->pad].connected;
    P->lost_t = lost ? P->lost_t + DT : 0;
    char m[56];
    if (!P->autop && P->lost_t > 0.5f) {
        P->autop = true;
        if (i == G.turn && G.phase == PH_AIM) {
            reset_throw_state(P);
            ai_turn_begin(i);
        }
        snprintf(m, sizeof m, "P%d disconnected. CPU is covering.", i + 1);
        game_say(m);
    } else if (P->autop && !lost) {
        P->autop = false;
        if (i == G.turn && G.phase == PH_AIM) reset_throw_state(P);
        snprintf(m, sizeof m, "P%d reconnected", i + 1);
        game_say(m);
    }
    if (P->autop) P->auto_time += DT;
}

// ---------------------------------------------------------------- the roll

static void handle_events(bool quiet) {
    float loud_clack = 0;
    for (int k = 0; k < g_ph.nev; k++) {
        const Event* e = &g_ph.ev[k];
        float pan = pan_x(e->at);
        switch (e->kind) {
            case EV_LAND: {
                float v = saturate(e->speed / 6.0f);
                if (!quiet) sfx_play(SFX_SAND_THUD, 0.3f + 0.6f * v, 0.92f + 0.12f * v, pan);
                if (e->speed > 1.0f) {
                    V3 w = cw(v3(e->at.x, court_h(e->at.x, e->at.z) + 0.03f, e->at.z));
                    fx_burst(FX_PUFF, w, 3 + (int)(5 * v), 0.4f + 0.6f * v, rgba(226, 206, 168, 150), 0.12f + 0.1f * v);
                    fx_burst(FX_DROP, w, 4 + (int)(8 * v), 0.9f + 1.2f * v, rgb(214, 192, 152), 0.025f);
                }
                if (e->speed > 3.0f) G.shake = maxf(G.shake, 0.25f * v);
                break;
            }
            case EV_CLACK: {
                float v = saturate(e->speed / 5.0f);
                bool jack = e->a == 0 || e->b == 0;
                if (e->speed > loud_clack) loud_clack = e->speed;
                if (!quiet || e->speed > 1.5f) sfx_play(SFX_CLACK, 0.3f + 0.7f * v, jack ? 1.4f : 0.92f + 0.1f * v, pan);
                if (e->speed > 1.2f) {
                    fx_burst(FX_SPARK, cw(e->at), 4, 0.6f, rgba(255, 246, 220, 200), 0.03f);
                    G.shake = maxf(G.shake, 0.35f * v);
                    if (cur()->human && !cur()->autop) input_rumble(cur()->pad, 4);
                }
                if (e->a == G.thrown || e->b == G.thrown) cur()->kisses++;
                break;
            }
            case EV_LOG:
                if (!quiet) sfx_play(SFX_THUNK, 0.5f * saturate(e->speed / 3), 0.85f, pan);
                break;
            case EV_OUT:
                if (e->a == G.thrown || e->a == 0) game_say(e->a == 0 ? "The jack is out" : "Out of the court");
                break;
            default: break;
        }
    }
    // hit-pause on a big strike
    if (loud_clack > 2.6f && !G.ff) G.freeze = 4;
}

// slow motion when a kiss is about to happen near the jack or a ball creeps onto it
static float slow_target(void) {
    if (G.ff || G.thrown < 0) return 1;
    const Ball* b = &g_ph.ball[G.thrown];
    const Ball* j = &g_ph.ball[0];
    if (!b->live || b->state != BS_ROLL || G.jack_turn || !j->live) return 1;
    float sp = sqrtf(b->v.x * b->v.x + b->v.z * b->v.z);
    int hb = s_prev_holder >= 0 ? own_best_ball(s_prev_holder) : -1;
    for (int k = 0; k < 2; k++) {
        int i = k ? hb : 0;
        if (i < 0 || i == G.thrown) continue;
        const Ball* o = &g_ph.ball[i];
        if (!o->live || o->state != BS_REST || (i && v3_dist_xz(o->p, j->p) > 0.35f)) continue;
        float dx = o->p.x - b->p.x, dz = o->p.z - b->p.z;
        float along = (dx * b->v.x + dz * b->v.z) / maxf(sp, 1e-3f);
        if (along <= 0) continue;
        float perp2 = dx * dx + dz * dz - along * along, rr = o->r + b->r;
        if (perp2 > rr * rr) continue;
        float t = (along - sqrtf(maxf(rr * rr - perp2, 0))) / maxf(sp, 1e-3f);
        if (t < 0.13f && sp > 1.4f) return 0.3f;
    }
    if (sp < 1.4f && b->state == BS_ROLL) {
        float stop = sp * sp / (2 * 1.25f);
        V3 rest = v3_add(b->p, v3_scale(v3_norm(v3(b->v.x, 0, b->v.z)), stop));
        // only when it would take the point
        float rival = 99;
        for (int i = 1; i < g_ph.nball; i++) {
            const Ball* o = &g_ph.ball[i];
            if (i != G.thrown && o->live && !o->out && o->owner >= 0 && o->owner != G.turn) rival = minf(rival, ball_dist(&g_ph, i));
        }
        float dr = v3_dist_xz(rest, j->p) - b->r - j->r;
        // a knife-edge for the point
        if (dr < 0.08f && fabsf(dr - rival) < 0.03f && v3_dist_xz(b->p, j->p) < 0.9f) return 0.4f;
    }
    return 1;
}

// nothing still moving can change who holds the point: what dies short of the head or runs away from
// it finishes while everyone is already looking
static bool decided(void) {
    if (phys_settled()) return true;
    const Ball* j = &g_ph.ball[0];
    if (G.jack_turn || G.thrown < 0 || j->state != BS_REST) return false;
    float held = 99;
    for (int i = 1; i < g_ph.nball; i++)
        if (g_ph.ball[i].live && !g_ph.ball[i].out && g_ph.ball[i].state == BS_REST) held = minf(held, ball_dist(&g_ph, i));
    float far = maxf(1.0f, held + 0.2f);
    for (int i = 1; i < g_ph.nball; i++) {
        const Ball* b = &g_ph.ball[i];
        if (!b->live || b->state == BS_REST) continue;
        if (b->state == BS_FLY) return false;
        float dx = b->p.x - j->p.x, dz = b->p.z - j->p.z, d = sqrtf(dx * dx + dz * dz);
        // how much farther it runs even on the slickest sand
        if (dx * b->v.x + dz * b->v.z < 0) d -= 0.56f * (b->v.x * b->v.x + b->v.z * b->v.z);
        if (d < far) return false;
        // off the driftwood a ball comes back a little way
        if (b->v.z > 0 && LOG_Z - 0.08f * b->v.z * b->v.z - j->p.z < far) return false;
    }
    return true;
}

static void after_rest(void) {
    Player* P = cur();
    G.phase = PH_LOOK;
    G.pt = 0;
    s_look_measure = false;
    s_look_extra = 0;
    const Ball* b = &g_ph.ball[G.thrown];
    float sp = sqrtf(b->v.x * b->v.x + b->v.z * b->v.z);
    // a throw that ran away leaves the picture to the balls that count
    G.look_head = !G.jack_turn && sp > 1.0f;
    G.next_up = G.jack_turn || (G.ladder && STAGES[G.stage].goal != GOAL_END) ? -1 : next_thrower();
    if (G.next_up >= 0) ai_turn_begin(G.next_up);
    // how true the release was to the plan, for comparing the two control schemes
    if (P->human) test_log("bocce accuracy slot %d %s release_err=%.4f", G.turn, P->bot && ai_swing_mode(G.turn) ? "swing" : "meter", G.last_m - G.mark);
    if (G.jack_turn || G.thrown < 0) return;
    int pts = 0;
    float margin = 0;
    int h = holder_of(&g_ph, &pts, &margin);
    // the point changing hands mid-end is where bocce's drama lives
    if (h >= 0 && s_prev_holder >= 0 && h != s_prev_holder) s_swings++;
    G.holder = h;
    G.hold_pts = pts;
    float d = b->live && !b->out ? ball_dist(&g_ph, G.thrown) : 99;
    bool took = h == G.turn && s_prev_holder != G.turn;
    if (took || d < 0.12f) s_look_extra = 0.15f;
    // the last ball of an end is cheered with the slate
    bool last = !G.ladder && G.next_up < 0;
    if (took || d < 0.12f) {
        P->mood_anim = PEB_CHEER;
        P->mood_face = FACE_HAPPY;
        P->mood_t = 1.5f;
    } else if (b->out || d > 1.3f) {
        P->mood_anim = PEB_SAD;
        P->mood_face = FACE_SAD;
        P->mood_t = 1.4f;
    }
    if (G.ladder) {
        if (d < 0.08f) {
            sfx_play(SFX_APPLAUSE, 0.45f, 1.05f, 0);
            scene_react(LIFE_APPLAUSE);
        }
        return;
    }
    // the crowd: applause for a ball on the jack, a gasp for a knife-edge or a big knock
    if (d < 0.05f || (took && b->hits > 0)) {
        if (!last) {
            sfx_play(SFX_APPLAUSE, 0.5f, 1.0f, 0);
            scene_react(LIFE_APPLAUSE);
        }
        s_look_extra = 0.4f;
    } else if (h >= 0 && margin < 0.03f) {
        sfx_play(SFX_GASP, 0.55f, 1.0f, 0);
        scene_react(LIFE_GASP);
        s_look_extra = 0.45f;
    } else if (took && !last) {
        sfx_play(SFX_CHEER, 0.35f, 1.1f, 0);
        scene_react(LIFE_CHEER);
    }
    // a knife-edge for the point: the tape comes out right away
    int a = h >= 0 ? own_best_ball(h) : -1, r = h >= 0 ? rival_best_ball(h) : -1;
    if (a > 0 && r > 0 && (a == G.thrown || r == G.thrown) && margin < 0.025f) {
        G.tape_a = a;
        G.tape_b = r;
        G.tape_t = 0;
        s_look_measure = true;
        s_tapes_n++;
        sfx_play(SFX_TAPE, 0.55f, 1.0f, 0);
    }
}

// any human at the table can hurry things along
static bool hurried(void) {
    for (int i = 0; i < G.n; i++) {
        const Player* Q = &G.pl[i];
        if (Q->human && !Q->autop && !Q->bot && (g_pad[Q->pad].down & BTN_A)) return true;
    }
    return false;
}

// a throw covers the empty court quickly and gets its weight back at the head, or once it has met a ball
static float roll_pace(void) {
    const Ball* b = &g_ph.ball[G.thrown];
    if (G.jack_turn) return PACE_RUN;
    if (b->hits) return PACE_HEAD;
    float v = sqrtf(b->v.x * b->v.x + b->v.z * b->v.z);
    return lerpf(PACE_HEAD, cur()->shot == SHOT_ROLL ? PACE_RUN : 1.45f, smoothstep(1.2f, 4.0f, v));
}

// what no longer matters finishes behind the picture
static void run_on(void) {
    phys_step_sub(phys_settled() ? SUB : G.look_head ? SUB * 2 : SUB + 2);
    handle_events(false);
}

static void roll_update(void) {
    bool skip_ok = G.pt > SKIP_GUARD && !G.skipped;
    bool skip = skip_ok && hurried();
    if (skip_ok && cur()->bot && test_get_int("skip", 0) && G.pt > 1.0f) skip = true;
    if (skip) {
        G.skipped = G.ff = true;
        sfx_play(SFX_UI_WHOOSH, 0.35f, 1.2f, 0);
    }
    if (G.freeze > 0) {
        G.freeze--;
        return;
    }
    if (G.arm_t > 0) {
        G.arm_t -= DT;
        if (G.arm_t > 0) return;
        G.thrown = phys_spawn(G.jack_turn ? -1 : G.turn, G.rel, G.vel, G.launch_spin);
    }
    if (G.ff) {
        // a skip runs the rest of the throw in a few frames; the camera rushes after it
        for (int f = 0; f < 24 && !phys_settled(); f++) {
            phys_step();
            handle_events(true);
        }
    } else {
        // one slow-motion moment per throw at most, so it stays special
        float st = s_slow_used ? 1 : slow_target();
        if (st < 1 && s_slow_hold <= 0) {
            s_slowmo_n++;
            s_slow_used = true;
            s_slow_hold = SLOW_TIME;
        }
        s_slow_hold -= DT;
        float want = s_slow_hold > 0 ? minf(st, 0.35f) : 1;
        G.slow = approach(G.slow, want, want < G.slow ? 16.0f : 7.0f);
        G.slow_acc += SUB * roll_pace() * G.slow;
        int n = (int)G.slow_acc;
        G.slow_acc -= n;
        phys_step_sub(n);
        handle_events(false);
    }
    // the crowd leans in as a ball dies near the jack
    if (!G.jack_turn && G.thrown > 0 && g_ph.ball[0].live) {
        const Ball* b = &g_ph.ball[G.thrown];
        float sp = sqrtf(b->v.x * b->v.x + b->v.z * b->v.z);
        if (b->live && v3_dist_xz(b->p, g_ph.ball[0].p) < 1.5f && sp < 2.5f) scene_lean(1);
    }
    if (G.pt > 15.0f) phys_force_settle();
    if (G.pt > 0.4f && decided()) after_rest();
}

static void update_audio(void) {
    float sp = 0;
    for (int i = 0; i < g_ph.nball; i++) {
        const Ball* b = &g_ph.ball[i];
        if (b->live && b->state == BS_ROLL) sp = maxf(sp, sqrtf(b->v.x * b->v.x + b->v.z * b->v.z));
    }
    // the hiss of a ball rolling through sand
    float vol = 0.16f * smoothstep(0.05f, 2.5f, sp) * (G.ff ? 0.3f : 1);
    if (s_roll_loop < 0 && vol > 0.01f) s_roll_loop = sfx_loop(SFX_SAND_ROLL, 0, 1);
    if (s_roll_loop >= 0) sfx_loop_set(s_roll_loop, vol * 1.6f, (0.85f + 0.3f * saturate(sp / 4)) * lerpf(0.75f, 1.0f, G.slow), 0);
}

// ---------------------------------------------------------------- bots and fuzz

static void fuzz_input(int i, AiPad* o) {
    Rng* r = &s_fuzz_rng;
    s_fuzz_t[i] -= DT;
    if (s_fuzz_t[i] <= 0) {
        if (s_fuzz_mode[i] == 4) {
            sim_connect(G.pl[i].pad, true);
            s_bot_offline[i] = false;
        }
        s_fuzz_mode[i] = rng_int(r, 12) == 0 ? 4 : rng_int(r, 4);
        s_fuzz_t[i] = rng_range(r, 0.4f, 2.0f);
        s_fuzz_p[i] = v3(o->px, 0, o->py);
        if (s_fuzz_mode[i] == 4) {
            sim_hold(G.pl[i].pad, 0);
            sim_connect(G.pl[i].pad, false);
            s_bot_offline[i] = true;
        }
    }
    switch (s_fuzz_mode[i]) {
        case 1:
            if (rng_f(r) < 0.2f) s_fuzz_p[i] = v3(rng_range(r, -120, UI_W + 120), 0, rng_range(r, -120, UI_H + 120));
            o->px = s_fuzz_p[i].x;
            o->py = s_fuzz_p[i].z;
            break;
        case 2: {
            static const u32 B[] = {BTN_A, BTN_B, BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT, BTN_1, BTN_A | BTN_B};
            o->held = rng_f(r) < 0.5f ? B[rng_int(r, ARRAY_LEN(B))] : 0;
            break;
        }
        case 3:
            o->px = (s_play_frames & 1) ? -50 : UI_W + 50;
            o->py = rng_range(r, 0, UI_H);
            break;
        default: break;
    }
}

static void drive_bots(void) {
    for (int i = 0; i < G.n; i++) {
        Player* P = &G.pl[i];
        // a dropped remote's slot is played through the virtual pad in aim_update instead
        if (!P->bot || P->autop) continue;
        AiPad o;
        ai_update(i, &o);
        if (s_fuzz) fuzz_input(i, &o);
        if (i == 0 && s_pause_step == 1) {
            // pause mid-aim: the next input poll sees + go down and the runner freezes the match
            o.held |= BTN_PLUS;
            s_pause_step = 2;
            s_pause_n = 0;
        }
        if (s_bot_offline[i]) continue;
        sim_point(P->pad, o.px, o.py);
        sim_hold(P->pad, o.held);
    }
}

// the swing's motion for a bot: a remote cannot be swung in the emulator, so the bot's own pad
// copy carries a synthetic accelerometer trace through the same decoder
static void bot_swing_pad(int i, Pad* p) {
    Player* P = &G.pl[i];
    if (!P->swinging) return;
    float want = clampf(G.mark + ai_swing_err(i), 0, 1) * SWING_FULL;
    float t = P->swing_t;
    // backswing, then the forward arc peaks at the bottom about 0.45 s in
    float g = t < 0.25f ? 0.3f * sinf(t / 0.25f * PI_F) : want * smoothstep(0.25f, 0.45f, t) * (1 - smoothstep(0.5f, 0.7f, t));
    p->gx = 0;
    p->gy = 0;
    p->gz = 1 + g;
    p->roll = P->swing_roll0 + ai_swing_twist(i) * 0.7f * smoothstep(0.2f, 0.36f, t);
}

// ---------------------------------------------------------------- update

static void test_hooks(void);

// a cpu plans while the others are still looking at the last ball or walking up
static void think_ahead(int slot) {
    if (slot >= 0 && phys_settled() && (!G.pl[slot].human || G.pl[slot].autop || G.pl[slot].bot)) ai_think(slot);
}

static void aim_update(void) {
    Player* P = cur();
    bool use_pad = P->human && !P->autop;
    Pad pad;
    if (!use_pad) {
        // a cpu (or a cpu covering a dropped remote) aims through the same code with a virtual pad
        AiPad o;
        ai_update(G.turn, &o);
        memset(&pad, 0, sizeof pad);
        pad.connected = true;
        pad.ptr_valid = o.valid;
        pad.px = o.px;
        pad.py = o.py;
        pad.held = o.held;
        pad.down = o.held & ~s_cpu_prev[G.turn];
        s_cpu_prev[G.turn] = o.held;
        pad.gz = 1;
        aim_input(P, &pad);
        return;
    }
    pad = g_pad[P->pad];
    if (P->bot && ai_swing_mode(G.turn)) bot_swing_pad(G.turn, &pad);
    aim_input(P, &pad);
}

static bool update(void) {
    s_upd_frame = gfx_frame_count();
    // a pause calls off a throw that was being wound up
    if (match_resumed() && G.phase == PH_AIM && cur()->human && !cur()->bot && !cur()->autop) reset_throw_state(cur());
    G.pt += DT;
    G.time += DT;
    G.frames++;
    G.perfect_t += DT;
    G.msg_t += DT;
    G.tape_t += DT;
    G.banner_t += DT;
    G.shake = approach(G.shake, 0, 8.0f);
    if (G.phase != PH_INTRO && G.phase != PH_FINISH) s_play_frames++;
    art_update();
    for (int i = 0; i < G.n; i++) watch_remote(i);
    drive_bots();
    switch (G.phase) {
        case PH_INTRO:
            if (G.pt >= INTRO_TIME) begin_end_flow();
            break;
        case PH_BRIEF:
            phys_step();
            if (G.pt >= 2.6f || (G.pt > 0.6f && hurried())) {
                if (G.jack_turn) start_turn(G.jack_from);
                else start_turn(0);
            }
            break;
        case PH_WALK: {
            Player* P = cur();
            V3 spot = thrower_spot(P->aim.x), to = v3_sub(spot, P->at);
            float d = v3_len(to), left = G.walk_t - G.pt;
            P->at = d > WALK_SPEED * DT ? v3_add(P->at, v3_scale(to, WALK_SPEED * DT / d)) : spot;
            // the last step turns square to the court
            P->yaw = approach_angle(P->yaw, left > 0.2f ? atan2f(to.x, to.z) : P->yaw_goal, left > 0.2f ? 9.0f : 14.0f);
            think_ahead(G.turn);
            if (left <= 0) {
                P->at = spot;
                G.phase = PH_AIM;
                G.pt = 0;
                set_view(P, P->view);
            }
            break;
        }
        case PH_AIM: aim_update(); break;
        case PH_ROLL: roll_update(); break;
        case PH_LOOK:
            run_on();
            think_ahead(G.next_up);
            if (s_look_measure) G.phase = PH_MEASURE, G.pt = 0;
            else if (G.pt >= LOOK_TIME + s_look_extra && phys_settled()) next_turn();
            else if (G.pt > 6.0f) phys_force_settle();
            break;
        case PH_MEASURE:
            run_on();
            think_ahead(G.next_up);
            if (G.pt >= MEASURE_TIME && phys_settled()) {
                G.tape_a = G.tape_b = -1;
                if (s_look_measure) {
                    s_look_measure = false;
                    next_turn();
                } else {
                    to_tally();
                }
            }
            break;
        case PH_TALLY:
            phys_step();
            if (G.pt > 0.8f && G.pt < TALLY_TIME - 0.35f && hurried()) G.pt = TALLY_TIME - 0.35f;
            if (G.pt >= TALLY_TIME) tally_done();
            break;
        case PH_STAGE:
            phys_step();
            if (G.pt >= 2.4f || (G.pt > 0.9f && hurried())) stage_next();
            break;
        case PH_FINISH:
            phys_step();
            // the last card stays up through the fade
            if (G.pt >= FINISH_TIME) return true;
            break;
        default: break;
    }
    scene_update();
    update_audio();
    test_hooks();
    return false;
}

// ---------------------------------------------------------------- test harness

static void digest_state(void) {
    test_digest_u32(G.rng.s);
    test_digest_u32((u32)G.phase);
    test_digest_u32((u32)G.turn);
    for (int i = 0; i < g_ph.nball; i++) {
        const Ball* b = &g_ph.ball[i];
        if (!b->live) continue;
        test_digest_u32((u32)i | (u32)b->state << 8 | (u32)b->out << 16);
        test_digest_f32(b->p.x);
        test_digest_f32(b->p.y);
        test_digest_f32(b->p.z);
        test_digest_f32(b->v.x);
        test_digest_f32(b->v.z);
    }
    for (int i = 0; i < G.n; i++) {
        test_digest_f32(G.pl[i].aim.x);
        test_digest_f32(G.pl[i].aim.z);
        test_digest_f32(G.pl[i].needle);
        test_digest_u32((u32)G.pl[i].left | (u32)G.pl[i].score << 8);
    }
}

static void invariants(void) {
    test_expect(G.time > s_prev_time_total, "match time went backwards");
    s_prev_time_total = G.time;
    for (int i = 0; i < g_ph.nball; i++) {
        const Ball* b = &g_ph.ball[i];
        if (!b->live) continue;
        test_expect(!bad_v(b->p) && !bad_v(b->v) && !bad_f(b->spin), "ball %d state is nan", i);
        test_expect(b->p.x > FIELD_X0 && b->p.x < FIELD_X1 && b->p.z > FIELD_Z0 && b->p.z < FIELD_Z1 && b->p.y > -0.2f && b->p.y < 8,
                    "ball %d left the beach at %.2f %.2f %.2f", i, b->p.x, b->p.y, b->p.z);
        float gy = court_h(b->p.x, b->p.z) + b->r - SINK;
        if (b->state == BS_REST && fabsf(b->p.y - gy) > 0.003f) s_bad_rest++;
        if (b->state != BS_FLY) test_expect(b->p.y > gy - 0.003f, "ball %d sank into the sand (%.4f under)", i, gy - b->p.y);
        for (int j = i + 1; j < g_ph.nball; j++) {
            const Ball* c = &g_ph.ball[j];
            if (!c->live || b->state != BS_REST || c->state != BS_REST) continue;
            if (v3_dist(b->p, c->p) < b->r + c->r - 0.003f) s_bad_overlap++;
        }
    }
    test_expect(s_bad_rest == 0, "a resting ball is floating or buried (%d)", s_bad_rest);
    test_expect(s_bad_overlap == 0, "two resting balls overlap (%d)", s_bad_overlap);
    int live = 0;
    for (int i = 0; i < g_ph.nball; i++) live += g_ph.ball[i].live;
    test_expect(live <= MAX_BALLS && g_ph.nball <= MAX_BALLS, "ball count out of range (%d)", live);
    for (int i = 0; i < G.n; i++) {
        test_expect(!bad_v(G.pl[i].at) && !bad_f(G.pl[i].needle) && !bad_v(G.pl[i].aim), "slot %d state is nan", i);
        test_expect(G.pl[i].left >= 0 && G.pl[i].score >= 0, "slot %d counts went negative", i);
    }
    test_expect(G.turn >= 0 && G.turn < G.n, "turn out of range");
}

void bocce_shot(const char* name) {
    if (s_shots_taken >= 220) return;
    s_shots_taken++;
    test_shot(name);
}

static void scripts_update(void) {
    Player* P = &G.pl[0];
    if (s_pause_at > 0 && P->bot) {
        if (s_pause_step == 0 && s_play_frames >= s_pause_at && G.phase == PH_AIM && G.turn == 0) s_pause_step = 1;
        if (s_pause_step == 3) {
            test_log("bocce pause: resumed");
            s_pause_step = 4;
        }
    }
    if (s_disc_at > 0 && P->human) {
        if (s_play_frames == s_disc_at) {
            sim_hold(P->pad, 0);
            sim_connect(P->pad, false);
            s_bot_offline[0] = true;
            test_log("bocce disconnect: pad %d dropped", P->pad);
        }
        if (s_play_frames == s_disc_at + 90) bocce_shot("disconnected_cpu_covering");
        if (s_play_frames == s_disc_at + s_disc_len) {
            sim_connect(P->pad, true);
            s_bot_offline[0] = false;
            test_log("bocce disconnect: pad %d back (cpu covered %.1fs)", P->pad, P->auto_time);
        }
        if (P->autop) s_disc_auto_seen = true;
    }
}

// runs from draw, which keeps going while the runner has the match paused
static void pause_script_draw(void) {
    if (s_pause_step != 2 || gfx_frame_count() == s_upd_frame) return;
    s_pause_n++;
    if (s_pause_n == 3) test_shot("paused");
    if (s_pause_n == 40) sim_hold(G.pl[0].pad, 0);
    if (s_pause_n == 42) {
        sim_hold(G.pl[0].pad, BTN_PLUS);
        s_pause_step = 3;
    }
}

static void test_hooks(void) {
    if (!test_active()) return;
    u32 tris = gfx_tris_last_frame(), draws = gfx_draws_last_frame();
    if (tris > s_tris_peak) {
        if (tris > 54000) test_log("bocce tris peak %u in phase %d at %.2fs (draws %u)", (unsigned)tris, G.phase, G.pt, (unsigned)draws);
        s_tris_peak = tris;
    }
    if (draws > s_draws_peak) s_draws_peak = draws;
    scripts_update();
    char nm[40];
    Player* P = cur();
    int idx = s_throws_total;
    bool film = s_throws_total < 40 || G.ladder;
    if (G.phase == PH_INTRO && G.pt > 1.5f && G.pt <= 1.5f + DT) bocce_shot("intro");
    if (G.phase == PH_BRIEF && G.pt > 1.2f && G.pt <= 1.2f + DT) {
        snprintf(nm, sizeof nm, "brief_%02d", G.stage + 1);
        bocce_shot(nm);
    }
    if (film && G.phase == PH_WALK && G.pt > 0.5f && G.pt <= 0.5f + DT && idx < 3) {
        snprintf(nm, sizeof nm, "walk_%02d", idx);
        bocce_shot(nm);
    }
    if (film && G.phase == PH_AIM && G.pt > 0.6f && G.pt <= 0.6f + DT) {
        snprintf(nm, sizeof nm, "aim_%02d_p%d", idx, G.turn);
        bocce_shot(nm);
    }
    if (film && G.phase == PH_AIM && P->charging && P->needle > 0.4f && P->needle - NEEDLE_RATE * DT <= 0.4f && idx < 6) {
        snprintf(nm, sizeof nm, "charge_%02d", idx);
        bocce_shot(nm);
    }
    if (film && G.phase == PH_ROLL) {
        static const float at[] = {0.15f, 1.0f, 2.2f};
        for (int k = 0; k < 3; k++)
            if (G.pt > at[k] && G.pt <= at[k] + DT && (k == 1 || idx < 8)) {
                snprintf(nm, sizeof nm, "roll_%02d_%d", idx - 1, k);
                bocce_shot(nm);
            }
        if (G.slow < 0.5f && G.slow > 0.45f) {
            snprintf(nm, sizeof nm, "slowmo_%02d", idx - 1);
            bocce_shot(nm);
        }
    }
    if (film && G.phase == PH_LOOK && G.pt > 0.7f && G.pt <= 0.7f + DT) {
        snprintf(nm, sizeof nm, "rest_%02d", idx - 1);
        bocce_shot(nm);
        test_log("bocce t=%.1fs tris=%u draws=%u balls=%d grooves=%d holder=%d pts=%d", G.time, (unsigned)tris, (unsigned)draws, g_ph.nball,
                 g_ph.ngroove, G.holder, G.hold_pts);
    }
    if (G.phase == PH_MEASURE && G.pt > 1.5f && G.pt <= 1.5f + DT) {
        snprintf(nm, sizeof nm, "measure_%02d", idx - 1);
        bocce_shot(nm);
    }
    if (G.phase == PH_TALLY && G.pt > 1.6f && G.pt <= 1.6f + DT) {
        snprintf(nm, sizeof nm, "tally_end%d", G.end + 1);
        bocce_shot(nm);
    }
    if (G.phase == PH_STAGE && G.pt > 0.8f && G.pt <= 0.8f + DT) {
        snprintf(nm, sizeof nm, "stage_%02d_%s", G.stage + 1, G.stage_ok ? "cleared" : "missed");
        bocce_shot(nm);
    }
    if (G.phase == PH_FINISH && G.pt > 2.6f && G.pt <= 2.6f + DT) bocce_shot("finish");
    if (G.phase != s_prev_phase_seen) s_prev_phase_seen = G.phase;
    invariants();
    digest_state();
}

// ---------------------------------------------------------------- init

static void init(const MatchSetup* setup) {
    test_exempt_frame();
    memset(&G, 0, sizeof G);
    G.set = *setup;
    G.n = clampi(setup->count, 1, MAX_PLAYERS);
    G.rng.s = setup->seed * 747796405u + 2891336453u;
    G.phase = PH_INTRO;
    G.perfect_t = G.msg_t = G.banner_t = 9;
    G.thrown = -1;
    G.next_up = -1;
    G.leader = -1;
    G.tape_a = G.tape_b = -1;
    G.slow = 1;
    memset(G.hist, -1, sizeof G.hist);
    s_shots_taken = 0;
    s_tris_peak = s_draws_peak = 0;
    s_prev_time_total = -1;
    s_prev_phase_seen = -1;
    s_bad_rest = s_bad_overlap = 0;
    s_fuzz = test_get_int("fuzz", 0) != 0;
    s_fuzz_rng.s = setup->seed * 2246822519u + 3266489917u;
    memset(s_fuzz_mode, 0, sizeof s_fuzz_mode);
    memset(s_fuzz_t, 0, sizeof s_fuzz_t);
    memset(s_bot_offline, 0, sizeof s_bot_offline);
    s_pause_at = test_get_int("pause_press_at", 0);
    s_pause_step = s_pause_n = 0;
    s_disc_at = test_get_int("disconnect_at", 0);
    s_disc_len = test_get_int("disconnect_for", 300);
    s_disc_auto_seen = false;
    s_play_frames = 0;
    s_throws_total = s_slowmo_n = s_tapes_n = s_kisses_n = s_swings = 0;
    s_frames_per_throw = 0;
    s_roll_loop = -1;
    s_look_measure = false;
    memset(s_cpu_prev, 0, sizeof s_cpu_prev);
    s_prev_time = world_time();
    world_set_time_now(TIME_GOLDEN);
    audio_ambience(AMB_BEACH, false);
    audio_ambience_volume(0.8f);
    court_build();
    art_init();
    phys_reset();
    shot_calibrate();
    world_life_focus(cw(v3(0, 0, 7)), 9.5f);
    G.ladder = G.n == 1 && test_get_int("ladder", 1) != 0;
    int bot_skill = test_get_int("bot_skill", 1);
    for (int i = 0; i < MAX_PLAYERS; i++) {
        Player* P = &G.pl[i];
        P->human = i < G.n && setup->human[i];
        P->bot = P->human && test_active();
        P->pad = setup->pad[i];
        P->style = (int)((setup->seed + (u32)i * 3u + 1u) % STYLE_COUNT);
        P->skill = P->human ? clampi(bot_skill, 0, 2) : setup->cpu_skill;
        if (P->human) P->style = clampi(test_get_int("bot_style", STYLE_LAGGER), 0, STYLE_COUNT - 1);
        // waiting players stand along the land-side rope just past the line
        P->home = v3(2.35f + 0.38f * (i & 1), 0, 0.55f + 0.62f * i);
        P->at = P->home;
        P->yaw = P->yaw_goal = -1.9f;
        P->best_mm = 99999;
        pose_reset(&P->pose);
        G.peb[i] = setup->peb[i];
        if (P->bot) {
            sim_connect(P->pad, true);
            sim_point(P->pad, UI_W * 0.5f, UI_H * 0.5f);
            sim_hold(P->pad, 0);
        }
    }
    // a cpu rival for the ladder's last stage
    if (G.ladder) {
        int ng = peb_guest_count();
        if (ng > 0) {
            int k = (int)((setup->seed + 2) % (u32)ng);
            if (!strncmp(peb_guest(k)->name, G.peb[0].name, sizeof G.peb[0].name)) k = (k + 1) % ng;
            G.peb[1] = *peb_guest(k);
        }
        G.set.peb[1] = G.peb[1];
        world_life_players(G.peb, 2);
        G.set.human[1] = false;
        G.pl[1].human = false;
        G.pl[1].bot = false;
        G.pl[1].skill = 2;
        G.pl[1].style = STYLE_GAMBLER;
        G.stage0 = G.stage = clampi(test_get_int("stage", 1) - 1, 0, N_STAGES - 1);
        G.ends = 1;
        G.set.count = G.n = STAGES[G.stage].goal == GOAL_END ? 2 : 1;
    } else {
        static const int BALLS[5] = {4, 4, 4, 2, 2};
        G.balls_each = clampi(test_get_int("balls", BALLS[G.n]), 1, 4);
        G.ends = clampi(test_get_int("ends", setup->variant == 1 ? 2 : 3), 1, 6);
        G.jack_from = (int)(rng_u32(&G.rng) % (u32)G.n);
    }
    ai_init();
    scene_init();
    hud_reset();
    aim_view_of(&G.pl[0], 0, &g_vaim);
    test_log("bocce: %d players, cpu skill %d, seed %u, %s, roll max %.1fm lob max %.1fm drive max %.1fm", G.n, setup->cpu_skill, (unsigned)setup->seed,
             G.ladder ? "ladder" : "match", shot_max_dist(SHOT_ROLL), shot_max_dist(SHOT_LOB), shot_max_dist(SHOT_DRIVE));
    for (int i = 0; i < G.n; i++) test_log("bocce slot %d %s style=%s skill=%d", i, G.pl[i].human ? "human" : "cpu", STYLE_NAME[G.pl[i].style], G.pl[i].skill);
}

// ---------------------------------------------------------------- drawing

static void draw_world(void) {
    art_shadow_begin();
    art_draw_court();
    if (G.ladder && (G.phase == PH_BRIEF || G.phase == PH_WALK || G.phase == PH_AIM)) ladder_draw_zones();
    // balls waiting in the tray
    Player* P = cur();
    int show = G.jack_turn ? P->left : P->left - ((G.phase == PH_WALK || G.phase == PH_AIM) ? 1 : 0);
    for (int k = 0; k < show; k++) {
        float z = -1.11f + k * 0.14f, x = 2.45f - (z + 0.9f) * 0.15f;
        V3 c = v3(x, court_h(x, z) + 0.034f + BALL_R, z);
        art_draw_ball_at(G.turn, c, k * 1.7f, 1.0f);
        art_shadow_add(c, BALL_R, 0.45f);
    }
    scene_draw_people();
    // the ball in hand while walking up and setting
    if (G.phase == PH_WALK || G.phase == PH_AIM || (G.phase == PH_ROLL && G.arm_t > 0)) {
        V3 h = hand_ball(G.turn);
        art_draw_ball_at(G.jack_turn ? -1 : G.turn, h, 0.4f, 1.0f);
        art_shadow_add(h, G.jack_turn ? JACK_R : BALL_R, 0.4f);
    }
    art_draw_balls();
    for (int i = 0; i < g_ph.nball; i++) {
        const Ball* b = &g_ph.ball[i];
        if (b->live) art_shadow_add(b->p, b->r, 0.5f);
    }
    if (G.phase == PH_MEASURE || (G.phase == PH_LOOK && G.tape_a > 0)) art_draw_tape(G.tape_a, G.tape_b, G.phase == PH_MEASURE ? G.pt : 0);
    art_shadow_flush();
    if (G.phase == PH_AIM || G.phase == PH_WALK) {
        art_jack_halo(G.phase == PH_AIM ? 1.0f : saturate(G.pt / 0.5f));
        Player* Q = cur();
        if (G.phase == PH_AIM) {
            V3 rel = shot_release(Q->shot, Q->at, Q->yaw);
            V3 b = shot_first_bounce(rel, shot_velocity(Q->shot, Q->yaw, G.plan_v));
            float pulse = 0.5f + 0.5f * sinf(G.time * 5);
            art_reticle(Q->aim, b, rel, PLAYER_COLORS[G.turn], pulse, Q->charging || Q->swinging ? 0.75f : 1.0f);
        }
    }
}

static void draw(void) {
    pause_script_draw();
    scene_draw_casters();
    scene_camera();
    world_draw_sky();
    // the court first: the island under it is then dropped before it is textured
    art_draw_bed();
    world_draw_island();
    draw_world();
    world_draw_sea(0);
    fx_draw();
    hud_draw_all();
}

// ---------------------------------------------------------------- results / shutdown / icon

static void results(MatchResult* r) {
    r->record_score = -1;
    if (G.ladder) {
        snprintf(r->stat_name, sizeof r->stat_name, "Stages");
        r->score[0] = G.cleared;
        snprintf(r->label[0], sizeof r->label[0], "%d of %d", G.cleared, N_STAGES);
        if (G.set.human[0] && G.pl[0].auto_time < 3.0f) r->record_score = G.cleared;
    } else {
        snprintf(r->stat_name, sizeof r->stat_name, "Points");
        for (int i = 0; i < G.n; i++) {
            r->score[i] = G.pl[i].score;
            snprintf(r->label[i], sizeof r->label[i], "%d %s", G.pl[i].score, G.pl[i].score == 1 ? "pt" : "pts");
        }
    }
    if (!test_active()) return;
    for (int i = 0; i < G.n; i++) {
        const Player* P = &G.pl[i];
        test_log("bocce stats slot %d %s style=%s skill=%d: score=%d throws=%d perfects=%d drives=%d kisses=%d auto=%.1fs", i, P->human ? "human" : "cpu",
                 STYLE_NAME[P->style], P->skill, P->score, P->throws, P->perfects, P->drives, P->kisses, P->auto_time);
    }
    int first = -1, second = -1;
    for (int i = 0; i < G.n; i++)
        if (first < 0 || G.pl[i].score > G.pl[first].score) first = i;
    for (int i = 0; i < G.n; i++)
        if (i != first && (second < 0 || G.pl[i].score > G.pl[second].score)) second = i;
    test_log("bocce fun: players=%d winner=%d winner_style=%s scores=%d,%d,%d,%d margin=%d lead_changes=%d point_swings=%d ends=%d throws=%d slowmo=%d "
             "tapes=%d match_s=%.1f",
             G.n, first, STYLE_NAME[G.pl[first].style], G.pl[0].score, G.pl[1].score, G.pl[2].score, G.pl[3].score,
             second >= 0 ? G.pl[first].score - G.pl[second].score : 0, G.lead_changes, s_swings, G.ends, s_throws_total, s_slowmo_n, s_tapes_n, G.time);
    test_log("bocce budget: tris_peak=%u draws_peak=%u forced_settles=%d (last %x)", (unsigned)s_tris_peak, (unsigned)s_draws_peak, g_phys_forced, g_phys_forced_state);
    if (G.ladder) test_log("bocce ladder result: cleared=%d reached=%d", G.cleared, G.stage + 1);
    if (s_pause_at > 0) test_expect(s_pause_step == 4, "pause script stopped at step %d", s_pause_step);
    if (s_disc_at > 0)
        test_expect(s_disc_auto_seen && !G.pl[0].autop, "disconnect: cpu cover %s, back in control %s", s_disc_auto_seen ? "ok" : "missing",
                    G.pl[0].autop ? "no" : "yes");
}

static void shutdown(void) {
    test_exempt_frame();
    if (s_roll_loop >= 0) sfx_stop(s_roll_loop);
    s_roll_loop = -1;
    scene_free();
    art_free();
    court_free();
    world_life_focus(v3(0, 0, 0), 0);
    world_set_time(s_prev_time);
    audio_ambience_volume(1.0f);
    audio_ambience(AMB_NONE, false);
    music_set_layer(0);
    for (int i = 0; i < MAX_PLAYERS; i++)
        if (G.pl[i].bot) sim_hold(G.pl[i].pad, 0);
}

// emblem: a coral ball kissing the jack on a sand roundel, a groove trailing behind
static void icon(float cx, float cy, float size, float t) {
    float s = size / 100.0f;
    d2_circle(cx, cy, 48 * s, rgb(46, 52, 58));
    d2_circle_grad(cx, cy, 45 * s, rgb(236, 218, 182), rgb(214, 190, 148));
    for (int k = 0; k < 5; k++)
        d2_line(cx - 30 * s + k * 4 * s, cy + 22 * s - k * 9 * s, cx - 4 * s + k * 4 * s, cy + 2 * s - k * 9 * s, 1.2f * s, rgba(190, 164, 120, 90));
    d2_line(cx - 34 * s, cy + 26 * s, cx - 6 * s, cy + 4 * s, 7 * s, rgba(170, 146, 108, 120));
    float bx = cx + 2 * s, by = cy + 0 * s;
    d2_circle(bx + 3 * s, by + 5 * s, 17 * s, rgba(90, 70, 40, 70));
    d2_circle_grad(bx, by, 16 * s, rgb(255, 128, 116), rgb(196, 64, 58));
    d2_ring(bx, by, 11 * s, 1.6f * s, 0.6f, 3.4f, rgba(120, 30, 30, 140));
    d2_circle(bx - 5 * s, by - 6 * s, 4 * s, rgba(255, 255, 255, 170));
    float jx = cx + 22 * s + sinf(t * 2) * 0.5f * s, jy = cy - 12 * s;
    d2_circle(jx + 2 * s, jy + 3 * s, 8 * s, rgba(90, 70, 40, 70));
    d2_circle_grad(jx, jy, 7.5f * s, rgb(255, 252, 240), rgb(214, 206, 186));
    d2_circle(jx - 2.5f * s, jy - 3 * s, 2 * s, rgba(255, 255, 255, 200));
}

static void format_score(int score, char* out, int out_size) { snprintf(out, out_size, "%d of %d", score, N_STAGES); }

static const GameVariant VARIANTS[] = {
    {"Full Match", "Three rounds. Whoever scores throws the next jack.", 2, 4},
    {"Quick Match", "Two rounds, for a shorter game.", 2, 4},
    {NULL, NULL, 0, 0},
};

const GameDef game_bocce = {
    "bocce",
    "Beach Bocce",
    "Read the sand, roll close to the little white jack, knock your rivals away. Solo, fifteen trick shots.",
    {"[PTR] Place the ring where the ball should stop", "[A] Hold, then release on the mark", "[DPAD] Pick roll, lob or drive, and add curl",
     "[B] Or hold and swing the remote underarm"},
    {214, 150, 88, 255},
    MUS_BOCCE,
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
    .goal = "Closest to the little white jack scores. Most points after the last round wins.",
    .goal_solo = "Fifteen trick shots, each harder than the last. One miss ends the run.",
};
