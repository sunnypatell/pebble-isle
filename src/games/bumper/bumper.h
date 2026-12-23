// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// bumper bay internals shared by the sim, ai, draw, hud and flow files
#ifndef BUMPER_INTERNAL_H
#define BUMPER_INTERNAL_H

#include "../../core/common.h"
#include "../../core/game.h"
#include "../../core/gfx.h"
#include "../../core/pebs.h"

// everything is in bay-local units: raft center at the origin, sea level at y = 0
#define BB_RINGS      5
#define BB_MAX_SECT   14
#define BB_TUBE_R     0.72f     // collision radius of a bumper tube
#define BB_RIDER      1.32f     // scale of a rider of average height
#define BB_RIDER_TOP  1.25f     // head height of a seated rider above the deck
#define BB_DECK_Y     0.42f     // deck height above the sea
#define BB_RAFT_R     7.0f
#define BB_ROUND_LEN  22.0f
#define BB_MAX_ROUNDS 7
#define BB_LIP        0.42f     // how far past the edge a tube can teeter before it goes over
#define BB_LANE_R     12.0f     // lane rope around the arena

// charge timing: full at CHARGE_T, a power window right after, then it fades
#define BB_CHARGE_T   0.8f
#define BB_POWER_WIN  0.28f
#define BB_PARRY_WIN  0.15f

enum { SEG_SOLID, SEG_WOBBLE, SEG_DROP, SEG_GONE };
typedef struct {
    u8 state;
    float t;
    float shade;
} BbSeg;

typedef struct {
    float r0, r1, off;
    int n;
    BbSeg seg[BB_MAX_SECT];
} BbRing;

enum { PS_DECK, PS_FALL, PS_UNDER, PS_SWIM };

// cpu behaviours, independent of the skill dial
enum { PERS_BULLY, PERS_TURTLE, PERS_SHARK, PERS_COUNT, PERS_ALLROUND = PERS_COUNT };

typedef struct {
    V3 aim;                     // where the pointer meets the deck plane
    bool a, b, shake;
} BbInput;

typedef struct {
    int state;
    V3 pos, vel;                // y is height above the sea
    V3 acc_f;
    float face;
    float spin, twist;          // hits whirl tube and rider round; twist is how far off face they are
    // charge / dash
    bool charging;
    float charge, held_t;       // held_t: seconds since the charge started
    float dash_t, dash_pow, cooldown;
    bool power;                 // this dash was released in the power window
    bool dash_hit;              // the current dash connected with someone
    float whiff_t;              // > 0 right after a dash that hit nothing: open to punishment
    // brace / spin
    bool brace;
    float brace_t, brace_cd, winded;
    float stun, spin_cd, spin_t;
    int last_hitter;
    float last_hit_age;
    // edge
    float brace_seen;           // bb.time of the last frame spent bracing (others can read it)
    float lip_t, lip_peak;
    V3 lip_in;
    float edge_d;               // cached distance to the nearest unsafe spot (updated each step)
    V3 edge_away;
    // falling / swimming
    float fall_t, tumble, tumble_v;
    V3 tumble_axis;
    float swim_t, splash_cd;
    // visuals
    float sq, sq_v;
    V3 lean, lean_v;
    float surprise_t, grin_t, phew_t, flash_t;
    BbInput in;
    PebPose pose;
    // knockback measurement (tuning)
    V3 kb_from;
    float kb_t;
    float off_t;                // seconds this slot's remote has been disconnected
    bool cpu_hold;              // a cpu is driving this human slot until the remote comes back
    // match stats
    int wins, kos, saves, counters, powers;
    float survive;
    float out_at;
    int out_order;
} BbPlayer;

enum { HZ_NONE, HZ_BALL, HZ_WAVE };

typedef struct {
    int state;                  // 0 off, 1 incoming (telegraph), 2 on deck, 3 in the sea
    V3 pos, vel;
    float vy, t, life, sq;
    Mtx rot;
} BbBall;

typedef struct {
    int state;
    float t;
    V3 dir;
    bool hit;
} BbWave;

// a ring that widens and fades: it tilts with the deck or lies on the water, whichever it starts on
typedef struct {
    V3 at;
    GXColor c;
    float size, life, born;
} BbPing;

// a body hitting the water: a crown of spray, the jet that follows and the foam they leave
typedef struct {
    V3 at;
    float size, born;
} BbSplash;

#define BB_PINGS     16
#define BB_SPLASHES  8
#define BB_SPLASH_T  1.5f

// one short word over a player's head, in their colour; a newer one replaces it
typedef struct {
    char text[24];
    float age;
    bool live;
} BbCall;

typedef struct {
    V3 focus;
    float dist, pitch, yaw;
    float shake, punch;
    V3 punch_at;
    Camera cam;
} BbCam;

// raft layouts used by the challenge ladder
enum { SHAPE_FULL, SHAPE_SMALL, SHAPE_TINY, SHAPE_RING, SHAPE_CRESCENT, SHAPE_ISLANDS, SHAPE_STAR, SHAPE_COUNT };

