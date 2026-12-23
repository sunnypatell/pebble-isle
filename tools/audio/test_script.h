// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// deterministic audio test timeline shared by render.c (native) and wii_test.c (dol).
// script_step(n) is called right before the n-th 1024-frame buffer is rendered, on the
// rendering thread, so both builds issue identical commands at identical sample positions.
#ifndef PI_AUDIO_TEST_SCRIPT_H
#define PI_AUDIO_TEST_SCRIPT_H

#include "../../src/core/audio_engine.h"

#define TS_BUF 1024

// phases 1..MUS_COUNT are the songs, one 6 s window each
enum { PH_NONE, PH_SFX = 1 + MUS_COUNT, PH_LOOP, PH_AMB, PH_BUSY, PH_END, PH_COUNT };
#define TS_SONG_SEC 6.0f

static const char* const k_mus_names[MUS_COUNT] = {"title", "menu", "paint", "bumper", "toss", "glide", "results", "finale",
                                                   "spot", "skiff", "puck",
                                                   "beat1", "beat2", "beat3", "bocce", "rapids", "reel"};
static inline const char* phase_name(int p) {
    static const char* const tail[] = {"sfx", "loop", "ambience", "busy", "end"};
    return p == PH_NONE ? "none" : p < PH_SFX ? k_mus_names[p - 1] : tail[p - PH_SFX];
}
static const char* const k_sfx_names[SFX_COUNT] = {
    "ui_move", "ui_select", "ui_back", "ui_error", "ui_toggle",
    "count_beep", "count_go", "whistle", "tick", "timeup", "fanfare", "sparkle", "cheer", "aww",
    "pop", "splat", "throw", "hit", "boing", "splash", "dash", "bump", "coin", "combo", "ring",
    "boost", "fall", "step", "jump", "land", "break", "wind",
    "voice_yay", "voice_oof", "voice_huh", "voice_hmm",
    "ui_whoosh", "ui_slide", "ui_carousel", "ui_type", "ui_toast", "ui_confirm",
    "foot_sand", "foot_wood", "foot_stone", "foot_grass", "foot_water",
    "gull", "wave_lap", "foghorn", "bell", "splash_small", "rustle",
    "cannon", "skip", "splinter", "hull_scrape", "stone_clank", "mine_blast", "arm_beep", "motor_loop",
    "sting", "clack", "rail_ting", "goal_horn", "thunk", "plant", "lunge", "gasp", "applause", "drum_centre", "drum_rim", "clap", "paddle", "raft_rock", "gate_chime", "cast_whoosh", "line_zip",
                                                   "reel_click", "strike_splash", "fish_flop", "plop", "rod_creak", "line_snap", "sand_thud", "sand_roll", "tape", "note"};
static const char* const k_amb_names[AMB_COUNT] = {"beach", "plaza", "pier", "bay", "hilltop", "sky", "menu", "harbor", "bonfire", "river"};

static uint32_t ts_sfx_at[SFX_COUNT];   // buffer index each sfx fires in the sfx phase
static uint32_t ts_loop_at, ts_loop_end, ts_amb_at, ts_amb_end, ts_busy_at, ts_busy_end, ts_end_at;
static int ts_phase;
static int ts_loop_handle = -1;
static uint32_t ts_rng = 0x1badf00du;

static inline uint32_t ts_buf(float sec) { return (uint32_t)(sec * (float)AUD_RATE / TS_BUF + 0.5f); }
static inline float ts_r01(void) {
    uint32_t x = ts_rng; x ^= x << 13; x ^= x >> 17; x ^= x << 5; ts_rng = x;
    return (float)(x >> 8) / 16777216.0f;
}

static void script_init(void) {
    float t = TS_SONG_SEC * MUS_COUNT + 2.0f;
    for (int i = 0; i < SFX_COUNT; i++) {
        if (i == SFX_WIND) continue;
        const AudSfx* fx = aud_sfx_get(i);
        ts_sfx_at[i] = ts_buf(t);
        t += (float)fx->s.len / fx->s.rate + 0.45f;
    }
    ts_loop_at = ts_buf(t);
    ts_loop_end = ts_buf(t + 4.0f);
    // ambience tour: every location by day for 4 s, three by night, footsteps on each surface
    ts_amb_at = ts_buf(t + 4.6f);
    ts_amb_end = ts_buf(t + 4.6f + 4.0f * 13);
    float tb = t + 4.6f + 4.0f * 11 + 0.6f;
    ts_busy_at = ts_buf(tb);
    ts_busy_end = ts_buf(tb + 6.0f);
    ts_end_at = ts_buf(tb + 8.5f);
    ts_phase = PH_NONE;
    ts_rng = 0x1badf00du;
}

