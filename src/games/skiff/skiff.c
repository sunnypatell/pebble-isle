// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// harbor havoc: motor skiffs with swivel deck cannons duelling inside a walled harbor at
// sunset. the stick or d-pad drives, the pointer aims, A fires a ball that banks once off
// the stonework, B drops a drifting mine. last skiff afloat takes the round
#include "skiff.h"
#include "../../core/app.h"
#include "../../core/crowd.h"
#include "../../core/draw2d.h"
#include "../../core/fx.h"
#include "../../core/hud.h"
#include "../../core/input.h"
#include "../../core/labels.h"
#include "../../core/mem.h"
#include "../../core/test.h"
#include "../../core/world.h"

#include <ogc/lwp_watchdog.h>
#include <stdio.h>

// section timings for the autotest log (where the frame goes)
enum { PF_INPUT, PF_BOATS, PF_WATER_SIM, PF_SKY, PF_ISLAND, PF_ARENA, PF_BOATS_DRAW, PF_SEA, PF_WATER_DRAW, PF_AFTER, PF_FX, PF_HUD, PF_COUNT };
static const char* PF_NAME[PF_COUNT] = {"input", "boats", "water_sim", "sky", "island", "arena", "boats_draw", "sea", "water_draw", "after", "fx", "hud"};
static u64 s_pf[PF_COUNT], s_pf_t;
static u32 s_pf_n;
static void pf_begin(void) { s_pf_t = gettime(); }
static void pf_mark(int k) {
    u64 t = gettime();
    s_pf[k] += t - s_pf_t;
    s_pf_t = t;
}

#define INTRO_TIME   3.0f
#define ROUND_TIME   45.0f
#define TRADE_T      0.4f          // shots already in the air this long after the last sinking still count
#define ROUND_END_T  2.6f
#define FINISH_T     2.3f
#define TALLY_T      3.6f
#define MAX_ROUNDS   9

enum { PH_INTRO, PH_PLAY, PH_ROUND_END, PH_FINISH, PH_TALLY };

// ---- the solo ladder: handcrafted missions against mission craft, three lives, a card before each
#define MISSION_TIME 120.0f
typedef struct { u8 kind; float x, z, h, px, pz; } Craft;
typedef struct {
    const char* name;
    const char* brief;
    u8 layout;
    bool booms, fog;
    float current, crew;
    int n;
    Craft c[6];
} Mission;

#define LQ LAYOUT_LANTERN_QUAY
#define BY LAYOUT_BOATYARD
#define G BK_GUNBUOY
#define D BK_DINGHY
#define H BK_HUNTER
#define M BK_MORTAR
#define S BK_SCOUT
#define I BK_IRONCLAD
// twenty handcrafted missions, each a little harder than the last: a new craft, a new layout or a new twist, and better crews
static const Mission MISSIONS[] = {
    {"Moorings", "Sink the two gun buoys.", LQ, false, false, 0, 1, 2, {{G, 6, -5.5f, 0, 0, 0}, {G, 8, 5.5f, 0, 0, 0}}},
    {"Harbor Patrol", "A patrol dinghy and a gun buoy.", LQ, false, false, 0, 1, 2, {{D, 4, -5.5f, 1.57f, 11, -5.6f}, {G, 8, 5.5f, 0, 0, 0}}},
    {"The Hunter", "It chases, and it banks its shots.", LQ, false, false, 0, 1.6f, 1, {{H, 11, -6.5f, -2.2f, 0, 0}}},
    {"Crossfire", "Three gun buoys cover the basin.", LQ, false, false, 0, 0.6f, 3, {{G, 6, -5.5f, 0, 0, 0}, {G, 8, 5.5f, 0, 0, 0}, {G, 1, 0, 0, 0, 0}}},
    {"Mortar Barge", "Keep moving: watch for the red rings.", LQ, false, false, 0, 1, 3,
     {{M, 11, -6.5f, 3.14f, 0, 0}, {G, 1, 0, 0, 0, 0}, {G, 8, 5.5f, 0, 0, 0}}},
    {"Mine Layer", "Two scouts seeding the harbor.", LQ, false, false, 0, 1, 2, {{S, 11, -6.5f, -1.57f, 0, 0}, {S, 11.5f, 1.5f, -1.57f, 0, 0}}},
    {"Boom Gate", "The booms swing shut at 1:35.", LQ, true, false, 0, 0.8f, 2, {{H, 11, -6.5f, -2.2f, 0, 0}, {D, 5, 5.5f, 1.57f, 11, 6.5f}}},
    {"Ironclad", "Plated hull: two hits to sink.", LQ, false, false, 0, 0, 2, {{I, 11.5f, 1.5f, -1.57f, 0, 0}, {D, 5, 5.5f, 1.57f, 11, 6.5f}}},
    {"Fog Bank", "They only show up close.", LQ, false, true, 0, 0.5f, 2, {{D, 4, -5.5f, 1.57f, 11, -5.6f}, {D, 5, 5.5f, 1.57f, 11, 6.5f}}},
    {"The Pack", "Two hunters working together.", LQ, false, false, 0, 2, 2, {{H, 11, -6.5f, -2.2f, 0, 0}, {H, 11.5f, 1.5f, -1.57f, 0, 0}}},
    {"Bombardment", "Two barges and a scout in the boatyard.", BY, false, false, 0, 1.8f, 3,
     {{M, 10, -6.5f, 3.14f, 0, 0}, {M, 10, 5, 3.14f, 0, 0}, {S, 11.5f, -1, -1.57f, 0, 0}}},
    {"Undertow", "A current runs around the basin.", LQ, false, false, 1.6f, 0.4f, 3,
     {{H, 11, -6.5f, -2.2f, 0, 0}, {G, 6, -5.5f, 0, 0, 0}, {G, 8, 5.5f, 0, 0, 0}}},
    {"Sandbar", "The shallows drag at your hull.", BY, false, false, 0, 0.4f, 3,
     {{I, 11.5f, -1, -1.57f, 0, 0}, {S, 10, -6.5f, -1.57f, 0, 0}, {S, 10, 5, -1.57f, 0, 0}}},
    {"Shadows", "Two hunters inside the fog.", BY, false, true, 0, 0.6f, 2, {{H, 10, -6.5f, -2.2f, 0, 0}, {H, 10, 5, -1.57f, 0, 0}}},
    {"Siege", "Two barges behind two ironclads.", BY, false, false, 0, 0.2f, 4,
     {{M, 10, -6.5f, 3.14f, 0, 0}, {M, 10, 5, 3.14f, 0, 0}, {I, 8, 1.5f, -1.57f, 0, 0}, {I, 11.5f, -1, -1.57f, 0, 0}}},
    {"Minefield", "Three scouts and a gun buoy, in the current.", LQ, false, false, 1.2f, 2, 4,
     {{S, 11, -6.5f, -1.57f, 0, 0}, {S, 11.5f, 1.5f, -1.57f, 0, 0}, {S, 8, 5.5f, -1.57f, 0, 0}, {G, 1, 0, 0, 0, 0}}},
    {"Iron Line", "Two ironclads and a hunter.", BY, false, false, 0, 0.9f, 3,
     {{I, 11.5f, -1, -1.57f, 0, 0}, {I, 8, 1.5f, -1.57f, 0, 0}, {H, 10, -6.5f, -2.2f, 0, 0}}},
    {"Night Watch", "Fog, booms, and a barge behind it all.", LQ, true, true, 0, 2, 3,
     {{H, 11, -6.5f, -2.2f, 0, 0}, {H, 11.5f, 1.5f, -1.57f, 0, 0}, {M, 8, 5.5f, 3.14f, 0, 0}}},
    {"Armada", "One of everything, in the current.", BY, false, false, 1.2f, 0.6f, 6,
     {{H, 10, -6.5f, -2.2f, 0, 0}, {I, 11.5f, -1, -1.57f, 0, 0}, {S, 10, 5, -1.57f, 0, 0}, {M, 12, 6.5f, 3.14f, 0, 0}, {D, 4, -5.5f, 1.57f, 9, -5.5f}, {G, 8, 1.5f, 0, 0, 0}}},
    {"Flagship", "Two ironclads, two hunters, closing booms.", LQ, true, false, 0, 1, 4,
     {{I, 11.5f, 1.5f, -1.57f, 0, 0}, {I, 8, 5.5f, -1.57f, 0, 0}, {H, 11, -6.5f, -2.2f, 0, 0}, {H, 6, -5.5f, -2.2f, 0, 0}}},
};
#undef G
#undef D
#undef H
#undef M
#undef S
#undef I
#define N_MISSIONS ARRAY_LEN(MISSIONS)

typedef struct {
    bool human, bot, autop;
    int pad, style, wins, sinks, deaths;
    float lost_t, auto_time;
    bool prev_a, prev_b;
    float px, py;               // pointer in ui space
    float fire_buf;
} Player;

Rng g_srng;
int g_freeze;
bool g_live, g_truce;
float g_shake, g_time;

