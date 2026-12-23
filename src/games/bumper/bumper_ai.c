// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// bumper bay cpu brains. a behaviour (bully, turtle, shark) decides what to want; the
// skill dial decides how well it executes: reaction time, aim, charge and brace timing.
// the autotest bot runs the same brain and feeds it through the real pad path.
#include "bumper.h"
#include "../../core/input.h"
#include "../../core/test.h"

enum { AI_ROAM, AI_LINEUP, AI_CHARGE, AI_RECOVER, AI_DODGE };

typedef struct {
    float react;        // seconds between decisions (and reaction delay)
    float aim_err;      // radians
    float charge_err;
    float margin;       // edge distance where it starts to worry
    float brace_p;      // chance it reacts to an incoming dash at all
    float time_err;     // seconds of error on power-window and parry timing
    float lineup_tol;   // radians of misalignment it accepts before charging
    float ptr_rate;     // how quickly its virtual pointer settles
    float safe_p;       // chance it checks where a dash would leave it
    float daydream_p;
    float lead;
} Skill;

static const Skill SK[3] = {
    {0.46f, 0.30f, 0.30f, 0.70f, 0.15f, 0.30f, 1.6f, 4.5f, 0.15f, 0.10f, 0.0f},
    {0.27f, 0.13f, 0.15f, 1.15f, 0.24f, 0.20f, 0.55f, 8.0f, 0.70f, 0.03f, 0.5f},
    {0.15f, 0.05f, 0.06f, 1.50f, 0.29f, 0.13f, 0.32f, 13.0f, 1.0f, 0.0f, 1.0f},
};

typedef struct {
    float aggro;        // chance per decision to commit to an attack when a target is in range
    float charge_bias;  // added to the charge it aims for
    float power_p;      // how often it goes for the power window instead of a plain release
    float brace_mul;    // scales the skill's brace chance
    float dodge_p;      // sidestep instead of brace
    float home_r;       // where it likes to idle, distance from the middle
    float engage_r;     // longest distance it opens an attack from
    float spin_p;       // spin bump appetite (always high against a braced rival)
    float w_near, w_edge, w_weak, w_lead, w_revenge;
} Behave;

static const Behave BH[PERS_COUNT + 1] = {
    // bully: walks up and hits you, hard and often, defends last
    {0.90f, 0.20f, 0.70f, 0.80f, 0.05f, 1.2f, 7.0f, 0.15f, 1.3f, 0.5f, 0.6f, 0.7f, 0.7f},
    // turtle: owns the middle, braces into dashes, counters and spins through guards
    {0.65f, 0.05f, 0.40f, 1.80f, 0.00f, 0.4f, 4.2f, 0.55f, 1.4f, 0.4f, 0.9f, 0.4f, 0.5f},
    // shark: circles at range, flicks out of the way of dashes, punishes whiffs and stuns
    {0.80f, 0.20f, 0.65f, 0.90f, 0.65f, 2.4f, 5.8f, 0.30f, 0.4f, 1.5f, 1.4f, 0.8f, 0.2f},
    // all-round: the test bot's stand-in for a sensible human, holds the middle and mixes it up
    {0.80f, 0.10f, 0.60f, 1.00f, 0.25f, 0.8f, 5.5f, 0.30f, 1.0f, 1.2f, 1.2f, 0.6f, 0.3f},
};

const char* bb_pers_name(int p) {
    static const char* n[PERS_COUNT + 1] = {"Bully", "Turtle", "Shark", "All-rounder"};
    return n[clampi(p, 0, PERS_COUNT)];
}

typedef struct {
    int mode, target;
    float think, mode_t;
    V3 goal, aim, aim_want;
    float charge_goal, aim_err, release_at;
    bool go_power;
    float brace_hold, brace_at, daydream;
    int threat_from;
    bool threat_handled;
    float roam_t;
    V3 roam_goal;
    float orbit;
    // bot pointer (ui space)
    float bx, by, bvx, bvy, jx, jy;
    bool bot_init;
} Brain;

static Brain s_br[MAX_PLAYERS];
bool bb_pacifist;

static V3 flat(V3 v) { return v3(v.x, 0, v.z); }

void bb_ai_init(void) {
    memset(s_br, 0, sizeof s_br);
    for (int i = 0; i < MAX_PLAYERS; i++) {
        s_br[i].target = -1;
        s_br[i].orbit = rng_f(&bb.rng) < 0.5f ? -1.0f : 1.0f;
    }
}

