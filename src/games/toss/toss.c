// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// tiki toss: a shooting-gallery booth at the end of the pier. everyone aims at the same
// stage at once; A lobs a coconut that lands where you pointed, holding A winds up a power
// throw. solo play is a challenge ladder of handcrafted stages.
#include "../../core/app.h"
#include "../../core/crowd.h"
#include "../../core/draw2d.h"
#include "../../core/fx.h"
#include "../../core/game.h"
#include "../../core/gfx.h"
#include "../../core/hud.h"
#include "../../core/input.h"
#include "../../core/labels.h"
#include "../../core/mem.h"
#include "../../core/test.h"
#include "../../core/world.h"

#include <stdio.h>
#include <stdlib.h>

// ---------------------------------------------------------------- tuning

#define PLAY_TIME   60.0f
#define RUSH_AT     50.0f
#define INTRO_TIME  3.0f
#define TIMEUP_TIME 2.15f
#define TALLY_TIME  3.0f
#define BANNER_OUT  1.75f   // hud_banner starts to leave
#define THROW_CD    0.45f
#define BUFFER_WIN  0.15f
#define CHARGE_WAIT 0.12f
#define CHARGE_TIME 0.60f
#define COCO_R      0.13f
#define LEAP_G      5.6f
#define MAX_MULT    3

#define MAX_TGT  40
#define MAX_COCO 40
#define MAX_DEB  96
#define MAX_POP  32
#define MAX_BULB 120
#define MAX_FANS 16
#define N_SLOTS  9
#define N_LAMPS  4
#define N_SEGS   8
#define WEDGE_PICK MAX_TGT   // brain targets at or above this are wheel wedges

enum { PTS_TIKI = 10, PTS_TIKI_BACK = 15, PTS_DUCK = 15, PTS_LAMP = 20, PTS_FISH = 25, PTS_WEDGE = 15,
       PTS_WEDGE_GOLD = 40, PTS_STONE = 40, PTS_CHIP = 5, PTS_GOLD = 100, PTS_PUFFER = 30 };

// booth-local space: y up, z runs from the players into the booth. the camera looks along
// +z, so local +x shows on the left of the screen. heights are solved so every row lands
// in its own screen band from the play camera
#define FLOOR_Y     0.06f
#define BOOTH_HW    5.85f
#define PEB_Z      -1.45f
#define COUNTER_Z  -0.80f
#define COUNTER_H   0.74f
#define FRONT_Z    -0.55f
#define BOARD_A_Z   1.15f
#define BOARD_A_TOP 0.72f
#define ROW_A_Z     1.45f
#define RISER_B_Z0  1.85f
#define RISER_B_Z1  3.45f
#define RISER_B_TOP 1.22f
#define WAVE_B1_Z   2.02f
#define WAVE_B1_TOP 1.62f
#define WAVE_B2_Z   3.30f
#define WAVE_B2_TOP 1.80f
#define RAIL_Z      2.70f
#define DUCK_Y      2.02f
#define RAIL_END    6.05f    // ducks turn round out of sight, inside the boathouses
#define HOUSE_X0    5.2f     // the boathouses' inner and outer walls
#define HOUSE_X1    6.4f
#define FISH_Z      3.12f
#define FISH_BASE   0.85f    // hidden behind the front wave until the leap
#define RISER_C_Z0  3.60f
#define RISER_C_Z1  5.00f
#define RISER_C_TOP 2.50f
#define LIP_C_TOP   2.62f
#define ROW_C_Z     4.30f
#define LAMP_Z      5.45f
#define BEAM_Y      5.45f
#define WHEEL_Z     6.45f
#define WHEEL_Y     3.58f    // clear of the clock above it and the back board below it
#define WHEEL_R     1.0f
#define WHEEL_R0    0.29f
#define BOARD_Z     7.15f
#define BOARD_TOP   2.30f
#define SIDE_H      1.90f
#define POST_H      5.75f
#define VAL_TOP     5.28f
#define VAL_BOT     4.58f

// the grandstands either side: the front step stands high enough that the wall hides nobody's face
#define TIER_X(t)   (6.75f + (t) * 0.75f)
#define TIER_TOP(t) (1.35f + (t) * 0.6f)

typedef struct { float x, z, hide_y, up_y; int row; } Slot;
static const Slot SLOTS[N_SLOTS] = {
    {4.4f, ROW_A_Z, -0.2f, 1.18f, 0}, {2.2f, ROW_A_Z, -0.2f, 1.18f, 0}, {0.0f, ROW_A_Z, -0.2f, 1.18f, 0},
    {-2.2f, ROW_A_Z, -0.2f, 1.18f, 0}, {-4.4f, ROW_A_Z, -0.2f, 1.18f, 0},
    {3.2f, ROW_C_Z, 1.85f, 3.12f, 1}, {1.6f, ROW_C_Z, 1.85f, 3.12f, 1}, {-1.6f, ROW_C_Z, 1.85f, 3.12f, 1},
    {-3.2f, ROW_C_Z, 1.85f, 3.12f, 1},
};
static const float LAMP_X[N_LAMPS] = {4.75f, 2.85f, -2.85f, -4.75f};

// palette: a crafted nautical boardwalk. teak and walnut, navy and cream canvas, brass,
// deep teal, with burnt orange as the one warm accent
#define C_TEAK     rgb(156, 104, 64)
#define C_TEAK2    rgb(140, 92, 56)
#define C_TEAK3    rgb(172, 118, 74)
#define C_WALNUT   rgb(88, 58, 40)
#define C_NAVY     rgb(30, 46, 78)
#define C_CREAM    rgb(238, 228, 206)
#define C_BRASS    rgb(206, 164, 82)
#define C_TEAL     rgb(36, 116, 118)
#define C_ORANGE   rgb(214, 104, 46)
#define C_BARN     rgb(158, 62, 50)
#define C_SEA1     rgb(26, 88, 128)
#define C_SEA2     rgb(38, 118, 152)
#define C_FOAM     rgb(232, 236, 230)
#define C_GOLD     rgb(242, 186, 58)
#define C_PUFF     rgb(100, 62, 140)
#define C_ACCENT   rgb(41, 182, 236)
#define C_INK      rgb(28, 32, 44)

enum { PH_INTRO, PH_PLAY, PH_TIMEUP, PH_CLEAR, PH_MISS, PH_TALLY };
enum { TK_TIKI, TK_STONE, TK_PUFFER, TK_DUCK, TK_FISH, TK_LAMP, TK_COUNT };
enum { MV_POP, MV_RAIL, MV_LEAP, MV_SWING };
enum { SURF_TARGET, SURF_WHEEL, SURF_SOLID, SURF_SKY };
enum { ST_SHARP, ST_RAPID, ST_GOLD, ST_STEADY, ST_COUNT };
static const char* STYLE_NAME[ST_COUNT] = {"Sharpshooter", "Rapid Fire", "Gold Hunter", "Steady Hand"};

// ---------------------------------------------------------------- pace and the challenge ladder

// everything the director needs; versus derives it from the clock, the ladder from a stage
typedef struct {
    int pop_max;
    float pop_gap, up_time, p_stone, p_gold, p_puff;
    bool back_row;
    float duck_gap, duck_speed, p_duck_puff, p_duck_gold;
    float fish_gap, p_fish_puff, p_fish_gold;
    float lamp_amp, lamp_freq, wheel_spd;
    int pts_mult;
} Pace;

enum { G_SCORE, G_COUNT, G_ACC, G_COMBO };
enum { CK_ANY = -1, CK_GOLD = 90, CK_WEDGE_GOLD = 91 };
typedef struct {
    const char* name;
    const char* goal;
    float time;
    u8 kind;
    int need, need2, count_kind;
    bool no_puff;
    Pace pace;
} Stage;

// pop_max gap up stone gold puff back | duck_gap spd dpuff dgold | fish_gap fpuff fgold | amp freq wheel mult
static const Stage STAGES[] = {
    {"Opening Act", "Score 200 points.", 30, G_SCORE, 200, 0, CK_ANY, false,
     {2, 0.6f, 2.4f, 0, 0, 0, false, 0, 0, 0, 0, 0, 0, 0, 0.2f, 1.6f, 0.5f, 1}},
    {"Duck Season", "Hit 8 ducks.", 30, G_COUNT, 8, 0, TK_DUCK, false,
     {1, 1.2f, 2.0f, 0, 0, 0, false, 1.1f, 1.5f, 0, 0, 0, 0, 0, 0.2f, 1.6f, 0.5f, 1}},
    {"Heavy Stone", "Break 5 stone tikis.", 35, G_COUNT, 5, 0, TK_STONE, false,
     {3, 0.5f, 2.6f, 0.55f, 0, 0, true, 2.0f, 1.3f, 0, 0, 0, 0, 0, 0.2f, 1.6f, 0.6f, 1}},
    {"Lantern Light", "Hit 6 lanterns.", 30, G_COUNT, 6, 0, TK_LAMP, false,
     {2, 0.9f, 2.0f, 0, 0, 0, false, 2.2f, 1.4f, 0, 0, 0, 0, 0, 0.45f, 2.2f, 0.8f, 1}},
    {"Hands Off", "Score 400, no pufferfish.", 40, G_SCORE, 400, 0, CK_ANY, true,
     {4, 0.4f, 2.0f, 0, 0, 0.35f, true, 1.6f, 1.5f, 0.3f, 0, 0, 0, 0, 0.25f, 1.8f, 0.7f, 1}},
    {"Spin Cycle", "Knock off 3 gold wedges.", 35, G_COUNT, 3, 0, CK_WEDGE_GOLD, false,
     {2, 0.8f, 2.0f, 0, 0, 0, false, 0, 0, 0, 0, 0, 0, 0, 0.25f, 1.8f, 1.9f, 1}},
    {"Flying Fish", "Hit 3 leaping fish.", 40, G_COUNT, 3, 0, TK_FISH, false,
     {2, 0.8f, 2.0f, 0, 0, 0, false, 0, 0, 0, 0, 0.9f, 0, 0, 0.25f, 1.8f, 0.6f, 1}},
    {"Sharp Eye", "80% accuracy over 25 hits.", 50, G_ACC, 80, 25, CK_ANY, false,
     {3, 0.5f, 2.0f, 0.1f, 0.02f, 0.1f, true, 1.5f, 1.7f, 0.1f, 0, 1.8f, 0, 0, 0.3f, 2.0f, 0.9f, 1}},
    {"Combo Artist", "Reach a 15-hit streak.", 45, G_COMBO, 15, 0, CK_ANY, false,
     {4, 0.4f, 1.8f, 0.12f, 0.03f, 0.15f, true, 1.2f, 1.9f, 0.12f, 0, 1.6f, 0.1f, 0, 0.35f, 2.1f, 1.1f, 1}},
    {"Gold Fever", "Hit 5 gold targets.", 35, G_COUNT, 5, 0, CK_GOLD, false,
     {4, 0.35f, 1.6f, 0.1f, 0.3f, 0.12f, true, 1.0f, 2.0f, 0.1f, 0.2f, 1.4f, 0.1f, 0.2f, 0.35f, 2.1f, 1.2f, 1}},
    {"Full House", "Score 1,200 points.", 45, G_SCORE, 1200, 0, CK_ANY, false,
     {5, 0.3f, 1.5f, 0.15f, 0.05f, 0.12f, true, 0.85f, 2.2f, 0.12f, 0.02f, 1.1f, 0.1f, 0.03f, 0.45f, 2.4f, 1.5f, 1}},
    {"Grand Gallery", "Score 1,800 points.", 60, G_SCORE, 1800, 0, CK_ANY, false,
     {6, 0.25f, 1.3f, 0.16f, 0.06f, 0.13f, true, 0.75f, 2.4f, 0.14f, 0.03f, 0.9f, 0.12f, 0.04f, 0.55f, 2.6f, 1.8f, 1}},
};
#define N_STAGES ARRAY_LEN(STAGES)

// ---------------------------------------------------------------- state

typedef struct {
    bool used, gold, dead, jackpot;
    u8 kind, move;
    s8 slot;
    u16 id;
    int hp, hit_by;
    float age, life, vis;
    float rise, rise_v, peek;
    int stage;
    V3 pos, vel, p0;
    float a, b, c, a_goal;
    float len, len_goal;
    float hit_t, puff, rock;
    float r;
} Target;

typedef struct {
    float ang, spd;
    bool seg[N_SEGS];
    float regrow[N_SEGS], pop[N_SEGS];
    float refill, wobble;
} Wheel;

typedef struct {
    bool used, power, ballistic;
    int owner, aim_tgt, aim_kind, intent, aim_seg;
    u16 aim_id;
    u8 surf;
    V3 h, p, pos, vel;
    float t, dur, arc;
    V3 spin;
    V3 from;              // drawn only: from the simulated release point to the hand on screen
} Coco;

typedef struct {
    bool used;
    const Mesh* m;
    V3 pos, vel, rot, spin;
    float scale, t, life, floor;
    GXColor tint;
    int bounces;
} Debris;

typedef struct {
    bool used, big;
    V3 at;
    char txt[12];
    GXColor col, edge;
    float age, lift;
} Popup;

typedef struct {
    bool human, bot;
    int pad, style;
    float x, y;
    bool held, buffered, buf_power;
    float hold_t, charge, cd;
    int score, streak, best_streak, mult;
    float shown, mult_pop, break_t;
    int last_mult;
    int throws, hits, misses, stolen, puffs, golds, breaks, powers;
    int kind_throws[TK_COUNT + 1], kind_hits[TK_COUNT + 1], miss_by[TK_COUNT + 2];
    int counted, hits0, throws0, stolen0, stage_best;
    V3 at;
    float yaw, yaw_goal;
    PebPose pose;
    float follow, throw_t, mood_t, hop_t;
    PebFace mood;
    PebAnim mood_anim;
    bool autop;              // remote lost: the cpu brain covers this human slot
    bool ptr_ok;
    float press_t;
    float lost_t, auto_time;
} Player;

typedef struct {
    float react, omega, zeta, tol, err, lead_mu, lead_sd, think_lo, think_hi;
    float power_p, puff_p, tremor, travel, quality, corr, contest;
} Skill;

// easy must lose to a kid, hard should push an adult
static const Skill SKILLS[3] = {
    {0.48f, 8.5f, 0.53f, 12.0f, 0.11f, 0.72f, 0.23f, 0.28f, 0.7f, 0.35f, 0.2f, 2.4f, 1150.0f, 0.5f, 0.9f, 0.85f},
    {0.40f, 10.5f, 0.58f, 9.0f, 0.09f, 0.86f, 0.16f, 0.20f, 0.55f, 0.75f, 0.05f, 2.0f, 1300.0f, 0.70f, 1.4f, 0.55f},
    {0.36f, 11.5f, 0.61f, 8.0f, 0.085f, 0.88f, 0.12f, 0.18f, 0.45f, 0.8f, 0.03f, 1.6f, 1350.0f, 0.78f, 1.8f, 0.45f},
};

// personalities change how they play, not just how well: how tight they aim before letting go, how
// far off they are, how long they take over the next throw. set so each wins its share at each level
typedef struct { float tol, err, think; } StyleK;
static const StyleK STYLE_K[ST_COUNT][3] = {
    [ST_SHARP] = {{0.67f, 0.5f, 0.68f}, {0.63f, 0.45f, 0.59f}, {0.52f, 0.28f, 0.33f}},
    [ST_RAPID] = {{1.42f, 1.48f, 0.81f}, {1.28f, 1.15f, 0.6f}, {1.4f, 1.41f, 0.77f}},
    [ST_GOLD] = {{1.01f, 1.2f, 1.18f}, {1.08f, 1.38f, 1.4f}, {1.14f, 1.58f, 1.66f}},
    [ST_STEADY] = {{0.95f, 0.84f, 0.98f}, {1.04f, 1.04f, 1.29f}, {1.09f, 1.17f, 1.49f}},
};

typedef struct {
    Rng rng;
    const Skill* k;
    int style;
    float x, y, vx, vy, ox, oy;
    float gx, gy, pgx, pgy;
    bool press, power;
    int tgt;
    u16 tgt_id;
    float wait, react, held_t;
    int tap;
    float ex, ey, lead, greed, ph;
    float tol_k, err_k, think_k;
    int last_kind;
} Brain;

typedef struct { V3 p; u8 col; } Bulb;
typedef struct { Peb peb; PebPose pose; V3 at; float yaw, ph; bool back; } Fan;

static MatchSetup s_set;
static Rng s_rng;
static int s_n, s_phase;
static float s_pt, s_clock, s_len, s_time_total;
static int s_play_frames;
static bool s_ladder;
static int s_stage, s_stage0, s_cleared, s_run_total, s_bonus;
static bool s_stage_won, s_stage_failed, s_jackpot_done;
static int s_tries, s_duck_dir;
static Pace s_pace;
static Target s_tgt[MAX_TGT];
static u16 s_next_id = 1;
static Coco s_coco[MAX_COCO];
static Debris s_deb[MAX_DEB];
static Popup s_pop[MAX_POP];
static Player s_pl[MAX_PLAYERS];
static Brain s_ai[MAX_PLAYERS];
static Wheel s_wheel;
static int s_slot_tgt[N_SLOTS];
static float s_slot_cd[N_SLOTS];
static int s_lamp_tgt[N_LAMPS];
static float s_lamp_cd[N_LAMPS];
static float s_pop_t, s_duck_t, s_fish_t, s_gold_t;
static int s_wave;
static bool s_rush;
static float s_ann_t;
static char s_ann[64];
static bool s_ann_big;
static int s_freeze;
static float s_shake, s_flash, s_rush_glow, s_cheer_t;
static V3 s_bump, s_bump_v;
static Mtx s_booth, s_booth_inv;
static float s_yaw;
static Bulb s_bulb[MAX_BULB];
static int s_nbulb;
static Fan s_fan[MAX_FANS];
static int s_nfans;
static TimeOfDay s_prev_time;

// fun metrics (autotest)
static int s_leader = -1, s_lead_changes, s_lead_frames[MAX_PLAYERS], s_combo_hist[6];
static bool s_shot_combo, s_shot_gold;
static int s_shot_gold_at = -1, s_shot_combo_at = -1;
static u32 s_tris_peak;

// robustness harness (autotest only): chaos input, scripted pause and disconnect, invariants
static bool s_fuzz;
static Rng s_fuzz_rng;
static int s_fuzz_mode[MAX_PLAYERS];
static float s_fuzz_t[MAX_PLAYERS], s_fuzz_hold[MAX_PLAYERS], s_fuzz_x[MAX_PLAYERS], s_fuzz_y[MAX_PLAYERS];
static bool s_bot_offline[MAX_PLAYERS];
static int s_coco_full, s_coco_res[MAX_COCO], s_resolved_frame[MAX_PLAYERS], s_prev_score[MAX_PLAYERS];
static bool s_coco_arrived[MAX_COCO];
static float s_prev_total, s_prev_clock, s_prev_pt;
static int s_prev_phase;
static u32 s_upd_frame;
static int s_pause_at, s_pause_step, s_pause_n, s_powers_before;
static float s_clock_at_pause, s_hold_at_pause;
static int s_disc_at, s_disc_len;
static bool s_disc_auto_seen;
static int s_spawned[TK_COUNT];

// meshes
static Mesh *s_m_floor, *s_m_wood, *s_m_frame, *s_m_paint, *s_m_house, *s_m_canvas, *s_m_ao, *s_m_lights, *s_m_wave[2];
static Mesh *s_m_tiki[3], *s_m_crack[2], *s_m_stick, *s_m_duck[2], *s_m_fish[2], *s_m_puffer, *s_m_lamp, *s_m_string;
static Mesh *s_m_wedge, *s_m_star, *s_m_hub, *s_m_rim;
static Mesh *s_m_coco, *s_m_band, *s_m_half, *s_m_chunk, *s_m_splinter, *s_m_mat, *s_m_basket;

static const GXColor LAMP_COLS[N_LAMPS] = {{232, 150, 60, 255}, {214, 96, 50, 255}, {186, 60, 52, 255}, {236, 176, 76, 255}};
static const GXColor WEDGE_COLS[N_SEGS] = {{242, 186, 58, 255}, {30, 46, 78, 255}, {238, 228, 206, 255}, {36, 116, 118, 255},
                                           {214, 104, 46, 255}, {238, 228, 206, 255}, {30, 46, 78, 255}, {238, 228, 206, 255}};
static const GXColor BULB_COLS[3] = {{255, 214, 150, 255}, {255, 190, 120, 255}, {255, 236, 196, 255}};

// ---------------------------------------------------------------- small helpers

static bool bad_f(float f) {
    union { float f; u32 u; } v = {f};
    return (v.u & 0x7f800000u) == 0x7f800000u;
}
static bool bad_v(V3 v) { return bad_f(v.x) || bad_f(v.y) || bad_f(v.z); }
static V3 L2W(V3 p) { return mtx_apply(s_booth, p); }
static float rf(float a, float b) { return rng_range(&s_rng, a, b); }

// T * Ry * Rx * Rz * S. the engine's mtx_trs_euler applies its scale after the rotation,
// which skews any rotated, non-uniformly scaled part, so this file builds its own
static void trs(Mtx out, V3 p, V3 r, V3 s) {
    Mtx ry, rx, rz, t;
    guMtxRotRad(ry, 'y', r.y);
    guMtxRotRad(rx, 'x', r.x);
    guMtxRotRad(rz, 'z', r.z);
    guMtxConcat(ry, rx, t);
    guMtxConcat(t, rz, out);
    for (int i = 0; i < 3; i++) {
        out[i][0] *= s.x;
        out[i][1] *= s.y;
        out[i][2] *= s.z;
    }
    out[0][3] = p.x;
    out[1][3] = p.y;
    out[2][3] = p.z;
}

static Mtx s_bx;
static f32 (*XF(V3 p, V3 r, V3 s))[4] {
    trs(s_bx, p, r, s);
    return s_bx;
}
#define V(x, y, z) v3((x), (y), (z))
#define ZERO v3(0, 0, 0)
#define ONE v3(1, 1, 1)

static void box(V3 c, V3 size, GXColor col) { mb_box(XF(c, ZERO, size), col); }
// a box textured at a fixed scale, one repeat per GRAIN units, so long boards show grain instead of
// one tile smeared from end to end. wood runs its grain along v, brushed paint along u
#define GRAIN 1.3f
static void board(V3 c, V3 size, GXColor col, bool wood) {
    static const V3 N[6] = {{0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}};
    static const V3 U[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 0, -1}, {0, 0, 1}, {1, 0, 0}, {1, 0, 0}};
    static const V3 W[6] = {{0, 1, 0}, {0, 1, 0}, {0, 1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}};
    for (int f = 0; f < 6; f++) {
        float lu = fabsf(v3_dot(U[f], size)), lw = fabsf(v3_dot(W[f], size));
        bool turn = wood ? lu > lw : lw > lu;
        // each board samples its own stretch of the texture
        float ou = c.x * 0.37f + c.y * 0.71f, ov = c.z * 0.29f + c.x * 0.53f;
        u16 q[4];
        for (int k = 0; k < 4; k++) {
            float a = (k == 1 || k == 2) ? 0.5f : -0.5f, b = k >= 2 ? 0.5f : -0.5f;
            V3 p = v3_add(c, v3_add(v3_mul(N[f], v3_scale(size, 0.5f)), v3_add(v3_scale(U[f], a * lu), v3_scale(W[f], b * lw))));
            float tu = a * lu / GRAIN + ou, tv = b * lw / GRAIN + ov;
            q[k] = mb_vert_uv(p, N[f], col, turn ? tv : tu, turn ? tu : tv);
        }
        mb_quad(q[0], q[1], q[2], q[3]);
    }
}
static void ell(V3 c, V3 rot, V3 radii, int su, int sv, GXColor col) { mb_sphere(XF(c, rot, radii), su, sv, col); }
// disc facing -z, toward the players
static void disc_front(V3 c, float rx, float ry, int seg, GXColor col) {
    mb_disc(XF(c, V(-PI_F * 0.5f, 0, 0), V(rx, 1, ry)), seg, col);
}
static void seg_box(V3 a, V3 b, float th, GXColor col) {
    V3 d = v3_sub(b, a);
    float len = v3_len(d);
    if (len < 1e-4f) return;
    float yaw = atan2f(d.x, d.z), pitch = atan2f(d.y, sqrtf(d.x * d.x + d.z * d.z));
    mb_box(XF(v3_lerp(a, b, 0.5f), V(-pitch, yaw, 0), V(th, th, len)), col);
}
static void cone_dir(V3 base, V3 dir, float r, float h, GXColor col) {
    dir = v3_norm(dir);
    float th = acosf(clampf(dir.y, -1, 1)), ph = atan2f(dir.x, dir.z);
    mb_cone(XF(base, V(th, ph, 0), V(r, h, r)), 6, false, col);
}

static void draw_m(const Mesh* m, V3 pos, V3 rot, V3 scl, GXColor tint) {
    Mtx l, w;
    trs(l, pos, rot, scl);
    mtx_mul(w, s_booth, l);
    gfx_draw_soft(m, w, tint);
}
static Texture s_tx_wood, s_tx_canvas, s_tx_paint, s_tx_stone, s_tx_noise;
static void draw_tx(const Mesh* m, V3 pos, V3 rot, V3 scl, const Texture* tx, float detail, GXColor tint, bool lit) {
    Mtx l, w;
    trs(l, pos, rot, scl);
    mtx_mul(w, s_booth, l);
    gfx_draw_tex2(m, w, tx, &s_tx_noise, detail, tint, lit);
}
// painted wood with no fine detail over it
static void draw_painted(const Mesh* m, V3 pos, V3 rot, V3 scl, const Texture* tx, GXColor tint) {
    Mtx l, w;
    trs(l, pos, rot, scl);
    mtx_mul(w, s_booth, l);
    gfx_draw_tex(m, w, tx, tint, true);
}
static void draw_unlit(const Mesh* m, V3 pos, V3 rot, V3 scl, GXColor tint) {
    Mtx l, w;
    trs(l, pos, rot, scl);
    mtx_mul(w, s_booth, l);
    gfx_draw_unlit(m, w, tint);
}
static void fxb(FxKind k, V3 p, int n, float speed, GXColor c, float size) { fx_burst(k, L2W(p), n, speed, c, size); }

// ---------------------------------------------------------------- camera (booth-local)

typedef struct { V3 eye, target, fwd, right, up; float fovy, f, aspect; } View;
static View s_vplay, s_vdraw;

static void view_make(View* v, V3 eye, V3 target, float fovy) {
    v->eye = eye;
    v->target = target;
    v->fovy = fovy;
    v->fwd = v3_norm(v3_sub(target, eye));
    v->right = v3_norm(v3_cross(v->fwd, v3(0, 1, 0)));
    v->up = v3_cross(v->right, v->fwd);
    v->f = 1.0f / tanf(fovy * PI_F / 360.0f);
    v->aspect = UI_W / UI_H;
}
static bool view_project(const View* v, V3 p, float* ux, float* uy) {
    V3 d = v3_sub(p, v->eye);
    float z = v3_dot(d, v->fwd);
    if (z < 0.05f) return false;
    *ux = (0.5f + 0.5f * v->f / v->aspect * v3_dot(d, v->right) / z) * UI_W;
    *uy = (0.5f - 0.5f * v->f * v3_dot(d, v->up) / z) * UI_H;
    return true;
}
static V3 view_ray(const View* v, float ux, float uy) {
    float nx = ux / UI_W * 2 - 1, ny = 1 - uy / UI_H * 2;
    return v3_norm(v3_add(v->fwd, v3_add(v3_scale(v->right, nx * v->aspect / v->f), v3_scale(v->up, ny / v->f))));
}
// four people throw at once: what the cpus do stays behind what a player does
static float loud(const Player* P) { return P->human ? 1.0f : 0.5f; }