static MatchSetup s_set;
static Player s_pl[MAX_PLAYERS];
static int s_n, s_phase, s_round, s_need, s_round_winner;
static bool s_solo, s_time_up, s_duel;
static int s_layout = -1;
static int s_mission, s_lives, s_cleared, s_nboats_total;

// once the last one is cleared s_mission stands one past the end, with that mission still on screen
static int mission_at(void) { return clampi(s_mission, 0, (int)N_MISSIONS - 1); }
static const Mission* mission(void) { return &MISSIONS[mission_at()]; }
static float s_pt, s_clock, s_total;
static int s_play_frames;
static TimeOfDay s_prev_time;
static Camera s_cam;
static float s_th, s_aspect;
static V3 s_fwd, s_right, s_up;
static int s_motor = -1;
static char s_ann[64];
static float s_ann_t = 99, s_settle;

// autotest
static bool s_fuzz;
static Rng s_fuzz_rng;
static u32 s_tris_peak, s_draws_peak;
// scripted pause and disconnect (autotest gates)
static int s_pause_at, s_pause_step, s_pause_n, s_disc_at, s_disc_len;
static bool s_bot_off, s_disc_seen;
static float s_clock_at_pause;
static u32 s_upd_frame;
static int s_shot_fire, s_shot_bank, s_shot_sink, s_banks_total, s_sinks_total;
static int s_lead_changes, s_leader = -1;
static float s_prev_total;

const Peb* skiff_peb_of(int slot) {
    if (slot >= 0 && slot < s_n) return &s_set.peb[slot];
    // mission crews come from the sample cast
    int c = peb_sample_count();
    return slot >= MAX_PLAYERS && c > 0 ? peb_sample((slot * 5 + 3) % c) : NULL;
}

// ---------------------------------------------------------------- camera

// one fixed three-quarter view that holds the whole harbour, on 16:9 and 4:3 alike
static void cam_place(float pitch, float tz, float dist) {
    V3 tgt = to_world(0, 0, tz);
    s_cam.eye = v3(tgt.x, tgt.y + sinf(pitch) * dist, tgt.z + cosf(pitch) * dist);
    s_cam.target = tgt;
    s_fwd = v3_norm(v3_sub(s_cam.target, s_cam.eye));
    s_right = v3_norm(v3_cross(s_fwd, s_cam.up));
    s_up = v3_cross(s_right, s_fwd);
}

static void project(float x, float y, float z, float* ux, float* uy);

// the near wall spans the screen edge to edge and sits on the bottom of the frame, on 16:9 and
// 4:3 alike: solve the distance for the width, then slide the aim point for the bottom edge
static float s_pitch;

// near wall edge to edge on the bottom of the frame, far coping just under the hud
static void camera_solve(float pitch, float* dist_out) {
    float cx = ARENA_HX + WALL_T - 0.25f, cz = ARENA_HZ + WALL_T;
    float tz0 = -10, tz1 = 10, dist = 30;
    for (int it = 0; it < 22; it++) {
        float tz = (tz0 + tz1) * 0.5f, d0 = 6, d1 = 90;
        for (int k = 0; k < 22; k++) {
            dist = (d0 + d1) * 0.5f;
            cam_place(pitch, tz, dist);
            float ux, uy;
            project(cx, WALL_TOP, cz - 0.4f, &ux, &uy);
            if (ux > UI_W - 1) d0 = dist;
            else d1 = dist;
        }
        float ux, uy;
        project(0, WALL_TOP, cz - 0.3f, &ux, &uy);
        if (uy > UI_H - 4) tz0 = tz;
        else tz1 = tz;
    }
    *dist_out = dist;
}

static void camera_setup(void) {
    s_aspect = UI_W / UI_H;
    float tan_h = 0.72f;
    s_th = tan_h / s_aspect;
    s_cam.up = v3(0, 1, 0);
    s_cam.fovy = 2 * atanf(s_th) * 180.0f / PI_F;
    s_cam.znear = 0.5f;
    s_cam.zfar = 700;
    float far_y = UI_SAFE_Y + 38 + 22, p0 = 30 * PI_F / 180, p1 = 72 * PI_F / 180, dist = 30, fy = 0, fx;
    for (int it = 0; it < 18; it++) {
        s_pitch = (p0 + p1) * 0.5f;
        camera_solve(s_pitch, &dist);
        project(0, WALL_TOP, -ARENA_HZ - WALL_T, &fx, &fy);
        if (fy < far_y) p1 = s_pitch;
        else p0 = s_pitch;
    }
    test_log("skiff camera: fovy %.1f pitch %.1f dist %.1f, far wall at y=%.0f", s_cam.fovy, s_pitch * 180 / PI_F, dist, fy);
}

// pointer -> point on the cannon plane, from the fixed (unshaken) camera
static bool pick(float ux, float uy, float* x, float* z) {
    float nx = ux / UI_W * 2 - 1, ny = 1 - uy / UI_H * 2;
    V3 d = v3_norm(v3_add(s_fwd, v3_add(v3_scale(s_right, nx * s_th * s_aspect), v3_scale(s_up, ny * s_th))));
    if (d.y > -0.01f) return false;
    float t = (g_org.y + BALL_Y - s_cam.eye.y) / d.y;
    *x = s_cam.eye.x + d.x * t - g_org.x;
    *z = s_cam.eye.z + d.z * t - g_org.z;
    return true;
}

static void project(float x, float y, float z, float* ux, float* uy) {
    V3 p = v3_sub(to_world(x, y, z), s_cam.eye);
    float d = maxf(v3_dot(p, s_fwd), 0.1f);
    *ux = (v3_dot(p, s_right) / (d * s_th * s_aspect) + 1) * 0.5f * UI_W;
    *uy = (1 - v3_dot(p, s_up) / (d * s_th)) * 0.5f * UI_H;
}

// ---------------------------------------------------------------- flow helpers

static void announce(const char* s) {
    snprintf(s_ann, sizeof s_ann, "%s", s);
    s_ann_t = 0;
}

static int alive_count(int* last) {
    int n = 0;
    for (int i = 0; i < g_nboats; i++)
        if (g_boat[i].used && g_boat[i].alive) {
            n++;
            if (last) *last = i;
        }
    return n;
}

static bool match_over(void) {
    for (int i = 0; i < s_n; i++)
        if (s_pl[i].wins >= s_need) return true;
    return s_round >= MAX_ROUNDS - 1;
}

// the slot leading on rounds won, then sinkings; -1 when that is shared
static int match_winner(void) {
    int best = -1, top = -1;
    for (int i = 0; i < s_n; i++) {
        int sc = s_pl[i].wins * 100 + s_pl[i].sinks;
        if (sc > top) top = sc, best = i;
        else if (sc == top) best = -1;
    }
    return best;
}

// the harbour geometry, its meshes and the water's baked view all follow the layout
static void load_layout(int layout) {
    if (layout == s_layout) return;
    test_exempt_frame();
    if (s_layout >= 0) {
        arena_meshes_free();
        water_free();
    }
    s_layout = layout;
    arena_build(layout);
    arena_meshes_build();
    water_init();
    camera_setup();
    water_bake_view(s_cam.eye);
}

// two skippers start on a diagonal, three on an even triangle, four in the corners. everyone trades places each round
static void start_place(int i, float* x, float* z, float* h) {
    static const u8 TWO[4][2] = {{0, 1}, {3, 2}, {1, 0}, {2, 3}};
    static const float THREE[3][2] = {{0, -6.2f}, {7.2f, 6.2f}, {-7.2f, 6.2f}};
    int deal = (int)(s_set.seed * 2654435761u >> 24), r = s_round + deal;
    if (!s_solo && s_n == 3) {
        const float *p = THREE[(i + r + deal / 4) % 3], side = r & 1 ? -1.0f : 1.0f;
        *x = p[0] * side;
        *z = p[1] * side;
        *h = atan2f(-*x, -*z);
        return;
    }
    const float* p = g_arena.spawn[s_solo ? 3 : s_n == 2 ? TWO[r & 3][i] : (i + r) & 3];
    *x = p[0];
    *z = p[1];
    *h = p[2];
}

