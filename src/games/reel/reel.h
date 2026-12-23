// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// reel deal internals shared by the reel_*.c files (not part of the engine api)
#ifndef PI_REEL_INTERNAL_H
#define PI_REEL_INTERNAL_H

#include "../../core/common.h"
#include "../../core/game.h"
#include "../../core/gfx.h"
#include "../../core/pebs.h"

// ---- the pier: four anglers along the south rail of the end deck, casting south over the water
#define DECK_Y      1.45f
#define RAIL_Z      45.88f
#define STAND_Z     45.30f
#define PIER_CX     76.0f
#define PEB_SCALE   1.30f
#define ROD_LEN     2.70f
#define LAND_TIME   0.55f          // out of the water and into the hands
#define SHOW_TURN   0.26f          // round to the camera with a catch, and back again
#define SHOW_TOSS   0.28f          // from the hands into the bucket

// the fishing water: casts land inside it and fish live in it
#define WATER_X0    54.0f
#define WATER_X1    102.0f
#define WATER_Z0    47.2f
#define WATER_Z1    84.0f
#define CAST_MIN    2.6f
#define CAST_MAX    25.0f

#define MAX_ANGLERS 4
#define MAX_FISH    36
#define MAX_RINGS   48
#define MAX_GULLS   4

// ---- species
enum { HAB_PILINGS, HAB_WEED, HAB_SANDBAR, HAB_CHANNEL, HAB_OPEN, HAB_COUNT };
enum { SH_SPRAT, SH_PERCH, SH_DEEP, SH_TORPEDO, SH_FLAT, SH_RAY, SH_EEL, SH_GROUPER, SH_PUFFER, SH_PARROT,
       SH_NEEDLE, SH_BOOT, SH_CAN, SH_BOTTLE, SH_KELP, SH_COUNT };
enum { FT_SPLASHER, FT_RUNNER, FT_DIVER, FT_JUMPER, FT_SLUGGER, FT_DEADWEIGHT };
enum { PAT_PLAIN, PAT_STRIPES, PAT_BARS, PAT_SPOTS, PAT_MOTTLE, PAT_SCALES, PAT_SADDLE };
enum { RAR_COMMON, RAR_UNCOMMON, RAR_RARE, RAR_LEGEND, RAR_JUNK };

typedef struct {
    const char* name;
    u8 hab, shape, rarity, fight, pattern, school;
    float len_min, len_max;        // cm
    float k;                       // grams = k * cm^3
    float mult;                    // score multiplier
    float depth;                   // swimming depth below the surface (units)
    float speed;                   // cruise speed (units/s)
    float wary;                    // how easily spooked by twitches and misses (0..1)
    float chase;                   // 1 = loves a moving lure, 0 = only a still bait
    float power;                   // fight strength
    float brief;                   // > 0: only stays this many seconds before leaving
    u32 back, side, belly, accent;
} Species;

#define N_SPECIES   28
#define N_REAL      24             // fish that count for the log; the rest is junk
extern const Species SPECIES[N_SPECIES];
enum {
    SP_SPRAT, SP_SNAPPER, SP_BREAM, SP_MACKEREL, SP_WRASSE, SP_PERCH, SP_FLOUNDER, SP_BASS, SP_POMPANO,
    SP_GROUPER, SP_BARRACUDA, SP_PARROT, SP_DAMSEL, SP_TILEFISH, SP_BONEFISH, SP_EEL, SP_PUFFER, SP_TREVALLY,
    SP_RAY, SP_DORADO, SP_SNOOK, SP_GOLDSNAPPER, SP_ROCKCOD, SP_OLDONE,
    SP_BOOT, SP_CAN, SP_BOTTLE, SP_KELP
};
static inline bool sp_junk(int sp) { return sp >= N_REAL; }
// drawn lengths: small fish are drawn up in the water so they read from the pier; in the hand, closer to life
static inline float swim_len(float cm) { return 0.42f + cm * 0.0105f; }
static inline float held_len(float cm) { return 0.12f + cm * 0.0105f; }

// ---- fish
enum { F_CRUISE, F_NOTICE, F_INSPECT, F_NIBBLE, F_TAKE, F_HOOKED, F_FLEE, F_LEAVE, F_LANDED };
enum { FP_REST, FP_RUN, FP_THRASH, FP_DIVE, FP_LAST };

typedef struct {
    bool live;
    u8 sp, state, phase, hook_hab;
    float len, grams;              // cm, g
    V3 p;                          // y is negative under the surface
    float yaw, speed, sway, sway_amp;
    V3 home;
    float home_r;
    V3 goal;
    float timer, age, life;
    int lure;                      // angler whose bait it is after, -1
    float interest;
    int nibbles;
    float spook;
    float vis;                     // how readable it is from the pier (0..1), what cpus may see
    // fight
    float stamina, pull, run_dir, phase_t;
    bool last_done, jumped;
    float jump_t;
    int school_id;
} Fish;

