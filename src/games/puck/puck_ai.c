// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// pier puck cpu: reads the table through a reaction delay, moves a "hand" with a speed limit
// and a tremor, and plays one of four personalities. the autotest bot is the same brain
#include "puck.h"

const char* const STYLE_NAME[ST_COUNT] = {"The Wall", "Sniper", "Rusher", "Trickster"};

typedef struct {
    float react;      // seconds of stale information
    float hand;       // how fast the hand can move the pointer, u/s
    float err;        // aim error, radians (1 sd)
    float think;      // seconds between fresh decisions
    float tremor;     // pointer noise, units
    float read;       // how well it reads where the puck will be (0..1)
} Skill;

static const Skill SKILLS[3] = {
    {0.30f, 2.6f, 0.20f, 0.45f, 0.012f, 0.45f},
    {0.20f, 4.4f, 0.10f, 0.28f, 0.007f, 0.75f},
    {0.13f, 6.5f, 0.045f, 0.16f, 0.004f, 0.95f},
};

typedef struct {
    float home;       // resting depth in front of the goal
    float attack;     // appetite for leaving home to strike (0..1)
    float bank;       // chance a shot is a bank
    float lunge;      // chance to lunge on a strike
    float heavy;      // chance to plant for power on a slow puck
    float feint;      // chance a wind-up starts with a fake to one side
    float corner;     // how far it aims into the side of the mouth the guard is not covering
} Style;

static const Style STYLES[ST_COUNT] = {
    {0.22f, 0.36f, 0.15f, 0.05f, 0.50f, 0.00f, 0.20f},   // wall
    {0.30f, 0.70f, 0.42f, 0.12f, 0.45f, 0.08f, 0.55f},   // sniper
    {0.40f, 0.95f, 0.20f, 0.45f, 0.15f, 0.05f, 0.15f},   // rusher
    {0.34f, 0.75f, 0.32f, 0.25f, 0.20f, 0.38f, 0.80f},   // trickster
};

typedef struct {
    Rng rng;
    const Skill* k;
    const Style* st;
    int defend, attack_mask;
    V2 hand, goal_c, att_c, fwd;
    float think_t, aim_err, bank_side, feint_t, feint_side;
    bool bank_now, heavy_now, lunge_armed, keen;
    int target_puck;
} Brain;

static Brain s_b[MAX_MALLETS];
Snap g_hist[HIST];
int g_hist_head;

static float gauss(Rng* r) {
    float a = rng_f(r) + rng_f(r) + rng_f(r) - 1.5f;
    return a * 2.0f;
}

void ai_init(int slot, int defend_goal, int attack_mask, int skill, int style, u32 seed) {
    Brain* b = &s_b[slot];
    memset(b, 0, sizeof *b);
    b->rng.s = seed * 2654435761u + (u32)slot * 40503u + 17u;
    b->k = &SKILLS[clampi(skill, 0, 2)];
    b->st = &STYLES[clampi(style, 0, ST_COUNT - 1)];
    b->defend = defend_goal;
    b->attack_mask = attack_mask;
    const Goal* gd = &g_ph.t.goal[defend_goal];
    b->goal_c = gd->c;
    b->att_c = v2_scale(gd->c, -1);
    for (int g = 0; g < g_ph.t.ngoal; g++)
        if (attack_mask & (1 << g)) b->att_c = g_ph.t.goal[g].c;
    b->fwd = v2_scale(gd->out, -1);
    b->hand = g_ph.mal[slot].p;
    b->target_puck = -1;
}

void ai_reset_hand(int slot, V2 at) { s_b[slot].hand = at; }

static const Snap* seen(const Brain* b) {
    int lag = clampi((int)(b->k->react * 60 + 0.5f), 0, HIST - 1);
    return &g_hist[(g_hist_head - lag + HIST) % HIST];
}

static float fold(float v, float r) {
    for (int k = 0; k < 6 && (v > r || v < -r); k++) v = v > r ? 2 * r - v : -2 * r - v;
    return v;
}

// straight-line glide with the rails folded in
static V2 predict(V2 p, V2 v, float t) {
    V2 q = v2_add(p, v2_scale(v, t));
    return v2(fold(q.x, HL - PUCK_R), fold(q.z, HW - PUCK_R));
}

// the most open goal to shoot at: the one whose nearest defender stands furthest off its line
static V2 pick_target(Brain* b, V2 from) {
    V2 best = b->att_c;
    float bs = -1e9f;
    for (int g = 0; g < g_ph.t.ngoal; g++) {
        if (!(b->attack_mask & (1 << g))) continue;
        const Goal* G = &g_ph.t.goal[g];
        float guard = 1e9f;
        for (int k = 0; k < g_ph.nmal; k++) {
            V2 d = v2_sub(g_ph.mal[k].p, G->c);
            if (v2_dot(d, G->out) < 0) guard = minf(guard, v2_len(d));
        }
        float score = minf(guard, 1.5f) - v2_len(v2_sub(G->c, from)) * 0.3f + rng_f(&b->rng) * 0.3f;
        if (score > bs) bs = score, best = G->c;
    }
    return best;
}

// shift the aim along the goal mouth, away from whoever guards it
static V2 open_side(const Brain* b, int self, V2 aim) {
    float gd = 1e9f;
    V2 guard = aim;
    for (int k = 0; k < g_ph.nmal; k++) {
        if (k == self) continue;
        float d = v2_len(v2_sub(g_ph.mal[k].p, aim));
        if (d < gd) gd = d, guard = g_ph.mal[k].p;
    }
    if (gd > 0.9f) return aim;
    float k = b->st->corner * GOAL_HW * 0.6f;
    if (fabsf(aim.x) > fabsf(aim.z)) aim.z += guard.z > aim.z ? -k : k;
    else aim.x += guard.x > aim.x ? -k : k;
    return aim;
}