static void round_begin(void) {
    s_duel = false;
    music_set_layer(0);
    if (s_solo) load_layout(mission()->layout);
    g_arena.current = s_solo ? mission()->current : 0;
    boats_reset();
    water_reset();
    fx_clear();
    for (int i = 0; i < g_arena.nobs; i++) {
        g_arena.obs[i].alive = true;
        g_arena.obs[i].hp = 1;
    }
    g_arena.boom_at = s_solo ? (mission()->booms ? 25.0f : 0) : 18.0f;
    if (s_solo) {
        const Mission* M = mission();
        for (int k = 0; k < M->n; k++) {
            const Craft* c = &M->c[k];
            boat_spawn(1 + k, MAX_PLAYERS + k, c->kind, c->x, c->z, c->h);
            g_boat[1 + k].team = 1;
            ai_init_kind(1 + k, c->kind, M->crew, c->px, c->pz, s_set.seed + 97u * (u32)s_mission + (u32)k);
        }
    }
    s_nboats_total = g_nboats;
    for (int i = 0; i < s_n; i++) {
        float x, z, h;
        start_place(i, &x, &z, &h);
        boat_spawn(i, i, BK_SKIFF, x, z, h);
        Player* P = &s_pl[i];
        ai_init(i, P->human ? test_get_int("bot_skill", 1) : s_set.cpu_skill, P->style, s_set.seed + 31u * (u32)s_round + 7u);
        float ux, uy;
        project(g_boat[i].aim_x, BALL_Y, g_boat[i].aim_z, &ux, &uy);
        P->px = ux;
        P->py = uy;
    }
    s_phase = PH_INTRO;
    s_pt = 0;
    s_clock = 0;
    s_settle = 0;
    s_time_up = g_truce = false;
    arena_booms_update(0);
}

static const char* KIND_NAME[BK_COUNT] = {"Skiff", "Gun buoy", "Patrol dinghy", "Hunter", "Mortar barge", "Scout", "Ironclad"};

static const char* name_of(int i) { return i >= 0 && i < s_n ? s_set.peb[i].name : KIND_NAME[g_boat[clampi(i, 0, MAX_BOATS - 1)].kind]; }

void game_on_sink(int victim, int killer, int cause) {
    if (victim < s_n) s_pl[victim].deaths++;
    if (killer >= 0 && killer < s_n && killer != victim) s_pl[killer].sinks++;
    if (killer >= 0 && killer != victim) g_boat[killer].sinks++;
    s_sinks_total++;
    game_rumble(victim, 18);
    if (killer != victim) game_rumble(killer, 8);
    char msg[64];
    if (s_solo && victim > 0) snprintf(msg, sizeof msg, "%s sunk", name_of(victim));
    else if (cause == CAUSE_OWN) snprintf(msg, sizeof msg, "%s sank their own skiff", name_of(victim));
    else if (cause == CAUSE_MINE) snprintf(msg, sizeof msg, "%s's mine sank %s", name_of(killer), name_of(victim));
    else snprintf(msg, sizeof msg, "%s sank %s", name_of(killer), name_of(victim));
    announce(msg);
    test_log("skiff sink: %s by %s (%s) at %.1fs", name_of(victim), name_of(killer), cause == CAUSE_OWN ? "own" : cause == CAUSE_MINE ? "mine" : "shot", s_clock);
    sfx_play(SFX_AWW, 0.25f, 1.0f, 0);
    if (test_active() && !s_shot_sink) s_shot_sink = 4;
}

void game_rumble(int slot, int frames) {
    if (slot >= 0 && slot < s_n && s_pl[slot].human) input_rumble(s_pl[slot].pad, frames);
}

void game_on_hit(int victim, int shooter) {
    (void)victim;
    (void)shooter;
}

void game_on_bank(int shooter) {
    s_banks_total++;
    if (test_active() && !s_shot_bank) s_shot_bank = 3;
    (void)shooter;
}

// ---------------------------------------------------------------- players

static void watch_remote(int i) {
    Player* P = &s_pl[i];
    if (!P->human) return;
    bool lost = !g_pad[P->pad].connected;
    P->lost_t = lost ? P->lost_t + DT : 0;
    char msg[48];
    if (!P->autop && P->lost_t > 0.5f) {
        P->autop = true;
        ai_init(i, 1, P->style, s_set.seed + 991u);
        snprintf(msg, sizeof msg, "P%d disconnected. CPU is covering.", i + 1);
        announce(msg);
    } else if (P->autop && !lost) {
        P->autop = false;
        snprintf(msg, sizeof msg, "P%d reconnected", i + 1);
        announce(msg);
    }
    if (P->autop && s_phase == PH_PLAY) P->auto_time += DT;
}

// the bot plays a human slot through the real pad: d-pad for the helm, pointer and buttons
static void bot_drive(int i, const AiOut* o) {
    Player* P = &s_pl[i];
    u32 held = 0;
    if (s_bot_off && i == 0) return;
    if (i == 0 && s_pause_at > 0 && s_pause_step == 0 && s_phase == PH_PLAY && s_play_frames >= s_pause_at) {
        held |= BTN_PLUS;
        s_pause_step = 1;
        s_clock_at_pause = s_clock;
        test_log("skiff pause: pressed + at clock %.2f", s_clock);
    }
    float m = sqrtf(o->dx * o->dx + o->dz * o->dz);
    if (m > 0.3f) {
        if (o->dx > 0.38f * m) held |= BTN_RIGHT;
        if (o->dx < -0.38f * m) held |= BTN_LEFT;
        if (o->dz > 0.38f * m) held |= BTN_DOWN;
        if (o->dz < -0.38f * m) held |= BTN_UP;
    }
    float ux, uy;
    project(o->ax, BALL_Y, o->az, &ux, &uy);
    if (o->fire) held |= BTN_A;
    if (o->mine) held |= BTN_B;
    if (s_fuzz && s_phase == PH_PLAY) {
        Rng* r = &s_fuzz_rng;
        if (rng_f(r) < 0.08f) ux = rng_range(r, -80, UI_W + 80), uy = rng_range(r, -80, UI_H + 80);
        if (rng_f(r) < 0.3f) held ^= BTN_A;
        if (rng_f(r) < 0.05f) held ^= BTN_B;
        if (rng_f(r) < 0.1f) held = rng_u32(r) & (BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT | BTN_A | BTN_B);
        if (rng_f(r) < 0.003f) sim_connect(P->pad, !g_pad[P->pad].connected);
    }
    sim_point(P->pad, ux, uy);
    sim_hold(P->pad, held | (i == 0 && s_pause_step == 1 && s_pause_n == 0 ? BTN_PLUS : 0));
}

static void player_input(int i) {
    Player* P = &s_pl[i];
    Boat* b = &g_boat[i];
    watch_remote(i);
    AiOut o;
    if (!P->human || P->bot || P->autop) ai_update(i, &o);
    if (P->bot && !P->autop) bot_drive(i, &o);
    if (!P->human || P->autop) {
        b->in_x = o.dx;
        b->in_z = o.dz;
        b->aim_x = o.ax;
        b->aim_z = o.az;
        b->in_fire = o.fire;
        b->in_mine = o.mine;
        project(o.ax, BALL_Y, o.az, &P->px, &P->py);
        return;
    }
    const Pad* pad = &g_pad[P->pad];
    float dx = 0, dz = 0;
    if (pad->nunchuk && (fabsf(pad->stick_x) > 0.15f || fabsf(pad->stick_y) > 0.15f)) {
        dx = pad->stick_x;
        dz = -pad->stick_y;
    } else {
        dx = ((pad->held & BTN_RIGHT) ? 1.0f : 0.0f) - ((pad->held & BTN_LEFT) ? 1.0f : 0.0f);
        dz = ((pad->held & BTN_DOWN) ? 1.0f : 0.0f) - ((pad->held & BTN_UP) ? 1.0f : 0.0f);
    }
    float m = sqrtf(dx * dx + dz * dz);
    if (m > 1) dx /= m, dz /= m;
    b->in_x = dx;
    b->in_z = dz;
    P->px = clampf(pad->px, 0, UI_W);
    P->py = clampf(pad->py, 0, UI_H);
    float ax, az;
    if (pick(P->px, P->py, &ax, &az)) {
        b->aim_x = clampf(ax, -ARENA_HX - 6, ARENA_HX + 6);
        b->aim_z = clampf(az, -ARENA_HZ - 6, ARENA_HZ + 6);
    }
    bool a = (pad->held & BTN_A) != 0, bb = (pad->held & (BTN_B | BTN_Z)) != 0;
    // a press just before the cannon is ready still fires
    if (a && !P->prev_a) P->fire_buf = 0.15f;
    P->fire_buf -= DT;
    if (P->fire_buf > 0 && b->fire_cd <= 0 && balls_of(i) < BALLS_PER) {
        b->in_fire = true;
        P->fire_buf = 0;
    }
    if (bb && !P->prev_b) b->in_mine = true;
    P->prev_a = a;
    P->prev_b = bb;
}

static void pose_update(int i) {
    Boat* b = &g_boat[i];
    PebPose* q = &b->pose;
    PebAnim anim = PEB_IDLE;
    PebFace face = FACE_AUTO;
    if (s_phase == PH_TALLY || s_phase == PH_ROUND_END || s_phase == PH_FINISH) {
        bool win = s_phase == PH_TALLY && !s_solo ? i == match_winner() : s_round_winner == i;
        if (win && b->alive) anim = PEB_CELEBRATE, face = FACE_GRIN;
    } else if (b->recoil > 0.3f) {
        face = FACE_DETERMINED;
    } else if (b->hit_t > 0) {
        face = FACE_SURPRISED;
    }
    if (!b->alive) anim = b->sink_t > 0.5f ? PEB_SWIM : PEB_FALL, face = b->sink_t > 1.5f ? FACE_SAD : FACE_SURPRISED;
    if (anim != q->anim) {
        q->anim = anim;
        q->t = 0;
    }
    q->t += DT;
    q->face = face;
    q->lean = clampf(b->thr * 0.12f, 0, 0.15f);
    q->look_x = clampf(wrap_pi(b->turret - b->h) * 0.6f, -1, 1);
}