extern Fish g_fish[MAX_FISH];

// ---- anglers
enum { A_READY, A_CHARGE, A_FLIGHT, A_WAIT, A_FIGHT, A_LAND, A_SHOW, A_LOST, A_RETRIEVE, A_IDLE_DONE };
enum { LOST_SNAP, LOST_THROWN, LOST_EARLY, LOST_LATE };
enum { ST_PATIENT, ST_FIDGET, ST_READER, ST_BRUTE, ST_COUNT };
extern const char* const STYLE_NAME[ST_COUNT];

// what a body pose does to the hips: props held in the hands have to undo it
typedef struct { float pitch, yaw, y, z; } Stance;

typedef struct {
    // who
    bool human, bot, autop, active;
    int pad, style, skill, slot;
    float lost_t, auto_time;
    // where
    V3 at;
    float yaw;
    PebPose pose;
    float turn;
    float show;                    // 0 facing the water .. 1 round to the camera with the catch
    // the rod, eased between moves so it never snaps
    float rod_p, rod_y, rod_rest;  // pitch from horizontal, yaw from +z, 1 = leaning on the rail
    V3 grip, pull;                 // where the hands hold it off the waist, which way the load tugs
    float wind, crank;             // left hand on the reel handle (0..1), the handle's angle
    Stance stance, stance_from;    // how the current body pose sits, blended the way the rig blends it
    int stance_anim;
    float stance_t;
    // casting
    u8 st;
    float st_t;
    V3 aim;                        // where the pointer is on the water
    float power, pdir;
    V3 c0, c1;                     // cast from / to
    float fl_t, fl_dur;
    // the bait in the water
    V3 lure;
    float bob, dip, dip_v, twitch_t, still_t, move_t;
    int twitches, recent_twitch;
    float a_hold;
    u32 late_down;                 // buttons pressed during a hit-pause
    bool late_flick;
    // fight
    int fish;
    float tension, tens_v, over_t, slack_t, line, steer, steer_in, reel, give, bend, drag_t;
    float strike_t;                // time since the take started
    float fight_t;
    int lost_why;                  // LOST_*
    float tie_t;                   // since a new float went on after a snap
    // landing
    float land_t;
    V3 lift;                       // where it left the water
    // score
    int score, catches, best_pts, best_sp, best_len10;
    float kg;
    int bucket;                    // fish in the bucket
    u8 tail[3];                    // whose tails stick out of it
    // the last catch, for the card
    int card_sp, card_pts, card_step;   // step: how far this catch took the request, 0 if it did not count
    float card_len, card_g, card_t;
    bool card_pb, card_new;
    // stats
    int casts, bites, takes, strikes, missed, early, snaps, thrown, junk, twitch_total, stolen;
    float fight_total, wait_total;
    // cpu brain
    float think_t, react_t, plan_t, patience, err_x, err_z;
    int intent;
    bool want_strike, want_twitch, want_reel, want_retrieve;
    float want_power, want_steer;
    V3 want_aim;
    Rng rng;
} Angler;

#define BIG_CATCH 300              // points that earn a fanfare
static inline float show_len(int sp) { return sp_junk(sp) ? 0.95f : 1.4f; }

extern Angler g_ang[MAX_ANGLERS];
extern int g_nang;
extern float g_time;               // seconds since init
extern float g_clock;              // play seconds
extern bool g_frenzy;
extern Rng g_rr;                   // gameplay rng (deterministic)

typedef struct { V3 p; float age, life, size, alpha; u8 kind; } Ring;
extern Ring g_ring[MAX_RINGS];
void ring_add(V3 p, float size, float life, float alpha, int kind);

// ---- reel_fish.c
void fish_init(u32 seed);
void fish_update(void);
void fish_spawn_round(bool fresh);
void fish_frenzy(void);
int  fish_count(void);
float water_depth(float x, float z);         // positive below sea level
int  habitat_at(float x, float z);
bool in_water(float x, float z);
V3   habitat_center(int hab);
void fish_hook(int f, int angler);
void fish_release(int f, bool spooked);
void fish_spook_near(V3 p, float r, float amount);
float fish_weight(int sp, float len);
int  fish_points(int sp, float grams);
// bait attraction: called by anglers each frame for where their lure is
void fish_lure_event(int angler, V3 p, int kind);   // 0 plop, 1 twitch, 2 strike miss
// hints: active surface signs the cpus may read
typedef struct { V3 p; float strength; int fish; } Hint;
int  fish_hints(Hint* out, int max);

