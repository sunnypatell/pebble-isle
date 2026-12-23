// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_AUDIO_H
#define PI_AUDIO_H

#include <stdbool.h>

// every sound and song is synthesized at runtime; there are no sample files

typedef enum {
    // ui
    SFX_UI_MOVE, SFX_UI_SELECT, SFX_UI_BACK, SFX_UI_ERROR, SFX_UI_TOGGLE,
    // match flow
    SFX_COUNT_BEEP, SFX_COUNT_GO, SFX_WHISTLE, SFX_TICK, SFX_TIMEUP,
    SFX_FANFARE, SFX_SPARKLE, SFX_CHEER, SFX_AWW,
    // action
    SFX_POP, SFX_SPLAT, SFX_THROW, SFX_HIT, SFX_BOING, SFX_SPLASH, SFX_DASH,
    SFX_BUMP, SFX_COIN, SFX_COMBO, SFX_RING, SFX_BOOST, SFX_FALL, SFX_STEP,
    SFX_JUMP, SFX_LAND, SFX_BREAK, SFX_WIND,
    // peb voices, pitch varies per character
    SFX_VOICE_YAY, SFX_VOICE_OOF, SFX_VOICE_HUH, SFX_VOICE_HMM,
    // appended below this line only, so existing ids never renumber
    // ui motion and texture
    SFX_UI_WHOOSH,        // screen / panel transition
    SFX_UI_SLIDE,         // slider tick while dragging
    SFX_UI_CAROUSEL,      // carousel / list step
    SFX_UI_TYPE,          // on-screen keyboard key
    SFX_UI_TOAST,         // notification pop-in
    SFX_UI_CONFIRM,       // decisive confirm (start match, save)
    // footsteps per surface (use sfx_footstep)
    SFX_FOOT_SAND, SFX_FOOT_WOOD, SFX_FOOT_STONE, SFX_FOOT_GRASS, SFX_FOOT_WATER,
    // world one-shots
    SFX_GULL, SFX_WAVE_LAP, SFX_FOGHORN, SFX_BELL, SFX_SPLASH_SMALL, SFX_RUSTLE,
    // harbour and naval
    SFX_CANNON,           // cannon thump
    SFX_SKIP,             // cannonball skipping off the water
    SFX_SPLINTER,         // wood splintering
    SFX_HULL_SCRAPE,      // hull grinding along a wall or rock
    SFX_STONE_CLANK,      // heavy ball banking off a stone wall
    SFX_MINE_BLAST,       // muffled underwater blast and the water column falling back
    SFX_ARM_BEEP,         // short electronic arming chirp
    SFX_MOTOR_LOOP,       // outboard motor; loop it and pitch it with the throttle via sfx_loop_set
    SFX_STING,            // ~2.8 s boot logo sting with a soft pad tail (ready within the first init steps)
    // table games and crowds
    SFX_CLACK,            // hard disc (puck) on wood
    SFX_RAIL_TING,        // disc off a brass rail or post
    SFX_GOAL_HORN,        // arena goal horn
    SFX_THUNK,            // something dropped onto a table
    SFX_PLANT,            // a mallet or paddle planted firmly
    SFX_LUNGE,            // quick body or arm lunge whoosh
    SFX_GASP,             // crowd gasp
    SFX_APPLAUSE,         // crowd applause, ~2 s
    // hand drums
    SFX_DRUM_CENTRE,      // open bass stroke in the middle of a goblet drum
    SFX_DRUM_RIM,         // ringing tone stroke at the edge of the drumhead
    SFX_CLAP,             // one hand clap
    // river run
    SFX_PADDLE,           // a paddle blade biting in, the pull and the drips
    SFX_RAFT_ROCK,        // inflated hull thumping a rock, a rubbery squeal and the slap of water
    SFX_GATE_CHIME,       // bright two-note chime for a speed gate
    // fishing
    SFX_CAST_WHOOSH,      // rod swish with the line hissing out
    SFX_LINE_ZIP,         // drag paying out line; loop it and pitch it with the load
    SFX_REEL_CLICK,       // reel ratchet ticking; loop it and pitch it with the winding speed
    SFX_STRIKE_SPLASH,    // a fish taking hard at the surface, with weight
    SFX_FISH_FLOP,        // a landed fish slapping in the hands or the bucket
    SFX_PLOP,             // a float landing on the water
    SFX_ROD_CREAK,        // a loaded rod and reel straining
    SFX_LINE_SNAP,        // the line parting under too much load
    // beach bocce
    SFX_SAND_THUD,        // a heavy ball landing in dry sand: a soft low thump and a spray of grains
    SFX_SAND_ROLL,        // a ball rolling through sand (loop): low rumble with sparse crunches
    SFX_TAPE,             // a measuring tape running out: quick metal ticks over the blade's hiss
    SFX_NOTE,             // one soft bell note, c6 at pitch 1: play tunes with the pitch
    SFX_COUNT
} SfxId;