typedef struct {
    const char* name;
    const char* brief;          // one confident line under the stage title
    int rivals;                 // 1..3
    u8 pers[3];
    u8 skill[3];
    int shape;
    float shrink_at;            // seconds before the raft starts to crumble
    float ball_every, wave_every;   // hazard cadence in seconds, 0 = never
    float round_len;
} BbStage;

enum { MODE_VERSUS, MODE_LADDER };

typedef struct {
    MatchSetup setup;
    int mode;
    int n;
    BbPlayer pl[MAX_PLAYERS];
    int skill[MAX_PLAYERS];
    int pers[MAX_PLAYERS];
    BbRing ring[BB_RINGS];
    float core_r;
    V3 C;
    V3 fwd, right;
    V3 tilt, tilt_v;
    float bob, bob_v;
    // round
    float round_t, round_len;
    float shrink_at, shrink_t;
    bool sudden;
    float sudden_t;
    float ball_every, wave_every, next_ball, next_wave;
    BbBall ball;
    BbWave wave;
    int hitpause;
    float timescale;
    int falls_this_round;
    // ladder
    const BbStage* stage;
    int stage_idx, lives, cleared;
    // feedback
    BbCall call[MAX_PLAYERS];
    BbPing ping[BB_PINGS];
    BbSplash splash[BB_SPLASHES];
    int n_pings, n_splashes;
    BbCam cam;
    Rng rng;
    float time;
    bool ev_first_bonk, ev_collapse, ev_splash, ev_wave, ev_ball, ev_save, ev_counter, ev_power, ev_guard;
    int bonks;
    float max_speed_seen;
    int cele_slot;
    bool match_over;
    float cheer_t;
    // tuning stats
    int kb_n;
    float kb_sum, kb_max;
    // robustness counters (fuzz and invariants)
    int edge_rr;
    int fx_bonks;                // impact effects spawned this frame (pile-ups share a budget)
    int n_collisions, energy_checks, energy_viol, void_frames;
    float max_overlap, max_ke, max_gain;
    // sound limiter: when each cue last played, how loud, and how many started this frame
    u32 snd_last[SFX_COUNT], snd_frame;
    float snd_vol[SFX_COUNT];
    int snd_n;
} BbGame;

extern BbGame bb;
extern const BbStage BB_STAGES[];
extern const int BB_STAGE_COUNT;

// sim (bumper_sim.c)
void bb_raft_reset(int shape);
bool bb_supported(float x, float z);
bool bb_supported_safe(float x, float z);
float bb_outer_radius(void);
void bb_ring_polar(int k, float x, float z, int* sector);
float bb_sector_angle(int k, int s);
void bb_players_spawn(void);
void bb_sim_step(float dt, bool live);
void bb_raft_update(float dt, bool live);
void bb_hazards_update(float dt, bool live);
int  bb_on_deck_count(void);
void bb_callout(int slot, const char* text);
void bb_sfx_at(int id, float vol, float pitch, V3 pos);
void bb_rumble(int slot, int frames);
void bb_ping(V3 at, GXColor c, float size, float life);
float bb_wave_crest(void);        // where the crest is along the wave's way, 0 over the middle of the raft
float bb_edge_dist(V3 p, V3* away);
bool bb_in_power_window(const BbPlayer* p);

// ai (bumper_ai.c)
void bb_ai_init(void);
void bb_ai_reset_round(void);
void bb_ai_think(int slot, float dt, BbInput* out);
void bb_bot_drive(int slot, const BbInput* want, u32 extra_buttons);
extern bool bb_pacifist;
const char* bb_pers_name(int pers);

const Peb* bb_cast_pick(int k, int n);   // bumper.c

// draw (bumper_draw.c)
void bb_draw_init(void);
void bb_draw_free(void);
void bb_draw_world(void);
void bb_camera_update(float dt, int focus_slot, int mode);
bool bb_pick(float ux, float uy, float plane_y, V3* out);
bool bb_project(V3 bay_pos, float* ux, float* uy);
V3 bb_world(V3 bay);
float bb_deck_rise(V3 at);     // how far the deck stands above its rest height there

// hud (bumper_hud.c)
void bb_draw_callouts(bool hint);
void bb_draw_tags(float alpha_cpu, float alpha_human, bool hint, bool count);
void bb_draw_wave_warning(void);
void bb_draw_icon(float cx, float cy, float size, float t);
void bb_hud_round_box(int round, int target, bool sudden);
void bb_hud_sudden(float t);
void bb_hud_match_point(const char* name, float a);
void bb_hud_stinger(float cover);
void bb_hud_victory(int slot, float t, int target);
void bb_hud_stage_card(float t);
void bb_hud_ladder_bar(void);
void bb_hud_result_card(const char* title, const char* sub, GXColor accent, float t);

enum { CAM_PLAY, CAM_WINNER, CAM_VICTORY, CAM_INTRO, CAM_CARD };

#endif
