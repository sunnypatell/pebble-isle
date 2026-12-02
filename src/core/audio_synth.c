// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// init-time instrument + drum synthesis. every pitched instrument is rendered as
// "attack + exactly periodic loop": the fundamental is kept steady, upper partials
// decay relative to it and freeze at t_freeze, and the runtime voice applies the
// overall ring/adsr envelope. that keeps the bank small while the attacks stay rich.
// eq separation (low cuts on chords/pads, tamed highs on bass) is baked in here.
#include "audio_engine.h"
#include "audio_dsp.h"
#include <stdlib.h>

float g_dsp_sin[4097];
AudPatch g_aud_patch[P_COUNT];
AudDrum  g_aud_drum[DR_COUNT];
void (*g_aud_prof)(const char* stage) = 0;
#define PROF(x) do { if (g_aud_prof) g_aud_prof(x); } while (0)

static uint32_t s_alloc_total;
static AudSample s_pool[112];
static int s_npool;

// long-lived engine memory (never freed: the bank lives as long as the game)
void* aud_alloc(uint32_t bytes) {
    bytes = (bytes + 31u) & ~31u;
    void* p = aud_platform_alloc(bytes);
    if (!p) return NULL;
    s_alloc_total += bytes;
    memset(p, 0, bytes);
    return p;
}
uint32_t aud_alloc_total(void) { return s_alloc_total; }

void dsp_tables_init(void) {
    for (int i = 0; i <= 4096; i++) g_dsp_sin[i] = (float)sin(i * (6.283185307179586 / 4096.0));
}

// ---------------------------------------------------------------- filters

void bq_reset(DspBiquad* f) { f->z1 = f->z2 = 0; }