void bb_ai_reset_round(void) {
    for (int i = 0; i < MAX_PLAYERS; i++) {
        Brain* b = &s_br[i];
        b->mode = AI_ROAM;
        b->target = -1;
        b->think = 0.3f + i * 0.07f;
        b->mode_t = 0;
        b->brace_hold = 0;
        b->brace_at = -1;
        b->daydream = 0;
        b->threat_from = -1;
        b->threat_handled = false;
        b->aim = b->aim_want = bb.pl[i].pos;
        b->roam_t = 0;
        b->bot_init = false;
    }
}

static float gauss(void) { return (rng_f(&bb.rng) + rng_f(&bb.rng) + rng_f(&bb.rng) - 1.5f) * 1.4f; }

static V3 rot_y(V3 v, float a) {
    float c = cosf(a), s = sinf(a);
    return v3(v.x * c - v.z * s, 0, v.x * s + v.z * c);
}

static int top_wins(void) {
    int best = 0;
    for (int j = 0; j < bb.n; j++) best = bb.pl[j].wins > best ? bb.pl[j].wins : best;
    return best;
}

static bool vulnerable(const BbPlayer* o) {
    return o->stun > 0.2f || o->whiff_t > 0 || o->lip_t > 0 || o->winded > 0;
}

static int pick_target(int i) {
    Brain* b = &s_br[i];
    BbPlayer* p = &bb.pl[i];
    const Behave* w = &BH[bb.pers[i]];
    int lw = top_wins();
    int best = -1;
    float bs = -1;
    for (int j = 0; j < bb.n; j++) {
        BbPlayer* o = &bb.pl[j];
        if (j == i || o->state != PS_DECK) continue;
        float d = v3_dist_xz(p->pos, o->pos);
        float s = w->w_near * saturate(1 - d / 9.0f) + w->w_edge * saturate(1 - o->edge_d / 3.0f);
        if (vulnerable(o) || o->charging) s += w->w_weak;
        // the crown wearer gets ganged up on, which keeps matches close
        if (o->wins > 0 && o->wins >= lw) s += w->w_lead * (0.6f + 0.4f * o->wins);
        if (p->last_hitter == j && p->last_hit_age < 6) s += w->w_revenge;
        if (j == b->target) s += 0.3f;
        s += rng_range(&bb.rng, 0, 0.3f);
        if (s > bs) { bs = s; best = j; }
    }
    return best;
}

// where to settle after a dash: the middle, or further along the deck on a raft that has none
static V3 footing(const BbPlayer* p) {
    if (bb_supported_safe(0, 0)) return v3(0, BB_DECK_Y, 0);
    V3 at = v3_add(p->pos, v3_scale(p->edge_away, 1.5f));
    return v3(at.x, BB_DECK_Y, at.z);
}

// a raft without a middle: stay on this side of the hole, or walk round it
static bool hole_between(V3 a, V3 b) {
    V3 d = flat(v3_sub(b, a));
    V3 near = v3_add(a, v3_scale(d, saturate(-v3_dot(a, d) / maxf(v3_dot(d, d), 1e-3f))));
    return !bb_supported_safe(0, 0) && !bb_supported_safe(near.x, near.z);
}

static V3 way_round(V3 from, V3 to) {
    if (!hole_between(from, to)) return to;
    float a = atan2f(from.z, from.x), r = maxf(v3_len(flat(from)), v3_len(flat(to)));
    a += clampf(wrap_pi(atan2f(to.z, to.x) - a), -0.6f, 0.6f);
    return v3(cosf(a) * r, BB_DECK_Y, sinf(a) * r);
}

static bool dash_is_safe(BbPlayer* p, V3 dir, float charge, int target) {
    float L = 1.0f + 3.8f * charge;
    V3 end = v3_add(p->pos, v3_scale(dir, L));
    if (bb_supported_safe(end.x, end.z)) return true;
    if (target >= 0) {
        V3 to = flat(v3_sub(bb.pl[target].pos, p->pos));
        float along = v3_dot(to, dir);
        float off = v3_len(v3_sub(to, v3_scale(dir, along)));
        if (along > 0 && along < L && off < BB_TUBE_R * 1.6f) return true;
    }
    return false;
}

