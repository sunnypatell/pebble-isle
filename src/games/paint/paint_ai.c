// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// cpus and the autotest bot share one brain driving a virtual remote (eased pointer plus presses);
// the bot routes it through sim_* so the real input path runs. style picks goals, skill execution
#include "paint.h"
#include "../../core/input.h"

#include <stdio.h>

typedef struct {
    float think_min, think_max;   // seconds between goal decisions
    float react;                  // delay before acting on a decision
    float aim_sigma;              // aim error in units at mid range
    float hand_w;                 // pointer spring frequency (rad/s)
    float press_tol;              // how close (ui px) the pointer must be before pressing
    float bomb_check;             // seconds between throw evaluations
    float min_ink;                // only throws with at least this much ink
    float splat_min;              // fraction of a perfect splat a throw must be worth
    float dodge;                  // chance to notice an incoming bomb
    float pickup_range;
    float noise;                  // randomness in region choice
    float dash_rate;              // dashes per second on long straight runs
    float lead;                   // how well it leads moving targets
    float loop_skill;             // chance per think that a lasso actually commits to a loop
    float eager;                  // chance to take a good throw when one is found
    float dash_dist;              // shortest straight run worth a dash
} Skill;

static const Skill SK[3] = {
    {1.0f, 1.6f, 0.6f, 1.15f, 4.6f, 46, 0.8f, 0.92f, 0.45f, 0.1f, 3.5f, 0.7f, 0.1f, 0.0f, 0.25f, 0.45f, 4.5f},
    {0.55f, 0.9f, 0.34f, 0.55f, 7.5f, 26, 0.42f, 0.5f, 0.32f, 0.45f, 6.5f, 0.2f, 0.5f, 0.6f, 0.9f, 0.85f, 3.5f},
    {0.3f, 0.5f, 0.19f, 0.2f, 10.5f, 12, 0.2f, 0.34f, 0.24f, 0.8f, 9.0f, 0.07f, 1.4f, 0.95f, 0.9f, 1.0f, 2.5f},
};

typedef struct {
    const char* name;
    float w_enemy;       // rival paint relative to open floor
    float crowd;         // region score near rivals (<1 avoids them, >1 seeks them)
    float hit_bonus;     // extra value for landing a bomb on a rival
    float throw_min, throw_max;
    float lead_mul;
    float keep_away;     // stays at least this far from rivals
    float chase;         // chance per decision to hunt a rival for a dash-bump
    float loop;          // chance per decision to run an encircling loop
    float roller_love;
    float burst_need;    // how juicy a splash burst must be
} Arch;

#define ARCH_ALLROUND ARCH_COUNT   // the test bot: a bit of everything so every verb gets exercised
static const Arch AR[ARCH_COUNT + 1] = {
    {"Painter", 1.0f, 0.9f, 30, 2.4f, 6.5f, 0.7f, 0.0f, 0.0f, 0.0f, 1.0f, 330},
    {"Brawler", 1.3f, 1.0f, 90, 1.8f, 6.0f, 0.9f, 0.0f, 0.35f, 0.0f, 1.0f, 250},
    {"Sniper", 1.15f, 1.0f, 60, 4.0f, 7.0f, 0.8f, 2.2f, 0.0f, 0.0f, 1.0f, 380},
    {"Lasso", 1.05f, 0.75f, 40, 2.2f, 6.5f, 0.8f, 0.0f, 0.0f, 0.95f, 1.4f, 300},
    {"All-rounder", 1.2f, 0.85f, 70, 2.0f, 6.8f, 1.0f, 0.0f, 0.05f, 0.2f, 1.4f, 300},
};

const char* ai_arch_name(int arch) { return AR[clampi(arch, 0, ARCH_COUNT)].name; }

enum { HAND_NAV, HAND_AIM, HAND_DODGE, HAND_BUMP };
enum { GOAL_REGION, GOAL_PICKUP, GOAL_CHASE, GOAL_LOOP };

