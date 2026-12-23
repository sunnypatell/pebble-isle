// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// ambience director: each location is a few synthesized noise beds (surf that actually
// breaks, wind that gusts, water that sloshes) plus sampled one-shots on natural, random
// timing (gulls, laughter, cafe clinks, rigging, crickets at night, a distant foghorn).
// beds are generated live in fixed point on the 24 khz bus: no memory, never a loop seam,
// never the same twice. two slots crossfade when the location changes.
#include "audio_engine.h"
#include "audio_dsp.h"
#include <string.h>

#define NSLOT  2
#define NLAYER 4
#define NEV    8
#define BLKS   ((float)AUD_BLOCK / (float)AUD_RATE)
#define HN     (AUD_BLOCK / 2)                       // bed samples per block (24 khz)
#define XFADE  2.0f                                  // seconds

enum { L_NONE, L_SURF_NEAR, L_SURF_FAR, L_WIND, L_WATER, L_SWELL, L_FOUNTAIN, L_SKY, L_ENGINE, L_FIRE, L_WHITEWATER, L_RUMBLE };

typedef struct { uint8_t kind; float level, width; } LayerDef;
typedef struct {
    uint16_t sfx;
    float mean, spread;          // seconds between events (uniform mean +- spread)
    float gmin, gmax;            // event gain
    float pmin, pmax;            // pitch
    float panw;                  // pan spread (0 centre .. 1 anywhere)
    uint8_t burst;               // extra repeats in quick succession (cricket chirps, gull calls)
} EventDef;
typedef struct {
    LayerDef layer[NLAYER];
    EventDef ev[NEV];
    float murmur;                // level of the town babble loop (0 = none)
} AmbDef;

typedef struct {
    uint8_t kind;
    float level, width;
    float amp, lo, hi;           // smoothed control values
    float t, st_t, st_len, inten;
    int stage;
    float g_s, g_t, g_timer;     // smoothed random walk (gusts, swell)
    uint32_t nl, nr;
    int32_t al, bl, ar, br;      // one-pole states: a = lowpass at hi, b = lowpass at lo
    int32_t gain;                // q14, value at the start of the next block
} Layer;

typedef struct {
    int id, night, active;
    float gain, target, step;
    Layer layer[NLAYER];
    float next[NEV];
    int burst_left[NEV];
    float burst_t[NEV];
    const AmbDef* def;
    int mur_pend;                // the babble loop starts once its sample exists
} Slot;

static Slot s_slot[NSLOT];
static uint32_t s_rng = 0x6a09e667u;

static inline uint32_t rr(void) { uint32_t x = s_rng; x ^= x << 13; x ^= x >> 17; x ^= x << 5; s_rng = x; return x; }
static inline float r01(void) { return (float)(rr() >> 8) * (1.0f / 16777216.0f); }
static inline float rrange(float a, float b) { return a + (b - a) * r01(); }

// ---------------------------------------------------------------- locations

#define EV(sfx, mean, spread, g0, g1, p0, p1, panw, burst) {sfx, mean, spread, g0, g1, p0, p1, panw, burst}

