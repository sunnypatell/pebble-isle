// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// beach bocce cpu brain (also the autotest's hands): reads the head, rehearses a few shots on a
// scratch copy of the sand like a player picturing them, picks one by its personality, then
// throws it through the same pointer, d-pad and meter a person uses, with human error
#include "bocce.h"

#include "../../core/input.h"
#include "../../core/test.h"

#include <stdio.h>

#define MAX_CAND    8
#define PRED_FRAMES 60          // rehearsed frames of sand per real frame: the thinking time is real work

enum { K_LAG, K_LOB, K_DRIVE, K_GUARD, K_JACKHIT, K_JACKTHROW, K_COUNT };

typedef struct {
    int kind, shot, curl, target;
    V3 want, ring;
    float value;
    int iter;
} Cand;

typedef struct {
    Rng rng;
    int stage;                  // 0 plan, 1 rehearse, 2 set up the shot, 3 throw
    Cand c[MAX_CAND];
    int nc, ci, pick;
    bool pred_on;
    float t, min_t;
    float rel_err, twist;
    V3 ring;
    float px, py;
    bool a_down;
    int cool;
    float swing_t;
    char intent[48];
    float gap;                  // the closest rival's distance to the jack as the turn began
} Brain;

static Brain s_b[MAX_PLAYERS];

// personality leanings per kind of shot: a lagger trusts touch, a bomber loves the drive, a
// blocker stops short and fills the lane, a gambler lobs and goes after the jack itself
static const float BIAS[STYLE_COUNT][K_COUNT] = {
    {0.2f, -0.2f, -0.5f, 0, -0.6f, 0},
    {0.0f, -0.3f, 0.12f, 0, 0.1f, 0},
    {0.1f, -0.2f, -0.1f, 0.15f, -0.3f, 0},
    {0.0f, 0.05f, 0.1f, 0, 0.3f, 0},
};

static float gauss(Rng* r) { return (rng_f(r) + rng_f(r) + rng_f(r) + rng_f(r) - 2.0f) * 1.7f; }

static bool through_pad(int slot) { return G.pl[slot].bot && !G.pl[slot].autop; }

bool ai_swing_mode(int slot) { return G.pl[slot].bot && test_get_int("swing", 0) != 0; }
float ai_swing_err(int slot) { return s_b[slot].rel_err; }
float ai_swing_twist(int slot) { return s_b[slot].twist; }
bool ai_thinking(int slot) { return slot == G.turn && s_b[slot].stage <= 1; }
const char* ai_intent(int slot) { return s_b[slot].intent; }
void ai_pointer(int slot, float* x, float* y) { *x = s_b[slot].px, *y = s_b[slot].py; }

void ai_init(void) {
    memset(s_b, 0, sizeof s_b);
    for (int i = 0; i < MAX_PLAYERS; i++) {
        s_b[i].rng.s = G.set.seed * 2654435761u + 977u * (u32)(i + 1);
        s_b[i].px = UI_W * 0.5f;
        s_b[i].py = UI_H * 0.5f;
    }
}

void ai_turn_begin(int slot) {
    Brain* B = &s_b[slot];
    B->stage = 0;
    B->nc = B->ci = 0;
    B->pick = -1;
    B->pred_on = false;
    B->t = 0;
    B->a_down = false;
    B->cool = 0;
    B->swing_t = 0;
    B->twist = 0;
    B->intent[0] = 0;
}

// ---------------------------------------------------------------- reading the head

// how good a finished table is for `me`: points held, minus what a rival holds
static float eval_state(const Phys* P, int me, int thrown) {
    const Ball* j = &P->ball[0];
    // a dead end wastes everyone's work: nobody plays for it
    if (!j->live || j->out) return -1.5f;
    int pts = 0;
    float margin = 0;
    int h = holder_of(P, &pts, &margin);
    float my = 99, riv = 99;
    for (int i = 1; i < P->nball; i++) {
        const Ball* b = &P->ball[i];
        if (!b->live || b->out || b->owner < 0) continue;
        float d = ball_dist(P, i);
        if (b->owner == me) my = minf(my, d);
        else riv = minf(riv, d);
    }
    float v;
    if (h == me) v = pts + 0.4f * minf(margin, 0.5f);
    else if (h >= 0) v = -0.8f * pts - 0.3f * minf(my - riv, 1.0f);
    else v = 0;
    if (thrown >= 0 && P->ball[thrown].out) v -= 0.15f;
    return v;
}