static void bq_norm(DspBiquad* f, float b0, float b1, float b2, float a0, float a1, float a2) {
    f->b0 = b0 / a0; f->b1 = b1 / a0; f->b2 = b2 / a0;
    f->a1 = a1 / a0; f->a2 = a2 / a0;
    f->z1 = f->z2 = 0;
}
void bq_lp(DspBiquad* f, float fc, float q, float sr) {
    if (fc > sr * 0.45f) fc = sr * 0.45f;
    float w = DSP_TAU * fc / sr, c = cosf(w), al = sinf(w) / (2 * q);
    bq_norm(f, (1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al);
}
void bq_hp(DspBiquad* f, float fc, float q, float sr) {
    if (fc > sr * 0.45f) fc = sr * 0.45f;
    float w = DSP_TAU * fc / sr, c = cosf(w), al = sinf(w) / (2 * q);
    bq_norm(f, (1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
}
void bq_bp(DspBiquad* f, float fc, float q, float sr) {
    if (fc > sr * 0.45f) fc = sr * 0.45f;
    float w = DSP_TAU * fc / sr, c = cosf(w), al = sinf(w) / (2 * q);
    bq_norm(f, al, 0, -al, 1 + al, -2 * c, 1 - al);
}
void bq_peak(DspBiquad* f, float fc, float q, float db, float sr) {
    if (fc > sr * 0.45f) fc = sr * 0.45f;
    float A = powf(10.0f, db / 40.0f);
    float w = DSP_TAU * fc / sr, c = cosf(w), al = sinf(w) / (2 * q);
    bq_norm(f, 1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
}
float bq_mag(const DspBiquad* f, float hz, float sr) {
    float w = DSP_TAU * hz / sr;
    float c1 = cosf(w), s1 = sinf(w), c2 = cosf(2 * w), s2 = sinf(2 * w);
    float nr = f->b0 + f->b1 * c1 + f->b2 * c2, ni = -(f->b1 * s1 + f->b2 * s2);
    float dr = 1.0f + f->a1 * c1 + f->a2 * c2, di = -(f->a1 * s1 + f->a2 * s2);
    return sqrtf((nr * nr + ni * ni) / (dr * dr + di * di));
}

// ---------------------------------------------------------------- helpers

float dsp_peak(const float* x, int n) {
    float p = 0;
    for (int i = 0; i < n; i++) { float a = fabsf(x[i]); if (a > p) p = a; }
    return p;
}

void dsp_normalize(float* x, int n, float peak) {
    float p = dsp_peak(x, n);
    if (p < 1e-9f) return;
    float g = peak / p;
    for (int i = 0; i < n; i++) x[i] *= g;
}

void dsp_fade(float* x, int n, int fade_in, int fade_out) {
    for (int i = 0; i < fade_in && i < n; i++) x[i] *= (float)i / (float)fade_in;
    for (int i = 0; i < fade_out && i < n; i++) x[n - 1 - i] *= (float)i / (float)fade_out;
}

void dsp_room(float* x, int n, float sr, float size, float mix) {
    static float buf[4][2400];
    static float ap[600];
    const float lens[4] = {0.0297f, 0.0371f, 0.0411f, 0.0437f};
    int L[4], pos[4] = {0, 0, 0, 0}, apl = (int)(0.005f * sr), app = 0;
    float lp[4] = {0, 0, 0, 0};
    for (int k = 0; k < 4; k++) {
        L[k] = (int)(lens[k] * size * sr);
        if (L[k] > 2400) L[k] = 2400;
        if (L[k] < 8) L[k] = 8;
        memset(buf[k], 0, sizeof buf[k]);
    }
    if (apl > 600) apl = 600;
    memset(ap, 0, sizeof ap);
    for (int i = 0; i < n; i++) {
        float in = x[i], acc = 0;
        for (int k = 0; k < 4; k++) {
            float y = buf[k][pos[k]];
            lp[k] += 0.35f * (y - lp[k]);
            buf[k][pos[k]] = in + lp[k] * 0.72f;
            if (++pos[k] >= L[k]) pos[k] = 0;
            acc += y;
        }
        acc *= 0.25f;
        float d = ap[app];
        float v = acc + 0.5f * d;
        ap[app] = v;
        if (++app >= apl) app = 0;
        acc = d - 0.5f * v;
        x[i] = in + acc * mix;
    }
}

// rotation oscillators: 6 flops per sample per partial, no int<->float conversions.
// split into attack / decaying / frozen spans so the hot loops carry no branches.
void dsp_additive(float* out, int n, float sr, float f, const DspPartial* p, int np,
                  float t_freeze, float scoop_cents, float scoop_time, float max_hz) {
    static float pm[8000];
    int nfreeze = (int)(t_freeze * sr);
    if (nfreeze > n) nfreeze = n;
    int nscoop = 0;
    if (scoop_cents != 0) {
        nscoop = (int)(scoop_time * 3.5f * sr);
        if (nscoop > nfreeze) nscoop = nfreeze;
        if (nscoop > 8000) nscoop = 8000;
        float k = dsp_exp(-1.0f / (scoop_time * sr)), e = 1.0f;
        for (int i = 0; i < nscoop; i++) { pm[i] = dsp_exp(0.000577623f * scoop_cents * e); e *= k; }
    }
    for (int q = 0; q < np; q++) {
        float fk = f * p[q].ratio;
        if (fk >= max_hz || p[q].amp == 0) continue;
        float dec = p[q].decay > 0 ? dsp_exp(-1.0f / (p[q].decay * sr)) : 1.0f;
        int na = (int)(p[q].attack * sr);
        if (na > nfreeze) na = nfreeze;
        float ina = na > 0 ? 1.0f / (float)na : 0;
        float a = p[q].amp, ph = 0, inc = fk / sr, ramp = 0;
        int i = 0;
        // pitch scoop: phase accumulation (frequency moves per sample)
        for (; i < nscoop; i++) {
            float ea = i < na ? a * ramp : a;
            ramp += ina;
            out[i] += ea * dsp_sinp(ph);
            ph += inc * pm[i];
            if (ph >= 1.0f) ph -= 1.0f;
            a *= dec;
        }
        double w = 6.283185307179586 * (double)fk / (double)sr;
        float c = (float)cos(w), s = (float)sin(w);
        float re = (float)cos(6.283185307179586 * ph), im = (float)sin(6.283185307179586 * ph);
        // attack ramp (decaying underneath)
        for (; i < na; i++) {
            out[i] += a * ramp * im;
            ramp += ina;
            float nre = re * c - im * s; im = re * s + im * c; re = nre;
            a *= dec;
        }
        // decaying to the freeze point, renormalised every 256 samples
        while (i < nfreeze) {
            int e = i + 256 < nfreeze ? i + 256 : nfreeze;
            for (; i < e; i++) {
                out[i] += a * im;
                float nre = re * c - im * s; im = re * s + im * c; re = nre;
                a *= dec;
            }
            float g = 1.5f - 0.5f * (re * re + im * im); re *= g; im *= g;
        }
        // frozen: steady amplitude, exactly periodic
        while (i < n) {
            int e = i + 256 < n ? i + 256 : n;
            for (; i < e; i++) {
                out[i] += a * im;
                float nre = re * c - im * s; im = re * s + im * c; re = nre;
            }
            float g = 1.5f - 0.5f * (re * re + im * im); re *= g; im *= g;
        }
    }
}

AudSample aud_make_sample(const float* src, int n, float rate, float root, int loop_start, int do_loop, float* peak_out) {
    AudSample s;
    if (n > (1 << 18) - 4) n = (1 << 18) - 4;   // runtime phase is 18.14 fixed point
    float scale = peak_out && *peak_out > 0 ? *peak_out : 0;
    if (scale <= 0) {
        float p = dsp_peak(src, n);
        scale = p > 1e-9f ? 0.97f / p : 1.0f;
        if (peak_out) *peak_out = scale;
    }
    int16_t* d = (int16_t*)aud_alloc((uint32_t)(n + 2) * 2);
    for (int i = 0; i < n; i++) {
        float v = src[i] * scale * 32767.0f;
        if (v > 32767.0f) v = 32767.0f;
        if (v < -32768.0f) v = -32768.0f;
        d[i] = (int16_t)(v >= 0 ? v + 0.5f : v - 0.5f);
    }
    d[n] = do_loop ? d[loop_start] : 0;
    d[n + 1] = do_loop ? d[loop_start + 1 < n ? loop_start + 1 : loop_start] : 0;
    s.data = d;
    s.len = (uint32_t)n;
    s.loop_start = (uint32_t)(do_loop ? loop_start : 0);
    s.loop = (uint8_t)(do_loop != 0);
    s.rate = rate;
    s.root = root;
    return s;
}

static const AudSample* pool_add(AudSample s) {
    if (s_npool >= (int)(sizeof s_pool / sizeof s_pool[0])) return &s_pool[0];
    s_pool[s_npool] = s;
    return &s_pool[s_npool++];
}

static void noise_burst(float* o, int n, float sr, float amp, float decay, float fc, float q, uint32_t seed) {
    DspBiquad bp;
    bq_bp(&bp, fc, q, sr);
    uint32_t s = seed;
    int len = (int)(decay * 8 * sr);
    if (len > n) len = n;
    float k = dsp_exp(-1.0f / (decay * sr)), e = amp;
    for (int i = 0; i < len; i++) { o[i] += bq_run(&bp, dsp_noise(&s)) * e; e *= k; }
}

static void apply_eq(float* o, int n, DspBiquad* f, int nf) {
    for (int i = 0; i < n; i++) {
        float x = o[i];
        for (int k = 0; k < nf; k++) x = bq_run(&f[k], x);
        o[i] = x;
    }
}

// ---------------------------------------------------------------- pitched instruments

typedef void (*InstFn)(float* o, int n, float sr, float f, float tf);

// plucked string spectrum: pluck position comb, brightness rolloff and string damping
static int pluck_spectrum(DspPartial* p, int max, float f, float sr, float pos, float pickup, float bright,
                          float tilt, float damp, float atk) {
    int np = 0;
    for (int k = 1; k <= 40 && np < max; k++) {
        float fk = f * (float)k;
        if (fk > sr * 0.42f || fk > 11000.0f) break;
        float a = fabsf(sinf(DSP_PI * (float)k * pos)) / powf((float)k, tilt);
        if (pickup > 0) a *= 0.25f + fabsf(sinf(DSP_PI * (float)k * pickup));
        float x = fk / bright;
        a /= 1.0f + x * x;
        if (a < 0.0015f) continue;
        float r = k == 1 ? 0 : damp * powf(fk / 1000.0f, 1.35f);
        p[np].ratio = (float)k; p[np].amp = a; p[np].decay = r > 0 ? 1.0f / r : 0; p[np].attack = atk;
        np++;
    }
    return np;
}

static void i_epiano(float* o, int n, float sr, float f, float tf) {
    // rhodes: near-sine tine, a little 2nd for warmth, a fast metallic "bell" up top
    const DspPartial p[] = {
        {1.0f, 1.0f, 0, 0.0018f},
        {2.0f, 0.30f, 0.80f, 0.0015f},
        {3.0f, 0.09f, 0.30f, 0.0012f},
        {4.0f, 0.035f, 0.18f, 0.001f},
        {7.0f, 0.10f, 0.025f, 0.0004f},
        {11.0f, 0.045f, 0.010f, 0.0003f},
    };
    dsp_additive(o, n, sr, f, p, 6, tf, 0, 0, 7500.0f);
    // gentle asymmetric drive gives the bark without fuzz
    for (int i = 0; i < n; i++) { float x = o[i]; o[i] = x + 0.10f * x * fabsf(x); }
    noise_burst(o, n, sr, 0.04f, 0.004f, 300.0f, 0.7f, 0x1001u);
}

static void i_vibes(float* o, int n, float sr, float f, float tf) {
    const DspPartial p[] = {
        {1.0f, 1.0f, 0, 0.0012f},
        {4.0f, 0.20f, 0.30f, 0.0008f},
        {10.0f, 0.05f, 0.05f, 0.0005f},
    };
    dsp_additive(o, n, sr, f, p, 3, tf, 0, 0, sr * 0.45f);
    noise_burst(o, n, sr, 0.10f, 0.0025f, 2800.0f, 0.9f, 0x1002u);
}

static void i_marimba(float* o, int n, float sr, float f, float tf) {
    const DspPartial p[] = {
        {1.0f, 1.0f, 0, 0.0016f},
        {4.0f, 0.30f, 0.08f, 0.0008f},
        {10.0f, 0.08f, 0.02f, 0.0005f},
    };
    dsp_additive(o, n, sr, f, p, 3, tf, 0, 0, sr * 0.45f);
    noise_burst(o, n, sr, 0.22f, 0.004f, fminf(f * 3.0f, 3500.0f), 0.9f, 0x1003u);
}

static void i_steelpan(float* o, int n, float sr, float f, float tf) {
    const DspPartial p[] = {
        {1.0f, 1.0f, 0, 0.0035f},
        {2.0f, 0.55f, 0.45f, 0.022f},
        {3.0f, 0.26f, 0.20f, 0.010f},
        {4.0f, 0.14f, 0.11f, 0.006f},
        {5.0f, 0.06f, 0.07f, 0.004f},
    };
    dsp_additive(o, n, sr, f, p, 5, tf, 0, 0, sr * 0.45f);
    noise_burst(o, n, sr, 0.08f, 0.006f, 420.0f, 0.8f, 0x1004u);
}

static void i_bell(float* o, int n, float sr, float f, float tf) {
    const DspPartial p[] = {
        {1.0f, 1.0f, 0, 0.0004f},
        {2.0f, 0.20f, 0.35f, 0.0008f},
        {3.0f, 0.05f, 0.18f, 0.0008f},
        {2.76f, 0.30f, 0.05f, 0.0004f},
        {5.40f, 0.16f, 0.025f, 0.0003f},
    };
    dsp_additive(o, n, sr, f, p, 5, tf, 0, 0, sr * 0.45f);
}

static void i_nylon(float* o, int n, float sr, float f, float tf) {
    DspPartial p[40];
    int np = pluck_spectrum(p, 40, f, sr, 0.21f, 0, 2300.0f, 1.15f, 1.3f, 0.0016f);
    dsp_additive(o, n, sr, f, p, np, tf, 0, 0, sr * 0.45f);
    DspBiquad eq[4];
    bq_hp(&eq[0], 75.0f, 0.7f, sr);
    bq_peak(&eq[1], 105.0f, 1.4f, 3.5f, sr);
    bq_peak(&eq[2], 215.0f, 2.0f, 3.0f, sr);
    bq_peak(&eq[3], 2600.0f, 1.0f, -2.0f, sr);
    apply_eq(o, n, eq, 4);
    noise_burst(o, n, sr, 0.04f, 0.004f, 1400.0f, 0.7f, 0x1005u);
}

static void i_guitar(float* o, int n, float sr, float f, float tf) {
    DspPartial p[40];
    int np = pluck_spectrum(p, 40, f, sr, 0.13f, 0, 5200.0f, 1.0f, 1.1f, 0.0012f);
    dsp_additive(o, n, sr, f, p, np, tf, 0, 0, sr * 0.45f);
    DspBiquad eq[4];
    bq_hp(&eq[0], 95.0f, 0.7f, sr);
    bq_peak(&eq[1], 115.0f, 1.4f, 3.0f, sr);
    bq_peak(&eq[2], 250.0f, 1.8f, 2.0f, sr);
    bq_peak(&eq[3], 3200.0f, 1.0f, 2.5f, sr);
    apply_eq(o, n, eq, 4);
    noise_burst(o, n, sr, 0.06f, 0.0025f, 3200.0f, 0.8f, 0x1006u);
}

static void i_eguitar(float* o, int n, float sr, float f, float tf) {
    DspPartial p[40];
    int np = pluck_spectrum(p, 40, f, sr, 0.17f, 0.085f, 3600.0f, 0.95f, 0.9f, 0.001f);
    dsp_additive(o, n, sr, f, p, np, tf, 0, 0, sr * 0.45f);
    DspBiquad eq[2];
    bq_hp(&eq[0], 140.0f, 0.7f, sr);
    bq_peak(&eq[1], 1600.0f, 1.2f, 2.5f, sr);
    apply_eq(o, n, eq, 2);
    noise_burst(o, n, sr, 0.03f, 0.002f, 2500.0f, 0.8f, 0x1007u);
}

static void i_fingerbass(float* o, int n, float sr, float f, float tf) {
    DspPartial p[44];
    int np = pluck_spectrum(p, 40, f, sr, 0.16f, 0, 1400.0f, 1.05f, 2.2f, 0.0025f);
    p[0].amp *= 1.25f;
    // steady traces of 2 and 3 keep the line audible on small tv speakers
    p[np].ratio = 2; p[np].amp = 0.14f; p[np].decay = 0; p[np].attack = 0.003f; np++;
    p[np].ratio = 3; p[np].amp = 0.05f; p[np].decay = 0; p[np].attack = 0.003f; np++;
    dsp_additive(o, n, sr, f, p, np, tf, 0, 0, 4000.0f);
    noise_burst(o, n, sr, 0.05f, 0.003f, 700.0f, 0.7f, 0x1008u);
}

static void i_slapbass(float* o, int n, float sr, float f, float tf) {
    DspPartial p[44];
    int np = pluck_spectrum(p, 40, f, sr, 0.09f, 0, 4200.0f, 0.85f, 4.0f, 0.0008f);
    p[0].amp *= 1.2f;
    p[np].ratio = 2; p[np].amp = 0.16f; p[np].decay = 0; p[np].attack = 0.002f; np++;
    dsp_additive(o, n, sr, f, p, np, tf, 0, 0, 7000.0f);
    noise_burst(o, n, sr, 0.30f, 0.0025f, 1900.0f, 1.0f, 0x1009u);
}

static void i_synthbass(float* o, int n, float sr, float f, float tf) {
    DspPartial p[48];
    int np = 0;
    for (int k = 1; k <= 40; k++) {
        float fk = f * (float)k;
        if (fk > 5000.0f) break;
        float a = ((k & 1) ? 1.0f : 0.55f) / (float)k;
        float x = fk / 1100.0f;
        a *= 1.0f / (1.0f + x * x * x * x) + 0.6f * dsp_exp(-(fk - 900.0f) * (fk - 900.0f) / 80000.0f);
        p[np].ratio = (float)k; p[np].amp = a; p[np].attack = 0.002f;
        p[np].decay = fk > 350.0f ? 0.09f + 30.0f / fk : 0;
        np++;
    }
    dsp_additive(o, n, sr, f, p, np, tf, 0, 0, sr * 0.45f);
}

static void i_tuba(float* o, int n, float sr, float f, float tf) {
    DspPartial p[48];
    int np = 0;
    for (int k = 1; k <= 40; k++) {
        float fk = f * (float)k;
        if (fk > 3800.0f) break;
        float fm = (fk - 420.0f) / 330.0f;
        float a = powf((float)k, -0.6f) * (0.3f + dsp_exp(-fm * fm));
        p[np].ratio = (float)k; p[np].amp = a; p[np].decay = 0; p[np].attack = 0.014f + 0.007f * (float)k;
        np++;
    }
    dsp_additive(o, n, sr, f, p, np, tf, -50.0f, 0.02f, sr * 0.45f);
    noise_burst(o, n, sr, 0.04f, 0.012f, 600.0f, 1.0f, 0x100au);
}

static void i_brass(float* o, int n, float sr, float f, float tf) {
    DspPartial p[48];
    int np = 0;
    for (int k = 1; k <= 40; k++) {
        float fk = f * (float)k;
        if (fk > 9000.0f) break;
        float fm = (fk - 1350.0f) / 850.0f;
        float a = powf((float)k, -0.8f) * (0.5f + 1.1f * dsp_exp(-fm * fm));
        p[np].ratio = (float)k; p[np].amp = a; p[np].decay = 0; p[np].attack = 0.008f + 0.0038f * (float)k;
        np++;
    }
    dsp_additive(o, n, sr, f, p, np, tf, -40.0f, 0.025f, sr * 0.45f);
    noise_burst(o, n, sr, 0.04f, 0.012f, 1500.0f, 1.0f, 0x100bu);
}

// flute: a long crossfaded loop carries a little breath noise without buzzing
static void i_flute(float* o, int n, float sr, float f, float tf) {
    const DspPartial p[] = {
        {1.0f, 1.0f, 0, 0.03f},
        {2.0f, 0.20f, 0, 0.035f},
        {3.0f, 0.09f, 0, 0.04f},
        {4.0f, 0.03f, 0, 0.04f},
    };
    dsp_additive(o, n, sr, f, p, 4, tf, -35.0f, 0.03f, sr * 0.45f);
    DspBiquad bp, hp;
    bq_bp(&bp, f * 2.0f, 2.0f, sr);
    bq_hp(&hp, 2500.0f, 0.7f, sr);
    uint32_t s = 0x100cu;
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float nz = dsp_noise(&s);
        float chiff = env_ar(t, 0.006f, 0.03f) * 0.35f;
        o[i] += bq_run(&bp, nz) * (0.05f + chiff) + bq_run(&hp, nz) * 0.012f;
    }
}

static void i_organ(float* o, int n, float sr, float f, float tf) {
    // drawbars 16' 8' 5 1/3' 4' plus decaying 2 2/3' percussion; played note is the 8'
    const DspPartial p[] = {
        {1.0f, 0.55f, 0, 0.004f},   // 16'
        {2.0f, 0.85f, 0, 0.004f},   // 8'
        {3.0f, 0.55f, 0, 0.004f},   // 5 1/3'
        {4.0f, 0.28f, 0, 0.004f},   // 4'
        {6.0f, 0.40f, 0.12f, 0.001f}, // percussion
        {8.0f, 0.08f, 0, 0.004f},
    };
    dsp_additive(o, n, sr, f * 0.5f, p, 6, tf, 0, 0, sr * 0.45f);
    noise_burst(o, n, sr, 0.06f, 0.0015f, 3000.0f, 0.8f, 0x100du);
}

// timpani modes sit near harmonics 2..6 of a virtual f/2, so a period of 2/f loops
static void i_timpani(float* o, int n, float sr, float f, float tf) {
    const DspPartial p[] = {
        {2.0f, 1.0f, 0, 0.003f},
        {3.0f, 0.55f, 0.45f, 0.003f},
        {4.0f, 0.30f, 0.30f, 0.003f},
        {5.0f, 0.16f, 0.18f, 0.003f},
        {6.0f, 0.07f, 0.10f, 0.003f},
    };
    dsp_additive(o, n, sr, f * 0.5f, p, 5, tf, 0, 0, sr * 0.45f);
    DspBiquad lp;
    bq_lp(&lp, 500.0f, 0.7f, sr);
    uint32_t s = 0x100eu;
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        o[i] += bq_run(&lp, dsp_noise(&s)) * 1.2f * env_ar(t, 0.001f, 0.035f);
    }
}

// renders one zone per root into scratch, then converts them all with one shared scale.
// loop_s > 0 uses a multi-period loop with a crossfaded seam (for noisy sustains).
static void build_pitched(int patch, const int* roots, int nroots, float sr, float tf, InstFn fn,
                          float period_mult, float loop_s, float* scratch, int scratch_len) {
    AudPatch* P = &g_aud_patch[patch];
    int offs[AUD_MAX_ZONES], lens[AUD_MAX_ZONES], lstart[AUD_MAX_ZONES];
    float rootf[AUD_MAX_ZONES];
    int used = 0;
    float peak = 0;
    for (int z = 0; z < nroots; z++) {
        float want = dsp_midi_hz((float)roots[z]);
        int per = (int)(sr * period_mult / want + 0.5f);   // integer period: the loop is exact
        rootf[z] = sr * period_mult / (float)per;
        int na = (int)(tf * sr);
        int L = per, X = 0;
        if (loop_s > 0) {
            int m = (int)(loop_s * sr / (float)per + 0.5f);
            if (m < 1) m = 1;
            L = m * per;
            X = (int)(0.04f * sr);
            if (X > L / 2) X = L / 2;
        }
        int n = na + L + X;
        if (used + n > scratch_len) n = scratch_len - used;
        float* o = scratch + used;
        memset(o, 0, sizeof(float) * (size_t)n);
        fn(o, n, sr, rootf[z], tf);
        for (int i = 0; i < X; i++) {
            float w = (float)i / (float)X;
            o[na + i] = o[na + i] * w + o[na + L + i] * (1.0f - w);
        }
        n = na + L;
        float pk = dsp_peak(o, n);
        if (pk > peak) peak = pk;
        offs[z] = used; lens[z] = n; lstart[z] = na;
        used += n + X;
    }
    float scale = 0.97f / peak;
    P->nzones = (uint8_t)nroots;
    for (int z = 0; z < nroots; z++) {
        float sc = scale;
        P->zone[z] = pool_add(aud_make_sample(scratch + offs[z], lens[z], sr, rootf[z], lstart[z], 1, &sc));
        P->zone_lo[z] = (uint8_t)(z == 0 ? 0 : (roots[z - 1] + roots[z] + 1) / 2);
    }
}

// single-cycle wavetables, one band-limited table per octave zone, eq baked per zone
typedef float (*HarmFn)(int k);
static float h_pad(int k) { return ((k & 1) ? 1.0f : 0.8f) / (float)k; }
static float h_strings(int k) { return 1.0f / (float)k; }
static float h_lead(int k) { return ((k & 1) ? 1.0f : 0.5f) / (float)k; }

static void build_wavetable(int patch, HarmFn h, float lowcut, float lowpass, float formant, float fgain, float* scratch) {
    const int P = 1024;
    const int zroots[5] = {36, 48, 60, 72, 84};
    AudPatch* pt = &g_aud_patch[patch];
    uint32_t seed = 0x9e3779b9u + (uint32_t)patch * 7919u;
    float phs[128];
    for (int k = 0; k < 128; k++) phs[k] = dsp_rand01(&seed);
    float peak = 0;
    for (int z = 0; z < 5; z++) {
        float* o = scratch + z * P;
        memset(o, 0, sizeof(float) * P);
        float fz = dsp_midi_hz((float)zroots[z] + 6.0f);
        float top = dsp_midi_hz((float)(zroots[z] + 12));
        int kmax = (int)(16000.0f / top);
        if (kmax > 100) kmax = 100;
        if (kmax < 1) kmax = 1;
        for (int k = 1; k <= kmax; k++) {
            float fk = fz * (float)k;
            float a = h(k);
            float hp = (fk / lowcut) * (fk / lowcut);
            a *= hp / sqrtf(1.0f + hp * hp);
            float lp = fk / lowpass;
            a /= sqrtf(1.0f + lp * lp * lp * lp);
            if (formant > 0) { float d = (fk - formant) / (formant * 0.5f); a *= 1.0f + fgain * dsp_exp(-d * d); }
            if (a < 1e-5f) continue;
            double w = 6.283185307179586 * k / P;
            float c = (float)cos(w), s = (float)sin(w);
            float re = (float)cos(6.283185307179586 * phs[k & 127]), im = (float)sin(6.283185307179586 * phs[k & 127]);
            for (int i = 0; i < P; i++) {
                o[i] += a * im;
                float nre = re * c - im * s;
                im = re * s + im * c;
                re = nre;
            }
        }
        float pk = dsp_peak(o, P);
        if (pk > peak) peak = pk;
    }
    pt->nzones = 5;
    for (int z = 0; z < 5; z++) {
        float sc = 0.97f / peak;
        pt->zone[z] = pool_add(aud_make_sample(scratch + z * P, P, (float)AUD_RATE, (float)AUD_RATE / P, 0, 1, &sc));
        pt->zone_lo[z] = (uint8_t)(z == 0 ? 0 : zroots[z]);
    }
}

// ---------------------------------------------------------------- drums

static int d_kick(float* o, float sr) {
    int n = (int)(0.34f * sr);
    uint32_t s = 0xabcdu;
    float ph = 0;
    DspOnePole lp; op_lp_set(&lp, 4000.0f, sr); lp.z = 0;
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float f = 52.0f + 95.0f * dsp_exp(-t / 0.022f) + 60.0f * dsp_exp(-t / 0.003f);
        ph += f / sr;
        if (ph >= 1.0f) ph -= 1.0f;
        float body = dsp_sin(ph) * dsp_exp(-t / 0.17f) * (t < 0.0006f ? t / 0.0006f : 1.0f);
        body = tanhf(1.6f * body) / tanhf(1.6f);
        float click = op_lp(&lp, dsp_noise(&s)) * dsp_exp(-t / 0.0012f) * 0.45f;
        o[i] = body + click;
    }
    return n;
}

static int d_snare(float* o, float sr) {
    int n = (int)(0.26f * sr);
    uint32_t s = 0xbcdeu;
    DspBiquad crack, wires, hp;
    bq_bp(&crack, 1900.0f, 0.9f, sr);
    bq_bp(&wires, 5200.0f, 0.6f, sr);
    bq_hp(&hp, 900.0f, 0.7f, sr);
    float ph1 = 0, ph2 = 0;
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float pm = 1.0f + 0.07f * dsp_exp(-t / 0.008f);
        ph1 += 188.0f * pm / sr; ph2 += 335.0f * pm / sr;
        if (ph1 >= 1) ph1 -= 1;
        if (ph2 >= 1) ph2 -= 1;
        float tone = (dsp_sin(ph1) * 0.6f + dsp_sin(ph2) * 0.35f) * dsp_exp(-t / 0.045f);
        float x = dsp_noise(&s);
        float cr = bq_run(&crack, x) * dsp_exp(-t / 0.012f) * 1.4f;
        float wr = bq_run(&hp, bq_run(&wires, x)) * dsp_exp(-t / 0.085f) * (t < 0.001f ? t / 0.001f : 1);
        o[i] = tone * 0.7f + cr + wr * 1.2f;
    }
    return n;
}