// ---------------------------------------------------------------- match flow

static void init(const MatchSetup* setup) {
    test_exempt_frame();
    s_set = *setup;
    s_n = clampi(setup->count, 1, MAX_PLAYERS);
    g_srng.s = setup->seed * 747796405u + 2891336453u;
    g_freeze = 0;
    g_shake = 0;
    g_time = 0;
    s_total = 0;
    s_round = 0;
    s_need = s_n <= 2 ? 3 : 2;
    s_solo = s_n == 1 && test_get_int("ladder", 1) != 0;
    s_mission = clampi(test_get_int("mission", 1) - 1, 0, (int)N_MISSIONS - 1);
    s_lives = 3;
    s_cleared = 0;
    s_ann_t = 99;
    s_fuzz = test_get_int("fuzz", 0) != 0;
    s_pause_at = test_get_int("pause_at", 0);
    s_pause_step = s_pause_n = 0;
    s_disc_at = test_get_int("disconnect_at", 0);
    s_disc_len = test_get_int("disconnect_for", 300);
    s_bot_off = s_disc_seen = false;
    s_fuzz_rng.s = setup->seed * 2246822519u + 3266489917u;
    s_tris_peak = s_draws_peak = 0;
    s_shot_fire = s_shot_bank = s_shot_sink = 0;
    s_banks_total = s_sinks_total = 0;
    s_lead_changes = 0;
    s_leader = -1;
    s_prev_total = -1;
    memset(s_pl, 0, sizeof s_pl);

    s_prev_time = world_time();
    world_set_time(TIME_SUNSET);
    // a gentler ramp than the raw sunset one: warm light without turning grey stone pink
    gfx_toon_ramp(rgb(118, 112, 150), rgb(255, 226, 198), 0.36f);
    key_light_init();
    audio_ambience(AMB_HARBOR, false);
    audio_ambience_volume(0.6f);
    g_org = world_spot(SPOT_BAY);
    g_org.y = 0;
    sk_tex_build();
    boats_build();
    s_layout = -1;
    load_layout(s_solo ? mission()->layout : LAYOUT_LANTERN_QUAY);

    for (int i = 0; i < s_n; i++) {
        Player* P = &s_pl[i];
        P->human = setup->human[i];
        P->bot = P->human && test_active();
        P->pad = setup->pad[i];
        // the test bot plays a neutral style; cpus are dealt personalities
        P->style = P->bot ? ST_HUNTER : (int)((setup->seed + (u32)i) % ST_COUNT);
        if (P->bot) {
            sim_connect(P->pad, true);
            sim_hold(P->pad, 0);
        }
    }
    round_begin();
    s_motor = sfx_loop(SFX_MOTOR_LOOP, 0.0f, 0.8f);
    test_log("skiff: %d players, cpu skill %d, seed %u, arena %s, first to %d", s_n, setup->cpu_skill, (unsigned)setup->seed, g_arena.name, s_need);
}

static void end_round(void) {
    int last = -1, n = alive_count(&last);
    s_round_winner = n == 1 ? last : -1;
    g_truce = true;
    balls_spend();
    if (s_solo) {
        int foes = 0;
        for (int i = 1; i < g_nboats; i++) foes += g_boat[i].alive;
        s_round_winner = (foes == 0 && g_boat[0].alive) ? 0 : -1;
        s_time_up = foes > 0 && g_boat[0].alive;
        if (s_round_winner == 0) {
            s_cleared++;
            // a spare life every third mission
            if (s_cleared % 3 == 0) s_lives++;
        } else {
            s_lives--;
        }
        s_phase = PH_ROUND_END;
        s_pt = 0;
        sfx_play(s_round_winner == 0 ? SFX_FANFARE : SFX_AWW, 0.8f, 1.0f, 0);
        test_log("skiff mission %d %s after %.1fs, lives %d", s_mission + 1, s_round_winner == 0 ? "cleared" : "lost", s_clock, s_lives);
        return;
    }
    // on the clock with several afloat, the round goes to the one who sank the most this round
    s_time_up = n > 1;
    if (s_time_up) {
        int best = -1, top = -1;
        bool tie = false;
        for (int i = 0; i < g_nboats; i++) {
            if (!g_boat[i].alive) continue;
            if (g_boat[i].sinks > top) top = g_boat[i].sinks, best = i, tie = false;
            else if (g_boat[i].sinks == top) tie = true;
        }
        if (!tie && top > 0) s_round_winner = best;
        char msg[64];
        if (s_round_winner >= 0) snprintf(msg, sizeof msg, "Time's up. %s sank the most.", name_of(s_round_winner));
        else snprintf(msg, sizeof msg, "Time's up. Nobody takes the round.");
        announce(msg);
    }
    if (s_round_winner >= 0 && s_round_winner < s_n) s_pl[s_round_winner].wins++;
    // the round that decides the match goes straight to the finish
    s_phase = match_over() ? PH_FINISH : PH_ROUND_END;
    s_pt = 0;
    sfx_play(SFX_WHISTLE, 0.85f, 1.0f, 0);
    if (s_phase == PH_FINISH) music_finish();
    test_log("skiff round %d: winner %d after %.1fs", s_round + 1, s_round_winner, s_clock);
}

static int craft_afloat(void) {
    int n = 0;
    for (int i = 1; i < g_nboats; i++) n += g_boat[i].alive;
    return n;
}

static bool skip_pressed(void) {
    for (int i = 0; i < s_n; i++)
        if (s_pl[i].human && !s_pl[i].bot && (g_pad[s_pl[i].pad].down & BTN_A)) return true;
    return false;
}

static void begin_tally(void) {
    s_phase = PH_TALLY;
    s_pt = 0;
    int w = s_solo ? (s_cleared > 0 ? 0 : -1) : match_winner();
    bool all = s_solo && s_mission >= (int)N_MISSIONS;
    sfx_play(s_solo && !all ? SFX_WHISTLE : SFX_FANFARE, 0.8f, 1.0f, 0);
    if (s_solo && !all) music_finish();
    if (w < 0 || !g_boat[w].alive || (s_solo && !all)) return;
    sfx_play(SFX_CHEER, 0.7f, 1.0f, 0);
    fx_burst(FX_CONFETTI, to_world(g_boat[w].x, 2.6f, g_boat[w].z), 60, 5.0f, WHITE, 0.2f);
    game_rumble(w, 20);
}

static void log_summary(void) {
    test_exempt_frame();
    for (int i = 0; i < s_n; i++) {
        Player* P = &s_pl[i];
        Boat* b = &g_boat[i];
        test_log("skiff stats slot %d %s style=%s: wins=%d sinks=%d deaths=%d shots=%d hits=%d banks=%d mines=%d", i, P->human ? "human" : "cpu",
                 ai_style_name(P->style), P->wins, P->sinks, P->deaths, b->shots, b->hits, b->banks, b->mines_laid);
    }
    test_log("skiff fun: rounds=%d lead_changes=%d banks=%d sinks=%d", s_round + 1, s_lead_changes, s_banks_total, s_sinks_total);
    if (!s_solo) {
        int first = 0, second = -1;
        for (int i = 1; i < s_n; i++)
            if (s_pl[i].wins * 100 + s_pl[i].sinks > s_pl[first].wins * 100 + s_pl[first].sinks) first = i;
        for (int i = 0; i < s_n; i++)
            if (i != first && (second < 0 || s_pl[i].wins > s_pl[second].wins)) second = i;
        test_log("skiff winner: slot=%d %s style=%s wins=%d margin=%d", first, s_pl[first].human ? "human" : "cpu", ai_style_name(s_pl[first].style),
                 s_pl[first].wins, second >= 0 ? s_pl[first].wins - s_pl[second].wins : 0);
    } else {
        test_log("skiff ladder: cleared=%d reached=%d", s_cleared, s_mission + 1);
    }
    if (s_pause_at > 0) test_expect(s_pause_step == 3, "pause script stopped at step %d", s_pause_step);
    if (s_disc_at > 0) test_expect(s_disc_seen && !s_pl[0].autop, "disconnect: cpu cover %s, back in control %s", s_disc_seen ? "ok" : "missing", s_pl[0].autop ? "no" : "yes");
    test_log("skiff budget: tris_peak=%u draws_peak=%u", (unsigned)s_tris_peak, (unsigned)s_draws_peak);
    char line[400];
    int n = 0;
    for (int k = 0; k < PF_COUNT; k++)
        n += snprintf(line + n, sizeof line - n, " %s=%.2f", PF_NAME[k], s_pf_n ? ticks_to_microsecs(s_pf[k]) / 1000.0f / s_pf_n : 0.0f);
    test_log("skiff profile ms:%s", line);
}