// a picture is not a throw: the chance a hand gives itself, by skill. a drive meets its ball or
// runs past it, anything softer has to finish inside the rival's gap
static float odds(const Brain* B, int kind, int skill) {
    static const float HIT[3] = {0.5f, 0.7f, 0.87f}, SPREAD[3] = {1.0f, 0.6f, 0.3f}, LOB[3] = {1.4f, 0.9f, 0.3f};
    int k = clampi(skill, 0, 2);
    if (kind == K_DRIVE || kind == K_JACKHIT) return HIT[k];
    return saturate(0.2f + B->gap / (kind == K_LOB ? LOB[k] : SPREAD[k]));
}

static void add(Brain* B, int kind, int shot, int curl, V3 want, int target) {
    if (B->nc >= MAX_CAND) return;
    const Stage* S = G.ladder ? &STAGES[G.stage] : NULL;
    if (S && S->shot >= 0 && shot != S->shot && S->goal != GOAL_END) return;
    Cand* c = &B->c[B->nc++];
    memset(c, 0, sizeof *c);
    c->kind = kind;
    c->shot = shot;
    c->curl = curl;
    c->want = want;
    c->ring = want;
    c->target = target;
}

static bool line_blocked(V3 from, V3 to) {
    float dx = to.x - from.x, dz = to.z - from.z, L = sqrtf(dx * dx + dz * dz);
    if (L < 1e-3f) return false;
    for (int i = 1; i < g_ph.nball; i++) {
        const Ball* b = &g_ph.ball[i];
        if (!b->live || b->out) continue;
        float t = ((b->p.x - from.x) * dx + (b->p.z - from.z) * dz) / (L * L);
        if (t < 0.15f || t > 0.97f) continue;
        float px = from.x + dx * t, pz = from.z + dz * t;
        if (sqrtf((b->p.x - px) * (b->p.x - px) + (b->p.z - pz) * (b->p.z - pz)) < 0.15f) return true;
    }
    return false;
}