static void begin_charge(int i, const Skill* k, float dist, BbInput* out) {
    Brain* b = &s_br[i];
    const Behave* w = &BH[bb.pers[i]];
    b->mode = AI_CHARGE;
    b->mode_t = 0;
    float c = clampf((dist - 1.0f) / 4.2f + 0.25f + w->charge_bias, 0.2f, 1.0f);
    // quick jabs against someone who is open right now
    if (b->target >= 0 && vulnerable(&bb.pl[b->target]) && dist < 3.0f) c = minf(c, 0.45f);
    b->charge_goal = clampf(c + gauss() * k->charge_err, 0.1f, 1.0f);
    b->go_power = b->charge_goal > 0.9f && rng_f(&bb.rng) < w->power_p;
    // the release moment: inside the power window, smeared by skill
    b->release_at = b->go_power ? BB_CHARGE_T + BB_POWER_WIN * 0.5f + gauss() * k->time_err
                                : b->charge_goal * BB_CHARGE_T + fabsf(gauss()) * k->time_err * 0.5f;
    b->aim_err = gauss() * k->aim_err;
    out->a = true;
}

static void decide(int i, const Skill* k) {
    Brain* b = &s_br[i];
    BbPlayer* p = &bb.pl[i];
    const Behave* w = &BH[bb.pers[i]];

    if (b->daydream > 0) return;
    if (k->daydream_p > 0 && !p->charging && rng_f(&bb.rng) < k->daydream_p) {
        b->daydream = rng_range(&bb.rng, 0.8f, 1.8f);
        float a = rng_range(&bb.rng, 0, TAU_F);
        b->roam_goal = v3(cosf(a) * 3.0f, BB_DECK_Y, sinf(a) * 3.0f);
        b->mode = AI_ROAM;
        return;
    }
    if (p->lip_t > 0 || p->edge_d < k->margin) {
        b->mode = AI_RECOVER;
        V3 in = p->lip_t > 0 ? p->lip_in : p->edge_away;
        b->goal = v3_add(p->pos, v3_scale(in, k->margin + 1.2f));
        b->mode_t = 0;
        return;
    }
    if (bb.wave.state == 1 && bb.wave.t < 2.2f && k->safe_p > 0.5f) {
        b->mode = AI_ROAM;
        b->roam_goal = v3_scale(bb.wave.dir, -2.2f);
        b->roam_t = 1.0f;
        return;
    }
    if (b->mode == AI_CHARGE && p->charging) return;
    if (b->mode == AI_DODGE && b->mode_t < 0.45f) return;
    // test hook: nobody attacks, so every round runs to the shrinking core
    if (bb_pacifist) { b->mode = AI_ROAM; b->target = -1; return; }

    int t = pick_target(i);
    if (t != b->target) b->mode_t = 0;
    b->target = t;
    if (t < 0) { b->mode = AI_ROAM; return; }
    BbPlayer* o = &bb.pl[t];
    float d = v3_dist_xz(p->pos, o->pos);
    bool open = vulnerable(o);
    float want = w->aggro * (open ? 1.8f : 1.0f);
    if ((d > w->engage_r && !open) || rng_f(&bb.rng) > want) { b->mode = AI_ROAM; return; }
    b->mode = AI_LINEUP;
}

static void lineup(int i, const Skill* k, BbInput* out) {
    Brain* b = &s_br[i];
    BbPlayer* p = &bb.pl[i];
    BbPlayer* o = &bb.pl[b->target];
    V3 push = v3_scale(o->edge_away, -1);
    V3 to = flat(v3_sub(o->pos, p->pos));
    float d = v3_len(to);
    // someone who keeps bracing gets walked down and spun, not dashed into (better players learn it faster)
    bool bracer = o->brace || (bb.time - o->brace_seen < 4.0f && o->brace_seen > 0);
    if (bracer && p->spin_cd <= 0.4f && rng_f(&bb.rng) < 0.35f + 0.3f * bb.skill[i] && d < 4.0f) {
        b->aim_want = v3_add(o->pos, v3_scale(push, 0.4f));
        if (d < BB_TUBE_R * 2 + 0.5f && p->spin_cd <= 0) out->shake = true;
        return;
    }
    V3 dir = d > 1e-3f ? v3_scale(to, 1 / d) : v3(1, 0, 0);
    float ang = acosf(clampf(v3_dot(dir, push), -1, 1));
    bool aligned = ang < k->lineup_tol;
    bool close = d < 2.3f || (vulnerable(o) && d < 3.5f);
    if (hole_between(p->pos, o->pos)) {
        b->aim_want = o->pos;
        return;
    }
    if ((aligned && d < 5.2f) || close || (k->lineup_tol > 1.5f && d < 4.2f)) {
        begin_charge(i, k, d, out);
        b->aim_want = o->pos;
        return;
    }
    // get behind the target, relative to the edge we want to push it toward
    V3 origin = v3_sub(o->pos, v3_scale(push, 2.6f));
    if (!bb_supported_safe(origin.x, origin.z) || bb_edge_dist(origin, NULL) < k->margin + 0.4f)
        origin = v3_lerp(origin, footing(p), 0.6f);
    V3 to_origin = flat(v3_sub(origin, p->pos));
    if (v3_len(to_origin) > 1.0f && v3_dot(v3_norm(to_origin), dir) > 0.6f && d < v3_len(to_origin)) {
        V3 perp = v3(-dir.z, 0, dir.x);
        if (v3_dot(perp, flat(v3_sub(p->pos, o->pos))) < 0) perp = v3_scale(perp, -1);
        origin = v3_add(o->pos, v3_scale(perp, 2.4f));
    }
    b->aim_want = origin;
}