static int d_sidestick(float* o, float sr) {
    int n = (int)(0.08f * sr);
    uint32_t s = 0xdef0u;
    DspBiquad b1; bq_bp(&b1, 1750.0f, 3.0f, sr);
    float p1 = 0, p2 = 0;
    float e0 = 2.2f, e1 = 0.5f, e2 = 0.35f, e3 = 0.4f;
    float k0 = dsp_exp(-1.0f / (0.006f * sr)), k1 = dsp_exp(-1.0f / (0.014f * sr));
    float k2 = dsp_exp(-1.0f / (0.008f * sr)), k3 = dsp_exp(-1.0f / (0.0008f * sr));
    for (int i = 0; i < n; i++) {
        float x = dsp_noise(&s);
        o[i] = bq_run(&b1, x) * e0 + dsp_sinp(p1) * e1 + dsp_sinp(p2) * e2 + x * e3;
        p1 += 480.0f / sr; p2 += 1150.0f / sr;
        if (p1 >= 1) p1 -= 1;
        if (p2 >= 1) p2 -= 1;
        e0 *= k0; e1 *= k1; e2 *= k2; e3 *= k3;
    }
    return n;
}

static int d_clap(float* o, float sr) {
    int n = (int)(0.28f * sr);
    uint32_t s = 0xcdefu;
    DspBiquad bp, bp2;
    bq_bp(&bp, 1250.0f, 1.1f, sr);
    bq_bp(&bp2, 2500.0f, 1.4f, sr);
    const float bt[4] = {0, 0.0095f, 0.0185f, 0.029f};
    const float ba[4] = {0.75f, 0.9f, 0.8f, 1.0f};
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float e = 0;
        for (int k = 0; k < 4; k++) if (t >= bt[k]) e += ba[k] * dsp_exp(-(t - bt[k]) / 0.0042f);
        if (t > bt[3]) e += 0.45f * dsp_exp(-(t - bt[3]) / 0.075f);
        float x = dsp_noise(&s);
        o[i] = (bq_run(&bp, x) + 0.45f * bq_run(&bp2, x)) * e;
    }
    return n;
}

