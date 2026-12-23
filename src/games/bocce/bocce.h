// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// beach bocce internals shared by the bocce_*.c files (not part of the engine api)
#ifndef PI_BOCCE_INTERNAL_H
#define PI_BOCCE_INTERNAL_H

#include "../../core/common.h"
#include "../../core/game.h"
#include "../../core/gfx.h"
#include "../../core/pebs.h"

// ---- court-local space, metres: origin on the throw line's centre, +z down the court toward
// the back log, -x toward the sea, y up from the court's base level
#define COURT_HW    1.8f        // half width between the side ropes
#define LOG_Z       14.75f      // axis of the driftwood backstop
#define LOG_R       0.13f
#define LOG_HX      2.35f       // half length of the log
#define LOG_BOW     0.06f       // how far the trunk bends off its axis, and which trunk it is
#define LOG_SEED    0.0f
#define OBST_R      0.075f      // the ladder's loose length of driftwood
#define OBST_HX     0.55f
#define OBST_BOW    0.03f
#define OBST_SEED   1.7f
#define FIELD_X0    (-3.1f)     // simulated (and drawn) sand, ropes plus a margin
#define FIELD_X1    3.1f
#define FIELD_Z0    (-3.2f)
#define FIELD_Z1    16.6f
#define JACK_MIN_Z  5.5f        // a jack must come to rest in this band to be good
#define JACK_MAX_Z  12.8f
#define FOUL_Z      0.0f        // the throw line
#define SHORT_Z     1.0f        // anything resting short of this is out

#define BALL_R      0.062f
#define JACK_R      0.032f
#define BALL_M      1.0f
#define JACK_M      0.14f
#define GRAV        9.81f
#define SUB         8           // physics substeps per 60 hz frame
#define SINK        0.004f      // a resting ball sits this far into the sand
#define PEB_SCALE   1.15f
#define NEEDLE_RATE 0.92f       // meter units per second while A is held
#define PERFECT_WIN 0.016f      // release this close to the mark and the throw is exactly as planned (at
                                // 50 hz the needle can move 0.031 between two pictures)
#define INTRO_TIME  2.6f        // the crane down the court
#define TALLY_TIME  2.4f        // the slate between ends
#define WALK_SPEED  1.3f        // metres a second, up to the line and back
#define AIM_SETTLE  0.3f        // the camera's glide into the aim view; aiming starts after it
#define RELEASE_SHOT 0.45f      // seconds of the release camera before the follow camera takes the ball
enum { VIEW_LINE, VIEW_HEAD };
#define DRIVE_OVER  2.6f        // a drive is weighted to run this far past the ring
#define CURL_SPIN   0.38f       // spin per step of curl on the d-pad (the swing's twist spans two steps)

#define MAX_BALLS   18          // jack is always ball 0
#define MAX_EV      64
#define MAX_GROOVE  640         // groove segments: every ball's trail lasts the end
#define MAX_MARKS   24          // landing craters
#define MAX_LOGS    2           // the backstop and a ladder obstacle

enum { BS_OFF, BS_FLY, BS_ROLL, BS_REST };
enum { SHOT_ROLL, SHOT_LOB, SHOT_DRIVE, SHOT_COUNT };
enum { SF_DRY, SF_WET, SF_PATH };

typedef struct {
    bool live;                  // on the sand and simulated
    bool out;                   // came to rest outside the court (dead, lifted off after the look)
    u8 state;
    s8 owner;                   // slot, -1 = jack
    float r, m;
    V3 p, v;
    float spin;                 // curl, signed lateral acceleration scale
    float ax[9];                // orientation, rows of a 3x3 rotation
    float rock_t;               // seconds since it came to rest (visual settle)
    float rock_dx, rock_dz;     // direction of its last roll
    float groove_acc;           // metres rolled since the last groove segment
    int hits;                   // contacts since thrown
    u32 touched;                // bit per ball index touched since the last phys_mark()
    V3 start;                   // where it lay at the last phys_mark()
} Ball;

enum { EV_LAND, EV_CLACK, EV_LOG, EV_REST, EV_OUT };
typedef struct { u8 kind; s8 a, b; V3 at; float speed; } Event;

typedef struct { V3 p; float yaw, len, depth, age; u8 owner; } Groove;
typedef struct { V3 p; float r, age; } Mark;
typedef struct { bool on; float x, z, y, r, hx, bow, seed; } Log;   // driftwood across the court

typedef struct {
    Ball ball[MAX_BALLS];
    int nball;
    Event ev[MAX_EV];
    int nev;
    Groove groove[MAX_GROOVE];
    int ngroove, groove_head;
    Mark mark[MAX_MARKS];
    int mark_head;
    Log log[MAX_LOGS];
    bool fx;                    // record grooves, marks and events (off for predictions)
    u32 touched;                // balls to look at although they lie still: something met them
    float room;                 // metres everything together may move before any two can meet
    // closest approach of the watched pair (predictions aim drives with it)
    int watch_a, watch_b;
    float watch_d, watch_side;
} Phys;