typedef struct {
    int skill, arch;
    Rng rng;
    float think_t, bomb_t, react_t, mode_t, dodge_cd, idle_t, idle_next, stuck_t, super_t, goal_t, chase_cd;
    int goal, goal_pk, goal_reg, chase;
    float gx, gz;
    float path[16 * 2];
    int np, ip;
    float hx, hy, hvx, hvy;
    bool hand_ready;
    int mode;
    float aim_x, aim_z, dodge_x, dodge_z;
    bool dodge_dash;
    int press_frames;
    u32 press_btn;
    bool want_super;
    float last_x, last_z;
} Brain;

static Brain s_b[MAX_PLAYERS];

static inline V3 W(float x, float z) { return arena_to_world(g_pg.org, x, 0, z); }
static inline float d2(float ax, float az, float bx, float bz) { return (ax - bx) * (ax - bx) + (az - bz) * (az - bz); }
static float gauss(Rng* r) { return (rng_f(r) + rng_f(r) + rng_f(r) - 1.5f) * 1.41f; }

void ai_init(int slot, int skill, int arch, u32 seed) {
    Brain* b = &s_b[slot];
    memset(b, 0, sizeof *b);
    b->skill = clampi(skill, 0, 2);
    b->arch = clampi(arch, 0, ARCH_COUNT);
    b->rng.s = seed * 2246822519u + (u32)slot * 3266489917u + 1;
    b->goal_pk = -1;
    b->goal_reg = -1;
    b->chase = -1;
    b->hx = UI_W * 0.5f;
    b->hy = UI_H * 0.5f;
    b->idle_next = rng_range(&b->rng, 5, 9);
    b->think_t = rng_range(&b->rng, 0.05f, 0.4f) + SK[b->skill].react;
}

static bool project(float x, float z, float* ux, float* uy) { return gfx_project(W(x, z), ux, uy); }

static void set_path(Brain* b, const Player* p, float gx, float gz) {
    nav_free_point(&gx, &gz);
    b->gx = gx;
    b->gz = gz;
    b->np = nav_path(p->x, p->z, gx, gz, b->path, 16);
    b->ip = 0;
    if (b->np <= 0) { b->path[0] = gx; b->path[1] = gz; b->np = 1; }
}

static bool holds_loot(const Player* o) { return o->mega > 0 || o->roller_t > 1.5f || o->sneak_t > 1.5f; }

// a lasso run: a ring of waypoints around open floor that starts and ends on our own paint
static bool plan_loop(int slot, Brain* b, const Player* p) {
    float best = 0, bx = 0, bz = 0, br = 2.0f;
    for (int k = 0; k < 7; k++) {
        float a = rng_range(&b->rng, 0, TAU_F), d = rng_range(&b->rng, 1.6f, 3.6f);
        float r = rng_range(&b->rng, 1.5f, 1.85f);
        float cx = p->x + cosf(a) * d, cz = p->z + sinf(a) * d;
        if (arena_sdf(cx, cz) > -(r + 0.7f)) continue;
        bool ok = true;
        for (int j = 0; j < 10 && ok; j++) {
            float t = TAU_F * j / 10;
            if (obstacles_sdf(cx + cosf(t) * r, cz + sinf(t) * r) < PEB_R + 0.25f) ok = false;
        }
        for (int j = 0; j < g_pg.n && ok; j++)
            if (j != slot && d2(g_pg.pl[j].x, g_pg.pl[j].z, cx, cz) < (r + 1) * (r + 1)) ok = false;
        if (!ok) continue;
        float v = grid_splat_value(cx, cz, r, slot, AR[b->arch].w_enemy, g_pg.leader);
        if (v > best) { best = v; bx = cx; bz = cz; br = r; }
    }
    if (best < 70) return false;
    // start on the ring point nearest to us, go all the way round and a good step past the start, so it closes
    float a0 = atan2f(p->z - bz, p->x - bx), dir = rng_f(&b->rng) < 0.5f ? 1.0f : -1.0f;
    b->np = 0;
    for (int j = 0; j <= 13 && b->np < 16; j++) {
        float t = a0 + dir * TAU_F * j / 11.5f;
        b->path[b->np * 2] = bx + cosf(t) * br * 1.05f;
        b->path[b->np * 2 + 1] = bz + sinf(t) * br * 1.05f;
        b->np++;
    }
    b->ip = 0;
    b->gx = b->path[(b->np - 1) * 2];
    b->gz = b->path[(b->np - 1) * 2 + 1];
    b->goal = GOAL_LOOP;
    b->goal_t = 6.0f;
    return true;
}