static void charge(int i, const Skill* k, BbInput* out) {
    Brain* b = &s_br[i];
    BbPlayer* p = &bb.pl[i];
    if (b->target < 0 || bb.pl[b->target].state != PS_DECK) {
        b->aim_want = footing(p);
        out->a = p->charging && p->charge < 0.3f;
        if (!p->charging) b->mode = AI_ROAM;
        return;
    }
    BbPlayer* o = &bb.pl[b->target];
    float d = v3_dist_xz(p->pos, o->pos);
    float t_hit = d / (5.0f + 8.0f * maxf(p->charge, 0.3f));
    V3 tp = v3_add(o->pos, v3_scale(flat(o->vel), t_hit * k->lead));
    V3 to = flat(v3_sub(tp, p->pos));
    // aim past the target so the pointer also pulls us into it
    V3 aimp = v3_add(p->pos, rot_y(v3_scale(v3_norm(to), maxf(d + 1.0f, 2.0f)), b->aim_err));
    b->aim_want = aimp;
    if (!p->charging) {
        out->a = true;
        if (b->mode_t > 0.6f) b->mode = AI_LINEUP;
        return;
    }
    V3 cur = flat(v3_sub(p->in.aim, p->pos));
    V3 want = flat(v3_sub(aimp, p->pos));
    float err = acosf(clampf(v3_dot(v3_norm(cur), v3_norm(want)), -1, 1));
    bool ready = p->held_t >= b->release_at && err < 0.22f;
    // a target that just whiffed or got stunned is worth releasing early for
    if (vulnerable(o) && p->charge > 0.35f && err < 0.3f) ready = true;
    bool timeout = b->mode_t > 2.6f;
    out->a = true;
    if (ready || timeout) {
        V3 dir = v3_norm(cur);
        if (rng_f(&bb.rng) < k->safe_p && !dash_is_safe(p, dir, p->charge, b->target)) {
            // let the charge go rather than fly off the raft
            b->brace_hold = 0.12f;
            b->mode = AI_LINEUP;
            return;
        }
        out->a = false;
        // after a dash, take a beat and reset toward the safe middle like a person would
        const Behave* w = &BH[bb.pers[i]];
        b->mode = AI_ROAM;
        b->mode_t = 0;
        b->roam_t = 0.45f + 0.7f * (1 - w->aggro) + rng_range(&bb.rng, 0, 0.3f);
        b->roam_goal = v3_lerp(footing(p), p->pos, 0.25f);
        b->roam_goal.y = BB_DECK_Y;
        b->think = b->roam_t;
    }
}