static float pan_of(V3 p) {
    float x, y;
    if (!view_project(&s_vplay, p, &x, &y)) return 0;
    return clampf(x / UI_W * 2 - 1, -1, 1);
}
static bool on_screen(const View* v, V3 p, float margin) {
    float x, y;
    if (!view_project(v, p, &x, &y)) return false;
    return x > -margin && x < UI_W + margin && y > -margin && y < UI_H + margin;
}

// ---------------------------------------------------------------- mesh building

// ---- procedural materials: near-neutral luminance maps, colored by vertex colors

enum { TX_WOOD, TX_CANVAS, TX_PAINT, TX_STONE, TX_NOISE };

static float hash2(int x, int y) {
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xffffff) / 16777216.0f;
}
// value noise that tiles with period (px, py) lattice cells
static float vnoise(float x, float y, int px, int py) {
    int x0 = (int)floorf(x), y0 = (int)floorf(y);
    float fx = x - x0, fy = y - y0;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    int xa = ((x0 % px) + px) % px, xb = (xa + 1) % px, ya = ((y0 % py) + py) % py, yb = (ya + 1) % py;
    return lerpf(lerpf(hash2(xa, ya), hash2(xb, ya), fx), lerpf(hash2(xa, yb), hash2(xb, yb), fx), fy);
}

static void make_tex(Texture* t, int n, int kind) {
    static u8 px[128 * 128 * 4];
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            float u = (float)x / n, v = (float)y / n, l = 1;
            float r = 1, g = 1, b = 1;
            switch (kind) {
                case TX_WOOD: {
                    // grain runs along v: warped growth lines plus fine fibres
                    float warp = vnoise(u * 3, v * 2, 3, 2) * 1.4f + vnoise(u * 8, v * 3, 8, 3) * 0.35f;
                    float ring = 0.5f + 0.5f * sinf((u * 7 + warp) * TAU_F);
                    float line = smoothstep(0.78f, 0.98f, ring);
                    float fiber = vnoise(u * 64, v * 4, 64, 4);
                    l = 0.9f - 0.2f * line - 0.07f * fiber + 0.05f * vnoise(u * 5, v * 2, 5, 2);
                    r = 1.0f, g = 0.965f, b = 0.93f;
                    break;
                }
                case TX_CANVAS: {
                    bool weft = ((x >> 1) + (y >> 1)) & 1;
                    l = (weft ? 0.95f : 0.86f) + 0.05f * (hash2(x, y) - 0.5f) - 0.04f * vnoise(u * 6, v * 6, 6, 6);
                    break;
                }
                case TX_PAINT:
                    l = 0.92f + 0.06f * (vnoise(u * 3, v * 20, 3, 20) - 0.5f) - 0.05f * vnoise(u * 16, v * 16, 16, 16);
                    break;
                case TX_STONE: {
                    float f = vnoise(u * 4, v * 4, 4, 4) * 0.6f + vnoise(u * 12, v * 12, 12, 12) * 0.3f + vnoise(u * 32, v * 32, 32, 32) * 0.1f;
                    l = 0.66f + 0.34f * f - (hash2(x, y) > 0.96f ? 0.18f : 0);
                    break;
                }
                default:
                    l = 0.5f + 0.09f * (vnoise(u * 16, v * 16, 16, 16) - 0.5f) + 0.04f * (hash2(x, y) - 0.5f);
                    break;
            }
            u8* p = px + (y * n + x) * 4;
            p[0] = (u8)clampf(l * r * 255, 0, 255);
            p[1] = (u8)clampf(l * g * 255, 0, 255);
            p[2] = (u8)clampf(l * b * 255, 0, 255);
            p[3] = 255;
        }
    tex_create_mip(t, n, n, px, GX_TF_RGB565, true, 4);
}

typedef struct { GXColor base, dark, deep, eye, pupil, paint, paint2, crown[3]; int crown_kind; } TikiPal;

// an adze-cut mask on an oval log: a broad brow tier over a narrower jaw, deep carved
// eyes under a scowling ridge, and a wide grimace that spans the whole face
static Mesh* build_tiki(const TikiPal* p) {
    mb_begin(MB_FLAT);
    float top = 0.38f, mid = -0.05f, bot = -0.38f, rz = 0.22f, fz = -rz;
    mb_cylinder(XF(V(0, mid, 0), ZERO, V(0.31f, top - mid, rz)), 10, true, p->base);
    mb_cylinder(XF(V(0, bot, 0.01f), ZERO, V(0.275f, mid - bot, rz - 0.015f)), 10, true, p->base);
    mb_cylinder(XF(V(0, top - 0.12f, 0), ZERO, V(0.325f, 0.1f, rz + 0.015f)), 10, false, p->dark);
    box(V(0, top - 0.07f, fz - 0.018f), V(0.34f, 0.022f, 0.01f), p->paint);
    for (int s = -1; s <= 1; s += 2) {
        ell(V(s * 0.11f, 0.15f, fz + 0.005f), V(0, 0, s * 0.26f), V(0.14f, 0.05f, 0.065f), 8, 4, p->dark);
        disc_front(V(s * 0.115f, 0.055f, fz - 0.004f), 0.1f, 0.082f, 12, p->deep);
        disc_front(V(s * 0.115f, 0.055f, fz - 0.009f), 0.074f, 0.06f, 12, p->eye);
        disc_front(V(s * 0.108f, 0.05f, fz - 0.014f), 0.033f, 0.036f, 8, p->pupil);
        mb_box(XF(V(s * 0.225f, -0.03f, -0.152f), V(0, -s * 0.8f, 0), V(0.03f, 0.13f, 0.012f)), p->paint2);
        ell(V(s * 0.315f, 0.06f, 0.02f), ZERO, V(0.05f, 0.15f, 0.09f), 6, 4, p->dark);
    }
    ell(V(0, -0.025f, fz - 0.01f), ZERO, V(0.085f, 0.095f, 0.06f), 8, 5, p->dark);
    disc_front(V(0, -0.215f, fz + 0.01f), 0.2f, 0.085f, 12, p->deep);
    for (int i = 0; i < 6; i++) box(V((i - 2.5f) * 0.052f, -0.178f, fz - 0.004f), V(0.042f, 0.03f, 0.012f), p->eye);
    for (int i = 0; i < 5; i++) box(V((i - 2) * 0.052f, -0.252f, fz - 0.004f), V(0.042f, 0.028f, 0.012f), p->eye);
    ell(V(0, -0.215f, fz + 0.002f), ZERO, V(0.07f, 0.03f, 0.012f), 8, 3, p->paint2);
    if (p->crown_kind == 0) {
        for (int i = 0; i < 5; i++) {
            float a = (i - 2) * 0.4f;
            V3 c = v3_add(V(0, top - 0.02f, 0.03f), V(-sinf(a) * 0.19f, cosf(a) * 0.19f, 0));
            ell(c, V(0, 0, a), V(0.07f, 0.21f, 0.028f), 5, 3, p->crown[i % 3]);
        }
    } else if (p->crown_kind == 1) {
        ell(V(0.05f, top, 0.0f), ZERO, V(0.25f, 0.07f, 0.17f), 8, 4, p->crown[0]);
        ell(V(-0.18f, top - 0.12f, -0.1f), ZERO, V(0.09f, 0.06f, 0.09f), 6, 4, p->crown[1]);
        ell(V(0.2f, bot + 0.08f, -0.1f), ZERO, V(0.07f, 0.05f, 0.07f), 6, 4, p->crown[1]);
    } else {
        mb_cylinder(XF(V(0, top, 0), ZERO, V(0.28f, 0.08f, rz * 0.9f)), 14, true, p->crown[0]);
        for (int i = 0; i < 5; i++) {
            float x = (i - 2) * 0.11f, ht = i == 2 ? 0.22f : (i == 1 || i == 3) ? 0.16f : 0.11f;
            mb_cone(XF(V(x, top + 0.07f, -0.04f), ZERO, V(0.045f, ht, 0.045f)), 6, false, p->crown[0]);
        }
        ell(V(0, top + 0.04f, -rz * 0.9f - 0.01f), ZERO, V(0.04f, 0.04f, 0.025f), 6, 4, p->crown[1]);
    }
    return mb_end();
}

static Mesh* build_crack(int level) {
    mb_begin(0);
    float z = -0.226f;
    GXColor c = rgb(36, 38, 46);
    V3 a[] = {{0.04f, 0.37f, z}, {-0.02f, 0.24f, z}, {0.05f, 0.15f, z}, {0.0f, 0.06f, z}};
    for (int i = 0; i < 3; i++) seg_box(a[i], a[i + 1], 0.02f, c);
    seg_box(a[1], V(-0.1f, 0.2f, z), 0.016f, c);
    if (level > 0) {
        V3 b[] = {{-0.17f, -0.07f, z + 0.03f}, {-0.1f, -0.12f, z + 0.01f}, {-0.07f, -0.28f, z}, {0.02f, -0.33f, z}};
        for (int i = 0; i < 3; i++) seg_box(b[i], b[i + 1], 0.02f, c);
        V3 e[] = {{0.17f, 0.2f, z + 0.03f}, {0.12f, 0.1f, z + 0.01f}, {0.15f, -0.02f, z + 0.02f}};
        for (int i = 0; i < 2; i++) seg_box(e[i], e[i + 1], 0.018f, c);
    }
    return mb_end();
}

// a painted wooden mallard decoy, built facing +x
static Mesh* build_duck(bool gold) {
    mb_begin(0);
    GXColor body = gold ? rgb(236, 180, 60) : rgb(156, 142, 124), chest = gold ? rgb(214, 146, 40) : rgb(128, 62, 40);
    GXColor head = gold ? rgb(250, 206, 90) : rgb(38, 96, 72), bill = gold ? rgb(255, 226, 140) : rgb(214, 170, 64);
    GXColor tail = gold ? rgb(200, 140, 36) : rgb(44, 40, 40), wing = gold ? rgb(246, 198, 80) : rgb(182, 170, 150);
    ell(ZERO, ZERO, V(0.35f, 0.19f, 0.21f), 10, 6, body);
    ell(V(0.17f, -0.01f, 0), ZERO, V(0.18f, 0.17f, 0.19f), 8, 5, chest);
    ell(V(-0.31f, 0.07f, 0), V(0, 0, 0.55f), V(0.13f, 0.05f, 0.12f), 8, 4, tail);
    ell(V(0.25f, 0.27f, 0), ZERO, V(0.13f, 0.125f, 0.12f), 8, 6, head);
    mb_torus(XF(V(0.22f, 0.15f, 0), V(0, 0, -0.5f), ONE), 0.095f, 0.018f, 10, 4, rgb(240, 236, 226));
    ell(V(0.38f, 0.24f, 0), V(0, 0, -0.1f), V(0.1f, 0.03f, 0.055f), 8, 4, bill);
    for (int s = -1; s <= 1; s += 2) {
        ell(V(-0.04f, 0.05f, s * 0.17f), V(0, 0, 0.15f), V(0.2f, 0.1f, 0.06f), 6, 4, wing);
        box(V(-0.06f, 0.04f, s * 0.225f), V(0.1f, 0.03f, 0.01f), gold ? rgb(255, 240, 180) : rgb(52, 90, 170));
        ell(V(0.31f, 0.3f, s * 0.095f), ZERO, V(0.022f, 0.024f, 0.02f), 6, 4, rgb(20, 20, 24));
    }
    return mb_end();
}

// a tin shooting-gallery fish, built facing +x
static Mesh* build_fish(bool gold) {
    mb_begin(0);
    GXColor b = gold ? rgb(246, 196, 70) : rgb(186, 204, 212), back = gold ? rgb(222, 150, 40) : C_TEAL;
    GXColor fin = gold ? rgb(255, 226, 140) : C_ORANGE;
    ell(ZERO, ZERO, V(0.33f, 0.155f, 0.085f), 12, 7, b);
    ell(V(0.0f, 0.06f, 0), ZERO, V(0.3f, 0.09f, 0.088f), 10, 5, back);
    mb_cone(XF(V(-0.47f, 0, 0), V(0, 0, -PI_F * 0.5f), V(0.17f, 0.18f, 0.03f)), 8, true, fin);
    mb_cone(XF(V(-0.03f, 0.13f, 0), V(0, 0, 0.35f), V(0.11f, 0.13f, 0.02f)), 6, true, fin);
    for (int s = -1; s <= 1; s += 2) {
        ell(V(0.2f, 0.035f, s * 0.062f), ZERO, V(0.042f, 0.044f, 0.03f), 8, 5, C_CREAM);
        ell(V(0.215f, 0.035f, s * 0.082f), ZERO, V(0.022f, 0.026f, 0.014f), 6, 4, rgb(20, 20, 24));
        ell(V(0.03f, -0.07f, s * 0.07f), V(0, 0, -0.5f), V(0.08f, 0.03f, 0.016f), 6, 3, fin);
    }
    return mb_end();
}

static Mesh* build_puffer(void) {
    mb_begin(0);
    GXColor body = C_PUFF, belly = rgb(226, 214, 196), spike = rgb(236, 226, 200), dk = rgb(26, 18, 34);
    ell(ZERO, ZERO, V(0.26f, 0.25f, 0.25f), 10, 7, body);
    ell(V(0, -0.1f, -0.12f), ZERO, V(0.19f, 0.13f, 0.13f), 8, 6, belly);
    for (int i = 0; i < 20; i++) {
        float y = 1 - (i + 0.5f) * 2.0f / 20, r = sqrtf(maxf(0, 1 - y * y)), a = i * 2.39996f;
        V3 n = V(cosf(a) * r, y, sinf(a) * r);
        if (n.z < -0.45f && fabsf(n.y) < 0.6f) continue;
        cone_dir(v3_scale(n, 0.235f), n, 0.04f, 0.12f, spike);
    }
    for (int s = -1; s <= 1; s += 2) {
        ell(V(s * 0.1f, 0.06f, -0.2f), ZERO, V(0.075f, 0.08f, 0.05f), 8, 6, rgb(246, 242, 232));
        ell(V(s * 0.09f, 0.05f, -0.245f), ZERO, V(0.04f, 0.044f, 0.02f), 6, 4, dk);
        mb_box(XF(V(s * 0.1f, 0.165f, -0.22f), V(0, 0, s * 0.42f), V(0.14f, 0.032f, 0.03f)), dk);
        ell(V(s * 0.27f, -0.03f, 0), V(0, 0, s * 0.6f), V(0.09f, 0.05f, 0.025f), 6, 4, spike);
    }
    mb_torus(XF(V(0, -0.08f, -0.24f), V(-PI_F * 0.5f, 0, 0), ONE), 0.035f, 0.015f, 8, 4, rgb(200, 70, 60));
    return mb_end();
}

static Mesh* build_lamp(void) {
    mb_begin(0);
    GXColor rib = rgb(150, 120, 110), cap = C_WALNUT;
    ell(ZERO, ZERO, V(0.27f, 0.31f, 0.27f), 10, 7, WHITE);
    for (int k = -1; k <= 1; k++) mb_torus(XF(V(0, k * 0.17f, 0), ZERO, ONE), k ? 0.226f : 0.272f, 0.012f, 10, 3, rib);
    mb_cylinder(XF(V(0, 0.25f, 0), ZERO, V(0.13f, 0.08f, 0.13f)), 10, true, cap);
    mb_cylinder(XF(V(0, 0.33f, 0), ZERO, V(0.135f, 0.02f, 0.135f)), 10, true, C_BRASS);
    mb_cylinder(XF(V(0, -0.34f, 0), ZERO, V(0.11f, 0.07f, 0.11f)), 10, true, cap);
    mb_cone(XF(V(0, -0.34f, 0), V(PI_F, 0, 0), V(0.045f, 0.16f, 0.045f)), 6, true, C_BRASS);
    return mb_end();
}

static Mesh* build_wedge(void) {
    mb_begin(MB_FLAT);
    float span = TAU_F / N_SEGS, gap = 0.03f, h = 0.05f;
    V3 in_f[5], out_f[5], in_b[5], out_b[5];
    for (int j = 0; j <= 4; j++) {
        float a = gap * 0.5f + j * (span - gap) / 4, c = cosf(a), s = sinf(a);
        in_f[j] = V(WHEEL_R0 * c, WHEEL_R0 * s, -h);
        out_f[j] = V(WHEEL_R * c, WHEEL_R * s, -h);
        in_b[j] = V(WHEEL_R0 * c, WHEEL_R0 * s, h);
        out_b[j] = V(WHEEL_R * c, WHEEL_R * s, h);
    }
    GXColor w = WHITE, side = rgb(196, 196, 196);
    for (int j = 0; j < 4; j++) {
        float u0 = j / 4.0f, u1 = (j + 1) / 4.0f;
        mb_quad(mb_vert_uv(in_f[j], ZERO, w, u0, 0), mb_vert_uv(in_f[j + 1], ZERO, w, u1, 0), mb_vert_uv(out_f[j + 1], ZERO, w, u1, 1),
                mb_vert_uv(out_f[j], ZERO, w, u0, 1));
        mb_quad(mb_vert(out_f[j], ZERO, side), mb_vert(out_f[j + 1], ZERO, side), mb_vert(out_b[j + 1], ZERO, side), mb_vert(out_b[j], ZERO, side));
    }
    mb_quad(mb_vert(in_f[0], ZERO, side), mb_vert(out_f[0], ZERO, side), mb_vert(out_b[0], ZERO, side), mb_vert(in_b[0], ZERO, side));
    mb_quad(mb_vert(out_f[4], ZERO, side), mb_vert(in_f[4], ZERO, side), mb_vert(in_b[4], ZERO, side), mb_vert(out_b[4], ZERO, side));
    for (int j = 0; j < 4; j++) {
        float a0 = gap * 0.5f + j * (span - gap) / 4, a1 = gap * 0.5f + (j + 1) * (span - gap) / 4;
        float r0 = WHEEL_R - 0.1f, r1 = WHEEL_R - 0.065f, z = -h - 0.012f;
        mb_quad(mb_vert(V(r0 * cosf(a0), r0 * sinf(a0), z), ZERO, C_BRASS), mb_vert(V(r0 * cosf(a1), r0 * sinf(a1), z), ZERO, C_BRASS),
                mb_vert(V(r1 * cosf(a1), r1 * sinf(a1), z), ZERO, C_BRASS), mb_vert(V(r1 * cosf(a0), r1 * sinf(a0), z), ZERO, C_BRASS));
    }
    return mb_end();
}

static Mesh* build_star(void) {
    mb_begin(0);
    GXColor c = rgb(255, 250, 232);
    float mid = TAU_F / N_SEGS * 0.5f, rc = (WHEEL_R0 + WHEEL_R) * 0.5f;
    V3 ctr = V(rc * cosf(mid), rc * sinf(mid), -0.07f);
    u16 cv = mb_vert(ctr, V(0, 0, -1), c), first = mb_count();
    for (int i = 0; i <= 10; i++) {
        float a = PI_F * 0.5f - i * TAU_F / 10, r = (i & 1) ? 0.065f : 0.155f;
        mb_vert(v3_add(ctr, V(cosf(a) * r, sinf(a) * r, 0)), V(0, 0, -1), c);
    }
    for (int i = 0; i < 10; i++) mb_tri(cv, first + i + 1, first + i);
    return mb_end();
}

static float wave_top(int i, int n, float top, float amp, float humps, float phase) {
    float s = sinf(((float)i / n * humps + phase) * TAU_F);
    return top + amp * (s > 0 ? powf(s, 0.65f) : 0.35f * s);
}

// a painted plywood wave cutout with a cream crest line
static void wave_panel(float base, float top, float amp, float humps, float phase, float z, GXColor c, GXColor c2) {
    int n = 48;
    float xa = BOOTH_HW, xb = -BOOTH_HW, th = 0.06f;
    for (int i = 0; i < n; i++) {
        float x0 = lerpf(xa, xb, (float)i / n), x1 = lerpf(xa, xb, (float)(i + 1) / n), u0 = (float)i / n * 6, u1 = (float)(i + 1) / n * 6;
        float t0 = wave_top(i, n, top, amp, humps, phase), t1 = wave_top(i + 1, n, top, amp, humps, phase);
        float m0 = lerpf(base, t0, 0.55f), m1 = lerpf(base, t1, 0.55f);
        mb_quad(mb_vert_uv(V(x0, base, z), ZERO, c, u0, 0), mb_vert_uv(V(x1, base, z), ZERO, c, u1, 0), mb_vert_uv(V(x1, m1, z), ZERO, c, u1, 0.5f),
                mb_vert_uv(V(x0, m0, z), ZERO, c, u0, 0.5f));
        mb_quad(mb_vert_uv(V(x0, m0, z), ZERO, c2, u0, 0.5f), mb_vert_uv(V(x1, m1, z), ZERO, c2, u1, 0.5f),
                mb_vert_uv(V(x1, t1 - 0.06f, z), ZERO, c2, u1, 0.95f), mb_vert_uv(V(x0, t0 - 0.06f, z), ZERO, c2, u0, 0.95f));
        mb_quad(mb_vert(V(x0, t0 - 0.06f, z), ZERO, C_FOAM), mb_vert(V(x1, t1 - 0.06f, z), ZERO, C_FOAM), mb_vert(V(x1, t1, z), ZERO, C_FOAM),
                mb_vert(V(x0, t0, z), ZERO, C_FOAM));
        mb_quad(mb_vert(V(x0, t0, z), ZERO, C_FOAM), mb_vert(V(x1, t1, z), ZERO, C_FOAM), mb_vert(V(x1, t1, z + th), ZERO, C_FOAM),
                mb_vert(V(x0, t0, z + th), ZERO, C_FOAM));
    }
}

static void bulb(V3 p, int col) {
    if (s_nbulb >= MAX_BULB) return;
    ell(p, ZERO, V(0.036f, 0.046f, 0.036f), 6, 4, color_lerp(BULB_COLS[col], WHITE, 0.55f));
    s_bulb[s_nbulb].p = p;
    s_bulb[s_nbulb].col = (u8)col;
    s_nbulb++;
}

// a sagging cable with a lamp holder and a bulb every 1/n of the way
static void bulb_strand(V3 a, V3 b, float sag, int n) {
    int seg = n * 3;
    V3 prev = a;
    for (int i = 1; i <= seg; i++) {
        float u = (float)i / seg;
        V3 p = v3_lerp(a, b, u);
        p.y -= sag * 4 * u * (1 - u);
        seg_box(prev, p, 0.018f, rgb(34, 30, 30));
        prev = p;
    }
    for (int i = 0; i < n; i++) {
        float u = (i + 0.5f) / n;
        V3 p = v3_lerp(a, b, u);
        p.y -= sag * 4 * u * (1 - u);
        box(V(p.x, p.y - 0.025f, p.z), V(0.032f, 0.05f, 0.032f), rgb(34, 30, 30));
        bulb(V(p.x, p.y - 0.085f, p.z), i % 3);
    }
}

// baked contact shadow: a dark edge fading out across a surface (drawn alpha blended)
static void ao_quad(V3 a, V3 b, V3 out, float alpha) {
    GXColor dk = rgba(18, 12, 24, (u8)(alpha * 255)), clear = rgba(18, 12, 24, 0);
    mb_quad(mb_vert(a, V(0, 1, 0), dk), mb_vert(b, V(0, 1, 0), dk), mb_vert(v3_add(b, out), V(0, 1, 0), clear),
            mb_vert(v3_add(a, out), V(0, 1, 0), clear));
}

// a painted boathouse at each end of the duck rail: the ducks sail out of one doorway and into the
// other instead of appearing beside the booth
static void boathouse(int s) {
    float z0 = 2.14f, z1 = 3.2f, y0 = RISER_B_TOP - 0.02f, y1 = 2.62f, xi = s * HOUSE_X0, xo = s * HOUSE_X1, xm = (xi + xo) * 0.5f, w = HOUSE_X1 - HOUSE_X0;
    board(V(xm, (y0 + y1) * 0.5f, z0), V(w, y1 - y0, 0.06f), C_BARN, false);
    board(V(xm, (y0 + y1) * 0.5f, z1), V(w, y1 - y0, 0.06f), C_BARN, false);
    board(V(xo, (y0 + y1) * 0.5f, (z0 + z1) * 0.5f), V(0.06f, y1 - y0, z1 - z0), C_BARN, false);
    // the inner end is all doorway: a dark lining, a cream frame and a lintel
    box(V(xi + s * 0.2f, (y0 + y1) * 0.5f, (z0 + z1) * 0.5f), V(0.03f, y1 - y0 - 0.04f, z1 - z0 - 0.1f), rgb(20, 16, 20));
    for (int k = 0; k < 2; k++) board(V(xi, (y0 + y1) * 0.5f, k ? z1 - 0.02f : z0 + 0.02f), V(0.1f, y1 - y0, 0.1f), C_CREAM, false);
    board(V(xi, y1 - 0.05f, (z0 + z1) * 0.5f), V(0.1f, 0.12f, z1 - z0), C_CREAM, false);
    // front trim: corner posts, a sill and a round window
    for (int k = 0; k < 2; k++) board(V(k ? xo : xi, (y0 + y1) * 0.5f, z0 - 0.03f), V(0.1f, y1 - y0, 0.05f), C_CREAM, false);
    board(V(xm, y1 - 0.05f, z0 - 0.03f), V(w, 0.1f, 0.05f), C_CREAM, false);
    disc_front(V(xm, 2.2f, z0 - 0.036f), 0.19f, 0.19f, 18, C_CREAM);
    disc_front(V(xm, 2.2f, z0 - 0.042f), 0.145f, 0.145f, 18, rgb(36, 62, 84));
    box(V(xm, 2.2f, z0 - 0.046f), V(0.29f, 0.026f, 0.012f), C_CREAM);
    box(V(xm, 2.2f, z0 - 0.046f), V(0.026f, 0.29f, 0.012f), C_CREAM);
    // a gabled roof with the ridge along the rail
    float zm = (z0 + z1) * 0.5f, ry = 3.02f, ex = 0.14f, ez = 0.17f, th = 0.05f;
    V3 rl = V(xi - s * ex, ry, zm), rr = V(xo + s * ex, ry, zm);
    for (int k = -1; k <= 1; k += 2) {
        float ze = k < 0 ? z0 - ez : z1 + ez, ye = y1 - 0.04f;
        V3 a = V(rl.x, ye, ze), b = V(rr.x, ye, ze), n = v3_norm(V(0, zm - z0 + ez, k * (ry - ye)));
        V3 lift = v3_scale(n, th);
        for (int face = 0; face < 2; face++) {
            V3 o = face ? ZERO : lift;
            u16 q0 = mb_vert_uv(v3_add(a, o), ZERO, C_WALNUT, 0, 0), q1 = mb_vert_uv(v3_add(b, o), ZERO, C_WALNUT, 1.1f, 0),
                q2 = mb_vert_uv(v3_add(rr, o), ZERO, C_WALNUT, 1.1f, 0.6f), q3 = mb_vert_uv(v3_add(rl, o), ZERO, C_WALNUT, 0, 0.6f);
            bool ccw = (s * k > 0) != (face == 1);
            if (ccw) mb_quad(q0, q1, q2, q3);
            else mb_quad(q3, q2, q1, q0);
        }
        // the eave board closes the edge
        board(V((a.x + b.x) * 0.5f, ye + 0.01f, ze + k * 0.01f), V(fabsf(b.x - a.x), 0.07f, 0.03f), C_CREAM, false);
    }
    // gable ends
    for (int e = 0; e < 2; e++) {
        float x = e ? xo : xi - s * 0.02f;
        u16 a = mb_vert(V(x, y1, z0), ZERO, C_BARN), b = mb_vert(V(x, y1, z1), ZERO, C_BARN), c = mb_vert(V(x, ry, zm), ZERO, C_BARN);
        if ((s > 0) == (e == 1)) mb_tri(a, c, b);
        else mb_tri(a, b, c);
    }
}