static void choose_goal(int slot, Brain* b, const Player* p) {
    const Skill* sk = &SK[b->skill];
    const Arch* ar = &AR[b->arch];
    b->think_t = rng_range(&b->rng, sk->think_min, sk->think_max);
    // hunters go after rivals carrying loot (dash-steal) or just the nearest one
    // hunts come in bursts: after one, a hunter paints for a while instead of shadowing its prey
    if (ar->chase > 0 && b->chase_cd <= 0 && p->dash_cd < 0.6f && rng_f(&b->rng) < ar->chase * (0.5f + 0.5f * b->skill / 2.0f)) {
        int best = -1;
        float bd = 1e9f;
        for (int j = 0; j < g_pg.n; j++) {
            const Player* o = &g_pg.pl[j];
            if (j == slot || o->stun_t > 0 || o->immune_t > 0) continue;
            float d = d2(o->x, o->z, p->x, p->z) * (holds_loot(o) ? 0.35f : 1.0f) * (j == g_pg.leader ? 0.7f : 1.0f);
            if (d < bd && d < 7.5f * 7.5f) { bd = d; best = j; }
        }
        if (best >= 0) {
            b->goal = GOAL_CHASE;
            b->chase = best;
            b->goal_t = 2.6f;
            b->chase_cd = b->skill == 0 ? 7.0f : b->skill == 1 ? 4.5f : 3.0f;
            set_path(b, p, g_pg.pl[best].x, g_pg.pl[best].z);
            return;
        }
    }
    // a loop pays off with room to run and while the ink refills: no bombs fly from one
    float nearest = 1e9f;
    for (int j = 0; j < g_pg.n; j++)
        if (j != slot) nearest = minf(nearest, d2(g_pg.pl[j].x, g_pg.pl[j].z, p->x, p->z));
    if (ar->loop > 0 && p->ink < 0.5f && b->goal != GOAL_LOOP && nearest > 2.4f * 2.4f && rng_f(&b->rng) < ar->loop * sk->loop_skill && plan_loop(slot, b, p)) return;

    float best = -1, bx = p->x, bz = p->z;
    int best_pk = -1, best_reg = -1;
    int leader = g_pg.leader;
    // pickups are worth a detour when nobody else is clearly closer
    for (int k = 0; k < MAX_PICKUPS; k++) {
        const Pickup* pk = &g_pg.pk[k];
        if (!pk->alive) continue;
        float d = sqrtf(d2(pk->x, pk->z, p->x, p->z));
        if (d > sk->pickup_range) continue;
        bool beaten = false;
        for (int j = 0; j < g_pg.n; j++)
            if (j != slot && sqrtf(d2(pk->x, pk->z, g_pg.pl[j].x, g_pg.pl[j].z)) + 1.2f < d) beaten = true;
        if (beaten) continue;
        float val = 520 * (pk->kind == PK_MEGA ? 1 + 0.4f * (ar->hit_bonus / 190) : pk->kind == PK_ROLLER ? ar->roller_love : 1);
        float sc = val / (1 + d / 5.0f);
        if (sc > best) { best = sc; bx = pk->x; bz = pk->z; best_pk = k; }
    }
    // regions: unpainted and rival-owned floor near me, smoothed so big open areas pull harder.
    // a runaway leader draws more of everyone's attention the further ahead they get
    float lead_gap = 0;
    if (leader >= 0 && leader != slot) {
        float second = 0;
        for (int j = 0; j < g_pg.n; j++) if (j != leader) second = maxf(second, g_pg.pct[j]);
        lead_gap = g_pg.pct[leader] - second;
    }
    float lw = 0.1f + 0.1f * saturate(lead_gap / 10.0f);
    static float v[REGN * REGN];
    static u8 lead_heavy[REGN * REGN];
    for (int rz = 0; rz < REGN; rz++)
        for (int rx = 0; rx < REGN; rx++) {
            int c[6];
            grid_region(rx, rz, c);
            int own = c[slot + 1], empty = c[0], enemy = c[5] - own - empty;
            float lv = leader >= 0 && leader != slot ? lw * c[leader + 1] : 0;
            v[rz * REGN + rx] = c[5] < 6 ? 0 : empty + ar->w_enemy * enemy + lv;
            lead_heavy[rz * REGN + rx] = lead_gap > 4 && leader >= 0 && leader != slot && c[leader + 1] * 3 > c[5];
        }
    float rs = 2 * ARENA_HALF / REGN;
    for (int rz = 0; rz < REGN; rz++)
        for (int rx = 0; rx < REGN; rx++) {
            float val = v[rz * REGN + rx];
            if (val <= 0) continue;
            float nb = 0;
            if (rx > 0) nb += v[rz * REGN + rx - 1];
            if (rx < REGN - 1) nb += v[rz * REGN + rx + 1];
            if (rz > 0) nb += v[(rz - 1) * REGN + rx];
            if (rz < REGN - 1) nb += v[(rz + 1) * REGN + rx];
            val += 0.4f * nb;
            float cx = -ARENA_HALF + (rx + 0.5f) * rs, cz = -ARENA_HALF + (rz + 0.5f) * rs;
            float d = sqrtf(d2(cx, cz, p->x, p->z));
            float sc = val / (1 + d / (lead_heavy[rz * REGN + rx] ? 5.0f : 4.5f));
            sc *= 1 + sk->noise * (rng_f(&b->rng) - 0.5f) * 2;
            if (rz * REGN + rx == b->goal_reg) sc *= 1.2f;
            for (int j = 0; j < g_pg.n; j++) {
                if (j == slot) continue;
                float dj = sqrtf(d2(cx, cz, g_pg.pl[j].x, g_pg.pl[j].z));
                if (dj < 3.0f) sc *= ar->crowd;
                if (dj < ar->keep_away) sc *= 0.55f;
            }
            if (sc > best) {
                best = sc;
                bx = cx + rng_range(&b->rng, -0.45f, 0.45f) * rs;
                bz = cz + rng_range(&b->rng, -0.45f, 0.45f) * rs;
                best_pk = -1;
                best_reg = rz * REGN + rx;
            }
        }
    b->goal = best_pk >= 0 ? GOAL_PICKUP : GOAL_REGION;
    b->goal_pk = best_pk;
    b->goal_reg = best_reg;
    b->goal_t = 4.0f;
    set_path(b, p, bx, bz);
}

