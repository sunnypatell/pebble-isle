// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// the anglers: aim and load the rod, cast, work the bait, strike, then play the fish against
// the line. humans read the pad; cpus and the autotest bot share one brain that only knows
// what an angler on the pier could see
#include "reel.h"
#include "../../core/audio.h"
#include "../../core/crowd.h"
#include "../../core/fx.h"
#include "../../core/input.h"
#include "../../core/test.h"
#include "../../core/world.h"

const char* const STYLE_NAME[ST_COUNT] = {"Old Salt", "Fidget", "Water Reader", "Big Game"};

Angler g_ang[MAX_ANGLERS];
int g_nang;

#define REEL_SPEED   4.2f
#define RETRIEVE_V   2.1f
#define FAST_REEL_V  9.0f
#define LAND_DIST    1.45f
#define CHARGE_RATE  1.05f          // power per second while loading the rod
#define LINE_MAX     31.0f

typedef struct {
    float aim_err, power_err, react, react_sd, fight_react, distract, early;
    float t_lo, t_hi;               // tension band it tries to hold
} Skill;

static const Skill SKILLS[3] = {
    {2.3f, 0.13f, 0.44f, 0.16f, 0.36f, 0.26f, 0.12f, 0.30f, 0.66f},
    {1.25f, 0.065f, 0.31f, 0.08f, 0.22f, 0.08f, 0.07f, 0.26f, 0.76f},
    {0.6f, 0.03f, 0.22f, 0.05f, 0.13f, 0.02f, 0.025f, 0.24f, 0.84f},
};

typedef struct {
    float patience_lo, patience_hi;
    float twitch_rate;              // twitches per second while waiting
    float retrieve;                 // fraction of waiting spent working the bait in
    float impatience;               // extra chance to strike a nibble
    float greed;                    // tension it dares to hold
    float far;                      // preference for long casts
    int fav;                        // favourite habitat
} Style;

static const Style STYLES[ST_COUNT] = {
    {7.0f, 12.0f, 0.06f, 0.0f, 0.0f, -0.04f, 0.2f, HAB_PILINGS},     // old salt: still bait by the posts
    {5.0f, 8.0f, 0.45f, 0.35f, 0.12f, 0.06f, 0.4f, HAB_OPEN},        // fidget: never lets it sit
    {6.0f, 10.0f, 0.18f, 0.1f, 0.03f, 0.0f, 0.5f, HAB_SANDBAR},      // water reader: casts at what it sees
    {8.0f, 12.0f, 0.12f, 0.15f, 0.04f, 0.10f, 0.95f, HAB_CHANNEL},   // big game: the channel, heavy hands
};

static float gauss(Rng* r) { return (rng_f(r) + rng_f(r) + rng_f(r) - 1.5f) * 2.0f; }

// ---------------------------------------------------------------- geometry

static V3 foot_of(int i) { return v3(g_ang[i].at.x, 0, RAIL_Z + 0.4f); }

float angler_hand_y(int i) { return DECK_Y + peb_height(peb_of(i)) * PEB_SCALE * 0.66f; }

V3 rod_butt(int i) {
    Angler* A = &g_ang[i];
    float h = peb_height(peb_of(i)) * PEB_SCALE;
    return v3(A->at.x + A->steer * 0.06f, DECK_Y + h * 0.56f, A->at.z + h * 0.16f);
}

// rod direction from its butt: pitch from horizontal (positive up), yaw from +z
static void rod_angles(int i, float* pitch, float* yaw) {
    Angler* A = &g_ang[i];
    // steer > 0 swings the rod to screen right, which is world -x from behind the anglers
    float p = 0.82f, y = -A->steer * 0.42f + A->turn;
    switch (A->st) {
        case A_CHARGE: p = lerpf(1.0f, 2.05f, ease_out_cubic(saturate(A->st_t / 0.35f))) + 0.05f * sinf(g_time * 30) * A->power; break;
        case A_FLIGHT: {
            float k = saturate(A->st_t / 0.16f);
            p = lerpf(2.05f, 0.42f, ease_out_cubic(k)) + 0.3f * smoothstep(0.16f, 0.6f, A->st_t);
            break;
        }
        case A_FIGHT: p = 1.02f + 0.18f * A->tension - A->reel * 0.06f; break;
        case A_LAND: p = lerpf(1.1f, 1.5f, saturate(A->land_t / 0.5f)); break;
        case A_SHOW: p = 1.45f; y = 0.9f; break;
        case A_LOST: p = lerpf(1.1f, 0.6f, saturate(A->st_t / 0.6f)); break;
        case A_RETRIEVE: p = 0.72f; break;
        default: p = 0.82f + 0.03f * sinf(g_time * 0.9f + i);
    }
    *pitch = p;
    *yaw = y;
}

V3 rod_tip(int i) {
    Angler* A = &g_ang[i];
    float p, y;
    rod_angles(i, &p, &y);
    V3 b = rod_butt(i);
    V3 dir = v3(sinf(y) * cosf(p), sinf(p), cosf(y) * cosf(p));
    // a loaded rod bows toward the line
    if (A->bend > 0.01f && (A->st == A_FIGHT || A->st == A_WAIT)) {
        V3 to = v3_norm(v3_sub(A->lure, b));
        dir = v3_norm(v3_lerp(dir, to, 0.42f * A->bend));
        return v3_add(b, v3_scale(dir, ROD_LEN * (1.0f - 0.10f * A->bend)));
    }
    return v3_add(b, v3_scale(dir, ROD_LEN));
}

bool angler_busy(int i) { return g_ang[i].st == A_FIGHT || g_ang[i].st == A_LAND || g_ang[i].st == A_SHOW; }

// ---------------------------------------------------------------- setup

static void bot_reset(void);

void anglers_init(const MatchSetup* s, int ladder_style) {
    memset(g_ang, 0, sizeof g_ang);
    bot_reset();
    int n = g_nang;
    int bot_skill = test_get_int("bot_skill", 1);
    for (int i = 0; i < n; i++) {
        Angler* A = &g_ang[i];
        A->slot = i;
        A->active = true;
        A->human = i < s->count && s->human[i];
        A->bot = A->human && test_active();
        A->pad = i < s->count ? s->pad[i] : 0;
        A->style = (int)((s->seed + i * 3u) % ST_COUNT);
        // the autotest bot plays like a sharp human: it reads the water
        if (A->bot) A->style = clampi(test_get_int("bot_style", ST_READER), 0, ST_COUNT - 1);
        if (g_ladder && i > 0 && ladder_style >= 0) A->style = ladder_style;
        A->skill = A->human ? bot_skill : s->cpu_skill;
        float spacing = 2.75f;
        // p1 on the screen's left (the pier's east); odd line-ups clear the middle rail post
        A->at = v3(PIER_CX - (i - (n - 1) * 0.5f) * spacing + ((n & 1) ? 1.72f : 0.0f), DECK_Y, STAND_Z);
        A->yaw = 0;
        pose_reset(&A->pose);
        A->pose.anim = PEB_PUSH;
        A->pose.t = i * 0.37f;
        A->st = A_READY;
        A->fish = -1;
        A->best_sp = -1;
        A->card_sp = -1;
        A->card_t = 99;
        A->aim = v3(A->at.x, 0, 58.0f);
        A->rng.s = s->seed * 2654435761u + (u32)i * 40503u + 17u;
        A->patience = 6;
        A->think_t = 0.4f + i * 0.35f;
        if (A->bot) {
            sim_connect(A->pad, true);
            sim_hold(A->pad, 0);
        }
    }
}