// 808-style metal: six detuned squares through a resonant high band
static int d_metal(float* o, float sr, float decay, float len, float fc, float noise, uint32_t seed) {
    int n = (int)(len * sr);
    uint32_t s = seed;
    const float fr[6] = {205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f};
    float ph[6] = {0};
    DspBiquad bp, hp;
    bq_bp(&bp, fc, 0.9f, sr);
    bq_hp(&hp, fc * 0.72f, 0.7f, sr);
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float m = 0;
        for (int k = 0; k < 6; k++) { ph[k] += fr[k] * 2.45f / sr; if (ph[k] >= 1) ph[k] -= 1; m += ph[k] < 0.5f ? 1.0f : -1.0f; }
        float x = m * 0.12f + dsp_noise(&s) * noise;
        float e = dsp_exp(-t / decay) * (t < 0.0004f ? t / 0.0004f : 1.0f);
        o[i] = bq_run(&hp, bq_run(&bp, x)) * e;
    }
    return n;
}

static int d_ride(float* o, float sr, int bell) {
    int n = (int)((bell ? 0.45f : 0.6f) * sr);
    uint32_t s = 0x5e5eu;
    float fr[10], ph[10], am[10];
    for (int k = 0; k < 10; k++) { fr[k] = (2900.0f + 6000.0f * dsp_rand01(&s)) / sr; ph[k] = 0; am[k] = 0.04f + 0.04f * dsp_rand01(&s); }
    DspBiquad hp; bq_hp(&hp, 3500.0f, 0.7f, sr);
    float pb1 = 0, pb2 = 0;
    float ew = 1.0f, kw = dsp_exp(-1.0f / ((bell ? 0.25f : 0.42f) * sr));
    float ep = bell ? 0.9f : 0.35f, kp = dsp_exp(-1.0f / ((bell ? 0.35f : 0.06f) * sr));
    float att = 0, ia = 1.0f / (0.0005f * sr);
    for (int i = 0; i < n; i++) {
        float m = 0;
        for (int k = 0; k < 10; k++) { ph[k] += fr[k]; if (ph[k] >= 1) ph[k] -= 1; m += ph[k] < 0.5f ? am[k] : -am[k]; }
        float wash = bq_run(&hp, m + 0.5f * dsp_noise(&s)) * ew;
        pb1 += 2350.0f / sr; pb2 += 3520.0f / sr;
        if (pb1 >= 1) pb1 -= 1;
        if (pb2 >= 1) pb2 -= 1;
        float ping = (dsp_sinp(pb1) + 0.6f * dsp_sinp(pb2)) * ep;
        o[i] = (wash + ping) * (att < 1.0f ? att : 1.0f);
        ew *= kw; ep *= kp; att += ia;
    }
    dsp_fade(o, n, 0, (int)(0.12f * sr));
    return n;
}