// returns 0 once the script is over
static int script_step(uint32_t n) {
    for (int i = 0; i < MUS_COUNT; i++)
        if (n == ts_buf(TS_SONG_SEC * i)) { aud_music_play(i); ts_phase = 1 + i; }
    if (n == ts_buf(15.0f)) aud_music_set_tempo(1.15f);
    if (n == ts_buf(18.0f)) aud_music_set_tempo(1.0f);
    // each song's intensity stem comes in halfway through its window
    for (int i = 0; i < MUS_COUNT; i++)
        if (n == ts_buf(TS_SONG_SEC * i + 3.0f)) aud_music_set_layer(1.0f);
    if (n == ts_buf(TS_SONG_SEC * MUS_COUNT)) aud_music_stop(0.5f);
    for (int i = 0; i < SFX_COUNT; i++) {
        if (i == SFX_WIND || n != ts_sfx_at[i]) continue;
        ts_phase = PH_SFX;
        // voices get a character pitch so the per-pebble path is exercised
        float pitch = i >= SFX_VOICE_YAY ? 1.12f : 1.0f;
        aud_sfx_play(i, 1.0f, pitch, 0.0f);
    }
    if (n == ts_loop_at) { ts_phase = PH_LOOP; ts_loop_handle = aud_sfx_loop(SFX_WIND, 0.2f, 0.8f); }
    if (n > ts_loop_at && n < ts_loop_end) {
        float u = (float)(n - ts_loop_at) / (float)(ts_loop_end - ts_loop_at);
        aud_sfx_loop_set(ts_loop_handle, 0.2f + 0.8f * u, 0.8f + 0.6f * u, -1.0f + 2.0f * u);
    }
    if (n == ts_loop_end) aud_sfx_stop(ts_loop_handle);
    if (n >= ts_amb_at && n < ts_amb_end) {
        static const int tour[13][2] = {{AMB_BEACH, 0}, {AMB_PLAZA, 0}, {AMB_PIER, 0}, {AMB_BAY, 0}, {AMB_HILLTOP, 0},
                                        {AMB_SKY, 0}, {AMB_MENU, 0}, {AMB_HARBOR, 0}, {AMB_BEACH, 1}, {AMB_PLAZA, 1},
                                        {AMB_HARBOR, 1}, {AMB_BONFIRE, 1}, {AMB_RIVER, 0}};
        uint32_t k = n - ts_amb_at, per = ts_buf(4.0f);
        if (k % per == 0) { ts_phase = PH_AMB; aud_ambience(tour[k / per][0], tour[k / per][1]); }
        // a walk: a footstep every ~0.35 s cycling the surfaces
        if (k % 16 == 8) aud_sfx_footstep((int)((k / 16) % 5), 0.3f + 0.7f * ts_r01(), ts_r01() * 0.6f - 0.3f);
    }
    if (n == ts_amb_end) aud_ambience(AMB_BEACH, 0);
    if (n == ts_busy_at) { ts_phase = PH_BUSY; aud_music_play(MUS_PAINT); aud_music_set_layer(1.0f); aud_music_rush(1); }
    if (n > ts_busy_at && n < ts_busy_end && (n % 3) == 0) {
        // a busy 4-player moment: two random one-shots every 64 ms
        for (int k = 0; k < 2; k++) {
            int id = (int)(ts_r01() * (SFX_COUNT - 1));
            if (id == SFX_WIND) id = SFX_SPLAT;
            aud_sfx_play(id, 0.6f + 0.4f * ts_r01(), 0.8f + 0.45f * ts_r01(), ts_r01() * 2.0f - 1.0f);
        }
    }
    if (n == ts_busy_end) { aud_music_stop(1.0f); aud_ambience(AMB_NONE, 0); }
    if (n >= ts_end_at) { ts_phase = PH_END; return 0; }
    return 1;
}

// ------------------------------------------------------------------ api abuse (robustness gate)
// the includer maps these to the public audio.h api (dol) or the engine api (native).
#ifndef ST_SFX_PLAY
#define ST_SFX_PLAY(id, v, p, pn) aud_sfx_play((id), (v), (p), (pn))
#define ST_SFX_STOP(h) aud_sfx_stop(h)
#define ST_SFX_LOOP(id, v, p) aud_sfx_loop((id), (v), (p))
#define ST_SFX_LOOP_SET(h, v, p, pn) aud_sfx_loop_set((h), (v), (p), (pn))
#define ST_MUSIC_PLAY(id) aud_music_play(id)
#define ST_MUSIC_STOP(f) aud_music_stop(f)
#define ST_TEMPO(s) aud_music_set_tempo(s)
#define ST_LAYER(v) aud_music_set_layer(v)
#define ST_RUSH(on) aud_music_rush(on)
#define ST_COUNT_IN(s) aud_music_count_in(s)
#define ST_FINISH() aud_music_finish()
#define ST_VOLUME(m, s) aud_set_volume((m), (s))
#define ST_AMB(id, night) aud_ambience((id), (night))
#define ST_AMB_VOL(v) aud_ambience_volume(v)
#define ST_FOOT(s, sp, pn) aud_sfx_footstep((s), (sp), (pn))
#endif