static void build_booth(void) {
    mb_begin(MB_FLAT);
    const GXColor planks[3] = {C_TEAK, C_TEAK2, C_TEAK3};
    for (int i = 0; i < 27; i++) board(V(-6.3f + i * 0.485f + 0.24f, FLOOR_Y - 0.07f, 2.35f), V(0.47f, 0.14f, 10.0f), planks[(i * 7) % 3], true);
    // a dark bed under the planks, or the pale pier deck shows through every gap
    box(V(0, 0, 2.35f), V(13.0f, 0.06f, 9.98f), rgb(40, 26, 20));
    board(V(0, FLOOR_Y - 0.1f, -2.7f), V(13.2f, 0.2f, 0.3f), C_WALNUT, true);
    for (int s = -1; s <= 1; s += 2) {
        for (int k = 0; k < 4; k++) mb_cylinder(XF(V(s * 6.4f, -3.0f, -2.5f + k * 3.2f), ZERO, V(0.2f, 3.0f, 0.2f)), 8, false, C_WALNUT);
        for (int k = 0; k < 3; k++) mb_cylinder(XF(V(s * 7.6f, -3.0f, 1.9f + k * 1.7f), ZERO, V(0.17f, 3.0f, 0.17f)), 8, false, C_WALNUT);
    }
    s_m_floor = mb_end();

    mb_begin(MB_FLAT);
    board(V(0, COUNTER_H - 0.045f, COUNTER_Z), V(11.6f, 0.09f, 0.5f), C_TEAK3, true);
    board(V(0, COUNTER_H * 0.5f, COUNTER_Z + 0.06f), V(11.4f, COUNTER_H - 0.08f, 0.3f), C_TEAK2, true);
    board(V(0, RISER_B_TOP * 0.5f, (RISER_B_Z0 + RISER_B_Z1) * 0.5f), V(BOOTH_HW * 2, RISER_B_TOP, RISER_B_Z1 - RISER_B_Z0), C_TEAK2, true);
    board(V(0, RISER_C_TOP * 0.5f, (RISER_C_Z0 + RISER_C_Z1) * 0.5f), V(BOOTH_HW * 2, RISER_C_TOP, RISER_C_Z1 - RISER_C_Z0), C_TEAK, true);
    board(V(0, (RISER_C_TOP + LIP_C_TOP) * 0.5f, RISER_C_Z0 + 0.1f), V(BOOTH_HW * 2, LIP_C_TOP - RISER_C_TOP + 0.02f, 0.08f), C_WALNUT, true);
    for (int s = -1; s <= 1; s += 2) {
        board(V(s * BOOTH_HW, SIDE_H * 0.5f, (FRONT_Z + BOARD_Z) * 0.5f), V(0.1f, SIDE_H, BOARD_Z - FRONT_Z), C_TEAK2, true);
        board(V(s * BOOTH_HW, SIDE_H + 0.04f, (FRONT_Z + BOARD_Z) * 0.5f), V(0.2f, 0.08f, BOARD_Z - FRONT_Z + 0.1f), C_WALNUT, true);
        for (int t = 0; t < 2; t++)
            board(V(s * TIER_X(t), TIER_TOP(t) * 0.5f, 3.6f), V(0.75f, TIER_TOP(t), 4.2f), t ? C_TEAK2 : C_TEAK3, true);
    }
    mb_cylinder(XF(V(-4.9f, COUNTER_H, COUNTER_Z), ZERO, V(0.13f, 0.03f, 0.13f)), 10, true, C_WALNUT);
    s_m_wood = mb_end();

    // posts, beams and poles: plain walnut, the grain only reads on broad faces
    mb_begin(MB_FLAT);
    for (int s = -1; s <= 1; s += 2) {
        float px = s * (BOOTH_HW + 0.16f);
        box(V(px, POST_H * 0.5f, FRONT_Z), V(0.26f, POST_H, 0.26f), C_WALNUT);
        box(V(px, POST_H * 0.5f, LAMP_Z), V(0.17f, POST_H, 0.17f), C_WALNUT);
        seg_box(V(s * 0.6f, FLOOR_Y, WHEEL_Z + 0.4f), V(0, WHEEL_Y, WHEEL_Z + 0.2f), 0.14f, C_WALNUT);
        float x = s * (BOOTH_HW - 0.45f), z = BOARD_Z - 0.35f;
        for (int k = 0; k < 3; k++) mb_cylinder(XF(V(x, k * 1.0f, z), ZERO, V(0.06f, 0.98f, 0.06f)), 6, false, (k & 1) ? C_TEAK : C_TEAK3);
        mb_cylinder(XF(V(x, 3.0f, z), ZERO, V(0.12f, 0.2f, 0.12f)), 8, true, C_WALNUT);
    }
    box(V(0, WHEEL_Y * 0.5f, WHEEL_Z + 0.24f), V(0.18f, WHEEL_Y, 0.14f), C_WALNUT);
    box(V(0, BEAM_Y, LAMP_Z), V(BOOTH_HW * 2 + 0.5f, 0.18f, 0.18f), C_WALNUT);
    box(V(0, VAL_TOP + 0.12f, FRONT_Z), V(BOOTH_HW * 2 + 0.6f, 0.26f, 0.28f), C_WALNUT);
    s_m_frame = mb_end();

    // canvas valance: navy and cream stripes
    mb_begin(0);
    int ns = 26;
    float vx0 = BOOTH_HW + 0.3f, vw = vx0 * 2 / ns;
    for (int i = 0; i < ns; i++) {
        float x = vx0 - (i + 0.5f) * vw;
        box(V(x, (VAL_TOP + VAL_BOT) * 0.5f, FRONT_Z - 0.17f), V(vw + 0.002f, VAL_TOP - VAL_BOT, 0.04f), (i & 1) ? C_CREAM : C_NAVY);
    }
    s_m_canvas = mb_end();

    // painted panels and brass fittings
    mb_begin(0);
    board(V(0, VAL_BOT + 0.02f, FRONT_Z - 0.2f), V(vx0 * 2, 0.05f, 0.03f), C_BRASS, false);
    board(V(0, VAL_TOP - 0.02f, FRONT_Z - 0.2f), V(vx0 * 2, 0.04f, 0.03f), C_BRASS, false);
    board(V(0, COUNTER_H * 0.5f, COUNTER_Z - 0.26f), V(11.4f, COUNTER_H - 0.12f, 0.04f), C_NAVY, false);
    board(V(0, COUNTER_H * 0.72f, COUNTER_Z - 0.285f), V(11.4f, 0.025f, 0.02f), C_CREAM, false);
    board(V(0, COUNTER_H * 0.22f, COUNTER_Z - 0.285f), V(11.4f, 0.025f, 0.02f), C_CREAM, false);
    board(V(0, COUNTER_H - 0.1f, COUNTER_Z - 0.29f), V(11.6f, 0.03f, 0.04f), C_BRASS, false);
    board(V(0, BOARD_A_TOP * 0.5f, BOARD_A_Z), V(BOOTH_HW * 2, BOARD_A_TOP, 0.08f), C_CREAM, false);
    board(V(0, BOARD_A_TOP - 0.03f, BOARD_A_Z - 0.05f), V(BOOTH_HW * 2, 0.05f, 0.03f), C_BRASS, false);
    board(V(0, BOARD_A_TOP * 0.45f, BOARD_A_Z - 0.045f), V(BOOTH_HW * 2, 0.04f, 0.02f), C_NAVY, false);
    board(V(0, 0.06f, BOARD_A_Z - 0.045f), V(BOOTH_HW * 2, 0.08f, 0.02f), C_NAVY, false);
    for (int i = 0; i < 12; i++) box(V(-5.5f + i, BOARD_A_TOP * 0.45f, BOARD_A_Z - 0.055f), V(0.06f, 0.06f, 0.02f), C_BRASS);
    board(V(0, RISER_B_TOP * 0.5f, RISER_B_Z0 - 0.01f), V(BOOTH_HW * 2, RISER_B_TOP, 0.03f), C_TEAL, false);
    board(V(0, RISER_C_TOP - 0.25f, RISER_C_Z0 - 0.012f), V(BOOTH_HW * 2, 0.05f, 0.03f), C_CREAM, false);
    board(V(0, LIP_C_TOP - 0.03f, RISER_C_Z0 + 0.05f), V(BOOTH_HW * 2, 0.035f, 0.02f), C_BRASS, false);
    board(V(0, BOARD_TOP * 0.5f, BOARD_Z), V(BOOTH_HW * 2, BOARD_TOP, 0.1f), C_TEAL, false);
    board(V(0, BOARD_TOP * 0.72f, BOARD_Z - 0.055f), V(BOOTH_HW * 2, 0.04f, 0.02f), C_CREAM, false);
    board(V(0, BOARD_TOP - 0.05f, BOARD_Z - 0.06f), V(BOOTH_HW * 2, 0.06f, 0.02f), C_BRASS, false);
    for (int s = -1; s <= 1; s += 2) {
        // the shaded wall is painted lighter: it only ever sees light bounced off the water
        board(V(s * (BOOTH_HW - 0.06f), SIDE_H * 0.55f, (FRONT_Z + BOARD_Z) * 0.5f), V(0.02f, SIDE_H * 0.7f, BOARD_Z - FRONT_Z - 0.4f), s < 0 ? rgb(74, 196, 196) : C_TEAL, false);
        board(V(s * (BOOTH_HW - 0.07f), SIDE_H * 0.9f, (FRONT_Z + BOARD_Z) * 0.5f), V(0.02f, 0.03f, BOARD_Z - FRONT_Z - 0.4f), C_BRASS, false);
    }
    mb_hemisphere(XF(V(-4.9f, COUNTER_H + 0.03f, COUNTER_Z), ZERO, V(0.1f, 0.1f, 0.1f)), 10, 4, C_BRASS);
    s_m_paint = mb_end();

    mb_begin(MB_FLAT);
    for (int s = -1; s <= 1; s += 2) boathouse(s);
    s_m_house = mb_end();

    mb_begin(MB_FLAT);
    wave_panel(RISER_B_TOP - 0.02f, WAVE_B1_TOP - 0.06f, 0.12f, 7, 0.0f, WAVE_B1_Z, C_SEA1, C_SEA2);
    s_m_wave[0] = mb_end();
    mb_begin(MB_FLAT);
    wave_panel(RISER_B_TOP - 0.02f, WAVE_B2_TOP - 0.06f, 0.13f, 6, 0.4f, WAVE_B2_Z, C_SEA2, rgb(60, 140, 164));
    s_m_wave[1] = mb_end();

    // contact shadows wherever something meets the deck or a riser
    mb_begin(0);
    float fy = FLOOR_Y + 0.012f, w = BOOTH_HW;
    ao_quad(V(w, fy, COUNTER_Z - 0.29f), V(-w, fy, COUNTER_Z - 0.29f), V(0, 0, -0.5f), 0.45f);
    ao_quad(V(w, fy, COUNTER_Z + 0.25f), V(-w, fy, COUNTER_Z + 0.25f), V(0, 0, 0.6f), 0.4f);
    ao_quad(V(w, fy, BOARD_A_Z - 0.05f), V(-w, fy, BOARD_A_Z - 0.05f), V(0, 0, -0.45f), 0.4f);
    ao_quad(V(w, fy, RISER_B_Z0 - 0.03f), V(-w, fy, RISER_B_Z0 - 0.03f), V(0, 0, -0.5f), 0.4f);
    ao_quad(V(w, RISER_B_TOP + 0.012f, WAVE_B2_Z - 0.01f), V(-w, RISER_B_TOP + 0.012f, WAVE_B2_Z - 0.01f), V(0, 0, -0.45f), 0.35f);
    ao_quad(V(w, RISER_C_TOP + 0.012f, RISER_C_Z0 + 0.15f), V(-w, RISER_C_TOP + 0.012f, RISER_C_Z0 + 0.15f), V(0, 0, 0.5f), 0.35f);
    ao_quad(V(w, fy, BOARD_Z - 0.06f), V(-w, fy, BOARD_Z - 0.06f), V(0, 0, -0.5f), 0.4f);
    for (int s = -1; s <= 1; s += 2) {
        float x = s * (BOOTH_HW - 0.06f);
        ao_quad(V(x, fy, FRONT_Z), V(x, fy, BOARD_Z), V(-s * 0.5f, 0, 0), 0.35f);
    }
    // vertical falloff at the foot of the front faces
    ao_quad(V(w, FLOOR_Y, COUNTER_Z - 0.29f), V(-w, FLOOR_Y, COUNTER_Z - 0.29f), V(0, 0.22f, 0), 0.4f);
    ao_quad(V(w, FLOOR_Y, BOARD_A_Z - 0.05f), V(-w, FLOOR_Y, BOARD_A_Z - 0.05f), V(0, 0.2f, 0), 0.35f);
    ao_quad(V(w, FLOOR_Y, RISER_B_Z0 - 0.03f), V(-w, FLOOR_Y, RISER_B_Z0 - 0.03f), V(0, 0.25f, 0), 0.35f);
    ao_quad(V(w, RISER_B_TOP - 0.03f, RISER_B_Z0 - 0.03f), V(-w, RISER_B_TOP - 0.03f, RISER_B_Z0 - 0.03f), V(0, -0.2f, 0), 0.3f);
    s_m_ao = mb_end();

    s_nbulb = 0;
    mb_begin(0);
    for (int i = 0; i < 5; i++) {
        float xa = BOOTH_HW + 0.2f - i * (BOOTH_HW + 0.2f) * 2 / 5, xb = xa - (BOOTH_HW + 0.2f) * 2 / 5;
        bulb_strand(V(xa, VAL_BOT - 0.04f, FRONT_Z - 0.24f), V(xb, VAL_BOT - 0.04f, FRONT_Z - 0.24f), 0.18f, 5);
    }
    for (int k = 0; k < 3; k++) {
        float x = 3.6f - k * 3.6f;
        bulb_strand(V(x, VAL_TOP + 0.1f, FRONT_Z), V(x * 0.85f, BEAM_Y, LAMP_Z), 0.4f, 8);
    }
    for (int s = -1; s <= 1; s += 2)
        bulb_strand(V(s * (BOOTH_HW + 0.16f), VAL_TOP + 0.2f, FRONT_Z), V(s * (BOOTH_HW + 0.16f), BEAM_Y + 0.1f, LAMP_Z), 0.5f, 7);
    for (int i = 0; i < 16; i++) {
        float a = i * TAU_F / 16;
        bulb(V(cosf(a) * (WHEEL_R + 0.095f), WHEEL_Y + sinf(a) * (WHEEL_R + 0.095f), WHEEL_Z - 0.07f), 2);
    }
    s_m_lights = mb_end();
}

static void build_meshes(void) {
    make_tex(&s_tx_wood, 128, TX_WOOD);
    make_tex(&s_tx_canvas, 64, TX_CANVAS);
    make_tex(&s_tx_paint, 64, TX_PAINT);
    make_tex(&s_tx_stone, 64, TX_STONE);
    make_tex(&s_tx_noise, 64, TX_NOISE);
    build_booth();
    TikiPal wood = {rgb(178, 118, 72), rgb(118, 74, 44), rgb(48, 30, 22), rgb(236, 226, 204), rgb(30, 22, 18), C_TEAL, C_ORANGE,
                    {rgb(78, 120, 70), rgb(98, 140, 82), C_ORANGE}, 0};
    TikiPal stone = {rgb(156, 160, 166), rgb(110, 114, 122), rgb(44, 46, 54), rgb(210, 212, 214), rgb(34, 36, 44), rgb(122, 126, 134),
                     rgb(122, 126, 134), {rgb(104, 136, 80), rgb(88, 118, 70), WHITE}, 1};
    TikiPal gold = {rgb(246, 196, 76), rgb(214, 150, 46), rgb(120, 70, 20), rgb(255, 246, 220), rgb(90, 52, 14), rgb(255, 230, 150),
                    rgb(255, 230, 150), {rgb(252, 212, 96), rgb(196, 46, 46), WHITE}, 2};
    s_m_tiki[0] = build_tiki(&wood);
    s_m_tiki[1] = build_tiki(&stone);
    s_m_tiki[2] = build_tiki(&gold);
    s_m_crack[0] = build_crack(0);
    s_m_crack[1] = build_crack(1);
    mb_begin(0);
    mb_cylinder(XF(V(0, -1.2f, 0.02f), ZERO, V(0.04f, 0.95f, 0.04f)), 6, false, C_WALNUT);
    s_m_stick = mb_end();
    s_m_duck[0] = build_duck(false);
    s_m_duck[1] = build_duck(true);
    s_m_fish[0] = build_fish(false);
    s_m_fish[1] = build_fish(true);
    s_m_puffer = build_puffer();
    s_m_lamp = build_lamp();
    mb_begin(0);
    box(V(0, -0.5f, 0), V(0.016f, 1, 0.016f), rgb(40, 32, 30));
    s_m_string = mb_end();
    s_m_wedge = build_wedge();
    s_m_star = build_star();
    mb_begin(0);
    mb_cylinder(XF(V(0, 0, -0.02f), V(-PI_F * 0.5f, 0, 0), V(0.31f, 0.12f, 0.31f)), 24, true, C_WALNUT);
    mb_cylinder(XF(V(0, 0, -0.14f), V(-PI_F * 0.5f, 0, 0), V(0.22f, 0.04f, 0.22f)), 24, true, C_BRASS);
    ell(V(0, 0, -0.19f), ZERO, V(0.075f, 0.075f, 0.05f), 10, 6, C_CREAM);
    s_m_hub = mb_end();
    // the wheel turns in front of a dark backboard, so a knocked-out wedge leaves a clear gap
    mb_begin(0);
    mb_cylinder(XF(V(0, 0, 0.12f), V(-PI_F * 0.5f, 0, 0), V(WHEEL_R + 0.05f, 0.05f, WHEEL_R + 0.05f)), 32, true, rgb(62, 40, 30));
    mb_torus(XF(V(0, 0, 0.02f), V(-PI_F * 0.5f, 0, 0), ONE), WHEEL_R + 0.045f, 0.045f, 40, 6, C_WALNUT);
    mb_torus(XF(V(0, 0, -0.03f), V(-PI_F * 0.5f, 0, 0), ONE), WHEEL_R + 0.095f, 0.022f, 40, 5, C_BRASS);
    s_m_rim = mb_end();

    mb_begin(MB_FLAT);
    ell(ZERO, ZERO, V(COCO_R, COCO_R * 0.96f, COCO_R), 9, 6, rgb(118, 76, 44));
    for (int i = 0; i < 3; i++) {
        float a = i * TAU_F / 3;
        ell(V(cosf(a) * 0.035f, COCO_R * 0.93f, sinf(a) * 0.035f), ZERO, V(0.022f, 0.012f, 0.022f), 4, 2, rgb(54, 32, 20));
    }
    s_m_coco = mb_end();
    mb_begin(0);
    // a painted stripe hugging the shell
    mb_cylinder(XF(V(0, -0.022f, 0), ZERO, V(COCO_R * 1.02f, 0.044f, COCO_R * 1.02f)), 18, false, WHITE);
    s_m_band = mb_end();
    mb_begin(MB_FLAT);
    mb_hemisphere(XF(ZERO, ZERO, V(COCO_R, COCO_R, COCO_R)), 9, 3, rgb(118, 76, 44));
    mb_disc(XF(V(0, 0.002f, 0), V(PI_F, 0, 0), V(COCO_R * 0.97f, 1, COCO_R * 0.97f)), 9, rgb(250, 246, 234));
    mb_disc(XF(V(0, 0.004f, 0), ZERO, V(COCO_R * 0.97f, 1, COCO_R * 0.97f)), 9, rgb(250, 246, 234));
    s_m_half = mb_end();
    mb_begin(MB_FLAT);
    mb_sphere(NULL, 4, 2, WHITE);
    s_m_chunk = mb_end();
    mb_begin(MB_FLAT);
    box(ZERO, V(0.4f, 0.4f, 1.6f), WHITE);
    s_m_splinter = mb_end();
    mb_begin(0);
    box(V(0, 0.015f, 0), V(1.1f, 0.03f, 0.8f), WHITE);
    box(V(0, 0.032f, 0), V(0.96f, 0.006f, 0.66f), rgb(225, 225, 225));
    s_m_mat = mb_end();
    mb_begin(0);
    mb_cylinder(XF(ZERO, ZERO, V(0.19f, 0.15f, 0.19f)), 10, true, rgb(150, 112, 70));
    mb_torus(XF(V(0, 0.15f, 0), ZERO, ONE), 0.19f, 0.025f, 10, 3, C_WALNUT);
    for (int i = 0; i < 4; i++) {
        float a = i * 1.7f;
        ell(V(cosf(a) * (i ? 0.09f : 0), 0.17f + (i ? 0 : 0.06f), sinf(a) * (i ? 0.09f : 0)), V(a, 0, 0), V(0.095f, 0.095f, 0.095f), 6, 4, rgb(118, 76, 44));
    }
    s_m_basket = mb_end();
}

static void free_meshes(void) {
    Mesh** all[] = {&s_m_floor, &s_m_wood, &s_m_frame, &s_m_paint, &s_m_house, &s_m_canvas, &s_m_ao, &s_m_lights, &s_m_wave[0], &s_m_wave[1], &s_m_tiki[0],
                    &s_m_tiki[1], &s_m_tiki[2], &s_m_crack[0], &s_m_crack[1], &s_m_stick, &s_m_duck[0], &s_m_duck[1], &s_m_fish[0],
                    &s_m_fish[1], &s_m_puffer, &s_m_lamp, &s_m_string, &s_m_wedge, &s_m_star, &s_m_hub, &s_m_rim, &s_m_coco,
                    &s_m_band, &s_m_half, &s_m_chunk, &s_m_splinter, &s_m_mat, &s_m_basket};
    for (int i = 0; i < ARRAY_LEN(all); i++) {
        mesh_free(*all[i]);
        *all[i] = NULL;
    }
    Texture* tx[] = {&s_tx_wood, &s_tx_canvas, &s_tx_paint, &s_tx_stone, &s_tx_noise};
    for (int i = 0; i < ARRAY_LEN(tx); i++) tex_free(tx[i]);
}

// ---------------------------------------------------------------- effects

static float floor_at(float z) {
    if (z < RISER_B_Z0) return FLOOR_Y;
    if (z < RISER_B_Z1) return RISER_B_TOP;
    if (z < RISER_C_Z1) return RISER_C_TOP;
    if (z < BOARD_Z) return FLOOR_Y;
    return -3.0f;
}

static Debris* deb_spawn(const Mesh* m, V3 pos, V3 vel, float scale, GXColor tint, float life) {
    for (int i = 0; i < MAX_DEB; i++) {
        Debris* d = &s_deb[i];
        if (d->used) continue;
        memset(d, 0, sizeof *d);
        d->used = true;
        d->m = m;
        d->pos = pos;
        d->vel = vel;
        d->rot = V(rf(0, TAU_F), rf(0, TAU_F), rf(0, TAU_F));
        d->spin = V(rf(-12, 12), rf(-12, 12), rf(-12, 12));
        d->scale = scale;
        d->tint = tint;
        d->life = life;
        d->floor = floor_at(pos.z);
        return d;
    }
    return NULL;
}

static void chunks(V3 at, int n, GXColor a, GXColor b, float speed, bool splinters) {
    for (int i = 0; i < n; i++) {
        V3 v = V(rf(-1, 1) * speed, rf(0.4f, 1.3f) * speed, rf(-1.0f, 0.3f) * speed);
        deb_spawn(splinters && (i % 3 == 0) ? s_m_splinter : s_m_chunk, at, v, rf(0.05f, 0.09f), (i & 1) ? a : b, rf(0.8f, 1.3f));
    }
}

static void popup_at(V3 at, const char* txt, GXColor col, GXColor edge, bool big) {
    int oldest = 0;
    for (int i = 0; i < MAX_POP; i++) {
        if (!s_pop[i].used) {
            oldest = i;
            break;
        }
        if (s_pop[i].age > s_pop[oldest].age) oldest = i;
    }
    Popup* p = &s_pop[oldest];
    memset(p, 0, sizeof *p);
    p->used = true;
    p->at = at;
    p->big = big;
    snprintf(p->txt, sizeof p->txt, "%s", txt);
    p->col = col;
    p->edge = edge;
}

static void kick(V3 at, float amount, int freeze) {
    V3 d = v3_norm(v3_sub(at, s_vplay.eye));
    s_bump_v = v3_add(s_bump_v, v3_scale(d, amount * 2.4f));
    s_shake = maxf(s_shake, amount * 0.6f);
    if (freeze > s_freeze) s_freeze = freeze;
}

static void rumble(int pl, int frames) {
    if (s_pl[pl].human && !s_pl[pl].bot) input_rumble(s_pl[pl].pad, frames);
}

static void announce(const char* txt, bool big) {
    snprintf(s_ann, sizeof s_ann, "%s", txt);
    s_ann_big = big;
    s_ann_t = 0;
}

// ---------------------------------------------------------------- targets

static Target* tgt_alloc(int kind, int move) {
    for (int i = 0; i < MAX_TGT; i++) {
        Target* t = &s_tgt[i];
        if (t->used) continue;
        memset(t, 0, sizeof *t);
        t->used = true;
        t->kind = (u8)kind;
        t->move = (u8)move;
        t->slot = -1;
        // 0 means "no target" and 0xffff "somebody else got it" on a coconut
        t->id = s_next_id++;
        if (s_next_id == 0xffff) s_next_id = 1;
        t->hp = 1;
        t->hit_t = 9;
        t->hit_by = -1;
        s_spawned[kind]++;
        return t;
    }
    return NULL;
}

static void tgt_free(Target* t) {
    if (t->move == MV_POP && t->slot >= 0 && s_slot_tgt[t->slot] == (int)(t - s_tgt)) {
        s_slot_tgt[t->slot] = -1;
        s_slot_cd[t->slot] = rf(0.35f, 0.9f) * (s_rush ? 0.6f : 1.0f);
    }
    if (t->move == MV_SWING && t->slot >= 0 && s_lamp_tgt[t->slot] == (int)(t - s_tgt)) {
        s_lamp_tgt[t->slot] = -1;
        s_lamp_cd[t->slot] = rf(3.0f, 4.5f);
    }
    t->used = false;
}

static float tgt_radius(int kind) {
    switch (kind) {
        case TK_TIKI: return 0.38f;
        case TK_STONE: return 0.42f;
        case TK_PUFFER: return 0.3f;
        case TK_DUCK: return 0.3f;
        case TK_FISH: return 0.3f;
        default: return 0.3f;
    }
}