static const AmbDef k_amb[AMB_COUNT][2] = {
    [AMB_BEACH] = {
        {{{L_SURF_NEAR, 1.0f, 0.6f}, {L_SURF_FAR, 0.45f, 0.9f}, {L_WIND, 0.22f, 0.8f}},
         {EV(SFX_GULL, 9, 5, 0.25f, 0.55f, 0.9f, 1.12f, 0.9f, 1), EV(SFX_RUSTLE, 6, 3, 0.25f, 0.5f, 0.85f, 1.1f, 0.8f, 0),
          EV(AMBX_LAUGH, 28, 12, 0.12f, 0.22f, 0.9f, 1.15f, 0.8f, 0)}, 0},
        {{{L_SURF_NEAR, 0.8f, 0.6f}, {L_SURF_FAR, 0.45f, 0.9f}, {L_WIND, 0.14f, 0.8f}},
         {EV(AMBX_CRICKET, 0.55f, 0.45f, 0.12f, 0.3f, 0.92f, 1.08f, 1.0f, 2), EV(SFX_FOGHORN, 60, 25, 0.35f, 0.5f, 0.95f, 1.0f, 0.6f, 0),
          EV(SFX_RUSTLE, 11, 5, 0.18f, 0.3f, 0.85f, 1.05f, 0.8f, 0)}, 0},
    },
    [AMB_PLAZA] = {
        {{{L_FOUNTAIN, 0.42f, 0.35f}, {L_SURF_FAR, 0.2f, 0.9f}, {L_WIND, 0.1f, 0.8f}},
         {EV(AMBX_CLINK, 4, 3, 0.2f, 0.45f, 0.9f, 1.15f, 0.9f, 0), EV(AMBX_LAUGH, 9, 5, 0.18f, 0.38f, 0.85f, 1.2f, 0.9f, 0),
          EV(SFX_GULL, 22, 10, 0.15f, 0.3f, 0.95f, 1.1f, 0.9f, 0), EV(SFX_BELL, 75, 30, 0.2f, 0.3f, 0.75f, 0.8f, 0.5f, 0)}, 0.6f},
        {{{L_FOUNTAIN, 0.45f, 0.35f}, {L_SURF_FAR, 0.25f, 0.9f}},
         {EV(AMBX_CRICKET, 0.8f, 0.6f, 0.1f, 0.25f, 0.92f, 1.08f, 1.0f, 2), EV(AMBX_LAUGH, 20, 9, 0.1f, 0.22f, 0.85f, 1.15f, 0.9f, 0),
          EV(AMBX_CLINK, 11, 6, 0.12f, 0.25f, 0.9f, 1.1f, 0.9f, 0), EV(SFX_BELL, 55, 25, 0.18f, 0.28f, 0.75f, 0.8f, 0.5f, 0)}, 0.3f},
    },
    [AMB_PIER] = {
        {{{L_WATER, 0.9f, 0.7f}, {L_SURF_FAR, 0.35f, 0.9f}, {L_WIND, 0.2f, 0.8f}},
         {EV(SFX_WAVE_LAP, 3, 2, 0.3f, 0.6f, 0.9f, 1.1f, 0.8f, 0), EV(AMBX_CREAK, 6, 4, 0.2f, 0.45f, 0.85f, 1.15f, 0.9f, 0),
          EV(SFX_GULL, 7, 4, 0.25f, 0.5f, 0.9f, 1.12f, 0.9f, 1), EV(AMBX_KNOCK, 9, 5, 0.2f, 0.4f, 0.85f, 1.1f, 0.7f, 1),
          EV(SFX_BELL, 26, 10, 0.12f, 0.22f, 1.25f, 1.35f, 0.7f, 0)}, 0},
        {{{L_WATER, 0.8f, 0.7f}, {L_SURF_FAR, 0.35f, 0.9f}, {L_WIND, 0.12f, 0.8f}},
         {EV(SFX_WAVE_LAP, 4, 2, 0.25f, 0.5f, 0.9f, 1.1f, 0.8f, 0), EV(AMBX_CREAK, 7, 4, 0.2f, 0.4f, 0.85f, 1.1f, 0.9f, 0),
          EV(SFX_FOGHORN, 45, 20, 0.35f, 0.5f, 0.95f, 1.0f, 0.6f, 0), EV(SFX_BELL, 30, 12, 0.12f, 0.2f, 1.25f, 1.35f, 0.7f, 0),
          EV(AMBX_CRICKET, 1.6f, 1.0f, 0.08f, 0.18f, 0.92f, 1.08f, 1.0f, 1)}, 0},
    },
    [AMB_BAY] = {
        {{{L_SWELL, 1.25f, 0.8f}, {L_SURF_FAR, 0.55f, 0.9f}, {L_WIND, 0.2f, 0.8f}},
         {EV(SFX_GULL, 11, 6, 0.2f, 0.42f, 0.9f, 1.1f, 0.9f, 1), EV(SFX_SPLASH_SMALL, 8, 5, 0.2f, 0.4f, 0.85f, 1.15f, 0.9f, 0),
          EV(SFX_WAVE_LAP, 6, 3, 0.15f, 0.3f, 0.85f, 1.05f, 0.8f, 0), EV(SFX_BELL, 35, 15, 0.1f, 0.18f, 1.25f, 1.35f, 0.7f, 0)}, 0},
        {{{L_SWELL, 1.1f, 0.8f}, {L_SURF_FAR, 0.5f, 0.9f}},
         {EV(SFX_FOGHORN, 40, 15, 0.35f, 0.5f, 0.95f, 1.0f, 0.6f, 0), EV(SFX_BELL, 30, 12, 0.1f, 0.18f, 1.25f, 1.35f, 0.7f, 0),
          EV(SFX_SPLASH_SMALL, 12, 6, 0.15f, 0.3f, 0.85f, 1.1f, 0.9f, 0)}, 0},
    },
    [AMB_HILLTOP] = {
        {{{L_WIND, 0.9f, 0.9f}, {L_SURF_FAR, 0.32f, 0.9f}},
         {EV(SFX_RUSTLE, 4, 2.5f, 0.25f, 0.5f, 0.85f, 1.15f, 1.0f, 0), EV(SFX_GULL, 18, 10, 0.1f, 0.22f, 0.9f, 1.1f, 0.9f, 0)}, 0},
        {{{L_WIND, 0.6f, 0.9f}, {L_SURF_FAR, 0.32f, 0.9f}},
         {EV(AMBX_CRICKET, 0.4f, 0.3f, 0.12f, 0.3f, 0.92f, 1.08f, 1.0f, 2), EV(SFX_RUSTLE, 8, 4, 0.15f, 0.3f, 0.85f, 1.1f, 1.0f, 0),
          EV(SFX_FOGHORN, 70, 30, 0.2f, 0.3f, 0.95f, 1.0f, 0.6f, 0)}, 0},
    },
    [AMB_SKY] = {
        {{{L_SKY, 0.36f, 0.9f}, {L_SWELL, 0.3f, 0.6f}},
         {EV(SFX_GULL, 30, 15, 0.08f, 0.16f, 0.9f, 1.1f, 1.0f, 0)}, 0},
        {{{L_SKY, 0.29f, 0.9f}, {L_SWELL, 0.26f, 0.6f}}, {{0}}, 0},
    },
    [AMB_MENU] = {
        {{{L_SURF_FAR, 1.0f, 0.9f}, {L_WIND, 0.36f, 0.8f}},
         {EV(SFX_GULL, 25, 10, 0.1f, 0.2f, 0.9f, 1.1f, 0.9f, 0), EV(SFX_RUSTLE, 14, 6, 0.12f, 0.22f, 0.85f, 1.1f, 0.9f, 0)}, 0},
        {{{L_SURF_FAR, 0.92f, 0.9f}, {L_WIND, 0.24f, 0.8f}},
         {EV(AMBX_CRICKET, 1.0f, 0.7f, 0.08f, 0.18f, 0.92f, 1.08f, 1.0f, 1), EV(SFX_FOGHORN, 80, 30, 0.15f, 0.25f, 0.95f, 1.0f, 0.6f, 0)}, 0},
    },
    [AMB_HARBOR] = {
        {{{L_WATER, 0.75f, 0.7f}, {L_ENGINE, 0.6f, 0.4f}, {L_WIND, 0.16f, 0.8f}, {L_SURF_FAR, 0.2f, 0.9f}},
         {EV(AMBX_HALYARD, 2.8f, 1.6f, 0.15f, 0.35f, 0.95f, 1.06f, 0.9f, 2), EV(AMBX_KNOCK, 7, 4, 0.2f, 0.4f, 0.85f, 1.1f, 0.7f, 1),
          EV(AMBX_CREAK, 8, 4, 0.15f, 0.35f, 0.85f, 1.1f, 0.9f, 0), EV(SFX_GULL, 9, 5, 0.2f, 0.45f, 0.9f, 1.12f, 0.9f, 1),
          EV(SFX_WAVE_LAP, 4, 2, 0.2f, 0.45f, 0.9f, 1.1f, 0.8f, 0), EV(SFX_BELL, 40, 15, 0.1f, 0.18f, 1.25f, 1.35f, 0.7f, 0),
          EV(AMBX_LAUGH, 30, 12, 0.08f, 0.15f, 0.9f, 1.15f, 0.8f, 0)}, 0},
        {{{L_WATER, 0.65f, 0.7f}, {L_ENGINE, 0.3f, 0.4f}, {L_WIND, 0.12f, 0.8f}},
         {EV(AMBX_HALYARD, 3.5f, 2.0f, 0.12f, 0.28f, 0.95f, 1.06f, 0.9f, 2), EV(AMBX_KNOCK, 8, 4, 0.15f, 0.3f, 0.85f, 1.1f, 0.7f, 1),
          EV(AMBX_CREAK, 9, 4, 0.12f, 0.3f, 0.85f, 1.1f, 0.9f, 0), EV(SFX_FOGHORN, 45, 20, 0.35f, 0.5f, 0.95f, 1.0f, 0.6f, 0),
          EV(AMBX_CRICKET, 1.8f, 1.0f, 0.06f, 0.14f, 0.92f, 1.08f, 1.0f, 1), EV(SFX_WAVE_LAP, 5, 2, 0.15f, 0.35f, 0.9f, 1.1f, 0.8f, 0)}, 0},
    },
    [AMB_BONFIRE] = {
        {{{L_FIRE, 0.55f, 0.3f}, {L_SURF_NEAR, 0.5f, 0.7f}, {L_SURF_FAR, 0.4f, 0.9f}, {L_WIND, 0.1f, 0.8f}},
         {EV(AMBX_CRACKLE, 0.32f, 0.26f, 0.12f, 0.42f, 0.85f, 1.15f, 0.25f, 2), EV(AMBX_CRACKLE, 1.7f, 1.2f, 0.3f, 0.6f, 0.7f, 0.95f, 0.2f, 0),
          EV(AMBX_CRICKET, 1.1f, 0.8f, 0.05f, 0.13f, 0.92f, 1.08f, 1.0f, 1), EV(SFX_WAVE_LAP, 7, 3, 0.1f, 0.2f, 0.9f, 1.05f, 0.8f, 0),
          EV(SFX_FOGHORN, 75, 30, 0.18f, 0.26f, 0.95f, 1.0f, 0.6f, 0)}, 0},
        {{{L_FIRE, 0.55f, 0.3f}, {L_SURF_NEAR, 0.5f, 0.7f}, {L_SURF_FAR, 0.4f, 0.9f}, {L_WIND, 0.1f, 0.8f}},
         {EV(AMBX_CRACKLE, 0.32f, 0.26f, 0.12f, 0.42f, 0.85f, 1.15f, 0.25f, 2), EV(AMBX_CRACKLE, 1.7f, 1.2f, 0.3f, 0.6f, 0.7f, 0.95f, 0.2f, 0),
          EV(AMBX_CRICKET, 1.1f, 0.8f, 0.05f, 0.13f, 0.92f, 1.08f, 1.0f, 1), EV(SFX_WAVE_LAP, 7, 3, 0.1f, 0.2f, 0.9f, 1.05f, 0.8f, 0),
          EV(SFX_FOGHORN, 75, 30, 0.18f, 0.26f, 0.95f, 1.0f, 0.6f, 0)}, 0},
    },
    [AMB_RIVER] = {
        {{{L_WHITEWATER, 0.42f, 0.8f}, {L_RUMBLE, 0.4f, 0.5f}, {L_WATER, 0.22f, 0.7f}, {L_WIND, 0.08f, 0.8f}},
         {EV(SFX_SPLASH_SMALL, 2.2f, 1.4f, 0.12f, 0.3f, 1.1f, 1.45f, 0.9f, 1), EV(SFX_WAVE_LAP, 3.5f, 2.0f, 0.15f, 0.32f, 0.8f, 1.0f, 0.8f, 0),
          EV(SFX_RUSTLE, 9, 4, 0.12f, 0.24f, 0.85f, 1.1f, 0.9f, 0), EV(SFX_GULL, 26, 12, 0.06f, 0.12f, 1.05f, 1.2f, 0.9f, 0)}, 0},
        {{{L_WHITEWATER, 0.4f, 0.8f}, {L_RUMBLE, 0.38f, 0.5f}, {L_WATER, 0.22f, 0.7f}},
         {EV(SFX_SPLASH_SMALL, 2.6f, 1.6f, 0.1f, 0.24f, 1.1f, 1.45f, 0.9f, 1), EV(AMBX_CRICKET, 0.9f, 0.6f, 0.06f, 0.16f, 0.92f, 1.08f, 1.0f, 2),
          EV(SFX_WAVE_LAP, 4, 2, 0.12f, 0.26f, 0.8f, 1.0f, 0.8f, 0)}, 0},
    },
};