// picks the most valuable spot to lob a bomb at: open floor, rival paint or a rival itself
static bool choose_throw(int slot, Brain* b, const Player* p) {
    const Skill* sk = &SK[b->skill];
    const Arch* ar = &AR[b->arch];
    float r = p->mega ? MEGA_R : SPLAT_R;
    int leader = g_pg.leader != slot ? g_pg.leader : -1;
    float best = -1, bx = 0, bz = 0;
    float cand[10][2];
    int nc = 0;
    float gd = sqrtf(d2(b->gx, b->gz, p->x, p->z));
    if (gd > ar->throw_min && gd < BOMB_RANGE && b->goal != GOAL_LOOP) { cand[nc][0] = b->gx; cand[nc][1] = b->gz; nc++; }
    while (nc < 8) {
        float a = rng_range(&b->rng, 0, TAU_F), d = rng_range(&b->rng, ar->throw_min, minf(ar->throw_max, BOMB_RANGE - 0.3f));
        cand[nc][0] = p->x + cosf(a) * d;
        cand[nc][1] = p->z + sinf(a) * d;
        nc++;
    }
    for (int k = 0; k < nc; k++) {
        float x = cand[k][0], z = cand[k][1];
        if (arena_sdf(x, z) > -0.6f || obstacles_sdf(x, z) < 0.2f) continue;
        float val = grid_splat_value(x, z, r, slot, ar->w_enemy, leader);
        if (val > best) { best = val; bx = x; bz = z; }
    }
    for (int j = 0; j < g_pg.n; j++) {
        if (j == slot) continue;
        const Player* o = &g_pg.pl[j];
        if (o->stun_t > 0 || o->immune_t > 0) continue;
        float d = sqrtf(d2(o->x, o->z, p->x, p->z));
        if (d < ar->throw_min * 0.8f || d > BOMB_RANGE - 0.2f) continue;
        float flight = 0.12f + 0.42f + d * 0.05f + sk->react * 0.5f;
        float lead = sk->lead * ar->lead_mul;
        float px = o->x + o->vx * flight * lead, pz = o->z + o->vz * flight * lead;
        float val = grid_splat_value(px, pz, r, slot, ar->w_enemy, leader) + 60 + ar->hit_bonus + (j == leader ? 60 : 0);
        if (val > best) { best = val; bx = px; bz = pz; }
    }
    float perfect = PI_F * r * r / (CELL * CELL);
    float need = sk->splat_min * perfect * (p->mega ? 1.35f : 1);
    if (best < need) return false;
    float d = sqrtf(d2(bx, bz, p->x, p->z));
    float err = sk->aim_sigma * (0.5f + d / BOMB_RANGE);
    b->aim_x = bx + gauss(&b->rng) * err;
    b->aim_z = bz + gauss(&b->rng) * err;
    return true;
}