static void plan_match(int slot, Brain* B) {
    Player* P = &G.pl[slot];
    if (G.jack_turn) {
        static const float JZ[STYLE_COUNT][2] = {{8.2f, 10.0f}, {6.6f, 8.2f}, {9.0f, 11.0f}, {10.6f, 12.2f}};
        V3 w = v3(rng_range(&B->rng, -0.6f, 0.6f), 0, rng_range(&B->rng, JZ[P->style][0], JZ[P->style][1]));
        add(B, K_JACKTHROW, SHOT_ROLL, 0, w, -1);
        return;
    }
    const Ball* j = &g_ph.ball[0];
    V3 jp = v3(j->p.x, 0, j->p.z), lag = v3(jp.x, 0, jp.z - 0.03f);
    int h = holder_of(&g_ph, NULL, NULL), rival = -1;
    bool backstop = false;
    B->gap = 99;
    for (int i = 1; i < g_ph.nball; i++) {
        const Ball* b = &g_ph.ball[i];
        if (!b->live || b->out || b->owner < 0) continue;
        if (b->owner != slot && ball_dist(&g_ph, i) < B->gap) B->gap = ball_dist(&g_ph, i), rival = i;
        // one of mine lies behind the jack: the jack can be knocked back onto it
        if (b->owner == slot && b->p.z > jp.z + 0.1f && v3_dist_xz(b->p, jp) < 1.2f) backstop = true;
    }
    bool behind = h >= 0 && h != slot, drive = behind && B->gap < 1.0f;
    V3 target = rival > 0 ? v3(g_ph.ball[rival].p.x, 0, g_ph.ball[rival].p.z) : jp;
    // the shot each of them is known for comes first: an easy cpu only pictures two
    if (P->style == STYLE_BOMBER && drive) add(B, K_DRIVE, SHOT_DRIVE, 0, target, rival);
    if (P->style == STYLE_GAMBLER && behind && backstop) add(B, K_JACKHIT, SHOT_DRIVE, 0, jp, 0);
    if (P->style == STYLE_GAMBLER) add(B, K_LOB, SHOT_LOB, 0, v3(jp.x, 0, jp.z - 0.1f), -1);
    if (P->style == STYLE_BLOCKER && B->gap > 0.3f) add(B, K_GUARD, SHOT_ROLL, 0, v3(jp.x * 0.98f, 0, jp.z - 0.24f), -1);
    add(B, K_LAG, SHOT_ROLL, 0, lag, -1);
    if (P->style != STYLE_GAMBLER) add(B, K_LOB, SHOT_LOB, 0, v3(jp.x, 0, jp.z - 0.1f), -1);
    if (P->style != STYLE_BOMBER && drive) add(B, K_DRIVE, SHOT_DRIVE, 0, target, rival);
    // a full or a thin hit leaves a different table: the bomber pictures both sides of the ball
    for (int s = -1; s <= 1 && P->style == STYLE_BOMBER && drive; s += 2) add(B, K_DRIVE, SHOT_DRIVE, 0, v3(target.x + s * 0.045f, 0, target.z), rival);
    if (P->skill > 0 && line_blocked(thrower_spot(jp.x), jp)) {
        add(B, K_LAG, SHOT_ROLL, 1, lag, -1);
        add(B, K_LAG, SHOT_ROLL, -1, lag, -1);
    }
    if (P->style != STYLE_GAMBLER && behind && backstop) add(B, K_JACKHIT, SHOT_DRIVE, 0, jp, 0);
    int cap = P->skill == 0 ? 2 : P->skill == 1 ? 4 : MAX_CAND;
    if (B->nc > cap) B->nc = cap;
}

