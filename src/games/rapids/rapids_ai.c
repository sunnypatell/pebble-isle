// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// cpu crews: four personalities that read the river differently, on top of three skill levels.
// they see what a player sees (rocks ahead, the rafts around them), react late, misjudge and
// sometimes simply stop paddling for a moment
#include "rapids.h"

const char* const STYLE_NAME[STYLE_COUNT] = {"clean", "bully", "gates", "risk"};

typedef struct {
    int style, skill;
    Rng rng;
    float react_t;                   // until the next look at the river
    float tgt_d;                     // planned offset across the channel
    float wander, wander_v;          // slow steering error
    float timing;                    // this stroke's timing error
    float lapse_t;                   // a moment of not paddling
    float back_t;
    float panic_t;                   // mashing after a fright
    int victim;
    float last_hits;
} Ai;

static Ai s_ai[MAX_RAFTS];

// per skill: reaction, timing spread, wander, lapses per second, look-ahead base and gain
static const float REACT[3] = {0.5f, 0.26f, 0.14f};
static const float TIMING[3] = {0.2f, 0.075f, 0.035f};
static const float WANDER[3] = {1.4f, 0.55f, 0.22f};
static const float LAPSE[3] = {0.11f, 0.03f, 0.01f};
static const float LOOK0[3] = {3.8f, 4.8f, 5.6f};
static const float LOOKK[3] = {0.55f, 0.75f, 0.95f};
// where in the sweet window (0.46..0.86 s after the last stroke) each skill aims its next stroke
static const float CADENCE[3] = {0.63f, 0.57f, 0.535f};

void ai_reset(int i, int style, int skill, u32 seed) {
    Ai* a = &s_ai[i];
    memset(a, 0, sizeof *a);
    a->style = style;
    a->skill = clampi(skill, 0, 2);
    a->rng.s = seed * 2654435761u + 0x51ed27u + (u32)i * 977u;
    if (!a->rng.s) a->rng.s = 1;
    a->victim = -1;
    a->tgt_d = g_raft[i].d;
}

static float leader_s(int except) {
    float best = -1e9f;
    for (int j = 0; j < g_nraft; j++)
        if (j != except && g_raft[j].s > best) best = g_raft[j].s;
    return best;
}

// the straight path to (s1, d1) passes too close to a rock: nudge d1 to the side with room
static float avoid_rocks(const Raft* r, float s1, float d1, float margin) {
    const Course* C = &g_crs;
    V3 a = r->p, b = crs_point(s1, d1);
    float ax = b.x - a.x, az = b.z - a.z, len2 = ax * ax + az * az;
    for (int k = 0; k < C->nrock; k++) {
        const Rock* rk = &C->rock[k];
        if (rk->s < r->s - 1 || rk->s > s1 + 1) continue;
        float t = saturate(((rk->x - a.x) * ax + (rk->z - a.z) * az) / maxf(len2, 1e-3f));
        float px = a.x + ax * t - rk->x, pz = a.z + az * t - rk->z;
        float dist = sqrtf(px * px + pz * pz), need = rk->r + RAFT_R + margin;
        if (dist < need) {
            // push the aim past the rock on whichever side it already leans
            float side = (d1 - rk->d) >= 0 ? 1.0f : -1.0f;
            if (fabsf(d1 - rk->d) < 0.2f) side = rk->d > 0 ? -1.0f : 1.0f;
            d1 = rk->d + side * (need + 0.3f);
        }
    }
    return d1;
}