// incoming dashes: brace with parry timing, or (sharks) flick out of the line
static void threat_watch(int i, const Skill* k, float dt) {
    Brain* b = &s_br[i];
    BbPlayer* p = &bb.pl[i];
    const Behave* w = &BH[bb.pers[i]];
    int from = -1;
    float best_ttc = 9;
    for (int j = 0; j < bb.n; j++) {
        BbPlayer* o = &bb.pl[j];
        if (j == i || o->state != PS_DECK) continue;
        V3 rel = flat(v3_sub(p->pos, o->pos));
        float d = v3_len(rel);
        if (d < 1e-3f) continue;
        V3 n = v3_scale(rel, 1 / d);
        float gap = d - BB_TUBE_R * 2;
        if (o->dash_t > 0) {
            float closing = v3_dot(flat(v3_sub(o->vel, p->vel)), n);
            if (closing > 3.5f) {
                float ttc = gap / closing;
                if (ttc < 0.7f && ttc < best_ttc) { best_ttc = ttc; from = j; }
            }
        } else if (o->charging && o->charge > 0.45f) {
            // a charged rival lining us up: estimate when it would arrive if released now
            V3 oa = v3_norm(flat(v3_sub(o->in.aim, o->pos)));
            if (v3_dot(oa, n) > 0.92f && d < 6.0f) {
                float ttc = 0.25f + gap / (5.0f + 8.0f * o->charge);
                if (ttc < best_ttc) { best_ttc = ttc; from = j; }
            }
        }
    }
    if (from < 0) { b->threat_from = -1; b->threat_handled = false; b->brace_at = -1; return; }
    if (from != b->threat_from) { b->threat_from = from; b->threat_handled = false; }
    if (b->threat_handled) return;
    BbPlayer* o = &bb.pl[from];
    if (o->dash_t > 0) {
        if (b->brace_at < 0) {
            // sharks flick out of the line of a dash with a tap of their own, ideally letting it fly off the edge
            if (p->cooldown <= 0 && !p->charging && best_ttc > 0.12f && rng_f(&bb.rng) < w->dodge_p * (0.3f + 0.7f * k->brace_p)) {
                V3 n = v3_norm(flat(v3_sub(p->pos, o->pos)));
                V3 perp = v3(-n.z, 0, n.x);
                if (v3_dot(perp, p->edge_away) < 0) perp = v3_scale(perp, -1);
                b->mode = AI_DODGE;
                b->mode_t = 0;
                b->goal = v3_add(p->pos, v3_scale(perp, 2.4f));
                b->threat_handled = true;
                return;
            }
            // brace so it lands just before contact (the counter window), error scaled by skill
            if (rng_f(&bb.rng) > minf(1, k->brace_p * w->brace_mul)) { b->threat_handled = true; return; }
            b->brace_at = maxf(0, best_ttc - 0.07f + gauss() * k->time_err);
        }
        b->brace_at -= dt;
        if (b->brace_at <= 0) {
            b->brace_hold = rng_range(&bb.rng, 0.35f, 0.55f);
            b->threat_handled = true;
        }
    }
}

static void swimmer(int i, BbInput* out) {
    Brain* b = &s_br[i];
    BbPlayer* p = &bb.pl[i];
    b->roam_t -= DT;
    if (b->roam_t <= 0) {
        b->roam_t = rng_range(&bb.rng, 1.5f, 3.5f);
        float a = atan2f(p->pos.z, p->pos.x) + rng_range(&bb.rng, -0.4f, 0.4f);
        float r = clampf(bb_outer_radius() + rng_range(&bb.rng, 1.4f, 2.6f), 0, BB_LANE_R - 1);
        b->roam_goal = v3(cosf(a) * r, 0, sinf(a) * r);
    }
    out->aim = b->roam_goal;
    out->a = rng_f(&bb.rng) < 0.004f;
}