// ---------------------------------------------------------------- shared actions

static void set_state(Angler* A, int st) {
    A->st = (u8)st;
    A->st_t = 0;
}

static float ideal_power(const Angler* A, V3 aim) {
    float d = v3_dist_xz(aim, v3(A->at.x, 0, RAIL_Z));
    return saturate((d - CAST_MIN) / (CAST_MAX - CAST_MIN));
}

static V3 clamp_aim(const Angler* A, V3 p) {
    V3 o = v3(A->at.x, 0, RAIL_Z);
    V3 d = v3_sub(p, o);
    if (d.z < 1.6f) d.z = 1.6f;
    float len = sqrtf(d.x * d.x + d.z * d.z);
    float l2 = clampf(len, CAST_MIN + 0.2f, CAST_MAX);
    d = v3_scale(d, l2 / len);
    V3 r = v3(o.x + d.x, 0, o.z + d.z);
    r.x = clampf(r.x, WATER_X0 + 1.5f, WATER_X1 - 1.5f);
    r.z = clampf(r.z, WATER_Z0 + 0.6f, WATER_Z1 - 2.0f);
    return r;
}

static void start_cast(int i) {
    Angler* A = &g_ang[i];
    V3 o = v3(A->at.x, 0, RAIL_Z);
    V3 aim = clamp_aim(A, A->aim);
    V3 dir = v3_norm(v3_sub(aim, o));
    float dist = CAST_MIN + A->power * (CAST_MAX - CAST_MIN);
    // hard casts wander: the error grows with the load
    float spread = 0.22f + 0.85f * A->power * A->power;
    float side = gauss(&A->rng) * spread, along = gauss(&A->rng) * spread * 0.4f;
    V3 perp = v3(-dir.z, 0, dir.x);
    V3 to = v3_add(o, v3_add(v3_scale(dir, dist + along), v3_scale(perp, side)));
    // a cast onto the sand or out of the area drops at the nearest good water
    for (int k = 0; k < 12 && !in_water(to.x, to.z); k++) to = v3_lerp(to, v3(PIER_CX, 0, 58), 0.15f);
    to.x = clampf(to.x, WATER_X0 + 0.8f, WATER_X1 - 0.8f);
    to.z = clampf(to.z, WATER_Z0 + 0.4f, WATER_Z1 - 0.8f);
    A->c0 = rod_tip(i);
    A->c1 = to;
    A->fl_t = 0;
    A->fl_dur = 0.55f + v3_dist_xz(A->c0, to) * 0.026f;
    A->casts++;
    A->cast_err = v3_dist_xz(to, aim);
    set_state(A, A_FLIGHT);
    A->pose.anim = PEB_THROW;
    A->pose.charge = -1;
    sfx_play(SFX_CAST_WHOOSH, 0.7f, 0.9f + 0.25f * A->power, pan_of(A->at.x));

    rumble(i, 3);
}

static void twitch(int i) {
    Angler* A = &g_ang[i];
    V3 o = foot_of(i);
    V3 d = v3_sub(o, A->lure);
    float len = sqrtf(d.x * d.x + d.z * d.z);
    if (len > 0.01f) {
        float k = minf(0.38f, len - LAND_DIST) / len;
        A->lure.x += d.x * k;
        A->lure.z += d.z * k;
    }
    A->twitch_t = 0;
    A->still_t = 0;
    A->twitches++;
    A->twitch_total++;
    A->recent_twitch++;
    A->dip_v -= 1.4f;
    ring_add(A->lure, 0.45f, 0.75f, 0.55f, 0);
    sfx_play(SFX_POP, 0.22f, 1.25f + rng_f(&A->rng) * 0.2f, pan_of(A->lure.x));
    fish_lure_event(i, A->lure, 1);
    rumble(i, 1);
}

static int biter(int i) {
    for (int f = 0; f < MAX_FISH; f++)
        if (g_fish[f].live && g_fish[f].lure == i && (g_fish[f].state == F_NIBBLE || g_fish[f].state == F_TAKE || g_fish[f].state == F_INSPECT))
            return f;
    return -1;
}

static void lose_bait_fish(int i, int why) {
    Angler* A = &g_ang[i];
    if (A->fish >= 0) {
        Fish* f = &g_fish[A->fish];
        if (f->live) fish_release(A->fish, true);
        A->fish = -1;
    }
    A->lost_why = why;
    set_state(A, A_LOST);
    on_lost(i, why);
}

static void strike(int i) {
    Angler* A = &g_ang[i];
    A->strikes++;
    int f = biter(i);
    if (f >= 0 && g_fish[f].state == F_TAKE) {
        A->fish = f;
        fish_hook(f, i);
        set_state(A, A_FIGHT);
        A->tension = 0.45f;
        A->over_t = A->slack_t = 0;
        A->fight_t = 0;
        A->drag_t = 0;
        A->lure = g_fish[f].p;
        kick(0.35f, 3);
        rumble(i, 10);
        ring_add(v3(g_fish[f].p.x, 0, g_fish[f].p.z), 1.1f, 1.0f, 0.8f, 0);
        fx_burst(FX_SPLASH, v3(g_fish[f].p.x, 0.05f, g_fish[f].p.z), 14, 2.2f, rgba(240, 248, 255, 230), 0.07f);
        sfx_play(SFX_STRIKE_SPLASH, 0.6f + 0.3f * saturate(g_fish[f].len / 80.0f), 1.0f, pan_of(g_fish[f].p.x));
        sfx_play(SFX_ROD_CREAK, 0.5f, 1.0f, pan_of(A->at.x));
        log_count("hook", i);
        return;
    }
    // a fish mid-nibble feels the jerk and is gone; one that is only looking sees the bait twitch
    if (f >= 0 && g_fish[f].state == F_NIBBLE) {
        A->early++;
        fish_release(f, true);
        fish_lure_event(i, A->lure, 2);
        A->dip_v += 1.5f;
        on_lost(i, LOST_EARLY);
    } else {
        twitch(i);
    }
}