static void plan_ladder(int slot, Brain* B) {
    const Stage* S = &STAGES[G.stage];
    if (S->goal == GOAL_END) {
        plan_match(slot, B);
        return;
    }
    const Ball* j = &g_ph.ball[0];
    V3 jp = v3(j->p.x, 0, j->p.z);
    V3 lag = v3(jp.x, 0, jp.z - 0.03f);
    switch (S->goal) {
        case GOAL_KNOCK: {
            int tb = ladder_ball(S->target);
            if (tb > 0) {
                V3 t = v3(g_ph.ball[tb].p.x, 0, g_ph.ball[tb].p.z);
                add(B, K_DRIVE, SHOT_DRIVE, 0, t, tb);
                add(B, K_DRIVE, SHOT_DRIVE, 0, v3(t.x + 0.03f, 0, t.z), tb);
                add(B, K_DRIVE, SHOT_DRIVE, 0, v3(t.x - 0.03f, 0, t.z), tb);
            }
            break;
        }
        case GOAL_SPLIT:
        case GOAL_AROUND:
            // round the obstacle: bend it in with curl, or settle for a line just off the jack
            add(B, K_LAG, SHOT_ROLL, 2, lag, -1);
            add(B, K_LAG, SHOT_ROLL, -2, lag, -1);
            add(B, K_LAG, SHOT_ROLL, 1, v3(jp.x + 0.12f, 0, jp.z - 0.03f), -1);
            add(B, K_LAG, SHOT_ROLL, -1, v3(jp.x - 0.12f, 0, jp.z - 0.03f), -1);
            add(B, K_LAG, SHOT_ROLL, 0, v3(jp.x + 0.22f, 0, jp.z), -1);
            add(B, K_LAG, SHOT_ROLL, 0, v3(jp.x - 0.22f, 0, jp.z), -1);
            add(B, K_LOB, SHOT_LOB, 0, v3(jp.x, 0, jp.z - 0.1f), -1);
            break;
        case GOAL_OVER:
            add(B, K_LOB, SHOT_LOB, 0, v3(jp.x, 0, jp.z - 0.1f), -1);
            add(B, K_LOB, SHOT_LOB, 0, v3(jp.x, 0, jp.z - 0.25f), -1);
            add(B, K_LOB, SHOT_LOB, 1, v3(jp.x, 0, jp.z - 0.1f), -1);
            break;
        case GOAL_JACK:
            add(B, K_JACKHIT, SHOT_DRIVE, 0, jp, 0);
            add(B, K_JACKHIT, SHOT_ROLL, 0, v3(jp.x, 0, jp.z + 0.6f), 0);
            add(B, K_JACKHIT, SHOT_ROLL, 0, v3(jp.x, 0, jp.z + 1.0f), 0);
            break;
        case GOAL_GUARD:
            add(B, K_GUARD, SHOT_ROLL, 0, v3(jp.x, 0, jp.z - 0.65f), -1);
            add(B, K_GUARD, SHOT_LOB, 0, v3(jp.x, 0, jp.z - 0.7f), -1);
            break;
        default: {
            add(B, K_LAG, SHOT_ROLL, 0, lag, -1);
            add(B, K_LOB, SHOT_LOB, 0, v3(jp.x, 0, jp.z - 0.1f), -1);
            add(B, K_LAG, SHOT_ROLL, 1, lag, -1);
            add(B, K_LAG, SHOT_ROLL, -1, lag, -1);
            // a rival in the way of the point: hit it
            int rb = -1;
            float rd = 99;
            for (int i = 1; i < g_ph.nball; i++) {
                const Ball* b = &g_ph.ball[i];
                if (!b->live || b->out || b->owner == 0) continue;
                float d = ball_dist(&g_ph, i);
                if (d < rd) rd = d, rb = i;
            }
            if (rb > 0 && rd < 0.5f) add(B, K_DRIVE, SHOT_DRIVE, 0, v3(g_ph.ball[rb].p.x, 0, g_ph.ball[rb].p.z), rb);
            break;
        }
    }
    if (!B->nc) add(B, K_LAG, S->shot >= 0 ? S->shot : SHOT_ROLL, 0, lag, -1);
}

static int iters_for(const Player* P, int kind) {
    if (kind == K_DRIVE || kind == K_JACKHIT) return P->skill >= 1 ? 2 : 1;
    // a set piece is studied harder than a shot in the flow of a match
    if (G.ladder && STAGES[G.stage].goal != GOAL_END) return P->skill + 1;
    return P->skill;
}

static V3 clamp_ring(V3 r) {
    r.x = clampf(r.x, -COURT_HW - 0.4f, COURT_HW + 0.4f);
    r.z = clampf(r.z, 1.6f, LOG_Z + 0.3f);
    r.y = 0;
    return r;
}

