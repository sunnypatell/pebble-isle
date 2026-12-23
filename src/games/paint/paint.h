// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// paint panic internals shared by the paint_*.c files (not part of the engine api)
#ifndef PAINT_H
#define PAINT_H

#include "../../core/common.h"
#include "../../core/game.h"
#include "../../core/gfx.h"
#include "../../core/pebs.h"

// ---- arena and paint grid (local coords: arena center is the origin, y up) ----
// one arena unit is this many world units: the players stand as tall as the townsfolk watching them
#define ARENA_S       0.6f
#define ARENA_HALF    10.0f
#define ARENA_CORNER  3.0f
#define GRID          96
#define CELL          (2.0f * ARENA_HALF / GRID)
#define TEXN          (GRID * 2)
#define CELL_SOLID    255          // the curb and beyond
#define CELL_PROP     254          // under a prop
#define IS_SOLID(c)   ((c) >= CELL_PROP)
#define REG           8
#define REGN          (GRID / REG)
#define NAV           32
#define NAVC          (2.0f * ARENA_HALF / NAV)

// ---- tuning ----
#define PEB_R         0.42f
#define PEB_SCALE     2.0f
#define RUN_SPEED     4.6f
#define BOMB_RANGE    7.0f
#define BOMB_COST     0.34f
#define INK_REFILL    0.2f
#define SPLAT_R       1.6f
#define MEGA_R        2.6f
#define BURST_R       2.8f
#define BURST_STUN_R  1.9f
#define TRAIL_R       0.3f
#define ROLLER_R      0.95f
#define DASH_R        0.66f
#define DASH_CD       1.5f
#define MATCH_TIME    75.0f
#define FINAL_TIME    10.0f
#define PICKUP_TIME   6.0f
#define MAX_POCKET    200          // largest enclosed area (cells) one encircle can claim

// the arena frame sits in the plaza at world_spot and turns with the clearing's natural facing
extern float g_arena_yaw, g_arena_c, g_arena_s;
static inline V3 arena_to_world(V3 org, float x, float y, float z) {
    x *= ARENA_S; z *= ARENA_S;
    return v3(org.x + g_arena_c * x + g_arena_s * z, org.y + y * ARENA_S, org.z - g_arena_s * x + g_arena_c * z);
}
static inline void world_to_arena(V3 org, V3 w, float* x, float* z) {
    float dx = (w.x - org.x) / ARENA_S, dz = (w.z - org.z) / ARENA_S;
    *x = g_arena_c * dx - g_arena_s * dz;
    *z = g_arena_s * dx + g_arena_c * dz;
}

enum { OB_FOUNTAIN, OB_PLANTER, OB_CRATE, OB_BENCH };
typedef struct { int kind; float x, z, hx, hz, r, yaw; int variant; } Obstacle;
#define MAX_OBS 13

enum { PK_ROLLER, PK_MEGA, PK_SNEAKERS, PK_COUNT };

// cpu personalities: each plays a different game, the skill dial only sharpens it
enum { ARCH_PAINTER, ARCH_BRAWLER, ARCH_SNIPER, ARCH_LASSO, ARCH_COUNT };

// one frame of controller state; humans read it from g_pad, cpus from their brain
typedef struct {
    float px, py;
    bool  valid;
    u32   held;
    bool  shake;
} VPad;

typedef struct {
    float x, z, vx, vz, kx, kz, yaw, speed;
    float tx, tz; bool has_target;
    float ink, bomb_cd, throw_t, throw_anim; float throw_x, throw_z;
    float dash_t, dash_cd, dash_dx, dash_dz;
    float stun_t, immune_t, stagger_t;
    float super, super_full_t;
    float roller_t, sneak_t, roll_in; int mega;
    float face_t; PebFace face;
    GXColor tint; float tint_a;
    PebPose pose;
    float squash_v;
    float fleck_t, voice_t, empty_t, step_t;
    float aim_x, aim_z;
    float ptr_x, ptr_y; bool ptr_ok; float press;
    bool outside; float loop_cd, loop_delay, loop_sweep, loop_x, loop_z; bool loop_req;
    u32 held_prev, late_down; bool late_shake; float bomb_buf;
    int bombs, hits, got_hit, supers, pickups, cells, steals, pockets, pocket_cells, thefts;
} Player;

typedef struct { bool alive; int owner; bool mega; float x0, z0, x1, z1, t, dur, h, spin; } Bomb;
#define MAX_BOMBS 24

typedef struct { bool alive; int kind; float x, z, t, life; } Pickup;
#define MAX_PICKUPS 3

// what just happened to a player, and the floor it won them: "Direct hit", "+2.1%", "Encircled +1.4%"
typedef struct { bool alive; int owner; float x, z, age, gain; const char* text; } Callout;

enum { PH_CARD, PH_COUNT, PH_PLAY, PH_TIMEUP, PH_TALLY, PH_RESULT, PH_LADDER_END };

// a challenge ladder stage: a set layout, rivals and a target to reach
typedef struct {
    const char* name;
    const char* brief;
    float time, target;
    bool must_win;
    int layout, nrivals;
    u8 arch[3], skill[3];
    u8 prepaint;          // rivals start with this many splats of paint each
    float pickup_rate;    // spawn interval multiplier (lower = more pickups)
} Stage;
#define LADDER_LEN 15
extern const Stage LADDER[LADDER_LEN];

