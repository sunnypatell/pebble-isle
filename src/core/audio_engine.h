// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_AUDIO_ENGINE_H
#define PI_AUDIO_ENGINE_H

// platform-neutral synth engine behind audio.h. plain c99 + libm, no libogc,
// so the exact same code runs on the wii and in tools/audio/render.c.
//
// threading model: the aud_* producer calls below are made by ONE thread (the
// game's main thread). they only push into a lock-free spsc ring and never
// block. aud_render() is called by ONE consumer thread (the audio thread) and
// drains the ring at the start of every call.

#include <stdint.h>
#include "audio.h"

#define AUD_RATE        48000
#define AUD_BLOCK       64           // control-rate block in frames
#define AUD_MAX_MVOICES 64           // music voices (both players share the pool)
#define AUD_SFX_AUDIBLE 16           // sfx voices allowed to sound at once
#define AUD_MAX_SVOICES 20           // + spare slots so evicted voices can fade instead of cutting
#define AUD_MAX_AVOICES 10           // ambience one-shots and loops (own pool, own gain stage)

// private ambience samples live after the public ids, so sfx_play can never reach them
enum { AMBX_MURMUR = SFX_COUNT, AMBX_CRICKET, AMBX_LAUGH, AMBX_CREAK, AMBX_CLINK, AMBX_KNOCK, AMBX_HALYARD, AMBX_CRACKLE, AUD_SFX_TOTAL };

// ---- pcm samples (mono s16, pre-rendered at init) ----
typedef struct {
    const int16_t* data;   // len frames + 1 guard frame for interpolation
    uint32_t len;          // playable frames
    uint32_t loop_start;   // loop region [loop_start, len) when loop is set
    uint8_t  loop;
    float    rate;         // source sample rate in hz
    float    root;         // fundamental in hz, 0 for unpitched
} AudSample;

// ---- patches (instrument presets) ----
enum {
    P_EPIANO, P_VIBES, P_MARIMBA, P_STEELPAN, P_BELL, P_NYLON, P_GUITAR, P_EGUITAR,
    P_FINGERBASS, P_SLAPBASS, P_SYNTHBASS, P_TUBA, P_BRASS, P_FLUTE, P_LEAD, P_PAD,
    P_STRINGS, P_ORGAN, P_TIMPANI, P_DRUMS,
    P_COUNT
};

#define AUD_MAX_ZONES 6
typedef struct {
    uint8_t nzones;
    const AudSample* zone[AUD_MAX_ZONES];   // ascending
    uint8_t zone_lo[AUD_MAX_ZONES];         // lowest midi note served by each zone
    float atk, dec, sus, rel;  // seconds, seconds (time constant), level, seconds (time constant)
    float ring;                // overall exponential decay time constant at ring_ref hz (0 = sustain)
    float ring_ref, ring_kt;   // ring scales by (ring_ref / f) ^ ring_kt
    float gain;                // loudness calibration
    uint8_t unison;            // 1 or 2 voices per note
    float detune;              // unison spread in cents
    float vib_depth, vib_rate, vib_delay;   // cents, hz, seconds
    float vel_curve;           // gain = (vel/127) ^ vel_curve
    uint8_t hold;              // percussive: note-off is ignored, the voice rings out
    uint8_t maxpoly;           // per-part cap, the oldest voice is faded when exceeded
    float trem_depth, trem_rate;   // amplitude tremolo (vibes motor) or auto-pan (rhodes)
    uint8_t trem_pan;
} AudPatch;

// drum kit: grid codes map to these
enum {
    DR_KICK, DR_SNARE, DR_SIDESTICK, DR_CLAP, DR_HATC, DR_HATO, DR_HATP, DR_RIDE, DR_RIDEBELL,
    DR_CRASH, DR_SHAKER, DR_SHAKER2, DR_CONGA_HI, DR_CONGA_LO, DR_CONGA_SLAP, DR_BONGO_HI,
    DR_BONGO_LO, DR_TOM_HI, DR_TOM_LO, DR_TAMB, DR_COWBELL, DR_CLAVE, DR_SNAP, DR_TRIANGLE,
    DR_BRUSH, DR_COUNT
};
typedef struct {
    const AudSample* s;
    float gain, pan, pitch;
    int8_t choke;              // voices in the same choke group cut each other (-1 none)
    uint8_t half;              // dark drum: mixes on the 24 khz path
} AudDrum;