// ---------------------------------------------------------------- the fight

static float fish_pull_scale(const Fish* f) {
    const Species* s = &SPECIES[f->sp];
    float size = saturate((f->len - s->len_min) / maxf(1.0f, s->len_max - s->len_min));
    return clampf(0.32f + 0.62f * s->power * (0.7f + 0.6f * size), 0.18f, 1.45f);
}

static V3 structure_near(V3 p, int hab) {
    if (hab == HAB_WEED) return habitat_center(HAB_WEED);
    if (p.x > 86.0f && p.z < 58.0f) return v3(89.0f, 0, 53.0f);
    return v3(clampf(p.x, 70.0f, 82.0f), 0, 47.0f);
}

static void fight_step(int i, bool reel_in, float steer) {
    Angler* A = &g_ang[i];
    Fish* f = &g_fish[A->fish];
    const Species* s = &SPECIES[f->sp];
    Rng* r = &g_rr;
    V3 foot = foot_of(i);
    V3 rel = v3_sub(f->p, foot);
    rel.y = 0;
    float dist = sqrtf(rel.x * rel.x + rel.z * rel.z);
    V3 away = dist > 0.01f ? v3_scale(rel, 1.0f / dist) : v3(0, 0, 1);
    V3 right = v3(-away.z, 0, away.x);
    float pw = fish_pull_scale(f);
    A->fight_t += DT;

    // phases: rests between runs; the tired rest longer and run shorter
    f->phase_t -= DT;
    if (s->fight != FT_DEADWEIGHT && f->phase_t <= 0) {
        if (f->phase != FP_REST) {
            f->phase = FP_REST;
            f->phase_t = lerpf(0.75f, 2.3f, 1.0f - f->stamina) * rng_range(r, 0.8f, 1.2f);
        } else {
            float u = rng_f(r);
            bool can_dive = s->fight == FT_DIVER && dist > 3.0f;
            bool jumper = s->fight == FT_JUMPER || (s->fight == FT_SPLASHER && f->len > 30);
            if (can_dive && u < 0.4f) {
                f->phase = FP_DIVE;
                f->phase_t = rng_range(r, 1.1f, 1.9f);
            } else if (jumper && u < 0.42f) {
                f->phase = FP_THRASH;
                f->phase_t = rng_range(r, 0.8f, 1.3f);
                if (s->fight == FT_JUMPER || rng_f(r) < 0.4f) {
                    // it clears the water: a burst of spray as it leaves
                    f->jump_t = 0.62f;
                    V3 e = v3(f->p.x, 0.05f, f->p.z);
                    fx_burst(FX_SPLASH, e, 14, 2.4f, rgba(240, 248, 255, 230), 0.07f);
                    ring_add(e, 1.0f, 0.9f, 0.7f, 0);
                    sfx_play(SFX_STRIKE_SPLASH, 0.5f, 1.2f, pan_of(f->p.x));
                }
            } else {
                f->phase = FP_RUN;
                f->phase_t = (0.7f + 1.4f * pw) * (0.45f + 0.55f * f->stamina) * rng_range(r, 0.8f, 1.2f);
                float side = rng_f(r) < 0.5f ? -1.0f : 1.0f;
                f->run_dir = atan2f(away.x, away.z) + side * rng_range(r, 0.45f, 1.25f);
            }
            if (reel_in) A->tension += 0.14f * pw;
            if (f->phase == FP_RUN) sfx_play(SFX_SPLASH_SMALL, 0.4f, 0.9f, pan_of(f->p.x));
        }
    }
    // a big fish has one last surge left in it when it sees the pier
    if (!f->last_done && dist < 4.4f && (s->power >= 0.9f || f->len > 55.0f) && f->stamina > 0.08f && s->fight != FT_DEADWEIGHT) {
        f->last_done = true;
        f->phase = FP_LAST;
        f->phase_t = 1.1f + 0.5f * pw;
        f->run_dir = atan2f(away.x, away.z) + rng_range(r, -0.5f, 0.5f);
        if (reel_in) A->tension += 0.2f;
        A->drag_t = 0;
        ring_add(v3(f->p.x, 0, f->p.z), 1.4f, 1.0f, 0.8f, 0);
        fx_burst(FX_SPLASH, v3(f->p.x, 0.05f, f->p.z), 18, 2.6f, rgba(240, 248, 255, 230), 0.08f);
        sfx_play(SFX_STRIKE_SPLASH, 0.8f, 0.9f, pan_of(f->p.x));
        log_count("last_run", i);
    }

    float F = 0;
    V3 want = v3(0, 0, 0);
    V3 run = v3(sinf(f->run_dir), 0, cosf(f->run_dir));
    switch (f->phase) {
        case FP_REST:
            F = (0.16f + 0.10f * pw) * (s->fight == FT_DEADWEIGHT ? 1.6f : 1.0f);
            want = v3_scale(v3_add(v3_scale(right, sinf(f->age * 0.9f)), v3_scale(away, 0.3f)), 0.25f);
            break;
        case FP_RUN:
            F = (0.5f + 0.5f * f->stamina) * pw;
            want = v3_scale(run, (1.0f + 1.5f * pw) * (0.5f + 0.5f * f->stamina));
            break;
        case FP_THRASH:
            F = (0.3f + 0.42f * fabsf(sinf(f->age * 13.0f))) * pw;
            want = v3_scale(right, sinf(f->age * 5.0f) * 0.4f);
            break;
        case FP_DIVE: {
            V3 to = v3_sub(structure_near(f->p, s->hab), f->p);
            to.y = 0;
            F = 0.58f * pw;
            want = v3_scale(v3_norm(to), 0.95f);
            break;
        }
        case FP_LAST:
            F = 0.95f * pw + 0.1f;
            want = v3_scale(run, 2.3f * pw + 0.4f);
            break;
    }
    // side pressure: pull the rod against the run to turn the fish and tire it
    float lat = v3_dot(want, right);
    float latn = clampf(lat / 0.6f, -1, 1);
    float sg = clampf(-steer * latn, -1, 1) * saturate(fabsf(lat) / 0.25f);
    if (sg > 0) {
        want = v3_scale(want, 1.0f - 0.32f * sg);
        f->phase_t -= DT * 0.8f * sg;
    } else if (sg < 0) {
        want = v3_scale(want, 1.0f - 0.2f * sg);
        f->phase_t += DT * 0.4f * -sg;
    }
    float jumping = f->jump_t > 0 ? 1.0f : 0.0f;
    if (f->jump_t > 0) {
        f->jump_t -= DT;
        // and lands back with a slap
        if (f->jump_t <= 0) {
            V3 e = v3(f->p.x, 0.05f, f->p.z);
            fx_burst(FX_SPLASH, e, 10, 1.8f, rgba(240, 248, 255, 220), 0.06f);
            ring_add(e, 1.1f, 1.0f, 0.7f, 0);
            sfx_play(SFX_SPLASH, 0.45f, 1.1f, pan_of(f->p.x));
        }
    }

    float away_v = v3_dot(want, away);
    // light fish come in fast; anything pulling hard barely moves while you wind
    float v_in = reel_in ? REEL_SPEED * (1.5f - 0.9f * minf(F, 1.2f)) * (s->fight == FT_DEADWEIGHT ? 0.75f : 1.0f) : 0.0f;
    V3 vel = v3_sub(want, v3_scale(away, v_in));
    V3 np = v3_add(f->p, v3_scale(vel, DT));
    if (in_water(np.x, np.z) || dist < 4.0f) {
        f->p.x = np.x;
        f->p.z = np.z;
    }
    f->p.x = clampf(f->p.x, WATER_X0, WATER_X1);
    f->p.z = clampf(f->p.z, RAIL_Z + 0.6f, WATER_Z1 + 3);
    float ty = f->phase == FP_DIVE ? -minf(2.4f, water_depth(f->p.x, f->p.z) - 0.2f) : -minf(0.5f + 0.4f * F, maxf(0.25f, water_depth(f->p.x, f->p.z) - 0.2f));
    if (jumping > 0) ty = 0.25f + 0.55f * sinf(PI_F * (0.62f - f->jump_t) / 0.62f) * minf(1.0f, f->len / 60.0f);
    f->p.y = approach(f->p.y, ty, jumping > 0 ? 18.0f : 3.0f);
    float head = atan2f(vel.x, vel.z);
    if (v3_len(vel) > 0.05f) f->yaw = approach_angle(f->yaw, head, 4.0f);
    f->sway += DT * (4.0f + v3_len(want) * 7.0f + F * 6.0f);
    f->sway_amp = 0.35f + 0.5f * F;
    f->age += DT;

    // tension: the line feels the fish's pull, the winding reel and the run against it
    float tgt;
    if (reel_in) tgt = 0.22f + 0.78f * F + 0.22f * maxf(0, away_v) + 0.05f * fabsf(sg) + 0.25f * jumping;
    else tgt = 0.40f * F + (away_v > 0.25f ? 0.09f : away_v < -0.15f ? -0.12f : 0.0f) - 0.2f * jumping;
    A->tension = approach(A->tension, tgt, reel_in ? 4.2f : 5.0f);
    A->tension += 0.012f * sinf(f->age * 23.0f) * F;
    A->tension = clampf(A->tension, 0, 1.4f);
    A->reel = approach(A->reel, reel_in ? 1.0f : 0.0f, 12.0f);
    A->give = (!reel_in && away_v > 0.2f) ? approach(A->give, 1, 10) : approach(A->give, 0, 6);
    A->steer_in = steer;
    A->bend = approach(A->bend, saturate(A->tension * 1.05f), 10.0f);

    if (A->tension > 1.0f) A->over_t += DT;
    else A->over_t = maxf(0, A->over_t - DT * 2.0f);
    if (A->tension < 0.08f) A->slack_t += DT;
    else A->slack_t = maxf(0, A->slack_t - DT * 2.0f);

    float drain = (0.035f + 0.11f * A->tension + 0.09f * maxf(0, sg)) / (0.45f + 0.55f * pw);
    if (s->fight == FT_DEADWEIGHT) drain = 0;
    f->stamina = clampf(f->stamina - drain * DT + (f->phase == FP_REST && !reel_in ? 0.015f * DT : 0), 0, 1);
    A->lure = v3(f->p.x, minf(f->p.y, 0.0f), f->p.z);
    A->line = dist;

    if (A->tension > 1.18f || A->over_t > 0.32f) {
        A->snaps++;
        log_count("snap", i);
        lose_bait_fish(i, LOST_SNAP);
        return;
    }
    if (A->slack_t > (jumping > 0 ? 0.42f : 1.3f) && A->fight_t > 0.6f && s->fight != FT_DEADWEIGHT) {
        A->thrown++;
        log_count("thrown", i);
        lose_bait_fish(i, LOST_THROWN);
        return;
    }
    if (dist > LINE_MAX) {
        A->snaps++;
        log_count("spooled", i);
        lose_bait_fish(i, LOST_SNAP);
        return;
    }
    // a heavy fish with fight left in it will not come up to the pier: it turns and bolts
    float need = 0.25f + 0.75f * (1.0f - saturate((pw - 0.6f) / 0.8f));
    if (dist < LAND_DIST && f->stamina > need && s->fight != FT_DEADWEIGHT) {
        f->phase = FP_RUN;
        f->phase_t = 0.9f + pw;
        f->run_dir = atan2f(away.x, away.z) + rng_range(r, -0.6f, 0.6f);
        f->p = v3_add(f->p, v3_scale(away, 0.4f));
        if (reel_in) A->tension += 0.18f;
        ring_add(v3(f->p.x, 0, f->p.z), 1.2f, 0.9f, 0.7f, 0);
        fx_burst(FX_SPLASH, v3(f->p.x, 0.05f, f->p.z), 12, 2.2f, rgba(240, 248, 255, 230), 0.07f);
        sfx_play(SFX_STRIKE_SPLASH, 0.6f, 1.1f, pan_of(f->p.x));
        dist = LAND_DIST + 0.4f;
    }
    if (dist < LAND_DIST) {
        // landed: lift it out of the water
        f->state = F_LANDED;
        A->land_t = 0;
        A->lift = f->p;
        A->fight_total += A->fight_t;
        set_state(A, A_LAND);
        ring_add(v3(f->p.x, 0, f->p.z), 1.0f, 0.9f, 0.7f, 0);
        fx_burst(FX_SPLASH, v3(f->p.x, 0.05f, f->p.z), 12, 1.8f, rgba(240, 248, 255, 230), 0.06f);
        sfx_play(SFX_SPLASH, 0.5f, 1.1f, pan_of(f->p.x));
        rumble(i, 6);
    }
    // the line cutting through the water during a run
    if (v3_len(vel) > 0.9f && f->p.y > -1.2f && fmodf(f->age, 0.09f) < DT) {
        V3 e = v3(f->p.x, 0.02f, f->p.z);
        fx_spawn(FX_SPLASH, e, v3(-vel.x * 0.2f + rng_range(r, -0.3f, 0.3f), 0.9f, -vel.z * 0.2f), rgba(236, 246, 255, 200), 0.04f, 0.5f);
        ring_add(e, 0.3f, 0.6f, 0.5f, 1);
    }
}