static int d_shaker(float* o, float sr, float rise, float decay, float fc, uint32_t seed) {
    int n = (int)((rise + decay * 5) * sr);
    uint32_t s = seed;
    DspBiquad bp;
    bq_bp(&bp, fc, 0.9f, sr);
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float e = t < rise ? powf(t / rise, 1.5f) : dsp_exp(-(t - rise) / decay);
        o[i] = bq_run(&bp, dsp_noise(&s)) * e;
    }
    return n;
}

static int d_drum(float* o, float sr, float f0, float bend, float bend_t, float decay, float over, float slap, float len, uint32_t seed) {
    int n = (int)(len * sr);
    uint32_t s = seed;
    DspBiquad bp;
    bq_bp(&bp, 1900.0f, 0.9f, sr);
    float ph = 0, ph2 = 0;
    float kb = dsp_exp(-1.0f / (bend_t * sr)), kd = dsp_exp(-1.0f / (decay * sr));
    float ko = dsp_exp(-1.0f / (decay * 0.3f * sr)), ks = dsp_exp(-1.0f / (0.006f * sr));
    float eb = bend, ed = 1.0f, eo = over, es = slap, att = 0, ia = 1.0f / (0.0006f * sr);
    for (int i = 0; i < n; i++) {
        float f = f0 * (1.0f + eb);
        ph += f / sr; ph2 += f * 1.58f / sr;
        if (ph >= 1) ph -= 1;
        if (ph2 >= 1) ph2 -= 1;
        float a = att < 1.0f ? att : 1.0f;
        o[i] = (dsp_sinp(ph) * ed + eo * dsp_sinp(ph2)) * a + es * bq_run(&bp, dsp_noise(&s));
        att += ia; eb *= kb; ed *= kd; eo *= ko; es *= ks;
    }
    return n;
}