static bool bad_f(float f) {
    union { float f; u32 u; } v = {f};
    return (v.u & 0x7f800000u) == 0x7f800000u;
}

static void test_hooks(void) {
    if (!test_active()) return;
    u32 tris = gfx_tris_last_frame(), draws = gfx_draws_last_frame();
    if (tris > s_tris_peak) s_tris_peak = tris;
    if (draws > s_draws_peak) s_draws_peak = draws;
    if (s_phase == PH_INTRO && s_round == 0 && s_pt > 1.5f && s_pt <= 1.5f + DT) test_shot("countdown");
    if (s_phase == PH_PLAY) {
        static const int at[] = {2, 6, 12, 20};
        static const char* nm[] = {"early", "underway", "mid", "late"};
        for (int k = 0; k < 4; k++)
            if (s_play_frames == at[k] * 60 && s_round == 0) {
                test_shot(nm[k]);
                test_log("skiff t=%ds tris=%u draws=%u alive=%d", at[k], (unsigned)tris, (unsigned)draws, alive_count(NULL));
            }
        for (int i = 0; i < g_nboats && !s_shot_fire; i++)
            if (g_boat[i].flash > 0.85f && s_play_frames > 90) {
                s_shot_fire = 1;
                test_shot("fire");
            }
        if (s_shot_bank > 0 && --s_shot_bank == 0) {
            s_shot_bank = -1;
            test_shot("bank");
        }
        if (s_shot_sink > 0 && --s_shot_sink == 0) {
            s_shot_sink = -1;
            test_shot("sink");
        }
        int lead = -1, top = 0;
        bool tie = false;
        for (int i = 0; i < s_n; i++) {
            if (s_pl[i].wins > top) top = s_pl[i].wins, lead = i, tie = false;
            else if (s_pl[i].wins == top && top > 0) tie = true;
        }
        if (lead >= 0 && !tie) {
            if (s_leader >= 0 && lead != s_leader) s_lead_changes++;
            s_leader = lead;
        }
    }
    if (s_phase == PH_ROUND_END && s_pt > 0.8f && s_pt <= 0.8f + DT && s_round < 2) test_shot("round_end");
    if (s_phase == PH_TALLY && s_pt > 2.5f && s_pt <= 2.5f + DT) test_shot("tally");
    // invariants and the determinism digest
    test_expect(s_total > s_prev_total, "match time went backwards");
    s_prev_total = s_total;
    test_digest_u32(g_srng.s);
    test_digest_u32((u32)s_phase);
    test_digest_u32(water_digest());
    for (int i = 0; i < g_nboats; i++) {
        Boat* b = &g_boat[i];
        if (!b->used) continue;
        test_expect(!bad_f(b->x) && !bad_f(b->z) && !bad_f(b->vx) && !bad_f(b->vz) && !bad_f(b->h) && !bad_f(b->turret), "boat %d state is nan", i);
        if (b->alive)
            test_expect(fabsf(b->x) < ARENA_HX + 0.2f && fabsf(b->z) < ARENA_HZ + 0.2f, "boat %d left the harbour at %.2f %.2f", i, b->x, b->z);
        test_digest_f32(b->x);
        test_digest_f32(b->z);
        test_digest_f32(b->h);
        test_digest_f32(b->turret);
    }
    for (int k = 0; k < MAX_BALLS; k++)
        if (g_ball[k].used) {
            test_expect(!bad_f(g_ball[k].x) && !bad_f(g_ball[k].z), "ball %d is nan", k);
            test_expect(fabsf(g_ball[k].x) < ARENA_HX + 1 && fabsf(g_ball[k].z) < ARENA_HZ + 1, "ball %d escaped", k);
            test_digest_f32(g_ball[k].x);
            test_digest_f32(g_ball[k].z);
        }
    for (int i = 0; i < g_nboats; i++) test_expect(balls_of(i) <= BALLS_PER, "boat %d has %d balls out", i, balls_of(i));
    for (int i = 0; i < s_n; i++) test_digest_u32((u32)s_pl[i].wins);
}

static bool update(void) {
    s_pt += DT;
    s_total += DT;
    g_time += DT;
    bool live = s_phase == PH_PLAY;
    g_live = live;
    s_upd_frame = gfx_frame_count();
    if (s_pause_step == 2) {
        // first step after resuming: the clock stood still while paused
        test_expect(fabsf(s_clock - s_clock_at_pause) < 3 * DT, "clock moved while paused (%.3f -> %.3f)", s_clock_at_pause, s_clock);
        test_log("skiff pause: resumed at clock %.2f after %d paused frames", s_clock, s_pause_n);
        s_pause_step = 3;
    }
    if (s_disc_at > 0 && s_pl[0].human && test_active()) {
        if (s_play_frames == s_disc_at && !s_bot_off) {
            sim_hold(s_pl[0].pad, 0);
            sim_connect(s_pl[0].pad, false);
            s_bot_off = true;
            test_log("skiff disconnect: pad %d dropped", s_pl[0].pad);
        }
        if (s_bot_off && s_play_frames == s_disc_at + 60) test_shot("disconnected_cpu_covering");
        if (s_bot_off && s_play_frames >= s_disc_at + s_disc_len) {
            sim_connect(s_pl[0].pad, true);
            s_bot_off = false;
            test_log("skiff disconnect: pad back, cpu covered %.1fs", s_pl[0].auto_time);
        }
        if (s_pl[0].autop) s_disc_seen = true;
    }
    pf_begin();
    s_pf_n++;
    ai_look_around();
    for (int i = 0; i < s_n; i++) {
        player_input(i);
        // the helm and the trigger only answer once the round is on
        if (!live) {
            Boat* b = &g_boat[i];
            b->in_x = b->in_z = 0;
            b->in_fire = b->in_mine = false;
        }
    }
    bool fog = s_solo && mission()->fog;
    for (int i = s_n; i < g_nboats; i++) {
        AiOut o;
        Boat* b = &g_boat[i];
        // in fog a craft shows up close, or for a moment behind its own muzzle flash; mist rolls over the change
        float dx = b->x - g_boat[0].x, dz = b->z - g_boat[0].z, sight = b->visible ? 8.2f : 7.5f;
        b->glimpse = b->flash > 0 ? 0.5f : maxf(0, b->glimpse - DT);
        bool seen = !fog || b->sinking || b->glimpse > 0 || dx * dx + dz * dz < sight * sight;
        if (seen != b->visible && live)
            for (int k = 0; k < 7; k++)
                fx_spawn(FX_PUFF, to_world(b->x + rng_range(&g_srng, -1.2f, 1.2f), 0.5f + 0.1f * k, b->z + rng_range(&g_srng, -1.2f, 1.2f)),
                         v3(rng_range(&g_srng, -0.9f, 0.9f), 0.2f, rng_range(&g_srng, -0.9f, 0.9f)), rgba(206, 200, 202, 170), 2.4f, 0.9f);
        b->visible = seen;
        enemy_update(i, &o);
        b->in_x = live ? o.dx : 0;
        b->in_z = live ? o.dz : 0;
        b->aim_x = o.ax;
        b->aim_z = o.az;
        b->in_fire = live && o.fire;
        b->in_mine = live && o.mine;
    }
    switch (s_phase) {
        case PH_INTRO: {
            float len = s_round == 0 ? INTRO_TIME : 2.2f;
            if (s_pt >= len) {
                s_phase = PH_PLAY;
                s_pt = 0;
                if (s_round > 0) sfx_play(SFX_COUNT_GO, 0.9f, 1.0f, 0);
            }
            break;
        }
        case PH_PLAY: {
            s_clock += DT;
            s_play_frames++;
            if (arena_booms_update(s_clock)) {
                announce("The log booms are swinging shut");
                sfx_play(SFX_FOGHORN, 0.7f, 1.0f, 0);
            }
            if (!s_duel && !s_solo && g_nboats > 2 && alive_count(NULL) == 2) {
                s_duel = true;
                music_set_layer(0.8f);
            }
            // shots already on their way can still trade; after that whoever is left is safe
            bool decided = s_solo ? craft_afloat() == 0 || !g_boat[0].alive : alive_count(NULL) <= 1;
            bool clock_out = s_clock >= (s_solo ? MISSION_TIME : ROUND_TIME);
            if (decided) s_settle += DT;
            if (s_settle > TRADE_T && !g_truce) {
                g_truce = true;
                balls_spend();
            }
            if (s_settle > 1.0f || clock_out) end_round();
            break;
        }
        case PH_ROUND_END: {
            if (s_pt >= ROUND_END_T) {
                if (s_solo && s_round_winner == 0) s_mission++;
                if (s_solo && (s_lives <= 0 || s_mission >= (int)N_MISSIONS || s_round >= test_get_int("max_rounds", 60))) begin_tally();
                else {
                    s_round++;
                    round_begin();
                }
            }
            break;
        }
        case PH_FINISH:
            if (s_pt >= FINISH_T) begin_tally();
            break;
        case PH_TALLY:
            if (s_pt >= TALLY_T || (s_pt > 0.8f && skip_pressed())) {
                if (test_active()) log_summary();
                return true;   // still in the tally: the fade to the results draws this view
            }
            break;
    }
    pf_mark(PF_INPUT);
    if (g_freeze > 0) {
        g_freeze--;
    } else {
        boats_step(live);
        pf_mark(PF_BOATS);
        water_step();
        pf_mark(PF_WATER_SIM);
    }
    for (int i = 0; i < g_nboats; i++) pose_update(i);
    g_shake = approach(g_shake, 0, 7.0f);
    s_ann_t += DT;
    // one harbour motor bed that follows the throttles on the water
    float thr = 0;
    for (int i = 0; i < g_nboats; i++)
        if (g_boat[i].alive) thr += g_boat[i].thr;
    if (s_motor >= 0) sfx_loop_set(s_motor, clampf(0.1f + thr * 0.08f, 0, 0.4f), 0.8f + thr * 0.08f, 0);
    test_hooks();
    return false;
}