// ---------------------------------------------------------------- per angler step

static void wait_step(int i) {
    Angler* A = &g_ang[i];
    A->twitch_t += DT;
    A->wait_total += DT;
    if (A->move_t > 0) A->move_t -= DT;
    if (A->twitch_t > 3.0f) A->recent_twitch = 0;
    A->still_t += DT;
    // float physics: buoyancy spring, dips push it down
    A->dip_v += (-A->dip * 26.0f - A->dip_v * 6.5f) * DT;
    A->dip += A->dip_v * DT;
    A->bend = approach(A->bend, 0.08f + maxf(0, -A->dip) * 0.4f, 6);
    int bf = biter(i);
    if (bf >= 0 && g_fish[bf].state == F_TAKE) {
        // the float is dragged under and away with the fish
        A->strike_t += DT;
        if (A->human && A->strike_t >= 0.12f && A->strike_t < 0.12f + DT) sfx_play(SFX_RAIL_TING, 0.5f, 1.5f, pan_of(A->at.x));
        Fish* f = &g_fish[bf];
        A->lure.x = approach(A->lure.x, f->p.x, 6);
        A->lure.z = approach(A->lure.z, f->p.z, 6);
        A->dip = approach(A->dip, -0.75f, 9);
        A->bend = approach(A->bend, 0.45f, 8);
    }
    A->lure.y = water_height(A->lure.x, A->lure.z) + A->dip * 1.2f;
}