// ---------------------------------------------------------------- bed behaviours (block rate)

// random walk toward a new random target every few seconds, eased with time constant tau
static float walk(Layer* l, float every, float tau) {
    l->g_timer -= BLKS;
    if (l->g_timer <= 0) { l->g_t = r01(); l->g_timer = every * rrange(0.6f, 1.4f); }
    l->g_s += (l->g_t - l->g_s) * (BLKS / tau);
    return l->g_s;
}

static void behave(Layer* l) {
    float amp = 0, lo = 60, hi = 500;
    if ((l->t += BLKS) >= 1000) l->t -= 1000;   // whole turns of every rate below; an endless sum slows down and stops
    switch (l->kind) {
        case L_SURF_NEAR: {
            // a wave: swell -> crash -> fizzing wash -> calm, with random spacing and strength
            l->st_t += BLKS;
            if (l->st_t >= l->st_len) {
                l->st_t = 0;
                l->stage = (l->stage + 1) & 3;
                static const float lmin[4] = {1.0f, 1.2f, 0.25f, 3.0f}, lmax[4] = {3.5f, 2.0f, 0.4f, 5.0f};
                l->st_len = rrange(lmin[l->stage], lmax[l->stage]);
                if (l->stage == 1) l->inten = rrange(0.6f, 1.0f);
            }
            float u = l->st_t / l->st_len;
            switch (l->stage) {
                case 0: amp = 0.16f; hi = 650; lo = 80; break;
                case 1: amp = 0.16f + 0.4f * u * u * l->inten; hi = 650 + 700 * u; lo = 80; break;
                case 2: amp = l->inten; hi = 4600; lo = 240; break;
                default: {
                    float e = dsp_exp(-l->st_t / 1.5f);
                    amp = 0.16f + (l->inten - 0.16f) * e;
                    hi = 1200 + 3400 * dsp_exp(-l->st_t / 1.1f);
                    lo = 240 + 520 * u;
                }
            }
            break;
        }
        case L_SURF_FAR: { float w = walk(l, 3.0f, 1.8f); amp = 0.45f + 0.35f * w; hi = 380 + 260 * w; lo = 45; break; }
        case L_WIND:     { float w = walk(l, 2.2f, 0.7f); amp = 0.3f + 0.7f * w; hi = 650 + 1900 * w; lo = 170 + 160 * w; break; }
        case L_SKY:      { float w = walk(l, 1.6f, 0.5f); amp = 0.55f + 0.45f * w; hi = 1400 + 2600 * w; lo = 240; break; }
        case L_WATER: {
            float s = 0.5f + 0.3f * dsp_sinp(l->t * 0.37f - (float)(int)(l->t * 0.37f)) + 0.2f * walk(l, 0.9f, 0.25f);
            amp = 0.2f + 0.75f * s * s; hi = 450 + 1000 * s; lo = 85;
            break;
        }
        case L_SWELL: {
            float s = 0.5f + 0.4f * dsp_sinp(l->t * 0.11f - (float)(int)(l->t * 0.11f)) + 0.1f * walk(l, 4.0f, 2.0f);
            amp = 0.3f + 0.7f * s; hi = 240 + 220 * s; lo = 35;
            break;
        }
        case L_FOUNTAIN: { float w = walk(l, 0.07f, 0.03f); amp = 0.62f + 0.3f * w; hi = 7200; lo = 950; break; }
        case L_ENGINE: {
            // a far-off boat engine: a low chug pulsing 7-9 times a second, drifting nearer and further
            float w = walk(l, 9.0f, 4.0f);
            float rate = 7.5f + 1.5f * dsp_sinp(l->t * 0.031f - (float)(int)(l->t * 0.031f));
            l->st_t += BLKS * rate;
            l->st_t -= (float)(int)l->st_t;
            float p = dsp_sinp(l->st_t);
            p = p > 0 ? p * p : 0;
            amp = (0.2f + 0.8f * w) * (0.25f + 0.75f * p);
            l->amp = amp;   // the chug must not be eased away
            hi = 240 + 120 * w; lo = 40;
            break;
        }
        case L_FIRE: {
            // the fire's breath: a low roar that flutters with the flames and swells now and then
            float w = walk(l, 0.11f, 0.045f);
            float sw = 0.5f + 0.5f * dsp_sinp(l->t * 0.17f - (float)(int)(l->t * 0.17f));
            amp = 0.35f + 0.4f * w + 0.25f * sw; hi = 700 + 900 * w; lo = 55;
            break;
        }
        case L_WHITEWATER: {
            // broadband roar that churns: fast small surges over a slower swell
            float w = walk(l, 0.35f, 0.12f), v = 0.5f + 0.5f * dsp_sinp(l->t * 0.23f - (float)(int)(l->t * 0.23f));
            amp = 0.62f + 0.24f * w + 0.14f * v; hi = 3400 + 1800 * w; lo = 240 + 90 * v;
            break;
        }
        case L_RUMBLE: { float w = walk(l, 1.6f, 0.7f); amp = 0.6f + 0.4f * w; hi = 210 + 70 * w; lo = 32; break; }
        default: break;
    }
    // ease every control so stage changes never step
    float k = BLKS / 0.06f;
    l->amp += (amp - l->amp) * k;
    l->lo += (lo - l->lo) * k;
    l->hi += (hi - l->hi) * k;
}