static void incoming(int slot, Brain* b, const Player* p) {
    if (b->dodge_cd > 0 || b->mode == HAND_DODGE) return;
    for (int k = 0; k < MAX_BOMBS; k++) {
        const Bomb* bm = &g_pg.bombs[k];
        if (!bm->alive || bm->owner == slot) continue;
        float left = bm->dur - bm->t;
        float dx = p->x - bm->x1, dz = p->z - bm->z1, d = sqrtf(dx * dx + dz * dz);
        float hr = bm->mega ? 2.3f : 1.4f;
        if (left > 0.75f || d > hr) continue;
        b->dodge_cd = 1.2f;
        if (rng_f(&b->rng) > SK[b->skill].dodge) return;
        if (d < 0.05f) { dx = 1; dz = 0; d = 1; }
        float ex = p->x + dx / d * 2.8f, ez = p->z + dz / d * 2.8f;
        nav_free_point(&ex, &ez);
        b->dodge_x = ex;
        b->dodge_z = ez;
        b->mode = HAND_DODGE;
        b->mode_t = 0;
        b->react_t = SK[b->skill].react * rng_range(&b->rng, 0.7f, 1.1f);
        b->dodge_dash = b->skill >= 1 && p->dash_cd <= 0 && rng_f(&b->rng) < 0.7f;
        return;
    }
}

static void press(Brain* b, u32 btn) {
    b->press_frames = 4;
    b->press_btn = btn;
}