extern Phys g_ph;

// bocce_phys.c: the court's sand and everything that rolls on it
void  court_build(void);                         // bakes the sand into lookup grids (init)
void  court_free(void);
float court_h(float x, float z);                 // height above the base level
float court_wet(float x, float z);               // 0..1 damp band toward the sea
float court_path(float x, float z);              // 0..1 trodden path across the court
// the slope at a point, and its rolling deceleration in m/s^2 before speed shaping
float court_feel(float x, float z, float* gx, float* gz);
int   court_surface(float x, float z);
bool  court_inside(float x, float z, float r);   // between the ropes, past the short line, short of the log

void phys_reset(void);
extern int g_phys_forced, g_phys_forced_state;   // balls stopped by force, for the log
void phys_set_obstacle(bool on, float x, float z);
// the trunk at dx along it: how far it bends off its axis and how thick it is there. the drawn wood
// and the wood the balls hit are the same
void log_shape(float hx, float r, float bow, float seed, float dx, float* off, float* girth);
int  phys_spawn(int owner, V3 p, V3 v, float spin);
int  phys_place(int owner, float x, float z);    // a ball set down at rest (ladder layouts)
void phys_step(void);                            // one 1/60 s frame
void phys_step_sub(int substeps);                // part of a frame: slow motion
bool phys_settled(void);
void phys_force_settle(void);                    // lays anything still moving to rest (a safety cap)
void phys_mark(void);                            // remember positions, clear contact masks
void ball_rot(const Ball* b, Mtx out);           // orientation and position as a model matrix
float ball_dist(const Phys* P, int i);           // surface gap to the jack on the sand, metres
// launch velocity for a shot thrown along yaw at speed
V3   shot_velocity(int type, float yaw, float speed);
V3   shot_release(int type, V3 thrower, float yaw);
// speed that stops a lone ball `dist` metres down flat dry sand from the release point
float shot_speed_for(int type, float dist);
float shot_max_dist(int type);
void  shot_calibrate(void);
// where a launched ball first touches flat ground at y = 0
V3   shot_first_bounce(V3 from, V3 vel);

// predictions on a scratch copy: begin with the current table, run some frames, read the rest
// position of the thrown ball. used by cpus and the test bot to "read the sand"
void pred_begin(int owner, V3 from, V3 vel, float spin, int watch);
bool pred_run(int frames);                       // true once everything has stopped
V3   pred_result(int* out_flags);
const Phys* pred_state(void);
int  pred_ball(void);

// ---- the match, shared by the game files

enum { STYLE_LAGGER, STYLE_BOMBER, STYLE_BLOCKER, STYLE_GAMBLER, STYLE_COUNT };
extern const char* const STYLE_NAME[STYLE_COUNT];

enum { PH_INTRO, PH_BRIEF, PH_WALK, PH_AIM, PH_ROLL, PH_LOOK, PH_MEASURE, PH_TALLY, PH_STAGE, PH_FINISH };

typedef struct {
    bool human, bot, autop;
    int pad, style, skill;
    V3 at, home;                // feet, court-local
    float yaw, yaw_goal;
    PebPose pose;
    int left, score, end_pts;
    // the throw being set up
    V3 aim;
    int shot, curl, view;
    bool charging, swinging;
    float needle, needle_dir, hold_t;
    float swing_peak, swing_t, swing_roll0, twist;
    float lost_t, auto_time;
    float follow, set_t, mood_t, react_t;
    PebAnim mood_anim;
    PebFace mood_face;
    // stats
    int throws, perfects, drives, kisses, best_mm;
} Player;

typedef struct {
    MatchSetup set;
    int n, phase, turn, jack_from;
    float pt, time;
    int frames;
    Rng rng;
    Player pl[MAX_PLAYERS];
    Peb peb[MAX_PLAYERS];
    bool jack_turn;
    int jack_tries;
    int thrown;                 // ball in flight / last thrown
    int next_up;                // who throws after this look: a cpu starts thinking early. -1 unknown
    int end, ends, balls_each;
    bool deciding;
    // the meter
    float mark, plan_v, last_m;
    bool last_perfect;
    float perfect_t;
    // flow
    float walk_t;               // how long this walk to the line takes
    float banner_t;             // seconds since an end's banner went up
    float arm_t;                // > 0: the arm is still swinging, the ball not yet away
    V3 rel, vel;                // the launch waiting for it
    float launch_spin;
    bool skipped, ff;
    bool look_head;             // the look after a throw goes to the head, not to the ball that ran away
    float slow, slow_acc;
    int freeze;
    float shake;
    int holder, hold_pts;       // who holds the point right now and with how many
    int end_winner, end_points;
    bool end_void;
    int lead_changes, leader;
    s8 hist[MAX_PLAYERS][8];    // points per end, -1 = not played
    char msg[56];
    float msg_t;
    // measuring tape: jack to two contested balls
    int tape_a, tape_b;
    float tape_t;
    // the ladder
    bool ladder;
    int stage, stage0, cleared;
    bool stage_ok;
    int stage_tries;
} Game;

