// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// bonfire beat internals shared by the beat_*.c files (not part of the engine api)
#ifndef PI_BEAT_INTERNAL_H
#define PI_BEAT_INTERNAL_H

#include "../../core/common.h"
#include "../../core/audio.h"
#include "../../core/game.h"
#include "../../core/gfx.h"
#include "../../core/pebs.h"

// ---- circle space: origin on the sand at the centre of the fire, y up, +z toward the camera
// (inland), -z toward the sea. g_circle maps it to world space
#define SEATS       4
#define SEAT_R      2.50f          // drummer's hips from the fire centre
#define DRUM_FWD    0.33f          // drum stands this far in front of the drummer, toward the fire
#define DRUM_H      0.40f          // the goblet drum's head height at scale 1
#define DRUM_SY     1.2f           // standing players' drums are taller
#define HEAD_R      0.150f
#define FIRE_R      0.62f          // stone ring
#define FIRE_LIGHT_Y 0.55f
#define DANCERS     5

extern Mtx g_circle;
V3 circ_w(V3 local);


enum { HIT_CENTER, HIT_RIM };

// ---------------------------------------------------------------- chart

enum { NT_TAP, NT_ROLL };
#define NF_ACCENT 1                // a strong hit of the lead line
#define NF_SLAP   2                // an off-beat slap: the rim, played hard
#define NF_UNISON 4                // every player lands it together
#define NF_SOLO   8                // inside this player's solo bar
#define NF_CALL   16               // the leader's call in a call and response
#define NF_ANSWER 32               // everyone else's answer

typedef struct {
    float beat, end;               // music beats; end > beat for rolls
    u8 type, kind, flags;
    u8 sec;                        // section index
    s16 uni;                       // unison group, -1 none
} Note;

enum { SEC_INTRO, SEC_GROOVE, SEC_CALL, SEC_SOLO, SEC_FINALE };
typedef struct {
    u8 role;
    s8 lead;                       // calling seat (SEC_CALL)
    s8 solo[4];                    // soloist seat per bar (SEC_SOLO), -1 = everyone
    int bar0;
} Section;

#define MAX_NOTES 400              // per seat
#define MAX_SECS  16
#define MAX_UNI   24

typedef struct {
    MusicId song;
    float bpm;
    int bars, lead_in;
    int nsec;
    Section sec[MAX_SECS];
    int nuni;
    // rim voices could not be matched to the music's own lead line (logged, should be 0)
    int voice_mismatch;
} Chart;

// beat_chart.c: builds every seat's notes from the song's beat map. density 0..2 (easy keeps the
// quarter notes, hard keeps everything); scoring seats 0..nplayers-1 share calls and solos
typedef struct {
    int density;
    int solo_density;
    bool solos, calls;
    int rot;                       // which scoring seat calls and solos first
} ChartOpts;
void chart_build(Chart* c, MusicId song, int nplayers, const ChartOpts* o, Note* notes[SEATS], int count[SEATS]);
const char* song_title(MusicId song);
int song_index(MusicId song);

// ---------------------------------------------------------------- cpu drummers (beat_cpu.c)

enum { STYLE_METRONOME, STYLE_SHOWOFF, STYLE_DRAGGER, STYLE_COUNT, STYLE_HUMAN = STYLE_COUNT };
// the human style has no quirks: the test bot and a cpu covering a dropped remote
extern const char* const STYLE_NAME[STYLE_COUNT + 1];

typedef struct {
    u8 style, skill;
    float sd, bias, lapse, wrong;  // seconds; probabilities per note
    float drift, drift_sd;         // a slowly wandering offset, like a real hand's tempo sense
    int lapse_run, shaky;          // notes left in a lapse, notes left shaken after a miss
    Rng rng;
} Brain;

void brain_init(Brain* b, int style, int skill, u32 seed);
// planned press error in seconds (+ late) for a note; *skip = the hand misses this one entirely,
// *wrong = plays the other stroke
float brain_error(Brain* b, const Note* n, float bpm, bool dense, bool* skip, bool* wrong);
void brain_missed(Brain* b);

// ---------------------------------------------------------------- the drummers as the art sees them

typedef struct {
    bool on;                       // seat is in the match
    bool player;                   // a scoring seat (has a lane)
    V3 seat, drum;                 // circle space
    float yaw;                     // mtx_trs yaw, facing the fire
    const Peb* peb;
    PebPose pose;
    float hit_t;                   // seconds since the last hit (drum ring, body)
    int hit_type;
    float hit_pow;                 // 0..1 strength of that hit
    float hit_side;                // alternates -1 / 1: which hand played
    float lift[2];                 // 0..1 how far each hand is up off the skin
    bool both;                     // the stroke coming up lands with both hands
    float rolling;                 // 0..1 a roll is going on
    float spot;                    // 0..1 solo / call spotlight
    float glow;                    // 0..1 drum highlight
    float miss_t;                  // seconds since a miss (a wince)
    float joy;                     // 0..1 after unisons and big streaks
    float drum_sy;                 // drum height scale, fitted to the drummer's reach
} ArtSeat;