typedef struct {
    uint32_t plays, refused, loops_started, loop_sets, stops, music_calls;
    int live[64];
    int nlive;
} StressStats;

static uint32_t st_rng = 0x5eed1234u;
static inline uint32_t st_u(void) { uint32_t x = st_rng; x ^= x << 13; x ^= x >> 17; x ^= x << 5; st_rng = x; return x; }
static inline float st_bits(uint32_t u) { union { uint32_t u; float f; } v; v.u = u; return v.f; }

// a hostile float: mostly sane, often extreme, sometimes nan/inf (built from bits so
// -ffast-math can't fold them away)
static float st_val(float lo, float hi) {
    switch (st_u() % 12) {
        case 0: return 0.0f;
        case 1: return -1.0f;
        case 2: return 1e30f;
        case 3: return -1e30f;
        case 4: return st_bits(0x7fc00000u);   // nan
        case 5: return st_bits(0x7f800000u);   // +inf
        case 6: return st_bits(0xff800000u);   // -inf
        case 7: return 1e-30f;
        default: return lo + (hi - lo) * (float)(st_u() >> 8) / 16777216.0f;
    }
}

// one "game frame" of abuse
static void stress_step(uint32_t f, StressStats* s) {
    for (int k = 0; k < 8; k++) {
        int id = (int)(st_u() % (SFX_COUNT + 6)) - 3;
        int h = ST_SFX_PLAY((SfxId)id, st_val(0.0f, 1.2f), st_val(0.5f, 2.0f), st_val(-1.5f, 1.5f));
        s->plays++;
        if (h < 0) s->refused++;
    }
    if (f % 3 == 0) { ST_MUSIC_PLAY((MusicId)((int)(st_u() % (MUS_COUNT + 4)) - 2)); s->music_calls++; }
    if (f % 7 == 0) { ST_MUSIC_STOP(st_val(0.0f, 3.0f)); s->music_calls++; }
    if (f % 5 == 0) ST_TEMPO(st_val(0.5f, 2.0f));
    if (f % 6 == 0) ST_LAYER(st_val(0.0f, 1.0f));
    if (f % 10 == 0) ST_RUSH(st_u() & 1);
    if (f % 17 == 0) ST_COUNT_IN(st_val(0.0f, 3.0f));
    if (f % 23 == 0) ST_FINISH();
    if (f % 11 == 0) ST_VOLUME(st_val(0.0f, 1.0f), st_val(0.0f, 1.0f));
    if (s->nlive < 12) {
        int id = (int)(st_u() % (SFX_COUNT + 2)) - 1;
        int h = ST_SFX_LOOP((SfxId)id, st_val(0.0f, 1.0f), st_val(0.5f, 2.0f));
        if (h > 0 && s->nlive < 64) s->live[s->nlive++] = h;
        s->loops_started++;
    }
    for (int k = 0; k < 4 && s->nlive; k++) {
        ST_SFX_LOOP_SET(s->live[st_u() % (uint32_t)s->nlive], st_val(0.0f, 1.0f), st_val(0.5f, 2.0f), st_val(-1.0f, 1.0f));
        s->loop_sets++;
    }
    if ((f & 1) && s->nlive) {
        int i = (int)(st_u() % (uint32_t)s->nlive);
        ST_SFX_STOP(s->live[i]);
        s->live[i] = s->live[--s->nlive];
        s->stops++;
    }
    // ambience switch storms (including invalid ids and night flips) and hostile footsteps
    if (f % 4 == 0) ST_AMB((AmbienceId)((int)(st_u() % (AMB_COUNT + 3)) - 2), (int)(st_u() & 1));
    if (f % 9 == 0) ST_AMB_VOL(st_val(0.0f, 1.0f));
    for (int k = 0; k < 3; k++) ST_FOOT((Surface)((int)(st_u() % 8) - 1), st_val(0.0f, 1.0f), st_val(-1.0f, 1.0f));
    // stale and invalid handles must be harmless
    if (f % 13 == 0) { ST_SFX_STOP(-1); ST_SFX_STOP(0); ST_SFX_STOP(0x7fffffff); ST_SFX_LOOP_SET(-5, 1, 1, 0); }
}

static void stress_finish(StressStats* s) {
    while (s->nlive) ST_SFX_STOP(s->live[--s->nlive]);
    ST_MUSIC_STOP(0.0f);
    ST_TEMPO(1.0f);
    ST_VOLUME(1.0f, 1.0f);
    ST_AMB(AMB_NONE, 0);
    ST_AMB_VOL(1.0f);
}

#endif