static void retrieve_step(int i, float speed) {
    Angler* A = &g_ang[i];
    V3 o = foot_of(i);
    V3 d = v3_sub(o, A->lure);
    d.y = 0;
    float len = sqrtf(d.x * d.x + d.z * d.z);
    if (len < LAND_DIST + 0.2f) {
        set_state(A, A_READY);
        A->fish = -1;
        return;
    }
    float step = minf(speed * DT, len);
    A->lure.x += d.x / len * step;
    A->lure.z += d.z / len * step;
    A->lure.y = water_height(A->lure.x, A->lure.z);
    A->move_t = 0.4f;
    A->still_t = 0;
    if (fmodf(g_time + i * 0.1f, speed > 5 ? 0.06f : 0.16f) < DT) ring_add(v3(A->lure.x, 0.01f, A->lure.z), speed > 5 ? 0.22f : 0.18f, 0.5f, 0.45f, 1);
}

static void drive_bot(int i);
static void fuzz_input(int i, float* x, float* y, u32* btn);

// one frame of an angler: reads input (pad or brain), then advances the state machine
void angler_update(int i, bool live) {
    Angler* A = &g_ang[i];
    A->st_t += DT;
    A->card_t += DT;
    A->pose.t += DT;
    bool cpu = !A->human || A->autop;
    if (cpu || A->bot) ai_think(i);
    if (A->bot && !A->autop) drive_bot(i);

    // ---- read intent
    bool a_down = false, a_held = false, a_up = false, b_down = false, flick = false;
    float steer = A->steer_in;
    if (cpu) {
        a_held = A->want_reel;
        a_down = A->want_strike || A->want_twitch;
        b_down = A->want_retrieve;
        steer = A->want_steer;
        if (A->st == A_READY || A->st == A_CHARGE) A->aim = A->want_aim;
        A->aim_ok = true;
        if (A->st == A_CHARGE && A->power >= A->want_power) a_up = true;
        if (A->st == A_READY && A->plan_t <= 0 && A->think_t <= 0 && A->intent == 1) a_down = true;
    } else {
        const Pad* p = &g_pad[A->pad];
        a_down = (p->down & BTN_A) != 0;
        a_held = (p->held & BTN_A) != 0;
        a_up = (p->up & BTN_A) != 0;
        b_down = (p->down & BTN_B) != 0;
        flick = p->shake;
        V3 hit;
        if (p->ptr_valid && pick_water(p->px, p->py, &hit)) {
            A->aim = hit;
            A->aim_ok = true;
        }
        float ax, ay;
        if (view_project_world(v3(A->at.x, DECK_Y + 1.2f, A->at.z), &ax, &ay) && p->ptr_valid) steer = clampf((p->px - ax) / 170.0f, -1, 1);
        else if (!p->ptr_valid) steer = clampf(p->roll / 0.7f, -1, 1);
    }
    A->want_strike = A->want_twitch = A->want_retrieve = false;
    if (!live) {
        a_down = a_up = b_down = flick = false;
        a_held = A->st == A_FIGHT ? a_held : false;
    }
    if (a_held) A->a_hold += DT;
    else A->a_hold = 0;

    switch (A->st) {
        case A_READY:
            A->bend = approach(A->bend, 0, 6);
            A->steer = approach(A->steer, 0, 5);
            A->pose.anim = PEB_PUSH;
            if (live && (a_down || (a_held && cpu))) {
                set_state(A, A_CHARGE);
                A->power = 0;
                A->pdir = 1;
                A->pose.anim = PEB_THROW;
                A->pose.charge = 0;
                sfx_play(SFX_ROD_CREAK, 0.25f, 1.25f, pan_of(A->at.x));
            }
            break;
        case A_CHARGE:
            // the load swings up and back down: release at the right moment for the distance
            A->power += A->pdir * CHARGE_RATE * DT;
            if (A->power >= 1.0f) {
                A->power = 1.0f;
                A->pdir = -1;
            }
            if (A->power <= 0.04f && A->pdir < 0) A->pdir = 1;
            A->pose.anim = PEB_THROW;
            A->pose.charge = 0.35f + 0.65f * A->power;
            A->bend = approach(A->bend, 0.15f + 0.2f * A->power, 6);
            if (!live) {
                set_state(A, A_READY);
                break;
            }
            if (a_up || flick || (!a_held && !cpu)) start_cast(i);
            break;
        case A_FLIGHT: {
            A->fl_t += DT;
            float u = saturate(A->fl_t / A->fl_dur);
            float dist = v3_dist_xz(A->c0, A->c1);
            V3 p = v3_lerp(A->c0, A->c1, u);
            p.y = lerpf(A->c0.y, 0, u) + (0.7f + dist * 0.1f) * 4 * u * (1 - u);
            A->lure = p;
            A->bend = approach(A->bend, 0.05f, 8);
            A->pose.charge = -1;
            if (A->st_t > 0.6f) A->pose.anim = PEB_PUSH;
            if (u >= 1) {
                A->lure = A->c1;
                A->lure.y = 0;
                set_state(A, A_WAIT);
                A->pose.anim = PEB_PUSH;
                A->dip = 0;
                A->dip_v = -2.2f;
                A->still_t = 0;
                A->twitch_t = 9;
                A->recent_twitch = 0;
                A->strike_t = 0;
                A->fish = -1;
                ring_add(A->lure, 0.7f, 1.2f, 0.8f, 0);
                fx_burst(FX_SPLASH, v3(A->lure.x, 0.03f, A->lure.z), 7, 1.0f, rgba(240, 248, 255, 220), 0.045f);
                sfx_play(SFX_PLOP, 0.55f, 0.95f + rng_f(&A->rng) * 0.15f, pan_of(A->lure.x));
                fish_lure_event(i, A->lure, 0);
            }
            break;
        }
        case A_WAIT:
            A->pose.anim = PEB_PUSH;
            A->steer = approach(A->steer, steer * 0.3f, 4);
            if (!live) {
                if (g_phase != PH_PLAY) {
                    int bf = biter(i);
                    if (bf >= 0) fish_release(bf, false);
                    set_state(A, A_RETRIEVE);
                }
                break;
            }
            if (a_down || flick) strike(i);
            if (A->st != A_WAIT) break;
            if (b_down) {
                int bf = biter(i);
                if (bf >= 0) fish_release(bf, true);
                set_state(A, A_RETRIEVE);
                break;
            }
            if (a_held && A->a_hold > 0.22f && biter(i) < 0) {
                retrieve_step(i, RETRIEVE_V);
                if (A->st != A_WAIT) break;
            }
            wait_step(i);
            break;
        case A_RETRIEVE:
            A->pose.anim = PEB_PUSH;
            retrieve_step(i, FAST_REEL_V);
            A->bend = approach(A->bend, 0.12f, 6);
            break;
        case A_FIGHT:
            A->pose.anim = PEB_PUSH;
            A->steer = approach(A->steer, steer, 6);
            fight_step(i, a_held, A->steer);
            break;
        case A_LAND: {
            A->land_t += DT;
            Fish* f = &g_fish[A->fish];
            float u = saturate(A->land_t / 0.55f);
            V3 hand = v3(A->at.x, angler_hand_y(i) + 0.55f, A->at.z + 0.35f);
            V3 p = v3_lerp(A->lift, hand, ease_out_cubic(u));
            p.y += sinf(u * PI_F) * 1.2f;
            f->p = p;
            f->yaw = approach_angle(f->yaw, PI_F * 0.5f, 6);
            f->sway += DT * 14;
            f->sway_amp = 0.5f;
            A->lure = p;
            A->bend = approach(A->bend, 0.2f, 6);
            if (fmodf(A->land_t, 0.07f) < DT) fx_spawn(FX_DROP, p, v3(rng_range(&A->rng, -0.3f, 0.3f), -0.4f, rng_range(&A->rng, -0.3f, 0.3f)), rgba(220, 240, 255, 200), 0.035f, 0.6f);
            if (u >= 1) {
                set_state(A, A_SHOW);
                on_catch(i, A->fish);
            }
            break;
        }
        case A_SHOW: {
            Fish* f = &g_fish[A->fish];
            bool junk = sp_junk(f->sp);
            float hold = junk ? 0.9f : 1.35f;
            A->pose.anim = junk ? PEB_SAD : PEB_CHEER;
            float h = peb_height(peb_of(i)) * PEB_SCALE;
            f->p = v3(A->at.x, DECK_Y + h * 0.99f + 0.04f * sinf(A->st_t * 9), A->at.z + 0.12f);
            f->yaw = PI_F * 0.5f;
            f->sway += DT * (A->st_t < 0.6f ? 16 : 6);
            f->sway_amp = A->st_t < 0.6f ? 0.6f : 0.18f;
            A->lure = f->p;
            if (fmodf(A->st_t, 0.45f) < DT && A->st_t < 0.9f && !junk) sfx_play(SFX_FISH_FLOP, 0.45f, 0.95f + rng_f(&A->rng) * 0.2f, pan_of(A->at.x));
            if (A->st_t > hold) {
                f->live = false;
                A->fish = -1;
                if (!junk) {
                    A->tail[A->bucket % 3] = f->sp;
                    A->bucket++;
                }
                set_state(A, A_READY);
                A->pose.anim = PEB_PUSH;
                sfx_play(junk ? SFX_THUNK : SFX_FISH_FLOP, 0.5f, 0.85f, pan_of(A->at.x));
            }
            break;
        }
        case A_LOST:
            A->pose.anim = A->st_t < 1.0f && A->lost_why <= 1 ? PEB_SAD : PEB_PUSH;
            A->bend = approach(A->bend, 0, 8);
            A->tension = approach(A->tension, 0, 8);
            if (A->lost_why == 2) {
                // a fluffed strike only costs the bait's spot; keep fishing
                set_state(A, A_WAIT);
                break;
            }
            if (A->st_t > 0.9f) set_state(A, A_READY);
            break;
        default: break;
    }
    if (A->st != A_FIGHT) {
        A->tension = approach(A->tension, 0, 6);
        A->reel = approach(A->reel, 0, 8);
        A->give = approach(A->give, 0, 8);
        A->over_t = A->slack_t = 0;
    }
    // stance: lean back against a heavy fish, straighten up otherwise
    float lean_t = -0.36f;
    if (A->st == A_FIGHT) lean_t -= 0.08f + 0.22f * A->tension;
    if (A->st == A_LAND) lean_t -= 0.15f;
    // waiting anglers shift their weight and look about now and then
    float idle = A->st == A_WAIT || A->st == A_READY ? 1.0f : 0.0f;
    lean_t += idle * 0.05f * sinf(g_time * 0.45f + i * 1.7f);
    if (A->pose.anim == PEB_PUSH) A->pose.lean = approach(A->pose.lean, lean_t, 6);
    else A->pose.lean = approach(A->pose.lean, 0, 8);
    float look = A->st == A_FIGHT || A->st == A_WAIT ? clampf(atan2f(A->lure.x - A->at.x, A->lure.z - A->at.z), -0.5f, 0.5f) * (A->st == A_FIGHT ? 0.5f : 0.25f) : 0;
    A->turn = approach(A->turn, look + idle * 0.07f * sinf(g_time * 0.31f + i * 2.3f), 3);
    A->pose.face = A->st == A_FIGHT && A->tension > 0.8f ? FACE_SHOUT : A->st == A_FIGHT ? FACE_DETERMINED : FACE_AUTO;
    A->pose.look_y = A->st == A_WAIT || A->st == A_FIGHT ? -0.4f : 0;
}