static int d_crash(float* o, float sr) {
    int n = (int)(0.9f * sr);
    uint32_t s = 0x1357u;
    float fr[14], ph[14];
    for (int k = 0; k < 14; k++) { fr[k] = (2800.0f + 8200.0f * dsp_rand01(&s)) / sr; ph[k] = 0; }
    DspBiquad bp, hp;
    bq_bp(&bp, 6000.0f, 0.55f, sr);
    bq_hp(&hp, 2600.0f, 0.7f, sr);
    float e = 1.0f, k = dsp_exp(-1.0f / (0.4f * sr)), att = 0, ia = 1.0f / (0.002f * sr);
    for (int i = 0; i < n; i++) {
        float m = 0;
        for (int q = 0; q < 14; q++) { ph[q] += fr[q]; if (ph[q] >= 1) ph[q] -= 1; m += ph[q] < 0.5f ? 0.07f : -0.07f; }
        float x = bq_run(&hp, bq_run(&bp, m + dsp_noise(&s)));
        o[i] = x * e * (att < 1.0f ? att : 1.0f);
        e *= k; att += ia;
    }
    dsp_fade(o, n, 0, (int)(0.2f * sr));
    return n;
}

static int d_tamb(float* o, float sr) {
    int n = (int)(0.22f * sr);
    uint32_t s = 0x2468u;
    DspBiquad b1, b2;
    bq_bp(&b1, 7200.0f, 2.2f, sr);
    bq_bp(&b2, 10400.0f, 3.0f, sr);
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float e = dsp_exp(-t / 0.05f) + 0.5f * (t > 0.012f ? dsp_exp(-(t - 0.012f) / 0.06f) : 0);
        float x = dsp_noise(&s);
        o[i] = (bq_run(&b1, x) + 0.8f * bq_run(&b2, x)) * e * (t < 0.001f ? t / 0.001f : 1);
    }
    return n;
}

static int d_cowbell(float* o, float sr) {
    int n = (int)(0.25f * sr);
    DspBiquad bp;
    bq_bp(&bp, 1100.0f, 1.3f, sr);
    float p1 = 0, p2 = 0;
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        p1 += 562.0f / sr; p2 += 845.0f / sr;
        if (p1 >= 1) p1 -= 1;
        if (p2 >= 1) p2 -= 1;
        float x = (p1 < 0.5f ? 1.0f : -1.0f) + (p2 < 0.5f ? 0.8f : -0.8f);
        o[i] = bq_run(&bp, x) * (dsp_exp(-t / 0.045f) * 0.8f + dsp_exp(-t / 0.18f) * 0.2f);
    }
    return n;
}

static int d_clave(float* o, float sr) {
    int n = (int)(0.09f * sr);
    float p1 = 0, p2 = 0, e1 = 1.0f, e2 = 0.25f;
    float k1 = dsp_exp(-1.0f / (0.018f * sr)), k2 = dsp_exp(-1.0f / (0.005f * sr));
    for (int i = 0; i < n; i++) {
        o[i] = dsp_sinp(p1) * e1 + dsp_sinp(p2) * e2;
        p1 += 2480.0f / sr; p2 += 4920.0f / sr;
        if (p1 >= 1) p1 -= 1;
        if (p2 >= 1) p2 -= 1;
        e1 *= k1; e2 *= k2;
    }
    return n;
}

static int d_snap(float* o, float sr) {
    int n = (int)(0.1f * sr);
    uint32_t s = 0x468au;
    DspBiquad b1, b2;
    bq_bp(&b1, 2400.0f, 2.2f, sr);
    bq_bp(&b2, 1150.0f, 3.0f, sr);
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float x = dsp_noise(&s);
        o[i] = bq_run(&b1, x) * dsp_exp(-t / 0.011f) * 1.6f + bq_run(&b2, x) * dsp_exp(-t / 0.028f) * 0.5f;
    }
    return n;
}

static int d_triangle(float* o, float sr) {
    int n = (int)(0.5f * sr);
    const float fr[4] = {4410.0f, 6230.0f, 8620.0f, 11760.0f};
    const float am[4] = {1.0f, 0.5f, 0.3f, 0.18f};
    const float dc[4] = {0.3f, 0.22f, 0.16f, 0.1f};
    for (int k = 0; k < 4; k++) {
        if (fr[k] > sr * 0.45f) continue;
        float ph = 0, inc = fr[k] / sr, e = am[k], kk = dsp_exp(-1.0f / (dc[k] * sr)), att = 0, ia = 1.0f / (0.0004f * sr);
        for (int i = 0; i < n; i++) {
            o[i] += e * dsp_sinp(ph) * (att < 1.0f ? att : 1.0f);
            ph += inc;
            if (ph >= 1) ph -= 1;
            e *= kk; att += ia;
        }
    }
    dsp_fade(o, n, 0, (int)(0.1f * sr));
    return n;
}

static int d_brush(float* o, float sr) {
    int n = (int)(0.2f * sr);
    uint32_t s = 0xb805u;
    DspBiquad bp; bq_bp(&bp, 4200.0f, 0.6f, sr);
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float e = t < 0.012f ? t / 0.012f : dsp_exp(-(t - 0.012f) / 0.05f);
        o[i] = bq_run(&bp, dsp_noise(&s)) * e;
    }
    return n;
}

static void drum(int id, float* scratch, int n, float sr, float gain, float pan, int choke) {
    float sc = 0;
    g_aud_drum[id].s = pool_add(aud_make_sample(scratch, n, sr, 0, 0, 0, &sc));
    g_aud_drum[id].gain = gain;
    g_aud_drum[id].pan = pan;
    g_aud_drum[id].pitch = 1.0f;
    g_aud_drum[id].choke = (int8_t)choke;
}