typedef struct {
    ArtSeat seat[SEATS];
    float heat;                    // 0..1 fire size (grows with the group's streak)
    float flare;                   // 0..1 short burst on accents and unisons
    float beat;                    // song position, for anything that moves on the beat
    float bpm;
    float t;                       // seconds since init
    float party;                   // 0..1 how hard the dancers go
    float fireworks;               // > 0 while the finale show is on
    int closeup;                   // -1 or the seat a close-up frames
} ArtState;

extern ArtState g_art;

// ---------------------------------------------------------------- the match (beat.c)

enum { G_PERFECT, G_GREAT, G_GOOD, G_MISS, G_COUNT, G_STRAY = G_COUNT };   // a stray is only ever shown
enum { WHY_NONE, WHY_CENTER, WHY_RIM };     // a miss by the wrong stroke: what the note wanted
enum { PH_WAIT, PH_PLAY, PH_OUTRO, PH_CALIB, PH_STAGE, PH_STAGE_END };
// judgement windows either side of a note, seconds
#define W_PERFECT 0.035f
#define W_GREAT   0.070f
#define W_GOOD    0.110f
#define W_MISS    0.140f
#define CAL_TAPS  20               // taps the timing setup wants
#define STAGE_CARD_TIME 3.0f       // the card before a ladder song
#define STAGE_END_TIME  3.0f       // the result after it

typedef struct {
    bool on, scoring, human, bot, autop;   // autop: a cpu covers a dropped remote
    int pad;
    int score, combo, best_combo;
    int grade_n[G_COUNT], strays, wrong, roll_ticks;
    u8 judged[MAX_NOTES];          // 0 open, 1 judged, 2 skipped (a pause or a hitch)
    int next;                      // first note not yet judged
    int last_grade, why;
    float last_err;                // seconds, + = late
    float grade_t;                 // seconds since the last judgement
    float late, lean;              // how far behind the song this player usually hits, and what is taken off for it
    int late_n;
    int roll;                      // the roll being played, -1 none
    float roll_tick;               // next 16th of it
    bool rolling;
    // bot / cpu plan
    int plan_note;
    float plan_beat;
    bool plan_skip, plan_wrong;
    int hold_frames;
    u32 hold_btn;
    Brain brain;
    float lost_t, auto_time;
    // stats
    int solo_notes, solo_perfect, unison_ok;
    float err_sum;
    int err_n;
    float pop_t;                   // score popup
    int pop_pts;
} Player;

typedef struct {
    MatchSetup set;
    int n;                         // scoring players (seats 0..n-1)
    int phase;
    float pt, time;
    Chart ch;
    MusicId song;
    float bpm, tempo;
    Note note[SEATS][MAX_NOTES];
    int nn[SEATS];
    Player pl[SEATS];
    // clock: music beats at the speaker, stepped by the fixed step and locked onto the audio
    float beat, rate;
    bool live, free_run;
    float offset_s;                // tv lag: hits are judged this much later
    int density;
    // the shared fire
    float heat;                    // 0..1 from the group's combined streak
    int tier;                      // 0..3: x1..x4
    float tier_t;                  // seconds since the tier changed
    int tier_dir;
    // unisons
    u8 uni_hits[MAX_UNI], uni_fail[MAX_UNI], uni_done[MAX_UNI];
    int uni_ok, uni_total;
    float uni_t;                   // seconds since the last "together"
    bool uni_last_ok;
    // sections
    int sec;                       // current section index
    float sec_t;                   // seconds since it began
    bool fireworks;                // the finale is earned
    // ladder
    bool ladder;
    int stage, stage0, cleared, ladder_total, tries;
    bool stage_won, stage_failed;
    bool over;                     // the match is done; the last card stays up through the fade
    float out_t;                   // seconds since the song let go, for the camera and the fireworks
    int sparse;                    // guides fade before the drum
    bool perfect_solo;
    // calibration
    int cal_taps;
    float cal_err[32];
    float cal_result;
    int cal_state;
    int cal_runs, cal_seat;        // cal_seat: who asked for the timing setup
    // back from a pause: the song waits for three clicks
    bool count_in;
    float count_t;
    int count_n;
    float shake;
} Beat;

extern Beat g_bt;
float beat_now(void);              // judged song position (clock minus the tv offset)
float beat_spb(void);              // seconds per beat at the current tempo
float beat_approach(void);         // beats a note is in view
float beat_intro_end(void);        // the beat on which the opening shot settles
void beat_stage_progress(char* out, int size);
const char* beat_stage_name(void);
const char* beat_stage_goal(void);
MusicId beat_stage_song(void);
float beat_stage_tempo(void);
int beat_stage_count(void);

// beat_hud.c
void hud_sprites_init(void);
void hud_sprites_free(void);
void hud_draw_all(void);

// beat_art.c
void art_init(u32 seed, const Peb* dancers[DANCERS]);
void art_free(void);
void art_update(void);                         // fixed step: embers, smoke, flicker, dancers, fireworks
void art_burst(int seat, int type, float pow);  // hit juice at a drum
void art_firework(float pow);                   // launch one shell over the sea
void art_draw_shadow_casters(void);            // before the frame's first gfx_camera
void art_draw_scene(void);                     // camera already set: world, circle, fire, pebs
void art_draw_fire_fx(void);                   // transparent pass: flames, embers, smoke, fireworks
V3 art_head(int seat);                         // a point just above a drummer's head, circle space
u32 art_digest(void);

#endif
