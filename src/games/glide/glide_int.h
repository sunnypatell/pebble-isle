// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// sky hoops internals shared by the glide sources. everything exported is gl_ prefixed
#ifndef GLIDE_INT_H
#define GLIDE_INT_H

#include "../../core/common.h"
#include "../../core/game.h"
#include "../../core/gfx.h"
#include "../../core/pebs.h"
#include "../../core/world.h"

#define GL_MAX_RINGS   40
#define GL_MAX_PTS     112
#define GL_LINE_MAX    1600
#define GL_MAX_UP      6
#define GL_MAX_STARS   8
#define GL_SHORE_N     72
#define GL_SCARF_N     9
#define GL_TRAIL_N     22
#define GL_POPS        4
#define GL_MAP_RES     128
#define GL_CROWD       6

// flight tuning (units: an average peb is 1 tall, the glider spans ~4)
#define GL_SPD_MIN     11.5f
#define GL_SPD_CRUISE  20.0f
#define GL_SPD_BOOST   35.0f
#define GL_SPD_CAP     42.0f
#define GL_GRAV        15.0f
#define GL_SINK        0.7f
#define GL_HANG        1.2f    // how far the pilot and the control bar reach below the wing, for ground contact
#define GL_CLIMB_MAX   0.56f
#define GL_DIVE_MAX    0.78f
#define GL_RING_R      5.2f
#define GL_PASS_PAD    2.0f    // forgiveness outside the visible ring
#define GL_PERFECT_R   1.7f
#define GL_LH_R        2.6f    // lighthouse collision radius
#define GL_LH_H        17.0f   // lighthouse height above its base
// glider space: where the harness clips to the keel, and the middle and half width of the control bar
#define GL_HANGPT      v3(0, 0.02f, 0.06f)
#define GL_BAR         v3(0, -1.04f, 0.34f)
#define GL_BAR_W       0.56f

enum { RK_NORMAL, RK_BOOST, RK_FINISH };
enum { TAG_NONE, TAG_BEACH, TAG_PIER, TAG_BAY, TAG_HILL, TAG_PLAZA, TAG_LIGHTHOUSE, TAG_COAST, TAG_COUNT };

typedef struct {
    V3 pos, n, a, b;          // center, travel normal, in-plane basis (a horizontal, b up-ish)
    float radius;
    float s;                  // arc length along the racing line
    u8 kind, tag;
} GlRing;

typedef struct { V3 base; float radius, top, strength; } GlUpdraft;
typedef struct { V3 pos; float respawn, phase, s; } GlStar;   // s = where it sits along the racing line

typedef struct {
    // island survey
    V3 center;
    float shore[GL_SHORE_N];
    float island_r, hmax, ceiling;
    float map_x0, map_z0, map_size;
    Texture map_tex;
    bool map_ok;
    V3 spot[SPOT_COUNT];
    V3 lighthouse;
    int dir;                  // +1 ccw, -1 cw around the center
    // control polygon and dense racing line (closed loop)
    int npts;
    V3 pt[GL_MAX_PTS];
    int pt_ring[GL_MAX_PTS];  // ring index or -1
    int nline;
    V3 line[GL_LINE_MAX];
    float line_s[GL_LINE_MAX + 1];
    float lap_len;
    int laps;
    int nrings;
    GlRing ring[GL_MAX_RINGS];
    int nup;
    GlUpdraft up[GL_MAX_UP];
    int nstar;
    GlStar star[GL_MAX_STARS];
    V3 start_pos;
    float start_yaw;
    int ncrowd;
    V3 crowd_pos[GL_CROWD];
    float crowd_yaw[GL_CROWD];
} GlCourse;

typedef struct { float sx, sy; bool boost, brake; } GlCtl;

typedef struct { char text[32]; GXColor color; float age; float size; } GlPop;

enum { STYLE_ACE, STYLE_BOOSTER, STYLE_DRAFTER, STYLE_COUNT };

typedef struct {
    float wobble, react, cruise, boost_min, boost_greed, brake_k;
    int style;
    float ease;               // 0..1 how much this pilot holds back once well clear of every human
} GlAiParams;

// solo challenge ladder
enum { ST_TIME, ST_CHAIN, ST_PRECISION, ST_DUEL, ST_STARS, ST_PACK };
typedef struct {
    const char* name;
    const char* goal;
    u8 type, laps, rivals, rival_skill, rival_style, no_boost;
    float ring_scale, slalom, miss_penalty, imperfect_penalty, star_penalty;
    float pace[3];            // bronze / silver / gold average speed targets (units per second)
} GlStage;
#define GL_STAGES 15
#define COUNT_FROM 0.8f          // the 3, 2, 1 starts this long into the intro