AiOut ai_update(int slot) {
    Brain* b = &s_b[slot];
    const Mallet* m = &g_ph.mal[slot];
    const Snap* s = seen(b);
    AiOut o = {m->p, false, false};

    // the puck that matters most: the most dangerous one heading home, else the nearest
    int pick = -1;
    float best = 1e9f;
    for (int i = 0; i < MAX_PUCKS; i++) {
        if (!(s->live & (1 << i))) continue;
        float toward = -v2_dot(s->v[i], b->fwd);
        float d = v2_len(v2_sub(s->p[i], b->goal_c));
        float score = d - (toward > 0 ? toward * 0.25f : 0);
        if (score < best) best = score, pick = i;
    }
    V2 home = v2_add(b->goal_c, v2_scale(b->fwd, b->st->home + 0.05f));
    V2 want = home;
    b->think_t -= DT;
    if (b->think_t <= 0) {
        b->think_t = b->k->think * rng_range(&b->rng, 0.7f, 1.3f);
        b->aim_err = gauss(&b->rng) * b->k->err;
        b->bank_now = rng_f(&b->rng) < b->st->bank;
        b->bank_side = rng_f(&b->rng) < 0.5f ? -1.0f : 1.0f;
        b->heavy_now = rng_f(&b->rng) < b->st->heavy;
        b->lunge_armed = rng_f(&b->rng) < b->st->lunge;
        // free-for-all rewards going for it: three goals, one guard each
        b->keen = rng_f(&b->rng) < 0.1f + b->st->attack + (g_mode == MODE_FFA ? 0.3f : 0);
        if (pick >= 0) b->att_c = pick_target(b, s->p[pick]);
        if (rng_f(&b->rng) < b->st->feint) {
            b->feint_t = 0.24f;
            b->feint_side = rng_f(&b->rng) < 0.5f ? -1.0f : 1.0f;
        }
    }
    if (pick >= 0) {
        V2 P = s->p[pick], V = s->v[pick];
        float depth = v2_dot(v2_sub(P, b->goal_c), b->fwd);   // how far up the table from our goal
        float toward = -v2_dot(V, b->fwd);
        bool ours = zone_contains(&m->zone, P, m->r + PUCK_R + 0.02f);
        // guard: stand on the line between the puck and the goal
        V2 gp = v2_norm(v2_sub(P, b->goal_c));
        want = v2_add(b->goal_c, v2_scale(gp, b->st->home + 0.08f));
        if (toward > 0.6f) {
            // incoming: meet it where it will cross the guard line
            float line = b->st->home * 0.8f + 0.1f;
            float t = (depth - line) / maxf(toward, 0.1f);
            V2 q = predict(P, V, maxf(t, 0) * b->k->read);
            V2 tgt = v2_add(b->goal_c, v2_scale(b->fwd, line));
            tgt.z = clampf(q.z, -GOAL_HW - 0.12f, GOAL_HW + 0.12f);
            want = tgt;
        }
        float spd = v2_len(V);
        bool strike = ours && (toward < 1.2f || spd < 1.5f) && b->keen;
        if (ours && spd < 0.6f) strike = true;
        if (strike) {
            float dist = v2_len(v2_sub(P, m->p));
            float tr = dist / (MALLET_VMAX * 0.7f) * b->k->read;
            V2 Pp = predict(P, V, tr);
            V2 aim = open_side(b, slot, b->att_c);
            if (b->bank_now) {
                // bank: aim at the goal's image through a rail running toward it
                if (fabsf(aim.x) > fabsf(aim.z)) aim.z = b->bank_side * (2 * (HW - PUCK_R)) - aim.z;
                else aim.x = b->bank_side * (2 * (HL - PUCK_R)) - aim.x;
            }
            V2 dir = v2_norm(v2_sub(aim, Pp));
            float ca = cosf(b->aim_err), sa = sinf(b->aim_err);
            dir = v2(dir.x * ca - dir.z * sa, dir.x * sa + dir.z * ca);
            float R = m->r + PUCK_R;
            V2 behind = v2_sub(Pp, v2_scale(dir, R + 0.03f));
            V2 rel = v2_sub(m->p, Pp);
            if (v2_dot(rel, dir) > -R * 0.3f) {
                // on the wrong side of the puck: swing round it, not through it
                float side = v2_cross(dir, rel) >= 0 ? 1.0f : -1.0f;
                want = v2_add(v2_sub(Pp, v2_scale(dir, R + 0.06f)), v2_scale(v2_perp(dir), side * (R + 0.05f)));
            } else if (b->feint_t > 0 && spd < 0.9f) {
                // only a loose puck leaves time to sell a fake
                b->feint_t -= DT;
                want = v2_add(behind, v2_scale(v2_perp(dir), b->feint_side * 0.12f));
            } else {
                V2 to = v2_norm(v2_sub(Pp, m->p));
                if (v2_dot(to, dir) > 0.93f) {
                    want = v2_add(Pp, v2_scale(dir, 0.35f));
                    o.heavy = b->heavy_now && spd < 0.8f;
                    o.lunge = b->lunge_armed && dist < 0.32f && m->lunge_cd <= 0;
                } else {
                    want = behind;
                }
            }
        }
    }
    want = zone_clamp(&m->zone, want);
    // the hand: speed-limited and a little unsteady
    V2 d = v2_sub(want, b->hand);
    float l = v2_len(d), step = b->k->hand * DT;
    if (l > step) d = v2_scale(d, step / l);
    b->hand = v2_add(b->hand, d);
    o.target = v2_add(b->hand, v2(gauss(&b->rng) * b->k->tremor, gauss(&b->rng) * b->k->tremor));
    return o;
}