static inline int32_t onepole_k(float hz) {
    float w = DSP_TAU * hz / (AUD_RATE / 2);
    if (w > 2.5f) w = 2.5f;
    return (int32_t)((1.0f - dsp_exp(-w)) * 16384.0f);
}

// one bed layer, stereo: two decorrelated noise streams through the same band (lp(hi) - lp(lo))
static void render_layer(Layer* l, float gain, int32_t* L, int32_t* R, int32_t* RV) {
    behave(l);
    int32_t kh = onepole_k(l->hi), kl = onepole_k(l->lo);
    int32_t tg = (int32_t)(gain * l->amp * l->level * 16384.0f);
    if (tg > 32767) tg = 32767;
    int32_t g = l->gain, dg = (tg - g) >> 5;   // HN == 32: a shift, not a divide
    // width: the right channel blends toward the left as width drops (wide surf, narrower fountain)
    int32_t wq = (int32_t)(l->width * 16384.0f);
    uint32_t nl = l->nl, nr = l->nr;
    int32_t al = l->al, bl = l->bl, ar = l->ar, br = l->br;
    for (int i = 0; i < HN; i++) {
        nl ^= nl << 13; nl ^= nl >> 17; nl ^= nl << 5;
        nr ^= nr << 13; nr ^= nr >> 17; nr ^= nr << 5;
        int32_t xl = (int32_t)nl >> 17, xr0 = (int32_t)nr >> 17;
        int32_t xr = xl + (((xr0 - xl) * wq) >> 14);
        al += (kh * (xl - al)) >> 14; bl += (kl * (xl - bl)) >> 14;
        ar += (kh * (xr - ar)) >> 14; br += (kl * (xr - br)) >> 14;
        int32_t sl = al - bl, sr = ar - br;
        int32_t gq = g >> 2;
        L[i] += (sl * gq) >> 10;
        R[i] += (sr * gq) >> 10;
        RV[i] += ((sl + sr) * gq) >> 14;
        g += dg;
    }
    l->nl = nl; l->nr = nr;
    l->al = al; l->bl = bl; l->ar = ar; l->br = br;
    l->gain = tg;
}