extern AudPatch g_aud_patch[P_COUNT];
extern AudDrum  g_aud_drum[DR_COUNT];

// ---- songs ----
#define AUD_PPQ       96
#define AUD_MAX_PARTS 12
#define AUD_MAX_LAND  4
#define AUD_COUNT_BPM 120.0f         // two beats to each number of a countdown

typedef struct {
    uint16_t t;        // tick (swing and humanize already applied); songs stay under 170 bars
    uint16_t dur;      // ticks
    uint8_t  part;
    uint8_t  note;     // midi note, or drum id for the drum part
    uint8_t  vel;
    uint8_t  flags;
} AudEvent;

typedef struct {
    uint8_t patch;
    float   vol, pan, rev, dly;
    uint8_t mono;      // legato glide between overlapping notes
    float   glide;     // seconds
    uint8_t layer;     // 0 always on, 1 fades in with music_set_layer, 2 fades out with it
} AudPart;

typedef struct { uint16_t t, tones; } AudChord;   // tones: bit n = pitch class n, the bass included

typedef struct {
    const char* name;
    AudEvent* ev;
    AudChord* chord;              // every chord of the song in order, for the sounds that follow it
    int nchord;
    uint8_t key, major;           // pitch class of the tonic, and of the major key around it
    uint32_t nev, loop_ev;
    uint32_t loop_t0, loop_t1;    // loop region in ticks; intro is [0, loop_t0)
    // the count-in and the ending, past the loop on ticks of their own
    uint32_t count_ev, count_end, count_t1, end_ev, end_end;
    int nland;                    // sections of the loop a count-in may land on
    struct { uint32_t t, ev; } land[AUD_MAX_LAND];
    float bpm, gain, delay_beats, rev_size;
    uint8_t reenter;              // later plays start at the loop point (menus coming back from a match)
    BeatMap map;                  // lead-line chart masks (map.lead is NULL when the song has none)
    int nparts;
    AudPart part[AUD_MAX_PARTS];
} AudSong;

// ---- sfx table ----
#define AUD_SFX_VARS 3
// how a pitched sound finds its place in the song that is playing: its root goes to the nearest of
// KEY the tonic or fifth, TONIC, FIFTH, or MAJOR the tonic of the major key; SCALE takes the 1, 4 or 5
// of that key, and CHORD any shift, whichever sits best on the chord of the moment
enum { TUNE_NONE, TUNE_KEY, TUNE_TONIC, TUNE_FIFTH, TUNE_MAJOR, TUNE_SCALE, TUNE_CHORD };
typedef struct {
    AudSample s;                    // variant 0
    AudSample var[AUD_SFX_VARS];    // round-robin variants (var[0] == s)
    uint8_t nvar, last_var;
    float vary;        // random pitch spread per play (+-fraction)
    float gain;        // playback gain at vol 1
    float rev;         // reverb send
    float duck;        // music duck depth 0..1 while it plays
    uint8_t max_inst;  // concurrent instances kept per id
    uint8_t tune, root;   // TUNE_*, the pitch class it is built on
    uint16_t notes;       // the pitch classes in it at pitch 1
} AudSfx;

// ---- platform hooks: memory comes from the platform layer (audio.c on the wii,
// tools/audio/render.c natively). only aud_init allocates; nothing allocates while mixing.
void* aud_platform_alloc(uint32_t bytes);   // 32-byte aligned, zero-filled not required
uint32_t aud_platform_now_us(void);          // a monotonic microsecond clock; 0 where there is none (offline renders)
void aud_platform_free(void* p);