// one slice of rehearsal: picture the current candidate, correct the ring, score the outcome
static void rehearse(int slot, Brain* B) {
    Player* P = &G.pl[slot];
    Cand* c = &B->c[B->ci];
    if (!B->pred_on) {
        V3 spot = thrower_spot(c->ring.x);
        float yaw = atan2f(c->ring.x - spot.x, c->ring.z - spot.z);
        V3 rel = shot_release(c->shot, spot, yaw);
        float d = v3_dist_xz(rel, c->ring);
        if (c->shot == SHOT_DRIVE) d = minf(d + DRIVE_OVER, shot_max_dist(SHOT_DRIVE) - 0.2f);
        float v = shot_speed_for(c->shot, d);
        pred_begin(G.jack_turn ? -1 : slot, rel, shot_velocity(c->shot, yaw, v), c->curl * CURL_SPIN, c->target);
        B->pred_on = true;
    }
    if (!pred_run(PRED_FRAMES)) return;
    B->pred_on = false;
    const Phys* S = pred_state();
    int pb = pred_ball();
    V3 got = pred_result(NULL);
    int it = iters_for(P, c->kind);
    if (c->kind == K_DRIVE || c->kind == K_JACKHIT) {
        bool hit = c->target >= 0 && pb >= 0 && (S->ball[pb].touched & (1u << c->target));
        if (!hit && c->iter < it && S->watch_d < 2.0f) {
            V3 spot = thrower_spot(c->ring.x);
            V3 dir = v3_norm(v3(c->ring.x - spot.x, 0, c->ring.z - spot.z));
            V3 left = v3(dir.z, 0, -dir.x);
            c->ring = clamp_ring(v3_add(c->ring, v3_scale(left, S->watch_side)));
            c->iter++;
            return;
        }
    } else if (c->iter < it) {
        c->ring.x += (c->want.x - got.x) * 0.9f;
        c->ring.z += (c->want.z - got.z) * 0.9f;
        c->ring = clamp_ring(c->ring);
        c->iter++;
        return;
    }
    if (G.jack_turn) c->value = -v3_dist_xz(got, c->want) - ((got.z < JACK_MIN_Z || got.z > JACK_MAX_Z || fabsf(got.x) > COURT_HW - 0.2f) ? 5.0f : 0);
    else if (G.ladder && STAGES[G.stage].goal != GOAL_END) c->value = ladder_value(S, pb);
    else c->value = lerpf(eval_state(&g_ph, slot, -1), eval_state(S, slot, pb), odds(B, c->kind, P->skill));
    B->ci++;
}

static const char* kind_text(int kind) {
    switch (kind) {
        case K_LOB: return "a lob onto the jack";
        case K_DRIVE: return "a drive at the point ball";
        case K_GUARD: return "a guard short of the jack";
        case K_JACKHIT: return "a shot at the jack";
        case K_JACKTHROW: return "where to set the jack";
        default: return "a soft roll to the jack";
    }
}

static void choose(int slot, Brain* B) {
    Player* P = &G.pl[slot];
    static const float NOISE[3] = {0.6f, 0.25f, 0.08f};
    float noise = NOISE[clampi(P->skill, 0, 2)] * (P->style == STYLE_GAMBLER ? 1.2f : 1.0f);
    bool ladder = G.ladder && STAGES[G.stage].goal != GOAL_END;
    float best = -1e9f;
    B->pick = 0;
    for (int k = 0; k < B->nc; k++) {
        const Cand* c = &B->c[k];
        float s = c->value + (ladder ? 0 : BIAS[P->style][c->kind]) + gauss(&B->rng) * noise * (ladder ? 0.2f : 1.0f);
        if (s > best) best = s, B->pick = k;
    }
    const Cand* c = &B->c[B->pick];
    // the read of the sand is never perfect: the ring lands a little off, more so far away
    static const float RING[3] = {0.22f, 0.09f, 0.035f}, REL[3] = {0.05f, 0.026f, 0.014f};
    float far = clampf(c->ring.z / 9.0f, 0.5f, 1.4f);
    float ang = rng_f(&B->rng) * TAU_F, rad = sqrtf(rng_f(&B->rng)) * RING[clampi(P->skill, 0, 2)] * far;
    if (c->kind == K_DRIVE || c->kind == K_JACKHIT) rad *= 0.3f;
    B->ring = clamp_ring(v3(c->ring.x + cosf(ang) * rad, 0, c->ring.z + sinf(ang) * rad));
    // how steady each hand is at easy, normal and hard. measured over matches so that the four of them
    // stay level: what sets them apart is the shot they reach for
    static const float HAND[STYLE_COUNT][3] = {{1.08f, 0.99f, 0.93f}, {1.03f, 1.11f, 1.06f}, {0.85f, 0.97f, 0.86f}, {1.04f, 0.93f, 1.13f}};
    float hand = HAND[P->style][clampi(P->skill, 0, 2)];
    if (P->style == STYLE_BOMBER && c->shot == SHOT_DRIVE) hand *= 0.6f;
    B->rel_err = gauss(&B->rng) * REL[clampi(P->skill, 0, 2)] * hand;
    B->twist = ai_swing_mode(slot) ? c->curl * 0.5f : 0;
    // never a snap decision at the line: time to read the intent and settle on the ring
    static const float THINK[STYLE_COUNT] = {0.4f, 0.32f, 0.44f, 0.3f};
    B->min_t = maxf(B->t + 0.25f, THINK[P->style]);
    snprintf(B->intent, sizeof B->intent, "%s", kind_text(c->kind));
    test_log("bocce plan slot %d kind=%d shot=%d curl=%d ring=(%.2f,%.2f) value=%.2f of %d options, rel_err=%.3f think=%.2fs", slot, c->kind, c->shot,
             c->curl, B->ring.x, B->ring.z, c->value, B->nc, B->rel_err, B->min_t);
}

