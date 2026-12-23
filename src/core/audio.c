// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// wii backend for audio.h. the platform-neutral engine (audio_engine.h) renders one
// stereo 48 khz stream on a dedicated lwp thread; asnd plays it on voice 0.
//
// voice 0 loops a 4-tick ring forever (ASND_SetInfiniteVoice), so the dsp never runs out
// of queued audio at a buffer edge. asnd's double-buffer handoff can drop a sample at
// every tick-aligned switch when the second slot isn't filled in time; a looping voice
// never takes that path. the global asnd tick callback (audio interrupt, every 1024
// frames) only counts the tick and posts a semaphore: no floats, no allocation and no
// asnd calls in interrupt context. the render thread keeps the ring two ticks ahead of
// the dsp. the main thread never waits on audio: every api call is a push into the
// engine's lock-free command ring, so uncapped test runs can't deadlock.
//
// init: audio_init_step starts asnd and the render thread at once (silent), then pre-renders
// the sounds on a lowest-priority worker that only runs while the caller sleeps inside the
// step (or waits for vsync), so a boot splash keeps its frame rate. sounds become playable
// as they land: the splash sparkle and ui clicks first, then the music, then the rest.
#include <gccore.h>
#include <asndlib.h>
#include <ogc/lwp.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/semaphore.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "audio.h"
#include "common.h"
#include "test.h"
#include "mem.h"
#include "audio_backend.h"
#include "audio_engine.h"

#define TICK_FRAMES 1024            // one asnd tick (21.3 ms)
#define TICK_BYTES  (TICK_FRAMES * 4)
#define RING_TICKS  4
#define AUDIO_PRIO  100             // above the game loop so a heavy frame can't starve audio
#define WORKER_PRIO 1               // below everything: it only fills time the game gives up
#define WORKER_STACK (64 * 1024)
#define STEP_US     7000            // time handed to the worker per audio_init_step

static s16 s_ring[RING_TICKS * TICK_FRAMES * 2] ATTRIBUTE_ALIGN(32);
static u8 s_stack[32 * 1024] ATTRIBUTE_ALIGN(32);
static volatile u32 s_ticks;        // ticks the dsp has started on the ring (interrupt-owned)
static volatile u64 s_tick_at;      // timebase when the last tick began (interrupt-owned)
static u32 s_region_frame[8];       // engine frame at the start of each rendered region
static u32 s_rendered;              // ring regions rendered so far (thread-owned)
static volatile int s_running;
static int s_inited;
static sem_t s_sem = LWP_SEM_NULL;
static lwp_t s_thread = LWP_THREAD_NULL;
static AudioBackendStats s_st;
static void (*volatile s_hook)(uint32_t n, uint64_t last);

static void tick_cb(void) {
    s_tick_at = gettime();
    s_ticks++;
    s_st.callbacks++;
    LWP_SemPost(s_sem);
}

static void render_region(u32 n) {
    s16* b = s_ring + (n % RING_TICKS) * TICK_FRAMES * 2;
    if (s_hook) s_hook(s_st.buffers_rendered + 1, s_st.render_ticks_last);
    s_region_frame[n & 7] = aud_frames_rendered();
    u64 t0 = gettime();
    aud_render(b, TICK_FRAMES);
    u64 dt = gettime() - t0;
    s_st.render_ticks_last = dt;
    s_st.render_ticks_total += dt;
    if (dt > s_st.render_ticks_max) s_st.render_ticks_max = dt;
    DCFlushRange(b, TICK_BYTES);
    s_st.buffers_rendered++;
}

static void* audio_thread(void* arg) {
    (void)arg;
    while (s_running) {
        // during tick t the dsp mixes region t-1 and, on its last advance, already loads the
        // first sample of region t (the ucode outputs a held sample, then fetches the next).
        // so region t must exist before this tick and we render region t+1 now.
        u32 t = s_ticks;
        if (s_rendered <= t) {
            s_st.underruns += t + 1 - s_rendered;
            s_rendered = t + 1;
        }
        while (s_running && s_rendered <= t + 1) render_region(s_rendered++);
        LWP_SemWait(s_sem);
    }
    return NULL;
}