typedef struct {
    // flight state
    V3 pos, prev, vel;
    float yaw, pitch, bank, speed, vz;
    float boost_meter, boost_hold, boost_ring_t, boost_vis;
    bool boosting, braking;
    GlCtl ctl;
    float draft;              // 0..1 slipstream strength this frame
    float draft_t;            // time spent drafting (for the whoosh cue)
    // race state
    int next_ring, lap, rings_passed, streak, best_streak, perfects;
    int perfect_chain, best_chain;
    float progress;
    int place, finish_place;
    bool finished, dnf;
    float finish_time, lap_start, lap_time[4];
    float cross_t;            // race time of the latest gate crossing, exact within the frame
    bool crossed_line;        // finished this step, place still to be settled
    float auto_t;             // seconds the autopilot flew for a lost remote
    float wrong_t, bump_t, flare_t, freeze_t, pass_t, perfect_t;
    int last_ring;            // ring index passed most recently (for the pop anim)
    V3 pass_vel;              // how the glider was moving as it went through
    int miss_ring;            // ring index missed most recently (greys out and drops)
    float miss_t;
    bool pass_perfect, film_aim;
    int misses, bumps, stars;
    float below_t;
    // solid things
    V3 knock;                 // speed thrown back by a wall, dies away
    float veer_yaw, veer_t;   // heading a wall turns the glider to
    float rub_t, pin_t, reel; // since the last scrape, time held against something, wobble left over from a hit
    // ai
    bool cpu;
    GlAiParams ai;
    float ai_s, ai_seed, ai_boost_cd, ai_hold, ai_cruise0;
    int ai_thermal, ai_dodge;
    bool ai_sling, autopilot, disconnected;
    u32 star_mask;
    int fuzz_mode, ring_seq;
    float fuzz_t;
    float st_speed, st_brake, st_boost, st_thermal, st_frames;
    float victory_a;
    // bot pointer (autotest human driver)
    float bot_px, bot_py, bot_vx, bot_vy;
    float bot_hist[12][2];
    int bot_head;
    // look
    PebPose pose;
    float face_t;
    PebFace face;
    float flutter, squash;
    float hip_h, tuck, jolt;  // hip height of this pilot, -1 pushed out .. 1 tucked in, roll left over from a knock
    V3 scarf[GL_SCARF_N], scarf_old[GL_SCARF_N];
    V3 trail[2][GL_TRAIL_N];
    int trail_head, trail_count;
    GlPop pop[GL_POPS];
    int wind_sfx;
} GlRacer;

typedef struct {
    V3 eye, look, up;
    float fov, yaw, pitch, shake, kick;
    float boom, lift;         // share of the way out from the pilot and height added to see round a wall
    bool init;
} GlCam;

typedef struct {
    float x, y, w, h, k;      // ui rect and hud scale
    int racer;
    bool human;
    GlCam cam;
    Camera camera;
    float track_t, track_cd;  // spectator trackside shot
    V3 track_eye;
    // projected during the 3d pass for the 2d pass
    bool ring_on;
    float ring_x, ring_y, ring_dist;
    bool tag_on[MAX_PLAYERS];
    float tag_x[MAX_PLAYERS], tag_y[MAX_PLAYERS];
    float tri_count;
} GlView;

enum { PH_SELECT, PH_INTRO, PH_RACE, PH_END };

typedef struct {
    MatchSetup setup;
    Peb peb[MAX_PLAYERS];
    int n, nhumans, nviews;
    // ladder
    int stage;                // -1 = a normal race
    const GlStage* st;
    char stage_name[32], stage_goal[64];
    bool no_boost;
    float plain_lap;       // lap length with plain hoops: every stage's times come from it
    float penalty, target[3];
    int medal, sel_hover, sel_press;
    float sel_t, sel_fade, intro_fade;
    bool solo_menu, fuzz, time_up;
    int film_state, film_ring;
    float film_t;
    GlRacer r[MAX_PLAYERS];
    GlView view[MAX_PLAYERS];
    int phase;
    float t, race_t, end_t, end_race_t, leader_done_t;
    bool leader_done, final_lap_music;
    int finished_count;
    int order[MAX_PLAYERS];
    Rng rng;
    // spectator director
    int spec_racer;
    float spec_t;
    float crowd_cheer;
    // fun metrics
    int overtakes, lead_changes, prev_order[MAX_PLAYERS], cand_order[MAX_PLAYERS];
    float cand_t;
    // test bookkeeping
    bool shot_done[16];
    int landmark_shots;
    u32 tri_sum, tri_max, tri_frames;
    float tri_max_t;
} GlGame;

extern GlCourse gC;
extern GlGame g;

// particles are drawn once per view, so bursts thin out in split screen
static inline int gl_fxn(int n) { return g.nviews > 2 ? (n + 2) / 3 : g.nviews > 1 ? (n + 1) / 2 : n; }

// course.c
void  gl_course_build(u32 seed, float ring_scale, float slalom);
void  gl_course_free(void);
float gl_ground(float x, float z);
V3    gl_line_at(float s);
V3    gl_line_dir(float s);
float gl_line_nearest(V3 p, float hint, float window);
float gl_wrap_s(float s);
float gl_updraft_lift(V3 p);
float gl_shore_r(float th);

// flight.c
void gl_racers_init(void);
void gl_race_step(void);
void gl_hold_step(float t);
void gl_update_places(void);
void gl_racer_visuals(GlRacer* r, float dt);
void gl_pop(GlRacer* r, const char* text, GXColor c, float size);
void gl_ai_control(int i, GlCtl* out);
void gl_bot_drive(int i, bool racing);
GlAiParams gl_ai_params(int skill, int style);
V3   gl_racer_fwd(const GlRacer* r);
void gl_mtx_mul(Mtx out, Mtx a, Mtx b);
void gl_mtx_euler(Mtx out, V3 pos, V3 rot);
void gl_glider_mtx(const GlRacer* r, Mtx out);
void gl_peb_mtx(const GlRacer* r, Mtx glider, Mtx out);
void gl_body_mtx(const GlRacer* r, Mtx peb, Mtx out);
bool gl_star_hunt(void);
bool gl_flown_by_hand(const GlRacer* r);

// render.c
void gl_render_init(void);
void gl_render_free(void);
void gl_cam_update(GlView* v, float intro_k, bool snap);
float gl_sight(V3 a, V3 b, float room);
void gl_draw_view(int vi);

// vhud.c
void gl_hud_view(int vi);
void gl_hud_global(void);
void gl_draw_icon(float cx, float cy, float size, float t);
const char* gl_ordinal(int place);
int  gl_centis(float t);                             // a time as shown, which is how medals judge it
void gl_format_time(char* buf, int n, float t);

#endif
