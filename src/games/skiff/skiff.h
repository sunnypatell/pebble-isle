// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// harbor havoc internals shared by the skiff_*.c files (not part of the engine api)
#ifndef SKIFF_H
#define SKIFF_H

#include "../../core/common.h"
#include "../../core/game.h"
#include "../../core/gfx.h"
#include "../../core/pebs.h"

// ---- arena frame: local x right, z toward the camera, y up; water level is y = 0.
// the harbour sits in the island's bay, axis aligned with the world
#define ARENA_HX      14.0f        // inner water half extents
#define ARENA_HZ      8.6f
#define WALL_T        1.3f         // sea wall thickness
#define WALL_TOP      0.95f        // sea wall top above the water
#define BALL_Y        0.62f        // cannonball flight height
#define SEA_DROP      0.75f        // the open sea is drawn this far down so its swell never pokes through the harbour

// ---- water grid
#define WG_CELL       0.5f
#define WG_NX         62           // cells across x
#define WG_NZ         40
#define WG_VX         (WG_NX + 1)
#define WG_VZ         (WG_NZ + 1)
#define WG_X0         (-WG_NX * WG_CELL * 0.5f)
#define WG_Z0         (-WG_NZ * WG_CELL * 0.5f)

// ---- boats
#define BOAT_SCALE    1.22f        // the hull is modelled at 2.5 units and drawn at this scale
#define BOAT_R        0.68f        // hull is two circles of this radius
#define BOAT_OFS      0.70f        // circle centers fore and aft of the middle
#define MAX_BOATS     8
#define MAX_BALLS     40
#define MAX_MINES     12
#define MAX_DEBRIS    64
#define BALLS_PER     3            // balls in flight per boat
#define MINES_PER     2
#define BALL_R        0.21f
#define BALL_SPEED    8.6f
#define BALL_LIFE     3.4f
#define MINE_R        0.32f
#define MINE_ARM      1.1f
#define MINE_LIFE     14.0f
#define MINE_BLAST    1.9f

// ---- layout primitives
enum { OB_WALL, OB_PONTOON, OB_JETTY, OB_HULL, OB_CRATES, OB_BARRELS, OB_POST, OB_BOOM };
typedef struct {
    u8 kind;
    bool round, alive, solid_ball, solid_boat;
    float x, z, hx, hz, yaw, r;    // box (half extents, yaw) or circle (r)
    float c, s;                    // cached cos/sin of yaw
    int hp, variant;
    float hit_t, bob;
    float px, pz, yaw0, yaw1;      // booms: hinge point and the open and closed headings
} Obstacle;
#define MAX_OBS 48

typedef struct {
    const char* name;
    Obstacle obs[MAX_OBS];
    int nobs;
    float spawn[4][3];             // x, z, heading
    V3 lamps[12];
    int nlamps;
    float boom_at;                 // round time the booms swing shut (0 = never)
    float sand_x, sand_z, sand_r;  // a sandbar that drags at hulls (r 0 = none)
    float current;                 // strength of the harbour eddy (0 = slack water)
} Arena;

extern Arena g_arena;
extern V3 g_org;                   // arena origin in the world

// broadway has no hardware square root: estimate plus one newton step (~1e-4 relative)
static inline float sk_rsqrt(float x) {
    double y;
    __asm__("frsqrte %0,%1" : "=f"(y) : "f"((double)x));
    float f = (float)y;
    return f * (1.5f - 0.5f * x * f * f);
}

static inline V3 to_world(float x, float y, float z) { return v3(g_org.x + x, g_org.y + y, g_org.z + z); }

// key light for the play area: the world sun's bearing and colour, lifted so decks and wall
// tops read; g_key_to points toward the light. g_glint_to is the low sun the water glitters with
extern V3 g_key_to, g_glint_to;
extern GXColor g_key_col, g_key_amb;
void key_light_init(void);
static inline void key_light_apply(void) { gfx_sun(v3_scale(g_key_to, -1), g_key_col, g_key_amb); }

// ---- arena (skiff_arena.c)
enum { LAYOUT_LANTERN_QUAY, LAYOUT_BOATYARD, LAYOUT_COUNT };
void arena_build(int layout);
// the harbour eddy at a point: a slow circulation round the basin
void arena_current(float x, float z, float* vx, float* vz);
// 0 in open water, up to 1 over the middle of the sandbar
float arena_shallow(float x, float z);
// pushes a circle out of solid boat geometry; returns true with the contact normal if it touched
bool arena_push_circle(float* x, float* z, float r, float* nx, float* nz, int* hit_obs);
// first obstacle a moving ball touches this step: returns its index (or -1) and the reflect normal
int  arena_ball_hit(float x, float z, float r, float* nx, float* nz);
bool arena_point_solid(float x, float z, float pad);
bool arena_point_masonry(float x, float z);
void arena_meshes_build(void);
void arena_meshes_free(void);
void arena_draw(float t);
void arena_draw_glows(float t);
// moves the booms for the round clock; returns true on the frame they start to swing
bool arena_booms_update(float clock);

// ---- water (skiff_water.c)
void  water_init(void);
void  water_free(void);
void  water_bake_view(V3 eye_world);
void  water_reset(void);
void  water_step(void);
void  water_draw(float t);
float water_height(float x, float z);
float water_level(float x, float z);
float water_crest(float x, float z, float r);
void  water_gradient(float x, float z, float* gx, float* gz);
void  water_push(float x, float z, float r, float amount);     // depress (amount > 0) or raise the surface
void  water_foam(float x, float z, float r, float amount);
void  water_ring(float x, float z, float r, float amount);      // splash: a ring of displacement plus foam
u32   water_digest(void);