void angler_retrieve_all(void) {
    for (int i = 0; i < g_nang; i++) {
        Angler* A = &g_ang[i];
        if (A->st == A_WAIT || A->st == A_CHARGE || A->st == A_FLIGHT) {
            int bf = biter(i);
            if (bf >= 0) fish_release(bf, false);
            if (A->st == A_FLIGHT) {
                A->lure = A->c1;
                A->lure.y = 0;
            }
            set_state(A, A->st == A_CHARGE ? A_READY : A_RETRIEVE);
        }
    }
}

// ---------------------------------------------------------------- cpu brain

static V3 pick_target(int i) {
    Angler* A = &g_ang[i];
    const Style* st = &STYLES[A->style];
    const Skill* k = &SKILLS[clampi(A->skill, 0, 2)];
    Rng* r = &A->rng;
    V3 t = habitat_center(st->fav);
    bool ladder_target = g_ladder && i == 0 && REQUESTS[g_stage].hab >= 0;
    if (ladder_target) t = habitat_center(REQUESTS[g_stage].hab);
    float spread = 3.5f;
    // readers (and anyone, sometimes) cast where they can see fish or signs of them
    float read = A->style == ST_READER ? 0.65f : 0.3f;
    if (rng_f(r) < read * (0.5f + 0.25f * A->skill)) {
        Hint h[MAX_FISH];
        int n = fish_hints(h, MAX_FISH);
        float best = 0;
        for (int k2 = 0; k2 < n; k2++) {
            V3 o = v3(A->at.x, 0, RAIL_Z);
            float d = v3_dist_xz(h[k2].p, o);
            if (d < CAST_MIN + 0.5f || d > CAST_MAX - 0.5f) continue;
            float sc = h[k2].strength * (1.0f - fabsf(h[k2].p.x - A->at.x) * 0.025f) * rng_range(r, 0.7f, 1.3f);
            // stay out of a rival's water
            for (int j = 0; j < g_nang; j++)
                if (j != i && g_ang[j].st == A_WAIT && v3_dist_xz(g_ang[j].lure, h[k2].p) < 2.0f) sc *= 0.5f;
            // a request for one kind of fish: go after that kind
            if (g_ladder && i == 0 && REQUESTS[g_stage].sp >= 0) sc *= g_fish[h[k2].fish].sp == REQUESTS[g_stage].sp ? 3.0f : 0.6f;
            // a request for a patch: only fish in that patch are worth a cast
            if (g_ladder && i == 0 && REQUESTS[g_stage].kind == RQ_HABITAT && habitat_at(h[k2].p.x, h[k2].p.z) != REQUESTS[g_stage].hab) continue;
            if (sc > best) {
                best = sc;
                // lead the fish a little
                Fish* f = &g_fish[h[k2].fish];
                t = v3_add(h[k2].p, v3(sinf(f->yaw) * 0.8f, 0, cosf(f->yaw) * 0.8f));
                spread = 0.6f;
            }
        }
    }
    if (rng_f(r) < 0.25f && !ladder_target) {
        // a change of scene now and then
        t = habitat_center(rng_int(r, HAB_COUNT));
    }
    t.x += rng_range(r, -spread, spread);
    t.z += rng_range(r, -spread, spread) * 0.8f;
    // keep to its own side of the rail unless the spot is worth the reach
    t.x = lerpf(t.x, A->at.x, 0.2f);
    if (st->far > 0.8f) t.z = maxf(t.z, 60.0f);
    t.x += gauss(r) * k->aim_err;
    t.z += gauss(r) * k->aim_err * 0.7f;
    return clamp_aim(A, t);
}