// ---- reel_angler.c
void anglers_init(const MatchSetup* s, int ladder_style);
void angler_carry_on(int i, const Angler* was);
void angler_update(int i, bool live);
void angler_latch(int i);                    // keeps a press made while the hit-pause holds the match
void angler_let_go(int i);                   // out of time: the fish gets away
void angler_weigh_in(int i);                 // the same, with the rod already put aside
void ai_think(int i);
V3   rod_tip(int i);
V3   rod_butt(int i);                         // where the right hand grips it
V3   rod_dir(int i);                          // the blank's direction at the grip
V3   reel_at(int i);                          // the reel under the blank
V3   reel_knob(int i);                        // the handle's knob, for the hand that winds
float angler_yaw(int i);
void angler_hands(int i, Mtx world, PebPose* pose);          // both hands on the rod
void angler_hold(int i, float len, float raise, PebPose* pose);   // both hands under a catch drawn this long
V3   bucket_pos(int i);
void angler_retrieve_all(void);
bool angler_busy(int i);

// ---- reel_water.c
void water_init(void);
void water_free(void);
void water_draw_under(void);                 // caustics, weed, decor: before the fish
void water_draw_surface(void);               // the transparent surface (writes depth)
void water_shade(const Camera* cam);         // refreshes a third of the surface for a view that is or will be shown
void water_draw_over(void);                  // rings, glitter, foam: after the surface
void water_draw_decor(void);                 // the sandbar's dry crown; from the front, the old jetty and buoy
float water_height(float x, float z);        // the animated surface
float water_haze(V3 p, V3 eye, float* fres); // how much water colour a submerged point takes on
GXColor water_tint(void);
extern bool g_under_view;                    // false: a camera that sees the island's own sea
// direct world-space quads and strips with one texture (lines, shadows, rings, meters in 3d)
void dd_begin(const Texture* t, u8 prim, int nverts);
void dd_v(V3 p, GXColor c, float u, float v);
void dd_end(void);
extern Texture g_tx_ring, g_tx_soft;

// ---- reel_art.c
void art_init(void);
void art_free(void);
void art_draw_fish_all(void);                // the fish in the water, after the surface
void art_draw_fish_shadows(void);            // on the sand, before the surface
void art_draw_gear(int i);                   // rod, reel and line
void art_draw_float(int i);                  // before the surface, which closes round its waterline
void art_draw_held(void);                    // landed fish in the anglers' hands
void art_draw_trophies(float t);
void art_draw_gallery(int page);             // everyone's best fish held up at the weigh-in
void art_draw_props(void);                   // tackle boxes and buckets
void art_draw_gulls(void);
void art_draw_boat(void);
void art_update(void);
void art_scrap(int i);                       // a gull comes for scraps
extern Mesh* g_fish_mesh[SH_COUNT];

// ---- reel_hud.c
void hud_draw_play(void);
void hud_draw_icon(float cx, float cy, float size, float t);

// ---- reel.c (match flow helpers used across files)
enum { PH_INTRO, PH_PLAY, PH_CLEAR, PH_FINISH, PH_TALLY, PH_RETRY };
#define LADDER_TRIES 3
extern int g_phase;
extern float g_pt;
extern MatchSetup g_set;
extern bool g_ladder;
extern int g_stage;
extern int g_variant;
enum { VAR_REQUESTS, VAR_HAUL, VAR_TROPHY };
const Peb* peb_of(int i);
int  reel_place(int i);
void announce(const char* s, GXColor c);
void kick(float amount, int freeze);
void rumble(int slot, int frames);
float pan_of(float x);
void on_catch(int i, int f);
void on_lost(int i, int why);
bool view_project_world(V3 p, float* ux, float* uy);
bool pick_water(float ux, float uy, V3* hit);
void log_count(const char* what, int i);
float match_limit(void);
float time_left(void);
int  reel_ann(const char** text, GXColor* col, float* t);   // the line being announced; false when there is none
int  reel_filled(void);                      // requests filled on this ladder
int  reel_leader(void);
int  reel_tries(void);
bool reel_first_intro(void);
bool reel_front_view(void);                  // the camera faces the anglers

// ladder requests
enum { RQ_ANY, RQ_SPECIES, RQ_HABITAT, RQ_MINLEN, RQ_RACE, RQ_KINDS, RQ_WEIGHT, RQ_CLEAN, RQ_OLDONE };
typedef struct {
    const char* name;
    const char* text;
    float time;
    int kind, sp, count, min_len, rivals, rival_style, hab;
} Request;
#define N_REQUESTS 12
extern const Request REQUESTS[N_REQUESTS];
extern int g_req_progress, g_req_fail;

// fish log (64-byte save blob)
typedef struct {
    u8 magic, version;
    u16 total;
    u8 best_cm[N_REAL];
    u8 count[N_REAL];
    u8 reserved[12];
} FishLog;
_Static_assert(sizeof(FishLog) == 64, "the fish log is exactly one game blob");
extern FishLog g_log;
int  log_species_count(void);

// ---- autotest switches (reel_angler.c)
extern bool g_bot_offline[MAX_ANGLERS];
extern int g_fuzz, g_pause_step;
extern Rng g_fuzz_rng;

#define C_ACCENT rgb(41, 182, 236)
#define C_INK    rgb(28, 32, 44)

#endif
