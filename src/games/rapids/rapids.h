// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// river run internals shared by the rapids_*.c files (not part of the engine api)
#ifndef PI_RAPIDS_INTERNAL_H
#define PI_RAPIDS_INTERNAL_H

#include "../../core/common.h"
#include "../../core/game.h"
#include "../../core/gfx.h"
#include "../../core/pebs.h"

// ---- course space: a centreline sampled every metre; d is the offset across it, left positive
#define CDS          1.0f
#define MAX_SAMPLES  600
#define MAX_ROCKS    200
#define MAX_GATES    24
#define MAX_DROPS    10
#define MAX_LOGS     16
#define MAX_BRANCHES 16
#define MAX_ISLANDS  4
#define MAX_WAVES    16
#define MAX_EDDIES   56
#define MAX_SHAFTS   16
#define N_COURSES    12
#define LINE_STEP    2              // racing lines are stored every other sample
#define N_LINES      3              // clean, gates, risky

enum { TH_FALLS, TH_CANYON, TH_FOREST, TH_CAVE, TH_STAIRS, TH_ESTUARY, TH_COUNT };
enum { LINE_CLEAN, LINE_GATES, LINE_RISKY };

typedef struct {
    float x, z, y;                  // centreline and water surface height
    float th, tx, tz;               // heading and its unit tangent
    float hw;                       // half width of the water
    float speed;                    // surface speed down the tongue
    float curv;                     // dth/ds, positive turns left
    float rough;                    // whitewater 0..1 (foam, roar)
    float tau;                      // seconds the water took to get here (foam scrolls on it)
    float depth;
    float wall[2];                  // bank height above the water, left / right
    float cave;                     // 0..1 under the cave roof
    u8 theme;
} CSample;

typedef struct { float x, z, r, h, s, d; u8 kind; u8 wet; } Rock;
typedef struct { float s, d, hw, x, z, y, th; } Gate;
typedef struct { float s, h, tongue_d, tongue_hw; } Drop;
typedef struct { float x0, z0, x1, z1, r, y; } Log;
typedef struct { float s, d0, d1, x, z, y; } Branch;
typedef struct { float s0, s1, d, r, fl, fr; } Island;
typedef struct { float s0, s1, amp, len; } Waves;
typedef struct { float x, z, r, spin, str; } Eddy;
typedef struct { float x, z, y, r; } Shaft;

typedef struct {
    const char* name;
    const char* note;
    int n;
    CSample smp[MAX_SAMPLES];
    float start_s, finish_s;
    int nrock, ngate, ndrop, nlog, nbranch, nisland, nwave, neddy, nshaft;
    Rock rock[MAX_ROCKS];
    Gate gate[MAX_GATES];
    Drop drop[MAX_DROPS];
    Log log[MAX_LOGS];
    Branch branch[MAX_BRANCHES];
    Island island[MAX_ISLANDS];
    Waves wave[MAX_WAVES];
    Eddy eddy[MAX_EDDIES];
    Shaft shaft[MAX_SHAFTS];
    float line[N_LINES][MAX_SAMPLES / LINE_STEP + 2];
    int id, tod;
    bool estuary;                   // ends in the lagoon with the sea and the island in view
    float gold, silver, bronze;     // time trial targets, seconds
} Course;

extern Course g_crs;

typedef struct {
    float vx, vz;                   // surface velocity
    float y;                        // water height (standing waves and pillows included)
    float rough, hw, s, d, cave;
    float hole;                     // 0..1 inside the recirculation below a drop
    float eddy;                     // 0..1 inside an eddy
} Flow;

int   crs_tod(int id);
extern float g_crs_heading;          // initial heading of the river, chosen against the sun
void  crs_build(int id);
// course coordinates of a world point; hint is a sample index kept by the caller
void  crs_project(float x, float z, int* hint, float* s, float* d);
void  crs_sample(float s, CSample* out);          // interpolated
V3    crs_point(float s, float d);                // on the water surface
V3    crs_surface(float s, float d);              // the same with the standing waves on it
float crs_wave_phase(const Waves* w, float s, float q);   // q across the river, -1..1
void  crs_flow(float x, float z, int* hint, Flow* f);
float crs_line(int which, float s);
float crs_wall_height(float s, float d);          // terrain above the bank at (s, d), course space
int   crs_drop_at(float s0, float s1);            // index of a drop lip crossed, or -1
float crs_water_y(float s);                       // plain surface height (no waves)
#define START_LANE 2.7f
float crs_start_s(float d);                       // the start line: a shallow arc, as the outer lanes have further to go

// ---- rafts
#define MAX_RAFTS    4
#define RAFT_HALF    0.44f           // bow / stern circle offsets along the heading
#define RAFT_R       0.66f
#define RAFT_TUBE_R  0.86f           // against another raft: the full tube, rubber does not pass into rubber
#define STROKE_LO    0.46f           // a stroke landing in this window after the last one is on rhythm
#define STROKE_HI    0.86f
#define RAFT_MASS    1.0f
#define RAFT_INERTIA 0.42f