static void spawn_pop(int slot, int kind, bool gold, float up) {
    if (s_slot_tgt[slot] >= 0) return;
    Target* t = tgt_alloc(kind, MV_POP);
    if (!t) return;
    t->slot = (s8)slot;
    t->gold = gold;
    t->life = up;
    t->hp = kind == TK_STONE ? 3 : 1;
    t->r = tgt_radius(kind);
    t->peek = (!gold && kind != TK_STONE && rng_f(&s_rng) < 0.2f) ? rf(0.3f, 0.6f) : 0;
    t->stage = t->peek > 0 ? 0 : 1;
    t->pos = V(SLOTS[slot].x, SLOTS[slot].hide_y, SLOTS[slot].z);
    s_slot_tgt[slot] = (int)(t - s_tgt);
    if (gold) {
        sfx_play(SFX_SPARKLE, 0.8f, 1.0f, pan_of(t->pos));
        fxb(FX_STAR, V(SLOTS[slot].x, SLOTS[slot].up_y, SLOTS[slot].z - 0.3f), 6, 2.0f, rgb(255, 232, 160), 0.26f);
    } else {
        sfx_play(SFX_POP, 0.2f, rf(0.85f, 1.05f), pan_of(t->pos));
    }
}

static void spawn_rail(int kind, bool gold, float speed) {
    Target* t = tgt_alloc(kind, MV_RAIL);
    if (!t) return;
    t->gold = gold;
    t->r = tgt_radius(kind);
    s_duck_dir = -s_duck_dir;
    t->p0 = V(RAIL_END * s_duck_dir, DUCK_Y, RAIL_Z + (s_duck_dir > 0 ? -0.22f : 0.2f));
    t->a = -speed * s_duck_dir;
    t->c = rf(0, TAU_F);
    t->pos = t->p0;
}

static void spawn_leap(int kind, bool gold, float k) {
    Target* t = tgt_alloc(kind, MV_LEAP);
    if (!t) return;
    t->gold = gold;
    t->r = tgt_radius(kind);
    float vx = rf(1.0f, 1.6f) * (1 + 0.4f * k), vy = rf(4.95f, 5.25f), air = 2 * vy / LEAP_G;
    // either direction, mirrored spawn range: no side of the counter sees the fish first
    float dir = rng_f(&s_rng) < 0.5f ? 1.0f : -1.0f, x0 = rf(-4.8f, 4.8f - vx * air);
    t->p0 = V(x0 * dir, FISH_BASE, FISH_Z);
    t->a = vx * dir;
    t->b = vy;
    t->pos = t->p0;
}

static void spawn_lamp(int i, bool instant) {
    Target* t = tgt_alloc(TK_LAMP, MV_SWING);
    if (!t) return;
    t->slot = (s8)i;
    t->r = tgt_radius(TK_LAMP);
    t->p0 = V(LAMP_X[i], BEAM_Y - 0.1f, LAMP_Z);
    t->len_goal = 0.92f + 0.12f * (i & 1);
    t->len = instant ? t->len_goal : 0.0f;
    t->a = t->a_goal = s_pace.lamp_amp + rf(0, 0.08f);
    t->b = s_pace.lamp_freq + rf(-0.15f, 0.15f);
    t->c = rf(0, TAU_F);
    s_lamp_tgt[i] = (int)(t - s_tgt);
    t->pos = v3_add(t->p0, V(0, -t->len, 0));
}

static V3 tgt_future(const Target* t, float dt) {
    float a = t->age + dt;
    switch (t->move) {
        case MV_RAIL: return V(t->p0.x + t->a * a, DUCK_Y + sinf(a * 4.0f + t->c) * 0.035f, t->p0.z);
        case MV_LEAP: return V(t->p0.x + t->a * a, t->p0.y + t->b * a - 0.5f * LEAP_G * a * a, t->p0.z);
        case MV_SWING: {
            float th = t->a * sinf(t->b * a + t->c), l = t->len_goal;
            return v3_add(t->p0, V(l * sinf(th), -l * cosf(th), 0));
        }
        default: return t->pos;
    }
}

static bool tgt_hittable(const Target* t) {
    if (!t->used || t->dead) return false;
    switch (t->move) {
        case MV_POP: return t->rise > 0.55f;
        case MV_RAIL: return fabsf(t->pos.x) < HOUSE_X0 - 0.1f;
        case MV_LEAP: return t->pos.y > WAVE_B2_TOP - 0.05f;
        default: return t->len > t->len_goal * 0.75f;
    }
}

// how long a player would expect it to stay hittable (no peeking at hidden timers)
static float tgt_remaining(const Target* t) {
    switch (t->move) {
        case MV_POP: {
            if (t->stage == 2) return 0;
            float typical = t->gold ? 0.9f : (t->kind == TK_STONE ? s_pace.up_time * 1.5f + 0.5f : s_pace.up_time) * 0.85f;
            return maxf(0.0f, typical - (t->age - t->peek));
        }
        case MV_RAIL: return (t->a < 0 ? t->pos.x + HOUSE_X0 - 0.15f : HOUSE_X0 - 0.15f - t->pos.x) / maxf(0.1f, fabsf(t->a));
        case MV_LEAP: {
            // time until it drops back below the crest
            float a = 0.5f * LEAP_G, b = -t->b, c = (WAVE_B2_TOP - 0.05f) - t->p0.y;
            float disc = b * b - 4 * a * c;
            float tl = disc > 0 ? (-b + sqrtf(disc)) / (2 * a) : 0;
            return maxf(0, tl - t->age);
        }
        default: return 99;
    }
}

static int tgt_points(const Target* t) {
    if (t->jackpot) return 300;
    if (t->gold) return PTS_GOLD;
    switch (t->kind) {
        case TK_TIKI: return t->slot >= 0 && SLOTS[t->slot].row ? PTS_TIKI_BACK : PTS_TIKI;
        case TK_STONE: return PTS_STONE;
        case TK_DUCK: return PTS_DUCK;
        case TK_FISH: return PTS_FISH;
        case TK_LAMP: return PTS_LAMP;
        default: return 0;
    }
}

static void update_targets(void) {
    for (int i = 0; i < MAX_TGT; i++) {
        Target* t = &s_tgt[i];
        if (!t->used) continue;
        V3 prev = t->pos;
        t->age += DT;
        t->hit_t += DT;
        if (t->kind == TK_PUFFER) t->puff = approach(t->puff, t->dead ? 1.0f : 0.0f, t->dead ? 18.0f : 3.0f);
        switch (t->move) {
            case MV_POP: {
                const Slot* s = &SLOTS[t->slot];
                float goal = 0;
                if (t->stage == 0) {
                    goal = 0.4f;
                    if (t->age > t->peek) t->stage = 1;
                }
                if (t->stage == 1) {
                    goal = 1;
                    if (t->age > t->peek + t->life || (t->dead && t->hit_t > 0.7f)) t->stage = 2;
                }
                if (t->stage == 2) goal = -0.08f;
                // a crisp spring with only a touch of overshoot
                t->rise_v += ((goal - t->rise) * 760.0f - t->rise_v * 36.0f) * DT;
                t->rise += t->rise_v * DT;
                t->pos = V(s->x, lerpf(s->hide_y, s->up_y, t->rise), s->z);
                t->rock = sinf(t->age * 2.0f + i) * 0.04f;
                if (t->stage == 2 && t->rise < -0.02f) {
                    tgt_free(t);
                    continue;
                }
                break;
            }
            case MV_RAIL:
                t->pos = tgt_future(t, 0);
                t->rock = sinf(t->age * 5.0f + t->c) * 0.08f;
                if (fabsf(t->pos.x) > RAIL_END + 0.1f) {
                    tgt_free(t);
                    continue;
                }
                break;
            case MV_LEAP: {
                t->pos = tgt_future(t, 0);
                float vy = t->b - LEAP_G * t->age;
                t->rock = atan2f(vy, fabsf(t->a)) * 0.8f;
                if (t->age > 0.1f && t->pos.y < t->p0.y) {
                    tgt_free(t);
                    continue;
                }
                // it breaks the surface where the front crest hides it from the counter
                const float crest = 1.52f;
                bool up = prev.y < crest && t->pos.y >= crest, down = prev.y >= crest && t->pos.y < crest;
                if (t->age > 0.03f && (up || down)) {
                    fxb(FX_SPLASH, V(t->pos.x, crest, FISH_Z - 0.1f), 7, 2.0f, C_FOAM, 0.13f);
                    sfx_play(SFX_SPLASH_SMALL, 0.3f, rf(0.9f, 1.1f), pan_of(t->pos));
                }
                break;
            }
            case MV_SWING: {
                t->len = approach(t->len, t->len_goal, 4.0f);
                t->a = approach(t->a, t->a_goal, 1.5f);
                float th = t->a * sinf(t->b * t->age + t->c);
                t->pos = v3_add(t->p0, V(t->len * sinf(th), -t->len * cosf(th), 0));
                t->rock = th;
                break;
            }
        }
        t->vel = v3_scale(v3_sub(t->pos, prev), 1.0f / DT);
        t->vis = tgt_hittable(t) ? t->vis + DT : 0;
    }
}

// ---------------------------------------------------------------- wheel

static void wheel_reset(void) {
    memset(&s_wheel, 0, sizeof s_wheel);
    for (int i = 0; i < N_SEGS; i++) s_wheel.seg[i] = true;
    s_wheel.spd = 0.4f;
}

static V3 wedge_center(int i, float ang) {
    float a = ang + (i + 0.5f) * TAU_F / N_SEGS, r = (WHEEL_R0 + WHEEL_R) * 0.5f;
    return V(cosf(a) * r, WHEEL_Y + sinf(a) * r, WHEEL_Z - 0.06f);
}

static int wheel_seg_at(V3 p, float* rad) {
    float dx = p.x, dy = p.y - WHEEL_Y;
    *rad = sqrtf(dx * dx + dy * dy);
    float a = fmodf(atan2f(dy, dx) - s_wheel.ang, TAU_F);
    if (a < 0) a += TAU_F;
    return clampi((int)(a / (TAU_F / N_SEGS)), 0, N_SEGS - 1);
}

static void update_wheel(void) {
    float want = s_phase == PH_PLAY ? s_pace.wheel_spd : 0.3f;
    s_wheel.spd = approach(s_wheel.spd, want, 1.2f);
    s_wheel.ang = fmodf(s_wheel.ang + s_wheel.spd * DT, TAU_F);
    s_wheel.wobble = approach(s_wheel.wobble, 0, 6.0f);
    int alive = 0;
    for (int i = 0; i < N_SEGS; i++) {
        s_wheel.pop[i] = approach(s_wheel.pop[i], 0, 8.0f);
        if (s_wheel.seg[i]) {
            alive++;
            continue;
        }
        s_wheel.regrow[i] -= DT;
        if (s_wheel.regrow[i] <= 0) {
            s_wheel.seg[i] = true;
            s_wheel.pop[i] = 1;
            sfx_play(SFX_POP, 0.25f, 1.3f, 0);
        }
    }
    if (alive == 0 && s_wheel.refill <= 0) s_wheel.refill = 1.0f;
    if (s_wheel.refill > 0) {
        s_wheel.refill -= DT;
        if (s_wheel.refill <= 0) {
            for (int i = 0; i < N_SEGS; i++) {
                s_wheel.seg[i] = true;
                s_wheel.pop[i] = 1;
            }
            sfx_play(SFX_RING, 0.6f, 1.0f, 0);
            fxb(FX_STAR, V(0, WHEEL_Y, WHEEL_Z - 0.2f), 10, 2.6f, rgb(255, 230, 170), 0.26f);
        }
    }
}

// ---------------------------------------------------------------- aiming

typedef struct { V3 p; int surf, tgt, lane; } Aim;

static bool ray_sphere(V3 o, V3 d, V3 c, float r, float* t) {
    V3 oc = v3_sub(o, c);
    float b = v3_dot(oc, d), cc = v3_dot(oc, oc) - r * r, disc = b * b - cc;
    if (disc < 0) return false;
    float s = -b - sqrtf(disc);
    if (s < 0) return false;
    *t = s;
    return true;
}

static bool ray_box(V3 o, V3 d, V3 lo, V3 hi, float* t) {
    float t0 = 0, t1 = 1e9f;
    float os[3] = {o.x, o.y, o.z}, ds[3] = {d.x, d.y, d.z}, ls[3] = {lo.x, lo.y, lo.z}, hs[3] = {hi.x, hi.y, hi.z};
    for (int k = 0; k < 3; k++) {
        if (fabsf(ds[k]) < 1e-6f) {
            if (os[k] < ls[k] || os[k] > hs[k]) return false;
            continue;
        }
        float a = (ls[k] - os[k]) / ds[k], b = (hs[k] - os[k]) / ds[k];
        if (a > b) {
            float tmp = a;
            a = b;
            b = tmp;
        }
        t0 = maxf(t0, a);
        t1 = minf(t1, b);
        if (t0 > t1) return false;
    }
    *t = t0;
    return true;
}

static Aim aim_pick(float ux, float uy) {
    V3 o = s_vplay.eye, d = view_ray(&s_vplay, ux, uy);
    Aim a = {ZERO, SURF_SKY, -1, -1};
    float best = 1e9f, t;
    for (int i = 0; i < MAX_TGT; i++) {
        Target* g = &s_tgt[i];
        if (!g->used || g->dead || (g->move == MV_POP && g->rise < 0.3f)) continue;
        if (ray_sphere(o, d, g->pos, g->r, &t) && t < best) {
            best = t;
            a.surf = SURF_TARGET;
            a.tgt = i;
        }
    }
    if (fabsf(d.z) > 1e-4f) {
        float tz = (WHEEL_Z - 0.06f - o.z) / d.z;
        V3 p = v3_add(o, v3_scale(d, tz));
        float r = sqrtf(p.x * p.x + (p.y - WHEEL_Y) * (p.y - WHEEL_Y));
        if (tz > 0 && tz < best && r < WHEEL_R + 0.1f) {
            best = tz;
            a.surf = SURF_WHEEL;
            a.tgt = -1;
        }
    }
    static const float boxes[][6] = {
        {-6.4f, -0.2f, -1.2f, 6.4f, FLOOR_Y, BOARD_Z},
        {-5.7f, 0, -1.05f, 5.7f, COUNTER_H, -0.55f},
        {-5.85f, 0, BOARD_A_Z - 0.04f, 5.85f, BOARD_A_TOP, BOARD_A_Z + 0.04f},
        {-5.85f, 0, RISER_B_Z0, 5.85f, WAVE_B1_TOP, WAVE_B1_Z + 0.06f},
        {-5.85f, 0, WAVE_B2_Z, 5.85f, WAVE_B2_TOP, WAVE_B2_Z + 0.08f},
        {-5.85f, 0, RISER_C_Z0, 5.85f, LIP_C_TOP, RISER_C_Z1},
        {-5.85f, 0, BOARD_Z - 0.05f, 5.85f, BOARD_TOP, BOARD_Z + 0.08f},
        {5.8f, 0, FRONT_Z, 5.95f, SIDE_H, BOARD_Z},
        {-5.95f, 0, FRONT_Z, -5.8f, SIDE_H, BOARD_Z},
        {-0.12f, 0, WHEEL_Z + 0.12f, 0.12f, WHEEL_Y, WHEEL_Z + 0.36f},
        {HOUSE_X0, RISER_B_TOP, 2.1f, HOUSE_X1, 2.8f, 3.24f},
        {-HOUSE_X1, RISER_B_TOP, 2.1f, -HOUSE_X0, 2.8f, 3.24f},
    };
    for (int i = 0; i < ARRAY_LEN(boxes); i++) {
        if (ray_box(o, d, V(boxes[i][0], boxes[i][1], boxes[i][2]), V(boxes[i][3], boxes[i][4], boxes[i][5]), &t) && t < best) {
            best = t;
            a.surf = SURF_SOLID;
            a.tgt = -1;
        }
    }
    // leading a mover means pointing at empty space: land on that mover's lane so the lead counts
    // only when the ray found nothing to hit, and the closest lane by how far ahead you led
    float lane_best = 1;
    for (int i = 0; i < MAX_TGT && (a.surf == SURF_SOLID || a.surf == SURF_SKY); i++) {
        Target* g = &s_tgt[i];
        if (!g->used || g->dead || g->move == MV_POP || fabsf(d.z) < 1e-4f) continue;
        float tz = (g->pos.z - o.z) / d.z;
        if (tz <= 0 || (a.surf == SURF_SOLID && tz >= best)) continue;
        V3 q = v3_add(o, v3_scale(d, tz));
        float reach_x = g->move == MV_RAIL ? fabsf(g->a) * 0.9f + 0.45f : g->move == MV_LEAP ? fabsf(g->a) * 0.8f + 0.45f : 0.8f;
        float reach_y = g->move == MV_RAIL ? 0.4f : g->move == MV_LEAP ? 0.9f : 0.45f;
        float n = fabsf(q.x - g->pos.x) / reach_x + fabsf(q.y - g->pos.y) / reach_y;
        if (n < lane_best) {
            lane_best = n;
            best = tz;
            a.lane = i;
        }
    }
    if (a.lane >= 0) a.surf = SURF_SKY;
    if (a.surf == SURF_SKY && a.lane < 0) best = clampf(fabsf(d.z) > 1e-4f ? (BOARD_Z + 2.5f - o.z) / d.z : 20, 1, 40);
    if (a.surf != SURF_SKY) a.lane = -1;
    a.p = v3_add(o, v3_scale(d, best));
    return a;
}

// ---------------------------------------------------------------- scoring

static int mult_for(int streak) { return streak < 4 ? 1 : streak < 9 ? 2 : MAX_MULT; }

static void combo_record(int len) {
    if (len <= 0) return;
    int b = len <= 2 ? 0 : len <= 5 ? 1 : len <= 9 ? 2 : len <= 14 ? 3 : len <= 19 ? 4 : 5;
    s_combo_hist[b]++;
}

static void streak_break(int pl, V3 at) {
    Player* P = &s_pl[pl];
    combo_record(P->streak);
    if (P->streak >= 3) {
        P->break_t = 0;
        P->last_mult = P->mult;
        if (P->streak >= 6) sfx_play(SFX_AWW, (P->streak >= 10 ? 0.6f : 0.35f) * loud(P), 1.0f, pan_of(at));
    }
    P->streak = 0;
    P->mult = 1;
}

static void count_event(int pl, int ck) {
    if (!s_ladder) return;
    const Stage* st = &STAGES[s_stage];
    if (st->kind == G_COUNT && st->count_kind == ck) s_pl[pl].counted++;
}

static void award(int pl, int base, V3 at, bool big) {
    Player* P = &s_pl[pl];
    int m = base >= 300 ? 1 : P->mult * s_pace.pts_mult;
    int pts = base * m;
    P->score += pts;
    P->hits++;
    P->streak++;
    if (P->streak > P->best_streak) P->best_streak = P->streak;
    if (P->streak > P->stage_best) P->stage_best = P->streak;
    int nm = mult_for(P->streak);
    // the points as banked: "+45 x3" read as three times 45. the streak chip carries the multiplier
    char buf[12];
    snprintf(buf, sizeof buf, "+%d", pts % 100000);
    popup_at(v3_add(at, V(0, 0.42f, 0)), buf, big ? C_GOLD : color_lerp(PLAYER_COLORS[pl], WHITE, 0.15f), big ? rgb(84, 48, 8) : C_INK, big);
    // the coin pitch climbs with the streak so a hot run sounds hot.
    sfx_play(SFX_COIN, 0.5f * loud(P), 1.0f + 0.035f * minf(P->streak, 15), pan_of(at));
    if (nm > P->mult) {
        P->mult = nm;
        P->mult_pop = 1;
        sfx_play(SFX_COMBO, 0.65f * loud(P), 0.9f + 0.08f * nm, pan_of(at));
        if (nm == MAX_MULT) sfx_play(SFX_VOICE_YAY, 0.5f, peb_voice(&s_set.peb[pl]), pan_of(at));
        P->mood = FACE_GRIN;
        P->mood_t = 1.2f;
    } else if (P->mood_t <= 0.2f) {
        P->mood = FACE_HAPPY;
        P->mood_t = 0.6f;
    }
}

static void penalize(int pl, V3 at) {
    Player* P = &s_pl[pl];
    P->score = P->score > PTS_PUFFER ? P->score - PTS_PUFFER : 0;
    P->puffs++;
    streak_break(pl, at);
    char buf[16];
    snprintf(buf, sizeof buf, "-%d", PTS_PUFFER);
    popup_at(v3_add(at, V(0, 0.5f, 0)), buf, rgb(214, 170, 250), rgb(52, 22, 84), true);
    sfx_play(SFX_BOING, 0.9f, 0.8f, pan_of(at));
    sfx_play(SFX_VOICE_OOF, 0.6f, peb_voice(&s_set.peb[pl]), pan_of(at));
    P->mood = FACE_SURPRISED;
    P->mood_t = 1.0f;
    P->mood_anim = PEB_DIZZY;
    rumble(pl, 16);
    if (s_ladder && STAGES[s_stage].no_puff) s_stage_failed = true;
}

// ---------------------------------------------------------------- coconuts

static float flight_time(float dist, bool power) { return (0.3f + 0.032f * dist) * (power ? 0.62f : 1.0f); }

// flight time and arc height are measured from the middle of the counter so no seat lands
// its coconuts sooner just because it stands closer to the action
static V3 neutral_hand(void) { return V(0, 1.0f, PEB_Z + 0.2f); }

// straight in front of the player, not from the right hand: mirrored seats throw mirrored paths
static V3 hand_pos(int pl) {
    Player* P = &s_pl[pl];
    float up = P->charge * 0.25f;
    return v3_add(P->at, V(0, 1.0f + up, 0.2f - up * 0.6f));
}

// a coconut resting on the palm the thrower was last drawn with. for pictures only: the simulation
// keeps to hand_pos, so a match plays the same whether or not it is drawn
static bool palm(int pl, V3* out) {
    V3 w;
    if (!peb_hand_world(&s_set.peb[pl], L2W(s_pl[pl].at), 0, &w)) return false;
    *out = v3_add(mtx_apply(s_booth_inv, w), V(0, COCO_R * 0.8f, 0));
    return true;
}

static void do_throw(int pl, bool power) {
    Player* P = &s_pl[pl];
    Coco* c = NULL;
    for (int i = 0; i < MAX_COCO && !c; i++)
        if (!s_coco[i].used) c = &s_coco[i];
    if (!c) {
        s_coco_full++;
        return;
    }
    Aim a = aim_pick(P->x, P->y);
    s_coco_res[c - s_coco] = 0;
    s_coco_arrived[c - s_coco] = false;
    if (test_active()) {
        // the landing point must sit on the ray under the cursor, wherever the ray ended
        float ux, uy;
        bool vis = view_project(&s_vplay, a.p, &ux, &uy);
        test_expect(vis && fabsf(ux - P->x) < 1.5f && fabsf(uy - P->y) < 1.5f, "slot %d aim point off its ray (%.1f,%.1f vs %.1f,%.1f)", pl,
                    ux, uy, P->x, P->y);
    }
    memset(c, 0, sizeof *c);
    c->used = true;
    c->owner = pl;
    c->power = power;
    c->h = hand_pos(pl);
    c->p = a.p;
    c->surf = (u8)a.surf;
    c->aim_tgt = a.tgt >= 0 ? a.tgt : a.lane;
    c->aim_id = c->aim_tgt >= 0 ? s_tgt[c->aim_tgt].id : 0;
    c->intent = P->human && !P->bot ? TK_COUNT + 1 : s_ai[pl].last_kind;
    c->aim_kind = c->aim_tgt >= 0 ? s_tgt[c->aim_tgt].kind : a.surf == SURF_WHEEL ? TK_COUNT : -1;
    if (c->aim_kind >= 0) P->kind_throws[c->aim_kind]++;
    float dist = minf(v3_dist(neutral_hand(), c->p), 14.0f);
    c->dur = flight_time(dist, power);
    c->aim_seg = -1;
    if (a.surf == SURF_WHEEL) {
        float rad, keep = s_wheel.ang;
        s_wheel.ang += s_wheel.spd * c->dur;
        c->aim_seg = wheel_seg_at(a.p, &rad);
        s_wheel.ang = keep;
    }
    c->arc = (0.28f + 0.1f * minf(dist, 12)) * (power ? 0.4f : 1.0f);
    c->pos = c->h;
    V3 hand;
    if (palm(pl, &hand)) c->from = v3_sub(hand, c->h);
    c->spin = V(rf(6, 12), rf(-4, 4), rf(-6, 6));
    P->cd = THROW_CD;
    P->throws++;
    if (power) P->powers++;
    P->follow = 1;
    P->throw_t = 0;
    float pan = pan_of(c->h);
    sfx_play(SFX_THROW, (power ? 0.95f : 0.6f) * loud(P), power ? 0.8f : rf(1.0f, 1.1f), pan);
    if (power) {
        sfx_play(SFX_DASH, 0.45f, 1.2f, pan);
        fxb(FX_SPARK, c->h, 6, 2.6f, PLAYER_COLORS[pl], 0.12f);
        P->mood = FACE_SHOUT;
        P->mood_t = 0.45f;
    }
    if (P->mood_anim == PEB_DIZZY) P->mood_anim = PEB_IDLE;
}

// coconuts still flying at a target someone else just knocked out don't count as misses
static void mark_stolen(const Target* t, int by) {
    for (int i = 0; i < MAX_COCO; i++) {
        Coco* c = &s_coco[i];
        if (c->used && c->owner != by && c->aim_id == t->id && c->aim_tgt == (int)(t - s_tgt)) c->aim_id = 0xffff;
    }
}

static void coco_halves(V3 at, V3 vel) {
    for (int k = -1; k <= 1; k += 2) {
        V3 v = v3_add(v3_scale(vel, -0.12f), V(k * rf(1.2f, 2.0f), rf(2.0f, 3.0f), rf(-1.4f, -0.5f)));
        deb_spawn(s_m_half, at, v, 1.0f, WHITE, 1.2f);
    }
    fxb(FX_SPLASH, at, 8, 2.4f, rgb(250, 248, 240), 0.11f);
}

static void coco_resolved(const Coco* c) {
    s_coco_res[c - s_coco]++;
    s_resolved_frame[c->owner]++;
}