#define DRUM(id, call, sr, gain, pan, choke) do { memset(x, 0, sizeof(float) * 64000); drum(id, x, call, sr, gain, pan, choke); } while (0)

static void build_drums(float* x) {
    // gains are relative loudness inside the kit; the drum part volume sets the overall level
    DRUM(DR_KICK, d_kick(x, 24000), 24000, 1.00f, 0.0f, -1);
    DRUM(DR_SNARE, d_snare(x, 32000), 32000, 0.82f, 0.04f, -1);
    DRUM(DR_SIDESTICK, d_sidestick(x, 32000), 32000, 0.55f, 0.06f, -1);
    DRUM(DR_CLAP, d_clap(x, 32000), 32000, 0.68f, -0.06f, -1);
    DRUM(DR_HATC, d_metal(x, 48000, 0.02f, 0.08f, 8800.0f, 0.55f, 0xef01u), 48000, 0.34f, 0.28f, 1);
    DRUM(DR_HATO, d_metal(x, 32000, 0.13f, 0.34f, 8800.0f, 0.55f, 0xef02u), 32000, 0.30f, 0.28f, 1);
    DRUM(DR_HATP, d_metal(x, 48000, 0.012f, 0.05f, 7600.0f, 0.4f, 0xef03u), 48000, 0.26f, 0.28f, 1);
    DRUM(DR_RIDE, d_ride(x, 32000, 0), 32000, 0.36f, -0.3f, -1);
    DRUM(DR_RIDEBELL, d_ride(x, 32000, 1), 32000, 0.30f, -0.3f, -1);
    DRUM(DR_CRASH, d_crash(x, 32000), 32000, 0.30f, -0.22f, -1);
    DRUM(DR_SHAKER, d_shaker(x, 48000, 0.011f, 0.026f, 6400.0f, 0x5791u), 48000, 0.26f, -0.38f, -1);
    DRUM(DR_SHAKER2, d_shaker(x, 48000, 0.006f, 0.04f, 5600.0f, 0x6802u), 48000, 0.32f, -0.38f, -1);
    DRUM(DR_CONGA_HI, d_drum(x, 32000, 335.0f, 0.12f, 0.012f, 0.16f, 0.22f, 0.30f, 0.4f, 0x7913u), 32000, 0.44f, 0.34f, -1);
    DRUM(DR_CONGA_LO, d_drum(x, 32000, 232.0f, 0.12f, 0.012f, 0.19f, 0.20f, 0.25f, 0.42f, 0x8a24u), 32000, 0.46f, 0.2f, -1);
    DRUM(DR_CONGA_SLAP, d_drum(x, 32000, 360.0f, 0.1f, 0.01f, 0.045f, 0.3f, 1.1f, 0.15f, 0x9b35u), 32000, 0.40f, 0.32f, -1);
    DRUM(DR_BONGO_HI, d_drum(x, 32000, 560.0f, 0.08f, 0.008f, 0.07f, 0.3f, 0.35f, 0.2f, 0xac46u), 32000, 0.38f, -0.32f, -1);
    DRUM(DR_BONGO_LO, d_drum(x, 32000, 415.0f, 0.08f, 0.008f, 0.09f, 0.3f, 0.3f, 0.24f, 0xbd57u), 32000, 0.40f, -0.24f, -1);
    DRUM(DR_TOM_HI, d_drum(x, 24000, 165.0f, 0.3f, 0.04f, 0.2f, 0.15f, 0.25f, 0.42f, 0xce68u), 24000, 0.58f, -0.22f, -1);
    DRUM(DR_TOM_LO, d_drum(x, 24000, 108.0f, 0.3f, 0.045f, 0.24f, 0.15f, 0.25f, 0.48f, 0xdf79u), 24000, 0.62f, 0.22f, -1);
    DRUM(DR_TAMB, d_tamb(x, 48000), 48000, 0.28f, 0.42f, -1);
    DRUM(DR_COWBELL, d_cowbell(x, 32000), 32000, 0.24f, -0.25f, -1);
    DRUM(DR_CLAVE, d_clave(x, 48000), 48000, 0.30f, 0.3f, -1);
    DRUM(DR_SNAP, d_snap(x, 48000), 48000, 0.30f, 0.18f, -1);
    DRUM(DR_TRIANGLE, d_triangle(x, 32000), 32000, 0.13f, 0.4f, -1);
    DRUM(DR_BRUSH, d_brush(x, 32000), 32000, 0.45f, 0.05f, -1);
    // the dark ones have nothing above 12 khz, so they can share the cheaper 24 khz bus
    static const int dark[] = {DR_KICK, DR_TOM_HI, DR_TOM_LO, DR_CONGA_HI, DR_CONGA_LO, DR_CONGA_SLAP,
                               DR_BONGO_HI, DR_BONGO_LO, DR_COWBELL};
    for (unsigned i = 0; i < sizeof dark / sizeof dark[0]; i++) g_aud_drum[dark[i]].half = 1;
}

// ---------------------------------------------------------------- patch table

static void patch(int id, float atk, float dec, float sus, float rel, float ring, float ring_ref, float kt,
                  float gain, int unison, float detune, float vd, float vr, float vdel, float vel_curve, int hold) {
    AudPatch* p = &g_aud_patch[id];
    p->maxpoly = (uint8_t)(id == P_DRUMS ? 16 : id == P_PAD || id == P_STRINGS ? 12 : id == P_GUITAR || id == P_NYLON || id == P_EGUITAR ? 8 : id == P_EPIANO || id == P_ORGAN ? 8 : hold ? 6 : 4);
    p->atk = atk; p->dec = dec; p->sus = sus; p->rel = rel;
    p->ring = ring; p->ring_ref = ring_ref; p->ring_kt = kt;
    p->gain = gain; p->unison = (uint8_t)unison; p->detune = detune;
    p->vib_depth = vd; p->vib_rate = vr; p->vib_delay = vdel;
    p->vel_curve = vel_curve; p->hold = (uint8_t)hold;
}