typedef struct {
    V3 p;                            // y is the hull height
    float vx, vz, vy;
    float yaw, w;                    // heading (sin yaw, cos yaw), yaw rate
    int hint;
    float s, d, prev_s;
    bool air;
    float air_t, air_h;
    // controls (filled by humans, cpus or the bot each step)
    float aim_yaw;                   // where the crew steers
    bool aim_valid;
    bool stroke;                     // A pressed this step
    bool hold;                       // A kept down: the crew paddles on by itself, short of a real rhythm
    bool back;                       // B held
    // paddling
    float stroke_t;                  // since the last stroke
    float thrust_t;                  // >0 while a stroke is pulling
    float stroke_pow;
    float cadence;                   // 0..1 rhythm built by good timing
    int strokes, good_strokes, mashed;
    float boof_t;                    // since the last stroke, for drops
    bool boofed;
    // contact and effects
    float bump_t, scrape_t, splash_t, wave_t;
    float heave, pitch, roll, heave_v;
    float spin_t;                    // time spent spinning (dizzy crews)
    float stuck_t;                   // pinned and barely moving
    float unpin_side;                // which way the crew is working the raft off
    float eddy_t, eddy_charge;       // charge built in an eddy for a peel-out
    float draft;                     // 0..1 sitting in someone's slipstream
    float branch_t;
    float speed;                     // ground speed, smoothed
    // race
    bool finished;
    float finish_t;
    int gates;
    u32 gate_mask;
    float penalty;
    int scoops, rock_hits, boofs, peels;
    float scoop_t;                   // >0 while lifted out and dropped back
    float behind_t;
} Raft;

extern Raft g_raft[MAX_RAFTS];
extern float g_catchup[MAX_RAFTS];  // stroke power for crews trailing the leader (1 = none)
extern int g_nraft;
extern float g_time;                 // seconds of play (the race clock)
extern float g_anim;                 // seconds of scenery: water, trees and crowds also move before the start

void phys_reset_raft(Raft* r, float s, float d, float yaw_off);
void phys_step(float dt);
// events the main file turns into sound, juice and score
enum { EV_ROCK, EV_RAFT, EV_BANK, EV_DROP_AIR, EV_SPLASHDOWN, EV_GATE, EV_STROKE, EV_PEEL, EV_BRANCH, EV_WAVE, EV_LOG };
typedef struct { int kind, raft, other; float power; V3 at; } PhysEvent;
#define MAX_EVENTS 32
extern PhysEvent g_ev[MAX_EVENTS];
extern int g_nev;
void phys_event(int kind, int raft, int other, float power, V3 at);

// ---- cpu crews
enum { STYLE_CLEAN, STYLE_BULLY, STYLE_GATES, STYLE_RISK, STYLE_COUNT };
extern const char* const STYLE_NAME[STYLE_COUNT];
typedef struct {
    float aim_x, aim_z;              // world point the crew heads for (the bot points here)
    bool stroke, back;
} AiOut;
void ai_reset(int i, int style, int skill, u32 seed);
AiOut ai_update(int i);

// ---- art (rapids_art.c)
void art_init(void);
void art_free(void);
void art_shadow_pass(void);
void art_update(void);               // wakes, spray, mist: once per simulation step
void art_draw_scene(bool walled);    // banks, bed, rocks, props, rafts, water; walled: the sky and hills too
void art_draw_effects(void);         // mist, spray, light shafts (after particles)
void art_raft_pose(int i, int crew, PebPose* out);
void art_set_crew(int i, const Peb* stern, const Peb* bow);
void art_ghost(bool on, float x, float z, float y, float yaw);
bool art_ghost_tag(float* x, float* y, float* alpha);   // where a tag over the ghost belongs on screen; false when it is out of view
void art_gate_taken(int i, int gate);
void art_set_aim(int i, bool on, float x, float z);
void art_set_rhythm(int i, bool on);  // the stroke ring around a raft somebody is paddling
float art_cave_light(V3 p);          // 0..1 how much daylight reaches p
void  art_log_cost(void);
extern u32 g_cost[8];                // triangles issued per category last frame (budget tuning)
enum { COST_BANK, COST_BED, COST_WATER, COST_ROCK, COST_VEG, COST_RAFT, COST_PEB, COST_OTHER };
extern float g_shake;
extern int g_star;                   // the crew in the closing picture, or -1: the others are drawn a step simpler

// ---- art internals shared by rapids_art.c and rapids_terrain.c
extern Texture g_tx_foam, g_tx_ripple, g_tx_rock, g_tx_grain, g_tx_bed, g_tx_puff, g_tx_fern, g_tx_beam, g_tx_fall, g_tx_banner, g_tx_glint, g_tx_ramp;
float rn_noise2(float x, float y, u32 seed);
float rn_fbm2(float x, float y, int oct, u32 seed);
void  terrain_build(void);
void  terrain_free(void);
void  terrain_draw_hills(float alpha, bool behind);   // behind: only where nothing stands yet
void  terrain_draw_opaque(void);
void  terrain_draw_water(void);
void  terrain_draw_falls(void);
float terrain_sun_vis(V3 p, int* hint);
V3    terrain_falls_base(void);
V3    terrain_bank_point(int i, int side, float e);
typedef struct { V3 eye, fwd, right, up; float tan_h, tan_v, far; } Frustum;
extern Frustum g_fr;
bool  fr_visible(V3 c, float r);
extern V3 g_sun_to;
extern GXColor g_sun_col, g_amb_col;
GXColor light_rgb(GXColor base, V3 n, float vis);
GXColor foam_light(float vis);
GXColor leaf_light(float vis);

// ---- shared camera (rapids.c)
extern Camera g_cam;
bool cam_project(V3 p, float* ux, float* uy);
bool cam_pick(float ux, float uy, float plane_y, V3* hit);
void scene_fog(void);

#endif