void bb_ai_think(int i, float dt, BbInput* out) {
    Brain* b = &s_br[i];
    BbPlayer* p = &bb.pl[i];
    const Skill* k = &SK[clampi(bb.skill[i], 0, 2)];
    const Behave* w = &BH[bb.pers[i]];
    out->a = out->b = out->shake = false;
    if (p->state == PS_SWIM) { swimmer(i, out); return; }
    if (p->state != PS_DECK) { out->aim = p->pos; return; }

    b->think -= dt;
    b->mode_t += dt;
    if (b->daydream > 0) b->daydream -= dt;
    threat_watch(i, k, dt);
    if (b->think <= 0) {
        decide(i, k);
        b->think = k->react * rng_range(&bb.rng, 0.7f, 1.3f);
        if (p->spin_cd <= 0 && !p->charging) {
            for (int j = 0; j < bb.n; j++) {
                BbPlayer* o = &bb.pl[j];
                if (j == i || o->state != PS_DECK) continue;
                float d = v3_dist_xz(p->pos, o->pos);
                if (d > BB_TUBE_R * 2 + 0.55f) continue;
                // a braced rival in reach is exactly what the spin is for
                float want = o->brace ? 0.35f + 0.6f * (bb.skill[i] / 2.0f) : w->spin_p;
                if (p->edge_d < 1.6f) want += 0.25f;
                if (rng_f(&bb.rng) < want) out->shake = true;
            }
        }
    }

    switch (b->mode) {
        case AI_RECOVER:
            b->aim_want = b->goal;
            if (p->charging) out->a = !(v3_dot(v3_norm(flat(v3_sub(p->in.aim, p->pos))), v3_norm(flat(v3_sub(b->goal, p->pos)))) > 0.8f);
            if (p->edge_d > k->margin + 0.6f && p->lip_t <= 0) b->mode = AI_ROAM;
            break;
        case AI_DODGE:
            b->aim = b->aim_want = b->goal;
            out->a = !p->charging && b->mode_t < 0.1f;
            if (b->mode_t > 0.5f) b->mode = AI_ROAM;
            break;
        case AI_LINEUP:
            if (b->target < 0 || bb.pl[b->target].state != PS_DECK) { b->mode = AI_ROAM; break; }
            lineup(i, k, out);
            break;
        case AI_CHARGE:
            charge(i, k, out);
            break;
        default: {
            if (b->daydream > 0 || b->roam_t > 0) {
                b->roam_t -= dt;
                b->aim_want = b->roam_goal;
            } else {
                // idle drift: turtles hug the middle, sharks circle the field at range
                float r = w->home_r;
                // sharks circle, but never where one clean hit would finish them
                if (bb.pers[i] == PERS_SHARK) r = clampf(bb_outer_radius() * (bb_on_deck_count() <= 2 ? 0.26f : 0.36f), 1.0f, 2.6f);
                float a = bb.time * (bb.pers[i] == PERS_SHARK ? 0.55f : 0.3f) * b->orbit + i * 1.7f;
                b->aim_want = v3(cosf(a) * r, BB_DECK_Y, sinf(a) * r);
                if (!bb_supported_safe(b->aim_want.x, b->aim_want.z)) b->aim_want = v3_add(p->pos, v3_scale(p->edge_away, 1.5f));
            }
            if (p->charging) out->a = p->charge < 0.25f;
            break;
        }
    }

    if (bb.wave.state == 1) {
        float s = -34.0f + 13.0f * bb.wave.t;
        if (fabsf(s) < 6 && rng_f(&bb.rng) < k->brace_p * 0.08f) b->brace_hold = 0.6f;
    }
    if (b->brace_hold > 0) {
        b->brace_hold -= dt;
        out->b = true;
        out->a = false;
    }
    if (bb_pacifist) out->a = out->b = out->shake = false;

    if (!p->charging) b->aim_want = way_round(p->pos, b->aim_want);
    float rate = bb.setup.human[i] ? 60.0f : k->ptr_rate;
    b->aim.x = approach(b->aim.x, b->aim_want.x, rate);
    b->aim.z = approach(b->aim.z, b->aim_want.z, rate);
    b->aim.y = BB_DECK_Y;
    out->aim = b->aim;
}

// test bot: eases a screen pointer toward the brain's aim and presses buttons on the real pad
void bb_bot_drive(int i, const BbInput* want, u32 extra) {
    Brain* b = &s_br[i];
    int pad = bb.setup.pad[i];
    V3 aimw = want->aim;
    if (bb.pl[i].state == PS_SWIM) aimw.y = 0;
    float tx, ty;
    if (!bb_project(aimw, &tx, &ty)) { tx = b->bx; ty = b->by; }
    if (!b->bot_init) { b->bx = tx; b->by = ty; b->bvx = b->bvy = 0; b->bot_init = true; }
    float w = 9.0f + 3.0f * clampi(bb.skill[i], 0, 2);
    b->bvx += (w * w * (tx - b->bx) - 2 * w * b->bvx) * DT;
    b->bvy += (w * w * (ty - b->by) - 2 * w * b->bvy) * DT;
    b->jx = b->jx * 0.9f + rng_range(&bb.rng, -1, 1) * (1.5f - 0.4f * bb.skill[i]);
    b->jy = b->jy * 0.9f + rng_range(&bb.rng, -1, 1) * (1.5f - 0.4f * bb.skill[i]);
    b->bx = clampf(b->bx + b->bvx * DT, 4, UI_W - 4);
    b->by = clampf(b->by + b->bvy * DT, 4, UI_H - 4);
    sim_point(pad, b->bx + b->jx, b->by + b->jy);
    u32 held = extra;
    if (want->a) held |= BTN_A;
    if (want->b) held |= BTN_B;
    sim_hold(pad, held);
    if (want->shake) sim_shake(pad);
}
