// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// spot on!: shared state between the spot modules. every extern symbol is spot_ prefixed
// because all minigames link into one binary.
#ifndef SPOT_INTERNAL_H
#define SPOT_INTERNAL_H

#include "../../core/common.h"
#include "../../core/crowd.h"
#include "../../core/game.h"
#include "../../core/gfx.h"
#include "../../core/pebs.h"
#include "../../core/world.h"

#define SPOT_MAX 50
#define SPOT_PURPLE rgb(176, 108, 255)
#define SPOT_FOV 40.0f
// the jogging loop: two straights and two half circles, TRACK_LANES lanes wide
#define TRACK_L 3.3f                       // half a straight
#define TRACK_R 2.5f                       // bend radius of the middle lane
#define TRACK_LANE 0.58f
#define TRACK_LANES 4
#define TRACK_W (TRACK_LANE * TRACK_LANES) // full width
#define DANCE_SP 1.45f                     // dancers and floor tiles
#define HORSES 8
#define CAROUSEL_R 2.35f
#define CAROUSEL_TOP 0.38f                 // platform height
#define SPOT_MAX_ROUNDS 16                 // only reached when nobody finds anything for rounds on end

typedef enum { R_WANTED, R_TWINS, R_OFFBEAT, R_MOOD, R_LIGHTS, R_SHADOW, R_SPEED, R_COUNT, R_LOST, R_SHUFFLE, R_SNAP, R_NUM } RuleId;
typedef enum { V_BEACH, V_PLAZA, V_PIER, V_HILL, V_BAY, V_NUM } VenueId;
typedef enum { B_IDLE, B_MILL, B_RING, B_DANCE, B_SWIM, B_TUBE, B_SIT, B_RIDE, B_RUN, B_SHUFFLE } Behavior;
typedef enum { ROLE_DECOY, ROLE_TARGET, ROLE_TWIN, ROLE_NEAR, ROLE_COUNTED, ROLE_CANDIDATE } Role;
typedef enum { REACT_NONE, REACT_WIN, REACT_SHRUG, REACT_SAD, REACT_GASP, REACT_CLAP } React;
typedef enum { PH_CARD, PH_COUNT, PH_WATCH, PH_HUNT, PH_REVEAL, PH_TIMEUP, PH_FINISH, PH_WIPE } Phase;
typedef enum { DIFF_PORTRAIT, DIFF_HEAD, DIFF_SHAPE, DIFF_CROWD } DiffMode;
typedef enum { COUNT_HATS, COUNT_OUTFIT, COUNT_BALD } CountKind;

typedef struct {
    Peb look;
    PebPose pose;
    V3 pos, home, goal;
    float yaw, rad, ang, angv, spd, phase, wait, fidget, turn_to;
    float lane, tread;       // a runner's own lane; a swimmer standing upright in the water, 0..1
    u8 beh, role, slot;
    bool pickable;
    u8 react;
    float react_t, react_yaw, react_delay;
    PebAnim base_anim;
    PebFace base_face;
    // screen cache, refreshed every step
    bool vis;
    float sx, sy, fy, hy, r, depth, px_h;
    float vsx, vsy;          // smoothed screen velocity, px per step
    s8 lod;                  // lod last drawn
} Member;

typedef struct {
    RuleId rule;
    VenueId venue;
    TimeOfDay tod;
    int n, target, twin, answer, opts[4];
    float diff, motion, sim;
    PebFace face_crowd, face_odd;
    Peb poster;
    CountKind count_kind;
    u8 count_outfit;
    Peb lost_look;          // the owner's full look, hat included (owner wears none in the crowd)
    V3 hat_pos;
    float hat_yaw;
    char ask[48];           // reminder bar text
    char sub[64];           // card sub line
    // stage
    V3 c;
    float R, ground;
    V3 sea_dir;
    bool has_sea;
    float sea_y, swell;      // water level, and how much of the open sea's swell reaches the bay
    // camera
    Camera cam;
    float cam_yaw, cam_pitch, cam_dist;
    V3 cam_target;
    float safe_bottom;
    // rule state
    float beats, lag;        // the dance clock in beats of the music, and how far behind the odd one is
    float track_yaw;
    bool carousel;
    float carousel_ang, carousel_w;
    bool dance_floor;
    int dance_cols, dance_rows;
    int photo_rows;
    V3 row_c[4];
    float row_w[4], row_d;
    bool lanterns;
    bool towels;
    int shuffle_n, shuffle_left;
    float shuffle_step, shuffle_t, shuffle_mark;
    int sw_a[2], sw_b[2], sw_n;
    Peb snap_before, snap_after;   // snapshot: the changed guest's look before/after the flash
    float snap_t;                   // memorize time before the flash
    bool snap_done;
    float safe_right;
    V3 spot_c;              // the landmark's own centre: flat ground within R of it
    float area_x, area_z;   // crowd ellipse semi-axes along camera right / forward
    float ring_k;            // how flat the walkers' lanes are, depth over width
    V3 slot_pos[SPOT_MAX];
    int slot_member[SPOT_MAX];
    int rank[SPOT_MAX];     // speedster: members ordered fastest first
} Round;

// what a round should be; -1 / negative fields mean "pick for me"
typedef struct {
    RuleId rule;
    float diff;
    int venue, tod, n;
    float motion;
} RoundSpec;