// ---------------------------------------------------------------- drawing

static void draw_cursors(void) {
    if (s_phase != PH_PLAY && s_phase != PH_INTRO) return;
    float a = s_phase == PH_INTRO && s_round == 0 ? smoothstep(2.4f, 2.9f, s_pt) : 1.0f;
    if (a <= 0) return;
    for (int i = 0; i < s_n; i++) {
        Player* P = &s_pl[i];
        if (!P->human || !g_boat[i].alive) continue;
        d2_pointer(P->px, P->py, i, g_boat[i].recoil, a);
    }
}

static void draw_tags(void) {
    if (s_phase != PH_INTRO) return;
    float a = s_round == 0 ? smoothstep(1.9f, 2.3f, s_pt) * (1 - smoothstep(3.0f, 3.4f, s_pt)) : saturate(s_pt * 2) * (1 - smoothstep(2.0f, 2.6f, s_pt));
    if (a <= 0) return;
    labels_begin();
    for (int i = 0; i < s_n; i++) {
        Boat* b = &g_boat[i];
        char tag[40];
        if (s_pl[i].human) snprintf(tag, sizeof tag, "P%d  %s", i + 1, s_set.peb[i].name);
        else snprintf(tag, sizeof tag, "%s \xb7 %s", s_set.peb[i].name, ai_style_name(s_pl[i].style));
        float x, y;
        // the intro camera is still moving, so go through the live projection
        if (!gfx_project(to_world(b->x, 1.9f, b->z), &x, &y)) continue;
        labels_add(i, x, y, tag, PLAYER_COLORS_DARK[i], WHITE, 2, a);
    }
    labels_draw();
}

static void draw_announce(void) {
    if (s_ann_t > 2.6f || !s_ann[0]) return;
    float a = saturate(s_ann_t / 0.2f) * (1 - smoothstep(2.2f, 2.6f, s_ann_t));
    float size = 18, w = text_width(s_ann, size) + 50, h = 32;
    float x = UI_W * 0.5f - w * 0.5f, y = 68;
    d2_skew_shadow(x, y + 3, w, h, 8, 0, 10, rgba(0, 10, 30, (u8)(70 * a)));
    d2_skew_rect(x, y, w, h, 8, rgba(18, 24, 40, (u8)(215 * a)));
    d2_skew_rect(x - 2, y, 7, h, 8, rgba(41, 182, 236, (u8)(255 * a)));
    text_draw(s_ann, x + w * 0.5f + 3, y + h * 0.5f, size, ALIGN_CENTER, with_alpha(WHITE, a), NO_OUTLINE);
}

// compact chips along the top, two either side of the clock, so the harbour keeps the frame:
// seat tab, name, a pip per round needed, greyed while that skiff is down
// solo: the skipper's chip with lives, the mission name and the craft still afloat
static void draw_solo_hud(void) {
    float x = UI_SAFE_X, y = UI_SAFE_Y, w = minf(250, UI_W * 0.5f - 90 - UI_SAFE_X), h = 38;
    d2_shadow(x, y + 3, w, h, 3, 8, rgba(0, 10, 30, 70));
    d2_rect_grad(x, y, w, h, rgba(250, 250, 248, 240), rgba(232, 236, 240, 240));
    d2_skew_rect(x - 3, y, 92, 18, 6, rgb(30, 46, 78));
    text_font(FONT_DISPLAY);
    char buf[48];
    snprintf(buf, sizeof buf, "MISSION %d", mission_at() + 1);
    text_draw(buf, x + 44, y + 9, 15, ALIGN_CENTER, WHITE, NO_OUTLINE);
    text_font(FONT_UI);
    text_draw(mission()->name, x + 101, y + 10, 15, ALIGN_LEFT, rgb(40, 46, 62), NO_OUTLINE);
    snprintf(buf, sizeof buf, "%d of %d afloat", craft_afloat(), g_nboats - 1);
    text_draw(buf, x + 10, y + 28, 14, ALIGN_LEFT, rgb(90, 96, 114), NO_OUTLINE);
    // lives as small hulls along the right of the panel; past five, one hull and a number
    bool many = s_lives > 5;
    float rx = x + w - 16;
    if (many) {
        snprintf(buf, sizeof buf, "x%d", s_lives);
        text_draw(buf, x + w - 9, y + 28, 13, ALIGN_RIGHT, rgb(40, 46, 62), NO_OUTLINE);
        rx -= text_width(buf, 13);
    }
    for (int k = 0; k < (many ? 1 : s_lives); k++) {
        float cx = rx - k * 20, cy = y + 28;
        float hull[] = {cx - 7, cy - 3, cx + 8, cy - 3, cx + 5, cy + 3, cx - 5, cy + 3};
        d2_poly(hull, 4, PLAYER_COLORS[0]);
    }
}

// the mission card: number, name and the brief, before each mission
static void draw_mission_card(void) {
    if (!s_solo || s_phase != PH_INTRO) return;
    float len = s_round == 0 ? INTRO_TIME : 2.2f;
    float a = saturate(s_pt / 0.25f) * (1 - smoothstep(len - 0.3f, len, s_pt));
    float w = 400, h = 104, x = UI_W * 0.5f - w * 0.5f + (1 - ease_out_cubic(saturate(s_pt / 0.3f))) * 24, y = 288;
    d2_shadow(x, y + 4, w, h, 6, 12, rgba(0, 12, 30, (u8)(80 * a)));
    d2_rrect(x, y, w, h, 6, rgba(250, 250, 248, (u8)(246 * a)));
    d2_skew_rect(x, y, 160, 30, 8, rgba(30, 46, 78, (u8)(255 * a)));
    text_font(FONT_DISPLAY);
    char buf[32];
    snprintf(buf, sizeof buf, "MISSION %d", mission_at() + 1);
    text_draw(buf, x + 80, y + 15, 21, ALIGN_CENTER, with_alpha(WHITE, a), NO_OUTLINE);
    text_draw(mission()->name, x + w * 0.5f, y + 54, 30, ALIGN_CENTER, with_alpha(rgb(28, 32, 44), a), NO_OUTLINE);
    text_font(FONT_UI);
    text_draw(mission()->brief, x + w * 0.5f, y + 84, 17, ALIGN_CENTER, with_alpha(rgb(80, 88, 108), a), NO_OUTLINE);
}

static void upper(char* out, int n, const char* in) {
    snprintf(out, n, "%s", in);
    for (; *out; out++) if (*out >= 'a' && *out <= 'z') *out -= 32;
}