// ---------------------------------------------------------------- slots

static void slot_start(Slot* s, int id, int night) {
    aud_amb_kill_slot((int)(s - s_slot));
    memset(s, 0, sizeof *s);
    s->id = id;
    s->night = night;
    s->active = 1;
    s->gain = 0;
    s->target = 1.0f;
    s->step = BLKS / XFADE;
    s->def = &k_amb[id][night ? 1 : 0];
    for (int k = 0; k < NLAYER; k++) {
        Layer* l = &s->layer[k];
        l->kind = s->def->layer[k].kind;
        l->level = s->def->layer[k].level;
        l->width = s->def->layer[k].width;
        l->nl = rr() | 1u;
        l->nr = rr() | 1u;
        l->stage = 3;
        l->st_len = rrange(0.5f, 3.0f);   // the first wave arrives soon, at a random moment
        l->g_s = l->g_t = 0.5f;
        l->amp = 0;
        l->lo = 80; l->hi = 600;
    }
    // stagger the first events so a location never opens with everything at once
    for (int e = 0; e < NEV; e++) s->next[e] = s->def->ev[e].mean > 0 ? rrange(0.3f, 1.0f) * s->def->ev[e].mean : 1e9f;
    s->mur_pend = s->def->murmur > 0;
}

void aud_amb_reset(void) {
    for (int i = 0; i < NSLOT; i++) { aud_amb_kill_slot(i); memset(&s_slot[i], 0, sizeof s_slot[i]); s_slot[i].id = AMB_NONE; }
    s_rng = 0x6a09e667u;
}