AiOut ai_update(int i) {
    Ai* a = &s_ai[i];
    Raft* r = &g_raft[i];
    AiOut o = {r->p.x + sinf(r->yaw) * 4, r->p.z + cosf(r->yaw) * 4, false, false};
    int sk = a->skill;
    CSample c;
    crs_sample(r->s, &c);
    // how far ahead of everyone else (pace management keeps races close without cheating)
    float lead = g_nraft > 1 ? r->s - leader_s(i) : 0.0f;
    float relax = lead > 10.0f ? 1.0f : 0.0f, push = lead < -10.0f ? 1.0f : 0.0f;

    a->react_t -= DT;
    if (a->react_t <= 0) {
        a->react_t = REACT[sk] * rng_range(&a->rng, 0.7f, 1.3f);
        float look = LOOK0[sk] + LOOKK[sk] * r->speed;
        float s1 = r->s + look;
        int line = a->style == STYLE_GATES ? LINE_GATES : a->style == STYLE_RISK ? LINE_RISKY : LINE_CLEAN;
        if (sk == 0 && line == LINE_RISKY) line = LINE_CLEAN;
        if (push > 0 && a->style != STYLE_GATES) line = LINE_RISKY;
        float d1 = crs_line(line, s1);
        // the bully leans on whoever is alongside, and sits in front of whoever is right behind
        if (a->style == STYLE_BULLY) {
            a->victim = -1;
            for (int j = 0; j < g_nraft; j++) {
                if (j == i || g_raft[j].scoop_t > 0 || g_raft[j].finished) continue;
                float ds = g_raft[j].s - r->s;
                if (ds > -1.5f && ds < 3.5f && fabsf(g_raft[j].d - r->d) < 4.0f) {
                    a->victim = j;
                    d1 = lerpf(d1, g_raft[j].d + (g_raft[j].d > r->d ? -0.6f : 0.6f), 0.7f);
                    break;
                }
                if (ds < -1.0f && ds > -4.0f && fabsf(g_raft[j].d - r->d) < 2.5f) d1 = lerpf(d1, g_raft[j].d, 0.5f);
            }
        }
        float margin = a->style == STYLE_RISK ? 0.2f : sk == 0 ? 0.9f : 0.5f;
        CSample c1;
        crs_sample(s1, &c1);
        d1 = clampf(d1, -c1.hw + 1.1f, c1.hw - 1.1f);
        d1 = avoid_rocks(r, s1, d1, margin);
        a->tgt_d = clampf(d1, -c1.hw + 1.0f, c1.hw - 1.0f);
        // a wandering misjudgement, larger for the easy crews
        a->wander_v += rng_range(&a->rng, -1, 1) * WANDER[sk] * (1 + relax);
        a->wander_v *= 0.6f;
    }
    a->wander = clampf(a->wander + a->wander_v * DT, -WANDER[sk] * 1.6f, WANDER[sk] * 1.6f);
    a->wander *= 1.0f - 0.4f * DT;
    float look = LOOK0[sk] + LOOKK[sk] * r->speed;
    V3 tp = crs_point(r->s + look, a->tgt_d + a->wander);
    o.aim_x = tp.x;
    o.aim_z = tp.z;
    float want = atan2f(tp.x - r->p.x, tp.z - r->p.z);
    float err = wrap_pi(want - r->yaw);

    // human error: a lapse (no paddling, lazy steering) now and then; a fright after a hard hit
    if (a->lapse_t > 0) a->lapse_t -= DT;
    else if (rng_f(&a->rng) < LAPSE[sk] * (1 + relax * 2) * DT) a->lapse_t = rng_range(&a->rng, 0.5f, 1.3f);
    if (r->rock_hits > a->last_hits) {
        a->last_hits = (float)r->rock_hits;
        if (sk == 0 && rng_f(&a->rng) < 0.5f) a->panic_t = rng_range(&a->rng, 0.6f, 1.2f);
    }
    a->panic_t = maxf(0, a->panic_t - DT);

    // back-paddle for tight turns, or to check speed with a rock dead ahead
    bool rock_ahead = false;
    float fx = sinf(r->yaw), fz = cosf(r->yaw);
    for (int k = 0; k < g_crs.nrock; k++) {
        const Rock* rk = &g_crs.rock[k];
        if (rk->s < r->s || rk->s > r->s + 4.5f) continue;
        float rx = rk->x - r->p.x, rz = rk->z - r->p.z;
        float al = rx * fx + rz * fz, la = fabsf(rx * fz - rz * fx);
        if (al > 0 && al < 1.2f + r->speed * 0.5f && la < rk->r + RAFT_R * 0.8f) rock_ahead = true;
    }
    a->back_t -= DT;
    if (fabsf(err) > (sk == 2 ? 0.85f : 1.1f) || (rock_ahead && sk > 0 && r->speed > 3.0f)) a->back_t = 0.25f;
    o.back = a->back_t > 0 && a->lapse_t <= 0;

    // strokes on rhythm, with this crew's timing spread; hard crews boof every lip
    if (a->lapse_t <= 0 && !o.back && !r->air) {
        float ideal = CADENCE[sk] + a->timing + relax * 0.1f - push * 0.03f;
        bool turn_first = fabsf(err) > 0.9f;
        if (a->panic_t > 0) o.stroke = r->stroke_t > 0.14f && rng_f(&a->rng) < 0.5f;
        else if (!turn_first && r->stroke_t >= ideal) o.stroke = true;
        for (int k = 0; k < g_crs.ndrop; k++) {
            float ds = g_crs.drop[k].s - r->s;
            float lead_t = ds / maxf(r->speed, 1.0f);
            if (sk >= 1 && lead_t > 0 && lead_t < (sk == 2 ? 0.16f : 0.1f) && r->stroke_t > 0.3f) o.stroke = true;
        }
        if (o.stroke) a->timing = rng_range(&a->rng, -1, 1) * TIMING[sk] * (1 + relax);
    }
    // the gate collector and the clean line both peel out of eddies when they are good enough
    if (sk == 2 && r->eddy_charge > 0.4f && r->stroke_t > 0.35f && !o.back) o.stroke = true;
    return o;
}