static void coco_hit_target(Coco* c, Target* t, V3 at) {
    int pl = c->owner;
    coco_resolved(c);
    Player* P = &s_pl[pl];
    V3 tp = t->pos;
    float pan = pan_of(tp);
    coco_halves(at, c->vel);
    if (t->kind == TK_PUFFER) {
        t->dead = true;
        t->hit_t = 0;
        mark_stolen(t, pl);
        penalize(pl, tp);
        fxb(FX_PUFF, tp, 8, 1.8f, rgb(200, 184, 226), 0.45f);
        kick(tp, 0.12f, 3);
        return;
    }
    P->kind_hits[t->kind]++;
    int dmg = c->power ? 3 : 1;
    if ((t->kind == TK_STONE || t->jackpot) && t->hp > dmg) {
        t->hp -= dmg;
        t->hit_t = 0;
        award(pl, t->jackpot ? 10 : PTS_CHIP, tp, t->jackpot);
        sfx_play(SFX_HIT, 0.9f, 0.7f, pan);
        sfx_play(SFX_BUMP, 0.5f, 1.4f, pan);
        chunks(at, 4, rgb(150, 156, 164), rgb(110, 116, 126), 2.4f, false);
        fxb(FX_PUFF, at, 4, 1.3f, rgb(214, 216, 220), 0.32f);
        kick(tp, 0.05f, 2);
        rumble(pl, 5);
        return;
    }
    mark_stolen(t, pl);
    bool big = t->gold || t->kind == TK_STONE;
    award(pl, tgt_points(t), tp, t->gold);
    P->breaks++;
    count_event(pl, t->kind);
    if (t->gold) {
        P->golds++;
        count_event(pl, CK_GOLD);
    }
    GXColor ca, cb;
    bool splinter = false;
    switch (t->kind) {
        case TK_TIKI: ca = t->gold ? C_GOLD : rgb(170, 110, 66); cb = t->gold ? rgb(255, 236, 160) : rgb(112, 70, 42); splinter = true; break;
        case TK_STONE: ca = rgb(140, 146, 154); cb = rgb(96, 130, 74); break;
        case TK_DUCK: ca = t->gold ? C_GOLD : rgb(150, 136, 118); cb = t->gold ? rgb(255, 236, 160) : rgb(38, 96, 72); splinter = true; break;
        case TK_FISH: ca = t->gold ? C_GOLD : rgb(176, 198, 206); cb = C_TEAL; break;
        default: ca = LAMP_COLS[t->slot & 3]; cb = C_BRASS; break;
    }
    chunks(at, t->kind == TK_STONE ? 11 : 7, ca, cb, t->kind == TK_STONE ? 3.8f : 3.0f, splinter);
    fxb(FX_STAR, tp, t->gold ? 14 : 5, t->gold ? 3.6f : 2.6f, t->gold ? rgb(255, 226, 140) : rgb(255, 248, 230), t->gold ? 0.36f : 0.24f);
    fxb(FX_PUFF, tp, 5, 1.5f, rgba(245, 238, 225, 200), 0.42f);
    if (t->kind == TK_LAMP) fxb(FX_SPARK, tp, 12, 3.6f, rgb(255, 210, 140), 0.14f);
    if (t->kind == TK_DUCK || t->kind == TK_FISH) {
        // knocked off its perch: the body tumbles away backwards
        Debris* d = deb_spawn(t->kind == TK_DUCK ? s_m_duck[t->gold] : s_m_fish[t->gold], tp, V(c->vel.x * 0.12f, rf(2.4f, 3.2f), rf(1.2f, 2.0f)),
                              1.0f, WHITE, 0.95f);
        if (d) {
            d->rot = V(0, t->a < 0 ? PI_F : 0, 0);
            d->spin = V(rf(8, 12), rf(-2, 2), rf(-2, 2));
            d->floor = -3;
        }
    }
    sfx_play(SFX_HIT, 0.8f * loud(P), rf(0.95f, 1.05f), pan);
    sfx_play(SFX_BREAK, (big ? 1.0f : 0.65f) * loud(P), t->kind == TK_STONE ? 0.75f : rf(0.95f, 1.15f), pan);
    if (t->gold) {
        sfx_play(SFX_SPARKLE, 1.0f, 1.0f, pan);
        sfx_play(SFX_CHEER, 0.85f, 1.0f, pan);
        s_flash = 0.7f;
        s_cheer_t = 2.0f;
        P->mood = FACE_GRIN;
        P->mood_t = 1.5f;
        P->mood_anim = PEB_CHEER;
        P->hop_t = 0;
        kick(tp, 0.28f, 5);
        rumble(pl, 14);
        if (test_active() && !s_shot_gold) s_shot_gold_at = 8;
    } else if (t->kind == TK_STONE) {
        kick(tp, 0.2f, 4);
        rumble(pl, 10);
        sfx_play(SFX_BUMP, 0.8f, 0.8f, pan);
    } else {
        kick(tp, c->power ? 0.1f : 0.05f, c->power ? 3 : 0);
        rumble(pl, c->power ? 8 : 4);
    }
    tgt_free(t);
}

static void coco_hit_wedge(Coco* c, int seg, V3 at) {
    int pl = c->owner;
    coco_resolved(c);
    bool gold = seg == 0;
    V3 wc = wedge_center(seg, s_wheel.ang);
    s_wheel.seg[seg] = false;
    s_wheel.regrow[seg] = 6.5f;
    for (int i = 0; i < MAX_COCO; i++)
        if (s_coco[i].used && s_coco[i].owner != pl && s_coco[i].aim_seg == seg) s_coco[i].aim_id = 0xffff;
    s_wheel.wobble = 1;
    coco_halves(at, c->vel);
    s_pl[pl].kind_hits[TK_COUNT]++;
    award(pl, gold ? PTS_WEDGE_GOLD : PTS_WEDGE, wc, gold);
    s_pl[pl].breaks++;
    if (gold) count_event(pl, CK_WEDGE_GOLD);
    Debris* d = deb_spawn(s_m_wedge, V(0, WHEEL_Y, WHEEL_Z - 0.06f), V(wc.x * 1.5f, rf(1.8f, 2.6f), rf(0.6f, 1.2f)), 1.0f, WEDGE_COLS[seg], 1.0f);
    if (d) {
        d->rot = V(0, 0, s_wheel.ang + seg * TAU_F / N_SEGS);
        d->spin = V(rf(-4, 4), rf(-2, 2), rf(-6, 6));
        d->floor = -3;
    }
    fxb(FX_STAR, wc, gold ? 10 : 4, 2.6f, gold ? rgb(255, 226, 140) : rgb(255, 248, 230), 0.24f);
    sfx_play(SFX_HIT, 0.7f, 1.1f, pan_of(wc));
    sfx_play(SFX_BREAK, 0.55f, 1.25f, pan_of(wc));
    kick(wc, gold ? 0.12f : 0.05f, gold ? 3 : 0);
    rumble(pl, gold ? 8 : 4);
}

static void coco_miss(Coco* c, V3 at, bool sea) {
    int pl = c->owner;
    coco_resolved(c);
    if (c->aim_id == 0xffff) {
        s_pl[pl].stolen++;
    } else {
        s_pl[pl].misses++;
        s_pl[pl].miss_by[clampi(c->intent, 0, TK_COUNT + 1)]++;
        streak_break(pl, at);
    }
    if (sea) {
        fx_burst(FX_SPLASH, L2W(V(at.x, -0.05f, at.z)), 12, 2.8f, C_FOAM, 0.18f);
        sfx_play(SFX_SPLASH, 0.45f, 1.0f, pan_of(at));
    } else {
        sfx_play(SFX_LAND, 0.5f, rf(0.9f, 1.1f), pan_of(at));
        fxb(FX_PUFF, at, 3, 0.9f, rgba(232, 222, 200, 190), 0.28f);
        deb_spawn(s_m_coco, at, V(c->vel.x * 0.2f, rf(1.4f, 2.0f), -fabsf(c->vel.z) * 0.15f - 0.5f), 1.0f, WHITE, 1.0f);
    }
}

static bool coco_collide(Coco* c, V3 p) {
    for (int i = 0; i < MAX_TGT; i++) {
        Target* t = &s_tgt[i];
        if (!tgt_hittable(t)) continue;
        // no penalty for a pufferfish that only happened to be on the way to something else
        if (t->kind == TK_PUFFER && !c->ballistic && c->t < c->dur * 0.8f && c->aim_id != t->id) continue;
        if (v3_dist(p, t->pos) < t->r + COCO_R * 0.7f) {
            coco_hit_target(c, t, p);
            return true;
        }
    }
    if (fabsf(p.z - (WHEEL_Z - 0.06f)) < COCO_R + 0.05f) {
        float rad;
        int seg = wheel_seg_at(p, &rad);
        if (rad < WHEEL_R + COCO_R * 0.4f && rad > WHEEL_R0 - 0.05f && s_wheel.seg[seg]) {
            coco_hit_wedge(c, seg, p);
            return true;
        }
    }
    return false;
}

static void update_cocos(void) {
    // a fixed slot order would always let the same coconut win a same-frame tie
    static u8 order[MAX_COCO];
    for (int k = 0; k < MAX_COCO; k++) order[k] = (u8)k;
    for (int k = MAX_COCO - 1; k > 0; k--) {
        int j = rng_int(&s_rng, k + 1);
        u8 tmp = order[k];
        order[k] = order[j];
        order[j] = tmp;
    }
    for (int k = 0; k < MAX_COCO; k++) {
        int i = order[k];
        Coco* c = &s_coco[i];
        if (!c->used) continue;
        float t0 = c->t;
        c->t += DT;
        bool done = false;
        if (!c->ballistic) {
            for (int s = 1; s <= 3 && !done; s++) {
                float u = saturate((t0 + (c->t - t0) * s / 3.0f) / c->dur);
                V3 p = v3_lerp(c->h, c->p, u);
                p.y += 4 * c->arc * u * (1 - u);
                V3 v = v3_scale(v3_sub(c->p, c->h), 1.0f / c->dur);
                v.y += 4 * c->arc * (1 - 2 * u) / c->dur;
                c->vel = v;
                c->pos = p;
                if (coco_collide(c, p)) {
                    done = true;
                    break;
                }
                if (u >= 1) {
                    if (!s_coco_arrived[i]) {
                        s_coco_arrived[i] = true;
                        test_expect(v3_dist(p, c->p) < 0.01f, "coconut %d landed %.3f from its aim point", i, v3_dist(p, c->p));
                    }
                    if (c->surf == SURF_SOLID) {
                        coco_miss(c, p, false);
                        done = true;
                    } else {
                        c->ballistic = true;
                    }
                    break;
                }
            }
        } else {
            float g = 8 * c->arc / (c->dur * c->dur);
            // a miss falls away along the middle seat's line. keeping the thrower's sideways speed let
            // the outer seats sweep a wider strip behind the target and win more often
            c->vel.x = approach(c->vel.x, c->p.x / c->dur, 30.0f);
            for (int s = 0; s < 2 && !done; s++) {
                c->vel.y -= g * DT * 0.5f;
                c->pos = v3_add(c->pos, v3_scale(c->vel, DT * 0.5f));
                if (coco_collide(c, c->pos)) done = true;
            }
            if (!done) {
                float fl = floor_at(c->pos.z);
                bool outside = fabsf(c->pos.x) > BOOTH_HW + 0.3f || c->pos.z > BOARD_Z;
                if (!outside && c->pos.y < fl + COCO_R) {
                    coco_miss(c, V(c->pos.x, fl + COCO_R, c->pos.z), false);
                    done = true;
                } else if ((outside && c->pos.y < -0.2f) || c->t > 3.5f) {
                    coco_miss(c, c->pos, outside);
                    done = true;
                }
            }
        }
        if (done) {
            test_expect(s_coco_res[i] == 1, "coconut %d resolved %d times", i, s_coco_res[i]);
            c->used = false;
        }
    }
}

static void update_debris(void) {
    for (int i = 0; i < MAX_DEB; i++) {
        Debris* d = &s_deb[i];
        if (!d->used) continue;
        d->t += DT;
        if (d->t > d->life) {
            d->used = false;
            continue;
        }
        d->vel.y -= 11.0f * DT;
        d->pos = v3_add(d->pos, v3_scale(d->vel, DT));
        d->rot = v3_add(d->rot, v3_scale(d->spin, DT));
        if (d->pos.y < d->floor && d->vel.y < 0 && d->bounces < 2) {
            d->pos.y = d->floor;
            d->vel = V(d->vel.x * 0.6f, -d->vel.y * 0.35f, d->vel.z * 0.6f);
            d->spin = v3_scale(d->spin, 0.5f);
            d->bounces++;
        }
    }
}

// ---------------------------------------------------------------- pacing and director

static void pace_versus(Pace* p) {
    float k = s_clock / PLAY_TIME;
    int w = s_wave;
    p->pop_max = 2 + (int)(k * 3.2f) + (s_rush ? 2 : 0);
    p->pop_gap = lerpf(0.5f, 0.22f, k);
    p->up_time = lerpf(2.3f, 1.3f, k);
    p->p_stone = w == 0 ? 0 : 0.15f;
    p->p_gold = w == 4 ? 0.24f : 0.035f;
    p->p_puff = w < 2 ? 0 : 0.08f;
    p->back_row = true;
    p->duck_gap = lerpf(1.75f, 0.85f, k);
    p->duck_speed = lerpf(1.2f, 2.3f, k);
    p->p_duck_puff = w >= 2 ? 0.09f : 0;
    p->p_duck_gold = w == 4 ? 0.2f : 0.015f;
    p->fish_gap = w >= 1 ? lerpf(2.2f, 0.9f, k) : 0;
    p->p_fish_puff = w >= 3 ? 0.1f : 0;
    p->p_fish_gold = w == 4 ? 0.22f : 0.02f;
    p->lamp_amp = 0.22f + 0.3f * k;
    p->lamp_freq = 1.7f + 0.9f * k;
    p->wheel_spd = (s_rush ? 2.0f : lerpf(0.55f, 1.6f, k)) * ((w & 1) ? -1.0f : 1.0f);
    p->pts_mult = s_rush ? 2 : 1;
    float dens = 0.7f + 0.15f * s_n;
    p->pop_max += s_n > 2 ? s_n - 2 : 0;
    p->pop_gap /= dens;
    p->duck_gap /= dens;
    p->fish_gap /= dens;
}

static void versus_waves(void) {
    int wave = s_clock < 12 ? 0 : s_clock < 25 ? 1 : s_clock < 38 ? 2 : s_clock < RUSH_AT ? 3 : 4;
    if (wave == s_wave) return;
    s_wave = wave;
    if (wave == 1) {
        announce("Stone tikis take three hits. Hold [A] for a power throw.", false);
        // the free spot nearest the middle, so the one being talked about always shows up
        static const u8 near[N_SLOTS] = {2, 1, 3, 6, 7, 0, 4, 5, 8};
        for (int k = 0; k < N_SLOTS; k++)
            if (s_slot_tgt[near[k]] < 0) {
                spawn_pop(near[k], TK_STONE, false, 3.2f);
                break;
            }
    } else if (wave == 2) {
        announce("Pufferfish cost points. Don't hit them.", false);
        spawn_rail(TK_PUFFER, false, 1.6f);
    } else if (wave == 3) {
        announce("Picking up speed", false);
    } else if (wave == 4) {
        s_rush = true;
        s_jackpot_done = false;
        announce("Golden Rush  \xb7  double points", true);
        sfx_play(SFX_FANFARE, 1.0f, 1.0f, 0);
        sfx_play(SFX_CHEER, 0.7f, 1.0f, 0);
        s_cheer_t = 2.5f;
    }
}

#define JACKPOT_SLOT 2

// the middle of the front row is kept free for it from the start of the rush; whatever still stands
// there ducks down first. returns false until it is up
static bool spawn_jackpot(void) {
    if (s_slot_tgt[JACKPOT_SLOT] >= 0) {
        s_tgt[s_slot_tgt[JACKPOT_SLOT]].stage = 2;
        return false;
    }
    spawn_pop(JACKPOT_SLOT, TK_TIKI, true, 4.5f);
    if (s_slot_tgt[JACKPOT_SLOT] < 0) return false;
    Target* t = &s_tgt[s_slot_tgt[JACKPOT_SLOT]];
    t->jackpot = true;
    t->hp = 3;
    t->r = 0.5f;
    t->peek = 0;
    t->stage = 1;
    announce("Jackpot tiki: 300 to whoever cracks it", true);
    sfx_play(SFX_FANFARE, 0.8f, 1.1f, 0);
    return true;
}

static void director(void) {
    const Pace* p = &s_pace;
    bool saved = !s_ladder && s_rush && !s_jackpot_done;
    if (saved && s_clock >= 53.5f) s_jackpot_done = spawn_jackpot();
    float k = s_ladder ? 0.5f : s_clock / PLAY_TIME;
    for (int i = 0; i < N_SLOTS; i++) s_slot_cd[i] -= DT;
    s_pop_t -= DT;
    int up = 0;
    for (int i = 0; i < N_SLOTS; i++) up += s_slot_tgt[i] >= 0;
    if (p->pop_max > 0 && up < p->pop_max && s_pop_t <= 0) {
        for (int tries = 0; tries < 12; tries++) {
            int slot = rng_int(&s_rng, p->back_row ? N_SLOTS : 5);
            if (s_slot_tgt[slot] >= 0 || s_slot_cd[slot] > 0 || (saved && slot == JACKPOT_SLOT)) continue;
            float r = rng_f(&s_rng);
            int kind = TK_TIKI;
            bool gold = false;
            float upt = p->up_time * rf(0.85f, 1.15f);
            if (r < p->p_gold) {
                gold = true;
                upt = s_rush ? 1.1f : 0.95f;
            } else if (r < p->p_gold + p->p_stone) {
                kind = TK_STONE;
                upt = p->up_time * 1.5f + 0.5f;
            } else if (r < p->p_gold + p->p_stone + p->p_puff) {
                kind = TK_PUFFER;
                upt = rf(1.6f, 2.4f);
            }
            spawn_pop(slot, kind, gold, upt);
            break;
        }
        s_pop_t = p->pop_gap * rf(0.7f, 1.3f);
    }
    if (!s_ladder) {
        // the first gold appears early so everyone learns what it is
        s_gold_t -= DT;
        if (s_gold_t <= 0 && s_gold_t > -1) {
            for (int tries = 0; tries < 8; tries++) {
                int slot = rng_int(&s_rng, 5);
                if (s_slot_tgt[slot] < 0) {
                    spawn_pop(slot, TK_TIKI, true, 1.15f);
                    break;
                }
            }
            s_gold_t = -5;
        }
    }
    if (p->duck_gap > 0) {
        s_duck_t -= DT;
        if (s_duck_t <= 0) {
            float speed = p->duck_speed * rf(0.92f, 1.08f), r = rng_f(&s_rng);
            int kind = r < p->p_duck_puff ? TK_PUFFER : TK_DUCK;
            spawn_rail(kind, kind == TK_DUCK && rng_f(&s_rng) < p->p_duck_gold, speed);
            float gap = p->duck_gap * rf(0.8f, 1.25f);
            if (k > 0.6f && rng_f(&s_rng) < 0.3f) gap = 0.95f / speed;
            s_duck_t = gap;
        }
    }
    if (p->fish_gap > 0) {
        s_fish_t -= DT;
        if (s_fish_t <= 0) {
            int kind = rng_f(&s_rng) < p->p_fish_puff ? TK_PUFFER : TK_FISH;
            spawn_leap(kind, kind == TK_FISH && rng_f(&s_rng) < p->p_fish_gold, k);
            s_fish_t = p->fish_gap * rf(0.7f, 1.3f);
        }
    }
    for (int i = 0; i < N_LAMPS; i++) {
        if (s_lamp_tgt[i] >= 0) continue;
        s_lamp_cd[i] -= DT;
        if (s_lamp_cd[i] <= 0) spawn_lamp(i, false);
    }
}

// ---------------------------------------------------------------- challenge ladder

static int stage_progress(int* need) {
    const Stage* st = &STAGES[s_stage];
    Player* P = &s_pl[0];
    *need = st->need;
    switch (st->kind) {
        case G_SCORE: return P->score - s_run_total;
        case G_COUNT: return P->counted;
        case G_COMBO: return P->stage_best;
        default: return P->hits - P->hits0;
    }
}

static int stage_accuracy(void) {
    Player* P = &s_pl[0];
    int thr = (P->throws - P->throws0) - (P->stolen - P->stolen0);
    return thr > 0 ? (P->hits - P->hits0) * 100 / thr : 0;
}

static bool stage_goal_met(void) {
    const Stage* st = &STAGES[s_stage];
    if (st->kind == G_ACC) return s_pl[0].hits - s_pl[0].hits0 >= st->need2 && stage_accuracy() >= st->need;
    int need, have = stage_progress(&need);
    return have >= need;
}

static void clear_board(void) {
    memset(s_tgt, 0, sizeof s_tgt);
    memset(s_coco, 0, sizeof s_coco);
    for (int i = 0; i < N_SLOTS; i++) {
        s_slot_tgt[i] = -1;
        s_slot_cd[i] = 0;
    }
    for (int i = 0; i < N_LAMPS; i++) s_lamp_tgt[i] = -1;
    wheel_reset();
}

static void stage_begin(int n, bool retry) {
    s_stage = clampi(n, 0, N_STAGES - 1);
    const Stage* st = &STAGES[s_stage];
    s_pace = st->pace;
    s_len = st->time;
    s_clock = 0;
    s_play_frames = 0;
    s_stage_won = s_stage_failed = false;
    s_phase = PH_INTRO;
    s_pt = 0;
    s_pop_t = 0.3f;
    s_duck_t = 0.4f;
    s_fish_t = 0.8f;
    // what is still out leaves by itself, missing lanterns and wedges come back
    for (int i = 0; i < N_LAMPS; i++) {
        if (s_lamp_tgt[i] < 0) {
            spawn_lamp(i, false);
            continue;
        }
        Target* t = &s_tgt[s_lamp_tgt[i]];
        float ph = t->b * t->age + t->c;
        t->a_goal = s_pace.lamp_amp + rf(0, 0.08f);
        t->b = s_pace.lamp_freq + rf(-0.15f, 0.15f);
        t->c = ph - t->b * t->age;
    }
    for (int i = 0; i < N_SEGS; i++)
        if (!s_wheel.seg[i]) {
            s_wheel.seg[i] = true;
            s_wheel.pop[i] = 1;
        }
    Player* P = &s_pl[0];
    // a missed try banks nothing, or failing on purpose would pay better than clearing
    if (retry) P->score = s_prev_score[0] = s_run_total;
    s_run_total = P->score;
    P->counted = 0;
    P->streak = 0;
    P->mult = 1;
    P->stage_best = 0;
    P->hits0 = P->hits;
    P->throws0 = P->throws;
    P->stolen0 = P->stolen;
    test_log("toss ladder: stage %d '%s' (%s) total %d", s_stage + 1, st->name, st->goal, P->score);
}

// ---------------------------------------------------------------- cpu brain (also the autotest bot)

static float gauss(Brain* b) { return (rng_f(&b->rng) + rng_f(&b->rng) + rng_f(&b->rng) + rng_f(&b->rng) - 2.0f) * 1.73f; }
static float br(Brain* b, float lo, float hi) { return rng_range(&b->rng, lo, hi); }

static void brain_init(int i, int skill, int style, u32 seed) {
    Brain* b = &s_ai[i];
    memset(b, 0, sizeof *b);
    // neighbouring seeds give an xorshift the same first moves: scramble them apart
    b->rng.s = (seed * 2654435761u + 1) ^ ((u32)(i + 1) * 3266489917u);
    for (int k = 0; k < 8; k++) rng_u32(&b->rng);
    b->k = &SKILLS[clampi(skill, 0, 2)];
    b->style = style;
    b->x = b->ox = b->gx = b->pgx = s_pl[i].x;
    b->y = b->oy = b->gy = b->pgy = s_pl[i].y;
    b->tgt = -1;
    b->greed = br(b, 0.9f, 1.15f);
    b->ph = br(b, 0, 50);
    b->wait = br(b, 0.15f, 0.5f);
    b->react = b->k->react + br(b, 0, 0.18f);
    b->tol_k = b->err_k = b->think_k = 1;
    if (s_pl[i].human) return;
    const StyleK* sk = &STYLE_K[style][clampi(skill, 0, 2)];
    b->tol_k = sk->tol;
    b->err_k = sk->err;
    b->think_k = sk->think;
}

// where the tracked target is now, after dt, and how it is moving
static bool brain_track(Brain* b, float dt, V3* now, V3* fut, V3* vel) {
    if (b->tgt >= WEDGE_PICK) {
        int seg = b->tgt - WEDGE_PICK;
        if (!s_wheel.seg[seg]) return false;
        *now = wedge_center(seg, s_wheel.ang);
        *fut = wedge_center(seg, s_wheel.ang + s_wheel.spd * dt);
        *vel = v3_scale(v3_sub(wedge_center(seg, s_wheel.ang + s_wheel.spd * 0.05f), *now), 20.0f);
        return true;
    }
    if (b->tgt < 0) return false;
    Target* t = &s_tgt[b->tgt];
    if (!t->used || t->id != b->tgt_id || t->dead || (t->move == MV_POP && t->stage == 2)) return false;
    *now = t->pos;
    *fut = tgt_future(t, dt);
    *vel = t->vel;
    return true;
}

static float style_value(const Brain* b, const Player* P, float value, bool gold, bool mover, bool stone) {
    switch (b->style) {
        case ST_SHARP: return powf(value, 1.2f) * 0.6f * (mover ? 1.1f : 1.0f);
        case ST_RAPID: return powf(value, 0.85f) * 1.5f;
        case ST_GOLD: return value * (gold ? 1.6f : stone ? 1.2f : 1.0f);
        default: return value * (P->mult >= 2 && mover ? 0.4f : 1.0f);
    }
}

// in the ladder, players chase the stage goal: matching targets matter, the rest is filler
static float goal_weight(const Target* t, int wedge) {
    if (!s_ladder) return 1;
    const Stage* st = &STAGES[s_stage];
    bool mover = wedge >= 0 || (t && t->move != MV_POP);
    if (st->kind == G_ACC || st->kind == G_COMBO) return mover ? 0.45f : 1.0f;
    if (st->kind != G_COUNT) return 1;
    bool match = wedge >= 0 ? (st->count_kind == CK_WEDGE_GOLD && wedge == 0)
                            : (st->count_kind == CK_GOLD ? t->gold : st->count_kind == t->kind);
    return match ? 6.0f : 0.2f;
}