void aud_amb_set(int id, int night) {
    night = night ? 1 : 0;
    int cur = -1;
    for (int i = 0; i < NSLOT; i++) if (s_slot[i].active && s_slot[i].target > 0) cur = i;
    if (cur >= 0 && s_slot[cur].id == id && s_slot[cur].night == night) return;
    if (cur >= 0) { s_slot[cur].target = 0; s_slot[cur].step = BLKS / XFADE; }
    if (id < 0 || id >= AMB_COUNT) return;
    int slot = -1;
    for (int i = 0; i < NSLOT && slot < 0; i++) if (!s_slot[i].active) slot = i;
    if (slot < 0) slot = cur >= 0 ? 1 - cur : (s_slot[0].gain < s_slot[1].gain ? 0 : 1);
    slot_start(&s_slot[slot], id, night);
}

// any slot outside 0..NSLOT-1 is a direct, unity-gain route the tools use to audition samples
float aud_amb_slot_gain(int slot) { return slot < 0 || slot >= NSLOT ? 1.0f : s_slot[slot].active ? s_slot[slot].gain : 0; }

int aud_amb_beds_active(void) {
    int n = 0;
    for (int i = 0; i < NSLOT; i++)
        if (s_slot[i].active) for (int k = 0; k < NLAYER; k++) n += s_slot[i].layer[k].kind != L_NONE;
    return n;
}