static lwp_t s_worker = LWP_THREAD_NULL;
static void* s_worker_stack;
static volatile int s_work_done;
static int s_started, s_done;
static u64 s_init_t0;

static void* init_worker(void* arg) {
    (void)arg;
    aud_init_work();
    s_work_done = 1;
    return NULL;
}

static void audio_shutdown(void) {
    if (!s_inited) return;
    s_running = 0;
    ASND_SetCallback(NULL);
    LWP_SemPost(s_sem);
    ASND_StopVoice(0);
    ASND_Pause(1);
    ASND_End();
    s_inited = 0;
}

static void backend_start(void) {
    ASND_Init();     // starts paused: no ticks until ASND_Pause(0)
    LWP_SemInit(&s_sem, 0, 64);
    s_running = 1;
    // regions 0 and 1 are silence; the thread renders region 2 during the first tick
    memset(s_ring, 0, sizeof s_ring);
    DCFlushRange(s_ring, sizeof s_ring);
    s_ticks = 0;
    s_rendered = 2;
    ASND_SetInfiniteVoice(0, VOICE_STEREO_16BIT, 48000, 0, s_ring, sizeof s_ring, MAX_VOLUME, MAX_VOLUME);
    ASND_SetCallback(tick_cb);
    // bit 7 keeps lwpcompat from turning on global timeslicing just for us
    s_st.thread_prio = AUDIO_PRIO;
    LWP_CreateThread(&s_thread, audio_thread, NULL, s_stack, sizeof s_stack, 0x80 | AUDIO_PRIO);
    ASND_Pause(0);
    atexit(audio_shutdown);
    s_inited = 1;
}

bool audio_init_step(void) {
    if (s_done) return true;
    if (!s_started) {
        s_started = 1;
        s_init_t0 = gettime();
        aud_init_begin();
        backend_start();
        s_worker_stack = pi_alloc(WORKER_STACK, 32, "audio init stack");
        LWP_CreateThread(&s_worker, init_worker, NULL, s_worker_stack, WORKER_STACK, 0x80 | WORKER_PRIO);
    }
    if (!s_work_done) usleep(STEP_US);
    if (!s_work_done) return false;
    // the kernel saves a dead thread's float registers at the next float: before join frees it
    __asm__ volatile("fmr 0,0");
    LWP_JoinThread(s_worker, NULL);
    pi_free(s_worker_stack);
    s_worker_stack = NULL;
    s_st.init_ticks = gettime() - s_init_t0;
    s_done = 1;
    return true;
}

void audio_init(void) {
    while (!audio_init_step()) {}
}

// engine memory (only during audio_init: instrument/sfx banks, songs, a temporary scratch)
void* aud_platform_alloc(uint32_t bytes) { return pi_alloc(bytes, 32, "audio"); }
uint32_t aud_platform_now_us(void) { uint32_t t = (uint32_t)ticks_to_microsecs(gettime()); return t ? t : 1; }
void aud_platform_free(void* p) { pi_free(p); }

void audio_update(void) { aud_frame(); }

int sfx_play(SfxId id, float vol, float pitch, float pan) { return aud_sfx_play((int)id, vol, pitch, pan); }

// the loops that are running, as their games last set them
static struct { int h; float vol, pitch, pan; } s_loop[12];
static bool s_loops_held;

void sfx_stop(int handle) {
    for (int i = 0; i < ARRAY_LEN(s_loop); i++)
        if (s_loop[i].h == handle) s_loop[i].h = 0;
    aud_sfx_stop(handle);
}