void aud_synth_init(float* scratch, int scratch_len) {
    dsp_tables_init();
    static const int r_ep[] = {50, 59, 68, 77};
    static const int r_vib[] = {53, 65, 77};
    static const int r_mar[] = {55, 67, 79};
    static const int r_pan[] = {62, 71, 80};
    static const int r_bell[] = {79, 91};
    static const int r_nyl[] = {47, 56, 65, 74};
    static const int r_gtr[] = {50, 59, 68, 77};
    static const int r_egt[] = {52, 59, 66, 73};
    static const int r_bass[] = {28, 40};
    static const int r_tuba[] = {34, 41};
    static const int r_brass[] = {55, 62, 69, 76};
    static const int r_flute[] = {72, 84};
    static const int r_org[] = {48, 60, 72};
    static const int r_timp[] = {41, 48};

    //            patch        roots   n  rate   t_freeze fn           per  loop_s
    build_pitched(P_EPIANO,    r_ep,   4, 32000, 0.24f, i_epiano,     1,   0, scratch, scratch_len);
    PROF("P_EPIANO");
    build_pitched(P_VIBES,     r_vib,  3, 32000, 0.20f, i_vibes,      1,   0, scratch, scratch_len);
    PROF("P_VIBES");
    build_pitched(P_MARIMBA,   r_mar,  3, 32000, 0.16f, i_marimba,    1,   0, scratch, scratch_len);
    PROF("P_MARIMBA");
    build_pitched(P_STEELPAN,  r_pan,  3, 32000, 0.26f, i_steelpan,   1,   0, scratch, scratch_len);
    PROF("P_STEELPAN");
    build_pitched(P_BELL,      r_bell, 2, 32000, 0.24f, i_bell,       1,   0, scratch, scratch_len);
    PROF("P_BELL");
    build_pitched(P_NYLON,     r_nyl,  4, 32000, 0.22f, i_nylon,      1,   0, scratch, scratch_len);
    PROF("P_NYLON");
    build_pitched(P_GUITAR,    r_gtr,  4, 32000, 0.20f, i_guitar,     1,   0, scratch, scratch_len);
    PROF("P_GUITAR");
    build_pitched(P_EGUITAR,   r_egt,  4, 32000, 0.20f, i_eguitar,    1,   0, scratch, scratch_len);
    PROF("P_EGUITAR");
    build_pitched(P_FINGERBASS,r_bass, 2, 24000, 0.30f, i_fingerbass, 1,   0, scratch, scratch_len);
    PROF("P_FINGERBASS");
    build_pitched(P_SLAPBASS,  r_bass, 2, 24000, 0.22f, i_slapbass,   1,   0, scratch, scratch_len);
    PROF("P_SLAPBASS");
    build_pitched(P_SYNTHBASS, r_bass, 2, 24000, 0.20f, i_synthbass,  1,   0, scratch, scratch_len);
    PROF("P_SYNTHBASS");
    build_pitched(P_TUBA,      r_tuba, 2, 24000, 0.22f, i_tuba,       1,   0, scratch, scratch_len);
    PROF("P_TUBA");
    build_pitched(P_BRASS,     r_brass,4, 32000, 0.16f, i_brass,      1,   0, scratch, scratch_len);
    PROF("P_BRASS");
    build_pitched(P_FLUTE,     r_flute,2, 32000, 0.12f, i_flute,      1,   0.20f, scratch, scratch_len);
    PROF("P_FLUTE");
    build_pitched(P_ORGAN,     r_org,  3, 32000, 0.14f, i_organ,      2,   0, scratch, scratch_len);
    PROF("P_ORGAN");
    build_pitched(P_TIMPANI,   r_timp, 2, 24000, 0.24f, i_timpani,    2,   0, scratch, scratch_len);
    PROF("P_TIMPANI");
    //              patch      harm        lowcut  lowpass  formant fgain
    build_wavetable(P_PAD,     h_pad,      190.0f, 2400.0f, 0,      0,    scratch);
    PROF("P_PAD");
    build_wavetable(P_STRINGS, h_strings,  170.0f, 3600.0f, 1100.0f, 0.6f, scratch);
    PROF("P_STRINGS");
    build_wavetable(P_LEAD,    h_lead,     150.0f, 3200.0f, 1500.0f, 0.8f, scratch);
    PROF("P_LEAD");
    build_drums(scratch);
    PROF("drums");

    //     id            atk     dec   sus   rel    ring  ref     kt    gain   uni det   vib d/r/delay        velc hold
    patch(P_EPIANO,      0,      0,    1,    0.16f, 1.70f, 262.f, 0.55f, 1.00f, 1, 0,   0, 0, 0,             1.5f, 0);
    patch(P_VIBES,       0,      0,    1,    0.50f, 2.10f, 523.f, 0.5f, 1.00f, 1, 0,   0, 0, 0,             1.3f, 1);
    patch(P_MARIMBA,     0,      0,    1,    0.30f, 0.45f, 523.f, 0.6f, 1.00f, 1, 0,   0, 0, 0,             1.3f, 1);
    patch(P_STEELPAN,    0,      0,    1,    0.30f, 0.85f, 523.f, 0.4f, 1.00f, 1, 0,   0, 0, 0,             1.3f, 1);
    patch(P_BELL,        0,      0,    1,    0.40f, 1.20f, 1046.f,0.4f, 1.00f, 1, 0,   0, 0, 0,             1.2f, 1);
    patch(P_NYLON,       0,      0,    1,    0.10f, 1.50f, 196.f, 0.4f, 1.00f, 1, 0,   0, 0, 0,             1.2f, 0);
    patch(P_GUITAR,      0,      0,    1,    0.07f, 1.30f, 196.f, 0.3f, 1.00f, 1, 0,   0, 0, 0,             1.2f, 0);
    patch(P_EGUITAR,     0,      0,    1,    0.05f, 1.20f, 330.f, 0.3f, 1.00f, 1, 0,   0, 0, 0,             1.2f, 0);
    patch(P_FINGERBASS,  0,      0,    1,    0.05f, 2.20f, 55.f,  0.2f, 1.00f, 1, 0,   0, 0, 0,             1.0f, 0);
    patch(P_SLAPBASS,    0,      0,    1,    0.05f, 1.20f, 55.f,  0.2f, 1.00f, 1, 0,   0, 0, 0,             1.1f, 0);
    patch(P_SYNTHBASS,   0.003f, 0.35f,0.85f,0.05f, 0,     0,     0,    1.00f, 1, 0,   0, 0, 0,             1.0f, 0);
    patch(P_TUBA,        0.006f, 0.35f,0.75f,0.05f, 0,     0,     0,    1.00f, 1, 0,   6, 5.0f, 0.3f,       1.1f, 0);
    patch(P_BRASS,       0.005f, 0.4f, 0.8f, 0.09f, 0,     0,     0,    1.00f, 2, 8,   10, 5.2f, 0.32f,     1.25f, 0);
    patch(P_FLUTE,       0.02f,  0,    1,    0.08f, 0,     0,     0,    1.00f, 1, 0,   14, 5.0f, 0.22f,     1.0f, 0);
    patch(P_LEAD,        0.025f, 0,    1,    0.12f, 0,     0,     0,    1.00f, 2, 7,   14, 5.3f, 0.25f,     1.0f, 0);
    patch(P_PAD,         0.40f,  1.8f, 0.85f,0.70f, 0,     0,     0,    1.00f, 2, 10,  0, 0, 0,             0.7f, 0);
    patch(P_STRINGS,     0.18f,  1.5f, 0.9f, 0.45f, 0,     0,     0,    1.00f, 2, 14,  8, 5.5f, 0.4f,       0.9f, 0);
    patch(P_ORGAN,       0.004f, 0,    1,    0.04f, 0,     0,     0,    1.00f, 2, 5,   6, 6.4f, 0.0f,       0.8f, 0);
    patch(P_TIMPANI,     0,      0,    1,    0.30f, 0.80f, 98.f,  0.3f, 1.00f, 1, 0,   0, 0, 0,             1.2f, 1);
    patch(P_DRUMS,       0,      0,    1,    0.08f, 0,     0,     0,    1.00f, 1, 0,   0, 0, 0,             1.25f, 1);
    // rhodes auto-pan and the vibraphone motor
    g_aud_patch[P_EPIANO].trem_depth = 0.38f; g_aud_patch[P_EPIANO].trem_rate = 4.2f; g_aud_patch[P_EPIANO].trem_pan = 1;
    g_aud_patch[P_VIBES].trem_depth = 0.28f; g_aud_patch[P_VIBES].trem_rate = 5.0f;
}
