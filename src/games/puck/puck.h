// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// pier puck internals shared by the puck_*.c files (not part of the engine api)
#ifndef PI_PUCK_INTERNAL_H
#define PI_PUCK_INTERNAL_H

#include "../../core/common.h"
#include "../../core/game.h"
#include "../../core/gfx.h"
#include "../../core/pebs.h"

// ---- table-local space: origin at the centre of the playing surface, y up, x along the
// table (left goal at -x), z toward the camera. the camera sits at +z looking toward -z
#define TABLE_H     0.56f          // surface height above the deck (waist height on a scaled peb)
#define PEB_SCALE   1.32f
#define FAN_SCALE   1.2f
// the playing surface's half extents depend on the table (long 1v1/2v2 or square for 3-4)
extern float g_hl, g_hw;
#define HL          g_hl
#define HW          g_hw
#define RECT_HL     1.35f
#define RECT_HW     0.85f
#define SQUARE_H    1.12f
#define CORNER_R    0.16f          // rounded rail corners
#define CORNER_SEG  6
extern float g_goal_hw;            // goal mouth half width: wider on the crowded square table
#define GOAL_HW     g_goal_hw
#define POCKET_D    0.16f          // depth of the goal slot behind the end rail
#define END_W       0.26f          // end block depth past the end rail line
#define PUCK_R      0.078f
#define PUCK_H      0.032f
#define MALLET_R    0.120f
#define RAIL_H      0.075f         // rail top above the surface
#define RAIL_W      0.11f          // rail top width
#define ROD_R       0.022f         // brass bumper rod along the rail's inner face

// ---- feel
#define SUB         4              // physics substeps per 60 hz frame
extern float g_puck_max, g_glide;   // top speed (u/s) and glide loss per second; the ladder varies them
#define PUCK_MAX    g_puck_max
#define MALLET_VMAX 6.2f
#define MALLET_AMAX 110.0f
#define HEAVY_VMAX  3.6f
#define HEAVY_AMAX  45.0f
#define LUNGE_V     9.5f
#define LUNGE_T     0.14f
#define LUNGE_CD    1.4f

#define MAX_PUCKS   4
#define MAX_MALLETS 4
#define MAX_WALLS   96
#define MAX_POSTS   16
#define MAX_GOALS   4
#define MAX_BUMPERS 4
#define MAX_EVENTS  48
#define MAX_RAIL_PTS 40

typedef struct { float x, z; } V2;
static inline V2 v2(float x, float z) { V2 r = {x, z}; return r; }
static inline V2 v2_add(V2 a, V2 b) { return v2(a.x + b.x, a.z + b.z); }
static inline V2 v2_sub(V2 a, V2 b) { return v2(a.x - b.x, a.z - b.z); }
static inline V2 v2_scale(V2 a, float s) { return v2(a.x * s, a.z * s); }
static inline float v2_dot(V2 a, V2 b) { return a.x * b.x + a.z * b.z; }
static inline float v2_cross(V2 a, V2 b) { return a.x * b.z - a.z * b.x; }
static inline float v2_len(V2 a) { return sqrtf(a.x * a.x + a.z * a.z); }
static inline V2 v2_norm(V2 a) { float l = v2_len(a); return l > 1e-6f ? v2_scale(a, 1.0f / l) : v2(0, 0); }
static inline V2 v2_lerp(V2 a, V2 b, float t) { return v2(a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t); }
static inline V2 v2_perp(V2 a) { return v2(-a.z, a.x); }
static inline V3 v2_to3(V2 a, float y) { return v3(a.x, y, a.z); }

// ---- table geometry
typedef struct { V2 a, b, n; float e; } Wall;          // one-sided, n points into the play area
typedef struct { V2 c, out; float hw; int side; } Goal; // mouth centre, outward normal, half width, perimeter side
typedef struct { V2 c; float r; } Bumper;
typedef struct { V2 v[6]; int n; } Zone;                // convex, counter-clockwise in x/z

typedef struct {
    int nwall, npost, ngoal, nbump;
    Wall wall[MAX_WALLS];
    V2 post[MAX_POSTS];
    Goal goal[MAX_GOALS];
    Bumper bump[MAX_BUMPERS];
    // perimeter sides: 0 left (-x), 1 right (+x), 2 far (-z), 3 near (+z); goal index or -1
    int side_goal[4];
    float xo, zo;              // outer frame half extents
    // rail polylines for the art (each runs post to post round the table)
    int nrail;
    int rail_n[MAX_GOALS];
    V2 rail[MAX_GOALS][MAX_RAIL_PTS];
} Table;

// ---- dynamic bodies
typedef struct {
    bool live;                 // on the table and simulated
    bool sinking;              // dropped into a goal slot, animating
    V2 p, v;
    float ang, spin;           // visual spin
    float y, vy;               // drop animation height
    int goal;                  // goal it went into
    int last_touch;            // slot, -1 = nobody
    int rival_touch;           // the slot that touched it before last_touch
    float slow_t;              // seconds below the keep-alive speed
    float trail_t;
} Puck;

typedef struct {
    V2 p, v, target;
    V2 p0, p1;                 // substep sweep
    float r;
    bool heavy;
    float lunge_t, lunge_cd;
    V2 lunge_dir;
    Zone zone;
    float hit_cd;              // throttles hit sounds
} Mallet;