// ambience beds: layered loops plus randomised one-shots (gulls, distant voices, rigging).
// pick the one that matches where the camera is; switching crossfades
typedef enum {
    AMB_NONE = -1,
    AMB_BEACH,            // surf on sand, gulls, light breeze in palms
    AMB_PLAZA,            // town murmur, fountain, distant cafe clink
    AMB_PIER,             // water under planks, creaking wood, rigging, gulls
    AMB_BAY,              // open water, gentle swell, distant shore
    AMB_HILLTOP,          // wind over grass, faraway surf
    AMB_SKY,              // high-altitude wind (gliding)
    AMB_MENU,             // soft, low island bed under menus
    AMB_HARBOR,           // sunset harbour: halyards tapping masts, hull knocks, a distant engine
    AMB_BONFIRE,          // beach fire at night: crackle and the fire's breath, surf in the dark, faint wind
    AMB_RIVER,            // a river gorge: whitewater roar over a low rumble, sloshing water, drips
    AMB_COUNT
} AmbienceId;

typedef enum { SURF_SAND, SURF_WOOD, SURF_STONE, SURF_GRASS, SURF_WATER } Surface;

typedef enum {
    MUS_NONE = -1,
    MUS_TITLE, MUS_MENU, MUS_PAINT, MUS_BUMPER, MUS_TOSS, MUS_GLIDE,
    MUS_RESULTS, MUS_FINALE,
    // appended below this line only
    MUS_SPOT,             // spot on!: curious, light, sneaky
    MUS_SKIFF,            // harbor havoc: tense, playful naval duel
    MUS_PUCK,             // pier puck: fast, bright, percussive
    // bonfire beat: strict 4/4 songs with a real ending (they play once, no loop)
    MUS_BEAT_1,           // "embers", 96 bpm, sparse, teaches the beat
    MUS_BEAT_2,           // "tide line", 120 bpm, syncopated
    MUS_BEAT_3,           // "wildfire", 140 bpm, dense finale
    MUS_BOCCE,            // beach bocce: a slow, warm late-afternoon bossa
    MUS_RAPIDS,           // river run: driving and bright, an intensity stem that rises with speed
    MUS_REEL,             // reel deal: calm, bright morning on the water; an urgent stem for fights
    MUS_COUNT
} MusicId;

void audio_init(void);
void audio_update(void);                 // once per frame on the main thread

// vol 0..1, pitch 1 = original, pan -1 (left) .. 1 (right). returns a handle or -1
int  sfx_play(SfxId id, float vol, float pitch, float pan);
void sfx_stop(int handle);
// looping sounds (wind, engines). keep the handle and update every frame
int  sfx_loop(SfxId id, float vol, float pitch);
void sfx_loop_set(int handle, float vol, float pitch, float pan);
void sfx_loops_hold(bool held);          // silences every running loop, for a pause

void music_play(MusicId id);             // the current track fades, the new one follows; no-op if id is already playing
                                         // (menu-type tracks re-enter at their loop point after the first play)
void music_stop(float fade_seconds);
void music_set_tempo(float scale);       // 1 = normal
void music_rush(bool on);                // the last stretch: a fill, then from the next bar line the song runs faster,
                                         // a semitone up and at full intensity. a count-in or a new song ends it
MusicId music_current(void);
// 0..1: crossfades the current track's intensity stem in (and its calm-only parts out) when it
// has one; resets to 0 whenever a new track starts
void music_set_layer(float intensity);
void music_pause(bool held);             // hold the song where it is (beat clock too); false resumes it
// a countdown starts: the song breaks off, counts itself in and its theme lands in `lead` seconds.
// call it again with 0 on the go itself, which is where the theme really lands
void music_count_in(float lead);
bool music_counting_in(void);            // from the first number to the go
// the match is over: the song drops what it is doing and plays its own written ending, on the spot.
// after that only a count-in or music_play brings music back
void music_finish(void);

void audio_set_volume(float music, float sfx);

// ambience: night = true switches to the night variant (crickets, quieter town, foghorn)
void audio_ambience(AmbienceId id, bool night);
void audio_ambience_volume(float v);     // 0..1, a game's own level
void audio_ambience_duck(float k);       // on top of that level, while the game is paused
// one footstep on a surface with natural variation; speed 0..1 scales weight
void sfx_footstep(Surface s, float speed, float pan);

// music clock and meter (lock-free, main thread). beats are measured at the speaker, so a
// rhythm game can judge hits against them directly; tv latency still needs a user offset
float music_beats(void);                 // beats of the current track heard so far, follows
                                         // music_set_tempo; 0 when nothing plays
float music_bpm(void);                   // the current track's written tempo, 0 when nothing plays
float audio_level(void);                 // rms of the final mix over the last ~100 ms, 0..1

// note charts that follow the music: the song's lead percussion line as 16th-note onset masks.
// bar b, step k (0..15) sounds at beat b * 4 + k / 4 of music_beats(); bit k = step k
typedef struct {
    float bpm;
    int bars;                    // whole song, including the count-in
    int lead_in_bars;            // bars before the first lead hit
    const unsigned short* lead;  // [bars] every lead hit
    const unsigned short* accent;// [bars] the strong ones (a subset of lead)
} BeatMap;
const BeatMap* music_beatmap(MusicId id);   // NULL for songs without a lead line

// incremental init for a boot splash: each call hands ~7 ms to the pre-render (a worker that
// only runs while this sleeps or the game waits for vsync) and returns true once everything is
// ready. the sparkle and ui clicks play after the first few calls, music once its instruments
// exist (a music_play before that starts the track as soon as it can). audio_init loops over it
bool audio_init_step(void);

#endif