// ---- internal cross-file api (engine only) ----
void* aud_alloc(uint32_t bytes);
uint32_t aud_alloc_total(void);
void aud_synth_init(float* scratch, int scratch_len);   // instruments + drums
void aud_sfx_build(int id, float* scratch, int scratch_len);   // renders one id and publishes it
const AudSfx* aud_sfx_get(int id);
void aud_songs_init(void);
const AudSong* aud_song_get(int id);
AudSample aud_make_sample(const float* src, int n, float rate, float root, int loop_start, int do_loop, float* peak_out);

// ---- public engine api (wrapped by audio.c / tools/audio/render.c) ----
void aud_init(void);                                 // heavy: pre-renders everything (begin + work)
// split init: begin is cheap and turns the engine on (silent); work pre-renders everything and
// may run on another thread while the engine renders, publishing each sound as it lands
// (splash sounds first, then music, then the rest). music commands wait until songs exist
void aud_init_begin(void);
void aud_init_work(void);
int  aud_sfx_ready(int id);
void aud_render(int16_t* out, int frames);           // consumer thread only
int  aud_sfx_play(int id, float vol, float pitch, float pan);
void aud_sfx_stop(int handle);
int  aud_sfx_loop(int id, float vol, float pitch);
void aud_sfx_loop_set(int handle, float vol, float pitch, float pan);
void aud_music_play(int id);
void aud_music_stop(float fade_seconds);
void aud_music_set_tempo(float scale);
void aud_music_pause(int held);
void aud_music_count_in(float lead);
void aud_music_finish(void);
void aud_music_rush(int on);
void aud_music_set_layer(float intensity);
const BeatMap* aud_music_beatmap(int id);
int  aud_music_current(void);
void aud_set_volume(float music, float sfx);
void aud_ambience(int id, int night);
void aud_ambience_volume(float v);
int  aud_sfx_footstep(int surface, float speed, float pan);
void aud_frame(void);                                // once per game frame, producer thread
// music clock and meter: written by the consumer, read lock-free by the producer
uint32_t aud_frames_rendered(void);                  // engine frames rendered so far (wraps)
float aud_music_beats_at(uint32_t frame);            // current track's beat at a recent engine frame
float aud_music_bpm(void);
float aud_level(void);                               // final mix rms over the last 100 ms, 0..1

// ---- ambience director (audio_amb.c), consumer thread only ----
void  aud_amb_reset(void);
void  aud_amb_set(int id, int night);                // starts the crossfade
// renders the synthesized beds into the 24 khz buses and schedules one-shots
void  aud_amb_block(int32_t* l24, int32_t* r24, int32_t* rv24, float gain);
float aud_amb_slot_gain(int slot);
int   aud_amb_beds_active(void);
// provided by audio_mix.c: start an ambience one-shot (or a loop when loop != 0)
void  aud_amb_spawn(int sample_id, float gain, float pitch, float pan, int slot, int loop);
void  aud_amb_kill_slot(int slot);

typedef struct {
    uint32_t mem_total, mem_samples, mem_sfx, mem_songs, mem_fx;
    uint32_t frames_rendered;
    uint32_t cmd_dropped;
    int music_voices, sfx_voices, peak_music_voices, peak_sfx_voices;
    float limiter_min_gain;    // lowest limiter gain since last reset
    uint32_t nan_blocks;       // blocks where a non-finite value reached the master (healed)
    int amb_voices, amb_beds;  // ambience one-shot/loop voices and synthesized bed layers
} AudStats;
const AudStats* aud_stats(void);
void aud_stats_reset_peaks(void);

// tool-only helpers
int aud_song_info(int id, double* intro_sec, double* loop_sec);
void aud_debug_solo_part(int part);                  // -1 = all parts
void aud_debug_reset(void);
int aud_debug_live_voices(int* sfx_id, int* loop, int* stage);
void aud_sfx_reset_round_robin(void);
extern void (*g_aud_prof)(const char* stage);   // tools: called after each init stage
void aud_debug_play_note(int patch, int note, int vel, float dur_sec);

#endif
