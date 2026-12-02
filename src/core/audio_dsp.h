// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_AUDIO_DSP_H
#define PI_AUDIO_DSP_H

// init-time synthesis toolkit (float). only used while pre-rendering, never per frame.
// libm's expf/powf/sinf are slow on the 750, so per-sample paths use the fast versions here.

#include <math.h>
#include <stdint.h>
#include <string.h>

#define DSP_PI  3.14159265358979f
#define DSP_TAU 6.28318530717959f

extern float g_dsp_sin[4097];
void dsp_tables_init(void);

// sine of a phase given in cycles
static inline float dsp_sin(float ph) {
    ph -= (float)(int)ph;
    if (ph < 0) ph += 1.0f;
    float x = ph * 4096.0f;
    int i = (int)x;
    float fr = x - (float)i;
    return g_dsp_sin[i] + (g_dsp_sin[i + 1] - g_dsp_sin[i]) * fr;
}

// sin(2*pi*ph) for ph in [0,1) with no int<->float conversions (those stall the 750)
static inline float dsp_sinp(float ph) {
    float x = 0.5f - ph;
    if (x > 0.25f) x = 0.5f - x;
    else if (x < -0.25f) x = -0.5f - x;
    float x2 = x * x;
    return x * (6.28318531f + x2 * (-41.3417022f + x2 * (81.6052492f + x2 * (-76.7058597f + x2 * 42.0586940f))));
}

// tan for 0 <= x < pi/2 (pade), enough for filter coefficients
static inline float dsp_tan(float x) {
    float x2 = x * x;
    return x * (15.0f - x2) / (15.0f - 6.0f * x2);
}

// e^x, ~1e-6 relative error, for x in [-87, 87]
static inline float dsp_exp(float x) {
    if (x < -80.0f) return 0;
    if (x > 80.0f) x = 80.0f;
    float t = x * 1.44269504f;
    int i = (int)t;
    if (t < (float)i) i--;
    float f = t - (float)i;
    float p = 1.0f + f * (0.69314718f + f * (0.24022650f + f * (0.05550411f + f * (0.00961813f + f * 0.00133336f))));
    union { float f; int32_t i; } u;
    u.f = p;
    u.i += i << 23;
    return u.f;
}

static inline float dsp_noise(uint32_t* s) {
    uint32_t x = *s;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    *s = x;
    return (float)(int32_t)x * (1.0f / 2147483648.0f);
}

static inline float dsp_rand01(uint32_t* s) { return dsp_noise(s) * 0.5f + 0.5f; }
static inline float dsp_db(float db) { return powf(10.0f, db * 0.05f); }
static inline float dsp_midi_hz(float m) { return 440.0f * powf(2.0f, (m - 69.0f) / 12.0f); }
static inline float dsp_clamp(float x, float a, float b) { return x < a ? a : (x > b ? b : x); }
static inline float dsp_lerp(float a, float b, float t) { return a + (b - a) * t; }
// exponential interpolation between two positive values
static inline float dsp_elerp(float a, float b, float t) { return a * dsp_exp(t * logf(b / a)); }

// one-pole lowpass / highpass
typedef struct { float a, z; } DspOnePole;
static inline void op_lp_set(DspOnePole* f, float fc, float sr) { f->a = 1.0f - expf(-DSP_TAU * fc / sr); }
static inline float op_lp(DspOnePole* f, float x) { f->z += f->a * (x - f->z); return f->z; }
static inline float op_hp(DspOnePole* f, float x) { f->z += f->a * (x - f->z); return x - f->z; }

// rbj biquad, transposed direct form ii
typedef struct { float b0, b1, b2, a1, a2, z1, z2; } DspBiquad;
static inline float bq_run(DspBiquad* f, float x) {
    float y = f->b0 * x + f->z1;
    f->z1 = f->b1 * x - f->a1 * y + f->z2;
    f->z2 = f->b2 * x - f->a2 * y;
    return y;
}
void bq_lp(DspBiquad* f, float fc, float q, float sr);
void bq_hp(DspBiquad* f, float fc, float q, float sr);
void bq_bp(DspBiquad* f, float fc, float q, float sr);     // 0 db peak gain
void bq_peak(DspBiquad* f, float fc, float q, float db, float sr);
void bq_reset(DspBiquad* f);
// magnitude response of a biquad at f (used to bake eq into wavetables)
float bq_mag(const DspBiquad* f, float hz, float sr);

// state variable filter (zdf/tpt), cutoff can move per sample (call svf_set sparingly)
typedef struct { float g, k, a1, ic1, ic2; } DspSvf;
static inline void svf_set(DspSvf* f, float fc, float q, float sr) {
    if (fc > sr * 0.42f) fc = sr * 0.42f;
    f->g = dsp_tan(DSP_PI * fc / sr);
    f->k = 1.0f / q;
    f->a1 = 1.0f / (1.0f + f->g * (f->g + f->k));
}
// returns lp, writes bp/hp when non-null
static inline float svf_run(DspSvf* f, float x, float* bp, float* hp) {
    float g = f->g, k = f->k, a1 = f->a1;
    float v3 = x - f->ic2;
    float v1 = a1 * f->ic1 + g * a1 * v3;
    float v2 = f->ic2 + g * v1;
    f->ic1 = 2.0f * v1 - f->ic1;
    f->ic2 = 2.0f * v2 - f->ic2;
    if (bp) *bp = v1;
    if (hp) *hp = x - k * v1 - v2;
    return v2;
}

// additive partial for pitched instruments. a partial with ratio r runs at f*r.
// env: linear attack over `attack` seconds, then exp decay with time constant `decay`
// (0 = steady). everything freezes at t_freeze so the tail is exactly periodic.
// scoop_cents bends the pitch up from below over scoop_time (brass/flute attacks).
typedef struct { float ratio, amp, decay, attack; } DspPartial;
void dsp_additive(float* out, int n, float sr, float f, const DspPartial* p, int np,
                  float t_freeze, float scoop_cents, float scoop_time, float max_hz);

// linear attack, exponential decay
static inline float env_ar(float t, float a, float d) {
    if (t < 0) return 0;
    if (t < a) return t / a;
    return dsp_exp(-(t - a) / d);
}

void dsp_normalize(float* x, int n, float peak);
float dsp_peak(const float* x, int n);
void dsp_fade(float* x, int n, int fade_in, int fade_out);
// small mono room baked into one-shots that need their own space
void dsp_room(float* x, int n, float sr, float size, float mix);

#endif