void aud_amb_block(int32_t* l24, int32_t* r24, int32_t* rv24, float gain) {
    for (int i = 0; i < NSLOT; i++) {
        Slot* s = &s_slot[i];
        if (!s->active) continue;
        if (s->gain < s->target) { s->gain += s->step; if (s->gain > s->target) s->gain = s->target; }
        else if (s->gain > s->target) { s->gain -= s->step; if (s->gain < s->target) s->gain = s->target; }
        if (s->gain <= 0 && s->target <= 0) {
            s->active = 0;
            aud_amb_kill_slot(i);
            continue;
        }
        if (s->mur_pend && s->target > 0 && aud_sfx_ready(AMBX_MURMUR)) {
            s->mur_pend = 0;
            aud_amb_spawn(AMBX_MURMUR, s->def->murmur, 1.0f, 0.0f, i, 1);
        }
        for (int k = 0; k < NLAYER; k++)
            if (s->layer[k].kind != L_NONE) render_layer(&s->layer[k], gain * s->gain, l24, r24, rv24);
        // one-shots: a fading-out slot stops scheduling
        if (s->target <= 0) continue;
        for (int e = 0; e < NEV; e++) {
            const EventDef* d = &s->def->ev[e];
            if (d->mean <= 0) continue;
            if (s->burst_left[e] > 0) {
                s->burst_t[e] -= BLKS;
                if (s->burst_t[e] <= 0) {
                    s->burst_left[e]--;
                    s->burst_t[e] = rrange(0.16f, 0.45f);
                    aud_amb_spawn(d->sfx, rrange(d->gmin, d->gmax) * 0.85f, rrange(d->pmin, d->pmax), rrange(-d->panw, d->panw), i, 0);
                }
            }
            s->next[e] -= BLKS;
            if (s->next[e] > 0) continue;
            s->next[e] = d->mean + rrange(-d->spread, d->spread);
            if (s->next[e] < 0.05f) s->next[e] = 0.05f;
            aud_amb_spawn(d->sfx, rrange(d->gmin, d->gmax), rrange(d->pmin, d->pmax), rrange(-d->panw, d->panw), i, 0);
            if (d->burst) { s->burst_left[e] = (int)(rr() % (d->burst + 1u)); s->burst_t[e] = rrange(0.16f, 0.45f); }
        }
    }
}