// how the run or the match came out: the skipper's name under the close-up, or the missions cleared
static void draw_tally(void) {
    float a = ease_out_cubic(saturate((s_pt - 0.35f) / 0.35f));
    if (a <= 0) return;
    char buf[40], name[16];
    if (s_solo) {
        bool all = s_mission >= (int)N_MISSIONS;
        float w = 360, h = 132, x = UI_W * 0.5f - w * 0.5f, y = UI_H * 0.5f - 60 + (1 - a) * 14;
        d2_shadow(x, y + 4, w, h, 6, 14, rgba(0, 12, 30, (u8)(90 * a)));
        d2_rrect(x, y, w, h, 6, rgba(250, 250, 248, (u8)(248 * a)));
        d2_skew_rect(x, y, 190, 30, 8, with_alpha(all ? rgb(36, 116, 118) : rgb(30, 46, 78), a));
        text_font(FONT_DISPLAY);
        text_draw(all ? "HARBOR CLEARED" : "MISSIONS", x + 97, y + 15, 21, ALIGN_CENTER, with_alpha(WHITE, a), NO_OUTLINE);
        snprintf(buf, sizeof buf, "%d of %d", s_cleared, (int)N_MISSIONS);
        text_draw(buf, x + w * 0.5f, y + 66, 46, ALIGN_CENTER, with_alpha(rgb(28, 32, 44), a), NO_OUTLINE);
        text_font(FONT_UI);
        for (int k = 0; k < (int)N_MISSIONS; k++)
            d2_circle(x + 26 + k * (w - 52) / (N_MISSIONS - 1), y + 108, 5.5f, k < s_mission ? with_alpha(PLAYER_COLORS_DARK[0], a) : rgba(40, 46, 64, (u8)(44 * a)));
        return;
    }
    int w = match_winner();
    if (w >= 0) {
        upper(name, sizeof name, s_set.peb[w].name);
        snprintf(buf, sizeof buf, "%s WINS", name);
    } else snprintf(buf, sizeof buf, "TIE GAME");
    GXColor c = w >= 0 ? PLAYER_COLORS_DARK[w] : rgb(90, 96, 110);
    text_font(FONT_DISPLAY);
    float tw = maxf(text_width(buf, 52) + 84, 300), h = 70, x = UI_W * 0.5f - tw * 0.5f, y = UI_H - UI_SAFE_Y - h - 14 + (1 - a) * 18;
    d2_skew_shadow(x, y + 5, tw, h, 16, 0, 14, rgba(0, 10, 30, (u8)(90 * a)));
    d2_skew_rect(x, y, tw, h, 16, with_alpha(c, a));
    d2_skew_rect(x + tw - 8, y, 10, h, 16, with_alpha(WHITE, a * 0.9f));
    text_draw(buf, UI_W * 0.5f, y + h * 0.5f + 1, 52, ALIGN_CENTER, with_alpha(WHITE, a), NO_OUTLINE);
    text_font(FONT_UI);
}

static void draw_chips(void) {
    if (s_solo) {
        draw_solo_hud();
        return;
    }
    // the clock leans right, so the chips on that side stand a little further out
    float gap = 8, h = 38, y = UI_SAFE_Y, left = UI_W * 0.5f - 80, right = UI_W * 0.5f + 90;
    float w = minf(156, s_n == 2 ? left - UI_SAFE_X : (UI_W - UI_SAFE_X + 4 - right - gap) / 2);
    bool slim = w < 120;
    float tab = slim ? 30 : 34;
    for (int i = 0; i < s_n; i++) {
        int col = s_n == 2 ? i + 1 : i;
        float x = col < 2 ? left - w - (1 - col) * (w + gap) : right + (col - 2) * (w + gap);
        bool out = !g_boat[i].alive && (s_phase == PH_PLAY || s_phase == PH_ROUND_END);
        d2_shadow(x + 3, y + 3, w - 3, h, 3, 8, rgba(0, 10, 30, 70));
        d2_rect_grad(x + 6, y, w - 6, h, out ? rgba(196, 201, 208, 246) : rgba(250, 250, 248, 246), out ? rgba(180, 186, 195, 246) : rgba(232, 236, 240, 246));
        GXColor c = out ? rgb(120, 124, 132) : PLAYER_COLORS[i];
        d2_skew_rect(x - 3, y, tab, h, 8, c);
        text_font(FONT_DISPLAY);
        char tag[8];
        snprintf(tag, sizeof tag, "P%d", i + 1);
        text_draw(s_pl[i].human ? tag : "CPU", x + tab * 0.5f - 3, y + h * 0.5f + 1, s_pl[i].human ? 17 : slim ? 12 : 14, ALIGN_CENTER, ink_on(c), NO_OUTLINE);
        text_font(FONT_UI);
        float tx = x + tab + 8, room = w - tab - 12;
        const char* nm = s_set.peb[i].name;
        float ns = minf(15, 15 * room / text_width(nm, 15));
        text_draw(nm, tx, y + 12, ns, ALIGN_LEFT, out ? rgb(92, 98, 112) : rgb(40, 46, 62), NO_OUTLINE);
        for (int k = 0; k < s_need; k++) {
            float pr = slim ? 4.7f : 5.5f, px = tx + pr + 0.5f + k * (slim ? 11.5f : 15), py = y + 27;
            if (k < s_pl[i].wins) d2_circle(px, py, pr, PLAYER_COLORS_DARK[i]);
            else d2_ring(px, py, pr, 1.6f, 0, TAU_F, out ? rgb(134, 140, 152) : rgb(150, 156, 168));
        }
        if (out) text_draw("SUNK", x + w - (slim ? 3 : 8), y + 27, slim ? 12 : 14, ALIGN_RIGHT, rgb(138, 44, 38), NO_OUTLINE);
    }
}

// what wins, while everyone waits for the count; then the controls, on the near wall where no one sails
static void draw_coaching(void) {
    char buf[48];
    if (s_phase == PH_INTRO && s_round == 0 && !s_solo) {
        float a = saturate((s_pt - 0.2f) / 0.25f) * (1 - smoothstep(INTRO_TIME - 0.3f, INTRO_TIME, s_pt)), w = 370, h = 62, x = UI_W * 0.5f - w * 0.5f, y = 296;
        d2_shadow(x, y + 4, w, h, 6, 12, rgba(0, 12, 30, (u8)(80 * a)));
        d2_rrect(x, y, w, h, 6, rgba(250, 250, 248, (u8)(246 * a)));
        text_draw("Last skiff afloat takes the round", UI_W * 0.5f, y + 22, 20, ALIGN_CENTER, with_alpha(rgb(28, 32, 44), a), NO_OUTLINE);
        snprintf(buf, sizeof buf, "First to %d rounds wins", s_need);
        text_draw(buf, UI_W * 0.5f, y + 44, 15, ALIGN_CENTER, with_alpha(rgb(80, 88, 108), a), NO_OUTLINE);
    }
    bool human = false;
    for (int i = 0; i < s_n; i++) human |= s_pl[i].human && g_boat[i].alive;
    if (!human || s_phase != PH_PLAY || s_round > 0 || s_mission > 0) return;
    static const char* HINT[2] = {"[DPAD] Steer   [PTR] Aim   [A] Fire", "[B] Drop a mine behind you"};
    int k = (int)(s_clock / 4.5f);
    if (k > 1) return;
    float u = s_clock - k * 4.5f, a = smoothstep(0.2f, 0.45f, u) * (1 - smoothstep(4.1f, 4.4f, u));
    hud_hint_at(HINT[k], a, UI_H - UI_SAFE_Y - 36);
}

static void draw_hud(void) {
    d2_begin();
    draw_announce();
    draw_cursors();
    float lim = s_solo ? MISSION_TIME : ROUND_TIME;
    if (s_phase == PH_PLAY || s_phase == PH_INTRO) hud_timer(s_phase == PH_INTRO ? lim : maxf(0, lim - s_clock));
    draw_mission_card();
    draw_coaching();
    draw_chips();
    if (s_phase == PH_INTRO) {
        if (s_round == 0) hud_countdown(s_pt);
        else if (!s_solo) {   // a mission's own card says which one it is
            char r[24];
            snprintf(r, sizeof r, "ROUND %d", s_round + 1);
            hud_banner(r, s_pt, rgb(41, 182, 236));
        }
        draw_tags();   // over the round banner, which would cut the far boats' names in half
    } else if (s_phase == PH_PLAY && s_pt < 1.0f && s_round == 0) {
        hud_countdown(INTRO_TIME + s_pt);
    }
    if (s_phase == PH_ROUND_END) {
        char r[40];
        if (s_solo) snprintf(r, sizeof r, "%s", s_round_winner == 0 ? "MISSION CLEAR" : s_lives <= 0 ? "GAME OVER" : s_time_up ? "TIME UP" : "SUNK");
        else if (s_round_winner >= 0) {
            char name[16];
            upper(name, sizeof name, s_set.peb[s_round_winner].name);
            snprintf(r, sizeof r, "%s TAKES IT", name);
        }
        else snprintf(r, sizeof r, "%s", s_time_up ? "TIME UP" : "NO SURVIVORS");
        GXColor bc = s_solo ? (s_round_winner == 0 ? rgb(36, 116, 118) : signal_color(rgb(150, 60, 52)))
                            : s_round_winner >= 0 ? PLAYER_COLORS_DARK[s_round_winner] : rgb(90, 96, 110);
        hud_banner(r, s_pt, bc);
    }
    if (s_phase == PH_FINISH) hud_banner("FINISH", s_pt, rgb(214, 104, 46));
    if (s_phase == PH_TALLY) draw_tally();
}

// the first countdown opens low over the water looking out at the lighthouse headland,
// then cranes up into the play view
static void intro_camera(Camera* c) {
    if (s_phase != PH_INTRO || s_round != 0) return;
    float u = ease_in_out(saturate((s_pt - 0.25f) / 2.55f));
    V3 eye = to_world(-3.0f, 2.6f, 13.5f), tgt = to_world(9.0f, 5.5f, -32.0f);
    c->eye = v3_lerp(eye, s_cam.eye, u);
    c->target = v3_lerp(tgt, s_cam.target, u);
    c->fovy = lerpf(52.0f, s_cam.fovy, u);
}