int sfx_loop(SfxId id, float vol, float pitch) {
    int h = aud_sfx_loop((int)id, s_loops_held ? 0 : vol, pitch);
    for (int i = 0; i < ARRAY_LEN(s_loop) && h > 0; i++) {
        if (s_loop[i].h) continue;
        s_loop[i].h = h;
        s_loop[i].vol = vol;
        s_loop[i].pitch = pitch;
        s_loop[i].pan = 0;
        break;
    }
    return h;
}

void sfx_loop_set(int handle, float vol, float pitch, float pan) {
    for (int i = 0; i < ARRAY_LEN(s_loop); i++)
        if (s_loop[i].h == handle) { s_loop[i].vol = vol; s_loop[i].pitch = pitch; s_loop[i].pan = pan; }
    aud_sfx_loop_set(handle, s_loops_held ? 0 : vol, pitch, pan);
}

void sfx_loops_hold(bool held) {
    s_loops_held = held;
    for (int i = 0; i < ARRAY_LEN(s_loop); i++)
        if (s_loop[i].h) aud_sfx_loop_set(s_loop[i].h, held ? 0 : s_loop[i].vol, s_loop[i].pitch, s_loop[i].pan);
}

static bool s_counting;

void music_play(MusicId id) {
    // a new track starts at its own tempo, whatever the last match's final seconds did
    if (id != music_current()) { aud_music_set_tempo(1.0f); s_counting = false; }
    aud_music_play((int)id);
}
void music_stop(float fade_seconds) { aud_music_stop(fade_seconds); }
void music_set_tempo(float scale) { aud_music_set_tempo(scale); }
void music_set_layer(float intensity) { aud_music_set_layer(intensity); }
void music_pause(bool held) { aud_music_pause(held); }

void music_count_in(float lead) { s_counting = lead > 0; aud_music_count_in(lead); }
bool music_counting_in(void) { return s_counting; }
void music_finish(void) { aud_music_finish(); }
void music_rush(bool on) { aud_music_rush(on); }
MusicId music_current(void) { return (MusicId)aud_music_current(); }
void audio_set_volume(float music, float sfx) {
    // footage: game sounds without the score, for a trailer's own soundtrack (music_mute=1)
    if (test_active() && test_get_int("music_mute", 0)) music = 0;
    aud_set_volume(music, sfx);
}

void audio_backend_stats(AudioBackendStats* out) { *out = s_st; }
void audio_backend_set_hook(void (*hook)(uint32_t n, uint64_t last)) { s_hook = hook; }

// engine frame at the speaker: during tick t the dsp mixes region t-1 into the buffer the
// audio interface plays next, so what is heard now is region t-2 plus the time since the tick
static u32 audible_frame(void) {
    u32 t, f;
    u64 at;
    do {
        t = s_ticks;
        at = s_tick_at;
        f = s_region_frame[(t - 2) & 7];
    } while (t != s_ticks);
    if (t < 4) return 0;   // regions 0 and 1 are the silent primer
    u64 us = ticks_to_microsecs(gettime() - at);
    return f + (us >= 21333 ? TICK_FRAMES - 1 : (u32)(us * 48 / 1000));
}

float music_beats(void) { return aud_music_beats_at(audible_frame()); }
float music_bpm(void) { return aud_music_bpm(); }
const BeatMap* music_beatmap(MusicId id) { return aud_music_beatmap((int)id); }
float audio_level(void) { return aud_level(); }

void audio_ambience(AmbienceId id, bool night) { aud_ambience((int)id, night ? 1 : 0); }

static float s_amb_vol = 1, s_amb_duck = 1;
void audio_ambience_volume(float v) { s_amb_vol = v; aud_ambience_volume(s_amb_vol * s_amb_duck); }
void audio_ambience_duck(float k) { s_amb_duck = k; aud_ambience_volume(s_amb_vol * s_amb_duck); }

void sfx_footstep(Surface surf, float speed, float pan) { aud_sfx_footstep((int)surf, speed, pan); }