// the planning half of a turn needs no hands: it starts as soon as the last ball stops
void ai_think(int slot) {
    Brain* B = &s_b[slot];
    if (B->stage == 0) {
        if (G.ladder) plan_ladder(slot, B);
        else plan_match(slot, B);
        B->stage = 1;
    }
    if (B->stage != 1) return;
    rehearse(slot, B);
    if (B->ci < B->nc) {
        snprintf(B->intent, sizeof B->intent, "%s", kind_text(B->c[B->ci].kind));
    } else {
        choose(slot, B);
        B->stage = 2;
    }
}

// ---------------------------------------------------------------- the hands

void ai_update(int slot, AiPad* out) {
    Brain* B = &s_b[slot];
    Player* P = &G.pl[slot];
    out->valid = true;
    out->held = 0;
    if (G.phase != PH_AIM || slot != G.turn) {
        out->px = B->px;
        out->py = B->py;
        return;
    }
    B->t += DT;
    ai_think(slot);
    V3 look = B->stage == 1 ? B->c[B->ci].ring : B->ring;
    float tx, ty;
    if (!view_project(&g_vaim, cw(v3(look.x, court_h(look.x, look.z), look.z)), &tx, &ty)) tx = UI_W * 0.5f, ty = UI_H * 0.5f;
    // the hand drifts over the options while thinking and settles on the pick
    float rate = B->stage == 1 ? 4.0f : 12.0f;
    B->px = approach(B->px, tx, rate);
    B->py = approach(B->py, ty, rate);
    if (B->stage >= 2 && fabsf(B->px - tx) < 1.5f && fabsf(B->py - ty) < 1.5f) B->px = tx, B->py = ty;
    out->px = B->px;
    out->py = B->py;
    if (B->stage == 2) {
        // dial in the shot and the curl on the d-pad, one press at a time
        const Cand* c = &B->c[B->pick];
        int want_curl = ai_swing_mode(slot) ? 0 : c->curl;
        if (B->cool > 0) {
            B->cool--;
        } else if (!G.jack_turn && P->shot != c->shot) {
            out->held = P->shot < c->shot ? BTN_UP : BTN_DOWN;
            B->cool = 7;
        } else if (P->curl != want_curl) {
            out->held = P->curl < want_curl ? BTN_RIGHT : BTN_LEFT;
            B->cool = 7;
        } else if (B->t >= B->min_t && B->px == tx && B->py == ty) {
            B->stage = 3;
        }
        return;
    }
    if (B->stage != 3) return;
    if (ai_swing_mode(slot)) {
        // hold B, let the arm swing, let go just past the bottom of the arc
        B->swing_t += DT;
        out->held = B->swing_t < 0.52f ? BTN_B : 0;
        return;
    }
    // hold until the needle is a step short of the planned release (a remote's press reaches the game
    // a frame after the bot decides; a cpu's virtual pad does not; a hand goes by the picture)
    float lead = ((!through_pad(slot) ? 1.0f : input_is_synthetic() ? 2.0f : 0.0f) + 0.5f) * NEEDLE_RATE * DT;
    bool a;
    if (!P->charging) a = !(B->a_down && P->hold_t > 0);
    else a = P->needle_dir < 0 || P->needle + lead < G.mark + B->rel_err;
    B->a_down = a;
    out->held = a ? BTN_A : 0;
}