// the match ends on the winner: the camera comes down beside the skiff as its skipper celebrates
static void tally_camera(Camera* c) {
    int w = s_phase == PH_TALLY && !s_solo ? match_winner() : -1;
    if (w < 0 || !g_boat[w].alive) return;
    const Boat* b = &g_boat[w];
    // off the bow on whichever side is clear, close and low enough to see past the console and under a hat
    static const float TRY[] = {0.6f, -0.6f, 0.9f, -0.9f, 1.2f, -1.2f, 0.25f};
    float a = b->turret, best = -1;
    for (int k = 0; k < ARRAY_LEN(TRY) && best < 2.8f; k++) {
        float off = clampf(wrap_pi(b->turret - b->h), -0.8f, 0.8f) * 0.55f + TRY[k], at = b->h + off, d = 1.4f;
        while (d < 2.8f && arena_has_room(b->x + sinf(at) * d, b->z + cosf(at) * d, 0.35f)) d += 0.2f;
        if (d > best) { best = d; a = at; g_flag_right = off > 0 ? w : -1; }
    }
    float u = ease_in_out(saturate(s_pt / 1.2f)), sx = b->x - sinf(b->h) * 0.7f, sz = b->z - cosf(b->h) * 0.7f;
    V3 eye = to_world(sx + sinf(a) * 3.2f, 1.85f, sz + cosf(a) * 3.2f), tgt = to_world(sx, 0.95f, sz);
    c->eye = v3_lerp(s_cam.eye, eye, u);
    c->target = v3_lerp(s_cam.target, tgt, u);
    c->fovy = lerpf(s_cam.fovy, 36.0f, u);
}

// drifting banks of sea fog: soft warm-grey sheets sliding across the harbour
static void draw_fog(void) {
    // no depth test: a flat sheet of mist must not show where it cuts a wall. the opening shot flies in under it
    float a = s_phase == PH_INTRO && s_round == 0 ? smoothstep(1.2f, 2.7f, s_pt) : 1;
    gfx_blend(BLEND_ALPHA);
    gfx_depth(false, false);
    gfx_quads_begin(&g_tex_dot, 16);
    for (int k = 0; k < 16; k++) {
        float ph = g_time * 0.05f + k * 0.37f;
        float x = -ARENA_HX - 4 + fmodf(ph * 9.0f + k * 5.3f, 2 * ARENA_HX + 8), z = -ARENA_HZ + fmodf(k * 3.7f, 2 * ARENA_HZ);
        float sz = 7.5f + 2.5f * sinf(k * 1.9f);
        gfx_quad(to_world(x, 1.2f + 0.4f * (k & 3), z), sz, sz * 0.7f, 0, rgba(206, 198, 200, (u8)(122 * a)));
    }
    gfx_quads_end();
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

static void pause_script_draw(void) {
    if (s_pause_step != 1 || gfx_frame_count() == s_upd_frame) return;
    s_pause_n++;
    if (s_pause_n == 3) test_shot("paused");
    if (s_pause_n == 36) sim_hold(s_pl[0].pad, 0);
    if (s_pause_n == 40) {
        sim_hold(s_pl[0].pad, BTN_PLUS);
        s_pause_step = 2;
    }
}

static void draw(void) {
    if (test_active()) pause_script_draw();
    boats_shadow_pass(g_time);
    Camera c = s_cam;
    intro_camera(&c);
    tally_camera(&c);
    float sh = g_shake * 0.18f * gfx_sway();
    c.eye = v3_add(c.eye, v3(sinf(s_total * 71) * sh, cosf(s_total * 63) * sh, 0));
    c.target = v3_add(c.target, v3(sinf(s_total * 53) * sh * 0.5f, 0, 0));
    gfx_camera(&c);
    pf_begin();
    world_draw_sky();
    pf_mark(PF_SKY);
    // the basin first: the island under it is then dropped before it is textured
    V3 sun;
    GXColor sun_col, amb;
    gfx_sun_get(&sun, &sun_col, &amb);
    key_light_apply();
    arena_draw_basin();
    gfx_sun(sun, sun_col, amb);
    world_draw_island();
    pf_mark(PF_ISLAND);
    key_light_apply();
    arena_draw(g_time);
    pf_mark(PF_ARENA);
    boats_draw(g_time);
    pf_mark(PF_BOATS_DRAW);
    water_draw(g_time);   // ahead of the open sea, which it covers
    pf_mark(PF_WATER_DRAW);
    world_draw_sea(-SEA_DROP);
    gfx_bloom(0.5f);
    pf_mark(PF_SEA);
    key_light_apply();
    boats_draw_after_water(g_time);
    arena_draw_glows(g_time);
    if (s_phase == PH_PLAY || (s_phase == PH_INTRO && s_pt > 2.4f))
        for (int i = 0; i < s_n; i++)
            if (s_pl[i].human && !s_pl[i].autop) boat_draw_aim(i, s_phase == PH_PLAY ? 1.0f : smoothstep(2.4f, 2.9f, s_pt));
    pf_mark(PF_AFTER);
    fx_draw();
    if (s_solo && mission()->fog) draw_fog();
    pf_mark(PF_FX);
    draw_hud();
    pf_mark(PF_HUD);
}

// ---------------------------------------------------------------- results / icon

static void results(MatchResult* r) {
    if (s_solo) {
        snprintf(r->stat_name, sizeof r->stat_name, "Missions");
        r->score[0] = s_cleared;
        snprintf(r->label[0], sizeof r->label[0], "%d of %d", s_cleared, (int)N_MISSIONS);
        r->record_score = s_set.human[0] && s_pl[0].auto_time < 3.0f ? s_cleared : -1;
        return;
    }
    snprintf(r->stat_name, sizeof r->stat_name, "Rounds");
    for (int i = 0; i < s_n; i++) {
        r->score[i] = s_pl[i].wins * 100 + s_pl[i].sinks;
        snprintf(r->label[i], sizeof r->label[i], "%d %s  \xb7  %d sunk", s_pl[i].wins, s_pl[i].wins == 1 ? "win" : "wins", s_pl[i].sinks);
    }
    r->record_score = -1;
}

static void shutdown(void) {
    test_exempt_frame();
    if (s_motor >= 0) sfx_stop(s_motor);
    s_motor = -1;
    boats_free();
    water_free();
    arena_meshes_free();
    sk_tex_free();
    world_set_time(s_prev_time);
    music_set_tempo(1.0f);
    audio_ambience_volume(1.0f);
    audio_ambience(AMB_NONE, false);
    for (int i = 0; i < s_n; i++)
        if (s_pl[i].bot) sim_hold(s_pl[i].pad, 0);
}

// emblem: a skiff's bow and a cannonball skipping off the water
static void icon(float cx, float cy, float size, float t) {
    float s = size / 100.0f;
    d2_circle(cx, cy, 48 * s, rgb(206, 164, 82));
    d2_circle_grad(cx, cy, 45 * s, rgb(40, 70, 110), rgb(22, 40, 70));
    d2_rect(cx - 40 * s, cy + 14 * s, 80 * s, 3 * s, rgba(255, 255, 255, 60));
    float hull[] = {cx - 30 * s, cy + 2 * s, cx + 34 * s, cy - 2 * s, cx + 22 * s, cy + 16 * s, cx - 26 * s, cy + 16 * s};
    d2_poly(hull, 4, rgb(186, 64, 56));
    d2_rect(cx - 28 * s, cy + 2 * s, 60 * s, 3 * s, rgb(236, 232, 222));
    d2_rect(cx - 6 * s, cy - 10 * s, 12 * s, 12 * s, rgb(226, 226, 222));
    d2_line(cx + 14 * s, cy - 4 * s, cx + 30 * s, cy - 14 * s, 5 * s, rgb(150, 158, 170));
    float bob = sinf(t * 2.5f) * 2 * s;
    d2_circle(cx + 24 * s, cy - 24 * s + bob, 6 * s, rgb(150, 158, 170));
}

static void format_missions(int score, char* out, int out_size) { snprintf(out, out_size, "%d of %d", score, (int)N_MISSIONS); }

const GameDef game_skiff = {
    "skiff",
    "Harbor Havoc",
    "Deck cannons in a walled harbor. Bank your shots off the stone.",
    {"[DPAD] Steer the skiff", "[PTR] Aim the cannon", "[A] Fire", "[B] Drop a mine"},
    {38, 96, 150, 255},
    MUS_SKIFF,
    1,
    4,
    init,
    update,
    draw,
    results,
    shutdown,
    icon,
    format_missions,
    .goal = "Last skiff afloat takes the round. Most rounds wins.",
    .goal_solo = "Twenty missions. Sink every craft in the harbor before they sink you.",
};