enum { EV_MALLET, EV_RAIL, EV_POST, EV_PUCK, EV_BUMPER, EV_GOAL, EV_SQUEEZE };
typedef struct { u8 kind; s8 puck, slot, goal; V2 at, n; float speed; } Event;

typedef struct {
    Table t;
    Puck puck[MAX_PUCKS];
    Mallet mal[MAX_MALLETS];
    int nmal;
    bool held;                 // countdown: mallets move, pucks do not
    Event ev[MAX_EVENTS];
    int nev, ev_dropped;
    int iter_cap_hits;         // substeps that ran out of event iterations (robustness metric)
} Phys;

extern Phys g_ph;

// puck_phys.c
// goal_mask bit = perimeter side with a goal
void table_build(Table* t, float hl, float hw, int goal_mask, float goal_hw);
void zone_rect(Zone* z, float x0, float z0, float x1, float z1);
void zone_inset(Zone* z, float r);     // shrinks a convex zone by r on every edge
// a perimeter side's frame: tangent t, outward o, rail line H out from the centre, half length L
void table_side(int side, V2* t, V2* o, float* H, float* L);

enum { MODE_DUEL, MODE_TEAMS, MODE_FFA };
extern int g_mode;
#define TEAM_SPLIT 0.42f               // 2v2: the partners' zones meet at x = +-HL * this
V2   zone_clamp(const Zone* z, V2 p);
bool zone_contains(const Zone* z, V2 p, float pad);
V2   zone_centroid(const Zone* z);
void phys_reset(void);
void phys_step(void);                  // one 1/60 s frame
bool phys_inside(V2 p, float r);       // inside the play area (or a goal slot)
void puck_place(int i, V2 p, V2 v);

// ---- what cpus can see: a short history of the table so reactions run on stale information
#define HIST 48
typedef struct { V2 p[MAX_PUCKS], v[MAX_PUCKS]; u8 live; } Snap;
extern Snap g_hist[HIST];
extern int g_hist_head;                // index of the newest snapshot

enum { ST_WALL, ST_SNIPER, ST_RUSHER, ST_TRICKSTER, ST_COUNT };
extern const char* const STYLE_NAME[ST_COUNT];

typedef struct { V2 target; bool heavy, lunge; } AiOut;
// puck_ai.c. defend_goal: the goal this mallet guards; attack_mask: bit per goal it may shoot at
void ai_init(int slot, int defend_goal, int attack_mask, int skill, int style, u32 seed);
void ai_reset_hand(int slot, V2 at);
AiOut ai_update(int slot);

// puck_scene.c: chalk scoreboard, deck lanterns, gulls and onlookers
#define N_FANS 3
void scene_init(u32 seed, const Peb* const* fans);
void scene_free(void);
void scene_update(bool tally);
void scene_draw(const int* score, int nside, const GXColor* col, const char (*name)[24]);
void scene_cheer(float secs);

// ---- play camera (table-local). materials bake their view-dependent sheen against it
#define CAM_TGT  v3(0.0f, 0.0f, -0.5f)
#define CAM_OFF  v3(0.0f, 2.72f, 3.9f)     // 35 degrees down, 4.75 back: the crowd's heads clear the score plates
#define CAM_FOV  38.0f
extern float g_cam_k;                    // the square table stands the camera further back
// pulls back on 4:3 so the players at the ends stay in frame
static inline V3 cam_eye(void) {
    float k = maxf(1.0f, (16.0f / 9.0f) / (UI_W / 480.0f)) * g_cam_k;
    return v3_add(CAM_TGT, v3_scale(CAM_OFF, k));
}

// puck_art.c
enum { MAT_MATTE, MAT_LACQ, MAT_BRASS, MAT_WOOD, MAT_DARK };
void art_bake(Mesh* m, int mat, Mtx xf);  // bakes light into vertex colours (xf places it in table space)
// surface of revolution round +y: profile (r, y) bottom to top, band i coloured col[i]
void art_lathe(V3 base, const float* r, const float* y, const GXColor* col, int n, int seg);
void art_init(const GXColor* mallet_cols, int nmal);
void art_free(void);
void art_draw_table_body(void);
void art_draw_table(void);             // table, reflections and the bodies on it
void art_draw_bodies(void);            // pucks and mallets as they stand (shadow casters too)
// real shadow slots for the bodies, -1 = fall back to a blob (set by puck.c before drawing)
extern int g_shadow_body[MAX_PUCKS + MAX_MALLETS];
void art_draw_bodies_shadow(void);
#define TRAIL 10
typedef struct { V2 p[TRAIL]; int n; GXColor col; float alpha; } Trail;   // newest point first
void art_sparks(V2 at, int n, float speed, GXColor c);
void art_sparks_step(void);
void art_draw_streaks(const Trail* trail, int ntrail);
#define KNOB_Y 0.124f                  // where a cue meets the mallet's knob
void art_cue(int i, V3 knob, V3 butt); // the cue from mallet i's knob to its player, table-local
extern Mtx g_tbl;                       // table-local -> world
V3   tbl_w(V3 local);
V3   tbl_l(V3 world);
void tbl_draw(const Mesh* m, V3 pos, float yaw, V3 scl, GXColor tint);   // unlit, baked colours

#endif