extern Game G;

static inline Player* cur(void) { return &G.pl[G.turn]; }

// bocce.c
void game_say(const char* m);
void bocce_shot(const char* name);
float meter_mark(float v);
float pan_x(V3 local);
V3   thrower_spot(float aim_x);
void plan_power(Player* P);
int  holder_of(const Phys* P, int* pts, float* margin);

// bocce_scene.c: cameras, people, spectators
typedef struct { V3 eye, target, fwd, right, up; float fovy, f, aspect; } View;
extern View g_vaim;
void view_make(View* v, V3 eye, V3 target, float fovy);
bool view_project(const View* v, V3 p, float* ux, float* uy);
V3   view_ray(const View* v, float ux, float uy);
bool pick_court(const View* v, float ux, float uy, V3* out);
void aim_view_of(const Player* P, int view, View* v);
void scene_init(void);
void scene_free(void);
void scene_update(void);
void scene_draw_casters(void);
void scene_camera(void);
void scene_draw_people(void);
void scene_react(int kind);                      // LIFE_* from world.h, spectators answer
void scene_lean(float k);                        // 0..1, how hard the crowd leans in
V3   hand_ball(int i);
void peb_mtx(int i, Mtx w);
void scene_camera_snap(void);

// bocce_ai.c: cpu personalities and the test bot
typedef struct { float px, py; u32 held; bool valid; } AiPad;
void ai_init(void);
void ai_turn_begin(int slot);
void ai_think(int slot);                         // one frame of planning, before or at the line
void ai_update(int slot, AiPad* out);            // the pointer and buttons this slot's hand produces
bool ai_thinking(int slot);
const char* ai_intent(int slot);
void ai_pointer(int slot, float* x, float* y);
bool ai_swing_mode(int slot);                    // the test bot throws with the underarm swing
float ai_swing_err(int slot);                    // meter units the bot will miss the mark by
float ai_swing_twist(int slot);                  // -1..1 roll of the wrist at release

// bocce_ladder.c
#define N_STAGES 15
typedef struct {
    const char* name;
    const char* brief;
    int balls, goal, shot;
    float r;
    float jx, jz;
    int nb;
    struct { s8 own; float x, z; } b[6];
    bool log;
    float log_z;
    int target;
} Stage;
enum { GOAL_RING, GOAL_CLOSEST, GOAL_KNOCK, GOAL_SPLIT, GOAL_AROUND, GOAL_OVER, GOAL_JACK, GOAL_GUARD, GOAL_POINTS, GOAL_END };
extern const Stage STAGES[N_STAGES];
void ladder_setup(int stage);
int  ladder_check(const Phys* P, bool final_ball);    // 1 cleared, 0 not yet, -1 failed for good
float ladder_value(const Phys* P, int thrown);       // how good a predicted outcome is for the goal
int  ladder_ball(int k);                             // ball index of the stage layout's k-th ball
float ladder_depth(void);                           // how far in front of the jack the nearest thing lies
float ladder_reach(void);
void ladder_draw_zones(void);

// bocce_hud.c
void hud_draw_all(void);
void hud_reset(void);

// bocce_art.c
void art_init(void);
void art_free(void);
void art_draw_bed(void);
void art_draw_court(void);                       // sand, ropes, log, plank, footprints, grooves
void art_draw_balls(void);                       // the balls on the sand (and in flight), with shadows
void art_draw_ball_at(int owner, V3 p, float spin_t, float scale);   // a ball in a hand or a tray
void art_draw_tape(int a, int b, float t);       // measuring tape out to one or two balls
void art_jack_halo(float alpha);
void art_ground_ring(V3 c, float r, GXColor col);
void art_ground_box(float x0, float z0, float x1, float z1, GXColor col);
void art_reticle(V3 aim, V3 bounce, V3 release, GXColor col, float pulse, float alpha);
void art_update(void);                           // fades marks and settles dynamic meshes
void art_shadow_begin(void);                     // sphere shadows for this frame
void art_shadow_add(V3 local_center, float r, float strength);
void art_shadow_flush(void);
extern Mtx g_court;                              // court-local -> world
V3   cw(V3 local);                               // court-local point -> world
V3   wc(V3 world);                               // world point -> court-local
V3   wc_dir(V3 world_dir);
float court_yaw(void);                           // world yaw of the court's +z
float court_base_y(void);                        // world y of the court's base level
float ground_y_local(float x, float z);          // court-local height anywhere near the court (beach too)

#endif