// ---- art (skiff_art.c)
void sk_tex_build(void);
void sk_tex_free(void);
// toon-ramp lighting x vertex color x a detail texture (NULL = plain toon), tinted
void sk_draw(const Mesh* m, Mtx model, const Texture* detail, GXColor tint);
void sk_draw_unlit_tex(const Mesh* m, Mtx model, const Texture* tex, GXColor tint);
extern Texture g_tx_coping, g_tx_wood, g_tx_stone, g_tx_water, g_tx_glint, g_tx_foam, g_tx_ring;
float sk_noise(float x, float y, int px, int py);
float sk_hash(int x, int y);
// builder helpers: T * Ry * Rx * Rz * S
void sk_trs(Mtx out, V3 p, V3 r, V3 s);
// a quad wound to face out, whatever order its corners come in (pa, pb, pc: the first three)
void sk_quad_out(u16 a, u16 b, u16 c, u16 d, V3 pa, V3 pb, V3 pc, V3 out);
void sk_box(V3 c, V3 size, V3 rot, GXColor col);
void sk_box_uv(V3 c, V3 size, V3 rot, GXColor col, float uv_scale);
void sk_beam(V3 a, V3 b, float w, float h, GXColor col);
void sk_cyl(V3 base, float r, float h, int seg, GXColor col, bool caps);

// ---- boats, balls, mines (skiff_boat.c)
enum { BK_SKIFF, BK_GUNBUOY, BK_DINGHY, BK_HUNTER, BK_MORTAR, BK_SCOUT, BK_IRONCLAD, BK_COUNT };
typedef struct {
    bool used, alive, sinking;
    int slot, kind, hp, team;
    float scl;                    // hull size relative to a skiff
    float x, z, vx, vz, h, w;     // position, velocity, heading (mtx_trs yaw: +z local -> (sin h, cos h)), yaw rate
    float thr, steer;             // applied controls after smoothing
    float in_x, in_z;             // desired travel direction in arena space, length 0..1
    float aim_x, aim_z;           // where the cannon should point
    bool in_fire, in_mine;        // requests this step
    float turret, fire_cd, mine_cd, spawn_t;
    int balls, mines;
    float roll, roll_v, pitch, pitch_v, heave, heave_v;
    float recoil, flash, sink_t, motor_yaw, speed, scrape_t, hit_t;
    float swim_x, swim_z;         // where the skipper is swimming after a sinking
    bool visible;                 // false while hidden in a fog bank
    float glimpse;                // still lit by its last shot
    int sinks, shots, hits, banks, mines_laid;
    PebPose pose;
    float peb_yaw;
} Boat;

typedef struct { bool used; int owner, bounces; float x, z, vx, vz, t, y, life, hop; } Ball;
typedef struct { bool used, armed; int owner; float x, z, vx, vz, t, life; } Mine;

extern Boat g_boat[MAX_BOATS];
extern int g_nboats;
extern Ball g_ball[MAX_BALLS];
extern Mine g_mine[MAX_MINES];
extern Rng g_srng;
extern int g_freeze;
extern bool g_live;              // the round is on: helms, triggers and reload timers run
extern bool g_truce;             // the round is decided: what is still in the air does no harm
extern float g_shake, g_time;
extern const GXColor HULL_PAINT[MAX_PLAYERS];

void boats_build(void);
void boats_free(void);
void boats_reset(void);
void boat_spawn(int i, int slot, int kind, float x, float z, float h);
void boats_step(bool live);       // physics always; firing and damage only when live
void boats_shadow_pass(float t);
void boats_draw(float t);
void boats_draw_after_water(float t);
void boat_draw_moored(float x, float z, float yaw, float t);
void boat_draw_aim(int i, float alpha);
float boat_max_speed(void);
void boat_muzzle(const Boat* b, float* x, float* z);
int  balls_of(int owner);
void balls_spend(void);           // everything still flying drops into the water
float boat_radius(const Boat* b);
#define MAX_SHELLS 8
typedef struct { bool used; int owner; float x0, z0, x1, z1, t, dur; } Shell;
extern Shell g_shell[MAX_SHELLS];

// ---- cpu brains (skiff_ai.c); the autotest bot runs the same brain through the real pad
enum { ST_HUNTER, ST_SNIPER, ST_TRICKSTER, ST_BRAWLER, ST_COUNT };
typedef struct { float dx, dz, ax, az; bool fire, mine; } AiOut;
void ai_init(int i, int skill, int style, u32 seed);
void ai_update(int i, AiOut* out);
// mission craft: each kind gets its own brain; px/pz is a dinghy's patrol turn point
void ai_init_kind(int i, int kind, float px, float pz, u32 seed);
void enemy_update(int i, AiOut* out);
const char* ai_style_name(int style);

// ---- flow callbacks (skiff.c)
const Peb* skiff_peb_of(int slot);
void game_on_sink(int victim, int killer, int cause);
void game_on_hit(int victim, int shooter);
void game_rumble(int slot, int frames);
void game_on_bank(int shooter);
enum { CAUSE_BALL, CAUSE_MINE, CAUSE_OWN };

#endif