static void brain_choose(int i) {
    Brain* b = &s_ai[i];
    const Skill* k = b->k;
    Player* P = &s_pl[i];
    bool charged = b->press && b->power;
    bool blunder = rng_f(&b->rng) < k->puff_p * (b->style == ST_RAPID ? 1.5f : 1.0f);
    float best = 0, base_t = b->style == ST_RAPID ? 0.15f : 0.35f;
    int pick = -1;
    u16 pick_id = 0;
    bool pick_power = false;
    for (int j = 0; j < MAX_TGT; j++) {
        Target* t = &s_tgt[j];
        float react = b->react * (b->style == ST_GOLD && t->gold ? 0.6f : 1.0f);
        if (!tgt_hittable(t) || t->vis < react) continue;
        bool puff = t->kind == TK_PUFFER;
        if (puff && !blunder) continue;
        float sx, sy;
        if (!view_project(&s_vplay, t->pos, &sx, &sy) || sx < 12 || sx > UI_W - 12 || sy < 12 || sy > UI_H - 90) continue;
        float pp = b->style == ST_RAPID ? 0 : b->style == ST_SHARP ? 1 : k->power_p;
        if (s_ladder && STAGES[s_stage].kind == G_COUNT && STAGES[s_stage].count_kind == TK_STONE) pp = 1;
        bool power = charged || (t->kind == TK_STONE && t->hp >= 2 && rng_f(&b->rng) < pp);
        float value = puff ? PTS_TIKI : t->kind == TK_STONE ? (power ? PTS_STONE : PTS_STONE / 3.0f + PTS_CHIP) : tgt_points(t);
        value = style_value(b, P, value, t->gold, t->move != MV_POP, t->kind == TK_STONE);
        float dpx = sqrtf((sx - b->x) * (sx - b->x) + (sy - b->y) * (sy - b->y));
        float t_aim = 0.1f + maxf(dpx / k->travel, P->cd) + (power && !charged ? CHARGE_WAIT + CHARGE_TIME : 0.05f);
        if (tgt_remaining(t) < t_aim + flight_time(v3_dist(neutral_hand(), t->pos), power) + 0.1f) continue;
        int contested = 0;
        for (int c = 0; c < MAX_COCO; c++)
            if (s_coco[c].used && s_coco[c].aim_tgt == j && s_coco[c].aim_id == t->id && !s_coco[c].ballistic) contested++;
        float score = value * b->greed * goal_weight(t, -1) / (t_aim + base_t);
        if (contested) score *= b->style == ST_RAPID ? 0.5f + 0.5f * k->contest : k->contest;
        score *= br(b, 0.75f, 1.25f);
        if (score > best) {
            best = score;
            pick = j;
            pick_id = t->id;
            pick_power = power;
        }
    }
    for (int s = 0; s < N_SEGS; s++) {
        if (!s_wheel.seg[s]) continue;
        float sx, sy;
        if (!view_project(&s_vplay, wedge_center(s, s_wheel.ang), &sx, &sy)) continue;
        float dpx = sqrtf((sx - b->x) * (sx - b->x) + (sy - b->y) * (sy - b->y));
        float t_aim = 0.1f + maxf(dpx / k->travel, P->cd) + 0.05f;
        float value = style_value(b, P, s == 0 ? PTS_WEDGE_GOLD : PTS_WEDGE, s == 0, true, false);
        float score = value * b->greed * goal_weight(NULL, s) / (t_aim + base_t) * br(b, 0.55f, 1.05f);
        if (score > best) {
            best = score;
            pick = WEDGE_PICK + s;
            pick_id = 0;
            pick_power = charged;
        }
    }
    if (pick < 0) {
        b->wait = br(b, 0.08f, 0.2f);
        return;
    }
    b->tgt = pick;
    b->tgt_id = pick_id;
    b->power = pick_power;
    b->ex = gauss(b) * k->err * b->err_k;
    b->ey = gauss(b) * k->err * b->err_k * 0.8f;
    b->lead = k->lead_mu + gauss(b) * k->lead_sd * b->err_k;
    b->react = k->react + br(b, 0, 0.18f);
}

static void brain_update(int i) {
    Brain* b = &s_ai[i];
    const Skill* k = b->k;
    Player* P = &s_pl[i];
    b->ph += DT;
    bool active = s_phase == PH_PLAY;
    V3 now, fut, vel;
    if (b->tgt != -1 && !brain_track(b, 0, &now, &fut, &vel)) {
        b->tgt = -1;
        b->wait = maxf(b->wait, (b->press && b->power) ? 0.05f : k->react * 0.5f + br(b, 0, 0.12f));
    }
    if (active && b->tgt == -1) {
        b->wait -= DT;
        if (b->wait <= 0) brain_choose(i);
    }
    float gx = b->gx, gy = b->gy;
    if (!active) {
        gx = UI_W * 0.5f + sinf(b->ph * 0.6f) * 90;
        gy = 190 + sinf(b->ph * 0.8f) * 30;
    } else if (b->tgt != -1 && brain_track(b, 0, &now, &fut, &vel)) {
        float to_release = b->press ? (b->power ? maxf(0, CHARGE_WAIT + CHARGE_TIME - P->hold_t) : 0.04f) : 0.12f;
        float T = flight_time(v3_dist(neutral_hand(), now), b->power) + to_release;
        brain_track(b, T, &now, &fut, &vel);
        V3 pred = v3_lerp(v3_add(now, v3_scale(vel, T)), fut, k->quality);
        V3 aim = v3_add(now, v3_scale(v3_sub(pred, now), b->lead));
        aim.x += b->ex;
        aim.y += b->ey;
        float sx, sy;
        if (view_project(&s_vplay, aim, &sx, &sy)) {
            gx = sx;
            gy = sy;
        }
        float decay = expf(-k->corr * DT);
        b->ex *= decay;
        b->ey *= decay;
    } else if (b->style == ST_GOLD) {
        // gold hunters loiter over the front row where golds pop up
        gx = approach(gx, UI_W * 0.5f + sinf(b->ph * 0.7f) * 140, 1.5f);
        gy = approach(gy, 255, 1.5f);
    }
    float gvx = (gx - b->pgx) / DT, gvy = (gy - b->pgy) / DT;
    if (fabsf(gx - b->pgx) > 30 || fabsf(gy - b->pgy) > 30) gvx = gvy = 0;
    gvx = clampf(gvx, -1500, 1500);
    gvy = clampf(gvy, -1500, 1500);
    b->pgx = b->gx = gx;
    b->pgy = b->gy = gy;
    float w = k->omega, z = k->zeta;
    b->vx += (w * w * (gx - b->x) + 2 * z * w * (gvx - b->vx)) * DT;
    b->vy += (w * w * (gy - b->y) + 2 * z * w * (gvy - b->vy)) * DT;
    float sp = sqrtf(b->vx * b->vx + b->vy * b->vy);
    if (sp > 2600) {
        b->vx *= 2600 / sp;
        b->vy *= 2600 / sp;
    }
    b->x += b->vx * DT;
    b->y += b->vy * DT;
    float tr = k->tremor;
    b->ox = clampf(b->x + sinf(b->ph * 7.3f) * tr + sinf(b->ph * 12.9f + 1.3f) * tr * 0.5f, 0, UI_W);
    b->oy = clampf(b->y + sinf(b->ph * 8.1f + 0.7f) * tr + sinf(b->ph * 14.3f) * tr * 0.5f, 0, UI_H);
    if (!active) {
        b->press = false;
        return;
    }
    float err = sqrtf((b->ox - gx) * (b->ox - gx) + (b->oy - gy) * (b->oy - gy)), tol = k->tol * b->tol_k;
    if (b->press) {
        b->held_t += DT;
        bool release = false;
        if (b->power) release = (P->charge >= 1.0f && b->tgt != -1 && err < tol * 1.2f) || b->held_t > 2.4f;
        else release = (b->held_t >= b->tap * DT && (err < tol || b->tgt == -1)) || b->held_t > 0.3f;
        if (release) {
            b->last_kind = b->tgt >= WEDGE_PICK ? TK_COUNT : b->tgt >= 0 ? s_tgt[b->tgt].kind : TK_COUNT + 1;
            b->press = b->power = false;
            b->tgt = -1;
            b->held_t = 0;
            b->wait = br(b, k->think_lo, k->think_hi) * b->think_k;
        }
    } else if (b->tgt != -1) {
        // rapid fire has the next one in the air the moment the arm is back
        bool ready = P->cd <= (b->power ? 0.3f : b->style == ST_RAPID ? 0.12f : 0.03f);
        if (ready && b->power) {
            b->press = true;
            b->held_t = 0;
        } else if (ready && err < tol * 1.6f && sp < k->travel * 0.8f) {
            b->press = true;
            b->held_t = 0;
            b->tap = 3 + rng_int(&b->rng, 4);
        }
    }
}

// ---------------------------------------------------------------- players

// mirrors hud_scores' chip row so each peb stands over its own chip
static float chip_w(int n) { return minf(184, (UI_W - 2 * UI_SAFE_X - 12 * (n - 1)) / n); }
static float chip_cx(int i, int n) {
    float cw = chip_w(n), total = n * cw + (n - 1) * 12;
    return UI_W * 0.5f - total * 0.5f + i * (cw + 12) + cw * 0.5f;
}

// a human whose remote drops out is covered by the cpu brain until it reconnects
static void watch_remote(int i) {
    Player* P = &s_pl[i];
    if (!P->human) return;
    bool lost = !g_pad[P->pad].connected;
    P->lost_t = lost ? P->lost_t + DT : 0;
    char msg[48];
    if (!P->autop && P->lost_t > 0.5f) {
        P->autop = true;
        Brain* b = &s_ai[i];
        b->x = b->ox = b->gx = b->pgx = P->x;
        b->y = b->oy = b->gy = b->pgy = P->y;
        b->vx = b->vy = 0;
        b->tgt = -1;
        b->press = b->power = false;
        snprintf(msg, sizeof msg, "P%d disconnected. CPU is covering.", i + 1);
        announce(msg, false);
    } else if (P->autop && !lost) {
        P->autop = false;
        snprintf(msg, sizeof msg, "P%d reconnected", i + 1);
        announce(msg, false);
    }
    if (P->autop && s_phase == PH_PLAY) P->auto_time += DT;
}

static void player_update(int i) {
    Player* P = &s_pl[i];
    float x, y;
    bool held;
    watch_remote(i);
    if (P->human && !P->autop) {
        const Pad* pad = &g_pad[P->pad];
        x = pad->px;
        y = pad->py;
        held = (pad->held & BTN_A) != 0;
        P->ptr_ok = pad->ptr_valid;
    } else {
        x = s_ai[i].ox;
        y = s_ai[i].oy;
        held = s_ai[i].press;
        P->ptr_ok = true;
    }
    P->x = clampf(x, 0, UI_W);
    P->y = clampf(y, 0, UI_H);
    bool up = !held && P->held, down = held && !P->held;
    P->held = held;
    P->press_t += DT;
    bool live = s_phase == PH_PLAY && s_clock < s_len;
    if (down && live && P->ptr_ok) {
        // the press answers at once: wind-up pose, a grip tick and a cursor pulse
        P->press_t = 0;
        if (P->human) sfx_play(SFX_UI_SLIDE, 0.32f, 1.25f, P->x / UI_W * 2 - 1);
    }
    P->cd -= DT;
    P->mult_pop = approach(P->mult_pop, 0, 6.0f);
    P->break_t += DT;
    if (P->streak > P->stage_best) P->stage_best = P->streak;
    if (!live) {
        P->hold_t = P->charge = 0;
        P->buffered = false;
        return;
    }
    if (held) {
        P->hold_t += DT;
        float c = saturate((P->hold_t - CHARGE_WAIT) / CHARGE_TIME);
        if (c >= 1 && P->charge < 1) sfx_play(SFX_RING, 0.4f, 1.6f, P->x / UI_W * 2 - 1);
        P->charge = c;
    }
    if (up && !P->ptr_ok) {
        P->hold_t = P->charge = 0;
        up = false;
    }
    if (up) {
        bool power = P->charge >= 1;
        if (P->cd <= 0) do_throw(i, power);
        else if (P->cd <= BUFFER_WIN) {
            P->buffered = true;
            P->buf_power = power;
        }
        P->hold_t = P->charge = 0;
    }
    if (P->buffered && P->cd <= 0) {
        P->buffered = false;
        if (P->ptr_ok) do_throw(i, P->buf_power);
    }
}

static void peb_update(int i, const int* place) {
    Player* P = &s_pl[i];
    PebPose* q = &P->pose;
    P->throw_t += DT;
    P->mood_t -= DT;
    P->hop_t += DT;
    P->follow = approach(P->follow, 0, 6.0f);
    PebAnim anim = PEB_IDLE;
    float charge = 0;
    PebFace face = FACE_AUTO;
    if (s_phase == PH_TALLY) {
        bool win = s_ladder ? s_cleared > 0 : place[i] == 1;
        bool last = !s_ladder && place[i] == s_n && s_n > 1;
        anim = win ? PEB_CELEBRATE : last ? PEB_SAD : PEB_CHEER;
        face = win ? FACE_GRIN : last ? FACE_SAD : FACE_HAPPY;
    } else if (P->held && s_phase == PH_PLAY) {
        anim = PEB_THROW;
        charge = maxf(P->charge, 0.35f);
        face = FACE_DETERMINED;
    } else if (P->throw_t < 0.45f) {
        anim = PEB_THROW;
        charge = -P->follow;
    } else if (P->mood_t > 0 && P->mood_anim != PEB_IDLE) {
        anim = P->mood_anim;
    }
    // between throws the next coconut waits in the right hand, held out beside the hip
    bool ready = anim == PEB_IDLE && s_phase != PH_TALLY;
    q->hand_w[0] = q->hand_w[1] = ready ? 1.0f : 0.0f;
    q->hand_at[0] = V(-0.27f, 0.1f + 0.008f * sinf(s_time_total * 1.6f + i * 1.7f), 0.13f);
    q->hand_at[1] = V(0.19f, -0.03f, 0.04f);
    if (P->mood_t > 0 && s_phase != PH_TALLY) face = P->mood;
    if (P->mood_t <= 0) P->mood_anim = PEB_IDLE;
    if (anim != q->anim) {
        q->anim = anim;
        q->t = 0;
    }
    q->t += DT;
    q->charge = charge;
    q->face = face;
    q->lean = P->follow * 0.12f;
    if (s_phase == PH_TALLY) {
        P->yaw_goal = PI_F;
    } else {
        V3 d = view_ray(&s_vplay, P->x, P->y);
        float t = (4.0f - s_vplay.eye.z) / maxf(d.z, 0.05f);
        V3 aim = v3_add(s_vplay.eye, v3_scale(d, t));
        P->yaw_goal = clampf(atan2f(aim.x - P->at.x, aim.z - P->at.z), -0.6f, 0.6f);
        q->look_y = 0.25f;
    }
    P->yaw = approach_angle(P->yaw, P->yaw_goal, s_phase == PH_TALLY ? 5.0f : 9.0f);
    P->shown = approach(P->shown, (float)P->score, 9.0f);
    if (fabsf(P->shown - P->score) < 0.5f) P->shown = (float)P->score;
}

static void fans_init(int base) {
    s_nfans = 0;
    // spectators on the side grandstands, and a crowd on the boardwalk behind the players
    static const float SEAT_Z[4] = {1.85f, 2.25f, 2.6f, 3.3f};   // clear of the boathouse roof
    for (int s = -1; s <= 1; s += 2)
        for (int k = 0; k < 4; k++) {
            Fan* f = &s_fan[s_nfans++];
            int tier = k & 1;
            f->at = V(s * TIER_X(tier), TIER_TOP(tier), SEAT_Z[k] + rf(-0.06f, 0.06f));
            f->yaw = -s * (PI_F * 0.5f + 0.35f) + rf(-0.2f, 0.2f);
            f->back = false;
        }
    for (int k = 0; k < 6; k++) {
        Fan* f = &s_fan[s_nfans++];
        // two by two on the pier's own planks: any wider and they would stand over the sea
        f->at = V((k & 1 ? 0.6f : -0.6f) + rf(-0.2f, 0.2f), FLOOR_Y, -8.6f - (k >> 1) * 1.1f + rf(-0.2f, 0.2f));
        f->yaw = rf(-0.3f, 0.3f);
        f->back = true;
    }
    for (int i = 0, k = base + 7; i < s_nfans; i++, k += 3) {
        // nobody watches themselves play
        for (int q = 0; q < s_n; q++)
            if (!strcmp(peb_sample(k)->name, s_set.peb[q].name)) k++, q = -1;
        s_fan[i].peb = *peb_sample(k);
        pose_reset(&s_fan[i].pose);
        s_fan[i].ph = rf(0, 3);
    }
}

static void fans_update(void) {
    for (int i = 0; i < s_nfans; i++) {
        Fan* f = &s_fan[i];
        f->ph += DT;
        bool cheer = (s_cheer_t > 0 && f->ph > 0.2f * (i % 4) && (i % 5) != 3) || (s_phase == PH_TALLY && (i % 3) != 2);
        PebAnim a = cheer ? PEB_CHEER : ((int)(f->ph * 0.25f + i) % 11 == 0 ? PEB_WAVE : PEB_IDLE);
        if (a != f->pose.anim) {
            f->pose.anim = a;
            f->pose.t = 0;
        }
        f->pose.t += DT;
        f->pose.face = cheer ? FACE_HAPPY : FACE_AUTO;
    }
    s_cheer_t -= DT;
}

// ---------------------------------------------------------------- match flow

static int count_alive_cocos(void) {
    int n = 0;
    for (int i = 0; i < MAX_COCO; i++) n += s_coco[i].used;
    return n;
}

static int count_targets(void) {
    int n = 0;
    for (int i = 0; i < MAX_TGT; i++) n += s_tgt[i].used;
    return n;
}

static void compute_places(int place[MAX_PLAYERS]) {
    for (int i = 0; i < MAX_PLAYERS; i++) {
        place[i] = 1;
        for (int j = 0; j < s_n; j++)
            if (i < s_n && s_pl[j].score > s_pl[i].score) place[i]++;
    }
}

static void init(const MatchSetup* setup) {
    // building meshes and textures is loading, not gameplay (a fade covers it on hardware)
    test_exempt_frame();
    s_set = *setup;
    s_n = clampi(setup->count, 1, MAX_PLAYERS);
    s_rng.s = setup->seed * 747796405u + 2891336453u;
    s_ladder = s_n == 1 && test_get_int("ladder", 1) != 0;
    s_stage0 = clampi(test_get_int("stage", 1) - 1, 0, N_STAGES - 1);
    s_cleared = 0;
    s_run_total = 0;
    s_tries = 3;
    s_duck_dir = 1;
    s_jackpot_done = false;
    s_phase = PH_INTRO;
    s_pt = s_clock = s_time_total = 0;
    s_len = PLAY_TIME;
    s_play_frames = 0;
    memset(s_tgt, 0, sizeof s_tgt);
    memset(s_coco, 0, sizeof s_coco);
    memset(s_deb, 0, sizeof s_deb);
    memset(s_pop, 0, sizeof s_pop);
    memset(s_pl, 0, sizeof s_pl);
    clear_board();
    s_pop_t = 0.3f;
    s_duck_t = 0.2f;
    s_fish_t = 1.0f;
    s_gold_t = 8.5f;
    s_wave = 0;
    s_rush = false;
    s_ann_t = 99;
    s_ann[0] = 0;
    s_freeze = 0;
    s_shake = s_flash = s_rush_glow = s_cheer_t = 0;
    s_bump = s_bump_v = ZERO;
    s_leader = -1;
    s_lead_changes = 0;
    s_tris_peak = 0;
    s_fuzz = test_get_int("fuzz", 0) != 0;
    s_fuzz_rng.s = setup->seed * 2246822519u + 3266489917u;
    memset(s_fuzz_mode, 0, sizeof s_fuzz_mode);
    memset(s_fuzz_t, 0, sizeof s_fuzz_t);
    memset(s_bot_offline, 0, sizeof s_bot_offline);
    memset(s_resolved_frame, 0, sizeof s_resolved_frame);
    memset(s_prev_score, 0, sizeof s_prev_score);
    s_coco_full = 0;
    s_prev_total = -1;
    s_prev_clock = s_prev_pt = 0;
    s_prev_phase = -1;
    s_pause_at = test_get_int("pause_at", 0);
    s_pause_step = s_pause_n = 0;
    s_disc_at = test_get_int("disconnect_at", 0);
    s_disc_len = test_get_int("disconnect_for", 300);
    s_disc_auto_seen = false;
    memset(s_spawned, 0, sizeof s_spawned);
    memset(s_lead_frames, 0, sizeof s_lead_frames);
    memset(s_combo_hist, 0, sizeof s_combo_hist);
    s_shot_combo = s_shot_gold = false;
    s_shot_gold_at = s_shot_combo_at = -1;
    pace_versus(&s_pace);

    s_prev_time = world_time();
    world_set_time(TIME_GOLDEN);
    // water under the planks and gulls, kept low so the booth carries the mix
    audio_ambience(AMB_PIER, false);
    audio_ambience_volume(0.55f);
    // the booth faces out along the pier: the golden-hour sun sits behind the players and
    // lights the stage, and the footprint lines up with the clear deck
    V3 spot = world_spot(SPOT_PIER_END);
    s_yaw = world_spot_yaw(SPOT_PIER_END);
    V3 fwd = V(sinf(s_yaw), 0, cosf(s_yaw));
    mtx_trs(s_booth, v3_sub(spot, v3_scale(fwd, 2.35f)), s_yaw, ONE);
    guMtxInverse(s_booth, s_booth_inv);

    build_meshes();
    view_make(&s_vplay, V(0, 3.2f, -7.7f), V(0, 3.2f - 10 * sinf(0.1745f), -7.7f + 10 * cosf(0.1745f)), 44);
    s_vdraw = s_vplay;

    // cpu rivals come from the sample cast; styles are dealt so a table of cpus all differ
    int bot_skill = test_get_int("bot_skill", 1), cast = peb_sample_count();
    int base = (int)(setup->seed % (u32)(cast > 0 ? cast : 1)), deal = (int)(setup->seed % ST_COUNT), used = 0;
    for (int i = 0; i < s_n; i++) {
        Player* P = &s_pl[i];
        P->human = setup->human[i];
        P->bot = P->human && test_active();
        P->pad = setup->pad[i];
        P->mult = 1;
        P->style = P->human ? ST_STEADY : (deal + used++) % ST_COUNT;
        if (!P->human && test_get_int("cpu_style", -1) >= 0) P->style = clampi(test_get_int("cpu_style", 0), 0, ST_COUNT - 1);
        float cx = chip_cx(i, s_n);
        V3 d = view_ray(&s_vplay, cx, HUD_CHIPS_TOP - 60), edge = view_ray(&s_vplay, 0, HUD_CHIPS_TOP - 60);
        float t = (PEB_Z - s_vplay.eye.z) / d.z, te = (PEB_Z - s_vplay.eye.z) / edge.z;
        float half = fabsf(s_vplay.eye.x + edge.x * te) - 0.45f;
        P->at = V(clampf(s_vplay.eye.x + d.x * t, -half, half), FLOOR_Y, PEB_Z);
        P->x = UI_W * 0.5f + rf(-30, 30);
        P->y = 200 + rf(-20, 20);
        P->throw_t = P->break_t = P->press_t = 9;
        P->ptr_ok = true;
        pose_reset(&P->pose);
        brain_init(i, P->human ? bot_skill : setup->cpu_skill, P->style, setup->seed + 101);
        if (P->bot) {
            sim_connect(P->pad, true);
            sim_point(P->pad, P->x, P->y);
            sim_hold(P->pad, 0);
        }
    }
    fans_init(base + 20);
    for (int i = 0; i < N_LAMPS; i++) spawn_lamp(i, true);
    if (s_ladder) stage_begin(s_stage0, false);
    test_log("toss: %d players, cpu skill %d, bot skill %d, seed %u, mode %s", s_n, setup->cpu_skill, bot_skill, (unsigned)setup->seed,
             s_ladder ? "ladder" : "versus");
}

// records are ladder run totals only, so a versus score never lands in the same table
static int record_of(void) {
    if (!s_ladder || !s_set.human[0] || s_pl[0].auto_time >= 3.0f) return -1;
    return s_pl[0].score;
}

static void log_summary(void) {
    // a dozen fsynced log lines are test i/o, not game logic
    test_exempt_frame();
    int place[MAX_PLAYERS];
    compute_places(place);
    static const char* KN[] = {"tiki", "stone", "puff", "duck", "fish", "lamp", "wheel"};
    for (int i = 0; i < s_n; i++) {
        Player* P = &s_pl[i];
        combo_record(P->streak);
        int fair = P->throws - P->stolen, acc = fair > 0 ? P->hits * 100 / fair : 0;
        test_log("toss stats slot %d %s skill=%d style=%s: score=%d throws=%d hits=%d acc=%d%% misses=%d stolen=%d puffs=%d golds=%d "
                 "powers=%d best_combo=%d place=%d",
                 i, P->human ? "human" : "cpu", P->human ? test_get_int("bot_skill", 1) : s_set.cpu_skill, STYLE_NAME[P->style], P->score,
                 P->throws, P->hits, acc, P->misses, P->stolen, P->puffs, P->golds, P->powers, P->best_streak, place[i]);
        char line[200];
        int n = 0;
        for (int k = 0; k <= TK_COUNT; k++)
            if (P->kind_throws[k]) n += snprintf(line + n, sizeof line - n, " %s=%d/%d", KN[k], P->kind_hits[k], P->kind_throws[k]);
        test_log("toss kinds slot %d:%s", i, n ? line : " none");
        test_log("toss misses slot %d: tiki=%d stone=%d puff=%d duck=%d fish=%d lamp=%d wheel=%d none=%d", i, P->miss_by[0], P->miss_by[1],
                 P->miss_by[2], P->miss_by[3], P->miss_by[4], P->miss_by[5], P->miss_by[6], P->miss_by[7]);
    }
    if (s_ladder) {
        test_log("toss ladder result: cleared=%d reached=%d total=%d", s_cleared, s_stage + 1, s_pl[0].score);
    } else {
        int first = 0, second = -1;
        for (int i = 1; i < s_n; i++)
            if (s_pl[i].score > s_pl[first].score) first = i;
        for (int i = 0; i < s_n; i++)
            if (i != first && (second < 0 || s_pl[i].score > s_pl[second].score)) second = i;
        int margin = second >= 0 ? s_pl[first].score - s_pl[second].score : 0;
        int pct = second >= 0 && s_pl[first].score > 0 ? margin * 100 / s_pl[first].score : 0;
        int led = s_play_frames ? s_lead_frames[first] * 100 / s_play_frames : 0;
        test_log("toss fun: lead_changes=%d margin=%d margin_pct=%d winner_led_pct=%d combos[1-2]=%d [3-5]=%d [6-9]=%d [10-14]=%d "
                 "[15-19]=%d [20+]=%d",
                 s_lead_changes, margin, pct, led, s_combo_hist[0], s_combo_hist[1], s_combo_hist[2], s_combo_hist[3], s_combo_hist[4],
                 s_combo_hist[5]);
    }
    test_log("toss record_score=%d tris_peak=%u", record_of(), (unsigned)s_tris_peak);
    if (s_pause_at > 0) test_expect(s_pause_step == 6, "pause script stopped at step %d", s_pause_step);
    if (s_disc_at > 0)
        test_expect(s_disc_auto_seen && !s_pl[0].autop, "disconnect: cpu cover %s, back in control %s", s_disc_auto_seen ? "ok" : "missing",
                    s_pl[0].autop ? "no" : "yes");
    test_log("toss spawned tiki=%d stone=%d puff=%d duck=%d fish=%d lamp=%d", s_spawned[0], s_spawned[1], s_spawned[2], s_spawned[3], s_spawned[4], s_spawned[5]);
}


// ---------------------------------------------------------------- robustness harness (autotest)

// chaos on top of the bot: pointer teleports past the screen edges, max-rate tapping,
// power-charge spam, endless holds and remotes dropping out
static void fuzz_input(int i, float* x, float* y, bool* a) {
    Rng* r = &s_fuzz_rng;
    Player* P = &s_pl[i];
    s_fuzz_t[i] -= DT;
    if (s_fuzz_t[i] <= 0) {
        if (s_fuzz_mode[i] == 5) {
            sim_connect(P->pad, true);
            s_bot_offline[i] = false;
        }
        s_fuzz_mode[i] = rng_int(r, 12) == 0 ? 5 : rng_int(r, 5);
        s_fuzz_t[i] = rng_range(r, 0.8f, 3.0f);
        s_fuzz_hold[i] = 0;
        s_fuzz_x[i] = *x;
        s_fuzz_y[i] = *y;
        if (s_fuzz_mode[i] == 5) {
            sim_hold(P->pad, 0);
            sim_connect(P->pad, false);
            s_bot_offline[i] = true;
        }
    }
    switch (s_fuzz_mode[i]) {
        case 1:
            if (rng_f(r) < 0.12f) {
                s_fuzz_x[i] = rng_range(r, -90, UI_W + 90);
                s_fuzz_y[i] = rng_range(r, -90, UI_H + 90);
            }
            *x = s_fuzz_x[i];
            *y = s_fuzz_y[i];
            *a = rng_f(r) < 0.5f;
            break;
        case 2: *a = (s_play_frames & 1) != 0; break;
        case 3:
            s_fuzz_hold[i] += DT;
            *a = s_fuzz_hold[i] < 0.12f || s_fuzz_hold[i] < 1.4f * rng_f(r) + 0.1f;
            if (!*a) s_fuzz_hold[i] = 0;
            break;
        case 4: *a = true; break;
        default: break;
    }
}