void ai_think(int i) {
    Angler* A = &g_ang[i];
    const Style* st = &STYLES[A->style];
    const Skill* k = &SKILLS[clampi(A->skill, 0, 2)];
    Rng* r = &A->rng;
    if (A->think_t > 0) A->think_t -= DT;
    if (A->plan_t > 0) A->plan_t -= DT;
    A->want_reel = false;
    switch (A->st) {
        case A_READY:
            A->want_steer = 0;
            if (A->intent != 1) {
                A->intent = 1;
                A->want_aim = pick_target(i);
                A->want_power = clampf(ideal_power(A, A->want_aim) + gauss(r) * k->power_err, 0.02f, 1.0f);
                A->plan_t = rng_range(r, 0.35f, 1.1f) + (A->style == ST_PATIENT ? 0.6f : 0.0f);
                A->patience = rng_range(r, st->patience_lo, st->patience_hi) * (g_frenzy ? 0.6f : 1.0f) * (1.25f - 0.2f * A->skill);
            }
            A->want_reel = false;
            break;
        case A_CHARGE:
            A->want_reel = true;
            // overshooting the peak: it times the way back down
            if (A->pdir < 0 && A->power > A->want_power + 0.05f) A->want_reel = true;
            break;
        case A_WAIT: {
            A->intent = 0;
            float waited = A->st_t;
            int bf = biter(i);
            if (bf >= 0 && g_fish[bf].state == F_TAKE) {
                if (A->react_t <= 0) {
                    A->react_t = maxf(0.08f, k->react + gauss(r) * k->react_sd) + (rng_f(r) < k->distract ? rng_range(r, 0.4f, 0.9f) : 0);
                }
                // a sharp angler working a request lets the wrong fish go when it can see it
                Fish* bt = &g_fish[bf];
                bool pass = false;
                if (g_ladder && i == 0 && A->skill >= 1 && bt->vis > 0.3f) {
                    const Request* R = &REQUESTS[g_stage];
                    if (R->kind == RQ_MINLEN && bt->len < R->min_len) pass = true;
                    if (R->sp >= 0 && bt->sp != R->sp && !sp_junk(bt->sp)) pass = true;
                }
                if (A->strike_t >= A->react_t && !pass) {
                    A->want_strike = true;
                    A->react_t = 0;
                }
                break;
            }
            A->react_t = 0;
            if (bf >= 0 && g_fish[bf].state == F_NIBBLE) {
                // a nibble: the impatient yank too soon
                if (A->dip_v < -0.6f && A->think_t <= 0) {
                    A->think_t = 0.5f;
                    if (rng_f(r) < k->early + st->impatience) A->want_strike = true;
                }
                break;
            }
            if (bf >= 0) break;
            // working the bait; a request for a hunter means keeping it moving
            float twr = st->twitch_rate, retr = st->retrieve;
            if (g_ladder && i == 0 && REQUESTS[g_stage].sp >= 0 && SPECIES[REQUESTS[g_stage].sp].chase > 0.7f) {
                twr = 0.5f;
                retr = 0.45f;
            }
            if (A->think_t <= 0) {
                A->think_t = rng_range(r, 0.25f, 0.5f);
                if (rng_f(r) < twr * 0.375f) A->want_twitch = true;
            }
            if (retr > 0 && fmodf(waited + i, 4.0f) < 4.0f * retr && waited > 1.5f) A->want_reel = true;
            if (waited > A->patience) {
                A->want_retrieve = true;
                A->patience = 99;
            }
            break;
        }
        case A_FIGHT: {
            Fish* f = &g_fish[A->fish];
            if (A->think_t <= 0) {
                A->think_t = maxf(0.05f, k->fight_react * rng_range(r, 0.7f, 1.3f));
                bool running = f->phase == FP_RUN || f->phase == FP_LAST || f->phase == FP_DIVE;
                float lo = k->t_lo, hi = k->t_hi + st->greed;
                if (A->tension > hi || (running && A->tension > lo + 0.12f && rng_f(r) < 0.6f + 0.15f * A->skill)) A->intent = 0;
                else if (A->tension < lo || !running) A->intent = 2;
                // fumbles: easier cpus hang on too long now and then
                if (rng_f(r) < 0.04f * (2 - A->skill) + (A->style == ST_BRUTE ? 0.04f : 0)) A->intent = 2;
                // steer against the run, a beat late
                V3 foot = foot_of(i);
                V3 rel = v3_sub(f->p, foot);
                float dl = sqrtf(rel.x * rel.x + rel.z * rel.z) + 1e-4f;
                V3 away = v3(rel.x / dl, 0, rel.z / dl), right = v3(-away.z, 0, away.x);
                V3 run = v3(sinf(f->run_dir), 0, cosf(f->run_dir));
                float lat = running ? v3_dot(run, right) : 0;
                A->want_steer = clampf(-lat * 1.6f, -1, 1) * (0.4f + 0.3f * A->skill);
            }
            A->want_reel = A->intent == 2;
            break;
        }
        default:
            A->intent = 0;
            A->want_steer = 0;
            break;
    }
}