typedef struct {
    MatchSetup setup;
    int n;
    V3 org;
    int phase;
    float phase_t, count_t, time_left, match_time, final_t, flash_t;
    int play_frames, hitpause;
    float shake;
    GXColor flash_col;
    Camera cam_play, cam;
    Obstacle obs[MAX_OBS]; int nobs, layout;
    Player pl[MAX_PLAYERS];
    Bomb bombs[MAX_BOMBS];
    Pickup pk[MAX_PICKUPS]; float pk_timer, pk_rate; bool final_drop;
    Callout calls[MAX_PLAYERS][2];   // the live one, and the last one fading out
    int skill[MAX_PLAYERS], arch[MAX_PLAYERS];
    bool bot[MAX_PLAYERS];
    float pct[MAX_PLAYERS];
    int leader;
    float water[3];                  // the fountain, drifting toward the leader's paint
    float banner_t;                  // since TIME UP
    int burst_seen;                  // how often the burst prompt has had its turn
    float burst_hint;
    int loop_turn;
    // tally
    float shown[MAX_PLAYERS];
    int winner_mask, tick_last;
    bool revealed, finished;
    float hero_a;                    // where the camera stands for the winner
    // challenge ladder (exactly one participant)
    bool ladder;
    int stage, lives, cleared, best_stage, stages_left;
    bool stage_won, curve;
    int stage_tries;
    // remotes that dropped mid-match: a cpu drives the slot until they come back
    bool dc[MAX_PLAYERS];
    float auto_t[MAX_PLAYERS];   // seconds of play a cpu has covered for each remote
    // autotest robustness: fuzzed inputs over back-to-back matches, and monotonic timer checks
    bool fuzz;
    int fuzz_left, fuzz_matches, fuzz_steps, dc_at, rc_at;
    Rng fuzz_rng;
    float fz_t[MAX_PLAYERS], fz_x[MAX_PLAYERS], fz_y[MAX_PLAYERS];
    bool fz_valid[MAX_PLAYERS];
    u32 fz_held[MAX_PLAYERS];
    float prev_cd[MAX_PLAYERS][3], prev_time;
    // pause probe: the bot pauses the match mid-throw, draw() (which keeps running) resumes it
    int pause_at, pause_state, paused_draws, pause_bombs;
    // fun metrics (autotest)
    int lead_changes, lead_now, lead60;
    float lead_time[MAX_PLAYERS], lead_sample_t;
    Rng rng;
} PaintGame;

extern PaintGame g_pg;

// ---- section timers for the autotest log (per-frame ms; maxima are logged at the end)
enum { PF_AI, PF_NAV, PF_STEP, PF_SPLAT, PF_BOMBS, PF_UPLOAD, PF_LOOP, PF_DRAW, PF_COUNT };
extern float g_prof[PF_COUNT];
u64 prof_now(void);
void prof_add(int k, u64 t0);

// ---- paint_grid.c: territory grid, paint texture, navigation ----
typedef struct { int gained, stolen, from[MAX_PLAYERS]; } PaintResult;
void  grid_init(const Obstacle* obs, int n);
void  grid_free(void);
int   grid_splat(float x, float z, float r, int owner, u32 seed, float dir, bool los, PaintResult* res);
int   grid_capsule(float x0, float z0, float x1, float z1, float r, int owner, PaintResult* res);
// claims small rival-free pockets walled in by the owner's paint; returns cells claimed and the biggest pocket's center
int   grid_encircle(int owner, const float* rivals_xz, int nrivals, int max_cells, PaintResult* res, float* cx, float* cz);
GXColor paint_color(int slot);                 // the paint tone of a slot (deeper than the ui color)
int   grid_owner_at(float x, float z);        // -2 solid, -1 empty, else slot
bool  grid_selfcheck(void);                   // counts and region tallies agree with the cells
int   grid_count(int slot);
int   grid_paintable(void);
float grid_pct(int slot);
float grid_splat_value(float x, float z, float r, int me, float w_enemy, int bounty_slot);
void  grid_region(int rx, int rz, int out[6]);  // [0] empty, [1..4] slots, [5] paintable
void  grid_upload(void);
void  grid_draw(V3 org);
int   grid_texels_last(void);
float arena_sdf(float x, float z);
float obstacles_sdf(float x, float z);
void  sdf_push(float* x, float* z, float* vx, float* vz, float r);
int   nav_path(float x0, float z0, float x1, float z1, float* out_xz, int max_pts);
bool  nav_los(float x0, float z0, float x1, float z1, float r);
bool  nav_free_point(float* x, float* z);

// ---- paint_art.c: meshes, props and decal drawing ----
void art_init(void);
void art_free(void);
void art_draw_floor(V3 org);
void art_draw_arena(V3 org, float t);
void art_draw_obstacles(V3 org, const Obstacle* obs, int n, float t, GXColor water);
void art_prop_shadows(V3 org, const Obstacle* obs, int n);
void art_draw_bomb(V3 pos, int slot, float spin, float scale, float stretch, bool mega);
void art_draw_pickup(V3 pos, int kind, float t, float scale);
void art_draw_roller(V3 pos, float yaw, int slot, float back);
void art_decal_begin(void);
void art_decal_end(void);
void art_ground_ring(V3 c, float r0, float r1, float a0, float a1, GXColor col);
void art_ground_disc(V3 c, float r, GXColor col);
void art_ground_reticle(V3 c, float r, float spin, GXColor col);
void art_icon(float cx, float cy, float size, float t);

// ---- paint_ai.c: cpu brains and the autotest bot ----
void ai_init(int slot, int skill, int arch, u32 seed);
void ai_update(int slot, VPad* out);
const char* ai_arch_name(int arch);

#endif