void ai_update(int slot, VPad* out) {
    Brain* b = &s_b[slot];
    const Player* p = &g_pg.pl[slot];
    const Skill* sk = &SK[b->skill];
    const Arch* ar = &AR[b->arch];
    float tx, ty;
    bool act = g_pg.phase == PH_PLAY && p->stun_t <= 0 && p->stagger_t <= 0;
    if (!b->hand_ready && project(p->x, p->z, &b->hx, &b->hy)) b->hand_ready = true;
    b->think_t -= DT; b->bomb_t -= DT; b->react_t -= DT; b->dodge_cd -= DT; b->mode_t += DT; b->stuck_t += DT; b->goal_t -= DT;
    b->chase_cd -= DT;
    if (b->press_frames > 0) b->press_frames--;
    out->shake = false;

    // daydreams on easy: the hand rests for a moment, like a kid looking at the tv
    if (act && b->skill == 0) {
        b->idle_next -= DT;
        if (b->idle_next <= 0) { b->idle_t = rng_range(&b->rng, 0.6f, 1.3f); b->idle_next = rng_range(&b->rng, 5, 8); }
    }
    if (b->idle_t > 0) { b->idle_t -= DT; act = false; }

    tx = b->hx; ty = b->hy;
    if (act) {
        // stuck against something: re-plan from wherever we are
        if (b->stuck_t > 0.9f) {
            float mv = sqrtf(d2(p->x, p->z, b->last_x, b->last_z));
            float gd = sqrtf(d2(b->gx, b->gz, p->x, p->z));
            if (mv < 0.35f && gd > 1.0f && b->mode == HAND_NAV) {
                float a = rng_range(&b->rng, 0, TAU_F);
                b->goal = GOAL_REGION;
                set_path(b, p, p->x + cosf(a) * 3.5f, p->z + sinf(a) * 3.5f);
                b->think_t = 1.0f;
            }
            b->stuck_t = 0;
            b->last_x = p->x;
            b->last_z = p->z;
        }
        if (b->goal == GOAL_CHASE) {
            const Player* o = &g_pg.pl[b->chase];
            if (o->stun_t > 0 || o->immune_t > 0 || b->goal_t <= 0) b->think_t = 0;
            else if (b->mode == HAND_NAV && (int)(b->goal_t * 60) % 15 == 0) set_path(b, p, o->x, o->z);
        }
        float gd = sqrtf(d2(b->gx, b->gz, p->x, p->z));
        bool pk_gone = b->goal == GOAL_PICKUP && !g_pg.pk[b->goal_pk].alive;
        bool loop_done = b->goal == GOAL_LOOP && (b->ip >= b->np - 1 && gd < 0.5f);
        bool loop_busy = b->goal == GOAL_LOOP && !loop_done && b->goal_t > 0;
        if ((!loop_busy && (b->think_t <= 0 || gd < 0.9f)) || pk_gone || loop_done) {
            // easy cpus stop and look around when they reach a spot, the way a kid would
            if (b->skill == 0 && gd < 0.9f && b->goal == GOAL_REGION) b->idle_t = rng_range(&b->rng, 0.3f, 0.8f);
            choose_goal(slot, b, p);
        }
        while (b->ip < b->np - 1) {
            float wx = b->path[b->ip * 2], wz = b->path[b->ip * 2 + 1];
            float to = d2(wx, wz, p->x, p->z);
            // on a loop a waypoint also counts once we are past it, however wide we took the bend
            if (to > 0.7f * 0.7f && !(b->goal == GOAL_LOOP && d2(b->path[b->ip * 2 + 2], b->path[b->ip * 2 + 3], p->x, p->z) < to)) break;
            b->ip++;
        }
        // on a loop the hand leads by a waypoint or two: pointing right at the feet would slow them to a walk
        int at = b->goal == GOAL_LOOP && b->ip + 1 < b->np ? b->ip + 1 : b->ip;
        float nx = b->path[at * 2], nz = b->path[at * 2 + 1];
        incoming(slot, b, p);

        if (b->mode == HAND_NAV) {
            project(nx, nz, &tx, &ty);
            // loops need a steady hand: no throwing while running the ring
            if (b->bomb_t <= 0 && b->goal != GOAL_LOOP) {
                b->bomb_t = sk->bomb_check * rng_range(&b->rng, 0.8f, 1.25f);
                if (p->ink >= maxf(BOMB_COST, sk->min_ink) && p->bomb_cd <= 0 && p->throw_t <= 0 && rng_f(&b->rng) < sk->eager &&
                    choose_throw(slot, b, p)) {
                    b->mode = HAND_AIM;
                    b->mode_t = 0;
                    b->react_t = sk->react * rng_range(&b->rng, 0.8f, 1.3f);
                }
            }
            // a chased rival in reach: point at them and dash through
            if (b->goal == GOAL_CHASE && b->mode == HAND_NAV) {
                const Player* o = &g_pg.pl[b->chase];
                float d = sqrtf(d2(o->x, o->z, p->x, p->z));
                if (d < 2.6f && p->dash_cd <= 0) { b->mode = HAND_BUMP; b->mode_t = 0; b->react_t = sk->react * 0.6f; }
            }
            float wd = sqrtf(d2(nx, nz, p->x, p->z));
            if (b->mode == HAND_NAV && b->goal != GOAL_LOOP && p->dash_cd <= 0 && wd > sk->dash_dist && p->speed > 2.5f && b->press_frames == 0 &&
                rng_f(&b->rng) < sk->dash_rate * DT)
                press(b, BTN_B);
        }
        if (b->mode == HAND_AIM) {
            project(b->aim_x, b->aim_z, &tx, &ty);
            float e = sqrtf((b->hx - tx) * (b->hx - tx) + (b->hy - ty) * (b->hy - ty));
            if (b->react_t <= 0 && e < sk->press_tol && b->press_frames == 0) {
                press(b, BTN_A);
                b->mode = HAND_NAV;
                b->mode_t = 0;
            } else if (b->mode_t > 1.4f) {
                b->mode = HAND_NAV;
            }
        }
        if (b->mode == HAND_BUMP) {
            const Player* o = &g_pg.pl[b->chase];
            float lead = 0.15f * sk->lead;
            project(o->x + o->vx * lead, o->z + o->vz * lead, &tx, &ty);
            float e = sqrtf((b->hx - tx) * (b->hx - tx) + (b->hy - ty) * (b->hy - ty));
            if (b->react_t <= 0 && e < sk->press_tol * 1.5f && b->press_frames == 0 && p->dash_cd <= 0) {
                press(b, BTN_B);
                b->mode = HAND_NAV;
                b->think_t = 0.4f;
                b->goal_t = 0;
            } else if (b->mode_t > 1.0f || o->stun_t > 0) {
                b->mode = HAND_NAV;
            }
        }
        if (b->mode == HAND_DODGE) {
            project(b->dodge_x, b->dodge_z, &tx, &ty);
            if (b->react_t > 0) { tx = b->hx; ty = b->hy; }
            else if (b->dodge_dash && b->press_frames == 0 && p->dash_cd <= 0) {
                press(b, BTN_B);
                b->dodge_dash = false;
            }
            if (b->mode_t > 0.9f) { b->mode = HAND_NAV; b->think_t = 0; }
        }
        // splash burst: wait for a juicy moment, but a full meter is at risk while you hold it
        if (p->super >= 1 && !b->want_super) {
            int near = 0, close = 0;
            for (int j = 0; j < g_pg.n; j++) {
                if (j == slot) continue;
                const Player* o = &g_pg.pl[j];
                float d = sqrtf(d2(o->x, o->z, p->x, p->z));
                if (o->stun_t > 0) continue;
                if (d < BURST_R + 0.4f) near++;
                if (d < BURST_STUN_R) close++;
            }
            float val = grid_splat_value(p->x, p->z, BURST_R, slot, ar->w_enemy, g_pg.leader) * 0.5f + near * (70 + 0.4f * ar->hit_bonus) + close * 120;
            float wait = b->skill == 0 ? 1.5f : b->skill == 1 ? 4.0f : 7.0f;
            float need = b->skill == 0 ? 0 : ar->burst_need * (b->skill == 1 ? 0.85f : 1.0f);
            if (val > need || p->super_full_t > wait) {
                b->want_super = true;
                b->super_t = sk->react * rng_range(&b->rng, 0.8f, 1.5f) + (b->skill == 0 ? rng_range(&b->rng, 0.5f, 2.0f) : 0);
            }
        }
        if (b->want_super) {
            b->super_t -= DT;
            if (b->super_t <= 0) { out->shake = true; b->want_super = false; }
        }
    } else if (g_pg.phase != PH_PLAY) {
        project(p->x, p->z, &tx, &ty);
        ty -= 40;
        b->press_frames = 0;
        b->mode = HAND_NAV;
    }

    // the hand: a damped spring toward the target with a little tremor
    float w = sk->hand_w, z = 0.85f;
    float ax = w * w * (tx - b->hx) - 2 * z * w * b->hvx, ay = w * w * (ty - b->hy) - 2 * z * w * b->hvy;
    b->hvx += ax * DT; b->hvy += ay * DT;
    b->hx = clampf(b->hx + b->hvx * DT, 4, UI_W - 4);
    b->hy = clampf(b->hy + b->hvy * DT, 4, UI_H - 4);
    float t = g_pg.phase_t + slot * 1.7f;
    out->px = clampf(b->hx + 1.1f * sinf(t * 6.1f) + 0.6f * sinf(t * 11.3f + 1), 0, UI_W);
    out->py = clampf(b->hy + 1.1f * sinf(t * 5.3f + 2) + 0.6f * sinf(t * 12.7f), 0, UI_H);
    out->valid = true;
    out->held = b->press_frames > 1 ? b->press_btn : 0;
}