// ---------------------------------------------------------------- autotest bot

static float s_fuzz_t[MAX_ANGLERS];
static int s_fuzz_mode[MAX_ANGLERS];
static V3 s_fuzz_p[MAX_ANGLERS];
bool g_bot_offline[MAX_ANGLERS];
int g_fuzz;
Rng g_fuzz_rng;
int g_bot_tap[MAX_ANGLERS];
static u32 s_bot_btn[MAX_ANGLERS];
static bool s_bot_released[MAX_ANGLERS];

static void bot_reset(void) {
    memset(s_fuzz_t, 0, sizeof s_fuzz_t);
    memset(s_fuzz_mode, 0, sizeof s_fuzz_mode);
    memset(g_bot_tap, 0, sizeof g_bot_tap);
    memset(s_bot_btn, 0, sizeof s_bot_btn);
    memset(s_bot_released, 0, sizeof s_bot_released);
    memset(g_bot_offline, 0, sizeof g_bot_offline);
}
int g_pause_step;

// chaos on top of the bot: pointer teleports past the screen edges, button mashing, pad drops
static void fuzz_input(int i, float* x, float* y, u32* btn) {
    Rng* r = &g_fuzz_rng;
    Angler* A = &g_ang[i];
    s_fuzz_t[i] -= DT;
    if (s_fuzz_t[i] <= 0) {
        if (s_fuzz_mode[i] == 4) {
            sim_connect(A->pad, true);
            g_bot_offline[i] = false;
        }
        s_fuzz_mode[i] = rng_int(r, 10) == 0 ? 4 : rng_int(r, 4);
        s_fuzz_t[i] = rng_range(r, 0.6f, 2.5f);
        s_fuzz_p[i] = v3(*x, 0, *y);
        if (s_fuzz_mode[i] == 4) {
            sim_hold(A->pad, 0);
            sim_connect(A->pad, false);
            g_bot_offline[i] = true;
        }
    }
    switch (s_fuzz_mode[i]) {
        case 1:
            if (rng_f(r) < 0.2f) s_fuzz_p[i] = v3(rng_range(r, -120, UI_W + 120), 0, rng_range(r, -120, UI_H + 120));
            *x = s_fuzz_p[i].x;
            *y = s_fuzz_p[i].z;
            break;
        case 2: *btn = (rng_f(r) < 0.5f ? BTN_A : 0) | (rng_f(r) < 0.2f ? BTN_B : 0); break;
        case 3:
            *x = ((int)(g_time * 60) & 1) ? -50 : UI_W + 50;
            *y = rng_range(r, 0, UI_H);
            break;
        default: break;
    }
}

// the bot plays a human slot through the real pad: pointer on the water, A to load and strike
static void drive_bot(int i) {
    Angler* A = &g_ang[i];
    float x = UI_W * 0.5f, y = UI_H * 0.6f;
    u32 btn = 0;
    V3 aim = A->st == A_READY || A->st == A_CHARGE ? A->want_aim : A->lure;
    view_project_world(aim, &x, &y);
    if (A->st == A_FIGHT || A->st == A_WAIT) {
        float ax, ay;
        if (view_project_world(v3(A->at.x, DECK_Y + 1.2f, A->at.z), &ax, &ay)) {
            // pointer right of the angler swings the rod to screen right (-x)
            x = ax + A->want_steer * 160.0f;
            y = ay - 80;
        }
    }
    if (g_bot_tap[i] > 0) {
        g_bot_tap[i]--;
        btn |= g_bot_tap[i] > 0 ? BTN_A : 0;
    }
    switch (A->st) {
        case A_READY:
            // a fresh press: let go first if a was still down from the last fish, then hold
            if (!(s_bot_btn[i] & BTN_A)) s_bot_released[i] = true;
            if (s_bot_released[i] && A->plan_t <= 0 && A->intent == 1 && g_phase == PH_PLAY) btn |= BTN_A;
            break;
        case A_CHARGE:
            if (A->power < A->want_power || A->pdir < 0 || A->st_t < 0.05f) btn |= BTN_A;
            if (A->pdir > 0 && A->power + CHARGE_RATE * DT >= A->want_power) btn &= ~BTN_A;
            break;
        case A_WAIT:
            if (A->want_strike || A->want_twitch) g_bot_tap[i] = 3;
            if (A->want_reel) btn |= BTN_A;
            if (A->want_retrieve) btn |= BTN_B;
            break;
        case A_FIGHT:
            if (A->want_reel) btn |= BTN_A;
            break;
        default: break;
    }
    if (A->st != A_READY) s_bot_released[i] = false;
    // the cpu side already acted on these wants this frame; the pad replays them next frame
    A->want_strike = A->want_twitch = A->want_retrieve = false;
    if (g_fuzz && g_phase == PH_PLAY) fuzz_input(i, &x, &y, &btn);
    if (i == 0 && g_pause_step == 1) {
        btn |= BTN_PLUS;
        g_pause_step = 2;
    }
    if (g_bot_offline[i]) return;
    s_bot_btn[i] = btn;
    sim_point(A->pad, x, y);
    sim_hold(A->pad, btn);
}