enum { AI_WAIT, AI_SCAN, AI_HOME, AI_DONE };
enum { STYLE_NEUTRAL, STYLE_SPRINTER, STYLE_STEADY, STYLE_SCANNER, STYLE_COUNT };

typedef struct {
    int state;
    float x, y, vx, vy, gx, gy;
    float timer, dwell, think;
    int chosen, follow, btn;
    float seen_t[SPOT_MAX];
    float tremor;
    bool hold;
    int hold_frames;
    bool counted;
    int count_i, est;
    int style;
    u8 memo[SPOT_MAX];
    Rng rng;
} Agent;

typedef struct {
    bool human, bot;
    int pad;
    float x, y;
    float press;
    bool click;
    float frozen;
    bool out;
    int hover, hover_btn;
    int twin_pick;
    int points;
    float pop_t;
    char pop[24];
    float pop_x, pop_y;
    GXColor pop_c;
    float x_t, x_x, x_y;
    float skill;
    bool takeover;          // a human whose remote dropped: a cpu plays the slot until it returns
    float auto_time;        // seconds of the hunt the cpu has played for them
    bool fuzz;              // autotest fuzzer drives this slot with random input
    float frozen_for;       // how long the current freeze has lasted (fuzz invariant)
    Agent ai;
} Player;

typedef struct {
    MatchSetup setup;
    bool solo;
    Phase phase;
    float t, pt, hunt_t;
    int round_no, level, cleared;
    int goal;                // points that win the match
    float bank, bank_flash, bank_shake;
    float bank_delta;
    int dead_btns;
    float hitstop;
    int wipe_stage;          // round change under a full-screen wipe: build, relight, finish
    float wipe_out;          // seconds since the wipe started to uncover the new round
    int lit_tod;             // time of day the island is currently lit for
    int daylight;            // the match's daytime lighting for rules that don't need night/sunset
    float flash;
    float notice_t;
    char notice[48];
    bool fuzz;
    int pause_state;
    int paused_frames, draw_frames_since_update;
    float pause_t_before;
    int fuzz_steps;
    int streak, best_streak;
    float tempo;             // music tempo scale, so the dancers keep to it
    const char* stage_name;
    int found, winner_mask;
    float card_len, count_len;
    bool first_round;
    Player pl[MAX_PLAYERS];
    Round r;
    Member m[SPOT_MAX];
    Camera cam;
    Camera cam_from;
    float zoom;
    Rng rng;
    float scene_fog_start, scene_fog_end;
    // rule order
    int deck[R_NUM], deck_n, deck_i;
    int forced[16], forced_n;
    int last_rule;
    bool seen_rule[R_NUM];
    bool new_rule;
    // stats for the test log
    float solve_times[64];
    int solves;
    u32 tri_max, tri_sum, tri_frames;
    int pick_log;
    float bank_min;
    int clutch;
} SpotGame;

extern SpotGame spot_g;

// crowd: looks, stages, motion, projection, picking (spot_crowd.c)
float spot_look_diff(const Peb* a, const Peb* b, DiffMode mode);
bool  spot_shape_distinct(const Peb* p);
void  spot_round_build(Round* r, Member* m, Rng* rng, const RoundSpec* spec);
void  spot_snap_apply(void);
void  spot_crowd_update(float dt);
void  spot_crowd_project(const Camera* cam);
int   spot_pick(float x, float y);
bool  spot_project(const Camera* cam, V3 w, float* x, float* y, float* depth);
V3    spot_member_center(const Member* mb);
float spot_member_height(const Member* mb);
void  spot_react(int idx, React rc, float dur, float face_yaw);
void  spot_react_after(int idx, React rc, float dur, float face_yaw, float delay);
const char* spot_rule_name(RuleId r);
const char* spot_rule_title(RuleId r);
GXColor spot_rule_color(RuleId r);
bool  spot_is_answer(int idx);
void  spot_fit_camera(Round* r);
V3    spot_track_point(const Round* r, float s, float lane, float* yaw);
void  spot_horse(const Round* r, int k, float ang, V3* pos, float* yaw);
float spot_swell(float x, float z);

// scene: props, venue dressing, camera helpers (spot_scene.c)
void spot_scene_init(void);
void spot_scene_free(void);
void spot_scene_round_setup(void);
void spot_scene_draw_props(float t);
void spot_scene_draw_hat(Mtx m);
void spot_scene_draw_crowd(void);
void spot_scene_draw_marks(void);
void spot_scene_draw_glows(void);
void spot_scene_fog(void);

// cpu + test bot visual search (spot_ai.c)
void spot_ai_round_start(int slot);
void spot_ai_step(int slot);

// 2d (spot_ui.c)
void spot_ui_rule_icon(RuleId r, float cx, float cy, float size, float t);
void spot_ui_card(float t);
void spot_ui_reminder(float a);
void spot_ui_bank(void);
void spot_ui_buttons(float a);
int  spot_ui_button_at(float x, float y);
void spot_ui_button_rect(int i, float* x, float* y, float* w, float* h);
void spot_ui_dark_mask(void);
void spot_ui_spotlight(float x, float y, float rad, float a);
void spot_ui_cursors(void);
#define SPOT_CHIP_TIGHT 160.0f   // chips narrower than this have no room for "pts" beside the pips
float spot_ui_chip_w(void);
void spot_ui_pips(void);
void spot_ui_emblem(float cx, float cy, float size, float t);
void spot_ui_shuffle_hint(void);
extern int spot_lod_count[3];     // crowd members drawn at each detail level, for the log

#endif