static void bot_drive(int i) {
    Player* P = &s_pl[i];
    float x = s_ai[i].ox, y = s_ai[i].oy;
    bool a = s_ai[i].press;
    u32 extra = 0;
    if (s_fuzz && s_phase == PH_PLAY) fuzz_input(i, &x, &y, &a);
    if (i == 0 && s_pause_step >= 1 && s_pause_step <= 4) {
        // pause and resume in the middle of a power charge
        a = true;
        if (s_pause_step == 1 && ++s_pause_n >= 24) {
            extra = BTN_PLUS;
            s_pause_step = 2;
            s_pause_n = 0;
            s_clock_at_pause = s_clock;
            s_hold_at_pause = P->hold_t;
            s_powers_before = P->powers;
        } else if (s_pause_step == 4 && ++s_pause_n >= 45) {
            a = false;
            s_pause_step = 5;
            s_pause_n = 0;
        }
    }
    if (s_bot_offline[i]) return;
    sim_point(P->pad, x, y);
    sim_hold(P->pad, (a ? BTN_A : 0) | extra);
}

// runs from draw, which keeps going while devrun has the match paused
static void pause_script_draw(void) {
    if (s_pause_step != 2 || gfx_frame_count() == s_upd_frame) return;
    s_pause_n++;
    if (s_pause_n == 2) test_shot("paused_mid_charge");
    if (s_pause_n == 40) sim_hold(s_pl[0].pad, BTN_A);
    if (s_pause_n == 42) {
        sim_hold(s_pl[0].pad, BTN_A | BTN_PLUS);
        s_pause_step = 3;
    }
}

static void scripts_update(void) {
    if (!test_active() || s_phase != PH_PLAY) return;
    Player* P = &s_pl[0];
    if (s_pause_at > 0 && P->bot) {
        if (s_pause_step == 0 && s_play_frames >= s_pause_at) {
            s_pause_step = 1;
            s_pause_n = 0;
        } else if (s_pause_step == 3) {
            // first step after resuming: the clock stood still and the charge carried on
            test_expect(fabsf(s_clock - s_clock_at_pause) < 2.5f * DT, "clock moved while paused (%.3f -> %.3f)", s_clock_at_pause, s_clock);
            test_expect(P->held && P->hold_t >= s_hold_at_pause, "charge lost across pause (%.2f -> %.2f)", s_hold_at_pause, P->hold_t);
            test_log("toss pause: resumed with clock %.2f, charge %.2f", s_clock, P->charge);
            s_pause_step = 4;
            s_pause_n = 0;
        } else if (s_pause_step == 5 && (P->throw_t < 0.1f || ++s_pause_n > 40)) {
            test_expect(P->powers > s_powers_before, "power throw after resume did not happen");
            if (P->powers > s_powers_before) test_log("toss pause: power throw after resume ok");
            s_pause_step = 6;
        }
    }
    if (s_disc_at > 0 && P->human) {
        if (s_play_frames == s_disc_at) {
            sim_hold(P->pad, 0);
            sim_connect(P->pad, false);
            s_bot_offline[0] = true;
            test_log("toss disconnect: pad %d dropped", P->pad);
        }
        if (s_play_frames == s_disc_at + 60) test_shot("disconnected_cpu_covering");
        if (s_play_frames == s_disc_at + s_disc_len) {
            sim_connect(P->pad, true);
            s_bot_offline[0] = false;
            test_log("toss disconnect: pad %d back (cpu covered %.1fs)", P->pad, P->auto_time);
        }
        if (P->autop) s_disc_auto_seen = true;
    }
}

static void dg_u32(u32 v) { test_digest_u32(v); }
static void dg_f32(float f) { test_digest_f32(f); }

// every step: invariants plus a running digest for determinism checks
static void robust_checks(void) {
    test_expect(s_time_total > s_prev_total, "match time went backwards");
    if (s_phase == s_prev_phase) test_expect(s_pt >= s_prev_pt, "phase timer went backwards");
    if (s_phase == PH_PLAY && s_prev_phase == PH_PLAY) test_expect(s_clock >= s_prev_clock && s_clock <= s_len + 1e-3f, "play clock not monotonic");
    test_expect(s_coco_full == 0, "coconut pool exhausted %d times", s_coco_full);
    test_expect(!bad_f(s_wheel.ang) && !bad_f(s_wheel.spd) && !bad_v(s_vdraw.eye), "wheel or camera state is nan");
    dg_u32(s_rng.s);
    dg_u32((u32)s_play_frames);
    dg_u32((u32)s_phase);
    dg_f32(s_wheel.ang);
    for (int i = 0; i < s_n; i++) {
        Player* P = &s_pl[i];
        int d = P->score - s_prev_score[i];
        int cap = s_resolved_frame[i] * PTS_GOLD * MAX_MULT * 2 + (s_phase == PH_CLEAR && s_pt <= DT * 1.5f ? 700 : 0);
        test_expect(d <= cap && d >= -PTS_PUFFER * s_resolved_frame[i], "slot %d score moved by %d (cap %d)", i, d, cap);
        test_expect(P->streak >= 0 && P->mult == mult_for(P->streak), "slot %d combo state inconsistent (%d, x%d)", i, P->streak, P->mult);
        test_expect(!bad_f(P->charge) && P->charge >= 0 && P->charge <= 1 && !bad_f(P->yaw), "slot %d charge or pose is bad", i);
        s_prev_score[i] = P->score;
        s_resolved_frame[i] = 0;
        dg_u32((u32)P->score);
        dg_u32((u32)P->streak);
        dg_f32(P->x);
        dg_f32(P->y);
        dg_f32(P->charge);
        dg_u32(s_ai[i].rng.s);
    }
    for (int i = 0; i < MAX_COCO; i++) {
        Coco* c = &s_coco[i];
        if (!c->used) continue;
        test_expect(!bad_v(c->vel) && !bad_v(c->h) && !bad_v(c->p), "coconut %d state is nan", i);
        dg_u32((u32)i);
        dg_f32(c->pos.x);
        dg_f32(c->pos.y);
        dg_f32(c->pos.z);
        dg_f32(c->vel.x);
        dg_f32(c->vel.y);
        dg_f32(c->vel.z);
    }
    for (int i = 0; i < MAX_TGT; i++) {
        Target* t = &s_tgt[i];
        if (!t->used) continue;
        test_expect(!bad_v(t->vel) && !bad_f(t->rise) && !bad_f(t->len), "target %d state is nan", i);
        dg_u32((u32)t->kind | (u32)t->hp << 8 | (u32)t->stage << 16 | (u32)t->dead << 24);
        dg_f32(t->pos.x);
        dg_f32(t->pos.y);
        dg_f32(t->pos.z);
    }
    for (int i = 0; i < MAX_DEB; i++)
        if (s_deb[i].used) test_expect(!bad_v(s_deb[i].pos) && !bad_v(s_deb[i].rot), "debris %d is nan", i);
    s_prev_total = s_time_total;
    s_prev_clock = s_clock;
    s_prev_pt = s_pt;
    s_prev_phase = s_phase;
}

static void test_hooks(void) {
    if (!test_active()) return;
    u32 tris = gfx_tris_last_frame();
    if (tris > s_tris_peak) s_tris_peak = tris;
    if (s_phase == PH_INTRO && s_pt > 1.5f && s_pt <= 1.5f + DT && (!s_ladder || s_stage == s_stage0)) test_shot("countdown");
    if (s_phase == PH_PLAY) {
        static const int at[] = {6, 18, 30, 44, 54};
        static const char* nm[] = {"early", "wave2", "mid", "wave4", "rush"};
        for (int k = 0; k < 5; k++)
            if (s_play_frames == at[k] * 60 && (!s_ladder || k == 0)) {
                test_shot(nm[k]);
                test_log("toss t=%ds tris=%u draws=%u targets=%d cocos=%d", at[k], (unsigned)tris, (unsigned)gfx_draws_last_frame(),
                         count_targets(), count_alive_cocos());
            }
        if (s_shot_gold_at > 0 && --s_shot_gold_at == 0) {
            s_shot_gold = true;
            test_shot("gold_hit");
        }
        for (int i = 0; i < s_n && !s_shot_combo; i++)
            if (s_pl[i].streak >= 10) {
                s_shot_combo = true;
                s_shot_combo_at = 3;
            }
        if (s_shot_combo_at > 0 && --s_shot_combo_at == 0) test_shot("combo");
        int lead = -1, top = -1;
        bool tie = false;
        for (int i = 0; i < s_n; i++) {
            if (s_pl[i].score > top) {
                top = s_pl[i].score;
                lead = i;
                tie = false;
            } else if (s_pl[i].score == top) tie = true;
        }
        if (!tie && top > 0) {
            if (s_leader >= 0 && lead != s_leader) s_lead_changes++;
            s_leader = lead;
            s_lead_frames[lead]++;
        }
    }
    if (s_phase == PH_CLEAR && s_pt > 0.7f && s_pt <= 0.7f + DT && s_stage <= s_stage0 + 1) test_shot("stage_clear");
    if (s_phase == PH_TIMEUP && s_pt > 0.6f && s_pt <= 0.6f + DT) test_shot("timeup");
    if (s_phase == PH_TALLY && s_pt > 1.6f && s_pt <= 1.6f + DT) test_shot("tally");
    for (int i = 0; i < s_n; i++) {
        test_expect(s_pl[i].score >= 0, "slot %d score negative (%d)", i, s_pl[i].score);
        test_expect(!bad_f(s_pl[i].x) && !bad_f(s_pl[i].y), "slot %d cursor is nan", i);
    }
    for (int i = 0; i < MAX_COCO; i++) {
        Coco* c = &s_coco[i];
        if (!c->used) continue;
        test_expect(!bad_v(c->pos), "coconut %d position is nan", i);
        test_expect(c->t < 4.0f, "coconut %d never despawned (t=%.1f)", i, c->t);
    }
    for (int i = 0; i < MAX_TGT; i++) {
        Target* t = &s_tgt[i];
        if (!t->used) continue;
        test_expect(!bad_v(t->pos), "target %d position is nan", i);
        test_expect(fabsf(t->pos.x) < 6.7f && t->pos.y > -1.2f && t->pos.y < 6.0f && t->pos.z > 0.5f && t->pos.z < 7.0f,
                    "target %d (kind %d) left the booth at %.2f %.2f %.2f", i, t->kind, t->pos.x, t->pos.y, t->pos.z);
    }
    robust_checks();
}

static void enter_tally(void) {
    audio_ambience_volume(0.8f);
    s_phase = PH_TALLY;
    s_pt = 0;
    s_flash = 0.5f;
    s_cheer_t = 3.0f;
    for (int i = 0; i < MAX_TGT; i++)
        if (s_tgt[i].used && s_tgt[i].move == MV_POP) s_tgt[i].stage = 2;
    sfx_play(SFX_FANFARE, 0.8f, 1.0f, 0);
}

static void end_play(bool won) {
    s_pt = 0;
    music_set_tempo(1.0f);
    if (s_ladder)
        for (int i = 0; i < MAX_TGT; i++)
            if (s_tgt[i].used && s_tgt[i].move == MV_POP) s_tgt[i].stage = 2;
    if (s_ladder && won) {
        s_phase = PH_CLEAR;
        s_cleared++;
        float left = maxf(0, s_len - s_clock);
        s_bonus = 100 + (int)(left + 0.5f) * 10;
        s_pl[0].score += s_bonus;
        sfx_play(SFX_BELL, 0.8f, 1.0f, 0.6f);
        sfx_play(SFX_FANFARE, 0.9f, 1.0f, 0);
        sfx_play(SFX_CHEER, 0.6f, 1.0f, 0);
        s_cheer_t = 2.0f;
        return;
    }
    if (s_ladder && --s_tries > 0) {
        // a missed stage costs one of the run's three tries and is played again
        s_phase = PH_MISS;
        sfx_play(SFX_TIMEUP, 0.8f, 1.0f, 0);
        sfx_play(SFX_AWW, 0.5f, 1.0f, 0);
        return;
    }
    s_phase = PH_TIMEUP;
    sfx_play(SFX_WHISTLE, 0.8f, 1.0f, 0);
    music_finish();
    if (test_active() && !s_ladder) test_expect(abs(s_play_frames - (int)(PLAY_TIME * 60)) <= 1, "play lasted %d frames", s_play_frames);
}

static bool update(void) {
    s_pt += DT;
    s_time_total += DT;
    s_upd_frame = gfx_frame_count();
    // a pause calls off a throw that was being held
    if (match_resumed())
        for (int i = 0; i < s_n; i++)
            if (s_pl[i].human && !s_pl[i].bot) s_pl[i].held = false, s_pl[i].hold_t = s_pl[i].charge = 0;
    int first = (int)(s_time_total / DT + 0.5f) % s_n;
    for (int k = 0; k < s_n; k++) {
        int i = (first + k) % s_n;
        Player* P = &s_pl[i];
        if (!P->human || P->bot || P->autop) brain_update(i);
        if (P->bot) bot_drive(i);
    }
    scripts_update();
    for (int k = 0; k < s_n; k++) player_update((first + k) % s_n);
    float intro_len = (s_ladder && s_stage != s_stage0) ? 1.8f : INTRO_TIME;
    // A moves the end beats along once they have been read: everyone is still throwing when time runs
    // out, so an early press must not count. the banner is sent off, never cut
    bool skip = false;
    if (s_pt > (s_phase == PH_TALLY ? 1.4f : 1.0f))
        for (int i = 0; i < s_n; i++)
            if (s_pl[i].human && !s_pl[i].bot && (g_pad[s_pl[i].pad].down & BTN_A)) skip = true;
    if (skip && s_pt < BANNER_OUT && (s_phase == PH_TIMEUP || s_phase == PH_CLEAR || s_phase == PH_MISS)) s_pt = BANNER_OUT;
    bool frozen = false;
    switch (s_phase) {
        case PH_INTRO:
            if (!s_ladder)
                for (int k = 0; k < 3; k++)
                    if (s_pt > 0.45f + k && s_pt <= 0.45f + k + DT) spawn_pop(k == 0 ? 1 : k == 1 ? 3 : 2, TK_TIKI, false, 3.0f + (2 - k));
            if (s_pt >= intro_len) {
                s_phase = PH_PLAY;
                s_pt = 0;
                // the hud countdown only beeps on its own 3-2-1, so later ladder stages cue "go" here
                if (s_ladder && s_stage != s_stage0) sfx_play(SFX_COUNT_GO, 0.9f, 1, 0);
            }
            break;
        case PH_PLAY:
            s_clock = minf(s_clock + DT, s_len);
            s_play_frames++;
            // the match clock lifts the music tempo for the final ten seconds itself
            if (!s_ladder) {
                versus_waves();
                pace_versus(&s_pace);
            }
            if (s_freeze > 0) {
                s_freeze--;
                frozen = true;
            } else {
                director();
            }
            if (s_ladder && (stage_goal_met() || s_stage_failed)) end_play(!s_stage_failed);
            else if (s_clock >= s_len - 1e-4f) {
                s_clock = s_len;
                // on the ladder a coconut already in the air can still meet the goal
                if (!s_ladder || count_alive_cocos() == 0) end_play(false);
            }
            break;
        case PH_MISS:
            if (s_pt >= 2.2f) stage_begin(s_stage, true);
            break;
        case PH_CLEAR:
            if (s_pt >= 2.2f) {
                if (s_stage + 1 < (int)N_STAGES) stage_begin(s_stage + 1, false);
                else enter_tally();
            }
            break;
        case PH_TIMEUP:
            if (s_pt >= TIMEUP_TIME && count_alive_cocos() == 0) enter_tally();
            break;
        case PH_TALLY:
            if (s_pt >= TALLY_TIME || skip) {
                if (test_active()) {
                    test_expect(count_alive_cocos() == 0, "coconuts still alive at the end");
                    log_summary();
                }
                return true;
            }
            break;
        default: return true;
    }
    if (!frozen) {
        update_targets();
        update_cocos();
        update_wheel();
        update_debris();
    }
    for (int i = 0; i < MAX_POP; i++)
        if (s_pop[i].used && (s_pop[i].age += DT) > (s_pop[i].big ? 1.2f : 0.9f)) s_pop[i].used = false;
    int place[MAX_PLAYERS];
    compute_places(place);
    for (int i = 0; i < s_n; i++) peb_update(i, place);
    fans_update();
    s_ann_t += DT;
    s_flash = approach(s_flash, 0, 7.0f);
    s_shake = approach(s_shake, 0, 9.0f);
    s_rush_glow = approach(s_rush_glow, s_rush && s_phase == PH_PLAY ? 1.0f : 0.0f, 2.0f);
    s_bump_v = v3_scale(v3_add(s_bump_v, v3_scale(s_bump, -220.0f * DT)), expf(-16.0f * DT));
    s_bump = v3_add(s_bump, v3_scale(s_bump_v, DT));
    test_hooks();
    return false;
}

// ---------------------------------------------------------------- drawing

static void camera_for_frame(void) {
    V3 eye = s_vplay.eye, tgt = s_vplay.target;
    float fov = s_vplay.fovy;
    if (s_phase == PH_INTRO && (!s_ladder || s_stage == s_stage0)) {
        float u = ease_in_out(saturate(s_pt / 2.7f));
        eye = v3_lerp(V(-7.0f, 6.4f, -15.5f), s_vplay.eye, u);
        tgt = v3_lerp(V(0.4f, 1.8f, 1.5f), s_vplay.target, u);
        fov = lerpf(48, s_vplay.fovy, u);
    } else if (s_phase == PH_TALLY) {
        float u = ease_out_cubic(saturate(s_pt / 1.2f));
        eye = v3_lerp(s_vplay.eye, V(0, 1.75f, -6.1f), u);
        tgt = v3_lerp(s_vplay.target, V(0, 1.0f, -1.4f), u);
        fov = lerpf(s_vplay.fovy, 50, u);
    }
    float sway = gfx_sway(), sh = s_shake * 0.06f * sway;
    eye = v3_add(eye, v3_add(v3_scale(s_bump, sway), V(sinf(s_time_total * 71) * sh, cosf(s_time_total * 63) * sh, 0)));
    view_make(&s_vdraw, eye, tgt, fov);
    Camera c = {L2W(eye), L2W(tgt), {0, 1, 0}, fov, 0.2f, 420.0f};
    gfx_camera(&c);
}

static void thrower_world(int i, Mtx w) {
    const Player* P = &s_pl[i];
    float hop = P->mood_anim == PEB_CHEER && P->mood_t > 0 ? fabsf(sinf(P->hop_t * 9)) * 0.1f * saturate(P->mood_t) : 0;
    Mtx l;
    mtx_trs(l, v3_add(P->at, V(0, hop, 0)), P->yaw, ONE);
    mtx_mul(w, s_booth, l);
}

static void draw_target(const Target* t) {
    if (t->move == MV_POP && t->rise < 0.01f) return;
    float wob = t->hit_t < 1 ? sinf(t->hit_t * 32) * 0.2f * expf(-t->hit_t * 5) : 0;
    switch (t->kind) {
        case TK_TIKI:
        case TK_STONE: {
            const Mesh* m = t->gold ? s_m_tiki[2] : t->kind == TK_STONE ? s_m_tiki[1] : s_m_tiki[0];
            float s = t->jackpot ? 1.35f : t->kind == TK_STONE ? 1.08f : 1.0f;
            V3 rot = V(0, 0, t->rock + wob);
            draw_tx(m, t->pos, rot, V(s, s, s), t->kind == TK_STONE ? &s_tx_stone : &s_tx_wood, 3, WHITE, true);
            if ((t->kind == TK_STONE || t->jackpot) && t->hp < 3) draw_unlit(s_m_crack[t->hp == 1], t->pos, rot, V(s, s, s), WHITE);
            draw_m(s_m_stick, t->pos, rot, ONE, WHITE);
            break;
        }
        case TK_PUFFER: {
            float s = 1 + t->puff * 0.55f;
            V3 rot = V(0, sinf(t->age * 2.0f) * 0.3f, t->rock + wob);
            if (t->move == MV_LEAP) rot.z = t->age * 5;
            draw_m(s_m_puffer, t->pos, rot, V(s, s, s), WHITE);
            if (t->move != MV_LEAP) draw_m(s_m_stick, t->pos, V(0, 0, t->rock), ONE, WHITE);
            break;
        }
        case TK_DUCK:
            draw_tx(s_m_duck[t->gold], t->pos, V(0, t->a < 0 ? PI_F : 0, t->rock), ONE, &s_tx_wood, 3, WHITE, true);
            draw_m(s_m_stick, t->pos, ZERO, ONE, WHITE);
            break;
        case TK_FISH: draw_m(s_m_fish[t->gold], t->pos, V(0, t->a < 0 ? PI_F : 0, t->rock), ONE, WHITE); break;
        default:
            draw_m(s_m_string, t->p0, V(0, 0, t->rock), V(1, maxf(t->len, 0.01f), 1), WHITE);
            draw_tx(s_m_lamp, t->pos, V(0, t->age * 0.4f, t->rock), ONE, &s_tx_canvas, 4, LAMP_COLS[t->slot & 3], false);
            break;
    }
}

static void draw_world(void) {
    float tt = s_time_total;
    draw_tx(s_m_floor, ZERO, ZERO, ONE, &s_tx_wood, 5, WHITE, true);
    draw_tx(s_m_wood, ZERO, ZERO, ONE, &s_tx_wood, 5, WHITE, true);
    draw_m(s_m_frame, ZERO, ZERO, ONE, WHITE);
    draw_tx(s_m_canvas, ZERO, ZERO, ONE, &s_tx_canvas, 6, WHITE, true);
    draw_tx(s_m_paint, ZERO, ZERO, ONE, &s_tx_paint, 6, WHITE, true);
    draw_tx(s_m_house, ZERO, ZERO, ONE, &s_tx_paint, 6, WHITE, true);
    for (int k = 0; k < 2; k++) draw_tx(s_m_wave[k], V(sinf(tt * 0.8f + k * 2.1f) * 0.12f, 0, 0), ZERO, ONE, &s_tx_paint, 4, WHITE, true);
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    gfx_cull(GX_CULL_NONE);
    draw_unlit(s_m_ao, ZERO, ZERO, ONE, WHITE);
    gfx_cull(GX_CULL_BACK);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
    draw_unlit(s_m_lights, ZERO, ZERO, ONE, WHITE);
    V3 wc = V(0, WHEEL_Y, WHEEL_Z);
    draw_m(s_m_rim, wc, ZERO, ONE, WHITE);
    float wob = sinf(tt * 30) * 0.04f * s_wheel.wobble;
    for (int i = 0; i < N_SEGS; i++) {
        if (!s_wheel.seg[i]) continue;
        float s = 1 + s_wheel.pop[i] * 0.1f;
        V3 rot = V(0, wob, s_wheel.ang + i * TAU_F / N_SEGS);
        draw_painted(s_m_wedge, wc, rot, V(s, s, 1), &s_tx_paint, WEDGE_COLS[i]);
        if (i == 0) draw_m(s_m_star, wc, rot, V(s, s, 1), WHITE);
    }
    draw_m(s_m_hub, V(0, WHEEL_Y, WHEEL_Z - 0.06f), V(0, 0, s_wheel.ang), ONE, WHITE);
    for (int i = 0; i < MAX_TGT; i++)
        if (s_tgt[i].used) draw_target(&s_tgt[i]);
    for (int i = 0; i < MAX_COCO; i++) {
        Coco* c = &s_coco[i];
        if (!c->used) continue;
        V3 rot = v3_scale(c->spin, c->t);
        float k = 1 - saturate(c->t / (c->dur * 0.35f));
        V3 at = v3_add(c->pos, v3_scale(c->from, k * k));
        draw_tx(s_m_coco, at, rot, ONE, &s_tx_wood, 2, WHITE, true);
        draw_m(s_m_band, at, rot, ONE, PLAYER_COLORS[c->owner]);
    }
    for (int i = 0; i < MAX_DEB; i++) {
        Debris* d = &s_deb[i];
        if (!d->used) continue;
        float s = d->scale * (1 - smoothstep(0.75f, 1.0f, d->t / d->life));
        if (s > 0.01f) draw_m(d->m, d->pos, d->rot, V(s, s, s), d->tint);
    }
    for (int i = 0; i < s_n; i++) {
        Player* P = &s_pl[i];
        draw_m(s_m_mat, P->at, ZERO, ONE, color_lerp(PLAYER_COLORS[i], rgb(60, 60, 60), 0.25f));
        draw_tx(s_m_basket, V(P->at.x - 0.62f, COUNTER_H, COUNTER_Z + 0.02f), V(0, i * 1.3f, 0), ONE, &s_tx_wood, 3, WHITE, true);
        Mtx w;
        thrower_world(i, w);
        peb_draw(&s_set.peb[i], &P->pose, w);
        V3 hp;
        if (P->cd < 0.12f && s_phase != PH_TALLY && palm(i, &hp)) {
            float k = ease_out_cubic(1 - P->cd / 0.12f);
            draw_tx(s_m_coco, hp, V(0.35f, 0.4f, 0.2f), V(k, k, k), &s_tx_wood, 2, WHITE, true);
            draw_m(s_m_band, hp, V(0.35f, 0.4f, 0.2f), V(k, k, k), PLAYER_COLORS[i]);
        }
    }
    for (int i = 0; i < s_nfans; i++) {
        Fan* f = &s_fan[i];
        if (!on_screen(&s_vdraw, v3_add(f->at, V(0, 0.6f, 0)), 60)) continue;
        Mtx l, w;
        mtx_trs(l, f->at, f->yaw, ONE);
        mtx_mul(w, s_booth, l);
        peb_draw_lod(&f->peb, &f->pose, w, peb_lod_for(L2W(f->at)));
    }
    // the throwers stand on mats 3.5 cm proud of the boards: the contact shadow lies on the mat top
    for (int i = 0; i < s_n; i++) gfx_shadow_blob(v3_add(L2W(s_pl[i].at), V(0, 0.037f, 0)), 0.4f, 0.45f);
    for (int i = 0; i < s_n; i++) gfx_shadow_blob(L2W(V(s_pl[i].at.x - 0.62f, COUNTER_H - 0.02f, COUNTER_Z)), 0.3f, 0.6f);
    for (int i = 0; i < MAX_COCO; i++) {
        Coco* c = &s_coco[i];
        if (!c->used || c->pos.z > BOARD_Z || fabsf(c->pos.x) > BOOTH_HW) continue;
        float fl = floor_at(c->pos.z), h = c->pos.y - fl;
        gfx_shadow_blob(L2W(V(c->pos.x, fl, c->pos.z)), 0.16f + h * 0.03f, saturate(0.6f - h * 0.12f));
    }
}

static bool glints(const Target* t) { return t->used && t->gold && t->kind != TK_LAMP && (t->move != MV_POP || t->rise > 0.3f); }

static void draw_glows(void) {
    float tt = s_time_total;
    gfx_blend(BLEND_ADD);
    gfx_depth(true, false);
    gfx_quads_begin(NULL, s_nbulb + MAX_TGT + 6);
    for (int i = 0; i < s_nbulb; i++) {
        Bulb* b = &s_bulb[i];
        float tw = 0.8f + 0.2f * sinf(tt * 1.7f + i * 1.3f);
        GXColor c = BULB_COLS[b->col];
        if (s_rush_glow > 0.01f) {
            float chase = 0.5f + 0.5f * sinf(tt * 8 - i * 0.55f);
            c = color_lerp(c, rgb(255, 196, 80), s_rush_glow);
            tw = lerpf(tw, 0.4f + 0.8f * chase, s_rush_glow);
        }
        c.a = (u8)clampf(96 * tw, 0, 255);
        gfx_quad(L2W(b->p), 0.26f, 0.26f, 0, c);
    }
    for (int i = 0; i < MAX_TGT; i++) {
        Target* t = &s_tgt[i];
        if (!t->used) continue;
        if (t->kind == TK_LAMP) {
            GXColor c = LAMP_COLS[t->slot & 3];
            c.a = 60;
            gfx_quad(L2W(t->pos), 1.0f, 1.0f, 0, c);
        } else if (glints(t))
            gfx_quad(L2W(t->pos), 1.2f, 1.2f, 0, rgba(255, 206, 100, (u8)(70 + 30 * sinf(tt * 7))));
    }
    for (int s = -1; s <= 1; s += 2) {
        V3 p = V(s * (BOOTH_HW - 0.45f), 3.34f, BOARD_Z - 0.35f);
        float fl = 0.85f + 0.15f * sinf(tt * 13 + s) + 0.08f * sinf(tt * 29);
        gfx_quad(L2W(p), 0.42f * fl, 0.62f * fl, 0, rgba(255, 140, 50, 190));
        gfx_quad(L2W(v3_add(p, V(0, 0.04f, 0))), 0.22f * fl, 0.36f * fl, 0, rgba(255, 232, 160, 210));
        gfx_quad(L2W(p), 1.4f, 1.4f, 0, rgba(255, 140, 50, 40));
    }
    gfx_quads_end();
    for (int i = 0; i < MAX_TGT; i++)
        if (glints(&s_tgt[i]))
            gfx_billboard(L2W(v3_add(s_tgt[i].pos, V(0.25f * sinf(tt * 4), 0.32f, -0.3f))), 0.18f, 0.18f, tt * 3, rgba(255, 250, 225, 190), &g_tex_star);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

// the streak chip rides to the right of the pointer, or to its left near the right edge
static float chip_side(float x, float w) { return x + 38 + w > UI_W - UI_SAFE_X ? x - 38 - w : x + 38; }

static void draw_cursors(void) {
    bool play = s_phase == PH_PLAY;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < s_n; i++) {
            Player* P = &s_pl[i];
            if ((pass == 0) == P->human) continue;
            float x = P->x, y = P->y;
            GXColor col = PLAYER_COLORS[i];
            bool person = P->human && !P->autop;
            float alpha = s_phase == PH_INTRO || s_phase == PH_TALLY || s_phase == PH_CLEAR || s_phase == PH_MISS ? 0
                          : s_phase == PH_TIMEUP ? 1 - saturate(s_pt * 2) : saturate(s_pt / 0.25f);
            if (alpha <= 0) continue;
            // a rival's pointer is a faint companion: rings and streak chips are for the people playing
            if (!person) {
                d2_pointer(x, y, i, P->held ? 1.0f : 0.0f, alpha * 0.62f);
                continue;
            }
            if (play && P->held && P->charge > 0) {
                d2_ring(x, y, 18, 3.5f, 0, TAU_F, rgba(16, 20, 32, (u8)(110 * alpha)));
                if (P->charge >= 1) {
                    float pulse = 0.5f + 0.5f * sinf(s_time_total * 16);
                    d2_ring(x, y, 18 + pulse * 1.5f, 3.5f, 0, TAU_F, with_alpha(color_lerp(col, WHITE, 0.35f + 0.4f * pulse), alpha));
                } else {
                    d2_ring(x, y, 18, 3.5f, 0, TAU_F * P->charge, with_alpha(col, alpha));
                }
            } else if (play && P->cd > 0) {
                d2_ring(x, y, 9, 2, 0, TAU_F * (1 - P->cd / THROW_CD), with_alpha(WHITE, 0.5f * alpha));
            }
            if (play && P->press_t < 0.18f) {
                float u = P->press_t / 0.18f;
                d2_ring(x, y, 8 + 14 * ease_out_cubic(u), 3 * (1 - u) + 0.5f, 0, TAU_F, with_alpha(col, alpha * (1 - u)));
            }
            d2_pointer(x, y, i, P->held ? 1.0f : 0.0f, alpha * (P->ptr_ok ? 1.0f : 0.35f));
            text_font(FONT_DISPLAY);
            if (P->mult >= 2 && play) {
                float k = 1 + 0.15f * P->mult_pop;
                char m[16];
                snprintf(m, sizeof m, "x%d", P->mult);
                float w = (text_width(m, 17) + 16) * k, h = 20 * k, bx = chip_side(x, w), by = clampf(y + 30 - h * 0.5f, UI_SAFE_Y, UI_H - UI_SAFE_Y - h);
                d2_skew_rect(bx, by, w, h, 5, with_alpha(P->mult >= MAX_MULT ? C_GOLD : col, alpha));
                text_draw(m, bx + w * 0.5f + 2, by + h * 0.5f, 17 * k, ALIGN_CENTER, with_alpha(P->mult >= MAX_MULT ? C_INK : ink_on(col), alpha), NO_OUTLINE);
            }
            if (P->break_t < 0.5f && play) {
                float a = 1 - P->break_t / 0.5f;
                char m[16];
                snprintf(m, sizeof m, "x%d", P->last_mult);
                float w = text_width(m, 17) + 16, bx = chip_side(x, w), by = clampf(y + 20 + P->break_t * 36, UI_SAFE_Y, UI_H - UI_SAFE_Y - 20);
                d2_skew_rect(bx, by, w, 20, 5, rgba(110, 114, 124, (u8)(190 * a)));
                text_draw(m, bx + w * 0.5f + 2, by + 10, 17, ALIGN_CENTER, with_alpha(WHITE, a), NO_OUTLINE);
            }
            text_font(FONT_UI);
        }
}

static void draw_announce(void) {
    if (s_ann_t > 3.8f || !s_ann[0]) return;
    float a = saturate(s_ann_t / 0.2f) * (1 - smoothstep(3.4f, 3.8f, s_ann_t));
    float slide = (1 - ease_out_cubic(saturate(s_ann_t / 0.3f))) * 30;
    if (s_ann_big) text_font(FONT_DISPLAY);
    float size = s_ann_big ? 30 : 19, w = hud_glyph_text_width(s_ann, size) + 56, h = s_ann_big ? 44 : 34;
    // over the front board, where nothing stands and nobody points
    float x = UI_W * 0.5f - w * 0.5f + slide, y = s_ann_big ? 294 : 301;
    d2_skew_shadow(x, y + 3, w, h, 10, 0, 10, rgba(0, 10, 30, (u8)(70 * a)));
    if (s_ann_big) {
        d2_skew_rect_grad(x, y, w, h, 10, with_alpha(rgb(255, 216, 110), a), with_alpha(rgb(232, 168, 48), a));
        hud_glyph_text(s_ann, x + w * 0.5f, y + h * 0.5f, size, ALIGN_CENTER, with_alpha(C_INK, a), NO_OUTLINE);
    } else {
        d2_skew_rect(x, y, w, h, 8, rgba(18, 24, 40, (u8)(215 * a)));
        d2_skew_rect(x - 2, y, 7, h, 8, with_alpha(C_ACCENT, a));
        hud_glyph_text(s_ann, x + w * 0.5f + 3, y + h * 0.5f, size, ALIGN_CENTER, with_alpha(WHITE, a), NO_OUTLINE);
    }
    text_font(FONT_UI);
}

// points float up from the hit as outlined numerals, stacked so two never overlap and never under
// the clock
static void draw_popups(void) {
    float px[MAX_POP], py[MAX_POP], pw[MAX_POP], ph[MAX_POP];
    int n = 0;
    // oldest first: a new one makes way for those already up
    Popup* order[MAX_POP];
    for (int i = 0; i < MAX_POP; i++) {
        int k = i;
        for (; k > 0 && order[k - 1]->age < s_pop[i].age; k--) order[k] = order[k - 1];
        order[k] = &s_pop[i];
    }
    text_font(FONT_DISPLAY);
    for (int i = 0; i < MAX_POP; i++) {
        Popup* p = order[i];
        float x, y, life = p->big ? 1.2f : 0.9f;
        if (!p->used || !view_project(&s_vdraw, p->at, &x, &y)) continue;
        float size = p->big ? 32 : 22, w = text_width(p->txt, size), h = size * 0.8f;
        y -= 26 * ease_out_cubic(p->age / life);
        x = clampf(x, UI_SAFE_X + w * 0.5f + 2, UI_W - UI_SAFE_X - w * 0.5f - 2);
        const float cx = UI_W * 0.5f, half = 84 + w * 0.5f;
        if (y - h * 0.5f < 74 && fabsf(x - cx) < half) x = x < cx ? cx - half : cx + half;
        float want = 0;
        for (int k = 0; k < n; k++)
            if (fabsf(x - px[k]) < (w + pw[k]) * 0.5f + 3 && fabsf(y - want - py[k]) < (h + ph[k]) * 0.5f + 2) want = y - py[k] + (h + ph[k]) * 0.5f + 2;
        // no room left above: stack downwards
        if (y - want < UI_SAFE_Y + h * 0.5f + 2) {
            want = minf(0, y - UI_SAFE_Y - h * 0.5f - 2);
            for (int k = 0; k < n; k++)
                if (fabsf(x - px[k]) < (w + pw[k]) * 0.5f + 3 && fabsf(y - want - py[k]) < (h + ph[k]) * 0.5f + 2) want = y - py[k] - (h + ph[k]) * 0.5f - 2;
        }
        p->lift = p->age < DT * 1.5f ? want : approach(p->lift, want, 16.0f);
        y = maxf(y - p->lift, UI_SAFE_Y + h * 0.5f + 2);
        float a = saturate(p->age / 0.05f) * (1 - smoothstep(life - 0.25f, life, p->age)), k = 1.25f - 0.25f * ease_out_cubic(p->age / 0.14f);
        text_draw(p->txt, x, y, size * k, ALIGN_CENTER, with_alpha(p->col, a), with_alpha(p->edge, a));
        px[n] = x, py[n] = y, pw[n] = w, ph[n] = h;
        n++;
    }
    text_font(FONT_UI);
}

// who is who: a tag on each chip during the countdown, clear of the digits and the booth
static void draw_tags(void) {
    float a = s_ladder ? 0 : saturate(s_pt * 3) * (1 - smoothstep(2.3f, 2.9f, s_pt));
    if (s_phase != PH_INTRO || a <= 0) return;
    labels_begin();
    for (int i = 0; i < s_n; i++) {
        if (s_pl[i].human) continue;
        labels_add(i, chip_cx(i, s_n), HUD_CHIPS_TOP + 2, STYLE_NAME[s_pl[i].style], PLAYER_COLORS_DARK[i], WHITE, 2, a);
    }
    labels_draw();
}

static void panel(float x, float y, float w, float h, float a) {
    d2_shadow(x, y + 4, w, h, 6, 12, rgba(0, 12, 30, (u8)(80 * a)));
    d2_rrect(x, y, w, h, 6, rgba(250, 250, 248, (u8)(246 * a)));
}

static void draw_fit(const char* t, float x, float y, float size, float room, int align, GXColor c) {
    float w = text_width(t, size);
    text_draw(t, x, y, w > room ? size * room / w : size, align, c, NO_OUTLINE);
}

// bottom left, beside the score chip: the top corners have lanterns behind them
static void draw_ladder_hud(void) {
    if (!s_ladder || s_phase == PH_TALLY) return;
    const Stage* st = &STAGES[s_stage];
    float x = UI_SAFE_X, w = minf(256, UI_W * 0.5f - chip_w(1) * 0.5f - 14 - x), h = 74, y = HUD_CHIPS_TOP + HUD_CHIPS_H - h;
    panel(x, y, w, h, 1);
    d2_skew_rect(x, y, 88, 24, 6, C_NAVY);
    text_font(FONT_DISPLAY);
    char buf[48];
    snprintf(buf, sizeof buf, "STAGE %d / %d", s_stage + 1, (int)N_STAGES);
    text_draw(buf, x + 46, y + 12, 15, ALIGN_CENTER, WHITE, NO_OUTLINE);
    text_font(FONT_UI);
    text_draw("Tries", x + w - 51, y + 13, 13, ALIGN_RIGHT, rgb(100, 106, 124), NO_OUTLINE);
    for (int k = 0; k < 3; k++) d2_circle(x + w - 42 + k * 14, y + 13, 4.5f, k < s_tries ? C_ORANGE : rgba(40, 46, 64, 50));
    draw_fit(st->goal, x + 12, y + 39, 16, w - 24, ALIGN_LEFT, rgb(40, 46, 62));
    int need, have = stage_progress(&need);
    float k;
    if (st->kind == G_ACC) {
        have = s_pl[0].hits - s_pl[0].hits0;
        snprintf(buf, sizeof buf, "%d / %d  \xb7  %d%%", have, st->need2, stage_accuracy());
        k = saturate((float)have / st->need2);
    } else {
        char a[16], b[16];
        fmt_int(a, sizeof a, have > 0 ? have : 0);
        fmt_int(b, sizeof b, need);
        snprintf(buf, sizeof buf, "%s / %s", a, b);
        k = saturate((float)have / need);
    }
    float nw = text_width(buf, 15), bw = w - 24 - nw - 10;
    text_draw(buf, x + w - 12, y + 60, 15, ALIGN_RIGHT, rgb(60, 66, 84), NO_OUTLINE);
    d2_rect(x + 12, y + 58, bw, 5, rgb(214, 219, 227));
    d2_rect(x + 12, y + 58, bw * k, 5, C_ACCENT);
}

static void draw_stage_card(void) {
    if (!s_ladder || s_phase != PH_INTRO) return;
    const Stage* st = &STAGES[s_stage];
    float len = s_stage == s_stage0 ? INTRO_TIME : 1.8f;
    float a = saturate(s_pt / 0.25f) * (1 - smoothstep(len - 0.3f, len, s_pt));
    float w = 380, h = 100, x = UI_W * 0.5f - w * 0.5f + (1 - ease_out_cubic(saturate(s_pt / 0.3f))) * 24, y = 270;
    panel(x, y, w, h, a);
    d2_skew_rect(x, y, 150, 30, 8, with_alpha(C_NAVY, a));
    text_font(FONT_DISPLAY);
    char buf[32];
    snprintf(buf, sizeof buf, "STAGE %d", s_stage + 1);
    text_draw(buf, x + 76, y + 15, 21, ALIGN_CENTER, with_alpha(WHITE, a), NO_OUTLINE);
    text_draw(st->name, x + w * 0.5f, y + 52, 30, ALIGN_CENTER, with_alpha(C_INK, a), NO_OUTLINE);
    text_font(FONT_UI);
    static const char* LEFT[4] = {"", "Last try", "2 tries left", "3 tries for the whole ladder"};
    text_draw(LEFT[clampi(s_tries, 0, 3)], x + w - 14, y + 16, 14, ALIGN_RIGHT, with_alpha(rgb(100, 106, 124), a), NO_OUTLINE);
    text_draw(st->goal, x + w * 0.5f, y + 82, 18, ALIGN_CENTER, with_alpha(rgb(80, 88, 108), a), NO_OUTLINE);
}

static void draw_tally(void) {
    int place[MAX_PLAYERS];
    compute_places(place);
    static const char* ORD[] = {"", "1ST", "2ND", "3RD", "4TH"};
    // one line of cards, above the tallest head
    float row = UI_H, sx = 0, sy;
    for (int i = 0; i < s_n; i++)
        if (view_project(&s_vdraw, v3_add(s_pl[i].at, V(0, peb_height(&s_set.peb[i]) + 0.2f, 0)), &sx, &sy)) row = minf(row, sy);
    for (int i = 0; i < s_n; i++) {
        Player* P = &s_pl[i];
        float a = saturate((s_pt - 0.15f - i * 0.06f) / 0.2f);
        if (a <= 0) continue;
        // each card sits over its own peb, never wider than the chip spacing
        float w = minf(s_ladder ? 230 : 168, chip_w(s_n) + 4), h = 100;
        // a full row must fit inside the title-safe area, even on a 4:3 set
        if (s_n > 1) w = minf(w, (UI_W - 2 * UI_SAFE_X - (s_n - 1) * 6) / s_n);
        // columns follow the chips, so cards never collide whatever the tally camera does
        float x = clampf((s_n > 1 ? chip_cx(i, s_n) : sx) - w * 0.5f, UI_SAFE_X, UI_W - UI_SAFE_X - w);
        float y = clampf(row - h - 12, 64, HUD_CHIPS_TOP - h - 40) + (1 - a) * 10;
        panel(x, y, w, h, a);
        text_font(FONT_DISPLAY);
        char head[32];
        if (s_ladder) snprintf(head, sizeof head, s_cleared >= (int)N_STAGES ? "COMPLETE" : "STAGE %d", s_stage + 1);
        else snprintf(head, sizeof head, "%s", ORD[clampi(place[i], 1, 4)]);
        float tag = text_width(head, 18) + 30;
        d2_skew_rect(x, y, tag, 26, 7, with_alpha(PLAYER_COLORS_DARK[i], a));
        text_draw(head, x + 12, y + 13, 18, ALIGN_LEFT, with_alpha(WHITE, a), NO_OUTLINE);
        float k = ease_out_cubic(saturate((s_pt - 0.3f) / 0.7f));
        char pts[16];
        fmt_int(pts, sizeof pts, (int)(P->score * k + 0.5f));
        text_draw(pts, x + w * 0.5f, y + 54, 36, ALIGN_CENTER, with_alpha(C_INK, a), NO_OUTLINE);
        text_font(FONT_UI);
        draw_fit(s_set.peb[i].name, x + w - 12, y + 13, 14, w - tag - 20, ALIGN_RIGHT, with_alpha(rgb(90, 96, 114), a));
        int fair = P->throws - P->stolen, acc = fair > 0 ? P->hits * 100 / fair : 0;
        char line[48];
        if (s_ladder) snprintf(line, sizeof line, "%d cleared  \xb7  %d%% accuracy", s_cleared, acc);
        else snprintf(line, sizeof line, "%d%% accuracy  \xb7  best x%d", acc, mult_for(P->best_streak));
        if (text_width(line, 14) > w - 14) snprintf(line, sizeof line, "%d%%  \xb7  best x%d", acc, mult_for(P->best_streak));
        text_draw(line, x + w * 0.5f, y + 84, 14, ALIGN_CENTER, with_alpha(rgb(100, 106, 124), a), NO_OUTLINE);
        d2_rect(x + 12, y + h - 3, w - 24, 3, with_alpha(PLAYER_COLORS[i], a));
    }
}

static void draw_hud(void) {
    d2_begin();
    if (s_rush_glow > 0.01f) {
        u8 a = (u8)(50 * s_rush_glow * (0.75f + 0.25f * sinf(s_time_total * 4)));
        d2_rect_grad(0, 0, UI_W, 80, rgba(255, 190, 70, a), rgba(255, 190, 70, 0));
        d2_rect_grad(0, UI_H - 110, UI_W, 110, rgba(255, 190, 70, 0), rgba(255, 170, 50, a));
    }
    draw_announce();
    char lab[MAX_PLAYERS][16];
    const char* labels[MAX_PLAYERS] = {0};
    int top = 0, mask = 0;
    for (int i = 0; i < s_n; i++) top = s_pl[i].score > top ? s_pl[i].score : top;
    for (int i = 0; i < s_n; i++) {
        fmt_int(lab[i], sizeof lab[i], (int)(s_pl[i].shown + 0.5f));
        labels[i] = lab[i];
        if (top > 0 && s_pl[i].score == top && s_n > 1) mask |= 1 << i;
    }
    hud_scores(&s_set, labels, mask);
    draw_ladder_hud();
    draw_stage_card();
    draw_popups();
    if (s_phase != PH_TALLY) hud_timer(s_phase == PH_INTRO ? s_len : s_len - s_clock);
    draw_cursors();
    draw_tags();
    if (s_phase == PH_INTRO && (!s_ladder || s_stage == s_stage0)) hud_countdown(s_pt);
    else if (s_phase == PH_PLAY && s_pt < 1.2f) hud_countdown(INTRO_TIME + s_pt);
    if (s_phase == PH_TIMEUP) hud_banner(s_ladder ? "LADDER OVER" : "TIME UP", s_pt, rgb(214, 104, 46));
    if (s_phase == PH_MISS) {
        hud_banner(s_stage_failed ? "PUFFERFISH" : "STAGE MISSED", s_pt, rgb(214, 104, 46));
        if (s_pt > 0.3f) {
            float a = saturate((s_pt - 0.3f) / 0.2f) * (1 - smoothstep(1.6f, 1.85f, s_pt));
            text_font(FONT_DISPLAY);
            text_draw(s_tries > 1 ? (s_tries == 2 ? "2 tries left" : "3 tries left") : "Last try", UI_W * 0.5f, UI_H * 0.42f + 78, 26, ALIGN_CENTER,
                      with_alpha(WHITE, a), with_alpha(C_INK, a * 0.6f));
            text_font(FONT_UI);
        }
    }
    if (s_phase == PH_CLEAR) {
        hud_banner(s_stage + 1 >= (int)N_STAGES ? "LADDER CLEAR" : "STAGE CLEAR", s_pt, C_TEAL);
        if (s_pt > 0.4f && s_pt < 2.1f) {
            float a = saturate((s_pt - 0.4f) / 0.2f) * (1 - smoothstep(1.8f, 2.1f, s_pt));
            char b[32];
            snprintf(b, sizeof b, "+%d  stage bonus", s_bonus);
            text_font(FONT_DISPLAY);
            text_draw(b, UI_W * 0.5f, UI_H * 0.42f + 78, 26, ALIGN_CENTER, with_alpha(WHITE, a), with_alpha(C_INK, a * 0.6f));
            text_font(FONT_UI);
        }
    }
    if (s_phase == PH_TALLY) draw_tally();
    if (s_flash > 0.01f) d2_rect(0, 0, UI_W, UI_H, rgba(255, 246, 226, (u8)(s_flash * 60)));
}

static void draw(void) {
    if (test_active()) pause_script_draw();
    camera_for_frame();
    world_draw_sky();
    world_draw_island();
    draw_world();
    world_draw_sea(0);
    draw_glows();
    fx_draw();
    draw_hud();
}

// ---------------------------------------------------------------- results / icon

static void results(MatchResult* r) {
    snprintf(r->stat_name, sizeof r->stat_name, "Points");
    for (int i = 0; i < s_n; i++) {
        r->score[i] = s_pl[i].score;
        char p[16];
        fmt_int(p, sizeof p, s_pl[i].score);
        if (s_ladder) snprintf(r->label[i], sizeof r->label[i], "%.9s (stage %u)", p, (unsigned)(s_stage + 1) % 100u);
        else snprintf(r->label[i], sizeof r->label[i], "%s pts", p);
    }
    r->record_score = record_of();
}

static void shutdown(void) {
    test_exempt_frame();
    free_meshes();
    world_set_time(s_prev_time);
    music_set_tempo(1.0f);
    audio_ambience_volume(1.0f);
    audio_ambience(AMB_NONE, false);
    for (int i = 0; i < s_n; i++)
        if (s_pl[i].bot) sim_hold(s_pl[i].pad, 0);
}

// emblem: a carved mask on a navy roundel with a coconut arcing in
static void icon(float cx, float cy, float size, float t) {
    float s = size / 100.0f;
    d2_circle(cx, cy, 48 * s, C_BRASS);
    d2_circle_grad(cx, cy, 45 * s, rgb(44, 64, 104), C_NAVY);
    float tx = cx - 8 * s, ty = cy + 8 * s;
    for (int i = 0; i < 3; i++) {
        float a = (i - 1) * 0.5f;
        d2_image_rot(&g_tex_dot, tx + sinf(a) * 14 * s, ty - 36 * s, 11 * s, 30 * s, a, i == 1 ? rgb(98, 140, 82) : rgb(78, 120, 70));
    }
    d2_rrect(tx - 20 * s, ty - 30 * s, 40 * s, 56 * s, 6 * s, rgb(112, 70, 42));
    d2_rrect(tx - 18 * s, ty - 28 * s, 36 * s, 52 * s, 5 * s, rgb(170, 110, 66));
    d2_rect(tx - 16 * s, ty - 21 * s, 32 * s, 3.5f * s, C_TEAL);
    d2_rect(tx - 16 * s, ty - 15 * s, 32 * s, 4 * s, rgb(112, 70, 42));
    for (int k = -1; k <= 1; k += 2) {
        d2_circle(tx + k * 8 * s, ty - 6 * s, 6 * s, rgb(52, 32, 24));
        d2_circle(tx + k * 8 * s, ty - 6 * s, 4.5f * s, rgb(236, 226, 204));
        d2_circle(tx + k * 7.6f * s, ty - 6.4f * s, 2.2f * s, rgb(30, 22, 18));
        d2_rect(tx + k * 13 * s - 1 * s, ty + 1 * s, 2.5f * s, 7 * s, C_ORANGE);
    }
    d2_rrect(tx - 3 * s, ty - 4 * s, 6 * s, 11 * s, 2 * s, rgb(112, 70, 42));
    d2_rect(tx - 12 * s, ty + 10 * s, 24 * s, 8 * s, rgb(52, 32, 24));
    for (int k = 0; k < 4; k++) d2_rect(tx - 9.5f * s + k * 5 * s, ty + 10.5f * s, 3.8f * s, 3.4f * s, rgb(236, 226, 204));
    float bob = sinf(t * 2.5f) * 2 * s, ccx = cx + 25 * s, ccy = cy - 22 * s + bob;
    for (int k = 0; k < 3; k++) d2_line(ccx + 13 * s + k * 4 * s, ccy + 8 * s - k * 5 * s, ccx + 24 * s + k * 4 * s, ccy + 12 * s - k * 5 * s, 2 * s, rgba(238, 228, 206, 150));
    d2_circle(ccx, ccy, 12 * s, rgb(84, 52, 30));
    d2_circle(ccx - 1.5f * s, ccy - 1.5f * s, 10 * s, rgb(126, 82, 48));
    d2_circle(ccx - 3 * s, ccy - 4 * s, 1.5f * s, rgb(54, 32, 20));
    d2_circle(ccx + 1 * s, ccy - 5 * s, 1.5f * s, rgb(54, 32, 20));
}

const GameDef game_toss = {
    "toss",
    "Tiki Toss",
    "A boardwalk shooting gallery. Lead the movers, chase the gold.",
    {"[PTR] Aim, and lead anything that moves", "[A] Release to throw a coconut", "[A] Hold longer for a power throw", "[PTR] Steer clear of the pufferfish"},
    {214, 104, 46, 255},
    MUS_TOSS,
    1,
    4,
    init,
    update,
    draw,
    results,
    shutdown,
    icon,
    .goal = "Score the most in one minute. Gold is worth the most.",
    .goal_solo = "Twelve stages, each with a goal of its own. Three tries in all.",
};
